package emu.grasscutter.server.threading;

import java.util.Objects;
import java.util.concurrent.BlockingQueue;
import java.util.concurrent.Future;
import java.util.concurrent.RejectedExecutionException;
import java.util.concurrent.RejectedExecutionHandler;
import java.util.concurrent.ThreadFactory;
import java.util.concurrent.ThreadPoolExecutor;

/** A {@link ThreadPoolExecutor} that times its tasks and registers itself for status readouts. */
public final class ManagedThreadPoolExecutor extends ThreadPoolExecutor
        implements ManagedThreadPool {
    private final ThreadPoolConfig config;
    private final ThreadPoolStats stats;
    // Reuse one clock slot per worker. Queue entries remain the exact submitted tasks, so
    // remove(), purge() and shutdownNow() also work for futures and ordered database writes.
    private final ThreadLocal<long[]> startedAt = ThreadLocal.withInitial(() -> new long[1]);
    private final long createdAtMillis = System.currentTimeMillis();

    public ManagedThreadPoolExecutor(
            ThreadPoolConfig config,
            BlockingQueue<Runnable> workQueue,
            ThreadFactory threadFactory,
            RejectedExecutionHandler handler) {
        super(
                config.coreThreads(),
                config.maxThreads(),
                config.keepAliveTime(),
                config.keepAliveUnit(),
                workQueue,
                threadFactory,
                handler);
        this.config = config;
        this.stats = new ThreadPoolStats();
        ThreadPoolManager.getInstance().register(this);
    }

    @Override
    public void execute(Runnable command) {
        Objects.requireNonNull(command);
        this.stats.recordSubmitted();
        try {
            super.execute(command);
        } catch (RejectedExecutionException ex) {
            // A thrown rejection also signals the database writer to apply backpressure.
            this.stats.recordRejected();
            throw ex;
        }
    }

    @Override
    protected void beforeExecute(Thread worker, Runnable task) {
        super.beforeExecute(worker, task);
        stats.recordStarted();
        startedAt.get()[0] = System.nanoTime();
    }

    @Override
    protected void afterExecute(Runnable task, Throwable thrown) {
        try {
            long elapsed = System.nanoTime() - startedAt.get()[0];
            // submit() captures exceptions in its Future. Cancellation is not a failure.
            boolean failed =
                    thrown != null
                            || (task instanceof Future<?> future
                                    && future.state() == Future.State.FAILED);
            stats.recordCompleted(elapsed, failed);
        } finally {
            super.afterExecute(task, thrown);
        }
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
