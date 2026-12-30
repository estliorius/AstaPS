package emu.grasscutter.runtime;

import java.util.ArrayList;
import java.util.List;
import java.util.Objects;

/** Pure boot ordering shared by the server and the offline plan command. */
public final class StartupPlan {
    public enum Mode {
        HYBRID,
        GAME_ONLY,
        DISPATCH_ONLY
    }

    public enum Stage {
        COMMANDS,
        DATABASE,
        SERVICES,
        SERVER_INSTANCES,
        PLUGINS,
        HTTP_ROUTES,
        HTTP_LISTENERS,
        GAME_DATA,
        GAME_LISTENER,
        RUNTIME_SETUP,
        MONITORS,
        ENABLE_PLUGINS
    }

    private final Mode mode;
    private final List<Stage> stages;

    public StartupPlan(Mode mode, boolean startHttpImmediately) {
        this.mode = Objects.requireNonNull(mode);
        var sequence =
                new ArrayList<>(
                        List.of(
                                Stage.COMMANDS,
                                Stage.DATABASE,
                                Stage.SERVICES,
                                Stage.SERVER_INSTANCES,
                                Stage.PLUGINS));
        if (hasHttp()) {
            sequence.add(Stage.HTTP_ROUTES);
            if (startHttpImmediately) sequence.add(Stage.HTTP_LISTENERS);
        }
        if (hasGame()) sequence.add(Stage.GAME_DATA);
        if (hasHttp() && !startHttpImmediately) sequence.add(Stage.HTTP_LISTENERS);
        if (hasGame()) sequence.add(Stage.GAME_LISTENER);
        if (hasGame()) sequence.add(Stage.RUNTIME_SETUP);
        sequence.add(Stage.MONITORS);
        sequence.add(Stage.ENABLE_PLUGINS);
        stages = List.copyOf(sequence);
    }

    public Mode mode() {
        return mode;
    }

    public boolean hasHttp() {
        return mode != Mode.GAME_ONLY;
    }

    public boolean hasGame() {
        return mode != Mode.DISPATCH_ONLY;
    }

    public List<Stage> stages() {
        return stages;
    }
}
