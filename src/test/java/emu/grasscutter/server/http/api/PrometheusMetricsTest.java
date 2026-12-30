package emu.grasscutter.server.http.api;

import static emu.grasscutter.server.http.api.MonitorFixture.*;

import static org.junit.jupiter.api.Assertions.*;

import emu.grasscutter.database.DatabaseWriterManager;
import emu.grasscutter.server.telemetry.TickSnapshot;
import emu.grasscutter.server.threading.JvmDeadlockSnapshot.Status;

import org.junit.jupiter.api.Test;

import java.net.InetSocketAddress;
import java.util.List;
import java.util.Optional;

class PrometheusMetricsTest {
    @Test
    void metricsUseBoundedLabelsAndNeverRenderUntrustedNamesOrDetails() {
        var checks =
                new ServerMonitor.Checks(
                        host(Status.DEADLOCK, 1000),
                        true,
                        true,
                        true,
                        true,
                        new TickSnapshot(12, 1, 40, 8, 9),
                        200);
        var sample =
                new ServerMonitor.Sample(
                        checks,
                        3,
                        20,
                        "sensitive-version",
                        1,
                        List.of(pool("sensitive-\n\"\\", 1, 2), pool("other", 3, 4)));
        var writer = new DatabaseWriterManager.Snapshot(true, false, 2, 3, 0, 1, 10, 23, 4);
        var body = PrometheusMetrics.render(sample, false, Optional.of(writer));
        assertFalse(body.contains("sensitive"));
        assertTrue(body.contains("astaps_ready 0\n"));
        assertTrue(body.contains("astaps_database_down 1\n"));
        assertTrue(body.contains("astaps_jvm_deadlocked_threads 2\n"));
        assertTrue(body.contains("astaps_game_last_tick_age_seconds 0.04\n"));
        assertTrue(body.contains("astaps_writer_coalesced_saves_total 23\n"));
        assertTrue(body.contains("astaps_writer_async_pending 3\n"));
        assertTrue(body.contains("astaps_pool_active_threads{type=\"GAME\"} 4\n"));
        assertTrue(body.contains("astaps_pool_queued_tasks{type=\"GAME\"} 6\n"));
        assertTrue(body.endsWith("\n"));
        var names =
                body.lines()
                        .filter(line -> !line.startsWith("#"))
                        .map(line -> line.split(" ")[0])
                        .toList();
        assertEquals(names.size(), names.stream().distinct().count());
    }

    @Test
    void missingSignalsAreOmittedInsteadOfBeingReportedAsZero() {
        var body = PrometheusMetrics.render(new MonitorFixture().sample(), true, Optional.empty());
        assertTrue(body.contains("astaps_ready 1\n"));
        assertTrue(body.contains("astaps_database_watchdog_enabled 0\n"));
        assertTrue(body.contains("astaps_writer_snapshot_available 0\n"));
        assertTrue(body.contains("astaps_jvm_gc_duration_seconds_total 1.25\n"));
        assertFalse(body.contains("astaps_database_down"));
        assertFalse(body.contains("astaps_writer_async_pending"));
        assertFalse(body.contains("astaps_process_cpu_ratio"));
        assertFalse(body.contains("astaps_game_ticks_total"));
        assertFalse(body.contains("astaps_players_online"));
    }

    @Test
    void partialLockDetectionAndAnUnstartedGameDoNotProduceFalseZeroes() {
        var monitor = new MonitorFixture();
        monitor.observation =
                new ServerMonitor.Checks(
                        host(Status.UNKNOWN, 1000),
                        true,
                        false,
                        true,
                        true,
                        new TickSnapshot(0, 0, -1, 0, 0),
                        200);
        var body = PrometheusMetrics.render(monitor.sample(), false, Optional.empty());
        assertTrue(body.contains("astaps_jvm_deadlock_check_available 0\n"));
        assertTrue(body.contains("astaps_game_ticks_total 0\n"));
        assertFalse(body.contains("astaps_jvm_deadlocked_threads"));
        assertFalse(body.contains("astaps_game_last_tick_"));
    }

    @Test
    void peerMustBeAResolvedLoopbackSocket() {
        assertTrue(MetricsHandler.isLoopback(new InetSocketAddress("127.0.0.1", 8080)));
        assertTrue(MetricsHandler.isLoopback(new InetSocketAddress("::1", 8080)));
        assertFalse(MetricsHandler.isLoopback(new InetSocketAddress("192.0.2.1", 8080)));
        assertFalse(
                MetricsHandler.isLoopback(InetSocketAddress.createUnresolved("localhost", 8080)));
        assertFalse(MetricsHandler.isLoopback(null));
    }
}
