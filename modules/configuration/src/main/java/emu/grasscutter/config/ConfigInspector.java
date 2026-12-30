package emu.grasscutter.config;

import static emu.grasscutter.config.ConfigDocument.*;

import com.google.gson.*;

import emu.grasscutter.io.ResourceArchive;
import emu.grasscutter.runtime.StartupPlan;

import java.io.IOException;
import java.nio.file.*;
import java.util.*;

/** Reads local configuration and directory metadata. Never opens a listener or a database. */
public final class ConfigInspector {
    public enum Severity {
        WARNING,
        ERROR
    }

    /** Field and message must always be fixed strings. Configuration values can contain secrets. */
    public record Finding(Severity severity, String code, String field, String message) {}

    public record Report(
            boolean ok,
            StartupPlan.Mode mode,
            List<StartupPlan.Stage> stages,
            List<Finding> findings) {
        public Report {
            stages = List.copyOf(stages);
            findings = List.copyOf(findings);
        }
    }

    private final Path root;
    private final Set<Finding> findings = new LinkedHashSet<>();

    private ConfigInspector(Path root) {
        this.root = root;
    }

    /**
     * A plan can be previewed from defaults before a configuration exists. A deployment check
     * requires an explicit file so a mistyped path cannot give a false positive.
     */
    public static Report inspect(
            Path root, Path config, StartupPlan.Mode override, boolean doctor) {
        return new ConfigInspector(root).run(root.resolve(config), override, doctor);
    }

    private Report run(Path file, StartupPlan.Mode override, boolean doctor) {
        JsonObject document;
        if (Files.notExists(file, LinkOption.NOFOLLOW_LINKS)) {
            if (doctor) {
                error("CONFIG_MISSING", "config.json", "Provide an existing configuration file.");
                return report(null);
            }
            warn("USING_DEFAULTS", "config.json", "No file found. Previewing built-in defaults.");
            document = new JsonObject();
        } else {
            if (!Files.isRegularFile(file) || !Files.isReadable(file)) {
                error("CONFIG_UNREADABLE", "config.json", "Expected a readable regular file.");
                return report(null);
            }
            try {
                document = ConfigDocument.read(file);
            } catch (IOException | RuntimeException invalid) {
                error(
                        "CONFIG_INVALID",
                        "config.json",
                        "Check JSON syntax, duplicate fields and the integer version.");
                return report(null);
            }
            int version = document.get("version").getAsInt();
            if (version < CURRENT_VERSION) {
                warn(
                        "CONFIG_MIGRATION",
                        "version",
                        "Server startup will attempt a configuration upgrade.");
            } else if (version > CURRENT_VERSION) {
                error("CONFIG_NEWER", "version", "This configuration targets a newer server.");
            }
        }
        var server = section(document, "server", "server");
        StartupPlan.Mode configured;
        try {
            configured =
                    StartupPlan.Mode.valueOf(string(server, "runMode", "server.runMode", "HYBRID"));
        } catch (IllegalArgumentException invalid) {
            error("MODE_INVALID", "server.runMode", "Use HYBRID, DISPATCH_ONLY or GAME_ONLY.");
            return report(null);
        }
        var mode = override == null ? configured : override;
        var http = section(server, "http", "server.http");
        var plan =
                new StartupPlan(
                        mode,
                        flag(http, "startImmediately", "server.http.startImmediately", false));
        if (doctor) {
            var game = section(server, "game", "server.game");
            var dispatch = section(server, "dispatch", "server.dispatch");
            checkDatabases(section(document, "databaseInfo", "databaseInfo"), mode);
            checkWatchdog(section(game, "watchdog", "server.game.watchdog"));
            checkPools(section(server, "threadPools", "server.threadPools"));
            if (plan.hasHttp()) {
                checkHttp(http);
                checkRegions(dispatch, mode == StartupPlan.Mode.DISPATCH_ONLY);
            }
            if (plan.hasGame()) {
                port(game, "bindPort", "server.game.bindPort", DEFAULT_GAME_PORT);
                checkResources(section(document, "folderStructure", "folderStructure"));
            }
            if (mode == StartupPlan.Mode.DISPATCH_ONLY) checkDispatch(dispatch, http);
            if (mode == StartupPlan.Mode.GAME_ONLY) {
                var url =
                        string(
                                dispatch,
                                "dispatchUrl",
                                "server.dispatch.dispatchUrl",
                                "ws://127.0.0.1:1111");
                if (!hasAuthority(url, "ws://", "wss://")) {
                    error(
                            "DISPATCH_URL",
                            "server.dispatch.dispatchUrl",
                            "Provide a ws:// or wss:// URL with a host.");
                }
            }
        }
        return report(plan);
    }

    private Report report(StartupPlan plan) {
        boolean ok = findings.stream().noneMatch(issue -> issue.severity() == Severity.ERROR);
        return new Report(
                ok,
                plan == null ? null : plan.mode(),
                plan == null ? List.of() : plan.stages(),
                List.copyOf(findings));
    }

    private void checkDatabases(JsonObject options, StartupPlan.Mode mode) {
        for (var name : List.of("game", "server")) {
            if (name.equals("server") && mode == StartupPlan.Mode.HYBRID) continue;
            var field = "databaseInfo." + name;
            var db = section(options, name, field);
            var uri =
                    string(
                            db,
                            "connectionUri",
                            field + ".connectionUri",
                            "mongodb://localhost:27017");
            if (!hasAuthority(uri, "mongodb://", "mongodb+srv://")) {
                error("MONGO_URI", field + ".connectionUri", "Expected a MongoDB URI with a host.");
            }
            if (string(db, "collection", field + ".collection", "grasscutter").isBlank()) {
                error("MONGO_DATABASE", field + ".collection", "Provide a database name.");
            }
        }
    }

    // Check the shape only. Resolving an SRV record would defeat offline inspection.
    private static boolean hasAuthority(String uri, String plain, String secure) {
        if (!(uri.startsWith(plain) || uri.startsWith(secure))) return false;
        var authority = uri.substring(uri.indexOf("://") + 3).split("[/?#]", 2)[0];
        var host = authority.substring(authority.lastIndexOf('@') + 1);
        return !host.isBlank()
                && !host.startsWith(":")
                && host.codePoints().noneMatch(Character::isWhitespace);
    }

    private void checkHttp(JsonObject http) {
        port(http, "bindPort", "server.http.bindPort", DEFAULT_HTTP_PORT);
        var tls = section(http, "encryption", "server.http.encryption");
        if (flag(tls, "useEncryption", "server.http.encryption.useEncryption", false)) {
            var store =
                    string(tls, "keystore", "server.http.encryption.keystore", "./keystore.p12");
            try {
                var path = root.resolve(store);
                if (!Files.isRegularFile(path) || !Files.isReadable(path)) {
                    error(
                            "KEYSTORE_MISSING",
                            "server.http.encryption.keystore",
                            "TLS requires a readable keystore file.");
                }
            } catch (InvalidPathException invalid) {
                error("KEYSTORE_PATH", "server.http.encryption.keystore", "Invalid keystore path.");
            }
        }
        var console = section(http, "webConsole", "server.http.webConsole");
        if (flag(console, "enabled", "server.http.webConsole.enabled", false)
                && string(console, "password", "server.http.webConsole.password", "").isBlank()) {
            error(
                    "CONSOLE_PASSWORD",
                    "server.http.webConsole.password",
                    "The enabled console requires a nonempty password.");
        }
    }

    private void checkDispatch(JsonObject dispatch, JsonObject http) {
        int internal =
                port(dispatch, "bindPort", "server.dispatch.bindPort", DEFAULT_DISPATCH_PORT);
        int web = port(http, "bindPort", "server.http.bindPort", DEFAULT_HTTP_PORT);
        var bind = string(dispatch, "bindAddress", "server.dispatch.bindAddress", "0.0.0.0");
        var address = string(http, "bindAddress", "server.http.bindAddress", "0.0.0.0");
        if (internal == web
                && (bind.equalsIgnoreCase(address) || wildcard(bind) || wildcard(address))) {
            error(
                    "PORT_CONFLICT",
                    "server.dispatch.bindPort",
                    "HTTP and dispatch listeners overlap. Use distinct ports.");
        }
    }

    private void checkRegions(JsonObject dispatch, boolean required) {
        var regions = dispatch.get("regions");
        if (regions != null && !regions.isJsonArray()) {
            error("REGIONS_INVALID", "server.dispatch.regions", "Expected a list of regions.");
            return;
        }
        if (regions == null || regions.getAsJsonArray().isEmpty()) {
            if (!required) return;
            error(
                    "REGIONS_REQUIRED",
                    "server.dispatch.regions",
                    "Dispatch-only mode requires at least one region.");
            return;
        }
        var names = new HashSet<String>();
        for (var item : regions.getAsJsonArray()) {
            if (!item.isJsonObject()) {
                error(
                        "REGION_INVALID",
                        "server.dispatch.regions",
                        "Each region must be an object.");
                continue;
            }
            var region = item.getAsJsonObject();
            var name = string(region, "Name", "server.dispatch.regions[].Name", "");
            if (name.isBlank() || !names.add(name)) {
                error(
                        "REGION_NAME",
                        "server.dispatch.regions[].Name",
                        "Region names must be nonempty and unique.");
            }
            if (string(region, "Ip", "server.dispatch.regions[].Ip", "").isBlank()) {
                error("REGION_HOST", "server.dispatch.regions[].Ip", "Provide the game host.");
            }
            port(region, "Port", "server.dispatch.regions[].Port", 0);
        }
    }

    private static boolean wildcard(String address) {
        return address.isEmpty() || address.equals("0.0.0.0") || address.equals("::");
    }

    private void checkWatchdog(JsonObject options) {
        var path = "server.game.watchdog.";
        if (flag(options, "enableDatabaseMonitor", path + "enableDatabaseMonitor", true)
                && integer(
                                options,
                                "databaseCheckIntervalSeconds",
                                path + "databaseCheckIntervalSeconds",
                                10)
                        <= 0) {
            warn(
                    "WATCHDOG_INTERVAL",
                    path + "databaseCheckIntervalSeconds",
                    "Use a positive number of seconds.");
        }
        if (flag(options, "enableAutoRestart", path + "enableAutoRestart", false)) {
            if (integer(options, "autoRestartIntervalHours", path + "autoRestartIntervalHours", 24)
                    <= 0) {
                warn(
                        "RESTART_INTERVAL",
                        path + "autoRestartIntervalHours",
                        "Use a positive number of hours.");
            }
            warn(
                    "RESTART_SUPERVISOR",
                    path + "enableAutoRestart",
                    "A process supervisor must restart the server after exit.");
        }
    }

    private void checkPools(JsonObject pools) {
        if (!flag(pools, "enabled", "server.threadPools.enabled", true)) return;
        String field = "server.threadPools.pools";
        var values = section(pools, "pools", field);
        for (var entry : values.entrySet()) {
            // Do not print arbitrary map keys taken from untrusted files.
            var settings = section(values, entry.getKey(), field);
            int core = integer(settings, "coreThreads", field + ".*.coreThreads", -1);
            int max = integer(settings, "maxThreads", field + ".*.maxThreads", -1);
            integer(settings, "queueCapacity", field + ".*.queueCapacity", -1);
            if (core == 0 || max == 0 || (max > 0 && core > max)) {
                warn(
                        "POOL_SIZE",
                        field,
                        "Check core and maximum thread counts. Use -1 to inherit a default.");
            }
        }
    }

    private void checkResources(JsonObject folders) {
        var configured =
                string(folders, "resources", "folderStructure.resources", DEFAULT_RESOURCES);
        try (var source = ResourceArchive.open(root.resolve(configured))) {
            for (var name : List.of("BinOutput", "ExcelBinOutput", "Server", "ScriptSceneData")) {
                var path = source.root().resolve(name);
                if (Files.isDirectory(path) && Files.isReadable(path)) continue;
                if (name.equals("BinOutput") || name.equals("ExcelBinOutput")) {
                    error(
                            "RESOURCES_REQUIRED",
                            "folderStructure.resources",
                            "Missing or unreadable directory " + name + ".");
                } else {
                    warn(
                            "RESOURCES_OPTIONAL",
                            "folderStructure.resources",
                            "Optional directory unavailable " + name + ".");
                }
            }
        } catch (IOException | RuntimeException invalid) {
            error(
                    "RESOURCES_INVALID",
                    "folderStructure.resources",
                    "Check the directory or ZIP archive and its layout.");
        }
    }

    private JsonObject section(JsonObject parent, String key, String field) {
        var value = parent.get(key);
        if (value != null && value.isJsonObject()) return value.getAsJsonObject();
        if (value != null) error("EXPECTED_OBJECT", field, "Expected a JSON object.");
        return new JsonObject();
    }

    private String string(JsonObject parent, String key, String field, String fallback) {
        var value = parent.get(key);
        if (value == null) return fallback;
        if (value.isJsonPrimitive() && value.getAsJsonPrimitive().isString())
            return value.getAsString();
        error("EXPECTED_STRING", field, "Expected a string.");
        return fallback;
    }

    private boolean flag(JsonObject parent, String key, String field, boolean fallback) {
        var value = parent.get(key);
        if (value == null) return fallback;
        if (value.isJsonPrimitive() && value.getAsJsonPrimitive().isBoolean())
            return value.getAsBoolean();
        error("EXPECTED_BOOLEAN", field, "Expected true or false.");
        return fallback;
    }

    private int integer(JsonObject parent, String key, String field, int fallback) {
        var value = parent.get(key);
        if (value == null) return fallback;
        if (value.isJsonPrimitive()) {
            try {
                return value.getAsBigDecimal().intValueExact();
            } catch (ArithmeticException | NumberFormatException invalid) {
                // Do not echo a potentially sensitive token.
            }
        }
        error("EXPECTED_INTEGER", field, "Expected a 32-bit integer.");
        return fallback;
    }

    private int port(JsonObject parent, String key, String field, int fallback) {
        int port = integer(parent, key, field, fallback);
        if (port < 1 || port > 65535) error("PORT_RANGE", field, "Use a port between 1 and 65535.");
        return port;
    }

    private void error(String code, String field, String message) {
        findings.add(new Finding(Severity.ERROR, code, field, message));
    }

    private void warn(String code, String field, String message) {
        findings.add(new Finding(Severity.WARNING, code, field, message));
    }
}
