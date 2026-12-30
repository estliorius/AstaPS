package emu.grasscutter.game.drop;

import emu.grasscutter.game.drop.LootRecursionSafety.Graph.Node;
import java.math.BigDecimal;
import java.math.MathContext;
import java.math.RoundingMode;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.IdentityHashMap;
import java.util.LinkedHashMap;
import java.util.LinkedHashSet;
import java.util.List;
import java.util.Map;
import java.util.function.Function;

/**
 * Joint offspring PGFs, evaluated with downward-rounded nonnegative coefficients. Missing mass is a
 * certified upper bound, never an optimistic tail estimate. No Monte Carlo sampling or runtime
 * reward truncation is involved.
 */
final class LootProbability {
    static final int NODE_BOUND = 100;
    static final int DEPTH_BOUND = 64;
    static final BigDecimal TAIL_LIMIT = new BigDecimal("0.000001");
    private static final MathContext LOWER = new MathContext(40, RoundingMode.DOWN);
    private static final BigDecimal ZERO = BigDecimal.ZERO, ONE = BigDecimal.ONE;

    @FunctionalInterface
    interface Law {
        Poly evaluate(Function<Node, Poly> children, int bound);
    }

    static Law empty() {
        return (children, bound) -> Poly.one(bound);
    }

    static Law all(List<Law> branches) {
        return (children, bound) -> {
            Poly product = Poly.one(bound);
            for (Law branch : branches)
                product = product.multiply(branch.evaluate(children, bound));
            return product;
        };
    }

    static Law choice(List<Law> branches, List<BigDecimal> weights) {
        BigDecimal sum = weights.stream().reduce(ZERO, BigDecimal::add);
        // The weights are fixed for every depth and node-count iteration.
        var normalized = new BigDecimal[weights.size()];
        for (int i = 0; i < weights.size(); i++) {
            var weight = weights.get(i);
            if (weight.signum() != 0) normalized[i] = weight.divide(sum, LOWER);
        }
        return (children, bound) -> {
            Poly result = Poly.zero(bound);
            for (int i = 0; i < branches.size(); i++) {
                if (normalized[i] == null) continue;
                var term = branches.get(i).evaluate(children, bound);
                result = result.add(term.scale(normalized[i]));
            }
            return result;
        };
    }

    /** The selected type is fixed for all repetitions; each pool execution is independent. */
    static Law repeat(Node child, Object rawCount) {
        String text = rawCount == null ? "1" : rawCount.toString().trim();
        if (text.contains(":") || text.contains(",")) {
            var counts = WeightedChoice.parse(text, "count", Integer::parseInt);
            var branches =
                    counts.candidates().stream()
                            .map(count ->
                                    count == 0
                                            ? empty()
                                            : (Law)
                                                    (children, bound) ->
                                                            children.apply(child).power(count))
                            .toList();
            return choice(branches, counts.weights());
        }
        if (text.contains("~") || text.contains(";")) {
            String[] range = text.split("[~;]", -1);
            int low = Integer.parseInt(range[0]), high = Integer.parseInt(range[1]);
            if (high == 0) return empty();
            long width = (long) high - low + 1;
            var probability = ONE.divide(BigDecimal.valueOf(width), LOWER);
            return (children, bound) -> {
                Poly p = children.apply(child);
                return p.power(low).multiply(p.powerSum(width)).scale(probability);
            };
        }
        int count = Integer.parseInt(text);
        if (count == 0) return empty();
        return (children, bound) -> children.apply(child).power(count);
    }

    record Tails(BigDecimal nodes, BigDecimal depth) {}

    static Map<String, Tails> verify(
            List<List<Node>> components, Map<String, Node> roots) {
        var totals = new IdentityHashMap<Node, Poly>();
        // Dependency components precede callers. In a cycle, each iteration adds
        // at least one total node, so 100 iterations recover all coefficients <=100.
        for (var component : components) {
            for (var node : component) totals.put(node, Poly.zero(NODE_BOUND));
            boolean cyclic =
                    component.size() > 1
                            || component.getFirst().children.containsKey(component.getFirst());
            for (int iteration = 0; iteration < (cyclic ? NODE_BOUND : 1); iteration++) {
                var next = new IdentityHashMap<Node, Poly>();
                boolean unchanged = true;
                for (var node : component) {
                    Poly result = node.law.evaluate(totals::get, NODE_BOUND).shift();
                    next.put(node, result);
                    unchanged &= result.equals(totals.get(node));
                }
                totals.putAll(next);
                if (unchanged) break;
            }
        }
        var heights = depthProbabilities(components);
        var report = new LinkedHashMap<String, Tails>();
        for (var root : roots.entrySet()) {
            var node = root.getValue();
            var tails = new Tails(totals.get(node).tail(), heights.get(node).tail());
            report.put(root.getKey(), tails);
            check(root.getKey(), "P(N > " + NODE_BOUND + ")", tails.nodes());
            check(root.getKey(), "P(H > " + DEPTH_BOUND + ")", tails.depth());
        }
        return Map.copyOf(report);
    }

    /**
     * A node's depth probability only depends on its children at the previous depth.
     * Revisit callers of changed children, publishing all changes together after each
     * round. Updating in place would advance chains and cycles more than one level.
     */
    static Map<Node, Poly> depthProbabilities(List<List<Node>> components) {
        var heights = new IdentityHashMap<Node, Poly>();
        var callers = new IdentityHashMap<Node, List<Node>>();
        var pending = new LinkedHashSet<Node>();
        var zero = Poly.zero(0);
        for (var component : components) {
            for (var node : component) {
                heights.put(node, zero);
                pending.add(node);
                for (var child : node.children.keySet()) {
                    callers.computeIfAbsent(child, ignored -> new ArrayList<>()).add(node);
                }
            }
        }
        for (int depth = 1; depth <= DEPTH_BOUND && !pending.isEmpty(); depth++) {
            var changes = new IdentityHashMap<Node, Poly>();
            var next = new LinkedHashSet<Node>();
            for (var node : pending) {
                var value = node.law.evaluate(heights::get, 0);
                // Keep BigDecimal scale as well as value identical to a full sweep.
                if (Arrays.equals(value.coefficients, heights.get(node).coefficients)) continue;
                changes.put(node, value);
                next.addAll(callers.getOrDefault(node, List.of()));
            }
            heights.putAll(changes);
            pending = next;
        }
        return heights;
    }

    private static void check(String root, String metric, BigDecimal upper) {
        if (upper.compareTo(TAIL_LIMIT) > 0) {
            throw new IllegalArgumentException(
                    "Loot pool "
                            + root
                            + " "
                            + metric
                            + " upper bound "
                            + upper.toEngineeringString()
                            + " exceeds "
                            + TAIL_LIMIT);
        }
    }

    /** Truncated nonnegative PGF. The bound is an analysis window, not a runtime cap. */
    static final class Poly {
        final int bound;
        final BigDecimal[] coefficients;

        // All callers pass freshly allocated arrays. Copy only when trimming trailing zeros.
        private Poly(int bound, BigDecimal[] coefficients) {
            this.bound = bound;
            int length = coefficients.length;
            while (length > 1 && coefficients[length - 1].signum() == 0) length--;
            this.coefficients =
                    length == coefficients.length
                            ? coefficients
                            : Arrays.copyOf(coefficients, length);
        }

        static Poly zero(int bound) {
            return new Poly(bound, new BigDecimal[] {ZERO});
        }

        static Poly one(int bound) {
            return new Poly(bound, new BigDecimal[] {ONE});
        }

        Poly add(Poly other) {
            var result = new BigDecimal[Math.max(coefficients.length, other.coefficients.length)];
            Arrays.fill(result, ZERO);
            for (int i = 0; i < result.length; i++) {
                if (i < coefficients.length) result[i] = coefficients[i];
                if (i < other.coefficients.length)
                    result[i] = result[i].add(other.coefficients[i], LOWER);
            }
            return new Poly(bound, result);
        }

        Poly scale(BigDecimal factor) {
            var result = new BigDecimal[coefficients.length];
            for (int i = 0; i < result.length; i++)
                result[i] = coefficients[i].multiply(factor, LOWER);
            return new Poly(bound, result);
        }

        Poly multiply(Poly other) {
            var result =
                    new BigDecimal
                            [Math.min(
                                    bound + 1,
                                    coefficients.length + other.coefficients.length - 1)];
            Arrays.fill(result, ZERO);
            for (int i = 0; i < coefficients.length; i++) {
                if (coefficients[i].signum() == 0) continue;
                for (int j = 0; j < other.coefficients.length && i + j < result.length; j++) {
                    if (other.coefficients[j].signum() == 0) continue;
                    result[i + j] =
                            result[i + j].add(
                                    coefficients[i].multiply(other.coefficients[j], LOWER), LOWER);
                }
            }
            return new Poly(bound, result);
        }

        Poly power(long count) {
            Poly result = one(bound), base = this;
            while (count > 0) {
                if ((count & 1) != 0) result = result.multiply(base);
                count >>= 1;
                if (count > 0) base = base.multiply(base);
            }
            return result;
        }

        /** 1+p+...+p^(count-1), logarithmic in count, including very wide ranges. */
        Poly powerSum(long count) {
            if (count == 0) return zero(bound);
            if (count == 1) return one(bound);
            long half = count / 2;
            Poly pair = powerSum(half).multiply(one(bound).add(power(half)));
            return (count & 1) == 0 ? pair : pair.add(power(count - 1));
        }

        Poly shift() {
            var result = new BigDecimal[Math.min(bound + 1, coefficients.length + 1)];
            result[0] = ZERO;
            for (int i = 1; i < result.length; i++) result[i] = coefficients[i - 1];
            return new Poly(bound, result);
        }

        BigDecimal tail() {
            BigDecimal mass = ZERO;
            for (BigDecimal coefficient : coefficients) mass = mass.add(coefficient, LOWER);
            return ONE.subtract(mass);
        }

        @Override
        public boolean equals(Object other) {
            if (!(other instanceof Poly p) || coefficients.length != p.coefficients.length)
                return false;
            for (int i = 0; i < coefficients.length; i++) {
                if (coefficients[i].compareTo(p.coefficients[i]) != 0) return false;
            }
            return true;
        }

        @Override
        public int hashCode() {
            return Arrays.hashCode(
                    Arrays.stream(coefficients).map(BigDecimal::stripTrailingZeros).toArray());
        }
    }
}
