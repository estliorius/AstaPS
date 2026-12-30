package emu.grasscutter.server.telemetry;

import emu.grasscutter.server.threading.JvmDeadlockSnapshot;
import emu.grasscutter.server.threading.ServerRuntimeSnapshot;

import java.util.Objects;
import java.util.concurrent.TimeUnit;
import java.util.function.LongSupplier;
import java.util.function.Supplier;

/** Shares the expensive JVM and operating-system probes across concurrent readers. */
public final class HostSampler {
    public record HostSample(ServerRuntimeSnapshot runtime, JvmDeadlockSnapshot deadlock) {
        public HostSample {
            Objects.requireNonNull(runtime);
            Objects.requireNonNull(deadlock);
        }
    }

    private final LongSupplier clock;
    private final Supplier<HostSample> collect;
    private HostSample sample;
    private long sampledAt;

    public HostSampler() {
        this(
                System::nanoTime,
                () ->
                        new HostSample(
                                ServerRuntimeSnapshot.collect(), JvmDeadlockSnapshot.collect()));
    }

    public HostSampler(LongSupplier clock, Supplier<HostSample> collect) {
        this.clock = Objects.requireNonNull(clock);
        this.collect = Objects.requireNonNull(collect);
    }

    /** A failed refresh never extends the validity of the previous reading. */
    public synchronized HostSample get() {
        if (sample == null || clock.getAsLong() - sampledAt >= TimeUnit.SECONDS.toNanos(1)) {
            sample = Objects.requireNonNull(collect.get());
            sampledAt = clock.getAsLong();
        }
        return sample;
    }
}
