package emu.grasscutter.database;

import static org.junit.jupiter.api.Assertions.*;

import emu.grasscutter.database.DatabaseWriterManager.*;

import org.junit.jupiter.api.Test;

import java.time.Duration;
import java.util.ArrayList;
import java.util.Map;
import java.util.concurrent.*;

class DatabaseWriterSnapshotTest {
    private static final Duration TIMEOUT = Duration.ofSeconds(3);

    @Test
    void runningHeadPendingSuccessorAndFoldedSaveAreCountedSeparately() throws Exception {
        try (var pool = Executors.newSingleThreadExecutor()) {
            var manager = new DatabaseWriterManager(Map.of("writer", pool), 1);
            var started = new CountDownLatch(1);
            var release = new CompletableFuture<Void>();
            var entity = new Object();
            try {
                manager.submitSave(
                        pool,
                        entity,
                        () -> {
                            started.countDown();
                            release.join();
                        });
                assertTrue(started.await(3, TimeUnit.SECONDS));
                manager.submitSave(pool, entity, () -> {});
                manager.submitSave(pool, entity, () -> {});
                var snapshot =
                        manager.callSynchronous(() ->
                                manager.callSynchronous(() -> manager.trySnapshot().orElseThrow()));
                assertEquals(new Snapshot(true, false, 1, 1, 1, 1, 1, 1, 0), snapshot);
            } finally {
                release.complete(null);
            }
            assertTrue(manager.shutdown(TIMEOUT).completed());
            assertEquals(
                    new Snapshot(false, false, 0, 0, 0, 0, 1, 1, 0),
                    manager.trySnapshot().orElseThrow());
        }
    }

    @Test
    void callerRunsRemainVisibleThroughMaintenance() {
        try (var pool =
                new ThreadPoolExecutor(1, 1, 0, TimeUnit.SECONDS, new SynchronousQueue<>())) {
            var manager = new DatabaseWriterManager(Map.of("writer", pool), 2);
            var release = new CompletableFuture<Void>();
            pool.execute(release::join);
            try {
                manager.submit(
                        pool,
                        () ->
                                assertEquals(
                                        new Snapshot(true, false, 1, 0, 0, 0, 2, 0, 1),
                                        manager.trySnapshot().orElseThrow()));
                try (var barrier = manager.acquireBarrier(TIMEOUT)) {
                    assertNotNull(barrier);
                    assertEquals(
                            new Snapshot(false, true, 0, 0, 0, 0, 2, 0, 1),
                            manager.trySnapshot().orElseThrow());
                }
                assertTrue(manager.trySnapshot().orElseThrow().accepting());
            } finally {
                release.complete(null);
            }
        }
    }

    @Test
    void monitoringSkipsBusyAdmissionInsteadOfWaiting() throws Exception {
        var entered = new CountDownLatch(1);
        var release = new CompletableFuture<Void>();
        try (var pool =
                        new ThreadPoolExecutor(
                                1, 1, 0, TimeUnit.SECONDS, new LinkedBlockingQueue<>()) {
                            @Override
                            public boolean isShutdown() {
                                entered.countDown();
                                release.join();
                                return super.isShutdown();
                            }
                        };
                var probes = Executors.newVirtualThreadPerTaskExecutor()) {
            var manager = new DatabaseWriterManager(Map.of("writer", pool), 1);
            var admission = probes.submit(() -> manager.submit(pool, () -> {}));
            try {
                assertTrue(entered.await(3, TimeUnit.SECONDS));
                assertTrue(probes.submit(manager::trySnapshot).get(3, TimeUnit.SECONDS).isEmpty());
            } finally {
                release.complete(null);
            }
            admission.get(3, TimeUnit.SECONDS);
        }
    }

    @Test
    void shutdownReportDefensivelyCopiesStatuses() {
        var statuses = new ArrayList<PoolShutdownStatus>();
        statuses.add(new PoolShutdownStatus("general", false, 2, 4));
        var report = new ShutdownResult(false, true, statuses);
        statuses.clear();
        assertEquals(2, report.activeAtTimeoutTaskCount());
        assertEquals(4, report.notStartedTaskCount());
        assertThrows(UnsupportedOperationException.class, () -> report.pools().clear());
    }
}
