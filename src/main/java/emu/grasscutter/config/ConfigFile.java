package emu.grasscutter.config;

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
