package emu.grasscutter.server.scheduler;

import static org.junit.jupiter.api.Assertions.*;

import org.junit.jupiter.api.Test;
import org.junit.jupiter.api.Timeout;

import java.util.ArrayDeque;
import java.util.ArrayList;
import java.util.HashSet;
import java.util.List;
import java.util.concurrent.*;
import java.util.concurrent.atomic.AtomicInteger;

@Timeout(10)
class SchedulerOwnershipTest {
    @Test
    void taskCancelsOnlyItsOwnSchedulerEvenWithTheSameId() {
        var first = new ServerTaskScheduler();
        var second = new ServerTaskScheduler();
        int id = first.scheduleTask(() -> fail("cancelled"));
        var runs = new AtomicInteger();
        assertEquals(id, second.scheduleTask(runs::incrementAndGet));
        first.getTask(id).cancel();
        assertNull(first.getTask(id));
        first.runTasks();
        second.runTasks();
        assertEquals(1, runs.get());
        var detached = new ServerTask(() -> fail("detached"), id, 1, 1);
        detached.cancel();
        assertTrue(detached.shouldCancel());
        assertFalse(detached.shouldRun());
        detached.run();
    }

    @Test
    void additionsAndNestedTicksCannotAlterTheClaimedBatch() {
        var scheduler = new ServerTaskScheduler();
        var order = new ArrayList<Integer>();
        scheduler.scheduleTask(() -> {
            order.add(1);
            scheduler.scheduleTask(() -> order.add(3));
            scheduler.runTasks();
        });
        scheduler.scheduleTask(() -> order.add(2));
        scheduler.runTasks();
        assertEquals(List.of(1, 2), order);
        scheduler.runTasks();
        assertEquals(List.of(1, 2, 3), order);
    }

    @Test
    void closeSuppressesPendingWorkAndRejectsNewRegistrations() {
        var workers = new ArrayDeque<Runnable>();
        var scheduler = new ServerTaskScheduler(workers::add);
        int id = scheduler.scheduleAsyncTask(() -> fail("work started after shutdown"));
        scheduler.runTasks();
        int waiting = scheduler.scheduleTask(() -> fail("cancelled"));
        scheduler.close();
        scheduler.close();
        workers.remove().run();
        assertNull(scheduler.getTask(waiting));
        assertNull(scheduler.getAsyncTask(id));
        assertThrows(RejectedExecutionException.class, () -> scheduler.scheduleAsyncTask(() -> {}));
        assertThrows(RejectedExecutionException.class, () -> scheduler.scheduleTask(() -> {}));
    }

    @Test
    void completionRunsOnceOnTheNextTickUnlessClosed() {
        var scheduler = new ServerTaskScheduler(Runnable::run);
        var results = new ArrayList<Integer>();
        scheduler.scheduleAsyncTask(() -> results.add(1), () -> results.add(2));
        scheduler.runTasks();
        assertEquals(List.of(1), results);
        scheduler.runTasks();
        scheduler.runTasks();
        assertEquals(List.of(1, 2), results);
        scheduler.scheduleAsyncTask(() -> results.add(3), () -> fail("closed"));
        scheduler.runTasks();
        scheduler.close();
        scheduler.runTasks();
        assertEquals(List.of(1, 2, 3), results);
    }

    @Test
    void callbackCanCloseSchedulerDuringTick() {
        var scheduler = new ServerTaskScheduler();
        scheduler.scheduleTask(scheduler::close);
        scheduler.scheduleTask(() -> fail("second task ran"));
        scheduler.scheduleAsyncTask(() -> fail("queued after close"));
        scheduler.runTasks();
        assertNull(scheduler.getTask(0));
    }

    @Test
    void concurrentRegistrationAndCloseDoNotWaitForUserCode() throws Exception {
        var scheduler = new ServerTaskScheduler();
        var running = new CountDownLatch(1);
        var unblock = new CountDownLatch(1);
        scheduler.scheduleTask(() -> {
            running.countDown();
            try {
                assertTrue(unblock.await(5, TimeUnit.SECONDS));
            } catch (InterruptedException e) {
                throw new AssertionError(e);
            }
        });
        try (var executor = Executors.newVirtualThreadPerTaskExecutor()) {
            var tick = executor.submit(scheduler::runTasks);
            try {
                assertTrue(running.await(5, TimeUnit.SECONDS));
                var additions = new ArrayList<Future<Integer>>();
                for (int i = 0; i < 128; i++) {
                    additions.add(
                            executor.submit(() -> scheduler.scheduleTask(() -> fail("old tick"))));
                }
                var ids = new HashSet<Integer>();
                for (var addition : additions)
                    assertTrue(ids.add(addition.get(2, TimeUnit.SECONDS)));
                executor.submit(scheduler::runTasks).get(2, TimeUnit.SECONDS);
                executor.submit(scheduler::close).get(2, TimeUnit.SECONDS);
                for (int id : ids) assertNull(scheduler.getTask(id));
            } finally {
                unblock.countDown();
            }
            tick.get();
        }
    }
}
