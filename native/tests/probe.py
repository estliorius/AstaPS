"""Run the C++ diagnostic against disposable local AstaPS nodes."""
from contextlib import closing
import sqlite3
import unittest

import system


class Probe(unittest.TestCase):
    def setUp(self):
        self.app = system.Native()
        self.addCleanup(self.app.doCleanups)
        self.app.setUp()

    def probe(self, edition="CN", region="local", transport=None, *, host=system.HOST,
              game=None, password=None, failure=None, **cleanup):
        app = self.app
        args = ["probe", edition, region, host, str(app.web), str(game or app.game),
                app.account["username"]]
        if transport:
            args.append(transport)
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

    def test_invalid_target(self):
        for host in ("0.0.0.0", "localhost"):
            self.probe(host=host, failure=("input", "LOOPBACK_REQUIRED"))
        self.probe(game=65536, failure=("input", "INVALID_PORT"))
        self.probe(edition="XX", failure=("input", "INVALID_PROFILE"))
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


if __name__ == "__main__":
    unittest.main(verbosity=2)
