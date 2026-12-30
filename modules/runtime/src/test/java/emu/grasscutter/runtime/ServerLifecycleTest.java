package emu.grasscutter.runtime;

import static emu.grasscutter.runtime.ServerLifecycle.Order.*;
import static emu.grasscutter.runtime.ServerLifecycle.Phase.*;

import static org.junit.jupiter.api.Assertions.*;

import emu.grasscutter.runtime.ServerLifecycle.Cleanup;
import emu.grasscutter.runtime.ServerLifecycle.Step;

import org.junit.jupiter.api.Test;
import org.junit.jupiter.api.Timeout;

import java.io.IOException;
import java.time.Duration;
import java.util.ArrayList;
import java.util.List;
import java.util.concurrent.*;
import java.util.concurrent.atomic.AtomicInteger;

@Timeout(10)
class ServerLifecycleTest {
    private final ServerLifecycle lifecycle = new ServerLifecycle();
    private final List<String> events = new ArrayList<>();

    private Cleanup cleanup(ServerLifecycle.Order order, String name) {
        return new Cleanup(
                order,
                () -> {
                    assertEquals(STOPPING, lifecycle.snapshot().phase());
                    events.add(name);
                });
    }

    @Test
    void stopsProducersFirstAndReversesAcquisitionWithinEachGroup() throws Exception {
        assertEquals(NEW, lifecycle.snapshot().phase());
        assertTrue(
                lifecycle.start(
                        List.of(
                                new Step("db", () -> events.add("open"), cleanup(STORAGE, "db")),
                                new Step(
                                        "workers",
                                        () -> {},
                                        cleanup(WORKERS, "executor"),
                                        cleanup(WRITERS, "queue")),
                                new Step(
                                        "listeners",
                                        () -> {},
                                        cleanup(INGRESS, "http"),
                                        cleanup(INGRESS, "ws")),
                                new Step(
                                        "jobs",
                                        () -> {},
                                        cleanup(SCHEDULED_WORK, "timer"),
                                        cleanup(SERVICES, "game")),
                                new Step(
                                        "extensions",
                                        () -> {},
                                        cleanup(EXTENSIONS, "plugin"),
                                        cleanup(MONITORS, "monitor")))));
        var ready = lifecycle.snapshot();
        assertEquals(READY, ready.phase());
        assertEquals(5, ready.timings().size());
        assertTrue(ready.timings().stream().allMatch(t -> t.millis() >= 0));
        assertThrows(UnsupportedOperationException.class, ready.timings()::clear);
        lifecycle.requestStop();
        assertEquals(STOPPING, lifecycle.snapshot().phase());
        lifecycle.close();
        lifecycle.close();
        assertTrue(lifecycle.stop(Duration.ZERO));
        assertEquals(
                List.of(
                        "open",
                        "monitor",
                        "ws",
                        "http",
                        "timer",
                        "plugin",
                        "game",
                        "executor",
                        "queue",
                        "db"),
                events);
        assertEquals(STOPPED, lifecycle.snapshot().phase());
        assertEquals(READY, ready.phase());
        assertThrows(IllegalStateException.class, () -> lifecycle.start(List.of()));
    }

    @Test
    void failureRollsBackThePartialStepAndPreservesThePrimaryFailure() {
        var failed = new IOException("bind");
        var second = new IllegalArgumentException("partial");
        var fatal = new AssertionError("close");
        var thrown =
                assertThrows(
                        IOException.class,
                        () ->
                                lifecycle.start(
                                        List.of(
                                                new Step(
                                                        "first",
                                                        () -> {},
                                                        cleanup(STORAGE, "close DB"),
                                                        new Cleanup(
                                                                WRITERS,
                                                                () -> {
                                                                    throw fatal;
                                                                })),
                                                new Step(
                                                        "socket",
                                                        () -> {
                                                            throw failed;
                                                        },
                                                        cleanup(INGRESS, "unbind"),
                                                        new Cleanup(
                                                                INGRESS,
                                                                () -> {
                                                                    throw second;
                                                                })),
                                                new Step(
                                                        "skipped",
                                                        () -> fail("must not start"),
                                                        cleanup(INGRESS, "unused")))));
        assertSame(failed, thrown);
        assertArrayEquals(new Throwable[] {second, fatal}, thrown.getSuppressed());
        lifecycle.close();
        assertEquals(List.of("unbind", "close DB"), events);
        assertEquals(FAILED, lifecycle.snapshot().phase());
        assertEquals("socket", lifecycle.snapshot().step());
        assertEquals("first", lifecycle.snapshot().timings().getFirst().step());
    }

    @Test
    void interruptedCloseStillDrainsWritersAndRestoresTheInterrupt() throws Exception {
        lifecycle.start(
                List.of(
                        new Step(
                                "start",
                                () -> {},
                                new Cleanup(
                                        WORKERS,
                                        () -> {
                                            throw new InterruptedException();
                                        }),
                                new Cleanup(
                                        WRITERS,
                                        () -> {
                                            assertFalse(Thread.currentThread().isInterrupted());
                                            events.add("save");
                                            Thread.currentThread().interrupt();
                                        }),
                                new Cleanup(
                                        STORAGE,
                                        () -> {
                                            assertFalse(Thread.currentThread().isInterrupted());
                                            events.add("close");
                                        }))));
        try {
            var failure = assertThrows(IllegalStateException.class, lifecycle::close);
            assertInstanceOf(InterruptedException.class, failure.getSuppressed()[0]);
            assertTrue(Thread.currentThread().isInterrupted());
            assertEquals(List.of("save", "close"), events);
            assertEquals(FAILED, lifecycle.snapshot().phase());
        } finally {
            Thread.interrupted();
        }
    }

    @Test
    void startupCanRequestItsOwnCancellationWithoutStartingDownstreamWork() throws Exception {
        assertFalse(
                lifecycle.start(
                        List.of(
                                new Step("release", lifecycle::close, cleanup(INGRESS, "stop")),
                                new Step("never", () -> fail("step after cancellation")))));
        assertEquals(List.of("stop"), events);
        assertEquals(STOPPED, lifecycle.snapshot().phase());
    }

    @Test
    void hookTimesOutWhileStartupOwnsAResourceThenStartupCleansItUp() throws Exception {
        var acquired = new CountDownLatch(1);
        var release = new CountDownLatch(1);
        try (var executor = Executors.newVirtualThreadPerTaskExecutor()) {
            var running =
                    executor.submit(() ->
                            lifecycle.start(
                                    List.of(
                                            new Step(
                                                    "blocked",
                                                    () -> {
                                                        acquired.countDown();
                                                        assertTrue(
                                                                release.await(5, TimeUnit.SECONDS));
                                                    },
                                                    cleanup(INGRESS, "release")))));
            try {
                assertTrue(acquired.await(5, TimeUnit.SECONDS));
                assertEquals(STARTING, lifecycle.snapshot().phase());
                assertEquals("blocked", lifecycle.snapshot().step());
                assertThrows(IllegalStateException.class, () -> lifecycle.start(List.of()));
                assertFalse(lifecycle.stop(Duration.ZERO));
                assertEquals(STOPPING, lifecycle.snapshot().phase());
                assertTrue(events.isEmpty());
            } finally {
                release.countDown();
            }
            assertFalse(running.get());
        }
        assertEquals(List.of("release"), events);
        assertEquals(STOPPED, lifecycle.snapshot().phase());
    }

    @Test
    void concurrentAndRecursiveCloseOnlyReleaseEachResourceOnce() throws Exception {
        var closes = new AtomicInteger();
        lifecycle.start(
                List.of(
                        new Step(
                                "plugin",
                                () -> {},
                                new Cleanup(
                                        EXTENSIONS,
                                        () -> {
                                            closes.incrementAndGet();
                                            lifecycle.close();
                                            assertFalse(lifecycle.stop(Duration.ZERO));
                                        }))));
        try (var executor = Executors.newVirtualThreadPerTaskExecutor()) {
            var work = new ArrayList<Future<?>>();
            for (int i = 0; i < 32; i++) work.add(executor.submit(lifecycle::close));
            for (var future : work) future.get();
        }
        assertEquals(1, closes.get());
        assertEquals(STOPPED, lifecycle.snapshot().phase());
    }

    @Test
    void anAlreadyInterruptedHookDrainsIdleServicesAndKeepsItsInterrupt() throws Exception {
        lifecycle.start(
                List.of(
                        new Step(
                                "writers",
                                () -> {},
                                new Cleanup(
                                        WRITERS,
                                        () -> {
                                            assertFalse(Thread.currentThread().isInterrupted());
                                            events.add("flushed");
                                        }))));
        Thread.currentThread().interrupt();
        try {
            assertTrue(lifecycle.stop(Duration.ofSeconds(Long.MAX_VALUE)));
            assertTrue(Thread.currentThread().isInterrupted());
            assertEquals(List.of("flushed"), events);
            assertEquals(STOPPED, lifecycle.snapshot().phase());
        } finally {
            Thread.interrupted();
        }
    }

    @Test
    void invalidPlanIsRejectedBeforeAnySideEffects() {
        var step = new Step("duplicate", () -> fail("invalid plan"));
        assertThrows(IllegalArgumentException.class, () -> lifecycle.start(List.of(step, step)));
        assertThrows(IllegalArgumentException.class, () -> new Step("  ", () -> {}));
        assertThrows(NullPointerException.class, () -> new Step("x", null));
        assertThrows(IllegalArgumentException.class, () -> lifecycle.stop(Duration.ofMillis(-1)));
        assertEquals(NEW, lifecycle.snapshot().phase());
        lifecycle.close();
        assertThrows(IllegalStateException.class, () -> lifecycle.start(List.of()));
    }
}
