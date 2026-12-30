package emu.grasscutter.utils.lang;

import emu.grasscutter.database.DatabaseHelper;
import emu.grasscutter.utils.FileUtils;
import it.unimi.dsi.fastutil.ints.Int2ObjectOpenHashMap;
import java.nio.file.Files;
import java.nio.file.Path;
import java.time.Duration;
import java.util.concurrent.RejectedExecutionException;

/** Runs against the final server JAR in a fresh JVM without JUnit's server bootstrap. */
public final class StandaloneStartupProbe {
    public static void main(String[] args) throws Exception {
        var rows = new Int2ObjectOpenHashMap<Language.TextStrings>();
        rows.put(1, new Language.TextStrings("sample"));
        var cache = Files.createTempFile("cache-probe-", ".bin");
        try {
            Language.saveTextMapsCache(cache, rows);
            if (!"sample".equals(Language.loadTextMapsCache(cache).get(1).get(0))) {
                throw new AssertionError("Cannot load standalone text cache");
            }
        } finally {
            Files.deleteIfExists(cache);
        }
        if (!"zh-CN".equals(Language.getLanguage("zh-CN").getLanguageCode())) {
            throw new AssertionError("Missing bundled translation");
        }
        var defaults = FileUtils.getPathsFromResource("/defaults/data/");
        if (defaults == null || defaults.isEmpty()) throw new AssertionError("No bundled defaults");
        var again = FileUtils.getPathsFromResource("/defaults/data/");
        if (again == null || defaults.size() != again.size()) {
            throw new AssertionError("Cannot reuse the mounted JAR");
        }
        // This fresh JVM has never opened a writer or datastore. Neither sampling nor
        // shutting down an unused service may bootstrap the application or permit late writes.
        if (DatabaseHelper.writerSnapshot().isPresent()
                || !DatabaseHelper.shutdownWriters(Duration.ZERO).completed()
                || DatabaseHelper.writerSnapshot().isPresent()) {
            throw new AssertionError("Idle shutdown initialized database writers");
        }
        try {
            DatabaseHelper.getEventExecutor();
            throw new AssertionError("Database writers reopened after shutdown");
        } catch (RejectedExecutionException expected) {
            // Admission is permanently closed.
        }
        try (var files = Files.list(Path.of("."))) {
            if (files.findAny().isPresent()) {
                throw new AssertionError("A standalone utility created runtime files");
            }
        }
    }
}
