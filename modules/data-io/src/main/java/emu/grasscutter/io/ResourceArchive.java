package emu.grasscutter.io;

import java.io.IOException;
import java.io.UncheckedIOException;
import java.nio.file.*;
import java.util.Locale;

/** Opens either a directory or the first resource root inside a ZIP, without extracting files. */
public final class ResourceArchive implements AutoCloseable {
    private final Path root;
    private final FileSystem archive;

    private ResourceArchive(Path root, FileSystem archive) {
        this.root = root;
        this.archive = archive;
    }

    public static boolean isZip(Path path) {
        return path.toString().toLowerCase(Locale.ROOT).endsWith(".zip");
    }

    public static ResourceArchive open(Path path) throws IOException {
        if (!isZip(path)) {
            return new ResourceArchive(path, null);
        }
        var fs = FileSystems.newFileSystem(path);
        try {
            try (var candidates =
                    Files.find(
                            fs.getPath("/"),
                            3,
                            (entry, attributes) ->
                                    attributes.isDirectory()
                                            && entry.getFileName() != null
                                            && entry.getFileName()
                                                    .toString()
                                                    .equals("ExcelBinOutput"))) {
                var excel =
                        candidates
                                .findFirst()
                                .orElseThrow(() ->
                                        new IOException(
                                                "Cannot find ExcelBinOutput in resource ZIP"));
                return new ResourceArchive(excel.getParent(), fs);
            } catch (UncheckedIOException traversal) {
                throw traversal.getCause();
            }
        } catch (IOException | RuntimeException | Error failure) {
            try {
                fs.close();
            } catch (IOException close) {
                failure.addSuppressed(close);
            }
            throw failure;
        }
    }

    /** Paths into a ZIP remain valid only while the archive is open. */
    public Path root() {
        return root;
    }

    @Override
    public void close() throws IOException {
        if (archive != null) archive.close();
    }
}
