package emu.grasscutter.utils;

import static org.junit.jupiter.api.Assertions.*;

import java.io.IOException;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.zip.ZipEntry;
import java.util.zip.ZipOutputStream;
import org.junit.jupiter.api.Test;
import org.junit.jupiter.api.io.TempDir;

class FileUtilsZipTest {
    @TempDir Path directory;

    @Test
    void zipRootsWorkWithAndWithoutWrappingDirectory() throws IOException {
        for (String prefix : new String[] {"", "tables/"}) {
            Path archive = Files.createTempFile(directory, "resources-", ".ZIP");
            try (var output = new ZipOutputStream(Files.newOutputStream(archive))) {
                output.putNextEntry(new ZipEntry(prefix + "ExcelBinOutput/one.json"));
                output.write(42);
                output.closeEntry();
            }
            var root = FileUtils.resourceRoot(archive.toString());
            assertNotEquals(archive.getFileSystem(), root.getFileSystem());
            try (var fs = root.getFileSystem()) {
                assertTrue(fs.isOpen());
                assertEquals(1L, Files.size(root.resolve("ExcelBinOutput/one.json")));
            }
        }
    }

    @Test
    void invalidZipLayoutFallsBackAndReleasesTheArchive() throws IOException {
        var archive = directory.resolve("empty.zip");
        try (var output = new ZipOutputStream(Files.newOutputStream(archive))) {
            output.putNextEntry(new ZipEntry("readme.txt"));
            output.closeEntry();
        }
        assertEquals(archive, FileUtils.resourceRoot(archive.toString()));
        Files.delete(archive);
    }
}
