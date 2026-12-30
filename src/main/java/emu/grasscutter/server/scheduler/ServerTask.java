package emu.grasscutter.server.scheduler;

import emu.grasscutter.Grasscutter;
import lombok.Getter;

/** This class works the same as a runnable, except with more information. */
public final class ServerTask implements Runnable {
    /* The runnable to run. */
    private final Runnable runnable;
    /* This ID is assigned by the scheduler. */
    @Getter private final int taskId;
    private final int period;
    private int ticksUntilRun;

    /** Elapsed scheduler ticks, including the initial delay. */
    @Getter private int ticks;

    public ServerTask(Runnable runnable, int taskId, int period, int delay) {
        if (period != -1 && period <= 0) {
            throw new IllegalArgumentException("Task period must be positive or -1 for a one-shot");
        }
        this.runnable = runnable;
        this.taskId = taskId;
        this.period = period;
        // A delay of -1 uses the period as the initial delay. Zero starts on the next tick.
        this.ticksUntilRun = Math.max(1, delay == -1 ? period : delay);
    }

    /** Cancels the task from running the next time. */
    public void cancel() {
        Grasscutter.getGameServer().getScheduler().cancelTask(this.taskId);
    }

    /**
     * Checks if the task should run at the current tick.
     *
     * @return True if the task should run, false otherwise.
     */
    public boolean shouldRun() {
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
        return this.ticksUntilRun == 0;
    }

    /** Runs the task. */
    @Override
    public void run() {
        // Run the runnable.
        try {
            this.runnable.run();
        } catch (Exception ex) {
            Grasscutter.getLogger().error("Exception during task: ", ex);
        }
    }
}
