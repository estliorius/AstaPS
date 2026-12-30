package emu.grasscutter.server.http.api;

import emu.grasscutter.runtime.ServerLifecycle;
import emu.grasscutter.server.telemetry.HostSampler.HostSample;
import emu.grasscutter.server.telemetry.TickSnapshot;
import emu.grasscutter.server.threading.JvmDeadlockSnapshot;
import emu.grasscutter.server.threading.ThreadPoolSnapshot;

import java.util.List;

/** Immutable observations shared by the status document, admission probes and metrics. */
interface ServerMonitor {
    enum Probe {
        LIVE,
        READY,
        NEW,
        STARTING,
        STOPPING,
        STOPPED,
        FAILED,
        DATABASE_DOWN,
        JVM_DEADLOCK,
        GAME_UNAVAILABLE,
        WAITING_FOR_TICK,
        GAME_TICK_STALLED,
        UNAVAILABLE;

        boolean up() {
            return this == LIVE || this == READY;
        }
    }

    record Checks(
            HostSample host,
            boolean watchdogEnabled,
            boolean databaseDown,
            boolean gameExpected,
            boolean gamePresent,
            TickSnapshot tick,
            int tickRateMs) {
        Probe readiness() {
            if (host.deadlock().status() == JvmDeadlockSnapshot.Status.DEADLOCK)
                return Probe.JVM_DEADLOCK;
            // The watchdog deliberately suspends ticks during a database outage.
            if (databaseDown) return Probe.DATABASE_DOWN;
            if (!gameExpected) return Probe.READY;
            if (!gamePresent) return Probe.GAME_UNAVAILABLE;
            if (TickSnapshot.isStalled(
                    tick.completedCount(),
                    tick.ageMillis(),
                    host.runtime().uptimeMillis(),
                    tickRateMs)) return Probe.GAME_TICK_STALLED;
            return tick.completedCount() > 0 ? Probe.READY : Probe.WAITING_FOR_TICK;
        }
    }

    record Sample(
            Checks checks,
            int players,
            int maxPlayers,
            String gameVersion,
            int logicPendingTasks,
            List<ThreadPoolSnapshot> pools) {
        public Sample {
            pools = List.copyOf(pools);
        }
    }

    ServerLifecycle.Snapshot startup();

    Checks checks();

    Sample sample();

    private Probe lifecycle() {
        return switch (startup().phase()) {
            case NEW -> Probe.NEW;
            case STARTING -> Probe.STARTING;
            case READY -> Probe.READY;
            case STOPPING -> Probe.STOPPING;
            case STOPPED -> Probe.STOPPED;
            case FAILED -> Probe.FAILED;
        };
    }

    /** External failures can make a process unready without requiring an orchestrator restart. */
    default Probe liveness() {
        var current = lifecycle();
        return current == Probe.STARTING || current == Probe.READY ? Probe.LIVE : current;
    }

    default Probe readiness() {
        var current = lifecycle();
        if (current != Probe.READY) return current;
        return readiness(checks());
    }

    /** Check the phase again after sampling, in case shutdown began during a host scan. */
    default Probe readiness(Checks checks) {
        var current = lifecycle();
        return current == Probe.READY ? checks.readiness() : current;
    }
}
