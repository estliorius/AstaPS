package emu.grasscutter.server.http.api;

import static emu.grasscutter.server.http.api.ApiHandler.ERROR_RET_CODE;

import emu.grasscutter.Grasscutter;
import emu.grasscutter.utils.JsonUtils;
import io.javalin.http.Context;
import java.util.function.Supplier;

/** Read-only HTTP adapters. Probe responses never contain stack traces or host details. */
public final class ServerStatusHandler {
    private static final String JSON = "application/json; charset=UTF-8";

    private ServerStatusHandler() {}

    public static void serverStatus(Context ctx) {
        serverStatus(ctx, LocalServerMonitor.INSTANCE);
    }

    static void serverStatus(Context ctx, ServerMonitor monitor) {
        ctx.contentType(JSON).header("Cache-Control", "no-store");
        try {
            ctx.result(JsonUtils.encode(StatusJson.from(monitor.sample(), monitor.startup())));
        } catch (RuntimeException failure) {
            // Preserve the status endpoint's existing error document for older clients.
            Grasscutter.getLogger().warn("Failed to build the status response.", failure);
            ctx.result("{\"retcode\":" + ERROR_RET_CODE + ",\"message\":\"internal error\"}");
        }
    }

    static void probe(Context ctx, Supplier<ServerMonitor.Probe> check) {
        ServerMonitor.Probe result;
        try {
            result = check.get();
        } catch (RuntimeException failure) {
            result = ServerMonitor.Probe.UNAVAILABLE;
        }
        // Both fields come from a closed vocabulary, independent of the server JSON mapper.
        ctx.header("Cache-Control", "no-store")
                .contentType(JSON)
                .status(result.up() ? 200 : 503)
                .result(
                        "{\"status\":\""
                                + (result.up() ? "UP" : "DOWN")
                                + "\",\"reason\":\""
                                + result.name()
                                + "\"}");
    }

    public static void listRoutes(Context ctx) {
        ctx.contentType("text/plain; charset=UTF-8");
        ctx.result(
                """
                /api/help
                /api/status
                /status/server
                """);
    }
}
