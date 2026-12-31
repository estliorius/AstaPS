"""Run the C++ diagnostic against disposable local AstaPS nodes."""
from concurrent.futures import ThreadPoolExecutor
from contextlib import closing
import json
import shutil
import sqlite3
import ssl
import subprocess
import unittest

import system


class Probe(unittest.TestCase):
    def setUp(self):
        self.app = system.Native()
        self.addCleanup(self.app.doCleanups)
        self.app.setUp()

    def probe(self, edition="CN", region="local", transport=None, *, host=system.HOST,
              game=None, password=None, failure=None, ca=None, game_host=None, **cleanup):
        app = self.app
        args = ["probe", edition, region, host, str(app.web), str(game or app.game),
                app.account["username"]]
        if transport:
            args.append(transport)
        if ca:
            args.extend(["--ca-file", str(ca)])
        if game_host:
            args.extend(["--game-host", game_host])
        report = app.cli(*args, stdin=(password or app.password) + "\n", code=int(bool(failure)))
        # Check the entire report so credentials, raw responses and player fields cannot slip in.
        expected = {"application": "io.xiaohua.astaps", "transport": transport or "http",
                    "ok": not failure}
        if failure:
            stage, error = failure
            expected.update(stage=stage, error=error, **cleanup)
            if stage != "input":
                expected["edition"] = edition
        else:
            expected.update(edition=edition, packets=5, phase="ready", snapshotFrames=7,
                            connectionClosed=True, sessionRevoked=True)
        self.assertEqual(report, expected)

    def assert_no_sessions(self):
        with closing(sqlite3.connect(self.app.root / "astaps.sqlite3")) as db:
            self.assertEqual(db.execute("SELECT COUNT(*) FROM sessions").fetchone()[0], 0)

    def client(self, edition="CN", region="local", transport="http", host=system.HOST, ca=None):
        app = self.app
        args = [system.BINARY, "play", edition, region, host, str(app.web), str(app.game),
                app.account["username"], transport, "--json"]
        if ca:
            args.extend(["--ca-file", str(ca)])
        return args

    def safe(self, output):
        for private in (self.app.password, self.app.account["username"], "enterSceneToken", "accountId",
                        "Authorization", "nickname", "signature", "mail", "token"):
            self.assertNotIn(private.encode(), output)
        self.assertNotRegex(output, rb"[0-9a-fA-F]{64}")

    def script(self, commands, *, code=0, **options):
        body = (self.app.password + "\n" + commands).encode()
        result = subprocess.run(self.client(**options), input=body, capture_output=True, timeout=45)
        self.safe(result.stdout)
        self.safe(result.stderr)
        self.assertEqual(result.returncode, code, result.stdout[-500:])
        return [json.loads(line) for line in result.stdout.splitlines()]

    def test_invalid_target(self):
        for host in ("0.0.0.0", "localhost"):
            self.probe(host=host, failure=("input", "LOOPBACK_REQUIRED"))
        for host in ("https://localhost", "127.01.0.1", "127.0.0.1:8088", "0.0.0.256", "a..b",
                     "a@b", "user:pass@machine", "h/", "a?", "x" * 64, "localhost.", "-a", "a-"):
            # A leading dash is a command-line option rather than a positional argument.
            if not host.startswith("-"):
                self.probe(host=host, transport="https", failure=("input", "INVALID_HOST"))
            self.probe(game_host=host if host != "-a" else "example.-a", transport="https",
                       failure=("input", "INVALID_HOST"))
        self.probe(game=65536, failure=("input", "INVALID_PORT"))
        self.probe(edition="XX", failure=("input", "INVALID_PROFILE"))
        self.assertEqual(self.script("start 1\n", host="localhost", code=1)[0]["error"], "LOOPBACK_REQUIRED")
        self.assertFalse((self.app.root / "astaps.sqlite3").exists())

    def test_http_demo(self):
        app = self.app
        app.seed_demo()
        before = app.cli("player", "show", "7001")
        with app.running():
            old = app.login()
            self.probe(game=app.web, failure=("discovery", "REGION_MISMATCH"))
            self.probe(transport="kcp", failure=("discovery", "KCP_UNAVAILABLE"))
            self.probe(password=app.password + "-", failure=("login", "UNAUTHORIZED"))
            self.assertEqual(app.call("/api/v1/session", token=old)[0], 200)
            self.probe()
            self.assertEqual(app.call("/api/v1/session", token=old)[0], 401)
        self.assert_no_sessions()
        self.assertEqual(app.cli("player", "show", "7001"), before)

    @unittest.skipUnless(shutil.which("openssl"), "OpenSSL CLI needed for temporary test certificates")
    def test_https_profiles(self):
        app = self.app

        def certificate(name, san):
            subprocess.run(["openssl", "req", "-new", "-x509", "-newkey", "rsa:2048", "-nodes",
                            "-days", "1", "-subj", "/CN=private.test", "-addext", "subjectAltName=" + san,
                            "-keyout", name + ".key", "-out", name + ".pem"], cwd=app.root,
                           capture_output=True, check=True, timeout=25)

        certificate("server", "IP:127.0.0.1,DNS:localhost")
        certificate("wrong-host", "IP:127.0.0.1,DNS:private.test")
        app.config["server"]["http"]["encryption"]["useEncryption"] = True
        app.config["native"].update(tlsCertificate="server.pem", tlsPrivateKey="server.key")
        app.config["server"]["dispatch"]["regions"] = [
            {"Name": "east", "Title": "East", "Ip": system.HOST, "Port": app.game},
            {"Name": "west", "Title": "West", "Ip": "localhost", "Port": app.game}]
        app.config["native"]["clientRegions"] = {"CN": ["east"], "OS": ["west"]}
        app.save()
        app.context = ssl.create_default_context(cafile=str(app.root / "server.pem"))
        app.create_user()
        with app.running("DISPATCH_ONLY"), app.running("GAME_ONLY"):
            self.probe("CN", "east", "https", failure=("discovery", "TRANSPORT_FAILED"))
            self.probe("CN", "east", "https", ca="wrong-host.pem", failure=("discovery", "TRANSPORT_FAILED"))
            self.probe("OS", "west", "https", ca="server.pem", failure=("discovery", "REGION_MISMATCH"))
            self.assert_no_sessions()
            self.probe("CN", "east", "https", ca="server.pem")
            self.probe("OS", "west", "https", game_host="localhost", ca="server.pem")
            events = self.script("status\nquit\n", region="east", transport="https", ca=app.root / "server.pem")
            self.assertEqual(events[0]["transport"], "https")
            self.assertTrue(events[-1]["sessionRevoked"])
        self.assert_no_sessions()
        app.config["native"].update(tlsCertificate="wrong-host.pem", tlsPrivateKey="wrong-host.key")
        app.save()
        app.context = ssl.create_default_context(cafile=str(app.root / "wrong-host.pem"))
        with app.running():
            # Certificate chain is trusted but the game host name is absent.
            self.probe("OS", "west", "https", game_host="localhost", ca="wrong-host.pem",
                       failure=("discovery", "TRANSPORT_FAILED"))
        self.assert_no_sessions()

    def test_split_profiles_and_kcp(self):
        app = self.app
        app.config["server"]["dispatch"]["regions"] = [
            {"Name": name, "Title": name, "Ip": system.HOST, "Port": app.game}
            for name in ("east", "west")]
        app.config["native"].update(localKcp=True, clientRegions={"CN": ["east"], "OS": ["west"]})
        app.save()
        app.create_user()
        with app.running("DISPATCH_ONLY"), app.running("GAME_ONLY"):
            self.probe("OS", "east", failure=("discovery", "REGION_UNAVAILABLE"))
            self.probe("OS", "west", "http")
            self.probe("CN", "east", "kcp")
        self.assert_no_sessions()

    def test_game_rejection_still_revokes_dispatch_session(self):
        app = self.app
        app.create_user()
        with app.running("DISPATCH_ONLY"):
            # Simulate a misconfigured split deployment. Only dispatch sees the account.
            app.config["native"]["database"] = "unrelated.sqlite3"
            app.save()
            with app.running("GAME_ONLY"):
                self.probe(failure=("connect", "UNAUTHORIZED"),
                           connectionClosed=False, sessionRevoked=True)
        self.assert_no_sessions()

    def test_play_http_story(self):
        app = self.app
        app.seed_demo()
        before = app.cli("player", "show", "7001")
        with app.running():
            events = self.script("help\nstatus\nneeds 3\nstart 1\nenter 1\ninteract 11\nchoose 1 3 1 1\n"
                                 "fight 1 7\nturn basic\nturn basic\nclaim 1\nstatus\nquit\nstart 2\n")
        self.assert_no_sessions()
        ready, help_event, status, needs, start, enter, interact, choice, fight, first, win, claim, last, report = events
        self.assertEqual((ready["edition"], ready["snapshotFrames"], ready["version"]),
                         ("CN", 7, before["version"]))
        self.assertEqual(help_event["event"], "help")
        self.assertEqual(status["stories"]["1"], "available")
        self.assertEqual(needs["prerequisites"], [1])
        self.assertEqual(start["stories"]["1"], "active")
        self.assertEqual(enter["scene"], 1)
        self.assertEqual(interact["stages"]["1"], 3)
        self.assertEqual(choice["request"], "QuestUpdateQuestVarReq")
        self.assertEqual(fight["combat"]["result"], "active")
        self.assertEqual(first["combat"]["turn"], 1)
        self.assertEqual(win["combat"]["result"], "win")
        self.assertEqual(claim["stories"]["1"], "claimed")
        self.assertEqual(last["stories"]["2"], "available")
        self.assertTrue(report["ok"] and report["sessionRevoked"] and report["connectionClosed"])
        self.assertEqual((report["commands"], report["rejected"]), (12, 0))
        after = app.cli("player", "show", "7001")
        self.assertEqual(report["version"], before["version"] + 8)
        self.assertEqual(after["version"], report["version"])
        self.assertIn("claimedAt", after["state"]["stories"]["1"])
        self.assertNotIn("2", after["state"]["stories"])

    def test_play_split_kcp_field_and_eof(self):
        app = self.app
        app.seed_demo()
        app.config["native"].update(localKcp=True, clientRegions={"CN": ["east"], "OS": ["west"]})
        app.config["server"]["dispatch"]["regions"] = [
            {"Name": name, "Title": name, "Ip": system.HOST, "Port": app.game}
            for name in ("east", "west")]
        app.save()
        with app.running("DISPATCH_ONLY"), app.running("GAME_ONLY"):
            denied = self.script("status\n", edition="OS", region="east", transport="kcp", code=1)
            self.assertEqual(denied[0]["error"], "REGION_UNAVAILABLE")
            events = self.script("status\nstart 1\nstart 1\nenter 1\nfield.start 1 7\nfield.tick\n"
                                 "field.skill burst 111\nsync", edition="OS", region="west", transport="kcp")
        ready, status, start, repeat, _, field, tick, win, sync, report = events
        self.assertEqual((ready["edition"], ready["transport"]), ("OS", "kcp"))
        for event in (status, start, sync):
            self.assertEqual(event["packets"], 2)
        self.assertEqual(start["stories"]["1"], "active")
        self.assertEqual(repeat["error"], "STORY_ALREADY_STARTED")
        self.assertEqual(repeat["version"], start["version"])
        self.assertEqual(field["field"]["enemies"][0]["target"], 111)
        self.assertEqual(tick["field"]["result"], "active")
        self.assertEqual(win["field"]["result"], "win")
        self.assertEqual(report["version"], ready["version"] + 5)
        self.assertEqual(report["rejected"], 1)
        self.assertTrue(report["ok"] and report["sessionRevoked"] and report["connectionClosed"])
        self.assert_no_sessions()

    def test_play_conflict_sync_and_rotation(self):
        app = self.app
        app.seed_demo()
        app.config["native"]["localKcp"] = True
        app.save()
        with app.running(), ThreadPoolExecutor(max_workers=1) as pool:
            with subprocess.Popen(self.client(transport="kcp"), stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                  stderr=subprocess.PIPE) as proc:
                def command(line):
                    proc.stdin.write((line + "\n").encode())
                    proc.stdin.flush()
                    raw = pool.submit(proc.stdout.readline).result(timeout=15)
                    self.safe(raw)
                    return json.loads(raw)
                try:
                    ready = command(app.password)
                    self.assertEqual(ready["event"], "ready")
                    app.cli("give", "7001", "101", "1")
                    conflict = command("start 1")
                    self.assertEqual(conflict["error"], "CONFLICT")
                    self.assertTrue(conflict["syncRequired"])
                    self.assertEqual(command("enter 1")["error"], "SYNC_REQUIRED")
                    sync = command("sync")
                    self.assertEqual(sync["version"], ready["version"] + 1)
                    self.assertEqual(sync["stories"]["1"], "available")
                    self.assertEqual(command("start 1")["stories"]["1"], "active")
                    newer = app.login()
                    report = command("status")
                    self.assertEqual((report["ok"], report["stage"], report["error"]), (False, "play", "UNAUTHORIZED"))
                    self.assertEqual(proc.wait(timeout=10), 1)
                    self.assertEqual(app.call("/api/v1/session", token=newer)[0], 200)
                    self.assertEqual(app.call("/api/v1/session", token=newer, method="DELETE")[0], 200)
                    self.safe(proc.stderr.read())
                    self.assertEqual(proc.stdout.read(), b"")
                finally:
                    if proc.poll() is None:
                        proc.kill()
        self.assert_no_sessions()

    def test_play_invalid_commands_and_input_limit(self):
        app = self.app
        app.seed_demo()
        before = app.cli("player", "show", "7001")
        with app.running():
            events = self.script(f"give 7001 101 999\nstart 1 extra\nclaim -1\nfield.skill burst 111 123\n"
                                 f"{app.password}\nquit\n")
            self.assertEqual([event["error"] for event in events[1:-1]], ["INVALID_COMMAND"] * 5)
            report = self.script("x" * 800 + "\nstart 1\n", code=1)[-1]
            self.assertEqual(report["error"], "COMMAND_INPUT_FAILED")
            self.assertTrue(report["sessionRevoked"] and report["connectionClosed"])
        self.assertEqual(app.cli("player", "show", "7001"), before)
        self.assert_no_sessions()


if __name__ == "__main__":
    unittest.main(verbosity=2)
