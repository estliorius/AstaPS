package emu.grasscutter.config;

import com.google.gson.Gson;

import emu.grasscutter.runtime.StartupPlan;

import java.io.PrintStream;
import java.nio.file.Path;
import java.util.*;

/** Parse offline options before loading any application classes or logging configuration. */
public final class OfflineCommands {
    private static final String USAGE =
            """
            AstaPS offline commands (do not start the server)
              --doctor   Check configuration and local resource layout
              --plan     Preview ordered startup stages
              --version  Print the build version
              --help     Show this help
            Options for --doctor and --plan
              --root=DIR     Server working directory (defaults to current directory)
              --config=FILE  JSON file relative to root (defaults to config.json)
              --mode=MODE    HYBRID, GAME_ONLY or DISPATCH_ONLY
              --json         Print a machine-readable report
            Exit codes are 0 for success, 1 for failed checks and 2 for invalid arguments.
            Server options include -game, -dispatch and -noconsole.
            """;

    private OfflineCommands() {}

    /** Empty means the arguments belong to the normal server launcher. */
    public static OptionalInt run(String[] args, PrintStream output) {
        if (Arrays.stream(args).noneMatch(OfflineCommands::isOffline)) return OptionalInt.empty();
        if (args.length == 1 && (args[0].equals("--help") || args[0].equals("-h"))) {
            output.print(USAGE);
            return OptionalInt.of(0);
        }
        boolean json = Arrays.asList(args).contains("--json");
        try {
            boolean doctor = false;
            Path root = Path.of(".");
            Path file = Path.of("config.json");
            StartupPlan.Mode mode = null;
            var seen = new HashSet<String>();
            for (var arg : args) {
                var parts = arg.split("=", 2);
                if (!seen.add(parts[0])) throw new IllegalArgumentException();
                if (parts.length == 2 && parts[1].isBlank()) throw new IllegalArgumentException();
                if (arg.equals("--doctor")) doctor = true;
                else if (arg.equals("--plan") || arg.equals("--json")) continue;
                else if (arg.startsWith("--root=")) root = Path.of(parts[1]);
                else if (arg.startsWith("--config=")) file = Path.of(parts[1]);
                else if (arg.startsWith("--mode="))
                    mode = StartupPlan.Mode.valueOf(parts[1].toUpperCase(Locale.ROOT));
                else throw new IllegalArgumentException();
            }
            if (doctor == seen.contains("--plan")) throw new IllegalArgumentException();
            var report = ConfigInspector.inspect(root, file, mode, doctor);
            if (json) {
                output.println(new Gson().toJson(report));
            } else {
                if (report.mode() != null) {
                    output.println("Mode " + report.mode());
                    for (var stage : report.stages()) output.println("  " + stage);
                }
                for (var issue : report.findings()) {
                    output.printf(
                            "%s %s [%s] %s%n",
                            issue.severity(), issue.code(), issue.field(), issue.message());
                }
                output.println(report.ok() ? "OK" : "FAILED");
            }
            return OptionalInt.of(report.ok() ? 0 : 1);
        } catch (IllegalArgumentException usage) {
            output.print(json ? "{\"ok\":false,\"error\":\"USAGE\"}\n" : USAGE);
            return OptionalInt.of(2);
        }
    }

    private static boolean isOffline(String arg) {
        return switch (arg.split("=", 2)[0]) {
            case "--doctor", "--plan", "--help", "-h", "--json", "--root", "--config", "--mode" ->
                    true;
            default -> false;
        };
    }
}
