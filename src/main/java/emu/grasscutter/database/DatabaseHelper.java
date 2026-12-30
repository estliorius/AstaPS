package emu.grasscutter.database;

import at.favre.lib.crypto.bcrypt.BCrypt;
import com.mongodb.MongoWriteException;
import dev.morphia.Datastore;
import dev.morphia.mapping.codec.writer.DocumentWriter;
import dev.morphia.query.filters.Filters;
import emu.grasscutter.*;
import emu.grasscutter.game.Account;
import emu.grasscutter.game.AccountUsernamePolicy;
import emu.grasscutter.game.BannedIp;
import emu.grasscutter.game.achievement.Achievements;
import emu.grasscutter.game.activity.PlayerActivityData;
import emu.grasscutter.game.activity.musicgame.MusicGameBeatmap;
import emu.grasscutter.game.avatar.Avatar;
import emu.grasscutter.game.battlepass.BattlePassManager;
import emu.grasscutter.game.friends.Friendship;
import emu.grasscutter.game.gacha.GachaRecord;
import emu.grasscutter.game.home.GameHome;
import emu.grasscutter.game.inventory.GameItem;
import emu.grasscutter.game.mail.Mail;
import emu.grasscutter.game.player.Player;
import emu.grasscutter.game.quest.GameMainQuest;
import emu.grasscutter.game.world.SceneGroupInstance;
import emu.grasscutter.utils.objects.Returnable;
import java.time.Duration;
import java.util.List;
import java.util.Optional;
import java.util.concurrent.*;
import java.util.function.Consumer;
import java.util.function.Supplier;
import java.util.stream.Stream;
import javax.annotation.Nullable;
import org.bson.Document;

/** Compatibility facade for the server and existing plugins. */
public final class DatabaseHelper {
    private static final AccountCreationService.Store ACCOUNT_CREATION_STORE =
            new AccountCreationService.Store() {
                @Override
                public int nextId() {
                    return DatabaseManager.getNextId(Account.class);
                }

                @Override
                public AccountCreationService.InsertResult tryInsert(Account account) {
                    try {
                        runSynchronousDatabaseWrite(
                                () -> DatabaseManager.getAccountDatastore().insert(account));
                        return AccountCreationService.InsertResult.INSERTED;
                    } catch (MongoWriteException e) {
                        if (e.getError() == null || e.getError().getCode() != 11000) throw e;
                        if (DatabaseHelper.getAccountByName(account.getUsername()) != null) {
                            return AccountCreationService.InsertResult.USERNAME_TAKEN;
                        }
                        if (DatabaseHelper.getAccountById(account.getId()) != null) {
                            return AccountCreationService.InsertResult.ID_TAKEN;
                        }
                        throw e;
                    }
                }
            };

    public static final int AVAILABLE_PROCESSORS = DatabaseWriterPools.PROCESSORS;
    public static final int DEFAULT_QUEUE_CAPACITY = DatabaseWriterPools.DEFAULT_CAPACITY;
    public static final int ACCOUNT_QUEUE_CAPACITY = DatabaseWriterPools.ACCOUNT_CAPACITY;
    public static final int ITEM_QUEUE_CAPACITY = DatabaseWriterPools.ITEM_CAPACITY;
    public static final int GROUP_QUEUE_CAPACITY = DatabaseWriterPools.GROUP_CAPACITY;

    // Reading status or a document must not initialize four managed pools or load configuration.
    private static volatile DatabaseWrites activeWrites;
    private static boolean closedBeforeFirstWrite;

    private static DatabaseWrites writes() {
        var active = activeWrites;
        return active != null ? active : initializeWrites();
    }

    private static synchronized DatabaseWrites initializeWrites() {
        if (closedBeforeFirstWrite) {
            throw new RejectedExecutionException("Database writers shut down");
        }
        if (activeWrites == null) {
            activeWrites =
                    new DatabaseWrites(
                            DatabaseWriterPools.open(),
                            DatabaseManager::getGameDatastore,
                            DatabaseManager::getAccountDatastore);
        }
        return activeWrites;
    }

    /** No client access or waiting. Empty before first use or while the admission lock is busy. */
    public static Optional<DatabaseWriterManager.Snapshot> writerSnapshot() {
        var active = activeWrites;
        return active == null ? Optional.empty() : active.manager.trySnapshot();
    }

    public static ExecutorService getEventExecutor() {
        return writes().pools.general();
    }

    public static ExecutorService getEventExecutorAccount() {
        return writes().pools.account();
    }

    public static ExecutorService getEventExecutorItem() {
        return writes().pools.item();
    }

    public static ExecutorService getEventExecutorGroup() {
        return writes().pools.group();
    }

    static DatabaseWriterManager getWriterManager() {
        return writes().manager;
    }

    public static void runSynchronousDatabaseWrite(Runnable task) {
        getWriterManager().runSynchronous(task);
    }

    public static <T> T callSynchronousDatabaseWrite(Supplier<T> task) {
        return getWriterManager().callSynchronous(task);
    }

    public static DatabaseWriterManager.ShutdownResult shutdownWriters(Duration timeout) {
        if (timeout.isNegative()) throw new IllegalArgumentException("Timeout must not be negative");
        DatabaseWrites active;
        synchronized (DatabaseHelper.class) {
            active = activeWrites;
            if (active == null) {
                // An idle dispatch node must not register four pools just to stop them.
                closedBeforeFirstWrite = true;
                return new DatabaseWriterManager.ShutdownResult(
                        true, Thread.currentThread().isInterrupted(), List.of());
            }
        }
        // Never hold the initialization monitor while admitted tasks finish nested writes.
        return active.manager.shutdown(timeout);
    }

    /**
     * Whether a pool is backed up far enough that the server should stop letting players in.
     *
     * <p>The threshold is below the queue bound on purpose: by the time a queue is actually full
     * every submitting thread is running writes inline, and a login admitted at that point makes
     * the stall worse.
     */
    public static boolean isThreadPoolOverloaded(ThreadPoolExecutor executor, int maxCount) {
        return executor.getQueue().size() > maxCount * 0.7f;
    }

    /** The reason text written on an account auto-banned by an IP ban. */
    public static final String IP_BAN_REASON_PREFIX = "Banned IP: ";

    /**
     * The prefix used before the ban reason was in English.
     *
     * <p>Accounts banned back then carry it and have no bannedByIp field, so unbanning an IP still
     * matches on it to find them. Nothing writes it any more.
     */
    private static final String LEGACY_IP_BAN_REASON_PREFIX = "IP\u5df2\u5c01\u7981: ";

    public static void saveBannedIp(BannedIp bannedIp) {
        writes().saveAccount(bannedIp);
    }

    public static BannedIp getBannedIp(String ip) {
        if (ip == null) return null;
        return DatabaseManager.getAccountDatastore()
                .find(BannedIp.class)
                .filter(Filters.eq("_id", ip))
                .first();
    }

    public static boolean isIpBanned(String ip) {
        var ban = DatabaseHelper.getBannedIp(ip);
        return ban != null && ban.isActiveAt(System.currentTimeMillis() / 1000);
    }

    public static boolean removeBannedIp(String ip) {
        var banned = DatabaseHelper.getBannedIp(ip);
        if (banned == null) return false;
        runSynchronousDatabaseWrite(() -> DatabaseManager.getAccountDatastore().delete(banned));
        return true;
    }

    /**
     * Every account that was banned because of this IP.
     *
     * <p>Matched on the bannedByIp field, with the old reason-text pattern as a fallback so
     * accounts banned before that field existed are still found.
     */
    public static List<Account> getAccountsBannedByIp(String ip) {
        if (ip == null) return List.of();
        return DatabaseManager.getAccountDatastore()
                .find(Account.class)
                .filter(
                        Filters.or(
                                Filters.eq("bannedByIp", ip),
                                Filters.regex(
                                        "banReason",
                                        "^"
                                                + java.util.regex.Pattern.quote(
                                                        LEGACY_IP_BAN_REASON_PREFIX + ip))))
                .iterator()
                .toList();
    }

    /** Lifts the ban on every account this IP took down. Returns how many were unbanned. */
    public static int unbanAccountsBannedByIp(String ip) {
        int unbanned = 0;
        for (var account : DatabaseHelper.getAccountsBannedByIp(ip)) {
            try {
                unbanAccount(account);
                unbanned++;
            } catch (RuntimeException e) {
                Grasscutter.getLogger().error("Failed to unban account {}.", account.getId(), e);
            }
        }
        return unbanned;
    }

    /** The account fields a ban sets. */
    public static final String[] BAN_FIELDS = {
        "banReason", "banEndTime", "banStartTime", "isBanned", "bannedByIp"
    };

    public static void unbanAccount(Account account) {
        updateAccount(
                account,
                fresh -> {
                    fresh.setBanned(false);
                    fresh.setBanReason(null);
                    fresh.setBanEndTime(0);
                    fresh.setBanStartTime(0);
                    fresh.setBannedByIp(null);
                },
                BAN_FIELDS);
    }

    /**
     * Applies an administrative change to this account and to the online player's copy of it, then
     * writes only the changed fields. A whole-document save from either copy would put back
     * whatever else changed since it was loaded, such as a newer login token.
     */
    public static void updateAccount(Account account, Consumer<Account> change, String... fields) {
        change.accept(account);
        var server = Grasscutter.getGameServer();
        var online = server == null ? null : server.getPlayerByAccountId(account.getId());
        if (online != null && online.getAccount() != account) change.accept(online.getAccount());
        saveAccountFields(account, fields);
    }

    /**
     * Writes only these fields of the account, leaving the rest of the stored document alone.
     *
     * <p>The write is queued behind the account's earlier saves, so an older whole-document save
     * can never land afterwards and put the old fields back. A global write barrier would order it
     * too, but it rejects every other player's saves while it is held.
     */
    public static void saveAccountFields(Account account, String... fields) {
        var datastore = DatabaseManager.getAccountDatastore();
        var update = accountFieldUpdate(datastore, account, fields);
        writes().updateAccountFields(datastore, account, update);
    }

    /**
     * Kept for callers of the earlier synchronous form; {@link #saveAccountFields} is queued
     * already.
     */
    public static void saveAccountFieldsAsync(Account account, String... fields) {
        saveAccountFields(account, fields);
    }

    /** A $set of the fields as Morphia would store them, and an $unset of those it would omit. */
    static Document accountFieldUpdate(Datastore datastore, Account account, String... fields) {
        var stored =
                DocumentWriter.encode(account, datastore.getMapper(), datastore.getCodecRegistry());
        var set = new Document();
        var unset = new Document();
        for (var field : fields) {
            if (stored.get(field) != null) set.put(field, stored.get(field));
            else unset.put(field, "");
        }
        var update = new Document();
        if (!set.isEmpty()) update.put("$set", set);
        if (!unset.isEmpty()) update.put("$unset", unset);
        return update;
    }

    /**
     * Saves an object on the account datastore.
     *
     * @param object The object to save.
     */
    public static void saveAccountAsync(Object object) {
        writes().saveAccount(object);
    }

    public static void saveGameAsync(Object object) {
        if (object != null) writes().saveGame(object);
    }

    private static void deleteGameAsync(Object object) {
        writes().deleteGame(object);
    }

    /** Runs a runnable on the default database pool. */
    public static void asyncOperation(Runnable runnable) {
        writes().submit(runnable);
    }

    public static <T> CompletableFuture<T> fetchAsync(Returnable<T> task) {
        return writes().fetch(() -> task.invoke());
    }

    public static Account createAccount(String username) {
        return createAccountWithUid(username, 0);
    }

    public static Account createAccountWithUid(String username, int reservedUid) {
        if (!AccountUsernamePolicy.isValid(username)) return null;
        // Unique names only
        if (DatabaseHelper.checkIfAccountExists(username)) {
            return null;
        }

        // Make sure there are no id collisions
        if (reservedUid > 0) {
            // Cannot make account with the same uid as the server console
            if (reservedUid == GameConstants.SERVER_CONSOLE_UID) {
                return null;
            }

            if (DatabaseHelper.checkIfAccountExists(reservedUid)) {
                return null;
            }

            // Make sure no existing player already has this id.
            if (DatabaseHelper.checkIfPlayerExists(reservedUid)) {
                return null;
            }
        }

        // Account creation is synchronous and insert-only. The unique indexes, not the pre-checks
        // above, are the authority when another process creates the same account concurrently.
        Account account = new Account();
        account.setUsername(username);

        if (reservedUid > 0) {
            account.setReservedPlayerUid(reservedUid);
        }

        return AccountCreationService.insert(account, ACCOUNT_CREATION_STORE);
    }

    /**
     * Creates an account with a hashed password and an email address.
     *
     * <p>Separate from the two-argument version, which stores whatever it is handed verbatim.
     * Account.verifyPassword accepts both a BCrypt hash and a legacy plaintext value, so a password
     * stored raw does work - it just stays raw forever, since the authenticator only upgrades an
     * account whose stored password is empty.
     *
     * @return the new account, or null if the username is taken.
     */
    public static Account createAccountWithHashedPassword(
            String username, String password, String email) {
        if (!AccountUsernamePolicy.isValid(username)) return null;
        if (DatabaseHelper.getAccountByName(username) != null) return null;

        var account = new Account();
        account.setUsername(username);
        account.setPassword(BCrypt.withDefaults().hashToString(12, password.toCharArray()));
        if (email != null && !email.isBlank()) account.setEmail(email);
        return AccountCreationService.insert(account, ACCOUNT_CREATION_STORE);
    }

    public static Account createAccountWithPassword(String username, String password) {
        if (!AccountUsernamePolicy.isValid(username)) return null;
        // Unique names only
        Account exists = DatabaseHelper.getAccountByName(username);
        if (exists != null) {
            return null;
        }

        // Account
        Account account = new Account();
        account.setUsername(username);
        account.setPassword(password);
        return AccountCreationService.insert(account, ACCOUNT_CREATION_STORE);
    }

    public static void saveAccount(Account account) {
        DatabaseHelper.saveAccountAsync(account);
    }

    /**
     * Commits the account before the caller hands out anything derived from it.
     *
     * <p>Credentials (tokens and session keys) are generated in memory and then used to authenticate
     * the very next request, so the queued form can hand the client a value that is not in the
     * database yet.
     */
    public static void saveAccountSync(Account account) {
        runSynchronousDatabaseWrite(() -> DatabaseManager.getAccountDatastore().save(account));
    }

    public static Account getAccountByName(String username) {
        return DatabaseManager.getAccountDatastore()
                .find(Account.class)
                .filter(Filters.eq("username", username))
                .first();
    }

    public static Account getAccountByToken(String token) {
        if (token == null) return null;
        return DatabaseManager.getAccountDatastore()
                .find(Account.class)
                .filter(Filters.eq("token", token))
                .first();
    }

    public static Account getAccountBySessionKey(String sessionKey) {
        if (sessionKey == null) return null;
        return DatabaseManager.getAccountDatastore()
                .find(Account.class)
                .filter(Filters.eq("sessionKey", sessionKey))
                .first();
    }

    public static Account getAccountById(String uid) {
        return DatabaseManager.getAccountDatastore()
                .find(Account.class)
                .filter(Filters.eq("_id", uid))
                .first();
    }

    public static Account getAccountByPlayerId(int playerId) {
        return DatabaseManager.getAccountDatastore()
                .find(Account.class)
                .filter(Filters.eq("reservedPlayerId", playerId))
                .first();
    }

    public static boolean checkIfAccountExists(String name) {
        return DatabaseManager.getAccountDatastore()
                        .find(Account.class)
                        .filter(Filters.eq("username", name))
                        .count()
                > 0;
    }

    public static boolean checkIfAccountExists(int reservedUid) {
        return DatabaseManager.getAccountDatastore()
                        .find(Account.class)
                        .filter(Filters.eq("reservedPlayerId", reservedUid))
                        .count()
                > 0;
    }

    public static void deleteAccount(Account target) {
        AccountDeletionService.delete(target);
    }

    public static <T> Stream<T> getByGameClass(Class<T> classType) {
        return DatabaseManager.getGameDatastore().find(classType).stream();
    }

    @Deprecated(forRemoval = true)
    public static List<Player> getAllPlayers() {
        return DatabaseManager.getGameDatastore().find(Player.class).stream().toList();
    }

    public static Player getPlayerByUid(int id) {
        return DatabaseManager.getGameDatastore()
                .find(Player.class)
                .filter(Filters.eq("_id", id))
                .first();
    }

    @Deprecated
    public static Player getPlayerByAccount(Account account) {
        return DatabaseManager.getGameDatastore()
                .find(Player.class)
                .filter(Filters.eq("accountId", account.getId()))
                .first();
    }

    public static Player getPlayerByAccount(Account account, Class<? extends Player> playerClass) {
        return DatabaseManager.getGameDatastore()
                .find(playerClass)
                .filter(Filters.eq("accountId", account.getId()))
                .first();
    }

    /**
     * Use {@link DatabaseHelper#getPlayerByAccount(Account, Class)} for creating a real player.
     * This method is used for fetching the player's data.
     *
     * @param accountId The account's ID.
     * @return The player.
     */
    public static Player getPlayerByAccount(String accountId) {
        return DatabaseManager.getGameDatastore()
                .find(Player.class)
                .filter(Filters.eq("accountId", accountId))
                .first();
    }

    public static boolean checkIfPlayerExists(int uid) {
        return DatabaseManager.getGameDatastore()
                        .find(Player.class)
                        .filter(Filters.eq("_id", uid))
                        .count()
                > 0;
    }

    public static void generatePlayerUid(Player character, int reservedId) {
        PlayerUidAllocator.assignReserved(character, reservedId);
    }

    public static int getNextPlayerId(int reservedId) {
        return PlayerUidAllocator.next(reservedId);
    }

    public static void savePlayer(Player character) {
        DatabaseHelper.saveGameAsync(character);
    }

    public static void saveAvatar(Avatar avatar) {
        if (!avatar.isTrialAvatar()) DatabaseHelper.saveGameAsync(avatar);
    }

    /**
     * Fetches all avatars of a player.
     *
     * @param player The player.
     * @return The list of avatars.
     */
    public static List<Avatar> getAvatars(Player player) {
        return DatabaseManager.getGameDatastore()
                .find(Avatar.class)
                .filter(Filters.eq("ownerId", player.getUid()))
                .stream()
                .toList();
    }

    public static void saveItem(GameItem item) {
        DatabaseHelper.saveGameAsync(item);
    }

    public static void deleteItem(GameItem item) {
        writes().deleteItem(item);
    }

    /**
     * Fetches all items of a player.
     *
     * @param player The player.
     * @return The list of items.
     */
    public static List<GameItem> getInventoryItems(Player player) {
        return DatabaseManager.getGameDatastore()
                .find(GameItem.class)
                .filter(Filters.eq("ownerId", player.getUid()))
                .stream()
                .toList();
    }

    public static List<Friendship> getFriends(Player player) {
        return DatabaseManager.getGameDatastore()
                .find(Friendship.class)
                .filter(Filters.eq("ownerId", player.getUid()))
                .stream()
                .toList();
    }

    public static List<Friendship> getReverseFriends(Player player) {
        return DatabaseManager.getGameDatastore()
                .find(Friendship.class)
                .filter(Filters.eq("friendId", player.getUid()))
                .stream()
                .toList();
    }

    public static void saveFriendship(Friendship friendship) {
        DatabaseHelper.saveGameAsync(friendship);
    }

    public static void deleteFriendship(Friendship friendship) {
        deleteGameAsync(friendship);
    }

    public static Friendship getReverseFriendship(Friendship friendship) {
        return DatabaseManager.getGameDatastore()
                .find(Friendship.class)
                .filter(
                        Filters.and(
                                Filters.eq("ownerId", friendship.getFriendId()),
                                Filters.eq("friendId", friendship.getOwnerId())))
                .first();
    }

    public static List<GachaRecord> getGachaRecords(int ownerId, int page, int gachaType) {
        return getGachaRecords(ownerId, page, gachaType, 10);
    }

    public static List<GachaRecord> getGachaRecords(
            int ownerId, int page, int gachaType, int pageSize) {
        return new GachaRecordRepository(DatabaseManager.getGameDatastore())
                .page(ownerId, gachaType, page, pageSize);
    }

    public static long getGachaRecordsMaxPage(int ownerId, int page, int gachaType) {
        return getGachaRecordsMaxPage(ownerId, page, gachaType, 10);
    }

    public static long getGachaRecordsMaxPage(int ownerId, int page, int gachaType, int pageSize) {
        return new GachaRecordRepository(DatabaseManager.getGameDatastore())
                .pageCount(ownerId, gachaType, pageSize);
    }

    public static void saveGachaRecord(GachaRecord gachaRecord) {
        DatabaseHelper.saveGameAsync(gachaRecord);
    }

    public static List<Mail> getAllMail(Player player) {
        return DatabaseManager.getGameDatastore()
                .find(Mail.class)
                .filter(Filters.eq("ownerUid", player.getUid()))
                .stream()
                .toList();
    }

    public static void saveMail(Mail mail) {
        DatabaseHelper.saveGameAsync(mail);
    }

    public static void deleteMail(Mail mail) {
        deleteGameAsync(mail);
    }

    public static List<GameMainQuest> getAllQuests(Player player) {
        return DatabaseManager.getGameDatastore()
                .find(GameMainQuest.class)
                .filter(Filters.eq("ownerUid", player.getUid()))
                .stream()
                .toList();
    }

    public static void saveQuest(GameMainQuest quest) {
        DatabaseHelper.saveGameAsync(quest);
    }

    public static void deleteQuest(GameMainQuest quest) {
        deleteGameAsync(quest);
    }

    public static GameHome getHomeByUid(int id) {
        return DatabaseManager.getGameDatastore()
                .find(GameHome.class)
                .filter(Filters.eq("ownerUid", id))
                .first();
    }

    public static void saveHome(GameHome gameHome) {
        DatabaseHelper.saveGameAsync(gameHome);
    }

    public static emu.grasscutter.game.dailytask.DailyTaskManager loadDailyTaskManager(
            Player player) {
        var manager =
                DatabaseManager.getGameDatastore()
                        .find(emu.grasscutter.game.dailytask.DailyTaskManager.class)
                        .filter(Filters.eq("ownerUid", player.getUid()))
                        .first();

        if (manager == null) {
            manager = new emu.grasscutter.game.dailytask.DailyTaskManager(player);
            manager.save();
        } else {
            manager.setPlayer(player);
        }

        return manager;
    }

    public static void saveDailyTaskManager(
            emu.grasscutter.game.dailytask.DailyTaskManager manager) {
        runSynchronousDatabaseWrite(() -> DatabaseManager.getGameDatastore().save(manager));
    }

    public static BattlePassManager loadBattlePass(Player player) {
        BattlePassManager manager =
                DatabaseManager.getGameDatastore()
                        .find(BattlePassManager.class)
                        .filter(Filters.eq("ownerUid", player.getUid()))
                        .first();
        if (manager == null) {
            manager = new BattlePassManager(player);
            manager.save();
        } else {
            manager.setPlayer(player);
        }
        // The 7.0 client expects the current BattlePass schedule to be viewed as soon as it is
        // loaded.
        manager.updateViewed();
        return manager;
    }

    public static void saveBattlePass(BattlePassManager manager) {
        DatabaseHelper.saveGameAsync(manager);
    }

    public static PlayerActivityData getPlayerActivityData(int uid, int activityId) {
        return DatabaseManager.getGameDatastore()
                .find(PlayerActivityData.class)
                .filter(Filters.and(Filters.eq("uid", uid), Filters.eq("activityId", activityId)))
                .first();
    }

    public static void savePlayerActivityData(PlayerActivityData playerActivityData) {
        DatabaseHelper.saveGameAsync(playerActivityData);
    }

    public static MusicGameBeatmap getMusicGameBeatmap(long musicShareId) {
        return DatabaseManager.getGameDatastore()
                .find(MusicGameBeatmap.class)
                .filter(Filters.eq("musicShareId", musicShareId))
                .first();
    }

    public static void saveMusicGameBeatmap(MusicGameBeatmap musicGameBeatmap) {
        DatabaseHelper.saveGameAsync(musicGameBeatmap);
    }

    @Nullable public static Achievements getAchievementData(int uid) {
        // Only an absent document is a new player. A decoding/read failure must not
        // erase redemption history or replace it with a fresh achievements record.
        return DatabaseManager.getGameDatastore()
                .find(Achievements.class)
                .filter(Filters.and(Filters.eq("uid", uid)))
                .first();
    }

    public static void saveAchievementData(Achievements achievements) {
        DatabaseHelper.saveGameAsync(achievements);
    }

    public static void saveGroupInstance(SceneGroupInstance instance) {
        DatabaseHelper.saveGameAsync(instance);
    }

    public static SceneGroupInstance loadGroupInstance(int groupId, Player owner) {
        return DatabaseManager.getGameDatastore()
                .find(SceneGroupInstance.class)
                .filter(
                        Filters.and(
                                Filters.eq("ownerUid", owner.getUid()),
                                Filters.eq("groupId", groupId)))
                .first();
    }
}
