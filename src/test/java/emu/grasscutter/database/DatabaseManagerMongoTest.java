package emu.grasscutter.database;

import static com.mongodb.client.model.Filters.eq;
import static com.mongodb.client.model.Indexes.ascending;
import static org.junit.jupiter.api.Assertions.*;

import com.mongodb.ConnectionString;
import com.mongodb.MongoClientSettings;
import com.mongodb.client.MongoClient;
import com.mongodb.client.MongoClients;
import com.mongodb.client.model.IndexOptions;
import com.mongodb.event.CommandListener;
import com.mongodb.event.CommandStartedEvent;
import dev.morphia.Datastore;
import dev.morphia.Morphia;
import dev.morphia.annotations.Entity;
import dev.morphia.annotations.Id;
import dev.morphia.annotations.Indexed;
import emu.grasscutter.ServerResourceFixture;
import emu.grasscutter.game.gacha.GachaRecord;
import java.util.*;
import java.util.concurrent.*;
import org.bson.Document;
import org.bson.types.ObjectId;
import org.junit.jupiter.api.*;
import org.junit.jupiter.api.condition.EnabledIfEnvironmentVariable;
import org.junit.jupiter.api.extension.ExtendWith;

/** Uses disposable local databases, never the configured game or dispatch database. */
@Tag("integration")
@EnabledIfEnvironmentVariable(named = "ASTAPS_DATABASE_MONGO_TEST", matches = "1")
@ExtendWith(ServerResourceFixture.class)
class DatabaseManagerMongoTest {
    private final String name = "astaps_db_test_" + UUID.randomUUID().toString().replace("-", "");
    private final Queue<String> commands = new ConcurrentLinkedQueue<>();
    private MongoClient client;
    private Datastore store;

    @BeforeEach
    void connect() {
        var uri = new ConnectionString("mongodb://127.0.0.1:27017/?serverSelectionTimeoutMS=3000");
        var listener =
                new CommandListener() {
                    @Override
                    public void commandStarted(CommandStartedEvent event) {
                        if (name.equals(event.getDatabaseName())) {
                            commands.add(event.getCommandName());
                        }
                    }
                };
        client =
                MongoClients.create(
                        MongoClientSettings.builder()
                                .applyConnectionString(uri)
                                .addCommandListener(listener)
                                .build());
        store = Morphia.createDatastore(client, name);
    }

    @AfterEach
    void cleanUp() {
        if (client == null) return;
        try (var connection = client) {
            connection.getDatabase(name).drop();
        }
    }

    @Test
    void playerUidClaimIsUniqueInItsOwnCollection() {
        var database = store.getDatabase();
        assertTrue(MongoCounterStore.tryReservePlayerUid(database, 12345));
        assertFalse(MongoCounterStore.tryReservePlayerUid(database, 12345));
        assertTrue(MongoCounterStore.tryReservePlayerUid(database, 12346));
        assertEquals(2, database.getCollection("player_uid_reservations").countDocuments());
    }

    @Test
    @SuppressWarnings("removal")
    void historyPagesShareFiltersAndBreakTimestampTiesAcrossBoundaries() {
        store.getMapper().map(GachaRecord.class);
        var history = new GachaRecordRepository(store);
        assertEquals(0, history.pageCount(7, 2, 2));
        for (int i = 1; i <= 5; i++) {
            var row = new GachaRecord(i, 7, 2);
            row.setId(new ObjectId("00000000000000000000000" + i));
            row.setTransactionDate(new Date(1000));
            store.save(row);
        }
        store.save(new GachaRecord(6, 7, 1));
        store.save(new GachaRecord(7, 8, 2));

        assertEquals(3, history.pageCount(7, 2, 2));
        assertEquals(1, history.pageCount(7, 2, 5));
        assertEquals(
                List.of(3, 2),
                history.page(7, 2, 1, 2).stream().map(GachaRecord::getItemID).toList());
        assertEquals(1, history.page(7, 2, 2, 2).getFirst().getItemID());
        assertTrue(history.page(7, 2, 3, 2).isEmpty());
    }

    @Test
    void concurrentFirstReservationsAreDistinctAndContiguous() throws Exception {
        int floor = 10_000;
        int count = 64;
        var start = new CountDownLatch(1);
        var reserved = new HashSet<Integer>();
        try (var executor = Executors.newVirtualThreadPerTaskExecutor()) {
            var futures = new ArrayList<Future<Integer>>();
            for (int i = 0; i < count; i++) {
                futures.add(
                        executor.submit(() -> {
                            start.await();
                            return DatabaseManager.reserveNextId(store, "fresh", floor);
                        }));
            }
            start.countDown();
            for (var future : futures) assertTrue(reserved.add(future.get(15, TimeUnit.SECONDS)));
        }
        for (int i = 1; i <= count; i++) assertTrue(reserved.contains(floor + i));
    }

    @Test
    void singleCommandRaisesStaleInt32AndNeverLowersCurrentCount() {
        var counters = store.getDatabase().getCollection("counters");
        counters.insertOne(new Document("_id", "legacy").append("count", 2));
        commands.clear();
        assertEquals(101, DatabaseManager.reserveNextId(store, "legacy", 100));
        assertEquals(102, DatabaseManager.reserveNextId(store, "legacy", 1));
        assertEquals(1, DatabaseManager.reserveNextId(store, "fresh", 0));
        assertEquals(3, commands.size());
        assertTrue(commands.stream().allMatch("findAndModify"::equalsIgnoreCase));
        assertEquals(102L, counters.find(eq("_id", "legacy")).first().get("count"));
    }

    @Test
    void exhaustedCounterNeverWrapsOrIssuesTheLastIdTwice() {
        int max = Integer.MAX_VALUE;
        assertEquals(max, DatabaseManager.reserveNextId(store, "last", max - 1));
        assertThrows(
                IllegalStateException.class, () -> DatabaseManager.reserveNextId(store, "last", 0));
        assertThrows(
                IllegalStateException.class,
                () -> DatabaseManager.reserveNextId(store, "new", max));
        var counters = store.getDatabase().getCollection("counters");
        assertEquals((long) max, counters.find(eq("_id", "last")).first().get("count"));
        assertNull(counters.find(eq("_id", "new")).first());
    }

    @Test
    void malformedCountersCannotBeSilentlyReseeded() {
        var counters = store.getDatabase().getCollection("counters");
        var invalid = Arrays.asList(null, -1, 1.5, "3", List.of(4), Long.MAX_VALUE);
        var documents = new ArrayList<Document>();
        documents.add(new Document("_id", "missing"));
        for (var count : invalid) {
            documents.add(new Document("_id", "bad" + documents.size()).append("count", count));
        }
        counters.insertMany(documents);
        for (var document : documents) {
            var key = document.getString("_id");
            assertThrows(
                    IllegalStateException.class,
                    () -> DatabaseManager.reserveNextId(store, key, 10_000),
                    key);
            assertEquals(document, counters.find(eq("_id", key)).first());
        }
    }

    @Test
    @SuppressWarnings("removal") // Same reflective entity mapping as DatabaseManager.initialize.
    void conflictingIndexLeavesCustomIndexesIntact() {
        var managed = store.getDatabase().getCollection("index_test");
        var other = store.getDatabase().getCollection("other");
        managed.createIndex(ascending("ownerId"), new IndexOptions().unique(true));
        other.createIndex(ascending("custom"));
        var managedIndexes = managed.listIndexes().into(new ArrayList<>());
        var otherIndexes = other.listIndexes().into(new ArrayList<>());
        store.getMapper().map(IndexedDocument.class);
        assertThrows(IllegalStateException.class, () -> DatabaseManager.ensureIndexes(store, name));
        assertEquals(managedIndexes, managed.listIndexes().into(new ArrayList<>()));
        assertEquals(otherIndexes, other.listIndexes().into(new ArrayList<>()));
    }

    @Entity(value = "index_test", useDiscriminator = false)
    public static class IndexedDocument {
        @Id int id;
        @Indexed int ownerId;
    }
}
