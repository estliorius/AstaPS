package emu.grasscutter.plugin;

/** The data contained in the plugin's `plugin.json` file. */
public final class PluginConfig {
    public String name, description, version;
    public String mainClass;
    public Integer api;
    public String[] authors;
    public String[] loadAfter;

    /**
     * Attempts to validate this config instance.
     *
     * @return True if the config is valid, false otherwise.
     */
    @SuppressWarnings("BooleanMethodIsAlwaysInverted")
    public boolean validate() {
        // The name becomes a single directory under the configured plugin directory.
        return name != null
                && !name.isBlank()
                && !name.equals(".")
                && !name.equals("..")
                && name.indexOf('/') < 0
                && name.indexOf('\\') < 0
                && name.indexOf(':') < 0
                && name.indexOf(0) < 0
                && description != null
                && mainClass != null
                && !mainClass.isBlank()
                && api != null;
    }
}
