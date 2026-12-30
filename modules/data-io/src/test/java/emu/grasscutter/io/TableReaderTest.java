package emu.grasscutter.io;

import static org.junit.jupiter.api.Assertions.*;

import com.google.gson.Gson;
import com.google.gson.annotations.SerializedName;

import org.junit.jupiter.api.Test;
import org.junit.jupiter.api.io.TempDir;

import java.beans.ConstructorProperties;
import java.io.IOException;
import java.nio.file.*;
import java.util.*;

class TableReaderTest {
    @TempDir Path directory;
    private final TableReader reader = new TableReader(new Gson()::fromJson);

    enum Mode {
        FIRST(10),
        SECOND(11);
        private final int id;

        Mode(int id) {
            this.id = id;
        }
    }

    static class Row {
        long id = -1;
        long[] ids;
        List<Long> values;
        Map<Integer, Long> scores;
        Mode mode;
        String label;
    }

    static class ByConstructor {
        @SerializedName(value = "identifier", alternate = "key")
        final long id;

        final List<Integer> values;

        @ConstructorProperties({"id", "values"})
        private ByConstructor(long id, List<Integer> values) {
            this.id = id;
            this.values = values;
        }
    }

    private Path write(String name, String content) throws IOException {
        return Files.writeString(directory.resolve(name), content);
    }

    @Test
    void longIdsAreExactInCellsCollectionsAndNumericMapKeys() throws IOException {
        var path =
                write(
                        "ids.tsv",
                        "\uFEFFid\tids.1\tvalues.0\tscores.42\tmode\n"
                                + "9007199254740993\t 9007199254740993.0 \t-9.007199254740993E15"
                                + "\t9223372036854775806\t11\n"
                                + "1.9\t-2.1\t\t\tFIRST\n");
        var rows = reader.readTsv(path, Row.class);
        var first = rows.getFirst();
        assertEquals(9007199254740993L, first.id);
        assertArrayEquals(new long[] {0, 9007199254740993L}, first.ids);
        assertEquals(List.of(-9007199254740993L), first.values);
        assertEquals(Map.of(42, Long.MAX_VALUE - 1), first.scores);
        assertEquals(Mode.SECOND, first.mode);
        assertEquals(1L, rows.getLast().id);
        assertArrayEquals(new long[] {0, -2}, rows.getLast().ids);
        assertEquals(Mode.FIRST, rows.getLast().mode);
    }

    @Test
    void invalidSparseIndicesCannotAllocateHugeArraysOrLoseOtherFields() throws IOException {
        var path =
                write(
                        "bad.tsv",
                        "ids.2147483646\tids.-1\tids.1\tvalues.2147483647\tid\n1\t2\t3\t4\t5\n");
        var row = reader.readTsv(path, Row.class).getFirst();
        assertEquals(5L, row.id);
        assertArrayEquals(new long[] {0, 3}, row.ids);
        assertNull(row.values);
    }

    @Test
    void tsjUsesInjectedDecoderAndRetainsBadRowPositions() throws IOException {
        var path = write("rows.tsj", "\uFEFFid\tvalues\tlabel\nnope\t[]\tx\n\t[3,5]\t spaced \n");
        var rows = reader.readTsj(path, Row.class);
        assertNull(rows.getFirst());
        assertEquals(-1L, rows.getLast().id);
        assertEquals(List.of(3L, 5L), rows.getLast().values);
        assertEquals(" spaced ", rows.getLast().label);
        var other = new TableReader((text, type) -> List.of(17L));
        assertEquals(
                List.of(17L),
                other.readTsj(write("other.tsj", "values\n[]\n"), Row.class).getFirst().values);
    }

    @Test
    void constructorModeBindsEachHeaderSeparatelyAndPreservesFileOrder() throws IOException {
        var first = write("first.tsj", "\uFEFFkey\tvalues\n9007199254740993\t[2]\n");
        var second = write("second.tsj", "values\tidentifier\n[3]\t\n");
        var rows =
                reader.readTsjByConstructor(
                        ByConstructor.class,
                        first,
                        write("empty.tsj", ""),
                        directory.resolve("absent"),
                        second);
        assertEquals(9007199254740993L, rows.getFirst().getFirst().id);
        assertEquals(List.of(2), rows.getFirst().getFirst().values);
        assertTrue(rows.get(1).isEmpty());
        assertNull(rows.get(2));
        assertEquals(0, rows.getLast().getFirst().id);
        assertEquals(List.of(3), rows.getLast().getFirst().values);
    }

    @Test
    void splitKeepsInternalEmptyCellsAndConsumesSupplementaryCodePoints() {
        assertEquals(List.of("", "a", "", "b"), DelimitedText.split("\ta\t\tb\t", '\t'));
        assertEquals(List.of("a", "b"), DelimitedText.split("a🚀b", 0x1F680));
        assertTrue(DelimitedText.split("", ',').isEmpty());
    }
}
