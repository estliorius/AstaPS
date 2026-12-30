package emu.grasscutter.database;

import static org.junit.jupiter.api.Assertions.*;

import org.junit.jupiter.api.Test;

class GachaRecordRepositoryTest {
    @Test
    void invalidOffsetsAndUnlimitedPagesFailBeforeQueryingMongo() {
        var repository = new GachaRecordRepository(null);
        assertThrows(IllegalArgumentException.class, () -> repository.page(1, 2, -1, 10));
        assertThrows(
                IllegalArgumentException.class, () -> repository.page(1, 2, Integer.MAX_VALUE, 2));
        assertThrows(IllegalArgumentException.class, () -> repository.page(1, 2, 0, 0));
        assertThrows(IllegalArgumentException.class, () -> repository.pageCount(1, 2, -10));
    }
}
