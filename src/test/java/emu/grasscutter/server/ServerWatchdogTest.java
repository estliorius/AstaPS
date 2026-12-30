package emu.grasscutter.server;

import static org.junit.jupiter.api.Assertions.*;

import com.mongodb.client.MongoDatabase;

import dev.morphia.Datastore;

import org.bson.Document;
import org.junit.jupiter.api.Test;

import java.lang.reflect.Proxy;
import java.util.ArrayList;
import java.util.List;

class ServerWatchdogTest {
    @Test
    void hybridUsesOneObservationButSplitChecksBothDatastores() {
        var events = new ArrayList<String>();
        var game = store(() -> events.add("game"));
        var accounts = store(() -> events.add("accounts"));
        ServerWatchdog.ping(game, game);
        assertEquals(List.of("game"), events);
        events.clear();
        ServerWatchdog.ping(game, accounts);
        assertEquals(List.of("game", "accounts"), events);
    }

    @Test
    void eitherMissingOrUnreachableAccountStoreFailsReadiness() {
        var game = store(() -> {});
        assertThrows(IllegalStateException.class, () -> ServerWatchdog.ping(game, null));
        var unavailable = new IllegalStateException("offline");
        var accounts =
                store(() -> {
                    throw unavailable;
                });
        assertSame(
                unavailable,
                assertThrows(
                        IllegalStateException.class, () -> ServerWatchdog.ping(game, accounts)));
    }

    private static Datastore store(Runnable ping) {
        var loader = ServerWatchdogTest.class.getClassLoader();
        var db =
                Proxy.newProxyInstance(
                        loader,
                        new Class<?>[] {MongoDatabase.class},
                        (proxy, method, args) -> {
                            assertEquals("runCommand", method.getName());
                            assertEquals(new Document("ping", 1), args[0]);
                            ping.run();
                            return new Document("ok", 1);
                        });
        return (Datastore)
                Proxy.newProxyInstance(
                        loader,
                        new Class<?>[] {Datastore.class},
                        (proxy, method, args) -> {
                            assertEquals("getDatabase", method.getName());
                            return db;
                        });
    }
}
