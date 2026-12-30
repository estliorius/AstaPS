package emu.grasscutter.server.http;

import static emu.grasscutter.config.Configuration.HTTP_INFO;
import static org.junit.jupiter.api.Assertions.*;

import com.google.gson.JsonParser;
import emu.grasscutter.server.http.api.ApiHandler;
import emu.grasscutter.server.http.handlers.AnnouncementsHandler;
import io.javalin.config.RoutesConfig;
import java.net.ProxySelector;
import java.net.URI;
import java.net.http.HttpClient;
import java.net.http.HttpRequest;
import java.net.http.HttpResponse;
import java.time.Duration;
import org.junit.jupiter.api.Test;
import org.junit.jupiter.api.Timeout;

class HttpServerTest {
    public static final class TestRouter implements Router {
        private final String result;

        public TestRouter(String message, Integer value) {
            result = message + value;
        }

        @Override
        public void applyRoutes(RoutesConfig routes) {
            routes.get("/fixture", ctx -> ctx.result(result));
            routes.get(
                    "/error",
                    ctx -> {
                        throw new IllegalStateException("internal details");
                    });
        }
    }

    @Test
    @Timeout(30)
    void routesAcceptMultipleArgumentsAndKeepErrorsPrivate() throws Exception {
        var address = HTTP_INFO.bindAddress;
        int port = HTTP_INFO.bindPort;
        boolean encryption = HTTP_INFO.encryption.useEncryption;
        try {
            HTTP_INFO.bindAddress = "127.0.0.1";
            HTTP_INFO.bindPort = 0;
            HTTP_INFO.encryption.useEncryption = false;
            var server = new HttpServer();
            server.addRouter(TestRouter.class, "result=", 42);
            server.addRouter(ApiHandler.class);
            server.addRouter(AnnouncementsHandler.class);
            var app = server.getHandle();
            try (var client = HttpClient.newBuilder().proxy(ProxySelector.of(null)).build()) {
                server.start();
                var base = URI.create("http://127.0.0.1:" + app.port());
                var fixture = request(client, base.resolve("/fixture"));
                assertEquals(200, fixture.statusCode());
                assertEquals("result=42", fixture.body());
                var error = request(client, base.resolve("/error"));
                assertEquals(500, error.statusCode());
                assertFalse(error.body().contains("internal details"));

                var announcement =
                        request(
                                client,
                                base.resolve("/common/hk4e_global/announcement/api/getAnnList"));
                assertEquals(200, announcement.statusCode());
                assertFalse(announcement.body().contains("{{SYSTEM_TIME}}"));
                assertEquals(
                        0,
                        JsonParser.parseString(announcement.body())
                                .getAsJsonObject()
                                .get("retcode")
                                .getAsInt());

                var status = request(client, base.resolve("/api/status"));
                assertEquals(200, status.statusCode());
                var json = JsonParser.parseString(status.body()).getAsJsonObject();
                assertEquals(0, json.get("retcode").getAsInt());
                assertEquals(0, json.getAsJsonObject("game").get("players").getAsInt());
                assertTrue(json.getAsJsonObject("jvm").has("deadlock"));
            } finally {
                server.stop();
                server.stop();
            }
        } finally {
            HTTP_INFO.bindAddress = address;
            HTTP_INFO.bindPort = port;
            HTTP_INFO.encryption.useEncryption = encryption;
        }
    }

    private static HttpResponse<String> request(HttpClient client, URI uri) throws Exception {
        return client.send(
                HttpRequest.newBuilder(uri).timeout(Duration.ofSeconds(5)).build(),
                HttpResponse.BodyHandlers.ofString());
    }
}
