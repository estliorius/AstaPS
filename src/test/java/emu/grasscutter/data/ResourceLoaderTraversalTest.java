package emu.grasscutter.data;

import static org.junit.jupiter.api.Assertions.assertEquals;

import java.io.IOException;
import java.nio.file.*;
import java.util.*;
import org.junit.jupiter.api.Test;
import org.junit.jupiter.api.io.TempDir;

class ResourceLoaderTraversalTest {
    @Test
    void readsEachJsonOnceWithChildOverridesLast(@TempDir Path root) throws IOException {
        var child = Files.createDirectory(root.resolve("child"));
        var nested = Files.createDirectory(child.resolve("nested.json"));
        var third = Files.createFile(nested.resolve("third.json"));
        var second = Files.createFile(child.resolve("second.json"));
        var first = Files.createFile(root.resolve("first.json"));
        Files.createFile(root.resolve("ignored.json.bak"));

        var files = new ArrayList<Path>();
        ResourceLoader.forEachJsonByDirectory(root, files::add);

        assertEquals(List.of(first, second, third), files);
    }
}
