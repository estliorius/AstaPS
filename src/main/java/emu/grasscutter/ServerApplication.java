package emu.grasscutter;

import static emu.grasscutter.runtime.ServerLifecycle.Order.*;
import static emu.grasscutter.utils.lang.Language.translate;

import ch.qos.logback.classic.LoggerContext;
import emu.grasscutter.auth.DefaultAuthentication;
import emu.grasscutter.command.CommandMap;
import emu.grasscutter.command.DefaultPermissionHandler;
import emu.grasscutter.database.DatabaseHelper;
import emu.grasscutter.database.DatabaseManager;
import emu.grasscutter.plugin.PluginManager;
import emu.grasscutter.plugin.api.ServerHelper;
import emu.grasscutter.runtime.ServerLifecycle;
import emu.grasscutter.runtime.ServerLifecycle.Cleanup;
import emu.grasscutter.runtime.ServerLifecycle.Step;
import emu.grasscutter.runtime.StartupPlan;
import emu.grasscutter.server.ServerWatchdog;
import emu.grasscutter.server.game.GameServer;
import emu.grasscutter.server.http.HttpServer;
import emu.grasscutter.utils.LuaShell;
import emu.grasscutter.utils.objects.ServerLogEventAppender;

import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

import java.time.Duration;
import java.util.concurrent.TimeUnit;

/**
 * Composition root. Owns the application's services and publishes the legacy static handles for
 * plugins. Neither the boot plan nor the shutdown controller depends on these services.
 */
final class ServerApplication {
    private final ServerLifecycle lifecycle;
    private final StartupPlan plan;
    private final RuntimeMonitor monitor;
    private final Logger logger = Grasscutter.getLogger();
    private GameServer game;
    private HttpServer http;
    private PluginManager plugins;

    ServerApplication(ServerLifecycle lifecycle, StartupPlan plan, RuntimeMonitor monitor) {
        this.lifecycle = lifecycle;
        this.plan = plan;
        this.monitor = monitor;
    }

    void run() throws Exception {
        var steps = plan.stages().stream().map(this::bind).toList();
        var hook = new Thread(this::shutdown, "shutdown");
        Runtime.getRuntime().addShutdownHook(hook);
        try {
            if (!lifecycle.start(steps)) return;
            logger.info("Server ready ({})", plan.mode());
            for (var timing : lifecycle.snapshot().timings()) {
                logger.debug("Startup {} took {} ms", timing.step(), timing.millis());
            }
            // In a service container the console may return immediately. Listeners remain live.
            Grasscutter.startConsole();
        } catch (Exception | Error failure) {
            logger.error(
                    "Server failed during {} ({})",
                    lifecycle.snapshot().step(),
                    failure.getClass().getSimpleName());
            try {
                lifecycle.close();
            } catch (RuntimeException cleanup) {
                failure.addSuppressed(cleanup);
            }
            try {
                Runtime.getRuntime().removeShutdownHook(hook);
            } catch (IllegalStateException alreadyStopping) {
                // The hook is already running. The controller releases each resource only once.
            }
            throw failure;
        }
    }

    private Step bind(StartupPlan.Stage stage) {
        var name = stage.name();
        return switch (stage) {
            case COMMANDS ->
                    new Step(
                            name,
                            this::commands,
                            new Cleanup(INGRESS, Grasscutter::closeConsole),
                            new Cleanup(WORKERS, this::stopWorkers));
            case DATABASE ->
                    new Step(
                            name,
                            DatabaseManager::initialize,
                            new Cleanup(STORAGE, DatabaseManager::shutdown));
            case SERVICES ->
                    new Step(name, this::services, new Cleanup(WRITERS, this::drainWriters));
            case SERVER_INSTANCES ->
                    new Step(
                            name,
                            this::createServers,
                            new Cleanup(
                                    INGRESS,
                                    () -> {
                                        if (game != null) game.stopAdmission();
                                    }),
                            new Cleanup(
                                    SCHEDULED_WORK,
                                    () -> {
                                        if (game != null && game.getTaskMap() != null)
                                            game.getTaskMap().shutdown();
                                    }),
                            new Cleanup(
                                    SCHEDULED_WORK,
                                    () -> {
                                        if (game != null && game.getScheduler() != null)
                                            game.getScheduler().close();
                                    }),
                            new Cleanup(
                                    SERVICES,
                                    () -> {
                                        if (game != null) game.onServerShutdown();
                                    }));
            case PLUGINS ->
                    new Step(
                            name,
                            this::loadPlugins,
                            new Cleanup(EXTENSIONS, () -> ServerLogEventAppender.setListener(null)),
                            new Cleanup(
                                    EXTENSIONS,
                                    () -> {
                                        if (plugins != null) plugins.disablePlugins();
                                    }));
            case HTTP_ROUTES -> new Step(name, () -> http.installBuiltIns());
            case HTTP_LISTENERS ->
                    new Step(
                            name,
                            Grasscutter::startDispatch,
                            new Cleanup(
                                    INGRESS,
                                    () -> {
                                        var dispatch = Grasscutter.getDispatchServer();
                                        if (dispatch != null) dispatch.stop(2_000);
                                    }),
                            new Cleanup(INGRESS, () -> http.stop()));
            case GAME_DATA -> new Step(name, () -> ServerResources.load(game));
            case GAME_LISTENER -> new Step(name, () -> game.start());
            case RUNTIME_SETUP -> new Step(name, LuaShell::addLoginLuaShell);
            case MONITORS ->
                    new Step(
                            name,
                            this::startMonitors,
                            new Cleanup(MONITORS, ServerWatchdog::stop),
                            new Cleanup(MONITORS, monitor::close));
            case ENABLE_PLUGINS -> new Step(name, () -> plugins.enablePlugins());
        };
    }

    private void commands() {
        Grasscutter.setCommandMap(new CommandMap(true, Grasscutter.consoleEnabled()));
        logger.info(translate("messages.status.starting"));
        logger.info(translate("messages.status.game_version", GameConstants.VERSION));
        logger.info(translate("messages.status.version", GameConstants.VERSION, "Asta"));
        logger.info("Commit: {} | Built: {}", BuildConfig.GIT_HASH, BuildConfig.BUILD_DATETIME);
    }

    private void services() {
        Grasscutter.setAuthenticationSystem(new DefaultAuthentication());
        Grasscutter.setPermissionHandler(new DefaultPermissionHandler());
    }

    private void createServers() {
        if (plan.hasGame()) {
            game = new GameServer();
            Grasscutter.setGameServer(game);
        }
        if (plan.hasHttp()) {
            http = new HttpServer();
            Grasscutter.setHttpServer(http);
        }
        new ServerHelper(game, http);
    }

    private void loadPlugins() {
        plugins = new PluginManager();
        Grasscutter.setPluginManager(plugins);
        ServerLogEventAppender.setListener(plugins::invokeEvent);
    }

    private void startMonitors() {
        monitor.start();
        ServerWatchdog.start();
    }

    private void shutdown() {
        try {
            if (!lifecycle.stop(Duration.ofSeconds(30))) {
                logger.error(
                        "Startup still in progress at shutdown deadline ({})",
                        lifecycle.snapshot().step());
            } else {
                logger.info("Server shutdown complete");
            }
        } catch (InterruptedException e) {
            Thread.currentThread().interrupt();
            logger.warn("Interrupted waiting for server shutdown");
        } catch (RuntimeException failure) {
            logger.error("Server shutdown incomplete", failure);
        } finally {
            // The asynchronous console and file appenders need a last flush before JVM exit.
            if (LoggerFactory.getILoggerFactory() instanceof LoggerContext context) context.stop();
        }
    }

    private void stopWorkers() throws InterruptedException {
        var executor = Grasscutter.getThreadPool();
        executor.shutdown();
        try {
            if (!executor.awaitTermination(5, TimeUnit.SECONDS)) executor.shutdownNow();
        } catch (InterruptedException interrupted) {
            executor.shutdownNow();
            throw interrupted;
        }
    }

    private void drainWriters() {
        var result = DatabaseHelper.shutdownWriters(Duration.ofSeconds(5));
        if (!result.completed()) {
            logger.error(
                    "Database shutdown incomplete: {} active, {} never started, interrupted={},"
                            + " pools={}",
                    result.activeAtTimeoutTaskCount(),
                    result.notStartedTaskCount(),
                    result.interrupted(),
                    result.pools());
            throw new IllegalStateException("Database writers did not drain in time");
        }
    }
}
