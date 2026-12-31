"""Rejoin a disposable loopback AstaPS node without a second password login."""
from concurrent.futures import ThreadPoolExecutor
from contextlib import ExitStack, closing, contextmanager
import json
import re
import secrets
import shutil
import sqlite3
import ssl
import subprocess
import unittest

import system


class Reconnect(unittest.TestCase):
    def setUp(self):
        app = self.app = system.Native()
        self.addCleanup(app.doCleanups)
        app.setUp()
        app.seed_demo()
        # Keep the process under test alive while stopping only the server.
        self.nodes = ExitStack()
        self.addCleanup(self.nodes.close)

    def start(self, mode="HYBRID"):
        self.nodes.enter_context(self.app.running(mode))

    def safe(self, raw):
        self.assertFalse(any(v.encode() in raw for v in self.app.account.values()))
        secret = rb"[0-9a-fA-F]{64}|Authorization|token|accountId|enterSceneToken|nickname|signature|local\."
        self.assertFalse(re.search(secret, raw), "private content in client output")

    @contextmanager
    def client(self, edition="CN", transport="http", region="local", *, eof=False, failure=None):
        app = self.app
        args = [system.BINARY, "play", edition, region, system.HOST, str(app.web), str(app.game),
                app.account["username"], transport, "--json"]
        if transport == "https":
            args += ["--ca-file", app.root / "test.pem"]
        with ThreadPoolExecutor(max_workers=1) as pool, subprocess.Popen(
                args, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE) as proc:
            def send(line):
                if line is None:
                    proc.stdin.close()
                else:
                    proc.stdin.write((line + "\n").encode())
                    proc.stdin.flush()
                raw = pool.submit(proc.stdout.readline).result(timeout=25)
                self.safe(raw)
                self.assertTrue(raw)
                return json.loads(raw)

            def command(line, error=None):
                value = send(line)
                self.assertEqual(value.get("event"), "command", value)
                self.assertEqual(value["ok"], error is None, value)
                self.assertEqual(value.get("error"), error, value)
                return value

            try:
                ready = send(app.password)
                self.assertEqual(ready.get("event"), "ready", ready)
                self.assertEqual((ready["edition"], ready["transport"]), (edition, transport))
                yield command
                report = send("reconnect" if failure else None if eof else "quit")
                self.assertEqual(report["event"], "session", report)
                self.assertEqual(report.get("error"), failure, report)
                if failure:
                    self.assertFalse(report["ok"])
                else:
                    self.assertTrue(report["ok"] and report["sessionRevoked"] and report["connectionClosed"], report)
                self.assertEqual(proc.wait(timeout=15), int(bool(failure)))
                self.safe(proc.stderr.read())
                self.assertEqual(proc.stdout.read(), b"")
            finally:
                if proc.poll() is None:
                    proc.kill()

    def no_sessions(self):
        with closing(sqlite3.connect(self.app.root / "astaps.sqlite3")) as db:
            self.assertEqual(db.execute("SELECT COUNT(*) FROM sessions").fetchone()[0], 0)

    def test_http_restart_eof(self):
        app = self.app
        path = app.root / "rules.json"
        rules = json.loads(path.read_bytes())
        rules["dungeons"]["1"]["turnSeconds"] = 180
        path.write_text(json.dumps(rules), encoding="utf-8")
        self.start()
        with self.client(eof=True) as run:
            run("room.create 1 7")
            run("room.ready on")
            run("room.start")
            before = run("room.turn guard")
            resumed = run("reconnect")
            self.assertEqual((resumed["reconnect"], resumed["packets"], resumed["snapshotFrames"]),
                             ("resumed", 0, 7))
            self.assertEqual(resumed["room"], before["room"])
            self.assertNotIn("command", run("reconnect 7002", "INVALID_COMMAND"))
            self.nodes.close()
            self.assertTrue(run("daily.claim", "TRANSPORT_FAILED")["reconnectRequired"])
            run("room.turn basic", "RECONNECT_REQUIRED")
            self.assertTrue(run("reconnect", "TRANSPORT_FAILED")["reconnectRequired"])
            app.cli("give", "7001", "101", "1")
            changed = app.cli("player", "show", "7001")
            self.start()
            run("daily.claim", "RECONNECT_REQUIRED")
            restored = run("reconnect")
            self.assertEqual((restored["reconnect"], restored["packets"], restored["snapshotFrames"]),
                             ("rebuilt", 6, 7))
            self.assertEqual(restored["room"], before["room"])
            self.assertFalse(restored["roomSyncRequired"] or restored["reconnectRequired"])
            self.assertEqual(restored["version"], changed["version"])
            self.assertTrue(restored["syncRequired"])
            run("daily.claim", "SYNC_REQUIRED")
            self.assertEqual(app.cli("player", "show", "7001"), changed)
            self.assertFalse(run("sync")["syncRequired"])
            continued = run("room.turn basic")["room"]
            self.assertEqual(continued["fight"]["turn"], before["room"]["fight"]["turn"] + 1)
            run("room.leave")
            self.assertEqual(run("daily.claim")["version"], changed["version"] + 1)
            run("daily.claim", "DAILY_ALREADY_CLAIMED")
            # A healthy reconnect cannot clear a known CAS conflict either.
            app.cli("give", "7001", "101", "1")
            run("enter 1", "CONFLICT")
            self.assertTrue(run("reconnect")["syncRequired"])
            run("enter 1", "SYNC_REQUIRED")
            run("sync")
        self.no_sessions()

    def test_split_kcp_room_and_rotation(self):
        app = self.app
        app.config["server"]["dispatch"]["regions"] = [
            {"Name": name, "Title": name, "Ip": system.HOST, "Port": app.game} for name in ("east", "west")]
        app.config["native"].update(localKcp=True, clientRegions={"CN": ["east"], "OS": ["west"]})
        app.save()
        peer = {"username": "test-peer", "password": secrets.token_hex(18)}
        app.cli("account", "create", peer["username"], "7002", stdin=peer["password"])
        app.cli("player", "apply", "7002", "avatar.grant", stdin='{"avatarId":7}')
        with app.running("DISPATCH_ONLY"):
            self.start("GAME_ONLY")
            with self.client("OS", "kcp", "west", failure="UNAUTHORIZED") as run:
                prior = run("room.create 1 7 public")["room"]
                self.nodes.close()
                self.start("GAME_ONLY")
                self.assertTrue(run("start 1", "CONNECTION_REQUIRED")["reconnectRequired"])
                guest = app.call("/api/v1/login", peer)[2]["data"]["token"]
                join = {"action": "join", "roomId": prior["id"], "version": prior["version"], "args": {"avatarId": 7}}
                self.assertEqual(app.call("/api/v1/dungeons", join, token=guest, port=app.game)[0], 200)
                restored = run("reconnect")
                self.assertEqual((restored["reconnect"], restored["snapshotFrames"], restored["packets"]),
                                 ("rebuilt", 7, 6))
                self.assertTrue(restored["roomSyncRequired"])
                self.assertFalse(restored["syncRequired"])
                self.assertEqual(len(restored["room"]["members"]), 2)
                run("room.ready on", "ROOM_SYNC_REQUIRED")
                self.assertTrue(run("reconnect")["roomSyncRequired"])
                run("room.sync")
                run("room.ready on")
                self.assertEqual(run("start 1")["stories"]["1"], "active")
                newer = app.login()
            self.assertEqual(app.call("/api/v1/session", token=newer)[0], 200)
            for current in (guest, newer):
                self.assertEqual(app.call("/api/v1/session", token=current, method="DELETE")[0], 200)
            self.no_sessions()
            self.nodes.close()

    def test_expired_session(self):
        self.start()
        with self.client(failure="UNAUTHORIZED") as run:
            before = run("status")
            # Exercise the real server expiry check without keeping a live
            # socket idle for an hour. Never read or modify token material.
            with closing(sqlite3.connect(self.app.root / "astaps.sqlite3")) as db, db:
                db.execute("UPDATE sessions SET expires_at=1 WHERE uid=7001")
        self.assertEqual(self.app.cli("player", "show", "7001")["version"], before["version"])
        with closing(sqlite3.connect(self.app.root / "astaps.sqlite3")) as db:
            self.assertEqual(db.execute("SELECT expires_at FROM sessions").fetchall(), [(1,)])

    def test_region_reassigned(self):
        app = self.app
        self.start()
        with self.client(failure="REGION_UNAVAILABLE") as run:
            before = run("status")
            self.nodes.close()
            app.config["server"]["dispatch"]["regions"] = [
                {"Name": "other", "Title": "Other", "Ip": system.HOST, "Port": app.game}]
            app.config["native"]["clientRegions"] = {"CN": ["other"], "OS": ["other"]}
            app.save()
            self.start()
        self.assertEqual(app.cli("player", "show", "7001")["version"], before["version"])
        # A profile mismatch also forbids sending credentials for cleanup.
        # The test controls both configurations and removes its own session.
        replacement = app.login()
        self.assertEqual(app.call("/api/v1/session", token=replacement, method="DELETE")[0], 200)
        self.no_sessions()

    @unittest.skipUnless(shutil.which("openssl"), "temporary certificate requires OpenSSL CLI")
    def test_tls_rebuild(self):
        app = self.app
        subprocess.run(["openssl", "req", "-new", "-x509", "-newkey", "rsa:2048", "-nodes", "-days", "1",
                        "-subj", "/CN=private.test", "-addext", "subjectAltName=IP:127.0.0.1",
                        "-keyout", "test.key", "-out", "test.pem"], cwd=app.root,
                       capture_output=True, check=True, timeout=30)
        app.config["server"]["http"]["encryption"]["useEncryption"] = True
        app.config["native"].update(tlsCertificate="test.pem", tlsPrivateKey="test.key")
        app.save()
        app.context = ssl.create_default_context(cafile=str(app.root / "test.pem"))
        self.start()
        with self.client("OS", "https") as run:
            run("enter 1")
            prior = run("scene")
            self.nodes.close()
            self.start()
            restored = run("reconnect")
            self.assertEqual((restored["reconnect"], restored["version"]), ("rebuilt", prior["version"]))
            self.assertEqual(run("scene")["entities"], prior["entities"])
        self.no_sessions()


if __name__ == "__main__":
    unittest.main(verbosity=2)
