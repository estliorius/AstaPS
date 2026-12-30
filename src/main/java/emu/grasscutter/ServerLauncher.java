package emu.grasscutter;

import emu.grasscutter.config.ConfigFile;
import emu.grasscutter.config.OfflineCommands;
import emu.grasscutter.utils.StartupArguments;

/** Process boundary. All inspection commands run before the application initializes. */
public final class ServerLauncher {
    private ServerLauncher() {}

    public static void main(String[] args) throws Exception {
        if (args.length == 1 && StartupArguments.isVersionFlag(args[0])) {
            StartupArguments.printVersion();
            return;
        }
        var result = OfflineCommands.run(args, System.out, ConfigFile::initialize);
        if (result.isPresent()) {
            if (result.getAsInt() != 0) System.exit(result.getAsInt());
            return;
        }
        try {
            Grasscutter.main(args);
        } catch (Exception | LinkageError failure) {
            // A third-party component can leave non-daemon threads after failed startup.
            // Parser and database exceptions may contain operator credentials.
            System.err.println("AstaPS startup failed (" + failure.getClass().getSimpleName()
                    + "). Check the server log and run --doctor.");
            System.exit(1);
        }
    }
}
