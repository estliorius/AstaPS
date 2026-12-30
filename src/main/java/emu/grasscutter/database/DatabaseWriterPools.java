package emu.grasscutter.database;

import emu.grasscutter.server.threading.ManagedThreadPoolExecutor;
import emu.grasscutter.server.threading.ThreadPoolConfigResolver;
import emu.grasscutter.server.threading.ThreadPoolType;

import io.netty.util.concurrent.FastThreadLocalThread;

import java.util.LinkedHashMap;
import java.util.Locale;
import java.util.Map;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.LinkedBlockingDeque;
import java.util.concurrent.ThreadPoolExecutor;
import java.util.concurrent.atomic.AtomicInteger;

/** The application's pool topology and sizing policy. The writer owns all four executors. */
record DatabaseWriterPools(
        ExecutorService general,
        ExecutorService account,
        ExecutorService item,
        ExecutorService group) {
    static final int PROCESSORS = Runtime.getRuntime().availableProcessors();
    private static final int KEEP_ALIVE_SECONDS = 600;

    static final int DEFAULT_CAPACITY = Math.clamp(PROCESSORS * 512L, 1024, 8192);
    static final int ACCOUNT_CAPACITY = Math.clamp(PROCESSORS * 64L, 256, 2048);
    static final int ITEM_CAPACITY = Math.clamp(PROCESSORS * 1024L, 2048, 16384);
    static final int GROUP_CAPACITY = Math.clamp(PROCESSORS * 512L, 1024, 8192);

    /** Independent queues keep bursts of item writes from starving account commits. */
    static DatabaseWriterPools open() {
        int core = Math.max(1, PROCESSORS / 3);
        int max = PROCESSORS / 2 + 1;
        return new DatabaseWriterPools(
                pool("DEFAULT", core, PROCESSORS, DEFAULT_CAPACITY),
                pool("ACCOUNT", Math.max(1, PROCESSORS / 4), max, ACCOUNT_CAPACITY),
                pool("ITEM", core, max, ITEM_CAPACITY),
                pool("GROUP", core, max, GROUP_CAPACITY));
    }

    Map<String, ExecutorService> named() {
        var pools = new LinkedHashMap<String, ExecutorService>();
        pools.put("default", general);
        pools.put("account", account);
        pools.put("item", item);
        pools.put("group", group);
        return pools;
    }

    private static ExecutorService pool(String name, int core, int max, int capacity) {
        var config =
                ThreadPoolConfigResolver.resolve(
                        "DATABASE_" + name,
                        ThreadPoolType.DATABASE,
                        core,
                        max,
                        capacity,
                        KEEP_ALIVE_SECONDS);
        // A zero override must not accidentally create an unbounded database queue.
        int bound = config.queueCapacity() > 0 ? config.queueCapacity() : capacity;
        var counter = new AtomicInteger();
        String prefix = "database-" + name.toLowerCase(Locale.ROOT) + "-";
        return new ManagedThreadPoolExecutor(
                config,
                new LinkedBlockingDeque<>(bound),
                task -> {
                    var thread =
                            new FastThreadLocalThread(task, prefix + counter.incrementAndGet());
                    thread.setDaemon(true);
                    return thread;
                },
                // Admission distinguishes saturation (caller runs) from shutdown (reject).
                new ThreadPoolExecutor.AbortPolicy());
    }
}
