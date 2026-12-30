package emu.grasscutter.utils;

import static org.junit.jupiter.api.Assertions.*;

import org.junit.jupiter.api.Test;
import org.junit.jupiter.api.Timeout;
import org.junit.jupiter.api.io.TempDir;

import java.io.IOException;
import java.nio.file.*;
import java.nio.file.attribute.PosixFileAttributeView;
import java.nio.file.attribute.PosixFilePermissions;
import java.util.ArrayList;
import java.util.List;
import java.util.concurrent.*;

@Timeout(10)
class AtomicFilesTest {
    @TempDir Path directory;

    @Test
    void oneCreatorWinsWithoutOverwritingAnEarlierResult() throws Exception {
        var target = directory.resolve("config.json");
        var start = new CountDownLatch(1);
        var results = new ArrayList<Future<String>>();
        try (var pool = Executors.newVirtualThreadPerTaskExecutor()) {
            for (int n = 0; n < 16; n++) {
                var content = "settings-" + n;
                results.add(
                        pool.submit(() -> {
                            start.await();
                            try {
                                AtomicFiles.create(
                                        target, temp -> Files.writeString(temp, content));
                                return content;
                            } catch (FileAlreadyExistsException lostRace) {
                                return null;
                            }
                        }));
            }
            start.countDown();
            var successful = new ArrayList<String>();
            for (var future : results) {
                var result = future.get(5, TimeUnit.SECONDS);
                if (result != null) successful.add(result);
            }
            assertEquals(List.of(Files.readString(target)), successful);
        }
        if (Files.getFileAttributeView(target, PosixFileAttributeView.class) != null) {
            assertEquals(
                    "rw-------",
                    PosixFilePermissions.toString(Files.getPosixFilePermissions(target)));
        }
        try (var paths = Files.list(directory)) {
            assertEquals(List.of(target), paths.toList());
        }
    }

    @Test
    void failureWhileStagingLeavesNoPartialConfiguration() throws IOException {
        var target = directory.resolve("config.json");
        assertThrows(
                IOException.class,
                () ->
                        AtomicFiles.create(
                                target,
                                temp -> {
                                    Files.writeString(temp, "partial");
                                    throw new IOException("disk failure");
                                }));
        try (var paths = Files.list(directory)) {
            assertEquals(0, paths.count());
        }
    }

    @Test
    void competingDestinationInstalledInsideWriterIsNeverReplaced() throws IOException {
        var target = directory.resolve("config.json");
        assertThrows(
                FileAlreadyExistsException.class,
                () ->
                        AtomicFiles.create(
                                target,
                                temp -> {
                                    Files.writeString(temp, "new");
                                    Files.writeString(target, "winner");
                                }));
        assertEquals("winner", Files.readString(target));
    }

    @Test
    void existingAndDanglingSymlinksAreRejected() throws IOException {
        var settings = directory.resolve("settings");
        Path link;
        try {
            link = Files.createSymbolicLink(directory.resolve("config.json"), settings);
        } catch (UnsupportedOperationException | FileSystemException notSupported) {
            org.junit.jupiter.api.Assumptions.abort("Symlinks unavailable");
            return;
        }
        for (int i = 0; i < 2; i++) {
            assertThrows(
                    FileAlreadyExistsException.class,
                    () -> AtomicFiles.create(link, temp -> fail("existing path")));
            assertTrue(Files.isSymbolicLink(link));
            if (i == 0) {
                assertTrue(Files.notExists(settings));
                Files.writeString(settings, "original");
            }
        }
        assertEquals("original", Files.readString(settings));
    }
}
