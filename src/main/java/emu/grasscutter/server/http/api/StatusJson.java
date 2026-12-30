package emu.grasscutter.server.http.api;

import static emu.grasscutter.server.http.api.ApiHandler.SUCCESS_RET_CODE;

import emu.grasscutter.runtime.ServerLifecycle;
import emu.grasscutter.server.telemetry.TickSnapshot;
import emu.grasscutter.server.threading.JvmDeadlockSnapshot;
import emu.grasscutter.server.threading.ServerHealthSnapshot;
import emu.grasscutter.server.threading.ThreadPoolHealth;
import emu.grasscutter.server.threading.ThreadPoolSnapshot;

import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;

/** Keeps the public status document independent of the internal probe and metrics schemas. */
final class StatusJson {
    private StatusJson() {}

    static Map<String, Object> from(ServerMonitor.Sample sample, ServerLifecycle.Snapshot startup) {
        var checks = sample.checks();
        var runtime = checks.host().runtime();
        var deadlock = checks.host().deadlock();
        var pools = sample.pools();
        var health = ServerHealthSnapshot.from(runtime, pools);
        var tick = checks.tick();

        var game = new LinkedHashMap<String, Object>();
        game.put("players", sample.players());
        game.put("maxPlayers", sample.maxPlayers());
        game.put("gameVersion", sample.gameVersion());
        game.put("uptime", runtime.uptimeText());
        game.put("startedAt", runtime.startedAtText());
        game.put("tick", tick);
        game.put("logicPendingTasks", sample.logicPendingTasks());

        var jvm = new LinkedHashMap<String, Object>();
        jvm.put("processCpuLoad", runtime.processCpuLoad());
        jvm.put("usedMemoryBytes", runtime.usedJvmMemory());
        jvm.put("maxMemoryBytes", runtime.maxJvmMemory());
        jvm.put("memoryUsage", health.jvmMemoryUsage());
        jvm.put("gcCount", runtime.gcCount());
        jvm.put("gcTimeMillis", runtime.gcTimeMillis());
        jvm.put("deadlock", deadlockJson(deadlock));

        var system = new LinkedHashMap<String, Object>();
        system.put("arch", System.getProperty("os.arch"));
        system.put("name", System.getProperty("os.name"));
        system.put("systemCpuLoad", runtime.systemCpuLoad());
        system.put("totalMemoryBytes", runtime.totalSystemMemory());
        system.put("freeMemoryBytes", runtime.freeSystemMemory());
        system.put("memoryUsage", health.systemMemoryUsage());

        var response = new LinkedHashMap<String, Object>();
        response.put("retcode", SUCCESS_RET_CODE);
        response.put("health", health.health().name());
        response.put("bottleneck", health.bottleneck());
        response.put("diagnosis", health.diagnosisText());
        // Stable key for clients that show the diagnosis in another language.
        response.put("diagnosisCode", health.diagnosis().name());
        response.put("suggestion", health.suggestion());
        response.put("game", game);
        response.put("jvm", jvm);
        response.put("system", system);
        response.put("threadPools", poolsJson(pools));
        var lifecycle = new LinkedHashMap<String, Object>();
        lifecycle.put("phase", startup.phase().name());
        if (!startup.step().isEmpty()) lifecycle.put("currentStage", startup.step());
        lifecycle.put("completedStages", startup.timings());
        lifecycle.put(
                "startupMillis",
                startup.timings().stream().mapToLong(ServerLifecycle.Timing::millis).sum());
        response.put("lifecycle", lifecycle);
        applyTickHealth(
                response,
                checks.gamePresent(),
                tick.completedCount(),
                tick.ageMillis(),
                runtime.uptimeMillis(),
                checks.tickRateMs());
        applyDeadlockHealth(response, deadlock);
        return response;
    }

    static void applyTickHealth(
            Map<String, Object> response,
            boolean hasGameServer,
            long completedCount,
            long ageMillis,
            long uptimeMillis,
            int tickRateMs) {
        if (!hasGameServer
                || "JVM_DEADLOCK".equals(response.get("bottleneck"))
                || !TickSnapshot.isStalled(completedCount, ageMillis, uptimeMillis, tickRateMs))
            return;

        response.put("health", ThreadPoolHealth.DANGER.name());
        response.put("bottleneck", "GAME_TICK_STALLED");
        response.put("diagnosis", "No game tick has completed within the liveness threshold.");
        response.put("diagnosisCode", "GAME_TICK_STALLED");
        response.put(
                "suggestion", "Capture a thread dump and inspect the game tick and logic queue.");
    }

    static void applyDeadlockHealth(Map<String, Object> response, JvmDeadlockSnapshot deadlock) {
        if (deadlock.status() == JvmDeadlockSnapshot.Status.DEADLOCK) {
            response.put("health", ThreadPoolHealth.DANGER.name());
            response.put("bottleneck", "JVM_DEADLOCK");
            response.put("diagnosis", "JVM lock cycle detected; game processing may be stalled.");
            response.put("diagnosisCode", "JVM_DEADLOCK");
            response.put(
                    "suggestion", "Capture a thread dump and correct the conflicting lock order.");
        } else if (deadlock.status() == JvmDeadlockSnapshot.Status.UNKNOWN
                && (ThreadPoolHealth.NORMAL.name().equals(response.get("health"))
                        || ThreadPoolHealth.BUSY.name().equals(response.get("health")))) {
            response.put("health", ThreadPoolHealth.WARNING.name());
            response.put("bottleneck", "JVM_DEADLOCK_CHECK");
            response.put("diagnosis", "JVM deadlock detection is incomplete or unavailable.");
            response.put("diagnosisCode", "JVM_DEADLOCK_CHECK");
            response.put(
                    "suggestion", "Check the JVM monitoring capability and inspect a thread dump.");
        }
    }

    private static Map<String, Object> deadlockJson(JvmDeadlockSnapshot deadlock) {
        var entry = new LinkedHashMap<String, Object>();
        entry.put("status", deadlock.status().name());
        entry.put("detectionMode", deadlock.detectionMode());
        entry.put("threadCount", deadlock.threadCount());
        entry.put("threadNames", deadlock.threadNames());
        entry.put("reason", deadlock.reason());
        return entry;
    }

    private static List<Map<String, Object>> poolsJson(List<ThreadPoolSnapshot> pools) {
        return pools.stream()
                .map(pool -> {
                    var entry = new LinkedHashMap<String, Object>();
                    entry.put("name", pool.name());
                    entry.put("type", pool.type().name());
                    entry.put("health", pool.health().name());
                    entry.put("state", pool.lifecycleState());
                    entry.put("activeThreads", pool.activeCount());
                    entry.put("poolSize", pool.currentPoolSize());
                    entry.put("maxThreads", pool.maximumPoolSize());
                    entry.put("queueSize", pool.queueSize());
                    // -1 means unbounded.
                    entry.put("queueCapacity", pool.queueCapacity());
                    entry.put("submitted", pool.submittedTaskCount());
                    entry.put("completed", pool.completedTaskCount());
                    entry.put("failed", pool.failedTaskCount());
                    entry.put("rejected", pool.rejectedTaskCount());
                    entry.put("averageMillis", pool.averageExecutionMillis());
                    entry.put("maxMillis", pool.maxExecutionMillis());
                    entry.put("diagnosis", pool.diagnosisText());
                    return (Map<String, Object>) entry;
                })
                .toList();
    }
}
