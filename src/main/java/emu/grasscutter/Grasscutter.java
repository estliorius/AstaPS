package emu.grasscutter;

import static emu.grasscutter.config.Configuration.SERVER;

import ch.qos.logback.classic.*;
import emu.grasscutter.auth.*;
import emu.grasscutter.command.*;
import emu.grasscutter.config.ConfigContainer;
import emu.grasscutter.config.ConfigFile;
import emu.grasscutter.plugin.PluginManager;
import emu.grasscutter.runtime.ServerLifecycle;
import emu.grasscutter.runtime.StartupPlan;
import emu.grasscutter.server.dispatch.DispatchServer;
import emu.grasscutter.server.game.GameServer;
import emu.grasscutter.server.http.HttpServer;
import emu.grasscutter.utils.*;
import emu.grasscutter.utils.lang.Language;
import io.netty.util.concurrent.FastThreadLocalThread;
import java.io.*;
import java.nio.file.Files;
import java.nio.file.LinkOption;
import java.util.Calendar;
import java.util.concurrent.*;
import javax.annotation.Nullable;
import lombok.*;
import org.jline.reader.LineReader;
import org.reflections.Reflections;
import org.reflections.util.ConfigurationBuilder;
import org.reflections.util.FilterBuilder;
import org.slf4j.LoggerFactory;

public final class Grasscutter {
    public static final File configFile = new File("./config.json");
    // The generated protocol classes are thousands of classes nothing looks up by reflection, so
    // they are left out of the startup scan.
    public static final Reflections reflector =
            new Reflections(
                    new ConfigurationBuilder()
                            .forPackage("emu.grasscutter")
                            .filterInputsBy(
                                    new FilterBuilder()
                                            .includePackage("emu.grasscutter")
                                            .excludePackage("emu.grasscutter.net.proto")));

    @Getter
    private static final Logger logger = (Logger) LoggerFactory.getLogger(Grasscutter.class);

    @Getter public static ConfigContainer config;

    @Getter @Setter private static Language language;
    @Getter @Setter private static String preferredLanguage;

    @Getter private static int currentDayOfWeek;
    @Setter private static ServerRunMode runModeOverride = null; // Config override for run mode
    @Setter private static boolean noConsole = false;

    @Getter @Setter(AccessLevel.PACKAGE) private static HttpServer httpServer;
    @Getter @Setter(AccessLevel.PACKAGE) private static GameServer gameServer;
    @Getter private static DispatchServer dispatchServer;
    @Getter @Setter(AccessLevel.PACKAGE) private static PluginManager pluginManager;
    @Getter @Setter(AccessLevel.PACKAGE) private static CommandMap commandMap;

    @Getter @Setter private static AuthenticationSystem authenticationSystem;
    @Getter @Setter private static PermissionHandler permissionHandler;

    private static final ServerConsole console = new ServerConsole(logger);

    @Getter
    private static final ExecutorService threadPool =
            new ThreadPoolExecutor(
                    6,
                    6,
                    60,
                    TimeUnit.SECONDS,
                    new LinkedBlockingDeque<>(),
                    FastThreadLocalThread::new,
                    new ThreadPoolExecutor.AbortPolicy());

    static {
        // Declare logback configuration.
        System.setProperty("logback.configurationFile", "src/main/resources/logback.xml");

        // Disable the MongoDB logger.
        var mongoLogger = (Logger) LoggerFactory.getLogger("org.mongodb.driver");
        mongoLogger.setLevel(Level.OFF);

        // Load server configuration.
        Grasscutter.loadConfig();

        Grasscutter.getLogger().info("Loading Grasscutter...");

        // Load translation files.
        Grasscutter.loadLanguage();
    }

    private static final ServerLifecycle lifecycle = new ServerLifecycle();
    private static final RuntimeMonitor monitor = new RuntimeMonitor(logger);

    public static ServerLifecycle.Snapshot getLifecycleSnapshot() {
        return lifecycle.snapshot();
    }

    public static ServerLifecycle.Phase getLifecyclePhase() {
        return getLifecycleSnapshot().phase();
    }

    public static void main(String[] args) throws Exception {
        // Resolve command-line mode before deciding which resource directories are required.
        StartupArguments.selectRunMode(args);
        Utils.startupCheck();
        Crypto.loadKeys();
        if (StartupArguments.parse(args)) return;

        var plan = new StartupPlan(
                StartupPlan.Mode.valueOf(getRunMode().name()), config.server.http.startImmediately);
        new ServerApplication(lifecycle, plan, monitor).run();
    }

    /** Start the HTTP and, in dispatch-only mode, internal WebSocket listeners. */
    public static void startDispatch() throws Exception {
        httpServer.start();
        if (getRunMode() == ServerRunMode.DISPATCH_ONLY) {
            var settings = config.server.dispatch;
            dispatchServer = new DispatchServer(settings.bindAddress, settings.bindPort);
            dispatchServer.startAndAwait();
        }
    }

    /*
     * Methods for the language system component.
     */

    public static void loadLanguage() {
        var locale = config.language.language;
        language = Language.getLanguage(Utils.getLanguageCode(locale));
    }

    /*
     * Methods for the configuration system component.
     */

    static ConfigContainer createDefaultConfig(String mongoHost) {
        return ConfigFile.defaults(mongoHost);
    }

    /** Attempts to load the configuration from a file. */
    public static void loadConfig() {
        // Check if config.json exists. If not, we generate a new config.
        if (Files.notExists(configFile.toPath(), LinkOption.NOFOLLOW_LINKS)) {
            getLogger()
                    .info("config.json could not be found. Generating a default configuration ...");
            var defaults = createDefaultConfig(System.getenv("ASTAPS_DEFAULT_MONGO_HOST"));
            try {
                ConfigFile.create(configFile.toPath(), defaults);
                config = defaults;
                return;
            } catch (java.nio.file.FileAlreadyExistsException concurrentCreator) {
                // Another process installed a complete file. Use its settings and keys.
            } catch (IOException | RuntimeException failure) {
                throw new IllegalStateException("Cannot create config.json");
            }
        }

        // If the file already exists, we attempt to load it.
        try {
            config = ConfigFile.load(configFile.toPath());
        } catch (Exception exception) {
            getLogger()
                    .error(
                            "Cannot load config.json ({}). Check file access and JSON syntax.",
                            exception.getClass().getSimpleName());
            throw new IllegalStateException("Cannot load config.json");
        }
    }

    /**
     * Saves the provided server configuration.
     *
     * @param config The configuration to save, or null for a new one.
     */
    public static void saveConfig(@Nullable ConfigContainer config) {
        if (config == null) config = new ConfigContainer();

        try {
            ConfigFile.save(configFile.toPath(), config);
        } catch (IOException | RuntimeException e) {
            logger.error("Unable to save config.json ({}).", e.getClass().getSimpleName());
        }
    }

    /*
     * Getters for the various server components.
     */

    public static Language getLanguage(String langCode) {
        return Language.getLanguage(langCode);
    }

    public static ServerRunMode getRunMode() {
        return Grasscutter.runModeOverride != null ? Grasscutter.runModeOverride : SERVER.runMode;
    }

    public static LineReader getConsole() {
        return console.reader();
    }

    static boolean consoleEnabled() {
        return !noConsole && config.server.game.enableConsole;
    }

    static void closeConsole() throws IOException {
        console.close();
    }

    /*
     * Utility methods.
     */

    public static void updateDayOfWeek() {
        Calendar calendar = Calendar.getInstance();
        Grasscutter.currentDayOfWeek = calendar.get(Calendar.DAY_OF_WEEK);
        logger.debug("Set day of week to " + currentDayOfWeek);
    }

    public static void startConsole() {
        console.run(commandMap, Grasscutter::consoleEnabled, () -> Runtime.getRuntime().exit(0));
    }

    /*
     * Enums for the configuration.
     */

    public enum ServerRunMode {
        HYBRID,
        DISPATCH_ONLY,
        GAME_ONLY
    }

    public enum ServerDebugMode {
        ALL,
        MISSING,
        WHITELIST,
        BLACKLIST,
        NONE
    }

    /** Compatibility entry point for callers requesting an immediate sample. */
    public static void logRuntimeStatus() {
        monitor.logRuntimeStatus();
    }
}
