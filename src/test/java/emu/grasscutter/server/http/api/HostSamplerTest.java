package emu.grasscutter.server.http.api;

import static org.junit.jupiter.api.Assertions.*;

import emu.grasscutter.server.telemetry.HostSampler;
import emu.grasscutter.server.telemetry.HostSampler.HostSample;
import emu.grasscutter.server.threading.JvmDeadlockSnapshot;
import emu.grasscutter.server.threading.ServerRuntimeSnapshot;
import java.util.ArrayList;
import java.util.concurrent.*;
import java.util.concurrent.atomic.AtomicInteger;
import java.util.concurrent.atomic.AtomicLong;
import org.junit.jupiter.api.Test;
import org.junit.jupiter.api.Timeout;

class HostSamplerTest {
    @Test
    void failedRefreshDoesNotExtendTheDeadlineOfAnExpiredReading() {
        var clock = new AtomicLong();
        var scans = new AtomicInteger();
        var sampler =
                new HostSampler(
                        clock::get,
                        () -> {
                            if (scans.incrementAndGet() == 2) throw new IllegalStateException();
                            return MonitorFixture.dispatch().host();
                        });
        var first = sampler.get();
        clock.addAndGet(TimeUnit.SECONDS.toNanos(1));
        assertThrows(IllegalStateException.class, sampler::get);
        assertNotSame(first, sampler.get());
        assertEquals(3, scans.get());
    }

    @Test
    @Timeout(15)
    void concurrentReadersShareOneSampleUntilTheMonotonicDeadline() throws Exception {
        var clock = new AtomicLong(Long.MAX_VALUE - 100);
        var scans = new AtomicInteger();
        var sampler =
                new HostSampler(
                        clock::get,
                        () -> {
                            scans.incrementAndGet();
                            return new HostSample(
                                    ServerRuntimeSnapshot.collect(), JvmDeadlockSnapshot.collect());
                        });

        try (var pool = Executors.newVirtualThreadPerTaskExecutor()) {
            var results = new ArrayList<Future<HostSample>>();
            for (int i = 0; i < 32; i++) results.add(pool.submit(sampler::get));
            var first = results.getFirst().get();
            for (var result : results) assertSame(first, result.get());
            assertEquals(1, scans.get());

            clock.addAndGet(999_999_999L);
            assertSame(first, sampler.get());
            clock.incrementAndGet();
            assertNotSame(first, sampler.get());
            assertEquals(2, scans.get());
        }
    }
}
