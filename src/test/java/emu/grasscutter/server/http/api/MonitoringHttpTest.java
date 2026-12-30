package emu.grasscutter.server.http.api;

import static org.junit.jupiter.api.Assertions.*;

import com.google.gson.JsonParser;

import emu.grasscutter.runtime.ServerLifecycle.Phase;
import emu.grasscutter.server.http.HttpServer;

import io.javalin.Javalin;

import org.junit.jupiter.api.AfterEach;
import org.junit.jupiter.api.Test;
import org.junit.jupiter.api.Timeout;

import java.net.ProxySelector;
import java.net.URI;
import java.net.http.HttpClient;
import java.net.http.HttpRequest;
import java.net.http.HttpResponse;
import java.time.Duration;
import java.util.List;
import java.util.Set;

@Timeout(30)
class MonitoringHttpTest {
    private final MonitorFixture monitor = new MonitorFixture();
    private final HttpClient client =
            HttpClient.newBuilder()
                    .proxy(ProxySelector.of(null))
                    .connectTimeout(Duration.ofSeconds(3))
                    .build();
    private Javalin server;

    private void start(boolean metricsEnabled) {
        server =
                Javalin.create(config -> {
                    new HttpServer.UnhandledRequestRouter().applyRoutes(config.routes);
                    new ApiHandler(monitor, metricsEnabled).applyRoutes(config.routes);
                });
        server.start("127.0.0.1", 0);
    }

    @AfterEach
    void stop() {
        client.close();
        if (server != null) server.stop();
    }

    private HttpResponse<String> get(String path, String... headers) throws Exception {
        var uri = URI.create("http://127.0.0.1:" + server.port() + path);
        var request = HttpRequest.newBuilder(uri).timeout(Duration.ofSeconds(5));
        if (headers.length > 0) request.headers(headers);
        return client.send(request.build(), HttpResponse.BodyHandlers.ofString());
    }

    private void probe(String path, int status, String reason) throws Exception {
        var response = get(path);
        assertEquals(status, response.statusCode());
        assertEquals("no-store", response.headers().firstValue("Cache-Control").orElseThrow());
        var json = JsonParser.parseString(response.body()).getAsJsonObject();
        assertEquals(Set.of("status", "reason"), json.keySet());
        assertEquals(status == 200 ? "UP" : "DOWN", json.get("status").getAsString());
        assertEquals(reason, json.get("reason").getAsString());
    }

    @Test
    void probesFollowTransitionsAndDependenciesWithoutLeakingErrors() throws Exception {
        start(true);
        monitor.state = Phase.STARTING;
        probe("/health/live", 200, "LIVE");
        probe("/health/ready", 503, "STARTING");
        assertEquals(0, monitor.readings.get());
        monitor.state = Phase.READY;
        probe("/health/ready", 200, "READY");
        monitor.observation = MonitorFixture.game(60_000, false);
        probe("/health/ready", 503, "GAME_TICK_STALLED");
        monitor.observation = MonitorFixture.game(60_000, true);
        probe("/health/ready", 503, "DATABASE_DOWN");
        probe("/health/live", 200, "LIVE");
        monitor.duringRead =
                () -> {
                    throw new IllegalStateException("sensitive failure");
                };
        probe("/health/ready", 503, "UNAVAILABLE");
        var unavailable = get("/metrics");
        assertEquals(503, unavailable.statusCode());
        assertFalse(unavailable.body().contains("sensitive"));
        for (var phase : List.of(Phase.STOPPING, Phase.STOPPED, Phase.FAILED)) {
            monitor.state = phase;
            probe("/health/live", 503, phase.name());
            probe("/health/ready", 503, phase.name());
        }
    }

    @Test
    void defaultDisabledMetricsReturnForbiddenEvenWithTheLegacyNotFoundHandler() throws Exception {
        start(false);
        assertEquals(403, get("/metrics").statusCode());
        assertEquals(0, monitor.readings.get());
        var status = JsonParser.parseString(get("/api/status").body()).getAsJsonObject();
        assertEquals(0, status.get("retcode").getAsInt());
        var lifecycle = status.getAsJsonObject("lifecycle");
        assertEquals("READY", lifecycle.get("phase").getAsString());
        assertFalse(lifecycle.has("currentStage"));
        assertEquals(20, lifecycle.get("startupMillis").getAsLong());
        assertEquals(2, lifecycle.getAsJsonArray("completedStages").size());
        var tick = status.getAsJsonObject("game").getAsJsonObject("tick");
        assertEquals(
                Set.of(
                        "completedCount",
                        "lastCompletedAtMillis",
                        "ageMillis",
                        "lastDurationMillis",
                        "maxDurationMillis"),
                tick.keySet());
        assertEquals(-1, tick.get("ageMillis").getAsLong());
        assertEquals("/api/help\n/api/status\n/status/server\n", get("/api/help").body());
    }

    @Test
    void onlyDirectOptedInLoopbackRequestsCollectMetrics() throws Exception {
        start(true);
        for (String header :
                List.of("Forwarded", "X-Forwarded-For", "X-Real-IP", "Origin", "Via")) {
            assertEquals(403, get("/metrics", header, "127.0.0.1").statusCode(), header);
        }
        assertEquals(0, monitor.readings.get());
        var response = get("/metrics");
        assertEquals(200, response.statusCode());
        assertTrue(
                response.headers()
                        .firstValue("Content-Type")
                        .orElseThrow()
                        .contains("version=0.0.4"));
        assertTrue(response.body().contains("astaps_ready 1\n"));
        assertEquals(1, monitor.readings.get());
    }
}
