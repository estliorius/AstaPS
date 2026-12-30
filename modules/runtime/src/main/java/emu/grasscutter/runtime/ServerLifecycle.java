package emu.grasscutter.runtime;

import java.time.Duration;
import java.util.*;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.locks.ReentrantLock;

/**
 * One start attempt owns a set of resources. Both a failed start and an ordinary stop close those
 * same resources, including a stage that failed partway through acquiring its resources. Hooks must
 * therefore tolerate a partially initialized component.
 */
public final class ServerLifecycle implements AutoCloseable {
    public enum Phase {
        NEW,
        STARTING,
        READY,
        STOPPING,
        STOPPED,
        FAILED
    }

    /** Stop producers before consumers. Within each group close in reverse acquisition order. */
    public enum Order {
        MONITORS,
        INGRESS,
        SCHEDULED_WORK,
        EXTENSIONS,
        SERVICES,
        WORKERS,
        WRITERS,
        STORAGE
    }

    @FunctionalInterface
    public interface Action {
        void run() throws Exception;
    }

    public record Cleanup(Order order, Action action) {
        public Cleanup {
            Objects.requireNonNull(order);
            Objects.requireNonNull(action);
        }
    }

    public record Step(String name, Action start, List<Cleanup> rollback) {
        public Step {
            if (name == null || name.isBlank())
                throw new IllegalArgumentException("Missing step name");
            Objects.requireNonNull(start);
            rollback = List.copyOf(rollback);
        }

        public Step(String name, Action start, Cleanup... rollback) {
            this(name, start, List.of(rollback));
        }
    }

    /** Immutable observations never wait for initialization, network I/O or teardown. */
    public record Timing(String step, long millis) {}

    public record Snapshot(Phase phase, String step, List<Timing> timings) {
        public Snapshot {
            timings = List.copyOf(timings);
        }
    }

    private final ReentrantLock control = new ReentrantLock();
    private final Map<Order, Deque<Action>> cleanup = new EnumMap<>(Order.class);
    private volatile Snapshot current = new Snapshot(Phase.NEW, "", List.of());
    private volatile boolean stopRequested;

    public Snapshot snapshot() {
        var view = current;
        if (stopRequested && (view.phase == Phase.READY || view.phase == Phase.STARTING)) {
            return new Snapshot(Phase.STOPPING, view.step, view.timings);
        }
        return view;
    }

    /**
     * Begin once. If a stop races startup, finish the current step, roll it back and return false.
     * A failed startup propagates its original cause with cleanup failures suppressed.
     */
    public boolean start(List<Step> steps) throws Exception {
        var plan = List.copyOf(steps);
        var names = new HashSet<String>();
        for (var step : plan) {
            if (!names.add(step.name))
                throw new IllegalArgumentException("Duplicate step " + step.name);
        }
        if (!control.tryLock()) throw new IllegalStateException("Lifecycle transition in progress");
        try {
            if (current.phase != Phase.NEW)
                throw new IllegalStateException("Lifecycle already used");
            var timings = new ArrayList<Timing>();
            try {
                for (var step : plan) {
                    if (stopRequested) break;
                    current = new Snapshot(Phase.STARTING, step.name, timings);
                    for (var hook : step.rollback) {
                        cleanup.computeIfAbsent(hook.order, ignored -> new ArrayDeque<>())
                                .addFirst(hook.action);
                    }
                    long start = System.nanoTime();
                    step.start.run();
                    timings.add(
                            new Timing(
                                    step.name,
                                    TimeUnit.NANOSECONDS.toMillis(System.nanoTime() - start)));
                }
            } catch (Exception | Error failure) {
                drain(failure);
                throw failure;
            }
            current = new Snapshot(stopRequested ? Phase.STOPPING : Phase.READY, "", timings);
            if (!stopRequested) return true;
            drain(null);
            return false;
        } finally {
            control.unlock();
        }
    }

    /** Drop readiness immediately. A step may request its own shutdown without deadlocking. */
    public void requestStop() {
        stopRequested = true;
    }

    /**
     * Limit how long a JVM shutdown hook waits for another lifecycle owner, including a stalled
     * startup. Individual resource owners provide their own I/O and drain deadlines.
     */
    public boolean stop(Duration waitForOwner) throws InterruptedException {
        if (waitForOwner.isNegative()) throw new IllegalArgumentException("Negative shutdown wait");
        requestStop();
        if (control.isHeldByCurrentThread()) return false;
        // An already-interrupted owner can still acquire a free lock and drain safely.
        if (!control.tryLock()
                && !control.tryLock(
                        TimeUnit.NANOSECONDS.convert(waitForOwner), TimeUnit.NANOSECONDS))
            return false;
        try {
            drain(null);
            return true;
        } finally {
            control.unlock();
        }
    }

    @Override
    public void close() {
        requestStop();
        if (control.isHeldByCurrentThread()) return;
        control.lock();
        try {
            drain(null);
        } finally {
            control.unlock();
        }
    }

    private void drain(Throwable startupFailure) {
        if (current.phase == Phase.STOPPED || current.phase == Phase.FAILED) return;
        var last = current;
        current = new Snapshot(Phase.STOPPING, last.step, last.timings);
        IllegalStateException shutdownFailure = null;
        boolean interrupted =
                Thread.interrupted() || startupFailure instanceof InterruptedException;
        try {
            for (var group : cleanup.values()) {
                while (!group.isEmpty()) {
                    try {
                        group.removeFirst().run();
                    } catch (Throwable error) {
                        interrupted |= error instanceof InterruptedException;
                        if (startupFailure != null) {
                            if (error != startupFailure) startupFailure.addSuppressed(error);
                        } else {
                            if (shutdownFailure == null) {
                                shutdownFailure =
                                        new IllegalStateException("Server shutdown incomplete");
                            }
                            shutdownFailure.addSuppressed(error);
                        }
                    } finally {
                        // Allow a later writer drain or client close to complete before restoring
                        // it.
                        interrupted |= Thread.interrupted();
                    }
                }
            }
        } finally {
            cleanup.clear();
            current =
                    new Snapshot(
                            startupFailure == null && shutdownFailure == null
                                    ? Phase.STOPPED
                                    : Phase.FAILED,
                            last.step,
                            last.timings);
            if (interrupted) Thread.currentThread().interrupt();
        }
        if (shutdownFailure != null) throw shutdownFailure;
    }
}
