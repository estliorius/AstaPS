package emu.grasscutter.io;

import com.google.gson.annotations.SerializedName;

import java.lang.reflect.*;
import java.math.BigDecimal;
import java.util.*;
import java.util.function.Function;

final class TableTypes {
    private TableTypes() {}

    private record Scalar(Object empty, Function<String, Object> parser) {}

    private static final Map<Type, Scalar> SCALARS = new HashMap<>();

    static {
        register(String.class, String.class, null, value -> value);
        register(int.class, Integer.class, 0, value -> (int) Double.parseDouble(value));
        register(long.class, Long.class, 0L, TableTypes::parseLong);
        register(double.class, Double.class, 0d, Double::parseDouble);
        register(float.class, Float.class, 0f, Float::parseFloat);
        register(boolean.class, Boolean.class, false, Boolean::parseBoolean);
        register(byte.class, Byte.class, (byte) 0, value -> (byte) Double.parseDouble(value));
        register(short.class, Short.class, (short) 0, value -> (short) Double.parseDouble(value));
        register(char.class, Character.class, '\0', value -> (char) Double.parseDouble(value));
    }

    private static void register(
            Class<?> primitive, Class<?> boxed, Object empty, Function<String, Object> parser) {
        var scalar = new Scalar(empty, parser);
        SCALARS.put(primitive, scalar);
        SCALARS.put(boxed, scalar);
    }

    private static long parseLong(String text) {
        String value = text.trim();
        try {
            return Long.parseLong(value);
        } catch (NumberFormatException ignored) {
            // Decimal and exponent forms appear in spreadsheet exports. Avoid rounding IDs
            // above 2^53 while retaining Java's truncation and saturation on conversion.
            try {
                var number = new BigDecimal(value);
                if (number.compareTo(BigDecimal.valueOf(Long.MAX_VALUE)) >= 0)
                    return Long.MAX_VALUE;
                if (number.compareTo(BigDecimal.valueOf(Long.MIN_VALUE)) <= 0)
                    return Long.MIN_VALUE;
                return number.longValue();
            } catch (NumberFormatException e) {
                return (long) Double.parseDouble(value);
            }
        }
    }

    static Object empty(Type type) {
        var scalar = SCALARS.get(type);
        return scalar == null ? null : scalar.empty();
    }

    static Function<String, Object> parser(Type type) {
        var scalar = SCALARS.get(type);
        return scalar == null ? null : scalar.parser();
    }

    static Map<String, Field> fields(Class<?> type) {
        var fields = new HashMap<String, Field>();
        for (var field : type.getDeclaredFields()) {
            if (Modifier.isStatic(field.getModifiers())
                    || field.isSynthetic()
                    || !field.trySetAccessible()) continue;
            var alias = field.getAnnotation(SerializedName.class);
            if (alias == null) fields.put(field.getName(), field);
            else {
                fields.put(alias.value(), field);
                for (var name : alias.alternate()) fields.put(name, field);
            }
        }
        return fields;
    }

    static Function<String, Object> enumParser(Class<?> type) {
        var values = new HashMap<String, Object>();
        for (var constant : type.getEnumConstants()) values.put(constant.toString(), constant);
        for (var field : type.getDeclaredFields()) {
            if (!field.getName().equals("value") && !field.getName().equals("id")) continue;
            if (Modifier.isStatic(field.getModifiers()) || !field.trySetAccessible()) continue;
            try {
                for (var constant : type.getEnumConstants()) {
                    if (field.get(constant) instanceof Number id)
                        values.put(id.toString(), constant);
                }
            } catch (IllegalAccessException ignored) {
                // Names remain usable without the optional numeric ID.
            }
        }
        return values::get;
    }
}
