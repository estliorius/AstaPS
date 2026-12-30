package emu.grasscutter.database;

import static org.junit.jupiter.api.Assertions.*;

import dev.morphia.Datastore;

import emu.grasscutter.game.inventory.GameItem;

import org.junit.jupiter.api.Test;

import java.lang.reflect.Proxy;
import java.time.Duration;
import java.util.ConcurrentModificationException;
import java.util.List;
import java.util.concurrent.*;
import java.util.concurrent.atomic.AtomicInteger;

class DatabaseWritesTest {
    @Test
    void retryFinishesBeforeDeleteAndOtherStoresUseTheirOwnPools() {
        var events = new ConcurrentLinkedQueue<String>();
        var attempts = new AtomicInteger();
        var game = recordingStore(events, attempts);
        var accounts = recordingStore(events, null);
        var writes = new DatabaseWrites(pools(), () -> game, () -> accounts);
        try {
            var document = new Object();
            writes.saveGame(document);
            writes.deleteGame(document);
            writes.saveAccount(new Object());
            writes.deleteItem(new GameItem());
        } finally {
            assertTrue(writes.manager.shutdown(Duration.ofSeconds(5)).completed());
        }
        assertEquals(2, attempts.get());
        assertEquals(
                List.of("general/save", "general/save", "general/delete"),
                events.stream().filter(event -> event.startsWith("general/")).toList());
        assertTrue(events.contains("account/save"));
        assertTrue(events.contains("item/delete"));
        assertEquals(5, events.size());
    }

    @Test
    void fetchPropagatesQueryErrorsAndRejectsAfterShutdown() throws Exception {
        var writes = new DatabaseWrites(pools(), () -> null, () -> null);
        try {
            var result = writes.fetch(() -> Thread.currentThread().getName());
            assertEquals("general", result.get(3, TimeUnit.SECONDS));
            var cause = new IllegalStateException();
            var failed =
                    writes.fetch(() -> {
                        throw cause;
                    });
            var error =
                    assertThrows(ExecutionException.class, () -> failed.get(3, TimeUnit.SECONDS));
            assertSame(cause, error.getCause());
        } finally {
            assertTrue(writes.manager.shutdown(Duration.ofSeconds(5)).completed());
        }
        assertThrows(RejectedExecutionException.class, () -> writes.fetch(() -> 1));
    }

    private static DatabaseWriterPools pools() {
        return new DatabaseWriterPools(
                pool("general"), pool("account"), pool("item"), pool("group"));
    }

    private static ExecutorService pool(String name) {
        return Executors.newSingleThreadExecutor(Thread.ofPlatform().name(name).factory());
    }

    private static Datastore recordingStore(
            ConcurrentLinkedQueue<String> events, AtomicInteger gameSaveAttempts) {
        return (Datastore)
                Proxy.newProxyInstance(
                        Datastore.class.getClassLoader(),
                        new Class<?>[] {Datastore.class},
                        (proxy, method, args) -> {
                            var op = method.getName();
                            events.add(Thread.currentThread().getName() + "/" + op);
                            if (op.equals("save")) {
                                if (gameSaveAttempts != null
                                        && gameSaveAttempts.incrementAndGet() == 1) {
                                    throw new ConcurrentModificationException();
                                }
                                return args[0];
                            }
                            return null;
                        });
    }
}
