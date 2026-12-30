package emu.grasscutter.server.http.documentation;

import static org.junit.jupiter.api.Assertions.*;

import java.util.Collections;
import java.util.concurrent.*;
import java.util.concurrent.atomic.AtomicLong;
import org.junit.jupiter.api.Test;
import org.junit.jupiter.api.Timeout;

class HandbookRequestWindowTest {
    @Test
    void firstRequestAfterIdleTimeDoesNotMoveTheNextBoundary() {
        var now = new AtomicLong(100);
        var window = new HandbookHandler.RequestWindow(now::get);
        assertTrue(window.allow("first", 3, 2));
        assertFalse(window.allow("first", 3, 2));
        assertTrue(window.allow("second", 3, 2));
        now.addAndGet(TimeUnit.SECONDS.toNanos(9) - 1);
        assertTrue(window.allow("first", 3, 2));
        assertFalse(window.allow("first", 3, 2));
        now.incrementAndGet();
        assertTrue(window.allow("first", 3, 2));
        assertTrue(window.allow("second", 3, 2));
        assertFalse(window.allow("other", 0, 10));
    }

    @Test
    @Timeout(20)
    void concurrentRequestsConsumeTheSameAllowance() throws Exception {
        var window = new HandbookHandler.RequestWindow(() -> 100L);
        var start = new CyclicBarrier(8);
        try (var pool = Executors.newFixedThreadPool(8)) {
            Callable<Boolean> request =
                    () -> {
                        start.await(10, TimeUnit.SECONDS);
                        return window.allow("first", 3, 5);
                    };
            int accepted = 0;
            for (var result : pool.invokeAll(Collections.nCopies(8, request))) {
                if (result.get()) accepted++;
            }
            assertEquals(4, accepted);
        }
    }
}
