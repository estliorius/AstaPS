package emu.grasscutter.server.telemetry;

/** A periodic loop measured without taking its execution lock. Negative timings are unavailable. */
public record TickSnapshot(
        long completedCount,
        long lastCompletedAtMillis,
        long ageMillis,
        long lastDurationMillis,
        long maxDurationMillis) {
    public static final TickSnapshot ABSENT = new TickSnapshot(0, 0, -1, -1, -1);

    public static long ageMillis(long completedCount, long lastCompletedNanos, long sampledNanos) {
        return completedCount <= 0
                ? -1L
                : Math.max(0L, (sampledNanos - lastCompletedNanos) / 1_000_000L);
    }

    public static boolean isStalled(
            long completedCount, long ageMillis, long uptimeMillis, int tickRateMs) {
        return completedCount <= 0
                ? uptimeMillis > 120_000L
                : ageMillis > Math.max(30_000L, tickRateMs * 10L);
    }
}
