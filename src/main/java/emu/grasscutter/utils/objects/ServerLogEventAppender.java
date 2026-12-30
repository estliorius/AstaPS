package emu.grasscutter.utils.objects;

import ch.qos.logback.classic.spi.ILoggingEvent;
import ch.qos.logback.core.AppenderBase;
import ch.qos.logback.core.encoder.Encoder;
import emu.grasscutter.server.event.internal.ServerLogEvent;
import java.nio.charset.StandardCharsets;
import java.util.function.Consumer;

public final class ServerLogEventAppender<E> extends AppenderBase<E> {
    protected Encoder<E> encoder;
    private static volatile Consumer<ServerLogEvent> listener;

    /** Installed only while a plugin manager exists. Boot logging must never initialize the server. */
    public static void setListener(Consumer<ServerLogEvent> target) {
        listener = target;
    }

    @Override
    protected void append(E event) {
        var receiver = listener;
        if (receiver == null) return;
        byte[] byteArray = this.encoder.encode(event);
        ServerLogEvent sle =
                new ServerLogEvent(
                        (ILoggingEvent) event, new String(byteArray, StandardCharsets.UTF_8));
        receiver.accept(sle);
    }

    public Encoder<E> getEncoder() {
        return this.encoder;
    }

    public void setEncoder(Encoder<E> encoder) {
        this.encoder = encoder;
    }
}
