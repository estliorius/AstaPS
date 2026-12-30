package emu.grasscutter.database;

import static emu.grasscutter.config.Configuration.DATABASE;

import com.mongodb.MongoCommandException;
import com.mongodb.MongoException;
import com.mongodb.MongoWriteException;
import com.mongodb.client.*;
import com.mongodb.client.model.FindOneAndUpdateOptions;
import com.mongodb.client.model.ReturnDocument;
import dev.morphia.*;
import dev.morphia.annotations.Entity;
import dev.morphia.mapping.*;
import emu.grasscutter.Grasscutter;
import emu.grasscutter.Grasscutter.ServerRunMode;
import emu.grasscutter.game.Account;
import java.util.List;
import java.util.function.BiConsumer;
import java.util.function.Supplier;
import org.bson.Document;

public final class DatabaseManager {
    private static final int DEFAULT_COUNTER_START = 10_000;
    private static final String PLAYER_UID_COUNTER = "PlayerUid";
    private static final String PLAYER_UID_RESERVATIONS = "player_uid_reservations";
    private static volatile Datastore gameDatastore;
    private static volatile Datastore dispatchDatastore;
    private static Clients clients;

    public static Datastore getGameDatastore() {
        return gameDatastore;
    }

    public static Datastore getAccountDatastore() {
        if (Grasscutter.getRunMode() == ServerRunMode.HYBRID) return gameDatastore;
        else return dispatchDatastore;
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

    // Morphia 2.4 deprecated reflective mapping, but these entities are discovered at runtime.
    @SuppressWarnings("removal")
    private static void initializeDatastores(MongoClient gameClient, MongoClient dispatchClient) {
        var options = MapperOptions.builder().storeEmpties(true).storeNulls(false).build();
        var game = Morphia.createDatastore(gameClient, DATABASE.game.collection, options);
        var entities =
                Grasscutter.reflector.getTypesAnnotatedWith(Entity.class).stream()
                        .filter(DatabaseManager::isMappedEntity)
                        .toArray(Class<?>[]::new);
        game.getMapper().map(entities);
        ensureIndexes(game, DATABASE.game.collection);

        Datastore dispatch = null;
        if (dispatchClient != null) {
            dispatch = Morphia.createDatastore(dispatchClient, DATABASE.server.collection, options);
            dispatch.getMapper().map(DatabaseCounter.class, Account.class);
            ensureIndexes(dispatch, DATABASE.server.collection);
        }

        // Do not expose a partially initialized store if mapping or index creation fails.
        dispatchDatastore = dispatch;
        gameDatastore = game;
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

    /**
     * Whether a discovered class should be mapped.
     *
     * <p>Reflections returns every subclass of an annotated type, and test doubles extend entity
     * classes. Morphia 2.5 rejects two entities sharing a discriminator (the simple class name), so
     * classes loaded from a test output directory must not enter the mapping.
     */
    private static boolean isMappedEntity(Class<?> cls) {
        Entity entity = cls.getAnnotation(Entity.class);
        if (entity == null || entity.value().equals(Mapper.IGNORED_FIELDNAME)) return false;
        var source = cls.getProtectionDomain().getCodeSource();
        if (source == null || source.getLocation() == null) return true;
        var path = source.getLocation().getPath();
        return !(path.contains("classes/java/test")
                || path.contains("classes/kotlin/test")
                || path.contains("test-classes"));
    }

    /** Index conflicts require a targeted migration. Never remove unrelated or custom indexes. */
    @SuppressWarnings("removal") // See initialize(); indexes are applied after mapping at runtime.
    static void ensureIndexes(Datastore datastore, String databaseName) {
        try {
            datastore.ensureIndexes();
        } catch (MongoCommandException e) {
            if (e.getCode() != 85 && e.getCode() != 86) throw e;
            throw new IllegalStateException(
                    "MongoDB index conflict in database '"
                            + databaseName
                            + "'. Inspect the conflicting index with getIndexes() and reconcile its"
                            + " keys and options before restarting. No indexes were dropped. "
                            + e.getErrorMessage(),
                    e);
        }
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
                () -> reserveNextIdAdmitted(datastore, counterName, floor));
    }

    private static int reserveNextIdAdmitted(Datastore datastore, String counterName, int floor) {
        if (floor < 0 || floor == Integer.MAX_VALUE) {
            throw new IllegalStateException("No more ids are available for " + counterName);
        }

        var counters = datastore.getDatabase().getCollection("counters");
        // A missing count is valid only for an upsert's new document. Existing records must have
        // a scalar integer with room for one more ID. Mongo's $type can also match array elements.
        var validCount =
                new Document("$type", List.of("int", "long"))
                        .append("$not", new Document("$type", "array"))
                        .append("$gte", 0)
                        .append("$lt", Integer.MAX_VALUE);
        var filter = new Document("_id", counterName).append("count", validCount);
        var base = new Document("$max", List.of("$count", (long) floor));
        var next = new Document("$add", List.of(base, 1L));
        var update = List.of(new Document("$set", new Document("count", next)));
        var options =
                new FindOneAndUpdateOptions().upsert(true).returnDocument(ReturnDocument.AFTER);

        Document counter;
        try {
            counter = counters.findOneAndUpdate(filter, update, options);
        } catch (MongoException e) {
            if (e.getCode() != 11000) throw e;
            // Another process may have inserted this key concurrently. Retry only an update:
            // an exhausted or malformed counter also collides on _id and must never be reset.
            counter = counters.findOneAndUpdate(filter, update, options.upsert(false));
            if (counter == null) {
                throw new IllegalStateException("Invalid or exhausted counter " + counterName, e);
            }
        }
        if (counter == null
                || !(counter.get("count") instanceof Long reserved)
                || reserved <= floor
                || reserved > Integer.MAX_VALUE) {
            throw new IllegalStateException("Could not reserve id from counter " + counterName);
        }
        return reserved.intValue();
    }

    private static boolean isDuplicateKey(MongoWriteException e) {
        return e.getError() != null && e.getError().getCode() == 11000;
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
        return DatabaseHelper.callSynchronousDatabaseWrite(() -> tryReservePlayerUidAdmitted(uid));
    }

    private static boolean tryReservePlayerUidAdmitted(int uid) {
        try {
            getGameDatabase()
                    .getCollection(PLAYER_UID_RESERVATIONS)
                    .insertOne(new Document("_id", uid));
            return true;
        } catch (MongoWriteException e) {
            if (isDuplicateKey(e)) return false;
            throw e;
        }
    }
}
