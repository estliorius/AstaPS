package emu.grasscutter.game.drop;

import static org.junit.jupiter.api.Assertions.*;

import emu.grasscutter.game.drop.LootProbability.Poly;
import emu.grasscutter.game.drop.LootRecursionSafety.Fraction;
import emu.grasscutter.game.drop.LootRecursionSafety.Graph.Node;
import java.math.BigDecimal;
import java.math.MathContext;
import java.math.RoundingMode;
import java.util.*;
import java.util.concurrent.atomic.AtomicInteger;
import org.junit.jupiter.api.Test;

class LootDepthPropagationTest {
    /** Compute every node at every depth, including disconnected and cyclic components. */
    private static Map<Node, Poly> fullSweep(List<Node> nodes) {
        var values = new IdentityHashMap<Node, Poly>();
        for (var node : nodes) values.put(node, Poly.zero(0));
        for (int depth = 1; depth <= LootProbability.DEPTH_BOUND; depth++) {
            var next = new IdentityHashMap<Node, Poly>();
            for (var node : nodes) next.put(node, node.law.evaluate(values::get, 0));
            values = next;
        }
        return values;
    }

    @Test
    void propagationMatchesFullSweepsIncludingDecimalScale() {
        var random = new Random(95701);
        for (int sample = 0; sample < 16; sample++) {
            var nodes = new ArrayList<Node>();
            for (int i = 0; i < 14; i++) nodes.add(new Node("v" + i));
            for (var node : nodes) {
                var laws = new ArrayList<LootProbability.Law>();
                var weights = new ArrayList<BigDecimal>();
                laws.add(LootProbability.empty());
                weights.add(BigDecimal.valueOf(1 + random.nextInt(8)));
                for (int j = random.nextInt(4); j > 0; j--) {
                    var child = nodes.get(random.nextInt(nodes.size()));
                    node.children.put(child, Fraction.ONE);
                    laws.add(LootProbability.repeat(child, random.nextBoolean() ? "0;2" : "1"));
                    weights.add(BigDecimal.valueOf(1 + random.nextInt(10), random.nextInt(3)));
                }
                node.law = LootProbability.choice(laws, weights);
            }
            var reference = fullSweep(nodes);
            Collections.shuffle(nodes, random);
            var actual = LootProbability.depthProbabilities(List.of(nodes));
            for (var node : nodes) {
                assertArrayEquals(
                        reference.get(node).coefficients,
                        actual.get(node).coefficients,
                        "Sample " + sample + ", node " + node.label);
            }
        }
    }

    @Test
    void anUnrelatedCycleDoesNotRecomputeStableLeaves() {
        var leaf = new Node("leaf");
        var parent = new Node("parent");
        var loop = new Node("loop");
        var visits = new AtomicInteger();
        leaf.law =
                (children, bound) -> {
                    visits.incrementAndGet();
                    return Poly.one(bound);
                };
        parent.children.put(leaf, Fraction.ONE);
        parent.law = LootProbability.repeat(leaf, 1);
        loop.children.put(loop, Fraction.ONE);
        loop.law =
                LootProbability.choice(
                        List.of(LootProbability.empty(), LootProbability.repeat(loop, 1)),
                        List.of(BigDecimal.ONE, BigDecimal.ONE));

        var result = LootProbability.depthProbabilities(List.of(List.of(parent, loop, leaf)));
        assertEquals(1, visits.get());
        assertEquals(0, result.get(parent).tail().signum());
        assertTrue(result.get(loop).tail().signum() > 0);
        assertEquals(fullSweep(List.of(loop)).get(loop).tail(), result.get(loop).tail());
    }

    @Test
    void divisionKeepsTheOriginalRoundingAndSkipsZeroWeightBranches() {
        var one = new BigDecimal("1.0");
        var two = new BigDecimal("2.000");
        var choice =
                LootProbability.choice(
                        List.of(
                                LootProbability.empty(),
                                (children, bound) -> fail("Unreachable branch"),
                                (children, bound) -> Poly.one(bound).shift()),
                        List.of(one, BigDecimal.ZERO, two));
        var lower = new MathContext(40, RoundingMode.DOWN);
        var sum = one.add(two);
        for (int bound : List.of(1, 5, 100)) {
            var result = choice.evaluate(ignored -> fail("Unexpected lookup"), bound);
            assertArrayEquals(
                    new BigDecimal[] {one.divide(sum, lower), two.divide(sum, lower)},
                    result.coefficients);
        }
    }
}
