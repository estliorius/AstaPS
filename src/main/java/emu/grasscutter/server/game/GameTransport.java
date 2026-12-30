package emu.grasscutter.server.game;

/** Coordinates the dispatch reconnect worker, the lifecycle owner and KCP's own JVM hook. */
final class GameTransport {
    private volatile boolean closing;
    private boolean kcpStopped;

    synchronized void ifOpen(Runnable connect) {
        if (!closing) connect.run();
    }

    synchronized boolean closeAdmission() {
        if (closing) return false;
        closing = true;
        return true;
    }

    boolean isClosing() {
        return closing;
    }

    void shutdown(boolean initialized, Runnable save, Runnable stop, Runnable stopLogic) {
        // An empty logout submission would start a Netty worker even before KCP initialization.
        if (!initialized) return;
        try {
            save.run();
        } finally {
            boolean interrupted = Thread.interrupted();
            try {
                stopKcp(true, stop);
            } finally {
                try {
                    stopLogic.run();
                } finally {
                    if (interrupted) Thread.currentThread().interrupt();
                }
            }
        }
    }

    synchronized void stopKcp(boolean initialized, Runnable stop) {
        if (!initialized || kcpStopped) return;
        kcpStopped = true;
        stop.run();
    }
}
