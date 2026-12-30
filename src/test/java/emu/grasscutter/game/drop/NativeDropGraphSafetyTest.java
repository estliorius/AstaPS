package emu.grasscutter.game.drop;

import static org.junit.jupiter.api.Assertions.*;

import java.math.BigDecimal;
import org.junit.jupiter.api.Test;

/**
 * Checks all checked-in native pool-invocation laws, without inventing item identities. External
 * DropSubTable candidates and quota/delivery metadata are outside this graph.
 */
class NativeDropGraphSafetyTest {
    @Test
    void allNativeServerTablesMeetTheNewBudgets() throws Exception {
        var reports = NativeDropGraphFixture.load().verify();
        assertEquals(16895, reports.size());
        BigDecimal maximumMean =
                reports.values().stream()
                        .map(report -> new BigDecimal(report.expectedNodes()))
                        .max(BigDecimal::compareTo)
                        .orElseThrow();
        assertEquals(0, new BigDecimal("22").compareTo(maximumMean));
        assertTrue(
                reports.values().stream()
                        .allMatch(report ->
                                report.nodeTailUpperBound().compareTo(new BigDecimal("1e-30")) < 0
                                        && report.depthTailUpperBound()
                                                        .compareTo(new BigDecimal("1e-30"))
                                                < 0));
        System.out.println(
                "Native graph: "
                        + reports.size()
                        + " tables; maximum mean="
                        + maximumMean
                        + "; both tail bounds below 1e-30 (external candidates/quotas excluded)");
    }
}
