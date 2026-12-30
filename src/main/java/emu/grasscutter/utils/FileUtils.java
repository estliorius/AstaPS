package emu.grasscutter.utils;

import emu.grasscutter.Grasscutter;
import java.io.*;
import java.net.URI;
import java.net.URISyntaxException;
import java.nio.charset.StandardCharsets;
import java.nio.file.*;
import java.util.*;
import java.util.stream.*;
import lombok.val;

public final class FileUtils {
    private static final String[] TSJ_JSON_TSV = {"tsj", "json", "tsv"};

    /** Reading a file extension or a classpath resource must not initialize the server. */
    private static final class Directories {
        private static final Path DATA_USER_PATH = Path.of(Grasscutter.config.folderStructure.data);
        private static final Path PACKETS_PATH =
                Path.of(Grasscutter.config.folderStructure.packets);
        private static final Path PLUGINS_PATH =
                Path.of(Grasscutter.config.folderStructure.plugins);
        private static final Path CACHE_PATH = Path.of(Grasscutter.config.folderStructure.cache);
        private static final Path DATA_DEFAULT_PATH = bundledDataPath();
        private static final Path[] DATA_PATHS = {DATA_USER_PATH, DATA_DEFAULT_PATH};
        private static final Path[] BUNDLED_FIRST_DATA_PATHS = {DATA_DEFAULT_PATH, DATA_USER_PATH};
    }

    /** Only a request for external resources needs to open the optional ZIP filesystem. */
    private static final class Resources {
        private static final Path RESOURCES_PATH =
                resourceRoot(Grasscutter.config.folderStructure.resources);
        private static final Path SCRIPTS_PATH =
                resolveScriptsPath(RESOURCES_PATH, Grasscutter.config.folderStructure.scripts);
    }

    private static Path bundledDataPath() {
        var resource = FileUtils.class.getResource("/defaults/data");
        if (resource == null) throw new IllegalStateException("Missing bundled /defaults/data");
        try {
            return classpathPath(resource.toURI());
        } catch (IOException | URISyntaxException e) {
            throw new IllegalStateException("Cannot open bundled /defaults/data", e);
        }
    }

    private static Path classpathPath(URI uri) throws IOException {
        try {
            return Path.of(uri);
        } catch (FileSystemNotFoundException missing) {
            // Resource paths are returned to callers and must remain usable for the process
            // lifetime. Another caller may already have mounted this same JAR.
            try {
                FileSystems.newFileSystem(uri, Map.of());
            } catch (FileSystemAlreadyExistsException concurrentMount) {
                // Reuse the existing filesystem below.
            }
            return Path.of(uri);
        }
    }

    static Path resourceRoot(String resources) {
        var path = Path.of(resources);
        if (!resources.toLowerCase(Locale.ROOT).endsWith(".zip")) return path;
        try {
            var fs = FileSystems.newFileSystem(path);
            boolean keepOpen = false;
            try {
                var root = fs.getPath("/");
                try (var candidates =
                        Files.find(
                                root,
                                3,
                                (p, attributes) ->
                                        attributes.isDirectory()
                                                && p.getFileName() != null
                                                && p.getFileName()
                                                        .toString()
                                                        .equals("ExcelBinOutput"))) {
                    var excel = candidates.findFirst();
                    if (excel.isPresent()) {
                        keepOpen = true;
                        return excel.get().getParent();
                    }
                }
                Grasscutter.getLogger().error("Cannot find ExcelBinOutput in {}", path);
            } finally {
                if (!keepOpen) fs.close();
            }
        } catch (IOException | UncheckedIOException e) {
            Grasscutter.getLogger().error("Cannot open resources ZIP {}", path, e);
        }
        return path;
    }

    static Path resolveScriptsPath(Path resourcesPath, String scripts) {
        if (scripts == null || !scripts.startsWith("resources:")) {
            return Path.of(scripts == null ? "" : scripts);
        }
        String relative = scripts.substring("resources:".length());
        Path exact = resourcesPath.resolve(relative);
        if (Files.exists(exact)) {
            return exact;
        }
        String stripped = relative.replaceAll("^/+|/+$", "");
        if (stripped.isEmpty() || stripped.contains("/") || stripped.contains("\\")) {
            return exact;
        }
        if (Files.isDirectory(resourcesPath)) {
            try (Stream<Path> children = Files.list(resourcesPath)) {
                var fallback =
                        children.filter(Files::isDirectory)
                                .filter(
                                        dir -> {
                                            Path name = dir.getFileName();
                                            return name != null
                                                    && name.toString().equalsIgnoreCase(stripped)
                                                    && Files.isDirectory(dir.resolve("Scene"));
                                        })
                                .findFirst();
                if (fallback.isPresent()) {
                    Grasscutter.getLogger()
                            .info(
                                    "Scripts directory {} not found; using case-insensitive fallback {}",
                                    exact,
                                    fallback.get());
                    return fallback.get();
                }
            } catch (IOException ignored) {
            }
        }
        return exact;
    }

    public static Path getDataPathTsjJsonTsv(String filename) {
        return getDataPathTsjJsonTsv(filename, true);
    }

    public static Path getDataPathTsjJsonTsv(String filename, boolean fallback) {
        val name = getFilenameWithoutExtension(filename);
        for (val data_path : Directories.DATA_PATHS) {
            for (val ext : TSJ_JSON_TSV) {
                val path = data_path.resolve(name + "." + ext);
                if (Files.exists(path)) return path;
            }
        }
        return fallback
                ? Directories.DATA_USER_PATH.resolve(name + ".tsj")
                : null; // Maybe they want to write to a new file
    }

    /** As {@link #getDataPathTsjJsonTsv(String)}, but the jar's copy wins over the data folder. */
    public static Path getBundledDataPathTsjJsonTsv(String filename) {
        val name = getFilenameWithoutExtension(filename);
        for (val data_path : Directories.BUNDLED_FIRST_DATA_PATHS) {
            for (val ext : TSJ_JSON_TSV) {
                val path = data_path.resolve(name + "." + ext);
                if (Files.exists(path)) return path;
            }
        }
        return Directories.DATA_USER_PATH.resolve(name + ".tsj");
    }

    /** As {@link #getDataPath(String)}, but the jar's copy wins over the data folder. */
    public static Path getBundledDataPath(String path) {
        Path defaultPath = Directories.DATA_DEFAULT_PATH.resolve(path);
        if (Files.exists(defaultPath)) return defaultPath;
        return Directories.DATA_USER_PATH.resolve(path);
    }

    public static Path getDataPath(String path) {
        Path userPath = Directories.DATA_USER_PATH.resolve(path);
        if (Files.exists(userPath)) return userPath;
        Path defaultPath = Directories.DATA_DEFAULT_PATH.resolve(path);
        if (Files.exists(defaultPath)) return defaultPath;
        return userPath; // Maybe they want to write to a new file
    }

    public static Path getDataUserPath(String path) {
        return Directories.DATA_USER_PATH.resolve(path);
    }

    public static Path getCachePath(String path) {
        return Directories.CACHE_PATH.resolve(path);
    }

    public static Path getPacketPath(String path) {
        return Directories.PACKETS_PATH.resolve(path);
    }

    public static Path getPluginPath(String path) {
        return Directories.PLUGINS_PATH.resolve(path);
    }

    public static Path getResourcePath(String path) {
        return Resources.RESOURCES_PATH.resolve(path);
    }

    public static Path getExcelPath(String filename) {
        Path p = getTsjJsonTsv(Resources.RESOURCES_PATH.resolve("Server"), filename);
        return Files.exists(p)
                ? p
                : getTsjJsonTsv(Resources.RESOURCES_PATH.resolve("ExcelBinOutput"), filename);
    }

    // Gets path of a resource.
    // If multiple formats of it exist, priority is TSJ > JSON > TSV
    // If none exist, return the TSJ path, in case it wants to create a file
    public static Path getTsjJsonTsv(Path root, String filename) {
        val name = getFilenameWithoutExtension(filename);
        for (val ext : TSJ_JSON_TSV) {
            val path = root.resolve(name + "." + ext);
            if (Files.exists(path)) return path;
        }
        return root.resolve(name + ".tsj");
    }

    public static Path getScriptPath(String path) {
        return Resources.SCRIPTS_PATH.resolve(path);
    }

    public static void write(String dest, byte[] bytes) {
        Path path = Path.of(dest);

        try {
            Files.write(path, bytes);
        } catch (IOException e) {
            Grasscutter.getLogger().warn("Failed to write file: " + dest);
        }
    }

    public static byte[] read(String dest) {
        return read(Path.of(dest));
    }

    public static byte[] read(Path path) {
        try {
            return Files.readAllBytes(path);
        } catch (IOException e) {
            Grasscutter.getLogger().warn("Failed to read file: " + path);
        }

        return new byte[0];
    }

    public static InputStream readResourceAsStream(String resourcePath) {
        return Grasscutter.class.getResourceAsStream(resourcePath);
    }

    public static byte[] readResource(String resourcePath) {
        try (InputStream is = Grasscutter.class.getResourceAsStream(resourcePath)) {
            return is.readAllBytes();
        } catch (Exception exception) {
            Grasscutter.getLogger().warn("Failed to read resource: " + resourcePath);
            Grasscutter.getLogger().debug("Failed to load resource: " + resourcePath, exception);
        }

        return new byte[0];
    }

    public static byte[] read(File file) {
        return read(file.getPath());
    }

    public static void copyResource(String resourcePath, String destination) {
        try {
            byte[] resource = FileUtils.readResource(resourcePath);
            FileUtils.write(destination, resource);
        } catch (Exception exception) {
            Grasscutter.getLogger()
                    .warn("Failed to copy resource: " + resourcePath + "\n" + exception);
        }
    }

    @Deprecated // Misnamed legacy function
    public static String getFilenameWithoutPath(String filename) {
        return getFilenameWithoutExtension(filename);
    }

    public static String getFilenameWithoutExtension(String filename) {
        int i = filename.lastIndexOf(".");
        return (i < 0) ? filename : filename.substring(0, i);
    }

    public static String getFileExtension(Path path) {
        val filename = path.toString();
        int i = filename.lastIndexOf(".");
        return (i < 0) ? "" : filename.substring(i + 1);
    }

    public static List<Path> getPathsFromResource(String folder) throws URISyntaxException {
        var resource = Grasscutter.class.getResource(folder);
        if (resource != null) {
            try (var files = Files.walk(classpathPath(resource.toURI()))) {
                return files.filter(Files::isRegularFile).collect(Collectors.toList());
            } catch (IOException ignored) {
                // Eclipse can place unpacked resources in the working directory.
            }
        }
        try (var files = Files.walk(Path.of(System.getProperty("user.dir"), folder))) {
            return files.filter(Files::isRegularFile).collect(Collectors.toList());
        } catch (IOException ignored) {
            return null;
        }
    }

    @SuppressWarnings("ResultOfMethodCallIgnored")
    public static String readToString(InputStream file) throws IOException {
        byte[] content = file.readAllBytes();

        return new String(content, StandardCharsets.UTF_8);
    }
}
