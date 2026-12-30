package emu.grasscutter.config;

import static org.junit.jupiter.api.Assertions.*;
import static org.junit.jupiter.api.Assumptions.assumeFalse;

import com.google.gson.JsonObject;
import emu.grasscutter.utils.JsonUtils;
import java.io.IOException;
import java.nio.file.Files;
import java.nio.file.Path;
import java.nio.file.attribute.PosixFilePermissions;
import org.junit.jupiter.api.Test;
import org.junit.jupiter.api.condition.EnabledOnOs;
import org.junit.jupiter.api.condition.OS;
import org.junit.jupiter.api.io.TempDir;
import org.junit.jupiter.params.ParameterizedTest;
import org.junit.jupiter.params.provider.ValueSource;

class ConfigFileTest {
    @TempDir Path directory;

    @Test
    void versionlessConfigKeepsOperatorSettingsIncludingExplicitOptOuts() throws IOException {
        var file = directory.resolve("config.json");
        Files.writeString(
                file,
                """
                {
                  "server": {
                    "http": {"bindPort": 8345},
                    "game": {
                      "enableConsole": false,
                      "joinOptions": {"welcomeMessage": "欢迎", "welcomeEmotes": []},
                      "gameOptions": {"questing": false, "mapFogEnabled": false}
                    },
                    "plugin": {"keep": 42}
                  }
                }
                """);
        var upgraded = ConfigFile.load(file);
        assertEquals(ConfigContainer.version(), upgraded.version);
        var written = JsonUtils.loadToClass(file, JsonObject.class);
        assertEquals(ConfigContainer.version(), written.get("version").getAsInt());
        var plugin = written.getAsJsonObject("server").getAsJsonObject("plugin");
        assertEquals(42, plugin.get("keep").getAsInt());
        var game = ConfigFile.load(file).server.game;
        assertEquals(8345, upgraded.server.http.bindPort);
        assertFalse(game.enableConsole);
        assertFalse(game.gameOptions.mapFogEnabled);
        assertFalse(game.gameOptions.questing.enabled);
        assertEquals("欢迎", game.joinOptions.welcomeMessage);
        assertEquals(0, game.joinOptions.welcomeEmotes.length);
    }

    @Test
    void migrationAddsMissingPoolsAndPreservesUserOverridesAndAliases() throws IOException {
        var file = directory.resolve("config.json");
        Files.writeString(
                file,
                """
                {
                  "version": 13,
                  "server": {
                    "game": {"gameOptions": {"questOptions": {"enabled": false}}},
                    "threadPools": {
                      "enabled": false,
                      "pools": {"DATABASE_ITEM": {"coreThreads": 9}, "CUSTOM": {"queueCapacity": 0}}
                    }
                  }
                }
                """);
        var first = ConfigFile.load(file);
        var second = ConfigFile.load(file);
        for (var config : new ConfigContainer[] {first, second}) {
            var pools = config.server.threadPools;
            assertEquals(ConfigContainer.version(), config.version);
            assertFalse(config.server.game.gameOptions.questing.enabled);
            assertFalse(pools.enabled);
            assertEquals(9, pools.pools.get("DATABASE_ITEM").coreThreads);
            assertEquals(-1, pools.pools.get("DATABASE_GROUP").maxThreads);
            assertEquals(0, pools.pools.get("CUSTOM").queueCapacity);
        }
        assertFalse(Files.readString(file).contains("questOptions"));
    }

    @Test
    void currentAndFutureFilesAreNotRewrittenOnLoad() throws IOException {
        var file = directory.resolve("config.json");
        for (int version : new int[] {ConfigContainer.version(), ConfigContainer.version() + 1}) {
            String json = "{\"version\":" + version + ",\"custom\": true}\n";
            Files.writeString(file, json);
            var loaded = ConfigFile.load(file);
            assertEquals(version, loaded.version);
            if (version > ConfigContainer.version()) {
                assertThrows(IOException.class, () -> ConfigFile.save(file, loaded));
            }
            assertEquals(json, Files.readString(file));
        }
    }

    @ParameterizedTest
    @ValueSource(
            strings = {
                "",
                "null",
                "{",
                "{\"version\":null}",
                "{\"version\":1.5}",
                "{\"version\":4294967297}"
            })
    void invalidFilesAreNeverReplacedWithDefaults(String json) throws IOException {
        var file = Files.writeString(directory.resolve("config.json"), json);
        assertThrows(Exception.class, () -> ConfigFile.load(file));
        assertEquals(json, Files.readString(file));
    }

    @Test
    void migrationAndFullSaveKeepNullsAndUnknownFieldsInUnchangedArrays() throws IOException {
        var path = Files.writeString(directory.resolve("config.json"), """
                {
                  "version": 17,
                  "nullablePlugin": null,
                  "server": {
                    "http": {"extension": {"preserve": null}, "webConsole":{"password":"remove-me"}},
                    "dispatch": {"regions":[
                      {"Name":"demo","Title":"Example","Ip":"127.0.0.1","Port":22101,"extension":9}
                    ]}
                  }
                }
                """);
        var config = ConfigFile.load(path);
        var migrated = ConfigDocument.read(path);
        assertTrue(migrated.get("nullablePlugin").isJsonNull());
        assertTrue(migrated.getAsJsonObject("server").getAsJsonObject("http")
                .getAsJsonObject("extension").get("preserve").isJsonNull());

        migrated.addProperty("installedAfterStartup", true);
        Files.writeString(path, ConfigDocument.encode(migrated));
        config.server.http.webConsole.password = null;
        config.server.http.bindPort = 18088;
        ConfigFile.save(path, config);
        var saved = ConfigDocument.read(path);
        assertTrue(saved.get("installedAfterStartup").getAsBoolean());
        assertTrue(saved.get("nullablePlugin").isJsonNull());
        var server = saved.getAsJsonObject("server");
        assertEquals(9, server.getAsJsonObject("dispatch").getAsJsonArray("regions")
                .get(0).getAsJsonObject().get("extension").getAsInt());
        var http = server.getAsJsonObject("http");
        assertFalse(http.getAsJsonObject("webConsole").has("password"));
        assertTrue(http.getAsJsonObject("extension").get("preserve").isJsonNull());
        assertEquals(18088, ConfigFile.load(path).server.http.bindPort);
    }

    @Test
    void consoleLanguageSavePreservesUnrelatedChangesMadeSinceStartup() throws IOException {
        var path = Files.writeString(directory.resolve("config.json"), "{\"version\":18}");
        var settings = ConfigFile.load(path);
        Files.writeString(path, """
                {"version":18,"server":{"http":{"bindPort":11001}},
                 "custom":null,"language":{"custom":{"keep":true}}}
                """);
        settings.language.language = java.util.Locale.JAPAN;
        ConfigFile.saveLanguage(path, settings);
        var result = ConfigDocument.read(path);
        assertEquals(4, result.size());
        assertTrue(result.get("custom").isJsonNull());
        assertTrue(result.getAsJsonObject("language").getAsJsonObject("custom").get("keep").getAsBoolean());
        assertEquals(11001, ConfigFile.load(path).server.http.bindPort);
        assertEquals(java.util.Locale.JAPAN, ConfigFile.load(path).language.language);
    }

    @ParameterizedTest
    @ValueSource(strings = {
        "{\"version\":100}", "{", "{\"version\":18,\"version\":17}",
        "{\"server\":{\"game\":{\"gameOptions\":{\"questOptions\":true,\"questing\":false}}}}"
    })
    void saveRefusesToClobberANewerOrAmbiguousReplacement(String data) throws IOException {
        var path = directory.resolve("config.json");
        var running = new ConfigContainer();
        Files.writeString(path, data);
        assertThrows(IOException.class, () -> ConfigFile.save(path, running));
        assertThrows(IOException.class, () -> ConfigFile.saveLanguage(path, running));
        assertEquals(data, Files.readString(path));
    }

    @Test
    void serializationFailurePreservesPreviousFile() throws IOException {
        var file = Files.writeString(directory.resolve("config.json"), "{}");
        var config = new ConfigContainer();
        config.server.game.gameOptions.rates.mora = Float.NaN;
        assertThrows(IllegalArgumentException.class, () -> ConfigFile.save(file, config));
        assertEquals("{}", Files.readString(file));
    }

    @Test
    void refusesToReplaceDirectories() throws IOException {
        var target = Files.createDirectory(directory.resolve("config.json"));
        Files.writeString(target.resolve("keep"), "original");
        assertThrows(IOException.class, () -> ConfigFile.save(target, new ConfigContainer()));
        assertEquals("original", Files.readString(target.resolve("keep")));
        try (var children = Files.list(directory)) {
            assertEquals(1, children.count());
        }
    }

    @Test
    @EnabledOnOs({OS.LINUX, OS.MAC})
    void readOnlyFileRemainsUnchangedButGetsInMemoryDefaults() throws IOException {
        var file = Files.writeString(directory.resolve("config.json"), "{}");
        Files.setPosixFilePermissions(file, PosixFilePermissions.fromString("r--------"));
        assumeFalse(Files.isWritable(file), "Privileged processes can still write this file");
        assertEquals(ConfigContainer.version(), ConfigFile.load(file).version);
        assertEquals("{}", Files.readString(file));
    }

    @Test
    @EnabledOnOs({OS.LINUX, OS.MAC})
    void replacementPreservesRelativeSymlinkAndFileMode() throws IOException {
        var target = Files.writeString(directory.resolve("actual.json"), "{}");
        var mode = PosixFilePermissions.fromString("rw-r-----");
        Files.setPosixFilePermissions(target, mode);
        var link = Files.createSymbolicLink(directory.resolve("config.json"), target.getFileName());
        var config = new ConfigContainer();
        config.server.http.bindPort = 9977;
        ConfigFile.save(link, config);
        assertTrue(Files.isSymbolicLink(link));
        assertEquals(mode, Files.getPosixFilePermissions(target));
        assertEquals(9977, ConfigFile.load(target).server.http.bindPort);
    }
}
