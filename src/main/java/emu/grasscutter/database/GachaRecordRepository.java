package emu.grasscutter.database;

import dev.morphia.Datastore;
import dev.morphia.query.FindOptions;
import dev.morphia.query.Query;
import dev.morphia.query.Sort;
import dev.morphia.query.filters.Filters;

import emu.grasscutter.game.gacha.GachaRecord;

import java.util.List;

/** A history page and its total must use the same owner, banner type and page size. */
record GachaRecordRepository(Datastore store) {
    List<GachaRecord> page(int ownerId, int type, int page, int pageSize) {
        checkSize(pageSize);
        long skip = (long) pageSize * page;
        if (skip < 0 || skip > Integer.MAX_VALUE) {
            throw new IllegalArgumentException("Page offset is outside MongoDB's skip range");
        }
        // Several records can share a millisecond. Break ties before applying skip and limit.
        var options =
                new FindOptions()
                        .sort(Sort.descending("transactionDate"), Sort.descending("_id"))
                        .skip((int) skip)
                        .limit(pageSize);
        try (var cursor = records(ownerId, type, options).iterator()) {
            return cursor.toList();
        }
    }

    long pageCount(int ownerId, int type, int pageSize) {
        checkSize(pageSize);
        return Math.ceilDiv(records(ownerId, type, new FindOptions()).count(), pageSize);
    }

    private Query<GachaRecord> records(int ownerId, int type, FindOptions options) {
        return store.find(GachaRecord.class, options)
                .filter(Filters.eq("ownerId", ownerId), Filters.eq("gachaType", type));
    }

    private static void checkSize(int pageSize) {
        if (pageSize <= 0) throw new IllegalArgumentException("Page size must be positive");
    }
}
