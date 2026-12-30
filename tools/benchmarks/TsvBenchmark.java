import com.sun.management.ThreadMXBean;
import emu.grasscutter.utils.TsvUtils;
import java.lang.management.ManagementFactory;
import java.nio.file.Files;
import java.util.Arrays;
import java.util.List;
import java.util.Locale;
import java.util.Map;

/** A standalone Java 21 workload for comparing two built server JARs on the same machine. */
public final class TsvBenchmark {
    private static final int ROWS = 20_000;
    private static final int WARMUPS = 3;
    private static final int RUNS = 7;

    public static final class Point {
        int x;
        int y;
    }

    public static final class Row {
        int id;
        String label;
        Point details;
        int[] values;
        boolean enabled;
        double scale;
        List<Point> points;
        Map<String, Integer> stats;
    }

    public static void main(String[] args) throws Exception {
        var threads = ManagementFactory.getPlatformMXBean(ThreadMXBean.class);
        if (threads == null || !threads.isThreadAllocatedMemorySupported()) {
            throw new UnsupportedOperationException("Use a JDK with allocation tracking");
        }
        if (!threads.isThreadAllocatedMemoryEnabled())
            threads.setThreadAllocatedMemoryEnabled(true);
        var table = Files.createTempFile("astaps-benchmark-", ".tsv");
        try {
            try (var out = Files.newBufferedWriter(table)) {
                out.write(
                        "id\tlabel\tdetails.x\tdetails.y\tvalues.0\tvalues.2\tenabled\tscale"
                                + "\tpoints.0.x\tpoints.0.y\tstats.a\tstats.b\n");
                for (int i = 0; i < ROWS; i++) {
                    out.write(i + "\trow" + i + "\t12.0\t8\t3\t5\ttrue\t1.5\t2\t3\t1\t6\n");
                }
            }

            var nanos = new long[RUNS];
            var bytes = new long[RUNS];
            for (int run = -WARMUPS; run < RUNS; run++) {
                long allocated = threads.getTotalThreadAllocatedBytes();
                long start = System.nanoTime();
                var rows = TsvUtils.loadTsvToListSetField(table, Row.class);
                long duration = System.nanoTime() - start;
                if (run >= 0) {
                    nanos[run] = duration;
                    bytes[run] = threads.getTotalThreadAllocatedBytes() - allocated;
                }
                verify(rows);
            }
            report("Time (ms)", nanos, 1_000_000D);
            report("JVM-wide allocation (MiB)", bytes, 1_048_576D);
        } finally {
            Files.deleteIfExists(table);
        }
    }

    private static void report(String label, long[] samples, double divisor) {
        Arrays.sort(samples);
        System.out.printf(
                Locale.ROOT,
                "%s: median %.1f, range %.1f to %.1f%n",
                label,
                samples[RUNS / 2] / divisor,
                samples[0] / divisor,
                samples[RUNS - 1] / divisor);
    }

    private static void verify(List<Row> rows) {
        if (rows.size() != ROWS) throw new AssertionError("Wrong row count");
        for (int i = 0; i < ROWS; i++) {
            var row = rows.get(i);
            if (row.id != i
                    || !row.label.equals("row" + i)
                    || row.details.x != 12
                    || row.details.y != 8
                    || !Arrays.equals(row.values, new int[] {3, 0, 5})
                    || !row.enabled
                    || row.scale != 1.5
                    || row.points.getFirst().x != 2
                    || row.points.getFirst().y != 3
                    || row.stats.get("a") != 1
                    || row.stats.get("b") != 6) {
                throw new AssertionError("Invalid row " + i);
            }
        }
    }
}
