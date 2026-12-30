package emu.grasscutter.utils.lang;

import static org.junit.jupiter.api.Assertions.*;

import emu.grasscutter.utils.AtomicFiles;
import emu.grasscutter.utils.lang.Language.TextStrings;
import it.unimi.dsi.fastutil.ints.*;
import java.io.*;
import java.nio.file.Files;
import java.nio.file.Path;
import java.nio.file.attribute.FileTime;
import org.junit.jupiter.api.Test;
import org.junit.jupiter.api.io.TempDir;

class TextMapCacheFileTest {
    @TempDir Path directory;

    @Test
    void interruptedWriteRetainsOldContentsAndRemovesTemporaryFiles() throws IOException {
        var cache = Files.writeString(directory.resolve("cached"), "old");
        assertThrows(
                IOException.class,
                () ->
                        AtomicFiles.replace(
                                cache,
                                temp -> {
                                    Files.writeString(temp, "incomplete");
                                    throw new IOException("simulated interruption");
                                }));
        assertEquals("old", Files.readString(cache));
        try (var files = Files.list(directory)) {
            assertEquals(1, files.count());
        }
    }

    @Test
    void existingBinaryFormatRoundTripsSharedRowsAndRejectsUnexpectedTypes() throws Exception {
        var cache = directory.resolve("cache");
        var rows = new Int2ObjectOpenHashMap<TextStrings>();
        var text = new TextStrings("sample");
        rows.put(1, text);
        rows.put(-1, text);
        Language.saveTextMapsCache(cache, rows);
        var loaded = Language.loadTextMapsCache(cache);
        assertSame(loaded.get(1), loaded.get(-1));
        assertEquals("sample", loaded.get(1).get(0));

        int version;
        try (var input = new ObjectInputStream(Files.newInputStream(cache))) {
            version = input.readInt();
        }
        try (var output = new ObjectOutputStream(Files.newOutputStream(cache))) {
            output.writeInt(version);
            output.writeObject(new java.util.ArrayList<>());
        }
        assertThrows(InvalidClassException.class, () -> Language.loadTextMapsCache(cache));
    }

    @Test
    void cacheFreshnessIncludesDirectoryChangesAndRejectsEmptyDirectories() throws Exception {
        var cache = Files.createFile(directory.resolve("cache"));
        var tables = Files.createDirectory(directory.resolve("tables"));
        var older = FileTime.fromMillis(1_000_000);
        var stamp = FileTime.fromMillis(2_000_000);
        Files.setLastModifiedTime(cache, stamp);
        Files.setLastModifiedTime(tables, older);
        assertFalse(Language.cacheIsNewer(cache, tables));
        var table = Files.createFile(tables.resolve("one.json"));
        Files.setLastModifiedTime(table, older);
        Files.setLastModifiedTime(tables, older);
        assertTrue(Language.cacheIsNewer(cache, tables));
        Files.setLastModifiedTime(table, stamp);
        assertFalse(Language.cacheIsNewer(cache, tables));
        Files.setLastModifiedTime(table, older);
        Files.setLastModifiedTime(tables, stamp);
        assertFalse(Language.cacheIsNewer(cache, tables));
    }

    @Test
    void compactJsonRetainsEscapesAndReadsOnlySelectedEntries() throws IOException {
        String json =
                """
                {"1":"left","2" : "right \\"quoted\\"","4294967295":"end","3":"skip"}
                """;
        try (var input = new BufferedReader(new StringReader(json))) {
            var rows = Language.readTextMap(input, IntSet.of(1, 2, -1));
            assertEquals(3, rows.size());
            assertEquals("left", rows.get(1));
            assertEquals("right \"quoted\"", rows.get(2));
            assertEquals("end", rows.get(-1));
        }
    }
}
