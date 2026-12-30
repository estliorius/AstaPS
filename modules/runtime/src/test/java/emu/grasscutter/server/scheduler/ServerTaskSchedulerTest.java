package emu.grasscutter.server.scheduler;

import static org.junit.jupiter.api.Assertions.*;

import java.util.ArrayDeque;
import java.util.ArrayList;
import java.util.List;
import java.util.concurrent.RejectedExecutionException;
import java.util.concurrent.atomic.AtomicInteger;
import org.junit.jupiter.api.Test;

class ServerTaskSchedulerTest {
    private final ArrayDeque<Runnable> workers = new ArrayDeque<>();
    private final ServerTaskScheduler scheduler = new ServerTaskScheduler(workers::add);

    @Test
    void repeatingTasksWaitAFullPeriodAfterTheFirstExecution() {
        var tick = new AtomicInteger();
        var delayed = new ArrayList<Integer>();
        var immediate = new ArrayList<Integer>();
        var implicitDelay = new ArrayList<Integer>();
        int id = scheduler.scheduleDelayedRepeatingTask(() -> delayed.add(tick.get()), 2, 3);
        scheduler.scheduleRepeatingTask(() -> immediate.add(tick.get()), 3);
        scheduler.scheduleDelayedRepeatingTask(() -> implicitDelay.add(tick.get()), 3, -1);

        for (int index = 1; index <= 8; ++index) {
            tick.set(index);
            scheduler.runTasks();
        }

        assertEquals(List.of(3, 5, 7), delayed);
        assertEquals(List.of(1, 4, 7), immediate);
        assertEquals(List.of(3, 6), implicitDelay);
        assertEquals(8, scheduler.getTask(id).getTicks());
    }

    @Test
    void oneShotTasksAreRemovedOnTheirFirstExecution() {
        var runs = new AtomicInteger();
        int next = scheduler.scheduleTask(runs::incrementAndGet);
        int later = scheduler.scheduleDelayedTask(runs::incrementAndGet, 2);
        scheduler.runTasks();
        assertEquals(1, runs.get());
        assertNull(scheduler.getTask(next));
        assertNotNull(scheduler.getTask(later));

        scheduler.runTasks();
        scheduler.runTasks();
        assertEquals(2, runs.get());
        assertNull(scheduler.getTask(later));
    }

    @Test
    void invalidPeriodsAreRejectedBeforeTheyCanBreakATick() {
        assertThrows(
                IllegalArgumentException.class, () -> scheduler.scheduleRepeatingTask(() -> {}, 0));
        assertThrows(
                IllegalArgumentException.class,
                () -> scheduler.scheduleRepeatingTask(() -> {}, -2));
        scheduler.runTasks();
        scheduler.runTasks();
    }

    @Test
    void asyncWorkIsClaimedOnceAndReapedWithoutSynchronousTasks() {
        var runs = new AtomicInteger();
        int id = scheduler.scheduleAsyncTask(runs::incrementAndGet);
        var task = scheduler.getAsyncTask(id);
        assertFalse(task.hasStarted());

        scheduler.runTasks();
        scheduler.runTasks();
        assertEquals(1, workers.size());
        assertTrue(task.hasStarted());
        assertFalse(task.isFinished());

        workers.remove().run();
        assertEquals(1, runs.get());
        assertTrue(task.isFinished());
        scheduler.runTasks();
        assertNull(scheduler.getAsyncTask(id));
        assertTrue(workers.isEmpty());
    }

    @Test
    void cancellationSuppressesBothPendingAndQueuedWork() {
        int pending = scheduler.scheduleAsyncTask(() -> fail("cancelled before dispatch"));
        int queued = scheduler.scheduleAsyncTask(() -> fail("cancelled before execution"));
        scheduler.cancelTask(pending);
        scheduler.runTasks();
        assertEquals(1, workers.size());

        scheduler.cancelTask(queued);
        workers.remove().run();
        scheduler.runTasks();
        assertNull(scheduler.getAsyncTask(pending));
        assertNull(scheduler.getAsyncTask(queued));
        assertTrue(workers.isEmpty());
    }

    @Test
    void workerFailureDoesNotRetainOrRetryTheTask() {
        int id =
                scheduler.scheduleAsyncTask(() -> {
                    throw new IllegalStateException("worker failure");
                });
        scheduler.runTasks();
        assertThrows(IllegalStateException.class, workers.remove()::run);
        scheduler.runTasks();
        assertNull(scheduler.getAsyncTask(id));
        assertTrue(workers.isEmpty());
    }

    @Test
    void rejectedSubmissionCanBeRetried() {
        var task = new AsyncServerTask(() -> {}, 0);
        assertThrows(
                RejectedExecutionException.class,
                () ->
                        task.submit(worker -> {
                            throw new RejectedExecutionException();
                        }));
        assertFalse(task.hasStarted());
        task.run();
        assertTrue(task.isFinished());
    }
}
