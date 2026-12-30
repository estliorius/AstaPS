package emu.grasscutter.io;

import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

import java.lang.reflect.*;
import java.util.*;
import java.util.function.Function;

/** Compile dotted field paths into a read-only plan. Only cells and output objects vary per row. */
final class TsvColumns {
    private static final Logger LOG = LoggerFactory.getLogger(TsvColumns.class);
    private static final int MAX_DEPTH = 128;
    private final TableReader reader;
    private final TableReader.Errors errors;
    private final Column root = new Column();
    private long remainingSlots;

    TsvColumns(TableReader reader, List<String> names, TableReader.Errors errors) {
        this.errors = errors;
        this.reader = reader;
        // Limit the total amplification from sparse indices, including nested containers.
        remainingSlots = Math.max(65536L, 8L * names.size());
        for (int i = 0; i < names.size(); i++) {
            var column = root;
            var path = names.get(i);
            int depth = 0;
            for (int start = 0; start < path.length(); ) {
                if (++depth > MAX_DEPTH)
                    throw new IllegalArgumentException("TSV path exceeds maximum depth");
                int dot = path.indexOf('.', start);
                String name = dot < 0 ? path.substring(start) : path.substring(start, dot);
                column = column.children.computeIfAbsent(name, ignored -> new Column());
                if (dot < 0) break;
                start = dot + 1;
            }
            column.positions.add(i);
        }
    }

    private static final class Column {
        final Map<String, Column> children = new TreeMap<>();
        final List<Integer> positions = new ArrayList<>(1);

        Column merge(Column other) {
            positions.addAll(other.positions);
            positions.sort(null);
            other.children.forEach((name, child) -> children.merge(name, child, Column::merge));
            return this;
        }

        String value(List<String> cells) {
            // A later occurrence overrides earlier columns only when nonempty.
            for (int i = positions.size() - 1; i >= 0; i--) {
                int index = positions.get(i);
                if (index < cells.size() && !cells.get(index).isEmpty()) return cells.get(index);
            }
            return null;
        }
    }

    @SuppressWarnings("unchecked")
    <T> TableReader.Row<T> bind(Class<T> type) {
        var plan = bind(root, type);
        return cells -> (T) plan.apply(cells);
    }

    private interface Value extends Function<List<String>, Object> {}

    private Value bind(Column column, Type type) {
        var scalar = TableTypes.parser(type);
        if (scalar != null)
            return cells -> {
                var text = column.value(cells);
                return text == null ? TableTypes.empty(type) : scalar.apply(text);
            };
        var raw = (Class<?>) (type instanceof ParameterizedType p ? p.getRawType() : type);
        if (raw.isEnum()) {
            var parser = TableTypes.enumParser(raw);
            return cells -> parser.apply(column.value(cells));
        }
        if (raw.isArray()) return sequence(column, raw.getComponentType(), true);
        if (List.class.isAssignableFrom(raw) || Map.class.isAssignableFrom(raw)) {
            var generic = type instanceof ParameterizedType ? type : raw.getGenericSuperclass();
            var args = ((ParameterizedType) generic).getActualTypeArguments();
            if (List.class.isAssignableFrom(raw)) return sequence(column, args[0], false);
            return map(column, args[0], args[1]);
        }
        return object(column, raw);
    }

    private Value sequence(Column column, Type element, boolean array) {
        // "01" and "1" address the same sequence element, but can be distinct map keys.
        // Merge their paths before binding so both subfields and repeated cells survive.
        var indexed = new LinkedHashMap<Integer, Column>();
        for (var entry : column.children.entrySet()) {
            int index;
            try {
                index = Integer.parseInt(entry.getKey());
            } catch (NumberFormatException ignored) {
                continue;
            }
            indexed.merge(index, entry.getValue(), Column::merge);
        }
        var elements = new TreeMap<Integer, Value>();
        for (var entry : indexed.entrySet()) {
            int index = entry.getKey();
            if (index < 0 || index >= remainingSlots) {
                LOG.warn("Ignoring invalid TSV index {}", index);
                continue;
            }
            elements.put(index, bind(entry.getValue(), element));
        }
        if (elements.isEmpty() || elements.lastKey() >= remainingSlots) {
            throw new IllegalArgumentException("Missing or oversized TSV indices for " + element);
        }
        int size = Math.addExact(elements.lastKey(), 1);
        remainingSlots -= size;
        if (array)
            return cells -> {
                var values = Array.newInstance((Class<?>) element, size);
                elements.forEach((index, value) -> Array.set(values, index, value.apply(cells)));
                return values;
            };
        return cells -> {
            var values = new ArrayList<>(Collections.nCopies(size, (Object) null));
            elements.forEach((index, value) -> values.set(index, value.apply(cells)));
            return values;
        };
    }

    private Value map(Column column, Type key, Type element) {
        var parse = reader.parser(key);
        var entries = new LinkedHashMap<String, Value>();
        column.children.forEach((name, child) -> {
            if (!name.isEmpty()) entries.put(name, bind(child, element));
        });
        return cells -> {
            var values = new HashMap<>();
            entries.forEach((name, value) -> values.put(parse.apply(name), value.apply(cells)));
            return values;
        };
    }

    private record Property(Field field, Value value, boolean skipEmpty) {
        void apply(Object target, List<String> cells, TableReader.Errors errors) {
            try {
                var result = value.apply(cells);
                if (result != null || !skipEmpty) field.set(target, result);
            } catch (RuntimeException | IllegalAccessException e) {
                errors.record(field.getName(), e);
            }
        }
    }

    private Value object(Column column, Class<?> type) {
        var factory = reader.factory(type);
        var fields = TableTypes.fields(type);
        var properties = new ArrayList<Property>();
        column.children.forEach((name, child) -> {
            var field = fields.get(name);
            if (field == null) return;
            try {
                var parser = TableTypes.parser(field.getGenericType());
                if (parser == null) {
                    properties.add(new Property(field, bind(child, field.getGenericType()), false));
                } else {
                    // An absent scalar field leaves its constructor default intact.
                    properties.add(
                            new Property(
                                    field,
                                    cells -> {
                                        var text = child.value(cells);
                                        return text == null ? null : parser.apply(text);
                                    },
                                    true));
                }
            } catch (RuntimeException e) {
                LOG.warn("Ignoring invalid TSV column for {}", field, e);
            }
        });
        return cells -> {
            var target = factory.get();
            if (target != null)
                for (var property : properties) property.apply(target, cells, errors);
            return target;
        };
    }
}
