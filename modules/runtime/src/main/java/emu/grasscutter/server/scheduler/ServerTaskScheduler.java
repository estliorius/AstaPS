package emu.grasscutter.server.scheduler;

import java.util.LinkedHashMap;
import java.util.Map;
import java.util.Objects;
import java.util.concurrent.Executor;
import java.util.concurrent.RejectedExecutionException;

/**
 * A tick claims a stable batch, then runs user code outside the admission lock. Work scheduled from
 * a callback starts on the next tick. The supplied executor is owned by its caller.
 */
public final class ServerTaskScheduler implements AutoCloseable {
    private final Map<Integer, ServerTask> tasks = new LinkedHashMap<>();
    private final Map<Integer, AsyncServerTask> asyncTasks = new LinkedHashMap<>();
    private final Executor asyncExecutor;
    private int nextTaskId;
    private boolean ticking;
    private boolean closed;

    public ServerTaskScheduler() {
        this(Thread::startVirtualThread);
    }

    public ServerTaskScheduler(Executor asyncExecutor) {
        this.asyncExecutor = Objects.requireNonNull(asyncExecutor);
    }

    /** Overlapping or recursive tick requests cannot run a batch twice. */
    public void runTasks() {
        ServerTask[] sync;
        AsyncServerTask[] async;
        synchronized (this) {
            if (closed || ticking || (tasks.isEmpty() && asyncTasks.isEmpty())) return;
            sync = tasks.values().toArray(ServerTask[]::new);
            async = asyncTasks.values().toArray(AsyncServerTask[]::new);
            ticking = true;
        }
        try {
            for (var task : sync) {
                if (task.shouldRun()) task.run();
                if (task.shouldCancel()) task.cancel();
            }
            for (var task : async) {
                if (!task.hasStarted()) {
                    task.submit(asyncExecutor);
                } else if (task.isFinished() && claimCompletion(task)) {
                    task.complete();
                }
            }
        } finally {
            synchronized (this) {
                ticking = false;
            }
        }
    }

    private synchronized boolean claimCompletion(AsyncServerTask task) {
        return asyncTasks.remove(task.getTaskId(), task);
    }

    private synchronized void remove(ServerTask task) {
        tasks.remove(task.getTaskId(), task);
    }

    public synchronized ServerTask getTask(int taskId) {
        return tasks.get(taskId);
    }

    public synchronized AsyncServerTask getAsyncTask(int taskId) {
        return asyncTasks.get(taskId);
    }

    /** Suppress work that has not begun and drop callbacks still waiting for a tick. */
    public synchronized void cancelTask(int taskId) {
        var task = tasks.remove(taskId);
        if (task != null) task.cancel();
        var async = asyncTasks.remove(taskId);
        if (async != null) async.cancel();
    }

    public int scheduleAsyncTask(Runnable runnable) {
        return scheduleAsyncTask(runnable, null);
    }

    /** Optional completion runs on a subsequent tick, including after a worker exception. */
    public synchronized int scheduleAsyncTask(Runnable runnable, Runnable callback) {
        int id = allocateId();
        asyncTasks.put(id, new AsyncServerTask(runnable, callback, id));
        return id;
    }

    public int scheduleTask(Runnable runnable) {
        return scheduleDelayedRepeatingTask(runnable, -1, -1);
    }

    public int scheduleDelayedTask(Runnable runnable, int delay) {
        return scheduleDelayedRepeatingTask(runnable, -1, delay);
    }

    public int scheduleRepeatingTask(Runnable runnable, int period) {
        return scheduleDelayedRepeatingTask(runnable, period, 0);
    }

    /**
     * @param period positive ticks between executions, or -1 to run once
     * @param delay initial wait in ticks, zero for the next tick or -1 to use the period
     */
    public synchronized int scheduleDelayedRepeatingTask(Runnable runnable, int period, int delay) {
        int id = allocateId();
        tasks.put(id, new ServerTask(runnable, id, period, delay, this::remove));
        return id;
    }

    private int allocateId() {
        if (closed) throw new RejectedExecutionException("Scheduler closed");
        // Preserve both namespaces even if the integer counter wraps.
        while (tasks.containsKey(nextTaskId) || asyncTasks.containsKey(nextTaskId)) nextTaskId++;
        return nextTaskId++;
    }

    /** Stop admission without interrupting work already running on a worker thread. */
    @Override
    public synchronized void close() {
        if (closed) return;
        closed = true;
        for (var task : tasks.values().toArray(ServerTask[]::new)) task.cancel();
        asyncTasks.values().forEach(AsyncServerTask::cancel);
        asyncTasks.clear();
    }
}
