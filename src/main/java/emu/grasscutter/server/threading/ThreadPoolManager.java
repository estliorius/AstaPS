package emu.grasscutter.server.threading;

import java.util.Collection;
import java.util.Comparator;
import java.util.List;
import java.util.Map;
import java.util.Optional;
import java.util.concurrent.ConcurrentHashMap;
import java.util.concurrent.ThreadPoolExecutor;
import java.util.concurrent.TimeUnit;

/** The registry every managed pool adds itself to, and the one place that judges their numbers. */
public final class ThreadPoolManager {
    /** A pool whose average task takes this long is treated as a bottleneck. */
    private static final long SLOW_TASK_MILLIS = 5_000L;

    private static final ThreadPoolManager INSTANCE = new ThreadPoolManager();

    private final Map<String, ManagedThreadPool> pools = new ConcurrentHashMap<>();

    private ThreadPoolManager() {}

    public static ThreadPoolManager getInstance() {
        return INSTANCE;
    }

    void register(ManagedThreadPool executor) {
        this.pools.put(executor.getConfig().name(), executor);
    }

    public Optional<ManagedThreadPool> get(String name) {
        return Optional.ofNullable(this.pools.get(name));
    }

    public Collection<ManagedThreadPool> getAll() {
        return this.pools.values();
    }

    public void shutdown(String name) {
        this.get(name).ifPresent(pool -> pool.asThreadPoolExecutor().shutdown());
    }

    public void shutdownNow(String name) {
        this.get(name).ifPresent(pool -> pool.asThreadPoolExecutor().shutdownNow());
    }

    public void shutdownAll() {
        this.pools.values().forEach(pool -> pool.asThreadPoolExecutor().shutdown());
    }

    public void shutdownAllNow() {
        this.pools.values().forEach(pool -> pool.asThreadPoolExecutor().shutdownNow());
    }

    /** Waits for every pool to terminate, with {@code timeout} covering all of them together. */
    public boolean awaitTermination(long timeout, TimeUnit unit) throws InterruptedException {
        long deadline = System.nanoTime() + unit.toNanos(timeout);
        for (ManagedThreadPool pool : this.pools.values()) {
            long remaining = deadline - System.nanoTime();
            if (remaining <= 0
                    || !pool.asThreadPoolExecutor()
                            .awaitTermination(remaining, TimeUnit.NANOSECONDS)) return false;
        }
        return true;
    }

    public void resize(String name, int corePoolSize, int maximumPoolSize) {
        this.get(name)
                .ifPresent(pool -> {
                    if (corePoolSize < 0 || maximumPoolSize <= 0 || maximumPoolSize < corePoolSize)
                        throw new IllegalArgumentException(
                                "Require 0 <= corePoolSize <= maximumPoolSize and a positive maximum");
                    var executor = pool.asThreadPoolExecutor();
                    // Both setters validate against the other limit. Preserve core <= max
                    // even between the two calls when shrinking below the previous core.
                    synchronized (executor) {
                        if (maximumPoolSize < executor.getCorePoolSize()) {
                            executor.setCorePoolSize(corePoolSize);
                            executor.setMaximumPoolSize(maximumPoolSize);
                        } else {
                            executor.setMaximumPoolSize(maximumPoolSize);
                            executor.setCorePoolSize(corePoolSize);
                        }
                    }
                });
    }

    public List<ThreadPoolSnapshot> snapshots() {
        return pools.values().stream()
                .map(this::snapshot)
                .sorted(Comparator.comparing(ThreadPoolSnapshot::name))
                .toList();
    }

    public ThreadPoolSnapshot snapshot(ManagedThreadPool pool) {
        ThreadPoolExecutor executor = pool.asThreadPoolExecutor();
        var stats = pool.getStats();
        int remainingCapacity = executor.getQueue().remainingCapacity();
        int queueSize = executor.getQueue().size();
        int queueCapacity =
                remainingCapacity == Integer.MAX_VALUE ? -1 : queueSize + remainingCapacity;
        // Read each live counter once: the verdict should describe the numbers we return.
        int core = executor.getCorePoolSize();
        int max = executor.getMaximumPoolSize();
        int active = executor.getActiveCount();
        long rejected = stats.rejectedTasks();
        long failed = stats.failedTasks();
        long average = stats.averageExecutionMillis();
        double ratio = queueCapacity <= 0 ? 0D : (double) queueSize / queueCapacity;
        ThreadPoolHealth health;
        ThreadPoolDiagnosis diagnosis;
        if (rejected > 0) {
            health = ThreadPoolHealth.DANGER;
            diagnosis = ThreadPoolDiagnosis.REJECTED_TASKS;
        } else if (average >= SLOW_TASK_MILLIS) {
            health = ThreadPoolHealth.DANGER;
            diagnosis = ThreadPoolDiagnosis.SLOW_TASKS;
        } else if (ratio >= 0.7D) {
            health = ratio >= 0.9D ? ThreadPoolHealth.DANGER : ThreadPoolHealth.WARNING;
            diagnosis = ThreadPoolDiagnosis.QUEUE_BACKLOG;
        } else if (active >= max) {
            health = ThreadPoolHealth.WARNING;
            diagnosis = ThreadPoolDiagnosis.THREADS_SATURATED;
        } else if (failed > 0) {
            health = ThreadPoolHealth.WARNING;
            diagnosis = ThreadPoolDiagnosis.FAILING_TASKS;
        } else if (ratio >= 0.4D || (active > 0 && active >= core)) {
            health = ThreadPoolHealth.BUSY;
            diagnosis = ThreadPoolDiagnosis.ELEVATED_LOAD;
        } else {
            health = ThreadPoolHealth.NORMAL;
            diagnosis = ThreadPoolDiagnosis.NONE;
        }
        return new ThreadPoolSnapshot(
                pool.getConfig().name(),
                pool.getConfig().type(),
                pool.getCreatedAtMillis(),
                lifecycle(executor),
                core,
                max,
                executor.getPoolSize(),
                active,
                queueSize,
                queueCapacity,
                stats.completedTasks(),
                stats.submittedTasks(),
                failed,
                rejected,
                average,
                stats.maxExecutionMillis(),
                health,
                diagnosis);
    }

    private static String lifecycle(ThreadPoolExecutor executor) {
        if (executor.isTerminated()) return "TERMINATED";
        if (executor.isTerminating()) return "TERMINATING";
        if (executor.isShutdown()) return "SHUTDOWN";
        return "RUNNING";
    }
}
