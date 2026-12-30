package emu.grasscutter;

import emu.grasscutter.server.threading.*;

import org.slf4j.Logger;

import java.util.Locale;
import java.util.concurrent.ScheduledExecutorService;
import java.util.concurrent.TimeUnit;

/** The owner of the periodic log output. No monitoring threads start on class load. */
final class RuntimeMonitor implements AutoCloseable {
    private final Logger logger;

    RuntimeMonitor(Logger logger) {
        this.logger = logger;
    }

    @Override
    public void close() {
        if (runtimeMonitor != null) runtimeMonitor.shutdownNow();
    }

    /**
     * How often the status readout is logged. Short enough to catch a backlog, long enough to
     * ignore.
     */
    private static final long MONITOR_INTERVAL_MINUTES = 3;

    /** The last status verdict printed, so an unchanged one is not repeated at INFO. */
    private volatile String lastReportedVerdict;

    private ScheduledExecutorService runtimeMonitor;

    /**
     * Logs CPU, memory and every managed thread pool on a fixed interval.
     *
     * <p>The numbers exist whether or not anyone looks at them; printing them periodically is what
     * makes a queue backing up visible before it turns into players being refused at login.
     */
    void start() {
        if (runtimeMonitor != null) return;

        var config =
                ThreadPoolConfigResolver.resolve(
                        "RUNTIME_MONITOR", ThreadPoolType.SCHEDULER, 1, 1, 0, 60);
        runtimeMonitor =
                new ManagedScheduledThreadPoolExecutor(
                        config,
                        runnable -> {
                            var thread = new Thread(runnable, "runtime-monitor");
                            thread.setDaemon(true);
                            return thread;
                        });
        runtimeMonitor.scheduleAtFixedRate(
                this::logRuntimeStatus,
                MONITOR_INTERVAL_MINUTES,
                MONITOR_INTERVAL_MINUTES,
                TimeUnit.MINUTES);
    }

    /** One pass of the status readout. */
    void logRuntimeStatus() {
        try {
            var runtime = ServerRuntimeSnapshot.collect();
            var pools = ThreadPoolManager.getInstance().snapshots();
            var health = ServerHealthSnapshot.from(runtime, pools);

            // Twenty-two lines every three minutes buries everything else in the console, and
            // a healthy server repeats the same twenty-two lines forever. Say it out loud only
            // when the verdict actually changes; otherwise it is still there at debug.
            var verdict =
                    health.health()
                            + "/"
                            + health.bottleneck()
                            + "/"
                            + health.diagnosisText()
                            + "/"
                            + pools.stream()
                                    .map(pool -> pool.name() + ":" + pool.health())
                                    .toList();
            var changed = !verdict.equals(lastReportedVerdict);
            lastReportedVerdict = verdict;
            if (!changed && !logger.isDebugEnabled()) return;

            log(
                    changed,
                    """
                    ---------------------------- server status ----------------------------
                    health:      {}
                    CPU:         process {} / system {}
                    JVM memory:  {}MB / {}MB ({})
                    host memory: {}MB / {}MB ({})
                    started:     {}
                    sampled:     {}
                    uptime:      {}
                    GC:          {} collections / {} ms
                    bottleneck:  {}
                    diagnosis:   {}
                    suggestion:  {}\
                    """,
                    health.health(),
                    formatPercent(runtime.processCpuLoad()),
                    formatPercent(runtime.systemCpuLoad()),
                    runtime.usedJvmMemory() / 1024 / 1024,
                    runtime.maxJvmMemory() / 1024 / 1024,
                    formatPercent(health.jvmMemoryUsage()),
                    usedSystemMemoryMegabytes(runtime),
                    runtime.totalSystemMemory() / 1024 / 1024,
                    formatPercent(health.systemMemoryUsage()),
                    runtime.startedAtText(),
                    runtime.sampledAtText(),
                    runtime.uptimeText(),
                    runtime.gcCount(),
                    runtime.gcTimeMillis(),
                    health.bottleneck(),
                    health.diagnosisText(),
                    health.suggestion());

            pools.forEach(pool -> logThreadPool(pool, changed));
            log(changed, "-----------------------------------------------------------------------");
        } catch (Throwable t) {
            // A monitor that kills its own schedule by throwing is worse than no monitor:
            // scheduleAtFixedRate cancels the task on the first exception and never says so.
            logger.warn("Failed to log the server status.", t);
        }
    }

    private static long usedSystemMemoryMegabytes(ServerRuntimeSnapshot runtime) {
        if (runtime.totalSystemMemory() < 0 || runtime.freeSystemMemory() < 0) return -1L;
        return (runtime.totalSystemMemory() - runtime.freeSystemMemory()) / 1024 / 1024;
    }

    /** Negative means the figure was not available, not that it was zero. */
    private static String formatPercent(double value) {
        return value < 0 ? "sampling" : String.format(Locale.ROOT, "%.2f%%", value * 100D);
    }

    private static String formatCapacity(int capacity) {
        return capacity < 0 ? "unbounded" : Integer.toString(capacity);
    }

    /** Logs at INFO when this readout says something new, and at DEBUG when it repeats. */
    private void log(boolean newsworthy, String format, Object... args) {
        if (newsworthy) {
            logger.info(format, args);
        } else {
            logger.debug(format, args);
        }
    }

    private void logThreadPool(ThreadPoolSnapshot snapshot, boolean newsworthy) {
        log(
                newsworthy,
                """
                pool {}
                  type {} / health {} / {}
                  threads: active {} / live {} / core {} / max {}
                  queue:   {} / {}
                  tasks:   submitted {} / completed {} / failed {} / rejected {}
                  timing:  average {}ms / longest {}ms
                  {}\
                """,
                snapshot.name(),
                snapshot.type(),
                snapshot.health(),
                snapshot.lifecycleState(),
                snapshot.activeCount(),
                snapshot.currentPoolSize(),
                snapshot.corePoolSize(),
                snapshot.maximumPoolSize(),
                snapshot.queueSize(),
                formatCapacity(snapshot.queueCapacity()),
                snapshot.submittedTaskCount(),
                snapshot.completedTaskCount(),
                snapshot.failedTaskCount(),
                snapshot.rejectedTaskCount(),
                snapshot.averageExecutionMillis(),
                snapshot.maxExecutionMillis(),
                snapshot.diagnosisText());
    }
}
