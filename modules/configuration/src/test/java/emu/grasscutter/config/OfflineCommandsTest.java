package emu.grasscutter.config;

import static org.junit.jupiter.api.Assertions.*;

import com.google.gson.JsonObject;
import com.google.gson.JsonParser;

import org.junit.jupiter.api.Test;
import org.junit.jupiter.api.io.TempDir;
import org.junit.jupiter.params.ParameterizedTest;
import org.junit.jupiter.params.provider.ValueSource;

import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.PrintStream;
import java.nio.charset.StandardCharsets;
import java.nio.file.*;
import java.util.List;
import java.util.OptionalInt;
import java.util.zip.ZipEntry;
import java.util.zip.ZipOutputStream;

class OfflineCommandsTest {
    private static final String DISPATCH =
            """
            {"version":18,"server":{"runMode":"DISPATCH_ONLY",
            "dispatch":{"regions":[{"Name":"local","Ip":"127.0.0.1","Port":22101}]}}}
            """;

    @TempDir Path root;
    private final ByteArrayOutputStream bytes = new ByteArrayOutputStream();

    private OptionalInt run(String... arguments) {
        bytes.reset();
        return OfflineCommands.run(
                arguments,
                new PrintStream(bytes, true, StandardCharsets.UTF_8),
                (file, mode) -> fail("unexpected write"));
    }

    private JsonObject check(boolean success, String... arguments) {
        var options = new java.util.ArrayList<>(List.of(arguments));
        options.add("--json");
        options.add("--root=" + root);
        assertEquals(OptionalInt.of(success ? 0 : 1), run(options.toArray(String[]::new)));
        var result =
                JsonParser.parseString(bytes.toString(StandardCharsets.UTF_8)).getAsJsonObject();
        assertEquals(success, result.get("ok").getAsBoolean());
        return result;
    }

    private void assertFinding(JsonObject report, String code) {
        assertTrue(
                report.getAsJsonArray("findings").asList().stream()
                        .anyMatch(issue ->
                                issue.getAsJsonObject().get("code").getAsString().equals(code)),
                report::toString);
    }

    @Test
    void misspelledLongOptionsNeverFallThroughToTheServer() {
        for (String unknown : List.of("--doctr", "--DOCTOR", "--init-confgi", "--plna")) {
            assertEquals(2, run(unknown).orElseThrow());
            assertEquals(2, run("-game", unknown).orElseThrow());
        }
    }

    @Test
    void hybridDefaultsAllowAnEmptyRegionListButValidateExplicitEntries() throws IOException {
        for (var name : List.of("BinOutput", "ExcelBinOutput", "Server", "ScriptSceneData")) {
            Files.createDirectories(root.resolve("resources").resolve(name));
        }
        var config = root.resolve("config.json");
        for (var regions : List.of("[]", "[null]", "null")) {
            Files.writeString(
                    config,
                    "{\"version\":18,\"server\":{\"dispatch\":{\"regions\":" + regions + "}}}");
            var report = check(regions.equals("[]"), "--doctor");
            if (!regions.equals("[]")) assertFalse(report.getAsJsonArray("findings").isEmpty());
        }
    }

    @Test
    void initializationIsExplicitAndNeverCombinedWithInspection() {
        var args =
                new String[] {
                    "--init-config",
                    "--root=" + root,
                    "--config=custom.json",
                    "--mode=game_only",
                    "--json"
                };
        var called = new java.util.concurrent.atomic.AtomicBoolean();
        var result =
                OfflineCommands.run(
                        args,
                        new PrintStream(bytes, true, StandardCharsets.UTF_8),
                        (target, mode) -> {
                            assertEquals(root.resolve("custom.json"), target);
                            assertEquals("GAME_ONLY", mode.name());
                            called.set(true);
                        });
        assertTrue(called.get());
        assertEquals(0, result.orElseThrow());
        assertTrue(bytes.toString(StandardCharsets.UTF_8).contains("CONFIG_CREATED"));
        assertEquals(2, run("--init-config", "--doctor").orElseThrow());
        assertEquals(2, run("--init-config", "--plan").orElseThrow());
    }

    @Test
    void serverArgumentsAreLeftToTheApplication() {
        assertTrue(run("-dispatch", "-noconsole").isEmpty());
        assertTrue(run("-dump=items,EN").isEmpty());
        assertTrue(run().isEmpty());
        assertEquals(0, bytes.size());
    }

    @Test
    void helpAndInvalidOptionsDoNotStartAnythingOrEchoUnknownValues() {
        assertEquals(0, run("--help").orElseThrow());
        assertTrue(bytes.toString(StandardCharsets.UTF_8).contains("--doctor"));
        for (String options :
                List.of(
                        "--doctor --plan",
                        "--doctor --root=",
                        "--json",
                        "--plan --plan",
                        "--doctor --mode=secret",
                        "--mode=GAME_ONLY",
                        "--doctor --config=a --config=b",
                        "--doctor --secret",
                        "--doctor -dispatch")) {
            var args = new java.util.ArrayList<>(List.of(options.split(" ")));
            args.add("--json");
            assertEquals(2, run(args.toArray(String[]::new)).orElseThrow());
            assertEquals(
                    "{\"ok\":false,\"error\":\"USAGE\"}\n", bytes.toString(StandardCharsets.UTF_8));
        }
    }

    @Test
    void previewUsesDefaultsButDoctorRequiresAnExistingFile() throws IOException {
        var preview = check(true, "--plan");
        assertFinding(preview, "USING_DEFAULTS");
        assertEquals("HYBRID", preview.get("mode").getAsString());
        assertFinding(check(false, "--doctor"), "CONFIG_MISSING");
        try (var files = Files.list(root)) {
            assertEquals(0, files.count());
        }
    }

    @Test
    void dispatchDoesNotReadExternalGameResources() throws IOException {
        var file = Files.writeString(root.resolve("deployment.json"), DISPATCH);
        var report = check(true, "--doctor", "--config=deployment.json");
        assertTrue(report.getAsJsonArray("findings").isEmpty());
        assertFalse(report.get("stages").toString().contains("GAME_DATA"));
        assertEquals(DISPATCH, Files.readString(file));
        assertFinding(
                check(false, "--doctor", "--config=deployment.json", "--mode=game_only"),
                "RESOURCES_REQUIRED");
    }

    @Test
    void planUsesTheConfiguredEarlyHttpOrderWithoutMutatingAnOldConfig() throws IOException {
        var old = "{\"version\":16,\"server\":{\"http\":{\"startImmediately\":true}}}";
        var file = Files.writeString(root.resolve("config.json"), old);
        var report = check(true, "--plan");
        var steps = report.get("stages").toString();
        assertTrue(steps.indexOf("HTTP_LISTENERS") < steps.indexOf("GAME_DATA"));
        assertFinding(report, "CONFIG_MIGRATION");
        assertEquals(old, Files.readString(file));
    }

    @Test
    void aWrappedZipCanBeCheckedAndReplacedWithoutExtractingAnything() throws IOException {
        var archive = root.resolve("bundle.ZIP");
        try (var zip = new ZipOutputStream(Files.newOutputStream(archive))) {
            for (String dir : List.of("BinOutput", "ExcelBinOutput", "Server", "ScriptSceneData")) {
                zip.putNextEntry(new ZipEntry("assets/release/" + dir + "/one.json"));
                zip.write("{}".getBytes(StandardCharsets.UTF_8));
                zip.closeEntry();
            }
        }
        Files.writeString(
                root.resolve("config.json"),
                """
                {"version":18,"folderStructure":{"resources":"bundle.ZIP"}}
                """);
        assertTrue(check(true, "--doctor").getAsJsonArray("findings").isEmpty());
        Files.delete(archive);
        assertFalse(Files.exists(root.resolve("assets")));
        Files.writeString(archive, "invalid");
        assertFinding(check(false, "--doctor"), "RESOURCES_INVALID");
    }

    @ParameterizedTest
    @ValueSource(
            strings = {
                "",
                "{",
                "[]",
                "null",
                "{\"version\":null}",
                "{\"version\":1.1}",
                "{\"version\":-1}",
                "{\"version\":2147483648}",
                "{\"version\":20,\"version\":17}",
                "{\"plugin\":{\"x\":1,\"x\":2}}",
                "{\"version\":18} {}"
            })
    void malformedAndAmbiguousDocumentsAreNeverRewritten(String bad) throws IOException {
        var file = Files.writeString(root.resolve("config.json"), bad);
        assertFinding(check(false, "--plan"), "CONFIG_INVALID");
        assertEquals(bad, Files.readString(file));
    }

    @Test
    void preflightReportsInvalidEndpointPortsWithoutEchoingUris() throws IOException {
        Files.writeString(
                root.resolve("config.json"),
                """
                {"version":18, "databaseInfo":{"game":{"connectionUri":"mongodb://secret:70000"}},
                 "server":{"runMode":"GAME_ONLY","dispatch":{"dispatchUrl":"ws://secret:0"}}}
                """);
        var report = check(false, "--doctor");
        assertFinding(report, "MONGO_URI");
        assertFinding(report, "DISPATCH_URL");
        assertFalse(report.toString().contains("secret"));
    }

    @Test
    void collectIndependentFailuresWithoutEchoingTokensOrArbitraryKeys() throws IOException {
        Files.writeString(
                root.resolve("config.json"),
                """
                {"version":99, "databaseInfo":{
                  "server":{"connectionUri":"secret://bad","collection":""},
                  "game":{"connectionUri":"mongodb://secret:secret@"}},
                 "server":{"runMode":"DISPATCH_ONLY",
                   "http":{"bindPort":1111,"webConsole":{"enabled":true},
                           "encryption":{"useEncryption":true,"keystore":"secret"}},
                   "game":{"watchdog":{"databaseCheckIntervalSeconds":-1}},
                   "threadPools":{"pools":{"secret":{"coreThreads":50,"maxThreads":2}}},
                   "dispatch":{"regions":[null,{"Name":"","Ip":"","Port":65536}]}}}
                """);
        var report = check(false, "--doctor");
        for (String code :
                List.of(
                        "CONFIG_NEWER",
                        "MONGO_URI",
                        "MONGO_DATABASE",
                        "KEYSTORE_MISSING",
                        "CONSOLE_PASSWORD",
                        "PORT_CONFLICT",
                        "PORT_RANGE",
                        "REGION_HOST",
                        "REGION_NAME",
                        "REGION_INVALID",
                        "WATCHDOG_INTERVAL",
                        "POOL_SIZE")) assertFinding(report, code);
        assertFalse(report.toString().contains("secret"));
        assertEquals(1, run("--doctor", "--root=" + root).orElseThrow());
        assertFalse(bytes.toString(StandardCharsets.UTF_8).contains("secret"));
    }

    @Test
    void typeMismatchesAndInvalidModesFailSafely() throws IOException {
        var file = root.resolve("config.json");
        Files.writeString(file, "{\"server\":{\"runMode\":\"INVALID-secret\"}}");
        assertFinding(check(false, "--plan"), "MODE_INVALID");
        assertFinding(check(false, "--doctor", "--mode=DISPATCH_ONLY"), "MODE_INVALID");
        assertFalse(bytes.toString(StandardCharsets.UTF_8).contains("secret"));
        Files.writeString(
                file,
                """
                {"server":{"http":{"startImmediately":3,"bindPort":1.5},
                 "game":null,"dispatch":{"regions":[]}}}
                """);
        var report = check(false, "--doctor", "--mode=DISPATCH_ONLY");
        for (String code :
                List.of(
                        "EXPECTED_OBJECT",
                        "EXPECTED_INTEGER",
                        "EXPECTED_BOOLEAN",
                        "REGIONS_REQUIRED")) {
            assertFinding(report, code);
        }
    }
}
