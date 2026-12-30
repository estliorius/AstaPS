package emu.grasscutter.server.http.api;

import static emu.grasscutter.server.http.api.MonitorFixture.*;

import static org.junit.jupiter.api.Assertions.*;

import emu.grasscutter.runtime.ServerLifecycle.Phase;
import emu.grasscutter.server.http.api.ServerMonitor.Checks;
import emu.grasscutter.server.http.api.ServerMonitor.Probe;
import emu.grasscutter.server.telemetry.TickSnapshot;
import emu.grasscutter.server.threading.JvmDeadlockSnapshot.Status;

import org.junit.jupiter.api.Test;

import java.util.ArrayList;
import java.util.List;

class ServerMonitorTest {
    @Test
    void livenessAndStartupProbesDoNotInitializeHostOrApplicationServices() {
        var monitor = new MonitorFixture();
        for (var phase : Phase.values()) {
            monitor.state = phase;
            assertEquals(phase == Phase.STARTING || phase == Phase.READY, monitor.liveness().up());
            if (phase != Phase.READY) {
                assertFalse(monitor.readiness().up());
                assertEquals(phase.name(), monitor.readiness().name());
            }
        }
        assertEquals(0, monitor.readings.get());
    }

    @Test
    void aStopDuringASlowProbeImmediatelyWithdrawsReadiness() {
        var monitor = new MonitorFixture();
        monitor.duringRead = () -> monitor.state = Phase.STOPPING;
        assertEquals(Probe.STOPPING, monitor.readiness());
        assertEquals(1, monitor.readings.get());
    }

    @Test
    void dispatchNeedsNoTickAndGameMustCompleteItsFirstTick() {
        assertEquals(Probe.READY, dispatch().readiness());
        var early = host(Status.CLEAR, 120_000);
        var late = host(Status.CLEAR, 120_001);
        assertEquals(
                Probe.GAME_UNAVAILABLE,
                new Checks(early, true, false, true, false, TickSnapshot.ABSENT, 200).readiness());
        assertEquals(
                Probe.WAITING_FOR_TICK,
                new Checks(early, true, false, true, true, TickSnapshot.ABSENT, 200).readiness());
        assertEquals(
                Probe.GAME_TICK_STALLED,
                new Checks(late, true, false, true, true, TickSnapshot.ABSENT, 200).readiness());
        assertEquals(Probe.READY, game(30_000, false).readiness());
        assertEquals(Probe.GAME_TICK_STALLED, game(30_001, false).readiness());
    }

    @Test
    void watchdogAndConfirmedDeadlockWinOverMissingTicksButAnUnknownScanDoesNot() {
        var monitor = new MonitorFixture();
        monitor.observation = game(50_000, true);
        assertEquals(Probe.LIVE, monitor.liveness());
        assertEquals(Probe.DATABASE_DOWN, monitor.readiness());
        monitor.observation = game(0, false);
        assertEquals(Probe.READY, monitor.readiness());
        assertEquals(
                Probe.JVM_DEADLOCK,
                new Checks(
                                host(Status.DEADLOCK, 400_000),
                                true,
                                true,
                                true,
                                true,
                                TickSnapshot.ABSENT,
                                200)
                        .readiness());
        assertEquals(
                Probe.READY,
                new Checks(
                                host(Status.UNKNOWN, 400_000),
                                true,
                                false,
                                false,
                                false,
                                TickSnapshot.ABSENT,
                                200)
                        .readiness());
    }

    @Test
    void sampleDoesNotRetainMutablePoolLists() {
        var source = new ArrayList<>(List.of(pool("first", 1, 3)));
        var sample = new ServerMonitor.Sample(dispatch(), 0, 100, "test", -1, source);
        source.clear();
        assertEquals(1, sample.pools().size());
        assertThrows(UnsupportedOperationException.class, () -> sample.pools().clear());
    }
}
