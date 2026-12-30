package emu.grasscutter;

import java.io.IOException;
import java.util.Properties;

/** Build metadata is generated as a classpath resource, including for Gradle run and test. */
public final class BuildConfig {
    public static final String VERSION;
    public static final String GIT_HASH;
    public static final String BUILD_DATETIME;

    static {
        var metadata = new Properties();
        try (var stream =
                BuildConfig.class.getResourceAsStream("/META-INF/astaps-build.properties")) {
            if (stream != null) metadata.load(stream);
        } catch (IOException ignored) {
            // The server can still run from an IDE without packaged metadata.
        }
        VERSION = metadata.getProperty("version", "unknown");
        GIT_HASH = metadata.getProperty("gitHash", "GIT_NOT_FOUND");
        BUILD_DATETIME = metadata.getProperty("buildDatetime", "unknown");
    }

    private BuildConfig() {}
}
