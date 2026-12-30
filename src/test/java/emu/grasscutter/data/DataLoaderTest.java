package emu.grasscutter.data;

import static org.junit.jupiter.api.Assertions.*;

import emu.grasscutter.utils.FileUtils;
import java.io.FileNotFoundException;
import java.io.IOException;
import java.util.UUID;
import org.junit.jupiter.api.Test;

class DataLoaderTest {
    @Test
    void missingDataHasAnActionableCheckedException() {
        String name = UUID.randomUUID() + ".json";
        var missing = assertThrows(FileNotFoundException.class, () -> DataLoader.loadReader(name));
        assertTrue(missing.getMessage().contains(name));
        assertInstanceOf(IOException.class, missing.getCause());
        assertThrows(FileNotFoundException.class, () -> DataLoader.load(name, false));
    }

    @Test
    void bundledDefaultsAreAvailableOnTheClasspath() throws Exception {
        try (var input = DataLoader.load("GameAnnouncement.json")) {
            assertNotEquals(-1, input.read());
        }
        assertTrue(
                FileUtils.getPathsFromResource("/defaults/data/").stream()
                        .anyMatch(p -> p.getFileName().toString().equals("GameAnnouncement.json")));
    }
}
