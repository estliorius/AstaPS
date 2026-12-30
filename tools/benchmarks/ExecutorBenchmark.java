import com.sun.management.ThreadMXBean;
import emu.grasscutter.server.threading.ManagedThreadPoolExecutor;
import emu.grasscutter.server.threading.ThreadPoolConfig;
import emu.grasscutter.server.threading.ThreadPoolType;
import java.lang.management.ManagementFactory;
import java.util.Arrays;
import java.util.Locale;
import java.util.concurrent.ArrayBlockingQueue;
import java.util.concurrent.ThreadPoolExecutor;
import java.util.concurrent.TimeUnit;

/** Measures only the queue, dispatch and accounting cost of tiny managed tasks. */
public final class ExecutorBenchmark {
    private static final int TASKS = 100_000;
    private static final int WARMUPS = 3;
    private static final int RUNS = 7;

    public static void main(String[] args) throws Exception {
        var threads = ManagementFactory.getPlatformMXBean(ThreadMXBean.class);
        if (threads == null || !threads.isThreadAllocatedMemorySupported()) {
            throw new UnsupportedOperationException("Use a JDK with allocation tracking");
        }
        if (!threads.isThreadAllocatedMemoryEnabled())
            threads.setThreadAllocatedMemoryEnabled(true);

        var config =
                new ThreadPoolConfig(
                        "executor-benchmark",
                        ThreadPoolType.OTHER,
                        1,
                        1,
                        TASKS + 1,
                        1,
                        TimeUnit.MINUTES);
        var nanos = new long[RUNS];
        var bytes = new long[RUNS];
        for (int run = -WARMUPS; run < RUNS; run++) {
            try (var executor =
                    new ManagedThreadPoolExecutor(
                            config,
                            new ArrayBlockingQueue<>(TASKS + 1),
                            Thread::new,
                            new ThreadPoolExecutor.AbortPolicy())) {
                long workerId = executor.submit(() -> Thread.currentThread().threadId()).get();
                // The two submitted markers surround the measured queue. Sample the worker
                // before shutdown so both allocation counters refer to live threads.
                var calls = new int[1];
                Runnable increment = () -> calls[0]++;
                long allocated = allocatedBytes(threads, workerId);
                long start = System.nanoTime();
                for (int i = 0; i < TASKS; i++) executor.execute(increment);
                executor.submit(() -> {}).get(1, TimeUnit.MINUTES);
                long duration = System.nanoTime() - start;
                if (run >= 0) {
                    nanos[run] = duration;
                    bytes[run] = allocatedBytes(threads, workerId) - allocated;
                }

                executor.shutdown();
                if (!executor.awaitTermination(1, TimeUnit.MINUTES)) {
                    executor.shutdownNow();
                    throw new AssertionError("Pool failed to drain");
                }
                var stats = executor.getStats();
                if (calls[0] != TASKS
                        || stats.submittedTasks() != TASKS + 2
                        || stats.startedTasks() != TASKS + 2
                        || stats.completedTasks() != TASKS + 2
                        || stats.rejectedTasks() != 0
                        || stats.failedTasks() != 0) {
                    throw new AssertionError("Incorrect task accounting");
                }
            }
        }
        Arrays.sort(nanos);
        Arrays.sort(bytes);
        System.out.printf(
                Locale.ROOT,
                "Time (ms): median %.1f, range %.1f to %.1f%n",
                nanos[RUNS / 2] / 1e6,
                nanos[0] / 1e6,
                nanos[RUNS - 1] / 1e6);
        System.out.printf(
                Locale.ROOT,
                "Producer + worker allocation (bytes/task): median %.1f, range %.1f to %.1f%n",
                bytes[RUNS / 2] / (double) TASKS,
                bytes[0] / (double) TASKS,
                bytes[RUNS - 1] / (double) TASKS);
    }

    private static long allocatedBytes(ThreadMXBean threads, long workerId) {
        long worker = threads.getThreadAllocatedBytes(workerId);
        long producer = threads.getCurrentThreadAllocatedBytes();
        if (worker < 0 || producer < 0) throw new AssertionError("Missing thread counters");
        return worker + producer;
    }
}
