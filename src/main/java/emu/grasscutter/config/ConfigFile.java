package emu.grasscutter.config;

import emu.grasscutter.Grasscutter.ServerRunMode;
import emu.grasscutter.runtime.StartupPlan;
import emu.grasscutter.utils.AtomicFiles;
import emu.grasscutter.utils.JsonUtils;
import java.io.IOException;
import java.nio.file.Files;
import java.nio.file.Path;
import org.slf4j.LoggerFactory;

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

    public static ConfigContainer load(Path path) throws IOException {
        var source = ConfigDocument.read(path);
        var config = JsonUtils.decode(source, ConfigContainer.class);
        if (config.server == null || config.server.runMode == null) {
            throw new IOException("Invalid server.runMode");
        }
        if (!config.migrate()) return config;

        try {
            source.addProperty("version", config.version);
            ConfigDocument.fillMissing(source, JsonUtils.toJson(config).getAsJsonObject());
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
