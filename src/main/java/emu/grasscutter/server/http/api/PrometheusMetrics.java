package emu.grasscutter.server.http.api;

import emu.grasscutter.database.DatabaseWriterManager;
import emu.grasscutter.server.threading.JvmDeadlockSnapshot.Status;
import emu.grasscutter.server.threading.ThreadPoolSnapshot;
import emu.grasscutter.server.threading.ThreadPoolType;

import java.util.EnumMap;
import java.util.List;
import java.util.Optional;
import java.util.function.ToLongFunction;

/**
 * Prometheus text exposition 0.0.4. Only a fixed enum can contribute a label. Pool names,
 * diagnostics, account data, thread names and exception messages never enter this output.
 */
final class PrometheusMetrics {
    private final StringBuilder text = new StringBuilder(2048);

    private PrometheusMetrics() {}

    static String render(
            ServerMonitor.Sample sample,
            boolean ready,
            Optional<DatabaseWriterManager.Snapshot> writer) {
        var metrics = new PrometheusMetrics();
        metrics.runtime(sample, ready);
        metrics.poolGauge("pool_active_threads", sample.pools(), ThreadPoolSnapshot::activeCount);
        metrics.poolGauge("pool_queued_tasks", sample.pools(), ThreadPoolSnapshot::queueSize);
        metrics.gauge("writer_snapshot_available", writer.isPresent() ? 1 : 0);
        writer.ifPresent(metrics::writer);
        return metrics.text.toString();
    }

    private void runtime(ServerMonitor.Sample sample, boolean ready) {
        var checks = sample.checks();
        var runtime = checks.host().runtime();
        gauge("ready", ready ? 1 : 0);
        gauge("database_watchdog_enabled", checks.watchdogEnabled() ? 1 : 0);
        if (checks.watchdogEnabled()) gauge("database_down", checks.databaseDown() ? 1 : 0);
        gauge("process_uptime_seconds", runtime.uptimeMillis() / 1000.0);
        gauge("process_cpu_ratio", runtime.processCpuLoad());
        gauge("jvm_memory_used_bytes", runtime.usedJvmMemory());
        gauge("jvm_memory_max_bytes", runtime.maxJvmMemory());
        counter("jvm_gc_collections_total", runtime.gcCount());
        counter("jvm_gc_duration_seconds_total", runtime.gcTimeMillis() / 1000.0);
        var deadlock = checks.host().deadlock();
        gauge("jvm_deadlock_check_available", deadlock.status() == Status.UNKNOWN ? 0 : 1);
        if (deadlock.status() != Status.UNKNOWN) {
            gauge("jvm_deadlocked_threads", deadlock.threadCount());
        }
        if (checks.gamePresent()) {
            var tick = checks.tick();
            gauge("players_online", sample.players());
            gauge("logic_queued_tasks", sample.logicPendingTasks());
            counter("game_ticks_total", tick.completedCount());
            if (tick.completedCount() > 0) {
                gauge("game_last_tick_age_seconds", tick.ageMillis() / 1000.0);
                gauge("game_last_tick_duration_seconds", tick.lastDurationMillis() / 1000.0);
            }
        }
    }

    private void writer(DatabaseWriterManager.Snapshot writer) {
        gauge("writer_accepting", writer.accepting() ? 1 : 0);
        gauge("writer_maintenance", writer.maintenance() ? 1 : 0);
        gauge("writer_async_running", writer.asyncRunning());
        gauge("writer_async_pending", writer.asyncPending());
        gauge("writer_synchronous_active", writer.synchronousActive());
        gauge("writer_ordered_successors", writer.orderedSuccessors());
        gauge("writer_ordered_capacity", writer.orderedCapacity());
        counter("writer_coalesced_saves_total", writer.coalescedSaves());
        counter("writer_caller_runs_total", writer.callerRuns());
    }

    private void poolGauge(
            String name, List<ThreadPoolSnapshot> pools, ToLongFunction<ThreadPoolSnapshot> read) {
        if (pools.isEmpty()) return;
        var totals = new EnumMap<ThreadPoolType, Long>(ThreadPoolType.class);
        for (var pool : pools) totals.merge(pool.type(), read.applyAsLong(pool), Long::sum);
        type(name, "gauge");
        totals.forEach((type, total) ->
                text.append("astaps_")
                        .append(name)
                        .append("{type=\"")
                        .append(type.name())
                        .append("\"} ")
                        .append(total)
                        .append('\n'));
    }

    private void gauge(String name, Number value) {
        scalar(name, "gauge", value);
    }

    private void counter(String name, Number value) {
        scalar(name, "counter", value);
    }

    private void scalar(String name, String kind, Number value) {
        // Skip unsupported observations such as a missing MXBean or the first tick's age.
        if (value.doubleValue() < 0 || !Double.isFinite(value.doubleValue())) return;
        type(name, kind);
        text.append("astaps_").append(name).append(' ').append(value).append('\n');
    }

    private void type(String name, String kind) {
        text.append("# TYPE astaps_").append(name).append(' ').append(kind).append('\n');
    }
}
