package emu.grasscutter.database;

import com.mongodb.MongoException;
import com.mongodb.MongoWriteException;
import com.mongodb.client.MongoDatabase;
import com.mongodb.client.model.FindOneAndUpdateOptions;
import com.mongodb.client.model.ReturnDocument;

import dev.morphia.Datastore;

import org.bson.Document;

import java.util.List;

/** Atomic Mongo operations. Callers must already hold synchronous write admission. */
final class MongoCounterStore {
    private static final String PLAYER_UID_RESERVATIONS = "player_uid_reservations";

    private MongoCounterStore() {}

    static int reserveNextId(Datastore datastore, String counterName, int floor) {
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

    static boolean tryReservePlayerUid(MongoDatabase database, int uid) {
        try {
            database.getCollection(PLAYER_UID_RESERVATIONS).insertOne(new Document("_id", uid));
            return true;
        } catch (MongoWriteException e) {
            if (isDuplicateKey(e)) return false;
            throw e;
        }
    }
}
