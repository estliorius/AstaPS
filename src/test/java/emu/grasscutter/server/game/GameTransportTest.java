package emu.grasscutter.server.game;

import static org.junit.jupiter.api.Assertions.*;

import org.junit.jupiter.api.Test;
import org.junit.jupiter.api.Timeout;

import java.util.ArrayList;
import java.util.List;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.Executors;
import java.util.concurrent.atomic.AtomicInteger;

@Timeout(10)
class GameTransportTest {
    private final GameTransport transport = new GameTransport();

    @Test
    void failedBootBeforeKcpDoesNotStartLogicOrStopAnUninitializedTransport() {
        Runnable unexpected = () -> fail("No transport to release");
        transport.stopKcp(false, unexpected);
        transport.shutdown(false, unexpected, unexpected, unexpected);
    }

    @Test
    void concurrentLibraryAndApplicationHooksStopKcpOnce() throws Exception {
        var stops = new AtomicInteger();
        var saves = new AtomicInteger();
        var logic = new AtomicInteger();
        try (var workers = Executors.newVirtualThreadPerTaskExecutor()) {
            var library = workers.submit(() -> transport.stopKcp(true, stops::incrementAndGet));
            var application =
                    workers.submit(() ->
                            transport.shutdown(
                                    true,
                                    saves::incrementAndGet,
                                    stops::incrementAndGet,
                                    logic::incrementAndGet));
            library.get();
            application.get();
        }
        assertEquals(1, stops.get());
        assertEquals(1, saves.get());
        assertEquals(1, logic.get());
    }

    @Test
    void transportFailureStillClosesLogicAndRestoresInterrupt() {
        var events = new ArrayList<String>();
        try {
            assertThrows(
                    IllegalStateException.class,
                    () ->
                            transport.shutdown(
                                    true,
                                    () -> {
                                        events.add("save");
                                        Thread.currentThread().interrupt();
                                    },
                                    () -> {
                                        events.add("stop");
                                        throw new IllegalStateException("failed");
                                    },
                                    () -> {
                                        assertFalse(Thread.currentThread().isInterrupted());
                                        events.add("logic");
                                    }));
            assertTrue(Thread.currentThread().isInterrupted());
            assertEquals(List.of("save", "stop", "logic"), events);
        } finally {
            Thread.interrupted();
        }
    }

    @Test
    void aDelayedRetryCannotConnectAfterAdmissionCloses() throws Exception {
        var release = new CountDownLatch(1);
        var attempts = new AtomicInteger();
        transport.ifOpen(attempts::incrementAndGet);
        try (var workers = Executors.newVirtualThreadPerTaskExecutor()) {
            var delayed =
                    workers.submit(() -> {
                        release.await();
                        transport.ifOpen(attempts::incrementAndGet);
                        return null;
                    });
            try {
                assertTrue(transport.closeAdmission());
                assertTrue(transport.isClosing());
                assertFalse(transport.closeAdmission());
            } finally {
                release.countDown();
            }
            delayed.get();
        }
        assertEquals(1, attempts.get());
    }
}
