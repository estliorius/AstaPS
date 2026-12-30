package emu.grasscutter.utils.lang;

import static org.junit.jupiter.api.Assertions.*;

import emu.grasscutter.utils.lang.Language.TextMapCache;
import emu.grasscutter.utils.lang.Language.TextStrings;
import it.unimi.dsi.fastutil.ints.*;
import java.io.*;
import java.util.*;
import java.util.concurrent.*;
import java.util.concurrent.atomic.AtomicInteger;
import org.junit.jupiter.api.Test;

class LanguageTextMapTest {
    @Test
    void concurrentFirstReadsAndMissingKeysShareOneLoad() throws Exception {
        var loads = new AtomicInteger();
        var cache =
                new TextMapCache(bypass -> {
                    assertFalse(bypass);
                    loads.incrementAndGet();
                    return Int2ObjectMaps.singleton(1, new TextStrings("one"));
                });

        var start = new CyclicBarrier(8);
        try (var pool = Executors.newFixedThreadPool(8)) {
            Callable<TextStrings> lookup =
                    () -> {
                        start.await(10, TimeUnit.SECONDS);
                        return cache.snapshot().get(1);
                    };
            var results = pool.invokeAll(Collections.nCopies(8, lookup));
            for (var result : results) {
                assertSame(cache.snapshot().get(1), result.get());
            }
        }

        assertNull(cache.snapshot().get(2));
        assertNull(cache.snapshot().get(3));
        assertEquals(1, loads.get());
    }

    @Test
    void recursiveFirstLoadFailsCleanlyAndCanBeRetried() {
        var attempts = new AtomicInteger();
        var cache = new TextMapCache[1];
        cache[0] =
                new TextMapCache(bypass -> {
                    if (attempts.incrementAndGet() == 1) return cache[0].snapshot();
                    return Int2ObjectMaps.singleton(1, new TextStrings("recovered"));
                });

        assertThrows(IllegalStateException.class, cache[0]::snapshot);
        assertEquals("recovered", cache[0].snapshot().get(1).get(0));
        assertEquals(2, attempts.get());
    }

    @Test
    void explicitRefreshCanBypassDiskAndFailedRefreshPreservesPreviousMap() {
        var cache =
                new TextMapCache(bypass -> {
                    if (!bypass) throw new IllegalStateException("unavailable");
                    return Int2ObjectMaps.singleton(1, new TextStrings("fresh"));
                });
        assertThrows(IllegalStateException.class, cache::snapshot);
        cache.reload(true);
        var loaded = cache.snapshot();
        assertEquals("fresh", loaded.get(1).get(0));
        assertThrows(IllegalStateException.class, () -> cache.reload(false));
        assertSame(loaded, cache.snapshot());
    }

    @Test
    void readsRequestedUnsignedKeysAndKeepsEscapedQuotes() throws IOException {
        String data =
                "{\n"
                        + "  \"1\": \"ignored\",\n"
                        + "  \"4294967295\": \"quoted \\\"label\\\"\",\n"
                        + "  \"2\": \"first\",\n"
                        + "  \"2\": \"last\"\n"
                        + "}";
        try (var reader = new BufferedReader(new StringReader(data))) {
            var rows = Language.readTextMap(reader, IntSet.of(-1, 2));
            assertEquals(2, rows.size());
            assertEquals("quoted \"label\"", rows.get(-1));
            assertEquals("last", rows.get(2));
        }
    }

    @Test
    void outOfRangeKeysCannotOverwriteValidKeysOrDiscardLaterRows() throws IOException {
        var data =
                """
                {
                  "1": "first",
                  "4294967297": "would wrap to one",
                  "999999999999999999999": "too large for a long",
                  "2": "second"
                }
                """;
        try (var reader = new BufferedReader(new StringReader(data))) {
            var rows = Language.readTextMap(reader, IntSet.of(1, 2));
            assertEquals("first", rows.get(1));
            assertEquals("second", rows.get(2));
        }
    }

    @Test
    void mergingKeepsLanguageOrderFallbacksAndIdenticalRowSharing() {
        var maps = new ArrayList<Int2ObjectMap<String>>();
        for (int i = 0; i < TextStrings.NUM_LANGUAGES; i++) {
            var map = new Int2ObjectOpenHashMap<String>();
            map.put(1, "language-" + i);
            map.put(2, "language-" + i);
            maps.add(map);
        }
        maps.get(1).put(3, "only translation");

        var rows = Language.mergeTextMaps(IntSet.of(1, 2, 3, -1), maps);
        assertSame(rows.get(1), rows.get(2));
        for (int i = 0; i < TextStrings.NUM_LANGUAGES; i++) {
            assertEquals("language-" + i, rows.get(1).get(i));
        }
        assertEquals("only translation", rows.get(3).get(1));
        assertEquals("[CHS] - only translation", rows.get(3).get(0));
        assertEquals("[N/A] 4294967295", rows.get(-1).get(0));
    }
}
