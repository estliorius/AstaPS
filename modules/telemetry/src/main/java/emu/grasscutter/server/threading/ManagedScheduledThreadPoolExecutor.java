package emu.grasscutter.server.threading;

import java.util.Objects;
import java.util.concurrent.Callable;
import java.util.concurrent.RejectedExecutionException;
import java.util.concurrent.ScheduledFuture;
import java.util.concurrent.ScheduledThreadPoolExecutor;
import java.util.concurrent.ThreadFactory;
import java.util.concurrent.ThreadPoolExecutor;
import java.util.concurrent.TimeUnit;

/**
 * The scheduled counterpart of {@link ManagedThreadPoolExecutor}.
 *
 * <p>A scheduled pool re-runs the same task, so timing is recorded per run at the point the run
 * begins rather than at submission: a task scheduled an hour out would otherwise be counted as an
 * hour-long task.
 */
public final class ManagedScheduledThreadPoolExecutor extends ScheduledThreadPoolExecutor
        implements ManagedThreadPool {
    private final ThreadPoolConfig config;
    private final ThreadPoolStats stats = new ThreadPoolStats();
    private final long createdAtMillis = System.currentTimeMillis();

    public ManagedScheduledThreadPoolExecutor(
            ThreadPoolConfig config, ThreadFactory threadFactory) {
        super(config.coreThreads(), threadFactory, new ThreadPoolExecutor.AbortPolicy());
        this.config = config;
        this.setKeepAliveTime(config.keepAliveTime(), config.keepAliveUnit());
        this.setMaximumPoolSize(config.maxThreads());
        this.setRemoveOnCancelPolicy(true);
        this.setRejectedExecutionHandler((task, executor) -> {
            this.stats.recordSubmitted();
            this.stats.recordRejected();
            throw new RejectedExecutionException(
                    "Scheduled pool " + config.name() + " is shut down");
        });
        ThreadPoolManager.getInstance().register(this);
    }

    // ScheduledThreadPoolExecutor already routes execute and submit through schedule.
    @Override
    public <V> ScheduledFuture<V> schedule(Callable<V> command, long delay, TimeUnit unit) {
        Objects.requireNonNull(command);
        return super.schedule(
                () -> {
                    long start = startRun();
                    boolean failed = true;
                    try {
                        V result = command.call();
                        failed = false;
                        return result;
                    } finally {
                        this.stats.recordCompleted(System.nanoTime() - start, failed);
                    }
                },
                delay,
                unit);
    }

    @Override
    public ScheduledFuture<?> schedule(Runnable command, long delay, TimeUnit unit) {
        return super.schedule(this.track(command), delay, unit);
    }

    @Override
    public ScheduledFuture<?> scheduleAtFixedRate(
            Runnable command, long initialDelay, long period, TimeUnit unit) {
        return super.scheduleAtFixedRate(this.track(command), initialDelay, period, unit);
    }

    @Override
    public ScheduledFuture<?> scheduleWithFixedDelay(
            Runnable command, long initialDelay, long delay, TimeUnit unit) {
        return super.scheduleWithFixedDelay(this.track(command), initialDelay, delay, unit);
    }

    private long startRun() {
        this.stats.recordSubmitted();
        this.stats.recordStarted();
        return System.nanoTime();
    }

    private Runnable track(Runnable command) {
        Objects.requireNonNull(command);
        return () -> {
            long startedAt = startRun();
            boolean failed = false;
            try {
                command.run();
            } catch (RuntimeException | Error ex) {
                failed = true;
                throw ex;
            } finally {
                this.stats.recordCompleted(System.nanoTime() - startedAt, failed);
            }
        };
    }

    @Override
    public ThreadPoolConfig getConfig() {
        return this.config;
    }

    @Override
    public ThreadPoolStats getStats() {
        return this.stats;
    }

    @Override
    public long getCreatedAtMillis() {
        return this.createdAtMillis;
    }

    @Override
    public ThreadPoolExecutor asThreadPoolExecutor() {
        return this;
    }
}
