package emu.grasscutter.data;

import emu.grasscutter.Grasscutter;
import emu.grasscutter.utils.*;
import java.io.*;
import java.nio.charset.StandardCharsets;
import java.nio.file.*;
import java.util.*;
import lombok.val;

public class DataLoader {

    /**
     * Load a data file by its name. If the file isn't found within the /data directory then it will
     * fallback to the default within the jar resources
     *
     * @param resourcePath The path to the data file to be loaded.
     * @return InputStream of the data file.
     * @throws FileNotFoundException
     * @see #load(String, boolean)
     */
    public static InputStream load(String resourcePath) throws FileNotFoundException {
        return load(resourcePath, true);
    }

    /**
     * Creates an input stream reader for a data file. If the file isn't found within the /data
     * directory then it will fallback to the default within the jar resources
     *
     * @param resourcePath The path to the data file to be loaded.
     * @return InputStreamReader of the data file.
     * @throws IOException
     * @throws FileNotFoundException
     * @see #load(String, boolean)
     */
    public static InputStreamReader loadReader(String resourcePath) throws IOException {
        // Several tables contain non-ASCII keys, irrespective of the platform encoding.
        return new InputStreamReader(load(resourcePath), StandardCharsets.UTF_8);
    }

    /**
     * Load a data file by its name.
     *
     * @param resourcePath The path to the data file to be loaded.
     * @param useFallback If the file does not exist in the /data directory, should it use the
     *     default file in the jar?
     * @return InputStream of the data file.
     * @throws FileNotFoundException
     */
    public static InputStream load(String resourcePath, boolean useFallback)
            throws FileNotFoundException {
        Path path =
                useFallback
                        ? FileUtils.getDataPath(resourcePath)
                        : FileUtils.getDataUserPath(resourcePath);
        try {
            return Files.newInputStream(path);
        } catch (IOException e) {
            var failure = new FileNotFoundException("Cannot open data file " + path);
            failure.initCause(e);
            throw failure;
        }
    }

    public static <T> T loadClass(String resourcePath, Class<T> classType) throws IOException {
        try (InputStreamReader reader = loadReader(resourcePath)) {
            return JsonUtils.loadToClass(reader, classType);
        }
    }

    public static <T> List<T> loadList(String resourcePath, Class<T> classType) throws IOException {
        try (var reader = loadReader(resourcePath)) {
            return JsonUtils.loadToList(reader, classType);
        }
    }

    public static <T1, T2> Map<T1, T2> loadMap(
            String resourcePath, Class<T1> keyType, Class<T2> valueType) throws IOException {
        try (InputStreamReader reader = loadReader(resourcePath)) {
            return JsonUtils.loadToMap(reader, keyType, valueType);
        }
    }

    /**
     * As {@link #loadTableToList}, but the jar's copy wins over the data folder.
     *
     * <p>For files the server ships rather than expects configured: a stale copy left in the data
     * folder by an older deployment must not quietly override the one a new build brings with it.
     */
    public static <T> List<T> loadBundledTableToList(String resourcePath, Class<T> classType)
            throws IOException {
        val path = FileUtils.getBundledDataPathTsjJsonTsv(resourcePath);
        Grasscutter.getLogger().trace("Loading bundled data table from: {}", path);
        return switch (FileUtils.getFileExtension(path)) {
            case "json" -> JsonUtils.loadToList(path, classType);
            case "tsj" -> TsvUtils.loadTsjToListSetField(path, classType);
            case "tsv" -> TsvUtils.loadTsvToListSetField(path, classType);
            default -> null;
        };
    }

    /** As {@link #loadList}, but the jar's copy wins over the data folder. */
    public static <T> List<T> loadBundledList(String resourcePath, Class<T> classType)
            throws IOException {
        var path = FileUtils.getBundledDataPath(resourcePath);
        try (var reader =
                new InputStreamReader(
                        Files.newInputStream(path), java.nio.charset.StandardCharsets.UTF_8)) {
            return JsonUtils.loadToList(reader, classType);
        }
    }

    public static <T> List<T> loadTableToList(String resourcePath, Class<T> classType)
            throws IOException {
        val path = FileUtils.getDataPathTsjJsonTsv(resourcePath);
        Grasscutter.getLogger().trace("Loading data table from: {}", path);
        return switch (FileUtils.getFileExtension(path)) {
            case "json" -> JsonUtils.loadToList(path, classType);
            case "tsj" -> TsvUtils.loadTsjToListSetField(path, classType);
            case "tsv" -> TsvUtils.loadTsvToListSetField(path, classType);
            default -> null;
        };
    }

    /** The defaults stay in the classpath. No per-file extraction or recursive scan is needed. */
    public static void checkAllFiles() {
        if (Grasscutter.class.getResource("/defaults/data/") == null) {
            Grasscutter.getLogger().error("We were unable to locate your default data files.");
        }
    }
}
