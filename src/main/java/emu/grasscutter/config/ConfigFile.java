package emu.grasscutter.config;

import com.google.gson.JsonObject;

import emu.grasscutter.Grasscutter.ServerRunMode;
import emu.grasscutter.runtime.StartupPlan;
import emu.grasscutter.utils.AtomicFiles;
import emu.grasscutter.utils.JsonUtils;

import org.slf4j.LoggerFactory;

import java.io.IOException;
import java.nio.file.Files;
import java.nio.file.LinkOption;
import java.nio.file.Path;

/** Reads and migrates the same JSON document, without reloading the server's global state. */
public final class ConfigFile {
    private ConfigFile() {}

    public static ConfigContainer defaults(String mongoHost) {
        var defaults = new ConfigContainer();
        if (mongoHost != null && !mongoHost.isBlank()) {
            String uri = "mongodb://" + mongoHost + ":27017";
            defaults.databaseInfo.server.connectionUri = uri;
            defaults.databaseInfo.game.connectionUri = uri;
        }
        return defaults;
    }

    public static void initialize(Path path, StartupPlan.Mode mode) throws IOException {
        var settings = defaults(System.getenv("ASTAPS_DEFAULT_MONGO_HOST"));
        settings.server.runMode = ServerRunMode.valueOf(mode.name());
        create(path, settings);
    }

    public static void create(Path path, ConfigContainer config) throws IOException {
        var json = JsonUtils.encode(config);
        AtomicFiles.create(path, temp -> Files.writeString(temp, json));
    }

    public static synchronized ConfigContainer load(Path path) throws IOException {
        var source = ConfigDocument.read(path);
        var config = decode(source);
        if (!config.migrate()) return config;

        try {
            source.addProperty("version", config.version);
            ConfigDocument.fillMissing(source, JsonUtils.toJson(config).getAsJsonObject());
            replace(path, ConfigDocument.encode(source));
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

    private static ConfigContainer decode(JsonObject source) throws IOException {
        var config = JsonUtils.decode(source, ConfigContainer.class);
        if (config.server == null || config.server.runMode == null) {
            throw new IOException("Invalid server.runMode");
        }
        return config;
    }

    private static JsonObject existing(Path path, ConfigContainer config) throws IOException {
        if (config.version < 0 || config.version > ConfigContainer.version()) {
            throw new IOException("Unsupported configuration version");
        }
        if (Files.notExists(path, LinkOption.NOFOLLOW_LINKS)) return null;
        var original = ConfigDocument.read(path);
        if (original.get("version").getAsInt() > config.version) {
            throw new IOException("Cannot overwrite a newer configuration");
        }
        return original;
    }

    /** Preserve plugin-owned members, including those added to the file after startup. */
    public static synchronized void save(Path path, ConfigContainer config) throws IOException {
        var original = existing(path, config);
        if (original == null) {
            create(path, config);
            return;
        }
        var output = JsonUtils.toJson(config).getAsJsonObject();
        var previous = JsonUtils.toJson(decode(original)).getAsJsonObject();
        ConfigDocument.preserveUnknown(output, original, previous);
        replace(path, ConfigDocument.encode(output));
    }

    /** The console language command must not write stale in-memory values over other settings. */
    public static synchronized void saveLanguage(Path path, ConfigContainer config)
            throws IOException {
        var document = existing(path, config);
        if (document == null) {
            create(path, config);
            return;
        }
        decode(document);
        if (!document.has("language")) document.add("language", new JsonObject());
        if (!document.get("language").isJsonObject())
            throw new IOException("Invalid language settings");
        document.getAsJsonObject("language")
                .add("language", JsonUtils.toJson(config.language.language));
        replace(path, ConfigDocument.encode(document));
    }

    private static void replace(Path path, String json) throws IOException {
        AtomicFiles.replace(path, temp -> Files.writeString(temp, json));
    }
}
