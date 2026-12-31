"""Measure a complete offline import of generated accounts into a new local database."""

from __future__ import annotations

import argparse
from contextlib import closing
import json
import os
from pathlib import Path
import shutil
import sqlite3
import subprocess
import tempfile
import time


def require(condition: bool, message: str):
    if not condition:
        raise RuntimeError(message)


def child_cpu() -> float:
    times = os.times()
    return times.children_user + times.children_system


def prepare(root: Path, count: int):
    directory = root / "export"
    directory.mkdir(mode=0o700)
    for collection in ("avatars", "items"):
        (directory / f"{collection}.jsonl").touch()
    with (directory / "accounts.jsonl").open("w", encoding="utf-8") as accounts, \
         (directory / "players.jsonl").open("w", encoding="utf-8") as players:
        for uid in range(1, count + 1):
            account = {"_id": uid, "username": f"import-{uid}", "reservedPlayerId": uid}
            player = {"_id": uid, "accountId": uid, "nickname": f"player-{uid}", "properties": {"10015": 11}}
            accounts.write(json.dumps(account) + "\n")
            players.write(json.dumps(player) + "\n")


def verify(path: Path, count: int) -> int | None:
    require(path.is_file(), "missing output database")
    with closing(sqlite3.connect(path.as_uri() + "?mode=ro", uri=True)) as database:
        require(database.execute("PRAGMA integrity_check").fetchall() == [("ok",)], "integrity check failed")
        require(not database.execute("PRAGMA foreign_key_check").fetchone(), "foreign key check failed")
        row = database.execute("""
            SELECT count(*), sum(disabled), count(DISTINCT salt), count(DISTINCT password_hash) FROM accounts
        """).fetchone()
        require(row == (count,) * 4, "expected distinct credentials and disabled accounts")
        require(database.execute("SELECT count(*) FROM sessions").fetchone() == (0,), "unexpected sessions")
        pending = None
        if any(r[1] == "password_pending" for r in database.execute("PRAGMA table_info(accounts)")):
            pending = database.execute("SELECT sum(password_pending) FROM accounts").fetchone()[0]
            require(pending == count, "pending password resets missing")
        cursor = database.execute("""
            SELECT a.uid, a.username, p.version, p.state FROM accounts AS a
            JOIN players AS p USING(uid) ORDER BY a.uid
        """)
        checked = 0
        for checked, (uid, name, revision, raw) in enumerate(cursor, 1):
            state = json.loads(raw)
            require((uid, name, revision) == (checked, f"import-{checked}", 1), "identity or revision mismatch")
            require(state["profile"]["nickname"] == f"player-{checked}", "profile mismatch")
            require(state["inventory"] == {"201": 11}, "balance mismatch")
        require(checked == count, "player count mismatch")
        return pending


def measure(binary: Path, root: Path, count: int) -> dict:
    prepare(root, count)
    argv = [binary, "--json", "migrate", "export", "new.db"]
    cpu = child_cpu()
    start = time.perf_counter()
    process = subprocess.run(argv, cwd=root, capture_output=True, check=True)
    elapsed = time.perf_counter() - start
    cpu = child_cpu() - cpu
    result = json.loads(process.stdout)
    require(result["ok"] and result["published"] and result["counts"]["accounts"] == count, "import failed")
    pending = verify(root / "new.db", count)
    report = {"accounts": count, "players": count, "seconds": round(elapsed, 6),
              "pendingResets": pending, "verified": True}
    if os.name == "posix":
        report["cpuSeconds"] = round(cpu, 3)
    return report


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", help="path to an astaps executable")
    parser.add_argument("--accounts", type=int, default=1000, help="1 to 25000 generated accounts and player records")
    options = parser.parse_args()
    if not 1 <= options.accounts <= 25000:
        parser.error("choose 1 to 25000 accounts")
    binary = Path(shutil.which(options.binary) or options.binary).resolve(strict=True)
    with tempfile.TemporaryDirectory(prefix="astaps-migrate-") as temp:
        print(json.dumps(measure(binary, Path(temp).resolve(), options.accounts), indent=2))


if __name__ == "__main__":
    main()
