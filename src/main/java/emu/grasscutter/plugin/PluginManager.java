package emu.grasscutter.plugin;

import static emu.grasscutter.utils.lang.Language.translate;

import emu.grasscutter.Grasscutter;
import emu.grasscutter.server.event.*;
import emu.grasscutter.utils.*;
import java.io.*;
import java.net.*;
import java.nio.charset.StandardCharsets;
import java.nio.file.Path;
import java.util.*;
import java.util.concurrent.ConcurrentHashMap;
import java.util.jar.JarFile;
import javax.annotation.Nullable;

/** Manages the server's plugins and the event system. */
public final class PluginManager {
    /*
     * This should only be changed when a breaking change is made to the plugin API.
     * A 'breaking change' is something which changes the existing logic of the API.
     */
    @SuppressWarnings("FieldCanBeLocal")
    public static int API_VERSION = 2;

    /* All loaded plugins. */
    private final Map<String, Plugin> plugins = new LinkedHashMap<>();
    // Dispatch reads one immutable snapshot. Registration changes only its own event type.
    private final Map<Class<? extends Event>, List<EventHandler<? extends Event>>> handlers =
            new ConcurrentHashMap<>();

    private final Path pluginsDir;
    private URLClassLoader classLoader;
    private boolean shutDown;

    public PluginManager() {
        this(FileUtils.getPluginPath(""));
    }

    PluginManager(Path pluginsDir) {
        this.pluginsDir = pluginsDir;
        this.loadPlugins();
    }

    private void loadPlugins() {
        var directory = pluginsDir.toFile();
        if (!directory.exists() && !directory.mkdirs()) {
            Grasscutter.getLogger()
                    .error(translate("plugin.directory_failed", directory.getAbsolutePath()));
            return;
        }

        File[] files =
                directory.listFiles(file -> file.isFile() && file.getName().endsWith(".jar"));
        if (files == null || files.length == 0) return;
        // Filesystem enumeration order varies across hosts. Resolve peers and duplicate
        // names consistently before applying the explicit loadAfter constraints.
        Arrays.sort(files, Comparator.comparing(File::getName));

        // Keep library JARs on the shared class path, even when they have no plugin.json.
        var urls = new ArrayList<URL>(files.length);
        var pending = new LinkedHashMap<URL, PluginConfig>();
        for (var file : files) {
            try (var jar = new JarFile(file)) {
                URL url = file.toURI().toURL();
                urls.add(url);
                var entry = jar.getJarEntry("plugin.json");
                if (entry == null) {
                    Grasscutter.getLogger()
                            .warn(translate("plugin.missing_config", file.getName()));
                    continue;
                }

                PluginConfig config;
                try (var reader =
                        new InputStreamReader(jar.getInputStream(entry), StandardCharsets.UTF_8)) {
                    config = JsonUtils.loadToClass(reader, PluginConfig.class);
                }
                if (config == null) {
                    Grasscutter.getLogger()
                            .warn(translate("plugin.invalid_config", file.getName()));
                } else if (config.api == null) {
                    Grasscutter.getLogger()
                            .warn(translate("plugin.invalid_api.not_present", file.getName()));
                } else if (config.api != API_VERSION) {
                    Grasscutter.getLogger()
                            .warn(translate(
                                    "plugin.invalid_api.lower",
                                    file.getName(),
                                    config.api,
                                    API_VERSION));
                } else if (!config.validate()) {
                    Grasscutter.getLogger()
                            .warn(translate("plugin.invalid_config", file.getName()));
                } else {
                    pending.put(url, config);
                }
            } catch (Exception exception) {
                Grasscutter.getLogger()
                        .error(
                                translate("plugin.failed_to_load_plugin", file.getName()),
                                exception);
            }
        }

        if (pending.isEmpty()) return;
        classLoader = new URLClassLoader(urls.toArray(URL[]::new), Plugin.class.getClassLoader());

        // Preserve the initial pass for plugins without dependencies. On later passes, a
        // missing or cyclic dependency must not block unrelated plugins behind it.
        boolean firstPass = true;
        while (!pending.isEmpty()) {
            int previousSize = pending.size();
            var iterator = pending.entrySet().iterator();
            while (iterator.hasNext()) {
                var entry = iterator.next();
                var config = entry.getValue();
                if (config.loadAfter != null && config.loadAfter.length > 0) {
                    if (firstPass || !plugins.keySet().containsAll(Arrays.asList(config.loadAfter))) {
                        continue;
                    }
                }

                iterator.remove();
                loadPlugin(entry.getKey(), config);
            }
            firstPass = false;
            if (pending.size() == previousSize) {
                Grasscutter.getLogger().error(translate("plugin.failed_to_load_dependencies"));
                break;
            }
        }
        if (plugins.isEmpty()) closeClassLoader();
    }

    private void loadPlugin(URL jar, PluginConfig config) {
        if (plugins.containsKey(config.name)) {
            Grasscutter.getLogger().warn("Duplicate plugin name {}", config.name);
            return;
        }

        // Resolve only the entry point. Optional classes may require dependencies absent here.
        Plugin plugin;
        try {
            plugin =
                    classLoader
                            .loadClass(config.mainClass)
                            .asSubclass(Plugin.class)
                            .getDeclaredConstructor()
                            .newInstance();
        } catch (ClassNotFoundException | ClassCastException exception) {
            Grasscutter.getLogger().warn(translate("plugin.invalid_main_class", config.name));
            return;
        } catch (Exception | LinkageError exception) {
            Grasscutter.getLogger()
                    .error(translate("plugin.failed_to_load_plugin", config.name), exception);
            return;
        }

        Grasscutter.getLogger().info(translate("plugin.loading_plugin", config.name));
        try {
            plugin.initializePlugin(
                    PluginIdentifier.fromPluginConfig(config),
                    jar,
                    pluginsDir.resolve(config.name).toFile());
            this.plugins.put(config.name, plugin);
            plugin.onLoad();
        } catch (Throwable exception) {
            Grasscutter.getLogger()
                    .error(translate("plugin.failed_to_load_plugin", config.name), exception);
            if (this.plugins.remove(config.name) != null) this.disablePlugin(plugin);
            plugin.closeResources();
        }
    }

    /** Enables all registered plugins. */
    public void enablePlugins() {
        // A bulk shutdown released both loaders. Rebuild them only on an explicit restart.
        if (shutDown) {
            shutDown = false;
            loadPlugins();
        }

        var iterator = this.plugins.entrySet().iterator();
        while (iterator.hasNext()) {
            var entry = iterator.next();
            var name = entry.getKey();
            var plugin = entry.getValue();
            Grasscutter.getLogger().info(translate("plugin.enabling_plugin", name));
            try {
                plugin.onEnable();
                continue;
            } catch (NoSuchMethodError ignored) {
                Grasscutter.getLogger().error(translate("plugin.invalid_api.outdated", name));
            } catch (Throwable exception) {
                Grasscutter.getLogger().error(translate("plugin.enabling_failed", name), exception);
            }

            iterator.remove();
            this.disablePlugin(plugin);
            plugin.closeResources();
        }
        if (plugins.isEmpty()) closeClassLoader();
    }

    /** Shuts down plugins in reverse load order, keeping dependencies available to their users. */
    public void disablePlugins() {
        for (var plugin : new ArrayList<>(plugins.values()).reversed()) {
            Grasscutter.getLogger().info(translate("plugin.disabling_plugin", plugin.getName()));
            this.disablePlugin(plugin);
            plugin.closeResources();
        }
        this.plugins.clear();
        this.handlers.clear();
        closeClassLoader();
        shutDown = true;
    }

    private void closeClassLoader() {
        if (classLoader == null) return;
        try {
            classLoader.close();
        } catch (IOException e) {
            Grasscutter.getLogger().warn("Failed to close plugin class loader", e);
        }
        classLoader = null;
    }

    /**
     * Registers a plugin's event listener.
     *
     * @param listener The event listener.
     */
    public void registerListener(EventHandler<? extends Event> listener) {
        handlers.compute(listener.handles(), (event, current) -> {
            var updated = new ArrayList<EventHandler<? extends Event>>();
            if (current != null) updated.addAll(current);
            updated.add(listener);
            // Stable sorting preserves registration order for listeners with equal priority.
            updated.sort(Comparator.comparingInt(handler -> handler.getPriority().ordinal()));
            return List.copyOf(updated);
        });
    }

    /** Removes this plugin's listeners without invalidating in-progress event dispatch. */
    public void removeListeners(Plugin plugin) {
        for (var type : handlers.keySet()) {
            handlers.computeIfPresent(type, (event, current) -> {
                if (current.stream().noneMatch(handler -> handler.registrar() == plugin)) {
                    return current;
                }
                var remaining =
                        current.stream().filter(handler -> handler.registrar() != plugin).toList();
                // Release the event class too, since it can belong to the unloaded plugin.
                return remaining.isEmpty() ? null : remaining;
            });
        }
    }

    /**
     * Invoke the provided event on all registered event listeners.
     *
     * @param event The event to invoke.
     */
    public void invokeEvent(Event event) {
        var handlers = this.handlers.get(event.getClass());
        if (handlers == null) return;

        handlers.forEach(handler -> this.invokeHandler(event, handler));
    }

    /**
     * Gets a plugin's instance by its name.
     *
     * @param name The name of the plugin.
     * @return Either null, or the plugin's instance.
     */
    @Nullable public Plugin getPlugin(String name) {
        return this.plugins.get(name);
    }

    /**
     * Enables a plugin.
     *
     * @param plugin The plugin to enable.
     */
    public void enablePlugin(Plugin plugin) {
        try {
            // Call the plugin's onEnable method.
            plugin.onEnable();
        } catch (Exception exception) {
            Grasscutter.getLogger()
                    .error(translate("plugin.enabling_failed", plugin.getName()), exception);
        }
    }

    /**
     * Disables a plugin.
     *
     * @param plugin The plugin to disable.
     */
    public void disablePlugin(Plugin plugin) {
        try {
            // Call the plugin's onDisable method.
            plugin.onDisable();
        } catch (Throwable exception) {
            Grasscutter.getLogger()
                    .error(translate("plugin.disabling_failed", plugin.getName()), exception);
        }

        // Un-register all listeners.
        this.removeListeners(plugin);
    }

    /**
     * Performs logic checks then invokes the provided event handler.
     *
     * @param event The event passed through to the handler.
     * @param handler The handler to invoke.
     */
    @SuppressWarnings("unchecked")
    private <T extends Event> void invokeHandler(Event event, EventHandler<T> handler) {
        if (!event.isCanceled() || (event.isCanceled() && handler.ignoresCanceled()))
            handler.getCallback().consume((T) event);
    }
}
