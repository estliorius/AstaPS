package emu.grasscutter;

import emu.grasscutter.utils.StartupArguments;

/** Handle version probes before initializing logging, configuration, or server resources. */
public final class ServerLauncher {
    private ServerLauncher() {}

    public static void main(String[] args) throws Exception {
        if (args.length == 1 && StartupArguments.isVersionFlag(args[0])) {
            StartupArguments.printVersion();
            return;
        }
        Grasscutter.main(args);
    }
}
