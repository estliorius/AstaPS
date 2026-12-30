package emu.grasscutter.plugin;

import static org.junit.jupiter.api.Assertions.*;

import emu.grasscutter.server.event.Event;
import emu.grasscutter.server.event.EventHandler;
import emu.grasscutter.server.event.HandlerPriority;
import emu.grasscutter.utils.JsonUtils;
import java.io.File;
import java.io.IOException;
import java.io.UncheckedIOException;
import java.net.URISyntaxException;
import java.nio.charset.StandardCharsets;
import java.nio.file.*;
import java.util.ArrayList;
import java.util.List;
import java.util.jar.JarEntry;
import java.util.jar.JarOutputStream;
import javax.tools.ToolProvider;
import org.junit.jupiter.api.Test;
import org.junit.jupiter.api.io.TempDir;
import org.slf4j.Logger;

class PluginManagerTest {
    @TempDir Path directory;

    @Test
    void pluginNamesMustBeSingleDirectoryNames() {
        var config = new PluginConfig();
        config.description = "fixture";
        config.mainClass = "sample.Plugin";
        config.api = PluginManager.API_VERSION;
        for (var invalid : List.of("", " ", ".", "..", "../other", "a/b", "a\\b", "C:other")) {
            config.name = invalid;
            assertFalse(config.validate());
        }
        config.name = "My Plugin-2.0";
        assertTrue(config.validate());
    }

    @Test
    void externalPluginUsesSharedLibraryAndReleasesBothLoadersOnShutdown() throws Exception {
        var classes = Files.createDirectory(directory.resolve("classes"));
        var source = directory.resolve("ExternalPlugin.java");
        Files.writeString(
                source,
                """
                package external;
                import emu.grasscutter.plugin.Plugin;
                import java.io.*;
                import java.nio.charset.StandardCharsets;

                public final class ExternalPlugin extends Plugin {
                    private String status;
                    public void onLoad() { status = getLogger().getName(); }
                    public void onEnable() { status = "enabled " + Helper.read(this); }
                    public void onDisable() { status = "disabled " + Helper.read(this); }
                    public String toString() { return status; }
                }

                final class Helper {
                    static String read(Plugin plugin) {
                        try (var stream = plugin.getResource("external/data.txt")) {
                            return new String(stream.readAllBytes(), StandardCharsets.UTF_8);
                        } catch (IOException e) {
                            throw new UncheckedIOException(e);
                        }
                    }
                }
                """);
        var compiler = ToolProvider.getSystemJavaCompiler();
        assertNotNull(compiler, "Plugin compatibility tests require a JDK");
        var classpath = location(Plugin.class) + File.pathSeparator + location(Logger.class);
        assertEquals(
                0,
                compiler.run(
                        null,
                        null,
                        null,
                        "--release",
                        "21",
                        "-proc:none",
                        "-classpath",
                        classpath,
                        "-d",
                        classes.toString(),
                        source.toString()));

        // Only the shared plugin loader can see the helper in this library-only JAR.
        try (var jar = new JarOutputStream(Files.newOutputStream(directory.resolve("lib.jar")))) {
            jar.putNextEntry(new JarEntry("external/Helper.class"));
            Files.copy(classes.resolve("external/Helper.class"), jar);
        }
        var path = directory.resolve("external.jar");
        try (var jar = new JarOutputStream(Files.newOutputStream(path))) {
            writeConfig(jar, "external", "external.ExternalPlugin");
            jar.putNextEntry(new JarEntry("external/ExternalPlugin.class"));
            Files.copy(classes.resolve("external/ExternalPlugin.class"), jar);
            jar.putNextEntry(new JarEntry("external/data.txt"));
            jar.write("payload".getBytes(StandardCharsets.UTF_8));
        }

        var manager = new PluginManager(directory);
        var plugin = manager.getPlugin("external");
        try {
            assertNotNull(plugin);
            assertNotSame(Plugin.class.getClassLoader(), plugin.getClass().getClassLoader());
            assertEquals("external", plugin.toString());
            manager.enablePlugins();
            assertEquals("enabled payload", plugin.toString());
        } finally {
            manager.disablePlugins();
        }

        assertEquals("disabled payload", plugin.toString());
        assertNull(plugin.getResource("external/data.txt"));
        var loader = plugin.getClass().getClassLoader();
        assertNull(loader.getResource("external/Helper.class"));
        assertNull(loader.getResource("external/ExternalPlugin.class"));

        try {
            manager.enablePlugins();
            var restarted = manager.getPlugin("external");
            assertNotNull(restarted);
            assertNotSame(loader, restarted.getClass().getClassLoader());
            assertEquals("enabled payload", restarted.toString());
        } finally {
            manager.disablePlugins();
        }
    }

    private static Path location(Class<?> type) throws URISyntaxException {
        return Path.of(type.getProtectionDomain().getCodeSource().getLocation().toURI());
    }

    @Test
    void dependenciesAndIsolatedResourcesSurviveUntilReverseShutdown() throws IOException {
        createPlugin("blocked", "missing");
        createPlugin("cycle", "cycle");
        createPlugin("top", "middle");
        createPlugin("middle", "base");
        createPlugin("base");

        var manager = new PluginManager(directory);
        var top = manager.getPlugin("top");
        try {
            assertNull(manager.getPlugin("blocked"));
            assertNull(manager.getPlugin("cycle"));
            assertNotNull(top);
            manager.enablePlugins();
        } finally {
            manager.disablePlugins();
        }
        manager.disablePlugins();

        assertEquals(
                List.of(
                        "load base",
                        "load middle",
                        "load top",
                        "enable base",
                        "enable middle",
                        "enable top",
                        "disable top",
                        "disable middle",
                        "disable base"),
                Files.readAllLines(directory.resolve("callbacks.txt")));
        assertNull(manager.getPlugin("top"));
        assertNull(top.getResource("plugin-test-data.txt"));
    }

    @Test
    void failedCallbacksAreCleanedUpOnceWithoutStoppingOtherPlugins() throws IOException {
        createPlugin("badLoad");
        createPlugin("blocked", "badLoad");
        createPlugin("badEnable");
        createPlugin("healthy");
        createPlugin("badDisable", "healthy");

        var manager = new PluginManager(directory);
        var failed = manager.getPlugin("badEnable");
        try {
            assertNull(manager.getPlugin("badLoad"));
            assertNull(manager.getPlugin("blocked"));
            assertNotNull(failed);
            manager.enablePlugins();
            assertNull(manager.getPlugin("badEnable"));
            assertNull(failed.getResource("plugin-test-data.txt"));
            assertNotNull(manager.getPlugin("healthy"));
        } finally {
            manager.disablePlugins();
        }

        var callbacks = Files.readAllLines(directory.resolve("callbacks.txt"));
        assertEquals(List.of("load badLoad", "disable badLoad"), forPlugin(callbacks, "badLoad"));
        for (var name : List.of("badEnable", "badDisable", "healthy")) {
            assertEquals(
                    List.of("load " + name, "enable " + name, "disable " + name),
                    forPlugin(callbacks, name));
        }
    }

    @Test
    void removalDuringDispatchAppliesToTheNextEventAndKeepsPriorityOrder() throws Exception {
        var manager = new PluginManager(directory);
        var owner = new RecordingPlugin();
        var other = new RecordingPlugin();
        var calls = new ArrayList<String>();
        manager.registerListener(listener(owner, HandlerPriority.NORMAL, () -> calls.add("one")));
        manager.registerListener(listener(other, HandlerPriority.NORMAL, () -> calls.add("two")));
        manager.registerListener(
                listener(
                        other,
                        HandlerPriority.HIGH,
                        () -> {
                            calls.add("first");
                            manager.removeListeners(owner);
                        }));

        manager.invokeEvent(new SampleEvent());
        manager.invokeEvent(new SampleEvent());
        manager.removeListeners(other);
        manager.invokeEvent(new SampleEvent());

        assertEquals(List.of("first", "one", "two", "first", "two"), calls);
    }

    private static final class SampleEvent extends Event {}

    private static EventHandler<SampleEvent> listener(
            Plugin owner, HandlerPriority priority, Runnable callback) throws Exception {
        var listener =
                new EventHandler<>(SampleEvent.class)
                        .priority(priority)
                        .listener(event -> callback.run());
        // Bind the owner without replacing the process-wide plugin manager in this test.
        var field = EventHandler.class.getDeclaredField("plugin");
        field.setAccessible(true);
        field.set(listener, owner);
        return listener;
    }

    private static List<String> forPlugin(List<String> callbacks, String name) {
        return callbacks.stream().filter(line -> line.endsWith(" " + name)).toList();
    }

    private static void writeConfig(
            JarOutputStream jar, String name, String mainClass, String... dependencies)
            throws IOException {
        var config = new PluginConfig();
        config.name = name;
        config.description = name;
        config.api = PluginManager.API_VERSION;
        config.mainClass = mainClass;
        config.loadAfter = dependencies;
        jar.putNextEntry(new JarEntry("plugin.json"));
        jar.write(JsonUtils.encode(config).getBytes(StandardCharsets.UTF_8));
    }

    private void createPlugin(String name, String... dependencies) throws IOException {
        var path = directory.resolve(name + ".jar");
        try (var jar = new JarOutputStream(Files.newOutputStream(path))) {
            writeConfig(jar, name, RecordingPlugin.class.getName(), dependencies);
            jar.putNextEntry(new JarEntry("plugin-test-data.txt"));
            jar.write(name.getBytes(StandardCharsets.UTF_8));
            // An unrelated class must not be linked during plugin discovery.
            jar.putNextEntry(new JarEntry("unused/Optional.class"));
        }
    }

    public static final class RecordingPlugin extends Plugin {
        private void record(String phase) {
            try (var resource = getResource("plugin-test-data.txt")) {
                var payload = new String(resource.readAllBytes(), StandardCharsets.UTF_8);
                Files.writeString(
                        getDataFolder().toPath().resolveSibling("callbacks.txt"),
                        phase + " " + payload + "\n",
                        StandardOpenOption.CREATE,
                        StandardOpenOption.APPEND);
            } catch (IOException e) {
                throw new UncheckedIOException(e);
            }
        }

        @Override
        public void onLoad() {
            record("load");
            if (getName().equals("badLoad")) throw new IllegalStateException("load");
        }

        @Override
        public void onEnable() {
            record("enable");
            if (getName().equals("badEnable")) throw new IllegalStateException("enable");
        }

        @Override
        public void onDisable() {
            record("disable");
            if (getName().equals("badDisable")) throw new NoSuchMethodError("disable");
        }
    }
}
