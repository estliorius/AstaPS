# AstaPS · C++20

English · [简体中文](README_zh-CN.md) · **[Native quick start](native/README.md)** · [API and operations](native/docs/operations.md) · [Migration](native/docs/migration.md)

The standalone [C++20 server](native/) uses the package name `io.xiaohua.astaps`. One executable and SQLite provide account management, versioned player saves, crafting, equipment, progression, teams, friends, chat and backups. The C++ server has no JVM or MongoDB runtime dependency.

```sh
docker compose -f compose.native.yaml up --build --wait
curl --fail http://127.0.0.1:8088/health/ready
docker compose -f compose.native.yaml exec astaps astaps account create local-test 7001
```

Open the [player center](http://127.0.0.1:8088/console/) after creating an account. The [demo command](native/README.md#体验中文玩家中心) creates an isolated, playable sample with its own account and rules.

![Player center with sample data](native/docs/screenshots/player-center.png)

The default deployment publishes ports only on localhost. For a custom client, see the [packet reference](native/docs/packets.md). The registry handles serialization for 2,199 commands. Consult the [handler coverage report](native/docs/coverage.md) for implemented operations. The native server provides [authenticated region selection](native/docs/connections.md), [turn-based battles](native/docs/combat.md), [scripted scenes](native/docs/scenes.md), [branching quests](native/docs/stories.md) and [cooperative dungeons](native/docs/dungeons.md). **Stock OS/CN clients cannot connect directly.** These modes have independent rules and cannot execute legacy game scripts or Java plugins. Back up the original database and [preview the supported migration](native/docs/migration.md) before changing servers.

<details>
<summary>Java 21 reference implementation and original feature documentation</summary>

## Java 21 reference implementation

English · [简体中文](README_zh-CN.md) · [Feature status](docs/features/README.md)

A private server for Genshin Impact **7.3.0** (OS & CN clients), built on Grasscutter.

> This is a research and preservation project. It is not affiliated with, endorsed by, or connected to HoYoverse / miHoYo in any way, and it is not for commercial use.

> [!TIP]
> **One-Click Windows Launcher**: **[AstaLauncher](https://github.com/MeChen618/AstaLauncher)** (`https://github.com/MeChen618/AstaLauncher`) — automatically fetches AstaPS releases, sets up portable Java 21, MongoDB 7.0 LTS, and 7.3.0 resources, and includes built-in **CN & OS 7.3.0** client patches with automatic backup and restore.

> [!WARNING]
> 7.3.0 support is currently in testing. See the [protocol import notes](docs/protocol-generation-7.3.md) for coverage, unverified mappings, and how to regenerate the Java sources.

## Requirements

| Component   | Details |
| ----------- | ------- |
| Java        | **JDK 21** to build and **Java 21** to run (uses Java 21 APIs such as virtual threads). |
| MongoDB     | **MongoDB 7.0.x (LTS)** Community Server recommended (matches `docker-compose.yaml` `mongo:7.0`; officially supported on Windows 11 / Windows Server 2019+, and community-tested on Windows 10 22H2 where newer 8.x builds fail to start). Must be running before the server starts. |
| Game client | Genshin Impact **OS 7.3.0** (`GenshinImpact.exe`, with the bundled [patch/Astrolabe.dll](patch/Astrolabe.dll)) or **CN 7.3.0** (`YuanShen.exe`; CN endpoints are supported natively, and both CN/OS patches are bundled in [AstaLauncher](https://github.com/MeChen618/AstaLauncher)). |
| Resources   | Extract [AstaPS-Resource](https://github.com/MeChen618/AstaPS-Resource/tree/228a5c3f22bf61702f419a5665508c7d24fae92d) into `resources/` (7.3 runtime update on the 7.2 baseline). |

## Quick Start

### 1. Build

Make sure both `java -version` and `javac -version` point to **Java 21**, then run:

```sh
# Linux / macOS
./gradlew jar -PskipHandbook=1

# Windows (PowerShell / CMD)
.\gradlew.bat jar -PskipHandbook=1
```

This builds `grasscutter-7.3.0.jar` in the project root. Omit `-PskipHandbook=1` only if you want to build the in-game handbook (requires Node.js; currently broken and not required to run the server).

Check the build without starting a server or creating a configuration file.

```sh
java -jar grasscutter-7.3.0.jar --version
./gradlew test checkArchitecture persistenceTest verifyServerJar -PexcludeTags=integration -PskipHandbook=1
```

The checks run in isolated directories under `build/` and need only JDK 21 and the build dependencies. See [contributing](CONTRIBUTING.md) for MongoDB tests and [server operations and benchmarks (中文)](docs/server-optimization.md) for upgrade notes and measurements.

### 2. Run

For a new deployment, create `config.json` once. Skip the first command if a configuration already exists. The initializer refuses to overwrite a file. Both inspection commands are read-only.

```sh
java -jar grasscutter-7.3.0.jar --init-config
java -jar grasscutter-7.3.0.jar --plan
java -jar grasscutter-7.3.0.jar --doctor --json
```

For the default hybrid mode, put the resources in `resources/` before running the checks. Start MongoDB, then run `java -jar grasscutter-7.3.0.jar` from the server directory. HTTP defaults to port `8088` and the game listener to `22101`. Dispatch-only nodes require configured `server.dispatch.regions` and can start without game resources.

The server ships as one JAR. Python 3.10+ is optional for operations. See the Chinese guides to [architecture and upgrades](docs/architecture.md), [health checks and metrics](docs/operations-monitoring.md) and [file backup and restore](docs/astactl.md).

Build a [portable distribution](src/dist/README.md) with `./gradlew :distZip -PskipHandbook=1`. The file `build/distributions/Grasscutter-7.3.0.zip` includes the same executable JAR, Windows and Unix launchers, operations tools and documentation.

### 3. Install the Client Patch

The official client verifies the region signature, so a client patch is needed to connect to a local server. On Windows, you can let [AstaLauncher](https://github.com/MeChen618/AstaLauncher) handle patching and automatic restoration for both OS and CN 7.3.0 clients, or install the bundled OS 7.3.0 patch manually:

1. Close the game client and open `GenshinImpact_Data/Plugins/`.
2. Back up and rename the original `Astrolabe.dll` to `Astrolabe_orig.dll` (keep the matching OS 7.3.0 `HYPass.dll` in the same folder).
3. Copy [patch/Astrolabe.dll](patch/Astrolabe.dll) into `GenshinImpact_Data/Plugins/Astrolabe.dll`.

By default, the patch connects to `http://127.0.0.1:8088` and keeps the native UID display. If your server uses a custom login RSA key, point `ASTAPS_PASSPORT_PUBLIC_KEY` to its XML public key file. Alternatively, you can route traffic with a proxy such as [GrasscutterTools](https://github.com/jie65535/GrasscutterCommandGenerator), Fiddler, or mitmproxy.

## Docker

Docker Compose bundles Java 21, Gradle, and MongoDB so you do not need to install them on the host:

```sh
cp .env.example .env
# On Linux, set ASTAPS_UID/ASTAPS_GID in .env to your user ID and create mount directories first:
mkdir -p docker_volumes/astaps-run docker_volumes/astaps-dev/gradle-cache docker_volumes/astaps-dev/handbook-node-modules

docker compose up --build
```

Use `docker compose up -d` to start in the background and `docker compose attach astaps-run` to open the server console. See the [Docker Guide](docs/docker.md) for port configuration (`docker-compose.yaml`), MongoDB access, the `astaps-dev` development shell, and container troubleshooting.

## Commands

In-game commands start with `/`; the server console omits it. Use `help` to list commands or `help <command> [subcommand...]` for syntax and aliases. The console supports Tab completion and prints matching syntax on invalid arguments.

Player selectors: `@UID`, `username@`, or `username@UID`. Account management is console-only.

```text
help teleport pos
give 202 --amount 3 @10001
```

See the [CLI migration guide](docs/cli-picocli-migration.md) for command details and the [command API v5 guide](docs/plugin-command-api-v5.md) for plugin development.

## Troubleshooting & Notes

<details>
<summary>Empty quest log on upgraded installations</summary>

Fresh configs enable quests by default. On an existing installation whose quest log is empty, verify that both `server.game.gameOptions.questing.enabled` and `server.game.enableScriptInBigWorld` are set to `true` in `config.json` (Docker: `docker_volumes/astaps-run/config.json`). Upgrades preserve settings that were explicitly disabled. Keep `questing.triggerAllOnLogin` at `false` unless you want bulk quest acceptance on login, then restart the server.

</details>

<details>
<summary>Build failures and Windows terminal encoding</summary>

- When reporting a build failure, include the console output starting from `FAILURE: Build failed with an exception` through the first `error:` / `Caused by:` line. `build/reports/problems/problems-report.html` may contain only deprecation warnings and is not enough on its own. Run `.\gradlew.bat jar -PskipHandbook=1 --stacktrace` to capture the full error.
- On Windows 10, use Windows Terminal with a font containing Chinese glyphs; in a legacy Command Prompt, run `chcp 65001` before launching Java. Log files are written as UTF-8.

</details>

## Contributing

Bug reports and pull requests are welcome. See [`CONTRIBUTING.md`](CONTRIBUTING.md) for build/test instructions and pull request guidelines.

## Licence

Released under the **GNU General Public License v3.0**. See [`LICENSE`](LICENSE).

Third-party runtime dependencies bundled in the built `grasscutter-7.3.0.jar` retain their respective licence notices inside the archive.

## Credits

This server is based on **Grasscutter**. Reference projects: **LunaGC**, **HunkyMeow**.

The client patch bundled at [patch/Astrolabe.dll](patch/Astrolabe.dll) (GPL-3.0) is based on [hk4e-patch-universal](https://github.com/KitsukiDev/hk4e-patch-universal), the original hk4e-patch by [xeondev](https://git.xeondev.com/reversedrooms/hk4e-patch), and the original hk4e-patch-universal by [oureveryday](https://github.com/oureveryday/).

The import commit at the root of this repository credits by name the authors whose work it carries.

## Proto Sources

Protocol definitions sourced from **Shizuki♡**. NT is from **Shizuki♡**.

</details>
