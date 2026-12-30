package emu.grasscutter.server.threading;

import java.util.Comparator;
import java.util.List;
import java.util.Objects;
import java.util.concurrent.atomic.AtomicLong;
import java.util.concurrent.atomic.AtomicReferenceArray;
import java.util.stream.IntStream;

/**
 * Per-pool task counters, written from the pool's own threads and read by status readouts.
 *
 * <p>Every counter is atomic rather than guarded by a lock: these are written on the hot path of
 * every submit and every completion, and a status readout that sees a slightly stale count is
 * harmless where contention on a shared lock would not be.
 */
public final class ThreadPoolStats {
    private static final int SLOW_TASK_LIMIT = 10;

    private final AtomicLong submittedTasks = new AtomicLong();
    private final AtomicLong startedTasks = new AtomicLong();
    private final AtomicLong completedTasks = new AtomicLong();
    private final AtomicLong failedTasks = new AtomicLong();
    private final AtomicLong rejectedTasks = new AtomicLong();
    private final AtomicLong totalExecutionNanos = new AtomicLong();
    private final AtomicLong maxExecutionNanos = new AtomicLong();
    // Retain the last twenty completions, with constant time and space per update.
    private final AtomicReferenceArray<SlowTask> recent =
            new AtomicReferenceArray<>(SLOW_TASK_LIMIT * 2);

    void recordSubmitted() {
        this.submittedTasks.incrementAndGet();
    }

    void recordStarted() {
        this.startedTasks.incrementAndGet();
    }

    void recordRejected() {
        this.rejectedTasks.incrementAndGet();
    }

    void recordCompleted(long nanos, boolean failed) {
        long index = this.completedTasks.getAndIncrement();
        if (failed) this.failedTasks.incrementAndGet();
        this.totalExecutionNanos.addAndGet(nanos);
        this.maxExecutionNanos.accumulateAndGet(nanos, Math::max);
        this.recent.set(
                Math.floorMod(index, this.recent.length()),
                new SlowTask(System.currentTimeMillis(), nanos, failed));
    }

    public long submittedTasks() {
        return this.submittedTasks.get();
    }

    public long startedTasks() {
        return this.startedTasks.get();
    }

    public long completedTasks() {
        return this.completedTasks.get();
    }

    public long failedTasks() {
        return this.failedTasks.get();
    }

    public long rejectedTasks() {
        return this.rejectedTasks.get();
    }

    public long averageExecutionMillis() {
        long completed = this.completedTasks.get();
        return completed == 0 ? 0 : this.totalExecutionNanos.get() / completed / 1_000_000L;
    }

    public long maxExecutionMillis() {
        return this.maxExecutionNanos.get() / 1_000_000L;
    }

    public List<SlowTask> slowestTasks() {
        return IntStream.range(0, recent.length())
                .mapToObj(recent::get)
                .filter(Objects::nonNull)
                .sorted(Comparator.comparingLong(SlowTask::executionNanos).reversed())
                .limit(SLOW_TASK_LIMIT)
                .toList();
    }

    public record SlowTask(long completedAtMillis, long executionNanos, boolean failed) {
        public long executionMillis() {
            return this.executionNanos / 1_000_000L;
        }
    }
}
