package emu.grasscutter.server.http.documentation;

import static org.junit.jupiter.api.Assertions.*;

import java.util.Collections;
import java.util.concurrent.*;
import java.util.concurrent.atomic.AtomicInteger;
import org.junit.jupiter.api.Test;
import org.junit.jupiter.api.Timeout;

class GachaMappingRequestHandlerTest {
    @Test
    @Timeout(20)
    void concurrentFirstRequestsShareOneLazyGeneration() throws Exception {
        var calls = new AtomicInteger();
        var handler = new GachaMappingRequestHandler(() -> "generation-" + calls.incrementAndGet());
        assertEquals(0, calls.get());

        var start = new CyclicBarrier(8);
        try (var pool = Executors.newFixedThreadPool(8)) {
            Callable<String> firstRequest =
                    () -> {
                        start.await(10, TimeUnit.SECONDS);
                        return handler.mapping();
                    };
            for (var result : pool.invokeAll(Collections.nCopies(8, firstRequest))) {
                assertEquals("generation-1", result.get());
            }
        }
        assertEquals("generation-1", handler.mapping());
        assertEquals(1, calls.get());
    }

    @Test
    void failedGenerationIsNotPublished() {
        var calls = new AtomicInteger();
        var handler =
                new GachaMappingRequestHandler(() -> {
                    if (calls.incrementAndGet() == 1) throw new IllegalStateException("unavailable");
                    return "{}";
                });
        assertThrows(IllegalStateException.class, handler::mapping);
        assertEquals("{}", handler.mapping());
        assertEquals("{}", handler.mapping());
        assertEquals(2, calls.get());
    }
}
