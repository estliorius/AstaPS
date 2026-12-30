package emu.grasscutter.database;

import static com.mongodb.client.model.Filters.eq;

import com.mongodb.MongoWriteException;

import dev.morphia.Datastore;

import emu.grasscutter.Grasscutter;
import emu.grasscutter.game.Account;
import emu.grasscutter.game.inventory.GameItem;
import emu.grasscutter.game.world.SceneGroupInstance;

import org.bson.Document;

import java.util.ConcurrentModificationException;
import java.util.concurrent.CompletableFuture;
import java.util.function.Supplier;

/**
 * Routes application objects to writers. A datastore is obtained when a write runs, except for
 * partial account updates which must use the same store that encoded the document.
 */
final class DatabaseWrites {
    final DatabaseWriterPools pools;
    final DatabaseWriterManager manager;
    private final Supplier<Datastore> game;
    private final Supplier<Datastore> accounts;
    private final ItemPersistenceService items;

    DatabaseWrites(
            DatabaseWriterPools pools, Supplier<Datastore> game, Supplier<Datastore> accounts) {
        this.pools = pools;
        this.manager = new DatabaseWriterManager(pools.named());
        this.game = game;
        this.accounts = accounts;
        items =
                new ItemPersistenceService(
                        manager,
                        pools.item(),
                        this::saveWithRetry,
                        item -> game.get().delete(item));
    }

    /** Whole-document saves and field updates for this ID must share one ordering key. */
    private record AccountKey(String id) {}

    void updateAccountFields(Datastore store, Account account, Document update) {
        manager.submitOrderedUncapped(
                pools.account(),
                new AccountKey(account.getId()),
                () ->
                        store.getDatabase()
                                .getCollection("accounts")
                                .updateOne(eq("_id", account.getId()), update));
    }

    void saveAccount(Object object) {
        Runnable save = () -> accounts.get().save(object);
        if (object instanceof Account account) submitAccountSave(account, save);
        else manager.submit(pools.account(), save);
    }

    private void submitAccountSave(Account account, Runnable save) {
        if (account.getId() == null) {
            manager.submit(pools.account(), save);
        } else {
            manager.submitOrderedUncapped(pools.account(), new AccountKey(account.getId()), save);
        }
    }

    void saveGame(Object object) {
        if (object instanceof GameItem item) {
            items.save(item);
        } else if (object instanceof SceneGroupInstance group) {
            manager.submitSave(pools.group(), group, () -> saveWithRetry(group));
        } else if (object instanceof Account account) {
            submitAccountSave(account, () -> saveWithRetry(account));
        } else {
            manager.submitSave(pools.general(), object, () -> saveWithRetry(object));
        }
    }

    void deleteGame(Object object) {
        manager.submitDelete(pools.general(), object, () -> game.get().delete(object));
    }

    void deleteItem(GameItem item) {
        items.delete(item);
    }

    void submit(Runnable task) {
        manager.submit(pools.general(), task);
    }

    <T> CompletableFuture<T> fetch(Supplier<T> query) {
        var result = new CompletableFuture<T>();
        submit(() -> {
            try {
                result.complete(query.get());
            } catch (Exception failure) {
                result.completeExceptionally(failure);
            }
        });
        return result;
    }

    /**
     * Saves on the executor, retrying the two failures that are races rather than real errors.
     *
     * <p>An unguarded save swallows both: a duplicate key means something else inserted the entity
     * first, and a ConcurrentModificationException means a player collection was being mutated on
     * another thread while Morphia walked it - typically during login. Both used to lose the write
     * silently, so progress simply disappeared.
     */
    private void saveWithRetry(Object object) {
        var name = object.getClass().getSimpleName();
        try {
            game.get().save(object);
        } catch (MongoWriteException e) {
            if (e.getError() == null || e.getError().getCode() != 11000) {
                Grasscutter.getLogger().error("Failed to save {}.", name, e);
                return;
            }
            // The id is reflected back onto the object by the failed insert, so the retry
            // becomes a replace.
            try {
                game.get().save(object);
            } catch (Throwable t) {
                Grasscutter.getLogger().error("Failed to save {} after a duplicate key.", name, t);
            }
        } catch (ConcurrentModificationException e) {
            for (var attempt = 0; attempt < 8; attempt++) {
                try {
                    Thread.sleep(100);
                    game.get().save(object);
                    return;
                } catch (ConcurrentModificationException ignored) {
                    // The other thread has not settled yet.
                } catch (InterruptedException interrupted) {
                    Thread.currentThread().interrupt();
                    return;
                } catch (Throwable t) {
                    Grasscutter.getLogger().error("Failed to save {}.", name, t);
                    return;
                }
            }
            Grasscutter.getLogger().error("Failed to save {} - it kept being modified.", name, e);
        } catch (Throwable t) {
            Grasscutter.getLogger().error("Failed to save {}.", name, t);
        }
    }
}
