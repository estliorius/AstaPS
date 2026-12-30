package emu.grasscutter.server.scheduler;

import java.util.concurrent.ConcurrentHashMap;
import java.util.concurrent.Executor;

/**
 * A class to manage all time-based tasks scheduled on the server. This handles both synchronous and
 * asynchronous tasks.
 *
 * <p>Developers note: A server tick is ONE REAL-TIME SECOND.
 */
public final class ServerTaskScheduler {
    /* A map to contain all running tasks. */
    private final ConcurrentHashMap<Integer, ServerTask> tasks = new ConcurrentHashMap<>();
    /* A map to contain all async tasks. */
    private final ConcurrentHashMap<Integer, AsyncServerTask> asyncTasks =
            new ConcurrentHashMap<>();

    /* The ID assigned to the next runnable. */
    // Tasks are scheduled from packet threads and timers as well as the tick; a plain counter could
    // hand two tasks the same id, and one would silently replace the other.
    private final java.util.concurrent.atomic.AtomicInteger nextTaskId =
            new java.util.concurrent.atomic.AtomicInteger();

    private final Executor asyncExecutor;

    public ServerTaskScheduler() {
        this(Thread::startVirtualThread);
    }

    ServerTaskScheduler(Executor asyncExecutor) {
        this.asyncExecutor = asyncExecutor;
    }

    /** Runs synchronous work and dispatches or reaps asynchronous work on each server tick. */
    public void runTasks() {
        if (this.tasks.isEmpty() && this.asyncTasks.isEmpty()) return;

        for (ServerTask task : this.tasks.values()) {
            if (task.shouldRun()) task.run();
            if (task.shouldCancel()) this.tasks.remove(task.getTaskId(), task);
        }

        for (AsyncServerTask task : this.asyncTasks.values()) {
            if (!task.hasStarted()) {
                task.submit(asyncExecutor);
            } else if (task.isFinished() && this.asyncTasks.remove(task.getTaskId(), task)) {
                task.complete();
            }
        }
    }

    /**
     * Gets a task from the scheduler.
     *
     * @param taskId The ID of the task to get.
     * @return The task, or null if it does not exist.
     */
    public ServerTask getTask(int taskId) {
        return this.tasks.get(taskId);
    }

    /**
     * Gets an async task from the scheduler.
     *
     * @param taskId The ID of the task to get.
     * @return The task, or null if it does not exist.
     */
    public AsyncServerTask getAsyncTask(int taskId) {
        return this.asyncTasks.get(taskId);
    }

    /**
     * Removes a task from the scheduler.
     *
     * @param taskId The ID of the task to remove.
     */
    public void cancelTask(int taskId) {
        if (this.tasks.remove(taskId) != null) return;
        var asyncTask = this.asyncTasks.remove(taskId);
        if (asyncTask != null) asyncTask.cancel();
    }

    /**
     * Schedules a task to be run on a separate thread. The task runs on the next server tick.
     *
     * @param runnable The runnable to run.
     * @return The ID of the task.
     */
    public int scheduleAsyncTask(Runnable runnable) {
        // Get the next task ID.
        var taskId = this.nextTaskId.getAndIncrement();
        // Create a new task.
        this.asyncTasks.put(taskId, new AsyncServerTask(runnable, taskId));
        // Return the task ID.
        return taskId;
    }

    /**
     * Schedules a task to be run on the next server tick.
     *
     * @param runnable The runnable to run.
     * @return The ID of the task.
     */
    public int scheduleTask(Runnable runnable) {
        return this.scheduleDelayedRepeatingTask(runnable, -1, -1);
    }

    /**
     * Schedules a task to be run after the amount of ticks has passed.
     *
     * @param runnable The runnable to run.
     * @param delay The amount of ticks to wait before running.
     * @return The ID of the task.
     */
    public int scheduleDelayedTask(Runnable runnable, int delay) {
        return this.scheduleDelayedRepeatingTask(runnable, -1, delay);
    }

    /**
     * Schedules a task starting on the next tick and then every {@code period} ticks.
     *
     * @param runnable The runnable to run.
     * @param period The amount of ticks to wait before running again.
     * @return The ID of the task.
     */
    public int scheduleRepeatingTask(Runnable runnable, int period) {
        return this.scheduleDelayedRepeatingTask(runnable, period, 0);
    }

    /**
     * Schedules a task to be run after the amount of ticks has passed.
     *
     * @param runnable The runnable to run.
     * @param period Positive ticks between executions, or -1 to run once.
     * @param delay Initial wait in ticks. Zero starts next tick, -1 uses the period.
     * @throws IllegalArgumentException if the period is zero or less than -1.
     * @return The ID of the task.
     */
    public int scheduleDelayedRepeatingTask(Runnable runnable, int period, int delay) {
        // Get the next task ID.
        var taskId = this.nextTaskId.getAndIncrement();
        // Create a new task.
        this.tasks.put(taskId, new ServerTask(runnable, taskId, period, delay));
        // Return the task ID.
        return taskId;
    }
}
