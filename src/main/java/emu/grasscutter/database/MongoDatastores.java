package emu.grasscutter.database;

import com.mongodb.MongoCommandException;
import com.mongodb.client.MongoClient;

import dev.morphia.Datastore;
import dev.morphia.Morphia;
import dev.morphia.annotations.Entity;
import dev.morphia.mapping.Mapper;
import dev.morphia.mapping.MapperOptions;

import emu.grasscutter.game.Account;

import java.util.Collection;

/** Maps and checks both stores before the application publishes either of them. */
record MongoDatastores(Datastore game, Datastore dispatch) {
    @SuppressWarnings("removal") // This server discovers entities at runtime.
    static MongoDatastores map(
            MongoClient gameClient,
            String gameName,
            MongoClient dispatchClient,
            String dispatchName,
            Collection<Class<?>> discovered) {
        var options = MapperOptions.builder().storeEmpties(true).storeNulls(false).build();
        var game = Morphia.createDatastore(gameClient, gameName, options);
        var entities =
                discovered.stream()
                        .filter(MongoDatastores::isMappedEntity)
                        .toArray(Class<?>[]::new);
        game.getMapper().map(entities);
        ensureIndexes(game, gameName);

        Datastore dispatch = null;
        if (dispatchClient != null) {
            dispatch = Morphia.createDatastore(dispatchClient, dispatchName, options);
            dispatch.getMapper().map(DatabaseCounter.class, Account.class);
            ensureIndexes(dispatch, dispatchName);
        }
        return new MongoDatastores(game, dispatch);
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
    @SuppressWarnings("removal") // Entities are mapped reflectively at startup.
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
}
