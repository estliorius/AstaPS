package emu.grasscutter.game.drop;

import com.sun.management.ThreadMXBean;
import java.lang.management.ManagementFactory;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.Arrays;
import java.util.Locale;
import java.util.Map;
import java.util.TreeMap;

/** Compare validation of the same checked-in snapshot against two server builds. */
public final class GraphBenchmark {
    private static final int WARMUPS = 3;
    private static final int RUNS = 7;

    public static void main(String[] args) throws Exception {
        if (args.length != 1) throw new IllegalArgumentException("Expected an output report path");
        var threads = ManagementFactory.getPlatformMXBean(ThreadMXBean.class);
        if (threads == null || !threads.isThreadAllocatedMemorySupported()) {
            throw new UnsupportedOperationException("Use a JDK with allocation tracking");
        }
        if (!threads.isThreadAllocatedMemoryEnabled()) threads.setThreadAllocatedMemoryEnabled(true);
        long[] nanos = new long[RUNS];
        long[] bytes = new long[RUNS];
        Map<String, YamlLootTables.SafetyReport> first = null;
        for (int run = -WARMUPS; run < RUNS; run++) {
            long before = threads.getCurrentThreadAllocatedBytes();
            long start = System.nanoTime();
            var reports = NativeDropGraphFixture.load().verify();
            long elapsed = System.nanoTime() - start;
            long allocated = threads.getCurrentThreadAllocatedBytes() - before;
            if (reports.size() != 16895) throw new AssertionError("Incomplete reports");
            if (first == null) first = reports;
            if (!first.equals(reports)) throw new AssertionError("Inconsistent reports");
            System.out.printf(
                    Locale.ROOT,
                    "Run %d: %.1f ms, %.1f MiB%n",
                    run,
                    elapsed / 1e6,
                    allocated / 1048576.0);
            if (run >= 0) {
                nanos[run] = elapsed;
                bytes[run] = allocated;
            }
        }
        // Sort outside the timed interval so reports from different processes can be compared.
        try (var out = Files.newBufferedWriter(Path.of(args[0]))) {
            for (var entry : new TreeMap<>(first).entrySet()) {
                out.write(entry.getKey() + "=" + entry.getValue());
                out.newLine();
            }
        }
        Arrays.sort(nanos);
        Arrays.sort(bytes);
        System.out.printf(
                Locale.ROOT,
                "%d reports, median %.1f ms, %.1f MiB allocated on validation thread%n",
                first.size(),
                nanos[RUNS / 2] / 1e6,
                bytes[RUNS / 2] / 1048576.0);
    }
}
