#!/usr/bin/env bash
# Requires a built server and a Linux JDK. All data stays in a private tmpfs.
set -euo pipefail
cd "$(dirname "$0")/.."
jar="${1:-grasscutter-7.3.0.jar}"
: "${JAVA_HOME:?Set JAVA_HOME to a standalone Linux JDK 21 installation}"
test -x "$JAVA_HOME/bin/java" && test -f "$jar" || {
    echo "Build the server JAR and check JAVA_HOME before running this test." >&2
    exit 1
}

docker run --rm -i --network none --read-only --user "$(id -u):$(id -g)" \
    --tmpfs /tmp:rw,nosuid,size=1536m,mode=1777 --workdir /tmp --env HOME=/tmp \
    --mount "type=bind,source=$(realpath "$JAVA_HOME"),target=/jdk,readonly" \
    --mount "type=bind,source=$(realpath "$jar"),target=/server.jar,readonly" \
    --entrypoint /usr/bin/timeout mongo:7.0 --kill-after=10s 360s bash -seu <<'SMOKE'
set -o pipefail
mkdir db accounts
start_accounts() {
    mongod --dbpath /tmp/accounts --port 27018 --bind_ip 127.0.0.1 --quiet \
        --logpath /tmp/accounts.log --logappend --pidfilepath /tmp/account.pid --fork
}
start_accounts
mongod --dbpath /tmp/db --bind_ip 127.0.0.1 --quiet --logpath /tmp/mongo.log --fork
cat > config.json <<'CONFIG'
{
  "version": 17,
  "customFixture": {"keep": "settings-sentinel"},
  "databaseInfo": {
    "server": {"connectionUri": "mongodb://127.0.0.1:27018/?serverSelectionTimeoutMS=2000&connectTimeoutMS=1200&heartbeatFrequencyMS=1000", "collection": "test_dispatch"},
    "game": {"connectionUri": "mongodb://127.0.0.1:27017", "collection": "test_server"}
  },
  "server": {
    "dispatch": {
      "bindAddress": "127.0.0.1", "bindPort": 18111,
      "regions": [{"Name": "local", "Title": "Local test", "Ip": "127.0.0.1", "Port": 22101}]
    },
    "http": {"bindAddress": "127.0.0.1", "bindPort": 18088, "encryption": {"useEncryption": false}},
    "game": {"enableConsole": false, "watchdog": {"enableAutoRestart": false, "enableDatabaseMonitor": true, "databaseCheckIntervalSeconds": 2}}
  }
}
CONFIG

request() {
    timeout 4s bash -ec '
        exec 3<>/dev/tcp/127.0.0.1/18088
        printf "GET %s HTTP/1.1\r\nHost: localhost\r\nConnection: close\r\n%s\r\n" "$1" "$2" >&3
        cat <&3
    ' bash "$1" "${3:-}" >response.txt 2>/dev/null &&
    grep -q "^HTTP/1.1 $2 " response.txt
}

ready() {
    request /health/ready 200 &&
    grep -q '"status":"UP"' response.txt &&
    grep -q '"reason":"READY"' response.txt
}

fail() {
    echo "$1" >&2
    tail -40 boot.log >&2
    exit 1
}

java=(/jdk/bin/java -Xmx1536m -XX:ActiveProcessorCount=2)

# The WebSocket listener binds asynchronously, after HTTP. Force a bind failure
# with our own MongoDB port, then verify a clean restart on the same HTTP port.
cp config.json original.json
sed -i 's/"bindPort": 18111/"bindPort": 27017/' config.json
result=0
timeout --kill-after=5s 90s "${java[@]}" -jar /server.jar -dispatch -noconsole >boot.log 2>&1 || result=$?
if test "$result" != 1 || ! grep -q 'Server failed during HTTP_LISTENERS' boot.log ||
    grep -q 'Server ready' boot.log; then
    fail "Bind failure did not abort startup"
fi
mv original.json config.json
echo "An occupied dispatch port prevented readiness and exited promptly"

for pass in 1 2; do
    opts=()
    if test "$pass" = 2; then opts+=(-Dastaps.metrics.enabled=true); fi
    "${java[@]}" "${opts[@]}" -jar /server.jar -dispatch -noconsole >boot.log 2>&1 &
    pid=$!
    for attempt in {1..100}; do
        kill -0 "$pid" 2>/dev/null || fail "Premature exit"
        if ready; then break; fi
        sleep 1
    done
    ready || fail "No healthy readiness probe"
    request /health/live 200 && grep -q '"reason":"LIVE"' response.txt || fail "Liveness failed"
    request /api/status 200 && grep -Eq '"retcode" *: *0' response.txt &&
        grep -q '"threadPools"' response.txt && grep -Eq '"phase" *: *"READY"' response.txt &&
        grep -Eq '"step" *: *"ENABLE_PLUGINS"' response.txt && grep -q '"startupMillis"' response.txt ||
        fail "Status API regression"
    if test "$pass" = 1; then
        request /metrics 403 || fail "Default metrics policy"
    else
        request /metrics 200 && grep -Eq '^astaps_ready 1' response.txt &&
            grep -q '^astaps_process_uptime_seconds ' response.txt || fail "Missing process metrics"
        request /metrics 403 $'X-Forwarded-For: 127.0.0.1\r\n' || fail "Forwarded metrics request"
    fi
    if test "$pass" = 2; then
        # The game store remains healthy. Detect the separate account-store outage,
        # keep liveness, then recover in this same JVM without reopening listeners.
        kill -TERM "$(cat /tmp/account.pid)"
        for attempt in {1..35}; do
            if request /health/ready 503 && grep -q '"reason":"DATABASE_DOWN"' response.txt; then break; fi
            sleep 1
        done
        request /health/ready 503 && grep -q '"reason":"DATABASE_DOWN"' response.txt ||
            fail "Account database outage went unnoticed"
        request /health/live 200 && grep -q '"reason":"LIVE"' response.txt ||
            fail "Dependency failure must not fail liveness"
        request /metrics 200 && grep -q '^astaps_database_down 1' response.txt &&
            grep -q '^astaps_ready 0' response.txt || fail "Missing outage metrics"
        start_accounts
        for attempt in {1..35}; do
            if ready; then break; fi
            sleep 1
        done
        ready || fail "Account database did not recover"
        request /metrics 200 && grep -q '^astaps_database_down 0' response.txt ||
            fail "Stale outage metrics after recovery"
        echo "Account store outage and recovery passed"
    fi
    kill -TERM "$pid"
    for attempt in {1..20}; do
        if ! kill -0 "$pid" 2>/dev/null; then break; fi
        sleep 1
    done
    if kill -0 "$pid" 2>/dev/null; then fail "Shutdown timed out"; fi
    result=0
    wait "$pid" || result=$?
    case "$result" in 0|143) ;; *) fail "Unexpected exit code $result" ;; esac
    if test "$pass" = 2; then
        sed -E '/\[Watchdog\] Database (unreachable|is still unreachable)/d' boot.log >unexpected.log
    else
        cp boot.log unexpected.log
    fi
    if grep -Eq 'ResourceLoader|ERROR|Exception in thread|shutdown incomplete' unexpected.log; then
        fail "Unexpected resource load or server error"
    fi
    grep -q "Server shutdown complete" boot.log || fail "No completed lifecycle shutdown"
    if test -e resources; then fail "Dispatch-only boot created game resources"; fi
    grep -Eq '"version"[[:space:]]*:[[:space:]]*18' config.json
    grep -q 'settings-sentinel' config.json
    if test "$pass" = 1; then
        sha256sum config.json >config-checksum
    else
        sha256sum -c config-checksum
    fi
    echo "Dispatch-only boot $pass, probes, metrics policy, configuration and SIGTERM passed"
done
SMOKE
