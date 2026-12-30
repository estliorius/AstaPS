package emu.grasscutter.server.scheduler;

import java.util.concurrent.Executor;
import java.util.concurrent.atomic.AtomicReference;
import javax.annotation.Nullable;
import lombok.Getter;

/** A server task that should be run asynchronously. */
public final class AsyncServerTask implements Runnable {
    /* The runnable to run. */
    private final Runnable task;
    /* This ID is assigned by the scheduler. */
    @Getter private final int taskId;
    /* The result callback to run. */
    @Nullable private final Runnable callback;

    private enum State {
        PENDING,
        QUEUED,
        RUNNING,
        FINISHED,
        CANCELLED
    }

    private final AtomicReference<State> state = new AtomicReference<>(State.PENDING);
    @Nullable private volatile Object result;

    /**
     * For tasks without a callback.
     *
     * @param task The task to run.
     */
    public AsyncServerTask(Runnable task, int taskId) {
        this(task, null, taskId);
    }

    /**
     * For tasks with a callback.
     *
     * @param task The task to run.
     * @param callback The task to run after the task is complete.
     */
    public AsyncServerTask(Runnable task, @Nullable Runnable callback, int taskId) {
        this.task = task;
        this.callback = callback;
        this.taskId = taskId;
    }

    /** A submitted task is already claimed, even if its worker has not started yet. */
    public boolean hasStarted() {
        var current = state.get();
        return current != State.PENDING && current != State.CANCELLED;
    }

    public boolean isFinished() {
        return state.get() == State.FINISHED;
    }

    void submit(Executor executor) {
        if (!state.compareAndSet(State.PENDING, State.QUEUED)) return;
        try {
            executor.execute(this::runSubmitted);
        } catch (RuntimeException | Error failure) {
            state.compareAndSet(State.QUEUED, State.PENDING);
            throw failure;
        }
    }

    /** Suppress work that has not begun without interrupting an active worker. */
    void cancel() {
        if (!state.compareAndSet(State.PENDING, State.CANCELLED)) {
            state.compareAndSet(State.QUEUED, State.CANCELLED);
        }
    }

    @Override
    public void run() {
        submit(Runnable::run);
    }

    private void runSubmitted() {
        if (!state.compareAndSet(State.QUEUED, State.RUNNING)) return;
        try {
            task.run();
        } finally {
            state.set(State.FINISHED);
        }
    }

    /** Runs the callback. */
    public void complete() {
        // Run the callback.
        if (this.callback != null) this.callback.run();
    }

    /**
     * Returns the set result of the async task.
     *
     * @return The result, or null if it has not been set.
     */
    @Nullable public Object getResult() {
        return this.result;
    }

    /**
     * Sets the result of the async task.
     *
     * @param result The result of the async task.
     */
    public void setResult(@Nullable Object result) {
        this.result = result;
    }
}
