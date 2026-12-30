package emu.grasscutter.config;

import com.google.gson.*;
import com.google.gson.stream.JsonReader;
import com.google.gson.stream.JsonToken;

import java.io.IOException;
import java.nio.file.Files;
import java.nio.file.Path;

/** Shared, side-effect-free configuration parsing for the server and local inspection. */
public final class ConfigDocument {
    public static final int CURRENT_VERSION = 18;
    public static final int DEFAULT_HTTP_PORT = 8088;
    public static final int DEFAULT_GAME_PORT = 22101;
    public static final int DEFAULT_DISPATCH_PORT = 1111;
    public static final String DEFAULT_RESOURCES = "./resources/";

    private ConfigDocument() {}

    /** Never drop duplicate settings or rewrite the result of an ambiguous migration. */
    public static JsonObject read(Path file) throws IOException {
        JsonObject source;
        try (var reader = new JsonReader(Files.newBufferedReader(file))) {
            // Keep the comments and unquoted names accepted by the legacy Gson reader.
            reader.setStrictness(Strictness.LENIENT);
            if (reader.peek() != JsonToken.BEGIN_OBJECT)
                throw new IOException("Expected config object");
            source = readValue(reader, 0).getAsJsonObject();
            if (reader.peek() != JsonToken.END_DOCUMENT)
                throw new IOException("Trailing config data");
        } catch (JsonParseException | IllegalStateException malformed) {
            throw new IOException("Invalid configuration");
        }
        // Gson's tree reader silently truncates fractions and oversized integers to int. Never
        // let that mistake a future version for an old one and trigger a destructive downgrade.
        var version = source.get("version");
        if (version == null) {
            source.addProperty("version", 0);
        } else if (version.isJsonPrimitive()) {
            try {
                int number = version.getAsBigDecimal().intValueExact();
                if (number < 0) throw new IOException("Negative config version");
                source.addProperty("version", number);
            } catch (NumberFormatException | ArithmeticException invalid) {
                throw new IOException("Invalid config version");
            }
        } else {
            throw new IOException("Invalid config version");
        }
        normalizeQuestOptions(source);
        return source;
    }

    private static JsonElement readValue(JsonReader reader, int depth) throws IOException {
        if (depth > 100) throw new IOException("Configuration nesting too deep");
        switch (reader.peek()) {
            case BEGIN_OBJECT -> {
                reader.beginObject();
                var object = new JsonObject();
                while (reader.hasNext()) {
                    var name = reader.nextName();
                    if (object.has(name)) throw new IOException("Duplicate configuration field");
                    object.add(name, readValue(reader, depth + 1));
                }
                reader.endObject();
                return object;
            }
            case BEGIN_ARRAY -> {
                reader.beginArray();
                var array = new JsonArray();
                while (reader.hasNext()) array.add(readValue(reader, depth + 1));
                reader.endArray();
                return array;
            }
            case STRING, NUMBER, BOOLEAN, NULL -> {
                return JsonParser.parseReader(reader);
            }
            default -> throw new IOException("Invalid configuration");
        }
    }

    /** Early versions used a boolean, then an object under an alternate name. */
    private static void normalizeQuestOptions(JsonObject source) {
        var options = source;
        for (var key : new String[] {"server", "game", "gameOptions"}) {
            if (!options.has(key) || !options.get(key).isJsonObject()) return;
            options = options.getAsJsonObject(key);
        }
        var legacy = options.remove("questOptions");
        if (legacy != null && !options.has("questing")) options.add("questing", legacy);
        var questing = options.get("questing");
        if (questing != null
                && questing.isJsonPrimitive()
                && questing.getAsJsonPrimitive().isBoolean()) {
            var settings = new JsonObject();
            settings.add("enabled", questing);
            options.add("questing", settings);
        }
    }

    /** Keep operator values, arrays and unknown plugin fields intact when adding new defaults. */
    public static void fillMissing(JsonObject source, JsonObject defaults) {
        for (var entry : defaults.entrySet()) {
            var value = source.get(entry.getKey());
            if (value == null || value.isJsonNull()) {
                source.add(entry.getKey(), entry.getValue());
            } else if (value.isJsonObject() && entry.getValue().isJsonObject()) {
                fillMissing(value.getAsJsonObject(), entry.getValue().getAsJsonObject());
            }
        }
    }
}
