package emu.grasscutter.utils.lang;

import static emu.grasscutter.config.Configuration.FALLBACK_LANGUAGE;
import static emu.grasscutter.utils.FileUtils.*;

import com.google.gson.*;
import emu.grasscutter.Grasscutter;
import emu.grasscutter.data.*;
import emu.grasscutter.data.excels.achievement.AchievementData;
import emu.grasscutter.game.player.Player;
import emu.grasscutter.utils.*;
import it.unimi.dsi.fastutil.ints.*;
import it.unimi.dsi.fastutil.objects.*;
import java.io.*;
import java.nio.charset.StandardCharsets;
import java.nio.file.*;
import java.util.*;
import java.util.concurrent.ConcurrentHashMap;
import java.util.function.Function;
import java.util.regex.*;
import java.util.stream.*;
import lombok.EqualsAndHashCode;

public final class Language {
    private static final Map<String, Language> cachedLanguages = new ConcurrentHashMap<>();
    // Bumped so the caches written before names were filled in are thrown away once.
    private static final int TEXTMAP_CACHE_VERSION = 0x9CCACE07;
    private static final Pattern TEXT_MAP_KEY = Pattern.compile("\"(\\d+)\"\\s*:\\s*\"");
    private static final Path TEXTMAP_CACHE_PATH = getCachePath("TextMap/TextMapCache.bin");
    private static final TextMapCache TEXT_MAPS = new TextMapCache(Language::readTextMaps);
    private final String languageCode;
    private final Map<String, String> translations = new ConcurrentHashMap<>();

    /** Reads a file and creates a language instance. */
    private Language(String languageCode, InputStream stream) {
        this.languageCode = languageCode;

        try {
            var object = JsonUtils.decode(Utils.readFromInputStream(stream), JsonObject.class);
            object.entrySet()
                    .forEach(entry ->
                            putFlattenedKey(translations, entry.getKey(), entry.getValue()));
        } catch (Exception exception) {
            Grasscutter.getLogger()
                    .warn("Failed to load language file: " + languageCode, exception);
        }
    }

    /**
     * Creates a language instance from a code.
     *
     * @param langCode The language code.
     * @return A language instance.
     */
    public static Language getLanguage(String langCode) {
        var cached = cachedLanguages.get(langCode);
        return cached != null ? cached : loadLanguage(langCode);
    }

    /** Only first loads contend. Cache both the real locale and its fallback aliases. */
    private static synchronized Language loadLanguage(String requested) {
        var cached = cachedLanguages.get(requested);
        if (cached != null) return cached;
        var locale = Locale.forLanguageTag(requested.replace('_', '-'));
        var code = Utils.getLanguageCode(locale);
        var fallback = Utils.getLanguageCode(FALLBACK_LANGUAGE);
        for (var candidate : new String[] {code, fallback, "en-US"}) {
            var language = cachedLanguages.get(candidate);
            if (language == null) {
                var stream =
                        Grasscutter.class.getResourceAsStream("/languages/" + candidate + ".json");
                if (stream == null) continue;
                language = new Language(candidate, stream);
                cachedLanguages.put(candidate, language);
            }
            // Commands may supply arbitrary aliases. Never retain an unlimited set of them.
            if (!requested.equals(candidate)
                    && requested.length() <= 32
                    && cachedLanguages.size() < 128) {
                cachedLanguages.put(requested, language);
            }
            return language;
        }
        throw new IllegalStateException(
                "No requested, fallback or en-US language file is available");
    }

    /**
     * Returns the translated value from the key while substituting arguments.
     *
     * @param key The key of the translated value to return.
     * @param args The arguments to substitute.
     * @return A translated value with arguments substituted.
     */
    public static String translate(String key, Object... args) {
        return format(Grasscutter.getLanguage(), key, null, args);
    }

    /**
     * Returns the translated value from the key while substituting arguments.
     *
     * @param locale The locale to use.
     * @param key The key of the translated value to return.
     * @param args The arguments to substitute.
     * @return A translated value with arguments substituted.
     */
    public static String translate(Locale locale, String key, Object... args) {
        if (locale == null) {
            return translate(key, args);
        }

        var langCode = Utils.getLanguageCode(locale);
        return format(getLanguage(langCode), key, langCode, args);
    }

    private static String format(Language language, String key, String langCode, Object[] args) {
        String translated = language.get(key);
        if (translated.indexOf('%') < 0) return translated;

        // Copy only when substituting TextStrings. A caller may reuse its arguments for
        // multiple recipients with different locales.
        var values = args;
        for (int i = 0; i < args.length; i++) {
            if (args[i] instanceof TextStrings strings) {
                if (values == args) values = args.clone();
                values[i] =
                        langCode == null
                                ? strings.get(0).replace("\\\\n", "\\n")
                                : strings.getGC(langCode).replace("\\\\n", "\n");
            }
        }
        try {
            return translated.formatted(values);
        } catch (IllegalFormatException exception) {
            Grasscutter.getLogger().error("Failed to format string: " + key, exception);
            return translated;
        }
    }

    /**
     * Returns the translated value from the key while substituting arguments.
     *
     * @param player Target player
     * @param key The key of the translated value to return.
     * @param args The arguments to substitute.
     * @return A translated value with arguments substituted.
     */
    public static String translate(Player player, String key, Object... args) {
        if (player == null) {
            return translate(key, args);
        }

        return translate(player.getAccount().getLocale(), key, args);
    }

    /**
     * Recursive helper function to flatten a Json tree Converts input like {"foo": {"bar": "baz"}}
     * to {"foo.bar": "baz"}
     *
     * @param map The map to insert the keys into
     * @param key The flattened key of the current element
     * @param element The current element
     */
    private static void putFlattenedKey(Map<String, String> map, String key, JsonElement element) {
        if (element.isJsonObject()) {
            element.getAsJsonObject()
                    .entrySet()
                    .forEach(entry -> {
                        String keyPrefix = key.isEmpty() ? "" : key + ".";
                        putFlattenedKey(map, keyPrefix + entry.getKey(), entry.getValue());
                    });
        } else {
            map.put(key, element.getAsString());
        }
    }

    private static Int2ObjectMap<String> loadTextMapFile(String language, IntSet nameHashes) {
        try (var file =
                Files.newBufferedReader(
                        getResourcePath("TextMap/TextMap" + language + ".json"),
                        StandardCharsets.UTF_8)) {
            return readTextMap(file, nameHashes);
        } catch (NoSuchFileException missing) {
            // Some installations ship only a subset of the supported locales.
            return null;
        } catch (IOException e) {
            Grasscutter.getLogger().error("Error reading text map {}", language, e);
            return null;
        }
    }

    static Int2ObjectMap<String> readTextMap(BufferedReader file, IntSet nameHashes)
            throws IOException {
        var output = new Int2ObjectOpenHashMap<String>();
        var matcher = TEXT_MAP_KEY.matcher("");
        String line;
        while ((line = file.readLine()) != null) {
            matcher.reset(line);
            int next = 0;
            while (matcher.find(next)) {
                int start = matcher.end();
                int end = start;
                // Keep the existing escape conventions, including literal backslash-n. A
                // minified table may have many entries on the same line.
                while (end < line.length() && line.charAt(end) != '"') {
                    if (line.charAt(end) == '\\') end++;
                    end++;
                }
                if (end >= line.length()) break;
                next = end + 1;
                if (start == end) continue;
                int key;
                try {
                    key = Integer.parseUnsignedInt(line, matcher.start(1), matcher.end(1), 10);
                } catch (NumberFormatException outOfRange) {
                    // An oversized key must not wrap around and overwrite a valid translation.
                    continue;
                }
                if (nameHashes.contains(key)) {
                    output.put(key, line.substring(start, end).replace("\\\"", "\""));
                }
            }
        }
        return output;
    }

    private record LoadedMaps(Int2ObjectMap<TextStrings> strings, boolean hasFiles) {}

    private static LoadedMaps loadTextMapFiles(IntSet nameHashes) {
        // Preserve language order even when the files complete out of order.
        var languageMaps =
                TextStrings.LIST_LANGUAGES.parallelStream()
                        .map(language -> loadTextMapFile(language, nameHashes))
                        .collect(Collectors.toCollection(ArrayList::new));
        var missing = new ArrayList<String>();
        for (int i = 0; i < languageMaps.size(); i++) {
            if (languageMaps.get(i) != null) continue;
            missing.add(TextStrings.LIST_LANGUAGES.get(i));
            languageMaps.set(i, Int2ObjectMaps.emptyMap());
        }
        if (!missing.isEmpty()) {
            Grasscutter.getLogger()
                    .warn("Unavailable text maps, using fallback names for {}", missing);
        }
        return new LoadedMaps(
                mergeTextMaps(nameHashes, languageMaps), missing.size() < languageMaps.size());
    }

    static Int2ObjectMap<TextStrings> mergeTextMaps(
            IntSet nameHashes, List<Int2ObjectMap<String>> languageMaps) {
        var canonical = new HashMap<TextStrings, TextStrings>();
        var result = new Int2ObjectOpenHashMap<TextStrings>(nameHashes.size());
        // TextStrings copies the values, so reuse the same row for every hash.
        var row = new ArrayList<String>(TextStrings.NUM_LANGUAGES);
        var keys = nameHashes.iterator();
        while (keys.hasNext()) {
            int key = keys.nextInt();
            row.clear();
            for (int i = 0; i < TextStrings.NUM_LANGUAGES; i++) {
                row.add(languageMaps.get(i).get(key));
            }
            var strings = new TextStrings(row, key);
            result.put(key, canonical.computeIfAbsent(strings, Function.identity()));
        }
        return result;
    }

    @SuppressWarnings("unchecked")
    static Int2ObjectMap<TextStrings> loadTextMapsCache(Path path)
            throws IOException, ClassNotFoundException {
        try (var file =
                new ObjectInputStream(
                        new BufferedInputStream(Files.newInputStream(path), 0x100000))) {
            if (file.readInt() != TEXTMAP_CACHE_VERSION)
                throw new IOException("Invalid cache version");
            file.setObjectInputFilter(info -> {
                var type = info.serialClass();
                if (type == null) return ObjectInputFilter.Status.UNDECIDED;
                // This locally generated cache contains only a fastutil int map and text rows.
                if (type == Int2ObjectOpenHashMap.class
                        || type == AbstractInt2ObjectMap.class
                        || type == AbstractInt2ObjectFunction.class
                        || type == TextStrings.class
                        || type == String.class
                        || (type == String[].class
                                && info.arrayLength() <= TextStrings.NUM_LANGUAGES)) {
                    return ObjectInputFilter.Status.ALLOWED;
                }
                return ObjectInputFilter.Status.REJECTED;
            });
            if (!(file.readObject() instanceof Int2ObjectOpenHashMap<?> rows)) {
                throw new IOException("Invalid text map cache");
            }
            for (Object row : rows.values()) {
                if (!(row instanceof TextStrings text)
                        || text.strings == null
                        || text.strings.length != TextStrings.NUM_LANGUAGES) {
                    throw new IOException("Invalid text map row");
                }
            }
            return (Int2ObjectMap<TextStrings>) rows;
        }
    }

    static void saveTextMapsCache(Path path, Int2ObjectMap<TextStrings> input) throws IOException {
        Files.createDirectories(path.toAbsolutePath().getParent());
        AtomicFiles.replace(
                path,
                temp -> {
                    try (var file =
                            new ObjectOutputStream(
                                    new BufferedOutputStream(
                                            Files.newOutputStream(temp), 0x100000))) {
                        file.writeInt(TEXTMAP_CACHE_VERSION);
                        file.writeObject(input);
                    }
                });
    }

    static boolean cacheIsNewer(Path cache, Path tables) throws IOException {
        var stamp = Files.getLastModifiedTime(cache);
        // Also notice added or removed files, even when their own timestamps are old.
        if (Files.getLastModifiedTime(tables).compareTo(stamp) >= 0) return false;
        boolean found = false;
        try (var paths = Files.newDirectoryStream(tables, "*.json")) {
            for (var path : paths) {
                found = true;
                if (Files.getLastModifiedTime(path).compareTo(stamp) >= 0) return false;
            }
        }
        return found;
    }

    /** Publish a complete map once. A missing key never invalidates a loaded disk cache. */
    static final class TextMapCache {
        private final Function<Boolean, Int2ObjectMap<TextStrings>> loader;
        private volatile Int2ObjectMap<TextStrings> current;
        private boolean loading;

        TextMapCache(Function<Boolean, Int2ObjectMap<TextStrings>> loader) {
            this.loader = loader;
        }

        Int2ObjectMap<TextStrings> snapshot() {
            var loaded = current;
            if (loaded != null) return loaded;
            synchronized (this) {
                if (current == null) reload(false);
                return current;
            }
        }

        synchronized void reload(boolean bypassCache) {
            // The monitor excludes other threads but lets the loader re-enter on this thread.
            if (loading) throw new IllegalStateException("Recursive text map load");
            loading = true;
            try {
                current = Objects.requireNonNull(loader.apply(bypassCache));
            } finally {
                loading = false;
            }
        }
    }

    @Deprecated(forRemoval = true)
    public static Int2ObjectMap<TextStrings> getTextMapStrings() {
        return TEXT_MAPS.snapshot();
    }

    public static TextStrings getTextMapKey(int key) {
        return TEXT_MAPS.snapshot().get(key);
    }

    public static TextStrings getTextMapKey(long hash) {
        return getTextMapKey((int) hash);
    }

    /** Loads game text maps with caching. */
    public static void loadTextMaps() {
        Language.loadTextMaps(false);
    }

    /**
     * Loads game language data (text maps).
     *
     * @param bypassCache Should the cache be bypassed?
     */
    public static void loadTextMaps(boolean bypassCache) {
        TEXT_MAPS.reload(bypassCache);
    }

    private static Int2ObjectMap<TextStrings> readTextMaps(boolean bypassCache) {
        if (!bypassCache) {
            try {
                if (cacheIsNewer(TEXTMAP_CACHE_PATH, getResourcePath("TextMap"))) {
                    return loadTextMapsCache(TEXTMAP_CACHE_PATH);
                }
            } catch (NoSuchFileException ignored) {
                // First run or no tables installed.
            } catch (Exception exception) {
                Grasscutter.getLogger().warn("Rebuilding unreadable text map cache ({})",
                        exception.getClass().getSimpleName());
            }
        }

        // Regenerate cache
        Grasscutter.getLogger().debug("Generating TextMaps cache");
        ResourceLoader.loadAll();
        IntSet usedHashes = new IntOpenHashSet();
        GameData.getAchievementDataMap().values().stream()
                .filter(AchievementData::isUsed)
                .forEach(a -> {
                    usedHashes.add((int) a.getTitleTextMapHash());
                    usedHashes.add((int) a.getDescTextMapHash());
                });
        GameData.getAvatarDataMap().forEach((k, v) -> usedHashes.add((int) v.getNameTextMapHash()));
        GameData.getAvatarSkillDataMap()
                .forEach((k, v) -> {
                    usedHashes.add((int) v.getNameTextMapHash());
                    usedHashes.add((int) v.getDescTextMapHash());
                });
        GameData.getItemDataMap().forEach((k, v) -> usedHashes.add((int) v.getNameTextMapHash()));
        GameData.getHomeWorldBgmDataMap()
                .forEach((k, v) -> usedHashes.add((int) v.getBgmNameTextMapHash()));
        GameData.getMonsterDataMap()
                .forEach((k, v) -> usedHashes.add((int) v.getNameTextMapHash()));
        // What a monster is actually called lives on its describe row - its own name hash resolves
        // to nothing at all, for every one of the 2422 of them.
        GameData.getMonsterDescribeDataMap()
                .forEach((k, v) -> usedHashes.add((int) v.getNameTextMapHash()));
        // An artifact set is named by the bonus it grants rather than by a row of its own.
        GameData.getEquipAffixDataMap()
                .forEach((k, v) -> usedHashes.add((int) v.getNameTextMapHash()));
        GameData.getMainQuestDataMap()
                .forEach((k, v) -> usedHashes.add((int) v.getTitleTextMapHash()));
        GameData.getQuestDataMap().forEach((k, v) -> usedHashes.add((int) v.getDescTextMapHash()));
        GameData.getWorldAreaDataMap().forEach((k, v) -> usedHashes.add((int) v.getTextMapHash()));
        // Incidental strings
        usedHashes.add((int) 4233146695L); // Character
        usedHashes.add((int) 4231343903L); // Weapon
        usedHashes.add((int) 332935371L); // Standard Wish
        usedHashes.add((int) 2272170627L); // Character Event Wish
        usedHashes.add((int) 3352513147L); // Character Event Wish-2
        usedHashes.add((int) 2864268523L); // Weapon Event Wish

        // Load each hash's drifted twin as well, or there is nothing for the recovery below to
        // find.
        var drifted = new IntOpenHashSet(usedHashes.size());
        for (var hash : usedHashes.toIntArray()) drifted.add(hash + HASH_DRIFT);
        usedHashes.addAll(drifted);

        var loaded = loadTextMapFiles(usedHashes);
        var textMapStrings = loaded.strings();
        nameWhatTheTextMapsMissed(textMapStrings);
        if (!loaded.hasFiles()) return textMapStrings;
        try {
            saveTextMapsCache(TEXTMAP_CACHE_PATH, textMapStrings);
        } catch (IOException e) {
            Grasscutter.getLogger().error("Failed to save TextMap cache: ", e);
        }
        return textMapStrings;
    }

    /** Internal names that are not what the thing ended up being called. */
    private static final Map<String, String> RENAMED = Map.of("MarionetteNew", "Sandrone");

    /**
     * The shipped text maps and the excel tables come from different dumps, and the drift between
     * them is a constant: two thirds of the names that look missing are sitting 512 hashes along.
     */
    private static final int HASH_DRIFT = 512;

    /**
     * Gives a readable name to every avatar and item the text maps have no string for.
     *
     * <p>Only 61 of 157 avatars resolve on the nose - Diluc, Jean and the Traveler all read blank
     * in the handbook and in command output, which makes them impossible to look up by name and
     * impossible to tell apart from each other. Most are recovered by the drift; whatever is left
     * falls back to the internal name in the icon path, since "Crystalline Sword" beats an empty
     * row even where it is not the name the game itself would print.
     */
    private static void nameWhatTheTextMapsMissed(Int2ObjectMap<TextStrings> strings) {
        var recovered = new int[2];
        for (var avatar : GameData.getAvatarDataMap().values()) {
            nameIfMissing(strings, avatar.getNameTextMapHash(), avatar.getIconName(), recovered);
        }
        for (var item : GameData.getItemDataMap().values()) {
            nameIfMissing(strings, item.getNameTextMapHash(), item.getIcon(), recovered);
        }

        if (recovered[0] + recovered[1] > 0) {
            Grasscutter.getLogger()
                    .info(
                            "Named {} avatars and items the text maps missed ({} recovered by hash drift, {} from their icon).",
                            recovered[0] + recovered[1],
                            recovered[0],
                            recovered[1]);
        }
    }

    private static void nameIfMissing(
            Int2ObjectMap<TextStrings> strings, long hash, String iconName, int[] recovered) {
        var key = (int) hash;
        if (key == 0 || known(strings.get(key))) return;

        var drifted = strings.get(key + HASH_DRIFT);
        if (known(drifted)) {
            // The real string, in every language, rather than a guess off an icon path.
            strings.put(key, drifted);
            recovered[0]++;
            return;
        }

        var name = displayName(iconName);
        if (name == null) return;

        strings.put(key, new TextStrings(name));
        recovered[1]++;
    }

    /**
     * A hash the files half-answered is still a blank row: the loader fills the languages it has no
     * string for with "[N/A] <hash>", so that placeholder does not count as known.
     */
    private static boolean known(TextStrings strings) {
        return strings != null && !strings.get(0).startsWith("[N/A]");
    }

    /**
     * UI_AvatarIcon_MarionetteNew to Sandrone, UI_EquipIcon_Claymore_CrystallineSword to
     * Crystalline Sword.
     */
    private static String displayName(String iconName) {
        if (iconName == null || iconName.isBlank()) return null;

        var internal = iconName.substring(iconName.lastIndexOf('_') + 1);
        if (internal.isBlank()) return null;

        var renamed = RENAMED.get(internal);
        if (renamed != null) return renamed;

        // A reworked character keeps its old name with New pinned on the end.
        if (internal.length() > 3 && internal.endsWith("New")) {
            internal = internal.substring(0, internal.length() - 3);
        }

        // Most material and artifact icons end in an id or a piece number. A row reading "5" is
        // worse than a blank one - it looks like data - so leave those alone.
        if (internal.chars().allMatch(Character::isDigit)) return null;

        return internal.replaceAll("(?<=[a-z0-9])(?=[A-Z])", " ");
    }

    /** get language code */
    public String getLanguageCode() {
        return languageCode;
    }

    /**
     * Returns the value (as a string) from a nested key.
     *
     * @param key The key to look for.
     * @return The value (as a string) from a nested key.
     */
    public String get(String key) {
        var translation = translations.get(key);
        if (translation != null) return translation;
        String valueNotFoundPattern =
                "This value does not exist. Please report this to the Discord: ";
        String result = valueNotFoundPattern + key;
        if (!languageCode.equals("en-US")) {
            String englishValue = getLanguage("en-US").get(key);
            if (!englishValue.contains(valueNotFoundPattern)) {
                result += "\nhere is english version:\n" + englishValue;
            }
        }
        return result;
    }

    @EqualsAndHashCode
    public static class TextStrings implements Serializable {
        public static final String[] ARR_LANGUAGES = {
            "EN", "CHS", "CHT", "JP", "KR", "DE", "ES", "FR", "ID", "PT", "RU", "TH", "VI"
        };
        public static final String[] ARR_GC_LANGUAGES = {
            "en-US", "zh-CN", "zh-TW", "ja-JP", "ko-KR", "en-US", "es-ES", "fr-FR", "en-US",
            "en-US", "ru-RU", "en-US", "en-US"
        }; // TODO: Update the placeholder en-US entries if we ever add GC translations for the
        // missing
        // client languages
        public static final int NUM_LANGUAGES = ARR_LANGUAGES.length;
        public static final List<String> LIST_LANGUAGES = Arrays.asList(ARR_LANGUAGES);
        public static final Object2IntMap<String>
                MAP_LANGUAGES = // Map "EN": 0, "CHS": 1, ..., "VI": 12
                new Object2IntOpenHashMap<>(
                                IntStream.range(0, ARR_LANGUAGES.length)
                                        .boxed()
                                        .collect(Collectors.toMap(i -> ARR_LANGUAGES[i], i -> i)));
        public static final Object2IntMap<String>
                MAP_GC_LANGUAGES = // Map "en-US": 0, "zh-CN": 1, ...
                new Object2IntOpenHashMap<>(
                                IntStream.range(0, ARR_GC_LANGUAGES.length)
                                        .boxed()
                                        .collect(
                                                Collectors.toMap(
                                                        i -> ARR_GC_LANGUAGES[i],
                                                        i -> i,
                                                        (i1, i2) ->
                                                                i1))); // Have to handle duplicates
        // referring back to the
        // first
        public String[] strings = new String[ARR_LANGUAGES.length];

        public TextStrings() {}

        public TextStrings(String init) {
            for (int i = 0; i < NUM_LANGUAGES; i++) this.strings[i] = init;
        }

        public TextStrings(List<String> strings, int key) {
            String fallback = null;
            for (int i = 0; i < NUM_LANGUAGES; i++) {
                var value = strings.get(i);
                if (value == null) {
                    if (fallback == null) fallback = missingTranslation(strings, key);
                    value = fallback;
                }
                this.strings[i] = value;
            }
        }

        private static String missingTranslation(List<String> strings, int key) {
            for (int i = 0; i < NUM_LANGUAGES; i++) {
                String value = strings.get(i);
                if (value != null) return "[" + ARR_LANGUAGES[i] + "] - " + value;
            }
            return "[N/A] " + Integer.toUnsignedString(key);
        }

        public static List<Language> getLanguages() {
            return Arrays.stream(ARR_GC_LANGUAGES).map(Language::getLanguage).toList();
        }

        public String get(int languageIndex) {
            return strings[languageIndex];
        }

        public String get(String languageCode) {
            return strings[MAP_LANGUAGES.getOrDefault(languageCode, 0)];
        }

        public String getGC(String languageCode) {
            return strings[MAP_GC_LANGUAGES.getOrDefault(languageCode, 0)];
        }

        public boolean set(String languageCode, String string) {
            int index = MAP_LANGUAGES.getOrDefault(languageCode, -1);
            if (index < 0) return false;
            strings[index] = string;
            return true;
        }
    }
}
