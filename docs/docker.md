# Docker Guide

Use [Docker Compose v2](https://docs.docker.com/get-started/) on Windows, macOS or Linux. The images supply the build tools, Java 21 and MongoDB. The runtime build skips the optional in-game handbook. The examples below use a POSIX shell from the checkout root.

## Setup

If you don't already have a `.env` file, copy the template.

```sh
cp .env.example .env
```

Compose reads image tags, port settings and user IDs from `.env`. On Linux, set `ASTAPS_UID` and `ASTAPS_GID` to the output of `id -u` and `id -g`. The default is `1000:1000`. Create the writable directories before the first start to avoid Docker creating them as root.

```sh
mkdir -p docker_volumes/astaps-run docker_volumes/astaps-dev/gradle-cache docker_volumes/astaps-dev/handbook-node-modules
```

Docker Desktop on Windows and macOS normally works with the defaults. For game or hybrid mode, supply the required game resources under `resources/` as described in the [project guide](../README.md).

## Choose which ports to publish

**By default Docker publishes the HTTP and game ports on all host interfaces.** For local use, add this line to `.env` before starting either deployment.

```dotenv
ASTAPS_BIND_ADDRESS=127.0.0.1
```

This restricts all three application port mappings to IPv4 loopback. Leave the variable empty or unset to retain Docker's default host binding. Supply a host IP without a port. Enclose IPv6 addresses in brackets, for example `[::1]`, on IPv6-capable hosts. When you set this variable, use plain port numbers in the two port settings. The server's HTTP endpoints include [operational metrics and health probes](operations-monitoring.md). Limit access to trusted clients and use a firewall when exposing services.

| Host port setting | Default | Container port | Host binding |
| --- | --- | --- | --- |
| `ASTAPS_HTTP_PORT` | 8088 | 8088/TCP | `ASTAPS_BIND_ADDRESS` |
| `ASTAPS_GAME_PORT` | 22101 | 22101/TCP and UDP | `ASTAPS_BIND_ADDRESS` |
| `MONGO_RUN_PORT` | 27017 | 27017/TCP | 127.0.0.1 |
| `MONGO_DEV_PORT` | 27018 | 27017/TCP | 127.0.0.1 |

Changing the host mapping leaves the listener ports and advertised client addresses in `config.json` unchanged. Keep container listeners on a reachable container interface such as `0.0.0.0` for published ports. Binding a listener to `127.0.0.1` **inside** a container makes it private to that container. Recreate the service with `docker compose up -d` after changing host mappings.

Validate the Compose model without starting containers. These checks do not test port availability, file permissions, or server readiness.

```sh
docker compose config -q
docker compose --profile dev config -q
```

## Compile and run

Build the runtime image from the checkout and start it with its own MongoDB.

```sh
docker compose up --build
```

Use `docker compose build astaps-run` to build only. Use `docker compose up -d` to run in the background and `docker compose attach astaps-run` to attach to the foreground Java process when the console is enabled.

Compose allows the server 60 seconds to stop before forcing termination. Check for `Server shutdown complete` in the logs before taking a file backup. For large installations or slow plugins, increase `stop_grace_period` if the measured shutdown time approaches this limit.

The run services use the project's default network. Both MongoDB services use a local `mongosh --norc` ping as a startup check. Each server service waits for its own MongoDB to report healthy. A successful ping only establishes that MongoDB responds. Check application readiness separately with [astactl](astactl.md) in hybrid or dispatch-only mode. Game-only mode has no HTTP listener.

| Files | Host location |
| --- | --- |
| Run working files, including `config.json` | `docker_volumes/astaps-run/` |
| Run MongoDB files | `docker_volumes/mongodb-run/` |
| Development MongoDB files | `docker_volumes/mongodb-dev/` |
| Runtime resources, read-only | `resources/` |
| Writable server data shared with the checkout | `data/` |

On first start, `astaps-run` uses `ASTAPS_DEFAULT_MONGO_HOST` to generate both MongoDB addresses as `mongodb://mongodb-run:27017`. If an earlier installation points to `localhost` and you use the bundled MongoDB, stop `astaps-run` and set both `databaseInfo.server.connectionUri` and `databaseInfo.game.connectionUri` in `docker_volumes/astaps-run/config.json` to `mongodb://mongodb-run:27017`. Preserve any custom database addresses and credentials. Changing published ports does not change internal addresses or rewrite existing settings.

## Dispatch-only mode

Configure at least one region in `server.dispatch.regions` in the run configuration before starting with `-dispatch`. To select this mode, save the following as `docker-compose.dispatch.yaml` beside [docker-compose.yaml](../docker-compose.yaml).

```yaml
services:
  astaps-run:
    command: ["-dispatch"]
```

Include both files in subsequent Compose commands for this deployment.

```sh
docker compose -f docker-compose.yaml -f docker-compose.dispatch.yaml up -d --build
```

In this mode, `server.dispatch.bindAddress` and `server.dispatch.bindPort` control a separate internal WebSocket listener, defaulting to `0.0.0.0` and `1111`. Compose does not publish this port on the host. For a trusted game service on the same Docker network, point its `server.dispatch.dispatchUrl` to `ws://astaps-run:1111` and adjust the port if changed. Keep this listener off public networks. A container-local loopback bind prevents other containers from connecting. Separate initializations create different internal credentials. Provision matching `server.dispatch.encryptionKey` and `server.dispatch.dispatchKey` on the paired nodes through your private configuration store. Keep both out of Git and shared logs. Check the game node's connection separately from HTTP readiness. HTTP and health probes continue to use `server.http.bindAddress` and `server.http.bindPort`. Dispatch-only mode has no game listener even though the base Compose file reserves the game ports.

## Development shell

The two `dev` services use a separate project network. They reach each other by service name and do not share the run services' network. Local tools can access the host database ports. Network separation alone does not protect files or services accessible through the host. The development container mounts the entire checkout read-write at `/workspace`, including `docker_volumes/` and `data/`. Use only trusted development code and avoid concurrent writes to the same files.

For a development shell alongside a running deployment, omit `--service-ports`.

```sh
docker compose --profile dev run --rm astaps-dev
```

For a development server reachable from the host, stop `astaps-run` first or choose different host ports for the development command. Both services use the same application port variables. Running `docker compose --profile dev up` selects both pairs and can cause a port conflict.

```sh
ASTAPS_HTTP_PORT=18088 ASTAPS_GAME_PORT=32101 docker compose --profile dev run --service-ports --rm astaps-dev
```

Inside the shell, build with `./gradlew jar -PskipHandbook=1`. For the bundled development MongoDB, set both `databaseInfo.server.connectionUri` and `databaseInfo.game.connectionUri` to `mongodb://mongodb-dev:27017` in the checkout's `config.json`. This file persists on the host.

Gradle's user-home cache persists in `docker_volumes/astaps-dev/gradle-cache/` and handbook dependencies in `docker_volumes/astaps-dev/handbook-node-modules/`. Project outputs remain in the checkout. If `generateBuildMetadata` fails with Git exit code 128, rebuild the development image and reopen the shell. The image configures Git to trust the mounted checkout at `/workspace`.

```sh
docker compose --profile dev build astaps-dev
docker compose --profile dev run --rm astaps-dev
```
