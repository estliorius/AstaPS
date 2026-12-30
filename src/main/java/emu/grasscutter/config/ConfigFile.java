package emu.grasscutter.config;

import com.google.gson.JsonObject;
import emu.grasscutter.utils.AtomicFiles;
import emu.grasscutter.utils.JsonUtils;
import java.io.IOException;
import java.nio.file.Files;
import java.nio.file.Path;
import org.slf4j.LoggerFactory;

/** Reads and migrates the same JSON document, without reloading the server's global state. */
public final class ConfigFile {
    private ConfigFile() {}

    public static ConfigContainer load(Path path) throws IOException {
        var source = JsonUtils.loadToClass(path, JsonObject.class);
        if (source == null) throw new IOException("Empty configuration");
        // Gson's tree reader silently truncates fractions and oversized integers to int. Never
        // let that mistake a future version for an old one and trigger a destructive downgrade.
        var version = source.get("version");
        if (version == null) {
            source.addProperty("version", 0);
        } else if (version.isJsonPrimitive()) {
            try {
                source.addProperty("version", version.getAsBigDecimal().intValueExact());
            } catch (NumberFormatException | ArithmeticException invalid) {
                throw new IOException("Invalid config version");
            }
        } else {
            throw new IOException("Invalid config version");
        }
        normalizeQuestOptions(source);
        var config = JsonUtils.decode(source, ConfigContainer.class);
        if (!config.migrate()) return config;

        try {
            source.addProperty("version", config.version);
            fillMissing(source, JsonUtils.toJson(config).getAsJsonObject());
            replace(path, JsonUtils.encode(source));
        } catch (IOException | RuntimeException e) {
            // Read-only deployments can still use the migrated settings in memory. Parser and
            // serialization messages can include passwords or database URIs.
            LoggerFactory.getLogger(ConfigFile.class)
                    .warn(
                            "Using upgraded config.json in memory. Could not persist it ({}).",
                            e.getClass().getSimpleName());
        }
        return config;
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
    private static void fillMissing(JsonObject source, JsonObject defaults) {
        for (var entry : defaults.entrySet()) {
            var value = source.get(entry.getKey());
            if (value == null || value.isJsonNull()) {
                source.add(entry.getKey(), entry.getValue());
            } else if (value.isJsonObject() && entry.getValue().isJsonObject()) {
                fillMissing(value.getAsJsonObject(), entry.getValue().getAsJsonObject());
            }
        }
    }

    public static void save(Path path, ConfigContainer config) throws IOException {
        if (config.version > ConfigContainer.version()) {
            throw new IOException("Cannot overwrite a newer configuration");
        }
        replace(path, JsonUtils.encode(config));
    }

    private static void replace(Path path, String json) throws IOException {
        AtomicFiles.replace(path, temp -> Files.writeString(temp, json));
    }
}
