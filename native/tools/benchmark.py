"""Exercise only a new loopback instance and disposable, independent player accounts."""
import argparse
import concurrent.futures
import http.client
import json
import math
import os
from pathlib import Path
import platform
import secrets
import shutil
import socket
import statistics
import struct
import subprocess
import tempfile
import threading
import time

HOST = "127.0.0.1"
PING = bytes.fromhex("45671ef10002000000041839600b682589ab")


def require(test, message):
    if not test:
        raise RuntimeError(message)


def ports():
    with socket.socket() as dispatch, socket.socket() as game:
        for sock in [dispatch, game]:
            sock.bind((HOST, 0))
            sock.listen()
        return dispatch.getsockname()[1], game.getsockname()[1]


def call(connection, path, headers=None, data=None):
    sent = dict(headers or {})
    if isinstance(data, dict):
        sent["Content-Type"] = "application/json"
        data = json.dumps(data).encode("utf-8")
    elif data is not None:
        sent["Content-Type"] = "application/octet-stream"
    connection.request("GET" if data is None else "POST", path, data, sent)
    response = connection.getresponse()
    body = response.read()
    require(response.status == 200, f"{path} returned HTTP {response.status}")
    return response, body


def ready(server, port):
    end = time.monotonic() + 45
    while time.monotonic() < end and server.poll() is None:
        conn = http.client.HTTPConnection(HOST, port, timeout=2)
        try:
            conn.request("GET", "/health/ready")
            response = conn.getresponse()
            if response.status == 200 and json.loads(response.read()).get("reason") == "READY":
                return
        except OSError:
            pass
        finally:
            conn.close()
        time.sleep(0.01)
    raise RuntimeError("temporary server did not become ready")


def summarize(latencies, elapsed):
    ms = sorted(x / 1_000_000 for x in latencies)
    result = {"requests": len(ms), "elapsedSeconds": round(elapsed, 4),
              "requestsPerSecond": round(len(ms) / elapsed, 1), "meanMs": round(statistics.mean(ms), 3)}
    for percentile in [50, 95, 99]:
        result[f"p{percentile}Ms"] = round(ms[math.ceil(len(ms) * percentile / 100) - 1], 3)
    return result


def measure(port, credentials, repetitions, warmup, scenario):
    # A separate player for every producer avoids measuring expected CAS failures.
    clocks = []
    gate = threading.Barrier(len(credentials), action=lambda: clocks.append(time.perf_counter()), timeout=60)

    def producer(token):
        auth = {"Authorization": "Bearer " + token}
        conn = http.client.HTTPConnection(HOST, port, timeout=15)
        samples = []
        try:
            for index in range(warmup + repetitions):
                if index == warmup:
                    gate.wait()
                start = time.perf_counter_ns()
                if scenario == "ping":
                    _, body = call(conn, "/api/v1/packet", auth, PING)
                    begin, opcode, head, size = struct.unpack_from(">HHHI", body)
                    require((begin, opcode, len(body), body[-2:]) == (0x4567, 25922, 12 + head + size, b"\x89\xab"),
                            "bad PingRsp frame")
                elif scenario == "read":
                    response, body = call(conn, "/api/v1/player", auth)
                    require(response.getheader("ETag") == '"0"' and json.loads(body)["data"]["version"] == 0,
                            "unexpected initial revision")
                else:
                    extra = {**auth, "If-Match": f'"{index}"'}
                    action = {"action": "profile.update", "args": {"signature": f"benchmark-{index}"}}
                    response, body = call(conn, "/api/v1/actions", extra, action)
                    require(response.getheader("ETag") == f'"{index + 1}"'
                            and json.loads(body)["data"]["version"] == index + 1, "wrong revision after write")
                samples.append(time.perf_counter_ns() - start)
            return samples[warmup:], time.perf_counter()
        except BaseException:
            gate.abort()
            raise
        finally:
            conn.close()

    with concurrent.futures.ThreadPoolExecutor(max_workers=len(credentials)) as pool:
        results = list(pool.map(producer, credentials))
    return summarize([sample for row, _ in results for sample in row], max(end for _, end in results) - clocks[0])


def run(binary, root, options):
    def cli(*args, password=""):
        process = subprocess.run([binary, *args, "--json"], cwd=root, capture_output=True,
                                 input=password.encode("utf-8"), timeout=45)
        require(process.returncode == 0, f"operator command {args[0]} failed")
        return json.loads(process.stdout)

    cli("--init-config")
    path = root / "config.json"
    config = json.loads(path.read_bytes())
    dispatch, game = ports()
    for name, port in [("http", dispatch), ("game", game)]:
        config["server"][name].update(bindAddress=HOST, bindPort=port)
    config["native"]["workers"] = options.clients
    path.write_text(json.dumps(config), encoding="utf-8")
    accounts = []
    for n in range(options.clients):
        name, password = f"bench-{n}", secrets.token_hex(20)
        cli("account", "create", name, str(7001 + n), password=password + "\n")
        accounts.append({"username": name, "password": password})
    mode = cli("journal", options.journal)
    require(mode["journal"] == options.journal, "unexpected journal mode")
    report = {"server": cli("--version"), "journal": mode["journal"], "os": platform.system(), "architecture": platform.machine(),
              "clients": options.clients, "workersPerPort": options.clients, "warmupPerClient": options.warmup}
    t0 = time.perf_counter()
    server = subprocess.Popen([binary, "serve"], cwd=root, stdin=subprocess.DEVNULL,
                              stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    try:
        ready(server, game)
        ready(server, dispatch)
        report["readyMs"] = round(1000 * (time.perf_counter() - t0), 1)
        credentials = []
        for account in accounts:
            connection = http.client.HTTPConnection(HOST, dispatch, timeout=15)
            try:
                _, body = call(connection, "/api/v1/login", data=account)
                credentials.append(json.loads(body)["data"]["token"])
            finally:
                connection.close()
        for scenario in ("read", "ping", "write"):
            report[scenario] = measure(game, credentials, options.requests, options.warmup, scenario)
        proc = Path("/proc") / str(server.pid) / "status"
        if platform.system() == "Linux" and proc.exists():
            for line in proc.read_text().splitlines():
                if line.startswith("VmHWM:"):
                    report["peakRssKiB"] = int(line.split()[1])
    finally:
        server.terminate()
        try:
            server.wait(15)
        except subprocess.TimeoutExpired:
            server.kill()
            server.wait()
            raise
    if os.name == "posix":
        require(server.returncode == 0, "server did not shut down cleanly")
    count = options.requests + options.warmup
    for n in range(options.clients):
        record = cli("player", "show", str(7001 + n))
        require(record["version"] == count and record["state"]["profile"]["signature"] == f"benchmark-{count - 1}",
                "saved revision or final value did not survive shutdown")
    require(cli("check-db")["ok"], "database check failed")
    report["verifiedWritesIncludingWarmup"] = options.clients * count
    return report


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", help="path to the astaps executable")
    parser.add_argument("--journal", choices=["delete", "wal"], default="delete", help="SQLite journal for the temporary DB")
    parser.add_argument("--clients", type=int, default=4, help="concurrent clients, 1 to 12")
    parser.add_argument("--requests", type=int, default=250, help="measured requests per client and scenario")
    parser.add_argument("--warmup", type=int, default=10, help="unmeasured requests before each scenario")
    opts = parser.parse_args()
    if not (1 <= opts.clients <= 12 and 1 <= opts.requests <= 100000 and 0 <= opts.warmup <= 1000):
        parser.error("use 1..12 clients, 1..100000 requests and 0..1000 warmup requests")
    binary = Path(shutil.which(opts.binary) or opts.binary).resolve(strict=True)
    with tempfile.TemporaryDirectory(prefix="astaps-bench-") as temp:
        print(json.dumps(run(binary, Path(temp), opts), indent=2))


if __name__ == "__main__":
    main()
