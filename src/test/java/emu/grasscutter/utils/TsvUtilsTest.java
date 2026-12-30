package emu.grasscutter.utils;

import static org.junit.jupiter.api.Assertions.*;

import com.google.gson.annotations.SerializedName;
import java.io.IOException;
import java.nio.file.*;
import java.util.*;
import org.junit.jupiter.api.Test;
import org.junit.jupiter.api.io.TempDir;

class TsvUtilsTest {
    @TempDir Path directory;

    static class Row {
        @SerializedName(value = "id", alternate = "key")
        int id = -1;

        String name = "default";
        int[] counts;
        boolean[] flags;
        List<Child> children;
        Map<String, Integer> scores;
        Map<String, List<Integer>> buckets;
        List<Map<String, String>> labels;
        String[] words;
        Child nested;
    }

    static class Child {
        int value;
    }

    @Test
    void nestedAndSparseColumnsKeepIndependentValuesAcrossParallelRows() throws IOException {
        var path = directory.resolve("nested.tsv");
        try (var out = Files.newBufferedWriter(path)) {
            out.write(
                    "key\tcounts.2\tflags.0\tchildren.1.value\tscores.test\tnested.value\tunused\n");
            for (int i = 0; i < 4096; i++) {
                out.write("%1$s\t%1$s.0\t%2$b\t%1$s\t%1$s\t%1$s\tx\n".formatted(i, i % 2 == 0));
            }
        }

        var rows = TsvUtils.loadTsvToListSetField(path, Row.class);
        assertEquals(4096, rows.size());
        for (int i = 0; i < rows.size(); i++) {
            var row = rows.get(i);
            assertEquals(i, row.id);
            assertArrayEquals(new int[] {0, 0, i}, row.counts);
            assertArrayEquals(new boolean[] {i % 2 == 0}, row.flags);
            assertNull(row.children.get(0));
            assertEquals(i, row.children.get(1).value);
            assertEquals(i, row.scores.get("test"));
            assertEquals(i, row.nested.value);
        }
    }

    @Test
    void typedCollectionsPreserveWhitespaceAndTolerateNumericFormats() throws IOException {
        var path =
                Files.writeString(
                        directory.resolve("collections.tsv"),
                        "buckets.a.0\tbuckets.a.1\tlabels.0.note\twords.1\n"
                                + " 42.0 \t-2E0\t spaced \t word \n"
                                + "1\t2\tother\t\n");
        var rows = TsvUtils.loadTsvToListSetField(path, Row.class);

        assertEquals(Map.of("a", List.of(42, -2)), rows.get(0).buckets);
        assertEquals(List.of(Map.of("note", " spaced ")), rows.get(0).labels);
        assertArrayEquals(new String[] {null, " word "}, rows.get(0).words);
        assertEquals(Map.of("a", List.of(1, 2)), rows.get(1).buckets);
        assertArrayEquals(new String[] {null, null}, rows.get(1).words);
    }

    @Test
    void duplicateColumnsUseLastNonEmptyCellAndShortRowsKeepDefaults() throws IOException {
        var path =
                Files.writeString(
                        directory.resolve("rows.tsv"),
                        "id\tname\tname\n1\tfirst\tsecond\n2\tkept\t\n3\n\tblank id\t\n");
        var rows = TsvUtils.loadTsvToListSetField(path, Row.class);
        assertEquals(
                List.of("second", "kept", "default", "blank id"),
                rows.stream().map(row -> row.name).toList());
        assertEquals(-1, rows.get(3).id);
    }

    @Test
    void tsjLeadingTabsDoNotShiftSubsequentFields() throws IOException {
        var path = Files.writeString(directory.resolve("rows.tsj"), "id\tname\n\tlabel\n");
        var row = TsvUtils.loadTsjToListSetField(path, Row.class).getFirst();
        assertEquals(-1, row.id);
        assertEquals("label", row.name);
    }

    @Test
    void emptyFilesHaveNoRows() throws IOException {
        var path = Files.createFile(directory.resolve("empty"));
        assertTrue(TsvUtils.loadTsvToListSetField(path, Row.class).isEmpty());
        assertTrue(TsvUtils.loadTsjToListSetField(path, Row.class).isEmpty());
    }
}
