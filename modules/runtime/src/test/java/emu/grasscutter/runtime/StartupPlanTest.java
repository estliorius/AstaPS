package emu.grasscutter.runtime;

import static emu.grasscutter.runtime.StartupPlan.Mode.*;
import static emu.grasscutter.runtime.StartupPlan.Stage.*;

import static org.junit.jupiter.api.Assertions.*;

import org.junit.jupiter.params.ParameterizedTest;
import org.junit.jupiter.params.provider.EnumSource;

import java.util.HashSet;

class StartupPlanTest {
    @ParameterizedTest
    @EnumSource(StartupPlan.Mode.class)
    void startImmediatelyOnlyReordersTheHybridListener(StartupPlan.Mode mode) {
        for (boolean early : new boolean[] {true, false}) {
            var plan = new StartupPlan(mode, early);
            var steps = plan.stages();
            assertEquals(mode, plan.mode());
            assertEquals(steps.size(), new HashSet<>(steps).size());
            assertEquals(COMMANDS, steps.getFirst());
            assertTrue(steps.indexOf(DATABASE) < steps.indexOf(PLUGINS));
            assertEquals(mode != GAME_ONLY, steps.contains(HTTP_ROUTES));
            assertEquals(mode != GAME_ONLY, steps.contains(HTTP_LISTENERS));
            assertEquals(mode != DISPATCH_ONLY, steps.contains(GAME_DATA));
            assertEquals(mode != DISPATCH_ONLY, steps.contains(RUNTIME_SETUP));
            assertEquals(mode != DISPATCH_ONLY, steps.contains(GAME_LISTENER));
            if (plan.hasHttp()) {
                assertTrue(steps.indexOf(PLUGINS) < steps.indexOf(HTTP_ROUTES));
                assertTrue(steps.indexOf(HTTP_ROUTES) < steps.indexOf(HTTP_LISTENERS));
            }
            if (plan.hasGame()) assertTrue(steps.indexOf(GAME_DATA) < steps.indexOf(GAME_LISTENER));
            if (mode == HYBRID) {
                assertEquals(early, steps.indexOf(HTTP_LISTENERS) < steps.indexOf(GAME_DATA));
                assertTrue(steps.indexOf(HTTP_LISTENERS) < steps.indexOf(GAME_LISTENER));
            }
            assertTrue(steps.indexOf(MONITORS) > steps.indexOf(PLUGINS));
            assertEquals(ENABLE_PLUGINS, steps.getLast());
            assertThrows(UnsupportedOperationException.class, steps::clear);
        }
    }
}
