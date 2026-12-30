package emu.grasscutter.io;

import com.google.gson.annotations.SerializedName;

import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

import java.beans.ConstructorProperties;
import java.io.IOException;
import java.lang.reflect.*;
import java.nio.file.*;
import java.util.*;
import java.util.function.*;
import java.util.stream.Stream;

/**
 * UTF-8 resource tables. Each file binds its header once and decodes rows in encounter order. The
 * supplied JSON decoder must support concurrent calls and generic types.
 */
public final class TableReader {
    private static final Logger LOG = LoggerFactory.getLogger(TableReader.class);
    // TSV represents these values as numbers. TSJ historically used the JSON decoder, including
    // its handling of quoted characters, nulls and out-of-range numbers.
    private static final Set<Type> JSON_SCALARS =
            Set.of(char.class, Character.class, byte.class, Byte.class, short.class, Short.class);
    private final BiFunction<String, Type, Object> json;

    public TableReader(BiFunction<String, Type, Object> json) {
        this.json = Objects.requireNonNull(json);
    }

    public <T> T newObj(Class<T> type) {
        return factory(type).get();
    }

    <T> Supplier<T> factory(Class<T> type) {
        var constructor = constructor(type);
        return () -> {
            if (constructor != null) {
                try {
                    return constructor.newInstance();
                } catch (ReflectiveOperationException ignored) {
                    // Preserve JSON-based allocation for classes without a usable constructor.
                }
            }
            return type.cast(json.apply("{}", type));
        };
    }

    private static <T> Constructor<T> constructor(Class<T> type) {
        try {
            var constructor = type.getDeclaredConstructor();
            return constructor.trySetAccessible() ? constructor : null;
        } catch (NoSuchMethodException ignored) {
            return null;
        }
    }

    Function<String, Object> parser(Type type) {
        var scalar = TableTypes.parser(type);
        return scalar != null ? scalar : text -> json.apply(text, type);
    }

    private Function<String, Object> tsjParser(Type type) {
        return JSON_SCALARS.contains(type) ? text -> json.apply(text, type) : parser(type);
    }

    public <T> List<T> readTsv(Path path, Class<T> type) {
        var errors = new Errors();
        List<T> rows = read(path, names -> new TsvColumns(this, names, errors).bind(type));
        errors.report(path);
        return rows;
    }

    public <T> List<T> readTsj(Path path, Class<T> type) {
        var constructor = constructor(type);
        if (constructor == null) {
            LOG.error("Missing no-argument constructor for {} in {}", type, path);
            return null;
        }
        var fields = TableTypes.fields(type);
        return read(
                path,
                names -> {
                    var setters = new ArrayList<Setter<T>>();
                    for (int i = 0; i < names.size(); i++) {
                        var field = fields.get(names.get(i));
                        if (field != null)
                            setters.add(
                                    new Setter<>(i, tsjParser(field.getGenericType()), field::set));
                    }
                    return cells -> {
                        var row = constructor.newInstance();
                        for (var setter : setters) setter.apply(row, cells);
                        return row;
                    };
                });
    }

    @SuppressWarnings("unchecked")
    public <T> List<List<T>> readTsjByConstructor(Class<T> type, Path... paths) {
        for (var constructor : type.getDeclaredConstructors()) {
            var properties = constructor.getAnnotation(ConstructorProperties.class);
            if (properties == null
                    || properties.value().length != constructor.getParameterCount()
                    || !constructor.trySetAccessible()) continue;
            var bind = bindConstructor((Constructor<T>) constructor, properties.value());
            return Stream.of(paths).map(path -> read(path, bind)).toList();
        }
        LOG.error("Missing @ConstructorProperties constructor for {}", type);
        return null;
    }

    private <T> Function<List<String>, Row<T>> bindConstructor(
            Constructor<T> constructor, String[] names) {
        var positions = new HashMap<String, Integer>();
        var types = constructor.getGenericParameterTypes();
        var defaults = new Object[names.length];
        var owner = constructor.getDeclaringClass();
        for (int i = 0; i < names.length; i++) {
            positions.put(names[i], i);
            try {
                var field = owner.getDeclaredField(names[i]);
                types[i] = field.getGenericType();
                var alias = field.getAnnotation(SerializedName.class);
                if (alias != null) {
                    positions.put(alias.value(), i);
                    for (var name : alias.alternate()) positions.put(name, i);
                }
            } catch (NoSuchFieldException ignored) {
                // A constructor parameter need not be backed by a field of the same name.
            }
            if (!JSON_SCALARS.contains(types[i])
                    || constructor.getParameterTypes()[i].isPrimitive())
                defaults[i] = TableTypes.empty(types[i]);
        }
        return header -> {
            var setters = new ArrayList<Setter<Object[]>>();
            for (int i = 0; i < header.size(); i++) {
                var index = positions.get(header.get(i));
                if (index != null)
                    setters.add(
                            new Setter<>(
                                    i,
                                    tsjParser(types[index]),
                                    (args, value) -> args[index] = value));
            }
            return cells -> {
                var args = defaults.clone();
                for (var setter : setters) setter.apply(args, cells);
                return constructor.newInstance(args);
            };
        };
    }

    @FunctionalInterface
    private interface Assignment<T> {
        void set(T target, Object value) throws IllegalAccessException;
    }

    private record Setter<T>(int index, Function<String, Object> parser, Assignment<T> assignment) {
        void apply(T target, List<String> cells) throws IllegalAccessException {
            if (index < cells.size() && !cells.get(index).isEmpty()) {
                assignment.set(target, parser.apply(cells.get(index)));
            }
        }
    }

    @FunctionalInterface
    interface Row<T> {
        T decode(List<String> cells) throws ReflectiveOperationException;
    }

    // Keep the first example only. Invoking application logging from a parallel worker
    // can deadlock while the caller is initializing server classes.
    static final class Errors {
        private long count;
        private String location;
        private Exception first;

        synchronized void record(String where, Exception error) {
            if (count++ == 0) {
                location = where;
                first = error;
            }
        }

        void report(Path path) {
            if (count > 0) LOG.warn("{} errors decoding {} in {}", count, location, path, first);
        }
    }

    // A missing file yields null. A failed row retains its position as a null element.
    private static <T> List<T> read(Path path, Function<List<String>, Row<T>> bind) {
        try (var reader = Files.newBufferedReader(path)) {
            var header = reader.readLine();
            if (header == null) return List.of();
            if (header.startsWith("\uFEFF")) header = header.substring(1);
            var row = bind.apply(DelimitedText.split(header, '\t'));
            var errors = new Errors();
            var rows =
                    reader.lines()
                            .parallel()
                            .map(line -> {
                                try {
                                    return row.decode(DelimitedText.split(line, '\t'));
                                } catch (Exception e) {
                                    errors.record("row", e);
                                    return null;
                                }
                            })
                            .toList();
            errors.report(path);
            return rows;
        } catch (IOException | RuntimeException e) {
            LOG.error("Cannot load table {}", path, e);
            return null;
        }
    }
}
