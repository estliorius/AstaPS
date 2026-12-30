package emu.grasscutter.server.scheduler;

import java.util.Objects;
import java.util.function.Consumer;

/** This class works the same as a runnable, except with more information. */
public final class ServerTask implements Runnable {
    /* The runnable to run. */
    private final Runnable runnable;
    /* This ID is assigned by the scheduler. */
    private final int taskId;
    private final int period;
    private volatile int ticksUntilRun;
    private volatile boolean cancelled;
    private volatile Consumer<ServerTask> remove;

    /** Elapsed scheduler ticks, including the initial delay. */
    private volatile int ticks;

    public ServerTask(Runnable runnable, int taskId, int period, int delay) {
        this(runnable, taskId, period, delay, null);
    }

    ServerTask(Runnable runnable, int taskId, int period, int delay, Consumer<ServerTask> remove) {
        this.remove = remove;
        if (period != -1 && period <= 0) {
            throw new IllegalArgumentException("Task period must be positive or -1 for a one-shot");
        }
        this.runnable = Objects.requireNonNull(runnable);
        this.taskId = taskId;
        this.period = period;
        // A delay of -1 uses the period as the initial delay. Zero starts on the next tick.
        this.ticksUntilRun = Math.max(1, delay == -1 ? period : delay);
    }

    public int getTaskId() {
        return taskId;
    }

    public int getTicks() {
        return ticks;
    }

    /** Cancels the task from running the next time. */
    public void cancel() {
        cancelled = true;
        var owner = remove;
        remove = null;
        if (owner != null) owner.accept(this);
    }

    /**
     * Checks if the task should run at the current tick.
     *
     * @return True if the task should run, false otherwise.
     */
    public boolean shouldRun() {
        if (cancelled) return false;
        ++this.ticks;
        if (this.ticksUntilRun == 0 || --this.ticksUntilRun > 0) return false;

        // Count from the last firing, even when the delay is not a multiple of the period.
        if (this.period > 0) this.ticksUntilRun = this.period;
        return true;
    }

    /**
     * Checks if the task should be canceled.
     *
     * @return True if the task should be canceled, false otherwise.
     */
    public boolean shouldCancel() {
        return cancelled || this.ticksUntilRun == 0;
    }

    /** Runs the task. */
    @Override
    public void run() {
        if (cancelled) return;
        try {
            this.runnable.run();
        } catch (Exception ex) {
            System.getLogger(ServerTask.class.getName())
                    .log(System.Logger.Level.ERROR, "Exception during task " + taskId, ex);
        }
    }
}
