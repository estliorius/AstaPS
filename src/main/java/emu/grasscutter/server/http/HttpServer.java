package emu.grasscutter.server.http;

import static emu.grasscutter.config.Configuration.*;
import static emu.grasscutter.utils.lang.Language.translate;

import emu.grasscutter.Grasscutter;
import emu.grasscutter.Grasscutter.ServerDebugMode;
import emu.grasscutter.server.http.dispatch.*;
import emu.grasscutter.server.http.documentation.*;
import emu.grasscutter.server.http.handlers.*;
import emu.grasscutter.utils.FileUtils;
import io.javalin.Javalin;
import io.javalin.config.RoutesConfig;
import io.javalin.http.ContentType;
import io.javalin.json.JavalinGson;
import java.io.*;
import java.util.Arrays;
import org.eclipse.jetty.server.Server;
import org.eclipse.jetty.server.ServerConnector;
import org.eclipse.jetty.util.ssl.SslContextFactory;

public final class HttpServer {
    private final Javalin javalin;
    private boolean startAttempted;

    public HttpServer() {

        if (Grasscutter.getRunMode() == Grasscutter.ServerRunMode.GAME_ONLY) {
            this.javalin = null;
            return;
        }

        this.javalin =
                Javalin.create(config -> {

                    // Javalin 7 owns the Jetty server; the listening socket (including TLS) is
                    // supplied as a connector so the same bind/keystore logic still applies.
                    config.jetty.addConnector((server, httpConfiguration) -> {
                        var connector = createConnector(server);
                        connector.setPort(HTTP_INFO.bindPort);
                        connector.setHost(HTTP_INFO.bindAddress);
                        return connector;
                    });

                    if (HTTP_ENCRYPTION.useEncryption) config.bundledPlugins.enableSslRedirects();

                    if (HTTP_POLICIES.cors.enabled) {
                        var allowedOrigins = HTTP_POLICIES.cors.allowedOrigins;
                        config.bundledPlugins.enableCors(cors ->
                                cors.addRule(corsRule -> {
                                    if (allowedOrigins.length > 0) {
                                        if (Arrays.asList(allowedOrigins).contains("*"))
                                            corsRule.anyHost();
                                        else
                                            for (var origin : allowedOrigins)
                                                corsRule.allowHost(origin);
                                    } else corsRule.anyHost();
                                }));
                    }

                    if (DISPATCH_INFO.logRequests == ServerDebugMode.ALL)
                        config.bundledPlugins.enableDevLogging();

                    config.routes.exception(
                            Exception.class,
                            (exception, ctx) -> {
                                ctx.status(500).result("Internal server error.");
                                Grasscutter.getLogger().debug("HTTP request failed", exception);
                            });

                    config.jsonMapper(new JavalinGson());
                });
    }

    private static ServerConnector createConnector(Server server) {
        if (!HTTP_ENCRYPTION.useEncryption) return new ServerConnector(server);

        var sslContextFactory = new SslContextFactory.Server();
        var keystoreFile = new File(HTTP_ENCRYPTION.keystore);

        if (!keystoreFile.exists()) {
            HTTP_ENCRYPTION.useEncryption = false;
            HTTP_ENCRYPTION.useInRouting = false;

            Grasscutter.getLogger().warn(translate("messages.dispatch.keystore.no_keystore_error"));
            return new ServerConnector(server);
        }

        try {
            sslContextFactory.setKeyStorePath(keystoreFile.getPath());
            sslContextFactory.setKeyStorePassword(HTTP_ENCRYPTION.keystorePassword);
        } catch (Exception ignored) {
            Grasscutter.getLogger().warn(translate("messages.dispatch.keystore.password_error"));

            try {
                sslContextFactory.setKeyStorePath(keystoreFile.getPath());
                sslContextFactory.setKeyStorePassword("123456");
                sslContextFactory.setSniRequired(false);

                Grasscutter.getLogger()
                        .warn(translate("messages.dispatch.keystore.default_password"));
            } catch (Exception exception) {
                Grasscutter.getLogger()
                        .warn(translate("messages.dispatch.keystore.general_error"), exception);
            }
        }

        return new ServerConnector(server, sslContextFactory);
    }

    public Javalin getHandle() {
        return this.javalin;
    }

    @SuppressWarnings("UnusedReturnValue")
    public HttpServer addRouter(Class<? extends Router> router, Object... args) {

        try {
            var types = Arrays.stream(args).map(Object::getClass).toArray(Class<?>[]::new);
            var constructor = router.getDeclaredConstructor(types);
            var routerInstance = constructor.newInstance(args);
            // Javalin 7 keeps the router live, so plugins may still register routes here
            // even when they are enabled after the server has started.
            install(routerInstance);
        } catch (Exception exception) {
            Grasscutter.getLogger().warn(translate("messages.dispatch.router_error"), exception);
        }
        return this;
    }

    /** Installation failures in required routes must abort startup before we signal readiness. */
    public void installBuiltIns() {
        // Add HTTP routes after loading plugins.
        install(new HttpServer.UnhandledRequestRouter());
        install(new HttpServer.DefaultRequestRouter());
        install(new RegionHandler());
        install(new LogHandler());
        install(new GenericHandler());
        install(new AnnouncementsHandler());
        install(new AuthenticationHandler());
        install(new GachaHandler());
        install(new DocumentationServerHandler());
        install(new HandbookHandler());
        install(new emu.grasscutter.server.http.api.ApiHandler());
        install(new emu.grasscutter.server.http.console.WebConsoleHandler());
    }

    private void install(Router router) {
        router.applyRoutes(this.javalin.unsafe.routes);
    }

    public synchronized void start() throws UnsupportedEncodingException {
        startAttempted = true;

        if (HTTP_INFO.bindAddress.isEmpty()) {
            this.javalin.start(HTTP_INFO.bindPort);
        } else {
            this.javalin.start(HTTP_INFO.bindAddress, HTTP_INFO.bindPort);
        }

        Grasscutter.getLogger()
                .info(
                        translate(
                                "messages.dispatch.address_bind",
                                HTTP_INFO.accessAddress,
                                this.javalin.port()));
    }

    /** Stop accepting requests before plugins and their database connections are closed. */
    public synchronized void stop() {
        if (startAttempted && javalin != null) {
            javalin.stop();
            startAttempted = false;
        }
    }

    public static class DefaultRequestRouter implements Router {
        @Override
        public void applyRoutes(RoutesConfig routes) {
            routes.get(
                    "/",
                    ctx -> {
                        File file = new File(HTTP_STATIC_FILES.indexFile);
                        if (!file.exists()) {
                            ctx.contentType(ContentType.TEXT_HTML);
                            ctx.result(
                                    """
                                    <!DOCTYPE html>
                                    <html>
                                        <head>
                                            <meta charset="utf8">
                                        </head>
                                        <body>%s</body>
                                    </html>
                                    """
                                            .formatted(translate("messages.status.welcome")));
                        } else {
                            var filePath = file.getPath();
                            ContentType fromExtension =
                                    ContentType.contentTypeByExtension(
                                            filePath.substring(filePath.lastIndexOf(".") + 1));
                            ctx.contentType(
                                    fromExtension != null ? fromExtension : ContentType.TEXT_HTML);
                            ctx.result(FileUtils.read(filePath));
                        }
                    });
        }
    }

    public static class UnhandledRequestRouter implements Router {
        @Override
        public void applyRoutes(RoutesConfig routes) {
            routes.error(
                    404,
                    ctx -> {
                        if (ctx.method() == io.javalin.http.HandlerType.POST
                                || ctx.method() == io.javalin.http.HandlerType.PUT
                                || ctx.method() == io.javalin.http.HandlerType.PATCH) {
                            emu.grasscutter.server.http.handlers.LogHandler.drainRequestBody(ctx);
                        }
                        ctx.status(200);
                        ctx.contentType(ContentType.APPLICATION_JSON);
                        ctx.result("{\"code\":0,\"retcode\":0,\"message\":\"OK\",\"data\":{}}");
                    });
        }
    }
}
