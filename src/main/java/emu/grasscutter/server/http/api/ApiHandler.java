package emu.grasscutter.server.http.api;

import emu.grasscutter.server.http.Router;
import io.javalin.config.RoutesConfig;

/** Read-only status endpoints, for uptime monitors and server-list widgets. */
public final class ApiHandler implements Router {
    public static final int ERROR_RET_CODE = -1;
    public static final int SUCCESS_RET_CODE = 0;

    private final ServerMonitor monitor;
    private final boolean metricsEnabled;

    public ApiHandler() {
        this(LocalServerMonitor.INSTANCE, Boolean.getBoolean("astaps.metrics.enabled"));
    }

    ApiHandler(ServerMonitor monitor, boolean metricsEnabled) {
        this.monitor = monitor;
        this.metricsEnabled = metricsEnabled;
    }

    @Override
    public void applyRoutes(RoutesConfig routes) {
        routes.get("/api/help", ServerStatusHandler::listRoutes);
        routes.get("/api/status", ctx -> ServerStatusHandler.serverStatus(ctx, monitor));
        routes.get("/health/live", ctx -> ServerStatusHandler.probe(ctx, monitor::liveness));
        routes.get("/health/ready", ctx -> ServerStatusHandler.probe(ctx, monitor::readiness));
        routes.get("/metrics", ctx -> MetricsHandler.serve(ctx, monitor, metricsEnabled));
        // /status/server is already served by GenericHandler.
    }
}
