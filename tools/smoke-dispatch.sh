#!/usr/bin/env bash
# Uses the built server and a Linux JDK. Nothing is published on the host.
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
    --entrypoint /usr/bin/timeout mongo:7.0 300 bash -seu <<'SMOKE'
mkdir -p db resources/BinOutput resources/ExcelBinOutput
mongod --dbpath /tmp/db --bind_ip 127.0.0.1 --quiet --logpath /tmp/mongo.log --fork
cat > config.json <<'CONFIG'
{
  "version": 17,
  "customFixture": {"keep": "settings-sentinel"},
  "databaseInfo": {
    "server": {"connectionUri": "mongodb://127.0.0.1:27017", "collection": "test_dispatch"},
    "game": {"connectionUri": "mongodb://127.0.0.1:27017", "collection": "test_server"}
  },
  "server": {
    "dispatch": {"regions": [{"Name": "local", "Title": "Local test", "Ip": "127.0.0.1", "Port": 22101}]},
    "http": {"bindAddress": "127.0.0.1", "bindPort": 18088, "encryption": {"useEncryption": false}},
    "game": {"enableConsole": false, "watchdog": {"enableAutoRestart": false, "enableDatabaseMonitor": false}}
  }
}
CONFIG

status_ok() {
    (
        exec 3<>/dev/tcp/127.0.0.1/18088 || exit 1
        printf 'GET /api/status HTTP/1.1\r\nHost: localhost\r\nConnection: close\r\n\r\n' >&3
        cat <&3
    ) > response.txt 2>/dev/null &&
    grep -q '^HTTP/1.1 200 OK' response.txt &&
    grep -Eq '"retcode" *: *0' response.txt &&
    grep -q '"threadPools"' response.txt
}

fail() {
    echo "$1" >&2
    tail -40 boot.log >&2
    exit 1
}

for pass in 1 2; do
    /jdk/bin/java -Xmx1536m -XX:ActiveProcessorCount=2 -jar /server.jar \
        -dispatch -noconsole >boot.log 2>&1 &
    pid=$!
    for attempt in {1..120}; do
        kill -0 "$pid" 2>/dev/null || fail "Premature exit"
        if status_ok; then break; fi
        sleep 1
    done
    status_ok || fail "No healthy /api/status response"
    kill -TERM "$pid"
    for attempt in {1..20}; do
        if ! kill -0 "$pid" 2>/dev/null; then break; fi
        sleep 1
    done
    if kill -0 "$pid" 2>/dev/null; then fail "Shutdown timed out"; fi
    result=0
    wait "$pid" || result=$?
    case "$result" in 0|143) ;; *) fail "Unexpected exit code $result" ;; esac
    if grep -Eq 'ResourceLoader|ERROR|Exception in thread|shutdown incomplete' boot.log; then
        fail "Unexpected resource load or server error"
    fi
    grep -Eq '"version"[[:space:]]*:[[:space:]]*18' config.json
    grep -q 'settings-sentinel' config.json
    if test "$pass" = 1; then
        sha256sum config.json > config-checksum
    else
        sha256sum -c config-checksum
    fi
    echo "Dispatch-only boot $pass, status, config migration and shutdown passed"
done
SMOKE
