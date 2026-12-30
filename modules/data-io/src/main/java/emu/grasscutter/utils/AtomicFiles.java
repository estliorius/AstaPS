package emu.grasscutter.utils;

import static java.nio.file.StandardCopyOption.ATOMIC_MOVE;
import static java.nio.file.StandardCopyOption.REPLACE_EXISTING;

import java.io.IOException;
import java.nio.file.*;
import java.nio.file.attribute.PosixFileAttributeView;

/** Stage a complete file before replacing a configuration or cache used by other readers. */
public final class AtomicFiles {
    private AtomicFiles() {}

    @FunctionalInterface
    public interface Writer {
        void write(Path temporaryFile) throws IOException;
    }

    public static void replace(Path path, Writer writer) throws IOException {
        // Follow the operator's symlink and stage beside its target for a same-filesystem rename.
        boolean exists = !Files.notExists(path, LinkOption.NOFOLLOW_LINKS);
        var target = exists ? path.toRealPath() : path.toAbsolutePath();
        // Renaming in a writable directory could otherwise bypass the file's read-only flag.
        if (exists && (!Files.isRegularFile(target) || !Files.isWritable(target))) {
            throw new AccessDeniedException(target.toString());
        }
        var temp = Files.createTempFile(target.getParent(), ".astaps-", ".tmp");
        try {
            writer.write(temp);
            if (exists
                    && Files.getFileAttributeView(target, PosixFileAttributeView.class) != null) {
                Files.setPosixFilePermissions(temp, Files.getPosixFilePermissions(target));
            }
            try {
                Files.move(temp, target, ATOMIC_MOVE, REPLACE_EXISTING);
            } catch (AtomicMoveNotSupportedException unsupported) {
                Files.move(temp, target, REPLACE_EXISTING);
            }
        } finally {
            Files.deleteIfExists(temp);
        }
    }
}
