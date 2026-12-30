package emu.grasscutter;

import static emu.grasscutter.utils.lang.Language.translate;

import emu.grasscutter.command.CommandMap;
import emu.grasscutter.utils.objects.JLineLogbackAppender;

import org.jline.reader.*;
import org.jline.terminal.*;
import org.slf4j.Logger;

import java.io.IOError;
import java.io.IOException;
import java.util.function.BooleanSupplier;

/** Lazily owns one terminal. Headless deployments need neither JLine nor stdin polling. */
final class ServerConsole implements AutoCloseable {
    private final Logger logger;
    private LineReader reader;
    private volatile boolean closed;

    ServerConsole(Logger logger) {
        this.logger = logger;
    }

    synchronized LineReader reader() {
        if (closed) throw new IllegalStateException("Console closed");
        if (reader != null) return reader;
        Terminal terminal;
        try {
            terminal = TerminalBuilder.builder().jni(true).build();
        } catch (Exception nativeTerminalUnavailable) {
            try {
                terminal = TerminalBuilder.builder().dumb(true).build();
            } catch (IOException unavailable) {
                unavailable.addSuppressed(nativeTerminalUnavailable);
                throw new IllegalStateException("Cannot open the console", unavailable);
            }
        }
        reader = LineReaderBuilder.builder().terminal(terminal).build();
        JLineLogbackAppender.setPrinter(reader::printAbove);
        return reader;
    }

    void run(CommandMap commands, BooleanSupplier enabled, Runnable exit) {
        if (!enabled.getAsBoolean()) {
            logger.info("Server is running without an interactive console.");
            return;
        }
        logger.info(translate("messages.status.done"));
        boolean interrupted = false;
        while (!closed && enabled.getAsBoolean()) {
            String input;
            try {
                input = reader().readLine(commands.getConsolePrompt());
            } catch (UserInterruptException signal) {
                if (interrupted) {
                    exit.run();
                    return;
                }
                interrupted = true;
                logger.info("Press Ctrl-C again to shut down.");
                continue;
            } catch (EndOfFileException eof) {
                // A redirected stdin returns EOF forever. The listeners remain active.
                logger.info("No console attached, running without commands.");
                return;
            } catch (IOError failure) {
                logger.error("Could not read the console.", failure);
                return;
            } catch (IllegalStateException terminalClosed) {
                if (!closed) logger.warn("Console unavailable.", terminalClosed);
                return;
            }
            interrupted = false;
            if (closed) return;
            try {
                commands.invoke(null, null, input);
            } catch (Exception failure) {
                logger.error(translate("messages.game.command_error"), failure);
            }
        }
    }

    @Override
    public synchronized void close() throws IOException {
        if (closed) return;
        closed = true;
        if (reader == null) return;
        JLineLogbackAppender.setPrinter(null);
        reader.getTerminal().close();
    }
}
