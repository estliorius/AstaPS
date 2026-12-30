package emu.grasscutter.database;

import static emu.grasscutter.config.Configuration.DATABASE;

import com.mongodb.client.*;
import dev.morphia.Datastore;
import dev.morphia.annotations.Entity;
import emu.grasscutter.Grasscutter;
import emu.grasscutter.Grasscutter.ServerRunMode;
import java.util.function.BiConsumer;
import java.util.function.Supplier;

public final class DatabaseManager {
    private static final int DEFAULT_COUNTER_START = 10_000;
    private static final String PLAYER_UID_COUNTER = "PlayerUid";
    private static volatile Datastore gameDatastore;
    private static volatile Datastore dispatchDatastore;
    private static Clients clients;

    public static Datastore getGameDatastore() {
        return gameDatastore;
    }

    public static Datastore getAccountDatastore() {
        // The volatile game reference is published last and cleared first.
        var game = gameDatastore;
        if (game == null) return null;
        return Grasscutter.getRunMode() == ServerRunMode.HYBRID ? game : dispatchDatastore;
    }

    public static MongoDatabase getGameDatabase() {
        return getGameDatastore().getDatabase();
    }

    public static synchronized void initialize() {
        if (clients != null) return;
        clients =
                Clients.open(
                        () -> MongoClients.create(DATABASE.game.connectionUri),
                        Grasscutter.getRunMode() == ServerRunMode.HYBRID
                                ? null
                                : () -> MongoClients.create(DATABASE.server.connectionUri),
                        DatabaseManager::initializeDatastores);
    }

    private static void initializeDatastores(MongoClient gameClient, MongoClient dispatchClient) {
        var mapped =
                MongoDatastores.map(
                        gameClient,
                        DATABASE.game.collection,
                        dispatchClient,
                        dispatchClient == null ? null : DATABASE.server.collection,
                        Grasscutter.reflector.getTypesAnnotatedWith(Entity.class));
        dispatchDatastore = mapped.dispatch();
        gameDatastore = mapped.game();
    }

    /** Called after the server has stopped accepting and drained its database writes. */
    public static synchronized void shutdown() {
        if (clients == null) return;
        var owned = clients;
        clients = null;
        gameDatastore = null;
        dispatchDatastore = null;
        owned.close();
    }

    /** One client in hybrid mode, otherwise one per configured datastore. */
    static final class Clients implements AutoCloseable {
        private MongoClient game;
        private MongoClient dispatch;

        static Clients open(
                Supplier<MongoClient> openGame,
                Supplier<MongoClient> openDispatch,
                BiConsumer<MongoClient, MongoClient> initialize) {
            var owned = new Clients();
            try {
                owned.game = openGame.get();
                if (openDispatch != null) owned.dispatch = openDispatch.get();
                initialize.accept(owned.game, owned.dispatch);
                return owned;
            } catch (RuntimeException | Error failure) {
                try {
                    owned.close();
                } catch (RuntimeException | Error closeFailure) {
                    if (failure != closeFailure) failure.addSuppressed(closeFailure);
                }
                throw failure;
            }
        }

        @Override
        public synchronized void close() {
            var gameClient = game;
            var dispatchClient = dispatch;
            game = null;
            dispatch = null;
            // Closing dispatch must not prevent closing game, even when both closes fail.
            try (gameClient) {
                if (dispatchClient != null && dispatchClient != gameClient) dispatchClient.close();
            }
        }
    }

    static void ensureIndexes(Datastore datastore, String databaseName) {
        MongoDatastores.ensureIndexes(datastore, databaseName);
    }

    /**
     * Reserves and returns the next integer from a Mongo counter.
     *
     * <p>The increment happens in Mongo before this method returns. The optional floor only moves a
     * stale counter forward; it never moves one backwards. This remains correct when several server
     * processes share the same database.
     */
    static int reserveNextId(Datastore datastore, String counterName, int floor) {
        return DatabaseHelper.callSynchronousDatabaseWrite(
                () -> MongoCounterStore.reserveNextId(datastore, counterName, floor));
    }

    public static int getNextId(Class<?> c) {
        // Keep counters in the game database, which is where older AstaPS versions stored them.
        // Moving the account counter to the dispatch database would reset upgraded installations.
        return reserveNextId(getGameDatastore(), c.getSimpleName(), DEFAULT_COUNTER_START);
    }

    public static int getNextId(Object o) {
        return getNextId(o.getClass());
    }

    static int reserveNextPlayerUid(int highestExistingUid) {
        return reserveNextId(
                getGameDatastore(), PLAYER_UID_COUNTER, Math.max(0, highestExistingUid));
    }

    static boolean tryReservePlayerUid(int uid) {
        return DatabaseHelper.callSynchronousDatabaseWrite(
                () -> MongoCounterStore.tryReservePlayerUid(getGameDatabase(), uid));
    }
}
