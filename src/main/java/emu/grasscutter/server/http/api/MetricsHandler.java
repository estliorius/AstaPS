package emu.grasscutter.server.http.api;

import emu.grasscutter.database.DatabaseHelper;

import io.javalin.http.Context;

import org.eclipse.jetty.ee10.servlet.ServletContextRequest;

import java.net.InetSocketAddress;
import java.net.SocketAddress;
import java.util.Locale;

/** Opt-in endpoint for a scraper in the same network namespace as the server. */
final class MetricsHandler {
    private static final String CONTENT_TYPE = "text/plain; version=0.0.4; charset=utf-8";

    private MetricsHandler() {}

    static void serve(Context ctx, ServerMonitor monitor, boolean enabled) {
        ctx.header("Cache-Control", "no-store");
        if (!enabled || !isDirectRequest(ctx)) {
            // The legacy HTTP fallback turns a 404 into a 200. Deny explicitly.
            ctx.status(403).contentType("text/plain").result("Forbidden\n");
            return;
        }
        ctx.contentType(CONTENT_TYPE);
        try {
            var sample = monitor.sample();
            var ready = monitor.readiness(sample.checks()).up();
            ctx.result(PrometheusMetrics.render(sample, ready, DatabaseHelper.writerSnapshot()));
        } catch (RuntimeException failure) {
            ctx.status(503).result("# Metrics unavailable\n");
        }
    }

    private static boolean isDirectRequest(Context ctx) {
        try {
            var request = ctx.req();
            // Check the socket, not an IP supplied by a request header or proxy helper.
            var endpoint =
                    ServletContextRequest.getServletContextRequest(request)
                            .getConnectionMetaData()
                            .getConnection()
                            .getEndPoint();
            if (!isLoopback(endpoint.getRemoteSocketAddress())) return false;

            // Do not let a browser origin or a local reverse proxy grant external access.
            var names = request.getHeaderNames();
            while (names.hasMoreElements()) {
                var name = names.nextElement().toLowerCase(Locale.ROOT);
                if (name.equals("origin")
                        || name.equals("forwarded")
                        || name.startsWith("x-forwarded-")
                        || name.equals("x-real-ip")
                        || name.equals("cf-connecting-ip")
                        || name.equals("via")) return false;
            }
            return switch (request.getServerName().toLowerCase(Locale.ROOT)) {
                case "localhost",
                        "127.0.0.1",
                        "::1",
                        "[::1]",
                        "0:0:0:0:0:0:0:1",
                        "[0:0:0:0:0:0:0:1]" ->
                        true;
                default -> false;
            };
        } catch (RuntimeException unavailable) {
            // A connector that cannot provide an actual peer address is never trusted.
            return false;
        }
    }

    static boolean isLoopback(SocketAddress peer) {
        return peer instanceof InetSocketAddress inet
                && !inet.isUnresolved()
                && inet.getAddress().isLoopbackAddress();
    }
}
