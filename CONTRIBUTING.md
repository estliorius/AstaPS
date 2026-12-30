# Contributing to AstaPS

Thanks for your interest in contributing to **AstaPS**! Bug reports, documentation improvements, and pull requests are all welcome.

> 欢迎提交 Issue、文档改进与 Pull Request！如果问题是关于一键启动器（自动下载、本地 MongoDB 启动或客户端补丁恢复），请前往 [AstaLauncher](https://github.com/MeChen618/AstaLauncher/issues) 仓库提交。

## Prerequisites / 环境要求

- **JDK 21** (`java -version` and `javac -version` must both report Java 21)
- **MongoDB 7.0.x (LTS)** for running the full server locally (unit tests without the `integration` tag run standalone without MongoDB or `resources/`)
- Optional: **Docker Compose** (see [`docs/docker.md`](docs/docker.md))

## Building & Testing / 构建与测试

The wrapper is executable on Linux and macOS. On Windows, use `.\gradlew.bat` for the same tasks.

```sh
# Build server JAR (Linux / macOS)
./gradlew jar -PskipHandbook=1

# Build server JAR (Windows PowerShell / CMD)
.\gradlew.bat jar -PskipHandbook=1

# Run standalone unit tests (no MongoDB or resources/ required)
./gradlew test checkArchitecture persistenceTest verifyServerJar -PexcludeTags=integration -PskipHandbook=1

# Compile and test just the six modules and check dependency directions
./gradlew checkArchitecture

# Package and test the portable ZIP with its launchers and CLI
./gradlew :distZip -PskipHandbook=1
python3 -B tools/smoke-distribution.py

# Select one test in its owning project
./gradlew :persistence:test --tests "emu.grasscutter.database.DatabaseWriterManagerTest"
./gradlew :test --tests "emu.grasscutter.config.ConfigFileTest" -PexcludeTags=integration

# Optional Python 3.10+ checks, using only the standard library
python3 -B -m unittest discover -s tools/astactl/tests -v
python3 -B tools/smoke-offline.py
```

See [architecture and ownership](docs/architecture.md) for module responsibilities. Keep dependencies directed from the application to its libraries. Within the six libraries, only `:configuration` may depend on `:runtime` and `:data-io`. The direct production dependencies in `gradle/library.gradle` also keep `:runtime`, `:telemetry` and `:persistence` JDK-only. Run `./gradlew :javadocJar :sourcesJar` to check the combined API documentation and sources. Put pure tests in the module that owns the code. The existing root contains tests that need application adapters.

On Linux with Docker and `JAVA_HOME` set to a standalone JDK 21, run `tools/smoke-dispatch.sh` after building the JAR. This starts two temporary MongoDB instances inside a network-isolated container. It checks failed binding, readiness and metrics, database outage and recovery, configuration migration, two normal boots and SIGTERM.

The standalone task uses `build/standalone-test`. It copies the source and table fixtures needed by the suite and removes files left by prior runs. Use `-PuseLocalTestData` only when you deliberately want the test process to use the checkout's configuration and resources. An unfiltered `test` also runs the external server tests from the checkout and needs a configured server. The `persistenceTest` task runs each class that replaces the global datastore in a separate JVM. The `verifyServerJar` task checks the final executable against the actual dependency classes, service providers and license notices.

To run the optional MongoDB tests, reserve local ports 27017 and 27018 for a disposable instance. The tests create and drop uniquely named databases. Use a separate, empty database server. The following example uses a shell with `trap` support.

```sh
(
  set -eu
  container=$(docker run --rm -d --tmpfs /data/db \
    -p 127.0.0.1:27017:27017 -p 127.0.0.1:27018:27017 mongo:7.0)
  trap 'docker stop "$container" >/dev/null' EXIT
  for attempt in $(seq 1 30); do
    if docker exec "$container" mongosh --quiet --eval 'db.runCommand({ping:1})' >/dev/null 2>&1; then
      ./gradlew mongoTest -PskipHandbook=1
      exit 0
    fi
    sleep 1
  done
  exit 1
)
```

- Always pass `-PskipHandbook=1` unless you are specifically working on the handbook build.
- Do **not** run `./gradlew spotlessApply` globally on unrelated files — keep formatting changes scoped to the files you actually touch.

## Performance checks

After building both revisions, run `java -XX:ActiveProcessorCount=2 -Xms256m -Xmx256m -cp <server.jar> tools/benchmarks/TsvBenchmark.java` from the updated checkout. The benchmark verifies 20,000 rows after every parse. To measure managed queue overhead, replace the source path with `tools/benchmarks/ExecutorBenchmark.java`. It runs 100,000 tiny tasks and measures the producer and worker separately. Compare the median of seven runs after three warmups. Total JVM allocation includes worker threads. It cannot predict peak memory, player capacity or full-server throughput. See [the measurements and upgrade notes](docs/server-optimization.md).

## Pull Request Guidelines / PR 规范

1. Branch from the latest `main` and keep each PR focused on a single issue or coherent feature.
2. Add or update JUnit Jupiter regression tests for bug fixes and behavioral changes whenever possible.
3. Verify your changes compile and pass relevant tests locally before opening a PR.
4. Never commit generated runtime files or local assets (`config.json`, `resources/`, `logs/`, `grasscutter-*.jar`).
5. Reference related issues in the PR description (e.g., `Fixes #123` or `Refs #123`).

## Reporting Bugs / 提交问题

- Use the [Issue Templates](https://github.com/MeChen618/AstaPS/issues/new/choose) and include your OS, Java version, MongoDB version, client version (`OS 7.3.0` / `CN 7.3.0`), and server commit/release.
- For **build failures**, paste the console output from `FAILURE: Build failed with an exception` through the first `error:` / `Caused by:` line (run `.\gradlew.bat jar -PskipHandbook=1 --stacktrace` if needed). `build/reports/problems/problems-report.html` alone is usually not sufficient.
- For **security vulnerabilities**, follow [`SECURITY.md`](SECURITY.md) instead of opening a public issue.

## Licensing / 许可协议

By contributing to AstaPS, you agree that your contributions will be licensed under the **GNU General Public License v3.0** ([`LICENSE`](LICENSE)).
