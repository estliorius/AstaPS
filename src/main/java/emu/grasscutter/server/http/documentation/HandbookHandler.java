package emu.grasscutter.server.http.documentation;

import static emu.grasscutter.config.Configuration.HANDBOOK;

import emu.grasscutter.Grasscutter;
import emu.grasscutter.auth.AuthenticationSystem.AuthenticationRequest;
import emu.grasscutter.server.http.Router;
import emu.grasscutter.utils.*;
import emu.grasscutter.utils.objects.*;
import emu.grasscutter.utils.objects.HandbookBody.Action;
import io.javalin.config.RoutesConfig;
import io.javalin.http.*;
import java.nio.charset.StandardCharsets;
import java.util.*;
import java.util.concurrent.TimeUnit;
import java.util.function.LongSupplier;

/** Handles requests for the new GM Handbook. */
public final class HandbookHandler implements Router {
    private String handbook;
    private final boolean serve;

    private final RequestWindow requests = new RequestWindow(System::nanoTime);

    /**
     * Constructor for the handbook router. Enables serving the handbook if the handbook file is
     * found.
     */
    public HandbookHandler() {
        // The handbook is optional - it is skipped by -PskipHandbook - so read it without
        // FileUtils' "Failed to read resource" warning, which fired on every single start
        this.handbook = HANDBOOK.enable ? readHandbook() : "";
        this.serve = !this.handbook.isEmpty();

        var server = HANDBOOK.server;
        if (this.serve && server.enforced) {
            this.handbook =
                    this.handbook
                            .replace("{{DETAILS_ADDRESS}}", server.address)
                            .replace("{{DETAILS_PORT}}", String.valueOf(server.port))
                            .replace("{{DETAILS_DISABLE}}", Boolean.toString(!server.canChange));
        }
    }

    /** One fixed window per handler. No timer thread or callback can outlive the HTTP server. */
    static final class RequestWindow {
        private final Map<String, Integer> counts = new HashMap<>();
        private final LongSupplier clock;
        private long start;

        RequestWindow(LongSupplier clock) {
            this.clock = clock;
            start = clock.getAsLong();
        }

        synchronized boolean allow(String address, int seconds, int limit) {
            if (seconds <= 0) return false;
            long interval = TimeUnit.SECONDS.toNanos(seconds);
            long elapsed = clock.getAsLong() - start;
            if (elapsed >= interval) {
                // Keep fixed boundaries even if no request arrived for several intervals.
                start += elapsed - elapsed % interval;
                counts.clear();
            }
            int next = counts.getOrDefault(address, 0) + 1;
            // Preserve the existing rejection threshold, including for concurrent requests.
            if (next >= limit) return false;
            counts.put(address, next);
            return true;
        }
    }

    private static String readHandbook() {
        try (var stream = FileUtils.readResourceAsStream("/html/handbook.html")) {
            return stream == null ? "" : new String(stream.readAllBytes(), StandardCharsets.UTF_8);
        } catch (Exception exception) {
            return "";
        }
    }

    @Override
    public void applyRoutes(RoutesConfig routes) {
        if (!this.serve) return;

        // The handbook content. (built from src/handbook)
        routes.get("/handbook", this::serveHandbook);
        // The handbook authentication page.
        routes.get("/handbook/authenticate", this::authenticate);
        routes.post("/handbook/authenticate", this::performAuthentication);

        // Handbook control routes.
        routes.post("/handbook/avatar", this::grantAvatar);
        routes.post("/handbook/item", this::giveItem);
        routes.post("/handbook/teleport", this::teleportTo);
        routes.post("/handbook/spawn", this::spawnEntity);
    }

    /**
     * @return True if the server can execute handbook commands.
     */
    private boolean controlSupported() {
        return HANDBOOK.enable && HANDBOOK.allowCommands;
    }

    /**
     * Checks the request against the normal request limits.
     *
     * @param ctx The Javalin request context.
     * @return True if the request is within the normal limits.
     */
    private boolean normalLimit(Context ctx) {
        var limits = HANDBOOK.limits;
        if (!limits.enabled) return true;

        // Check the request count.
        if (requests.allow(Utils.address(ctx), limits.interval, limits.maxRequests)) return true;
        ctx.status(429).result(JObject.c().add("timestamp", System.currentTimeMillis()).toString());
        return false;
    }

    /**
     * Serves the handbook if it is found.
     *
     * @route GET /handbook
     * @param ctx The Javalin request context.
     */
    private void serveHandbook(Context ctx) {
        if (!this.serve) {
            ctx.status(500).result("Handbook not found.");
        } else {
            ctx.contentType(ContentType.TEXT_HTML).result(this.handbook);
        }
    }

    /**
     * Serves the handbook authentication page.
     *
     * @route GET /handbook/authenticate
     * @param ctx The Javalin request context.
     */
    private void authenticate(Context ctx) {
        if (!this.serve) {
            ctx.status(500).result("Handbook not found.");
        } else {
            // Pass the request to the authenticator.
            Grasscutter.getAuthenticationSystem()
                    .getHandbookAuthenticator()
                    .presentPage(AuthenticationRequest.builder().context(ctx).build());
        }
    }

    /**
     * Performs authentication for the handbook.
     *
     * @route POST /handbook/authenticate
     * @param ctx The Javalin request context.
     */
    private void performAuthentication(Context ctx) {
        if (!this.serve) {
            ctx.status(500).result("Handbook not found.");
        } else {
            // Pass the request to the authenticator.
            var result =
                    Grasscutter.getAuthenticationSystem()
                            .getHandbookAuthenticator()
                            .authenticate(AuthenticationRequest.builder().context(ctx).build());
            if (result == null) {
                ctx.status(500).result("Authentication failed.");
            } else {
                ctx.status(result.getStatus())
                        .result(result.getBody())
                        .contentType(
                                result.isHtml() ? ContentType.TEXT_HTML : ContentType.TEXT_PLAIN);
            }
        }
    }

    /**
     * Grants the avatar to the user.
     *
     * @route POST /handbook/avatar
     * @param ctx The Javalin request context.
     */
    private void grantAvatar(Context ctx) {
        if (!this.controlSupported()) {
            ctx.status(500).result("Handbook control not supported.");
            return;
        }

        // Check for rate limiting.
        if (!this.normalLimit(ctx)) return;

        // Parse the request body into a class.
        var request = ctx.bodyAsClass(HandbookBody.GrantAvatar.class);
        // Get the response.
        var response = DispatchUtils.performHandbookAction(Action.GRANT_AVATAR, request);
        // Send the response.
        ctx.status(response.getStatus() > 100 ? response.getStatus() : 500).json(response);
    }

    /**
     * Gives an item to the user.
     *
     * @route POST /handbook/item
     * @param ctx The Javalin request context.
     */
    private void giveItem(Context ctx) {
        if (!this.controlSupported()) {
            ctx.status(500).result("Handbook control not supported.");
            return;
        }

        // Check for rate limiting.
        if (!this.normalLimit(ctx)) return;

        // Parse the request body into a class.
        var request = ctx.bodyAsClass(HandbookBody.GiveItem.class);
        // Get the response.
        var response = DispatchUtils.performHandbookAction(Action.GIVE_ITEM, request);
        // Send the response.
        ctx.status(response.getStatus() > 100 ? response.getStatus() : 500).json(response);
    }

    /**
     * Teleports the user to a location.
     *
     * @route POST /handbook/teleport
     * @param ctx The Javalin request context.
     */
    private void teleportTo(Context ctx) {
        if (!this.controlSupported()) {
            ctx.status(500).result("Handbook control not supported.");
            return;
        }

        // Check for rate limiting.
        if (!this.normalLimit(ctx)) return;

        // Parse the request body into a class.
        var request = ctx.bodyAsClass(HandbookBody.TeleportTo.class);
        // Get the response.
        var response = DispatchUtils.performHandbookAction(Action.TELEPORT_TO, request);
        // Send the response.
        ctx.status(response.getStatus() > 100 ? response.getStatus() : 500).json(response);
    }

    /**
     * Spawns an entity in the world.
     *
     * @route POST /handbook/spawn
     * @param ctx The Javalin request context.
     */
    private void spawnEntity(Context ctx) {
        if (!this.controlSupported()) {
            ctx.status(500).result("Handbook control not supported.");
            return;
        }

        // Check for rate limiting.
        if (!this.normalLimit(ctx)) return;

        // Parse the request body into a class.
        var request = ctx.bodyAsClass(HandbookBody.SpawnEntity.class);
        // Check the entity limit.
        var entityLimit =
                HANDBOOK.limits.enabled ? Math.max(HANDBOOK.limits.maxEntities, 0) : Long.MAX_VALUE;
        if (request.getAmount() > entityLimit) {
            ctx.status(400)
                    .result(
                            JObject.c()
                                    .add("timestamp", System.currentTimeMillis())
                                    .add("error", "Entity limit exceeded.")
                                    .toString());
            return;
        }

        // Get the response.
        var response = DispatchUtils.performHandbookAction(Action.SPAWN_ENTITY, request);
        // Send the response.
        ctx.status(response.getStatus() > 100 ? response.getStatus() : 500).json(response);
    }
}
