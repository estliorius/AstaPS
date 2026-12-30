package emu.grasscutter.database;

import static org.junit.jupiter.api.Assertions.*;

import com.mongodb.MongoCommandException;
import com.mongodb.ServerAddress;
import dev.morphia.Datastore;
import java.lang.reflect.Proxy;
import java.util.concurrent.atomic.AtomicInteger;
import org.bson.BsonDocument;
import org.junit.jupiter.params.ParameterizedTest;
import org.junit.jupiter.params.provider.ValueSource;

class DatabaseIndexTest {
    @ParameterizedTest
    @ValueSource(ints = {85, 86, 13})
    void indexErrorsAbortStartupWithoutDroppingIndexes(int code) {
        var failure =
                new MongoCommandException(
                        BsonDocument.parse(
                                "{ok: 0, code: " + code + ", errmsg: 'index ownerId_1'}"),
                        new ServerAddress("localhost"));
        var calls = new AtomicInteger();
        var datastore =
                (Datastore)
                        Proxy.newProxyInstance(
                                Datastore.class.getClassLoader(),
                                new Class<?>[] {Datastore.class},
                                (proxy, method, args) -> {
                                    assertEquals("ensureIndexes", method.getName());
                                    calls.incrementAndGet();
                                    throw failure;
                                });

        if (code == 13) {
            assertSame(
                    failure,
                    assertThrows(
                            MongoCommandException.class,
                            () -> DatabaseManager.ensureIndexes(datastore, "test_db")));
        } else {
            var conflict =
                    assertThrows(
                            IllegalStateException.class,
                            () -> DatabaseManager.ensureIndexes(datastore, "test_db"));
            assertSame(failure, conflict.getCause());
            assertTrue(conflict.getMessage().contains("test_db"));
            assertTrue(conflict.getMessage().contains("ownerId_1"));
        }
        assertEquals(1, calls.get());
    }
}
