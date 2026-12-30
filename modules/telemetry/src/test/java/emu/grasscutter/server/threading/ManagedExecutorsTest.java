package emu.grasscutter.server.threading;

import static java.util.concurrent.TimeUnit.*;
import static org.junit.jupiter.api.Assertions.*;

import java.io.IOException;
import java.util.concurrent.*;
import java.util.concurrent.atomic.AtomicInteger;
import org.junit.jupiter.api.Test;
import org.junit.jupiter.api.Timeout;

@Timeout(15)
class ManagedExecutorsTest {
    private static ThreadPoolConfig config(String name) {
        return new ThreadPoolConfig(name, ThreadPoolType.OTHER, 1, 1, 8, 1, SECONDS);
    }

    @Test
    void scheduledRunsAreCountedOnceAcrossAllSubmissionMethods() throws Exception {
        var pool = new ManagedScheduledThreadPoolExecutor(config("test-scheduled"), Thread::new);
        try (pool) {
            pool.execute(() -> {});
            assertEquals(42, pool.submit(() -> 42).get());
            var failure =
                    pool.schedule(
                            () -> {
                                throw new IOException();
                            },
                            0,
                            SECONDS);
            assertThrows(ExecutionException.class, failure::get);
            var cancelled = pool.schedule(() -> fail("cancelled"), 1, DAYS);
            assertTrue(cancelled.cancel(false));
            assertTrue(pool.getQueue().isEmpty());
        }

        var stats = pool.getStats();
        assertEquals(3, stats.startedTasks());
        assertEquals(3, stats.completedTasks());
        assertEquals(1, stats.failedTasks());
        assertThrows(RejectedExecutionException.class, () -> pool.execute(() -> {}));
        assertEquals(1, stats.rejectedTasks());
        assertEquals(4, stats.submittedTasks());
    }

    @Test
    void eachPeriodicInvocationIsTimedEvenWhenTheLastOneFails() {
        var pool = new ManagedScheduledThreadPoolExecutor(config("test-periodic"), Thread::new);
        var calls = new AtomicInteger();
        try (pool) {
            var periodic =
                    pool.scheduleWithFixedDelay(
                            () -> {
                                if (calls.incrementAndGet() == 3) throw new IllegalStateException();
                            },
                            0,
                            1,
                            MILLISECONDS);
            assertThrows(ExecutionException.class, periodic::get);
        }
        assertEquals(3, pool.getStats().completedTasks());
        assertEquals(1, pool.getStats().failedTasks());
    }

    @Test
    void aCancelledFutureDoesNotKillTheWorkerOrCountAsFailure() throws Exception {
        var workers = new AtomicInteger();
        var pool =
                new ManagedThreadPoolExecutor(
                        config("test-futures"),
                        new ArrayBlockingQueue<>(8),
                        run -> {
                            workers.incrementAndGet();
                            return new Thread(run);
                        },
                        new ThreadPoolExecutor.AbortPolicy());
        try (pool) {
            var cancelled = new FutureTask<>(() -> fail("cancelled"));
            cancelled.cancel(false);
            pool.execute(cancelled);
            var failed =
                    pool.submit(() -> {
                        throw new IOException();
                    });
            assertThrows(ExecutionException.class, failed::get);
            assertThrows(NullPointerException.class, () -> pool.execute(null));
        }
        assertEquals(1, workers.get());
        assertEquals(2, pool.getStats().submittedTasks());
        assertEquals(2, pool.getStats().completedTasks());
        assertEquals(1, pool.getStats().failedTasks());
    }

    @Test
    void queueOperationsKeepOriginalTasksAndCanPurgeCancelledFutures() throws Exception {
        var pool =
                new ManagedThreadPoolExecutor(
                        config("test-queue"),
                        new ArrayBlockingQueue<>(8),
                        Thread::new,
                        new ThreadPoolExecutor.AbortPolicy());
        var active = new CountDownLatch(1);
        var release = new CountDownLatch(1);
        try (pool) {
            try {
                pool.submit(() -> {
                    active.countDown();
                    release.await();
                    return null;
                });
                assertTrue(active.await(3, SECONDS));
                Runnable task = () -> fail("queue only");
                pool.execute(task);
                assertTrue(pool.remove(task));
                var cancelled = pool.submit(task);
                assertTrue(cancelled.cancel(false));
                pool.purge();
                assertTrue(pool.getQueue().isEmpty());
                pool.execute(task);
                var drained = pool.shutdownNow();
                assertSame(task, drained.getFirst());
            } finally {
                release.countDown();
            }
        }
        assertEquals(1, pool.getStats().startedTasks());
        assertEquals(1, pool.getStats().completedTasks());
    }

    @Test
    void resizeSupportsBothDirectionsAndRejectsInvalidChangesAtomically() {
        var manager = ThreadPoolManager.getInstance();
        String name = "test-resize";
        try (var pool = new ManagedScheduledThreadPoolExecutor(config(name), Thread::new)) {
            manager.resize(name, 4, 8);
            assertEquals(4, pool.getCorePoolSize());
            assertEquals(8, pool.getMaximumPoolSize());
            manager.resize(name, 1, 2);
            assertThrows(IllegalArgumentException.class, () -> manager.resize(name, -1, 10));
            assertEquals(1, pool.getCorePoolSize());
            assertEquals(2, pool.getMaximumPoolSize());
        }
    }

    @Test
    void slowestSamplesUseOnlyTheMostRecentTwentyCompletions() {
        var stats = new ThreadPoolStats();
        assertTrue(stats.slowestTasks().isEmpty());
        stats.recordCompleted(1000, true);
        for (int i = 1; i <= 20; i++) stats.recordCompleted(i, false);
        var samples = stats.slowestTasks();
        assertEquals(10, samples.size());
        assertEquals(20, samples.getFirst().executionNanos());
        assertEquals(11, samples.getLast().executionNanos());
        assertTrue(samples.stream().noneMatch(ThreadPoolStats.SlowTask::failed));
        assertEquals(1, stats.failedTasks());
    }
}
