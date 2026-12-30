package emu.grasscutter.server.http.api;

import emu.grasscutter.runtime.ServerLifecycle;
import emu.grasscutter.runtime.ServerLifecycle.Phase;
import emu.grasscutter.server.telemetry.HostSampler.HostSample;
import emu.grasscutter.server.telemetry.TickSnapshot;
import emu.grasscutter.server.threading.JvmDeadlockSnapshot;
import emu.grasscutter.server.threading.JvmDeadlockSnapshot.Status;
import emu.grasscutter.server.threading.ServerRuntimeSnapshot;
import emu.grasscutter.server.threading.ThreadPoolDiagnosis;
import emu.grasscutter.server.threading.ThreadPoolHealth;
import emu.grasscutter.server.threading.ThreadPoolSnapshot;
import emu.grasscutter.server.threading.ThreadPoolType;

import java.util.List;
import java.util.concurrent.atomic.AtomicInteger;

final class MonitorFixture implements ServerMonitor {
    volatile Phase state = Phase.READY;
    volatile Checks observation = dispatch();
    volatile Runnable duringRead = () -> {};
    final AtomicInteger readings = new AtomicInteger();

    @Override
    public ServerLifecycle.Snapshot startup() {
        return new ServerLifecycle.Snapshot(
                state,
                state == Phase.STARTING ? "SERVICES" : "",
                List.of(
                        new ServerLifecycle.Timing("COMMANDS", 7),
                        new ServerLifecycle.Timing("DATABASE", 13)));
    }

    @Override
    public Checks checks() {
        readings.incrementAndGet();
        duringRead.run();
        return observation;
    }

    @Override
    public Sample sample() {
        return new Sample(checks(), 0, 42, "version", -1, List.of());
    }

    static HostSample host(Status status, long uptime) {
        var runtime =
                new ServerRuntimeSnapshot(1, 0, uptime, -1, -1, 200, 1000, 300, 100, 1024, 7, 1250);
        var locks =
                new JvmDeadlockSnapshot(
                        status,
                        "probe",
                        status == Status.DEADLOCK ? 2 : 0,
                        status == Status.DEADLOCK ? List.of("sensitive-name") : List.of(),
                        "sensitive-detail");
        return new HostSample(runtime, locks);
    }

    static ThreadPoolSnapshot pool(String name, int active, int queued) {
        return new ThreadPoolSnapshot(
                name,
                ThreadPoolType.GAME,
                0,
                "RUNNING",
                2,
                4,
                4,
                active,
                queued,
                10,
                0,
                0,
                0,
                0,
                0,
                0,
                ThreadPoolHealth.NORMAL,
                ThreadPoolDiagnosis.NONE);
    }

    static Checks dispatch() {
        return new Checks(
                host(Status.CLEAR, 300_000), false, false, false, false, TickSnapshot.ABSENT, 200);
    }

    static Checks game(long ageMillis, boolean databaseDown) {
        return new Checks(
                host(Status.CLEAR, 300_000),
                true,
                databaseDown,
                true,
                true,
                new TickSnapshot(12, 1000, ageMillis, 20, 25),
                200);
    }
}
