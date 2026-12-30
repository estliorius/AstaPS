package emu.grasscutter.utils.objects;

import ch.qos.logback.classic.spi.ILoggingEvent;
import ch.qos.logback.core.ConsoleAppender;
import java.nio.charset.StandardCharsets;
import java.util.function.Consumer;

/** Printing a message must never initialize the application or open a terminal. */
public final class JLineLogbackAppender extends ConsoleAppender<ILoggingEvent> {
    private static volatile Consumer<String> printer;

    public static void setPrinter(Consumer<String> target) {
        printer = target;
    }

    @Override
    protected void append(ILoggingEvent event) {
        if (!started) return;
        var active = printer;
        if (active == null) {
            super.append(event);
        } else {
            active.accept(new String(encoder.encode(event), StandardCharsets.UTF_8));
        }
    }
}
