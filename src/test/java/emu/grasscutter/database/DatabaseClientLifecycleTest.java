package emu.grasscutter.database;

import static org.junit.jupiter.api.Assertions.*;

import com.mongodb.client.MongoClient;
import emu.grasscutter.database.DatabaseManager.Clients;
import java.lang.reflect.Proxy;
import java.util.ArrayList;
import java.util.List;
import org.junit.jupiter.api.Test;

class DatabaseClientLifecycleTest {
    private final List<String> closed = new ArrayList<>();

    @Test
    void hybridModeKeepsTheClientAliveUntilShutdownAndClosesItOnce() {
        var game = client("game");
        var clients =
                Clients.open(
                        () -> game,
                        null,
                        (gameClient, dispatchClient) -> {
                            assertSame(game, gameClient);
                            assertNull(dispatchClient);
                        });
        assertTrue(closed.isEmpty());
        clients.close();
        clients.close();
        assertEquals(List.of("game"), closed);
    }

    @Test
    void identicalClientsAreNeverClosedTwice() {
        var shared = client("shared");
        var clients = Clients.open(() -> shared, () -> shared, (game, dispatch) -> {});
        clients.close();
        assertEquals(List.of("shared"), closed);
    }

    @Test
    void dispatchCreationFailureReleasesGameClient() {
        var failure = new IllegalArgumentException("Invalid dispatch configuration");
        assertSame(
                failure,
                assertThrows(
                        IllegalArgumentException.class,
                        () ->
                                Clients.open(
                                        () -> client("game"),
                                        () -> {
                                            throw failure;
                                        },
                                        (game, dispatch) -> fail("Did not open both clients"))));
        assertEquals(List.of("game"), closed);
    }

    @Test
    void mappingFailurePreservesTheOriginalCauseAndReleasesBothClients() {
        var mapping = new IllegalStateException("Index conflict");
        var cleanup = new IllegalArgumentException("Dispatch close failed");
        var failure =
                assertThrows(
                        IllegalStateException.class,
                        () ->
                                Clients.open(
                                        () -> client("game"),
                                        () -> client("dispatch", cleanup),
                                        (game, dispatch) -> {
                                            throw mapping;
                                        }));
        assertSame(mapping, failure);
        assertArrayEquals(new Throwable[] {cleanup}, failure.getSuppressed());
        assertEquals(List.of("dispatch", "game"), closed);
    }

    @Test
    void shutdownAttemptsBothClosesEvenIfBothFail() {
        var first = new IllegalStateException("Dispatch close failed");
        var second = new IllegalStateException("Game close failed");
        var clients =
                Clients.open(
                        () -> client("game", second),
                        () -> client("dispatch", first),
                        (game, dispatch) -> {});
        assertSame(first, assertThrows(IllegalStateException.class, clients::close));
        assertArrayEquals(new Throwable[] {second}, first.getSuppressed());
        clients.close();
        assertEquals(List.of("dispatch", "game"), closed);
    }

    private MongoClient client(String name) {
        return client(name, null);
    }

    private MongoClient client(String name, RuntimeException closeFailure) {
        return (MongoClient)
                Proxy.newProxyInstance(
                        MongoClient.class.getClassLoader(),
                        new Class<?>[] {MongoClient.class},
                        (proxy, method, args) -> {
                            assertEquals("close", method.getName());
                            closed.add(name);
                            if (closeFailure != null) throw closeFailure;
                            return null;
                        });
    }
}
