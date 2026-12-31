"""Exercise transactional recovery. Use only with the supplied AstaPS native source tree and binary.
Run with python3 -B native/tests/durability.py /path/to/astaps on Linux.
Only temporary accounts, temporary SQLite files and private loopback instances are used.
"""
from concurrent.futures import ThreadPoolExecutor
from contextlib import closing
import http.client
import json
import os
import sqlite3
import subprocess
import sys
import threading
import time

if os.name != "posix" or len(sys.argv) != 2 or not __debug__:
    raise SystemExit(__doc__)

# Reuse the disposable CLI, HTTP and configuration helpers.
import system

INITIAL = 1000000
PAYLOAD = {"actions": [
    {"action": "craft", "args": {"id": 1}},
    {"action": "craft", "args": {"id": 2}}
]}


def check_record(version, state):
    assert 1 <= version <= INITIAL
    assert state["inventory"].get("42", 0) == INITIAL - version + 1
    assert "43" not in state["inventory"]
    assert state["inventory"].get("44", 0) == version - 1
    return version


def run_mode(mode):
    app = system.Native()
    ready_process = None

    def start():
        nonlocal ready_process
        ready_process = subprocess.Popen(
            [system.BINARY, "serve"], cwd=app.root, stdin=subprocess.DEVNULL,
            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        stop = time.monotonic() + 60
        while time.monotonic() < stop and ready_process.poll() is None:
            try:
                if app.call("/health/ready")[0] == 200:
                    return
            except OSError:
                pass
            time.sleep(.04)
        raise RuntimeError("temporary server did not start")

    try:
        app.setUp()
        app.config["native"]["rules"] = "test.json"
        app.save()
        (app.root / "test.json").write_text(json.dumps({"economy": {"recipes": {
            "1": {"cost": {"42": 1}, "items": {"43": 1}},
            "2": {"cost": {"43": 1}, "items": {"44": 1}}
        }}}))
        app.create_user()
        app.cli("give", "7001", "42", str(INITIAL))
        assert app.cli("journal", mode)["journal"] == mode
        start()
        token = app.login()

        def submit(version):
            status, _, response = app.call("/api/v1/actions/batch", dict(PAYLOAD, version=version), token=token)
            if status == 409:
                return None
            assert status == 200, (status, response.get("error"))
            record = response["data"]
            assert record["version"] == version + 1
            return check_record(record["version"], record["state"])

        def saved():
            record = app.cli("player", "show", "7001")
            return check_record(record["version"], record["state"])

        revision = 1
        with ThreadPoolExecutor(max_workers=8) as pool:
            for _ in range(8):
                results = list(pool.map(submit, [revision] * 8))
                assert results.count(None) == 7 and results.count(revision + 1) == 1
                revision += 1
            assert saved() == revision

        stats = []
        for attempt in range(3):
            gate, stopping = threading.Event(), threading.Event()

            def writes(initial_version):
                v = initial_version
                try:
                    while v < initial_version + 5000:
                        v = submit(v)
                        assert v is not None
                        if v >= initial_version + 12:
                            gate.set()
                except (OSError, http.client.HTTPException):
                    if not stopping.is_set():
                        raise
                return v

            with ThreadPoolExecutor(max_workers=1) as pool:
                job = pool.submit(writes, revision)
                try:
                    assert gate.wait(timeout=30) or job.result(timeout=10) > revision
                    path = f"online-{attempt}.db"
                    assert app.cli("backup", path)["ok"]
                finally:
                    stopping.set()
                    ready_process.kill()
                    assert ready_process.wait(timeout=20) < 0
                confirmed = job.result(timeout=10)

            assert app.cli("check-db")["ok"]
            recovered = saved()
            assert confirmed <= recovered <= confirmed + 1
            assert app.cli("verify-backup", path)["ok"]
            dest = f"restored-{attempt}.db"
            assert app.cli("restore", path, dest)["ok"]
            with closing(sqlite3.connect((app.root / dest).as_uri() + "?mode=ro", uri=True)) as db:
                assert db.execute("SELECT count(*) FROM sessions").fetchone()[0] == 0
                v, data = db.execute("SELECT version,state FROM players WHERE uid=7001").fetchone()
                assert revision < check_record(v, json.loads(data)) <= recovered
            start()
            assert app.call("/api/v1/session", token=token)[0] == 200
            # Reuse exactly the original precondition for an in-flight operation.
            # It either commits once now or conflicts with its earlier commit.
            retry = submit(confirmed)
            assert retry == (None if recovered == confirmed + 1 else confirmed + 1)
            assert submit(confirmed) is None
            revision = saved()
            assert revision == confirmed + 1
            stats.append({"lastAcknowledgedVersion": confirmed, "recoveredVersion": recovered,
                          "onlineBackupVersion": v, "afterRetry": revision})
        ready_process.terminate()
        assert ready_process.wait(timeout=20) == 0
        assert saved() == revision
        return {"journal": mode, "conflictingWrites": 56, "acceptedCompetingWrites": 8,
                "forcedRestarts": stats, "balancesVerified": True}
    finally:
        if ready_process is not None and ready_process.poll() is None:
            ready_process.kill()
            ready_process.wait(timeout=15)
        app.doCleanups()


if __name__ == "__main__":
    print(json.dumps([run_mode("delete"), run_mode("wal")], indent=2))
