package emu.grasscutter.server.http.api;

import static emu.grasscutter.config.Configuration.ACCOUNT;
import static emu.grasscutter.config.Configuration.GAME_INFO;

import emu.grasscutter.GameConstants;
import emu.grasscutter.Grasscutter;
import emu.grasscutter.runtime.ServerLifecycle;
import emu.grasscutter.server.ServerWatchdog;
import emu.grasscutter.server.game.GameServer;
import emu.grasscutter.server.game.GameSessionManager;
import emu.grasscutter.server.telemetry.HostSampler;
import emu.grasscutter.server.telemetry.TickSnapshot;
import emu.grasscutter.server.threading.ThreadPoolManager;

/** Reads local observations only. Probing availability never opens a database connection. */
enum LocalServerMonitor implements ServerMonitor {
    INSTANCE;

    private final HostSampler host = new HostSampler();

    @Override
    public ServerLifecycle.Snapshot startup() {
        return Grasscutter.getLifecycleSnapshot();
    }

    @Override
    public Checks checks() {
        return checks(Grasscutter.getGameServer());
    }

    private Checks checks(GameServer server) {
        var cached = host.get();
        boolean present = server != null && server.getPlayers() != null;
        var tick = TickSnapshot.ABSENT;
        if (present) {
            long completed = server.getCompletedTickCount();
            long age =
                    TickSnapshot.ageMillis(
                            completed, server.getLastTickCompletedNanos(), System.nanoTime());
            tick =
                    new TickSnapshot(
                            completed,
                            server.getLastTickCompletedAtMillis(),
                            age,
                            server.getLastTickDurationMillis(),
                            server.getMaxTickDurationMillis());
        }
        return new Checks(
                cached,
                GAME_INFO.watchdog.enableDatabaseMonitor,
                ServerWatchdog.isDatabaseDown(),
                Grasscutter.getRunMode() != Grasscutter.ServerRunMode.DISPATCH_ONLY,
                present,
                tick,
                GAME_INFO.tickRateMs);
    }

    @Override
    public Sample sample() {
        var server = Grasscutter.getGameServer();
        var checks = checks(server);
        return new Sample(
                checks,
                checks.gamePresent() ? server.getPlayers().size() : 0,
                ACCOUNT.maxPlayer,
                GameConstants.VERSION,
                checks.gamePresent() ? GameSessionManager.getLogicThread().pendingTasks() : -1,
                ThreadPoolManager.getInstance().snapshots());
    }
}
