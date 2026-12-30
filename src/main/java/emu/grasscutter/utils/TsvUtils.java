package emu.grasscutter.utils;

import emu.grasscutter.io.TableReader;

import java.nio.file.Path;
import java.util.List;

/** Compatibility entry points for resource loaders and plugins. */
public final class TsvUtils {
    private static final TableReader READER = new TableReader(JsonUtils::decode);

    private TsvUtils() {}

    public static <T> T newObj(Class<T> objClass) {
        return READER.newObj(objClass);
    }

    public static <T> List<T> loadTsvToListSetField(Path filename, Class<T> classType) {
        return READER.readTsv(filename, classType);
    }

    public static <T> List<T> loadTsjToListSetField(Path filename, Class<T> classType) {
        return READER.readTsj(filename, classType);
    }

    public static <T> List<List<T>> loadTsjsToListsConstructor(
            Class<T> classType, Path... filenames) throws Exception {
        return READER.readTsjByConstructor(classType, filenames);
    }
}
