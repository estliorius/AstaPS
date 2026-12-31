"""Drive join only against disposable, loopback-only native nodes."""
from contextlib import closing
import json
import shutil
import sqlite3
import ssl
import subprocess
import unittest

import system


class Join(unittest.TestCase):
    def setUp(self):
        self.app = system.Native()
        self.addCleanup(self.app.doCleanups)
        self.app.setUp()

    def invoke(self, args, text="", status=0):
        app = self.app
        result = subprocess.run([system.BINARY, "--json", *args], input=text.encode(),
                                capture_output=True, timeout=45)
        for raw in (result.stdout, result.stderr):
            self.assertFalse(any(secret.encode() in raw for secret in app.account.values()))
            self.assertNotRegex(raw, rb"[a-fA-F0-9]{64}|Authorization|token|accountId|private-test")
        self.assertEqual(result.returncode, status, result.stdout[-320:])
        return [json.loads(line) for line in result.stdout.splitlines()]

    def command(self, edition, *extra):
        return ["--root", self.app.root, "join", edition, self.app.account["username"], *extra]

    def play(self, edition, *extra, tls=False):
        app = self.app
        ready, status, reconnect, closed = self.invoke(self.command(edition, *extra),
                                                        app.password + "\nstatus\nreconnect\nquit\n")
        self.assertEqual((ready["event"], ready["edition"], ready["transport"]),
                         ("ready", edition, "https" if tls else "http"))
        self.assertEqual(status["stories"]["1"], "available")
        self.assertEqual((reconnect["reconnect"], reconnect["snapshotFrames"]), ("resumed", 7))
        self.assertTrue(closed["ok"] and closed["connectionClosed"] and closed["sessionRevoked"])
        with closing(sqlite3.connect(app.root / "astaps.sqlite3")) as db:
            self.assertEqual(db.execute("SELECT count(*) FROM sessions").fetchone()[0], 0)

    def reject(self, error, *extra, edition="CN"):
        # No password. Invalid destinations must fail before credential input.
        report, = self.invoke(self.command(edition, *extra), status=1)
        self.assertEqual(report, {"ok": False, "error": error})

    def test_defaults(self):
        app = self.app
        app.seed_demo()
        before = app.file.read_bytes()
        with app.running():
            self.play("CN")
            self.play("OS")
        self.assertEqual(app.file.read_bytes(), before)

    def test_split_and_profiles(self):
        app = self.app
        app.seed_demo()
        app.config["server"]["dispatch"]["regions"] = [
            {"Name": name, "Title": name, "Ip": system.HOST, "Port": app.game}
            for name in ("east", "west", "local")]
        app.config["native"].update(clientRegions={"CN": ["east", "local"], "OS": ["east", "west"]})
        app.save()
        self.reject("JOIN_REGION_REQUIRED", edition="OS")
        self.reject("REGION_UNAVAILABLE", "west")
        with app.running("DISPATCH_ONLY"), app.running("GAME_ONLY"):
            self.play("CN")
            self.play("OS", "west")

    def test_outside_and_missing_configuration(self):
        app = self.app
        report, = self.invoke(["join", "CN", app.account["username"]], status=2)
        self.assertEqual(report["error"], "USAGE")
        original = app.root
        app.root = original / "missing"
        self.reject("JOIN_CONFIG_REQUIRED")
        self.assertFalse(app.root.exists())
        app.root = original
        self.reject("JOIN_TLS_REQUIRED", "--ca-file=test.pem")
        app.config["native"]["clientRegions"] = {"CN": ["local"]}
        app.save()
        self.reject("REGION_UNAVAILABLE", edition="OS")
        del app.config["native"]["clientRegions"]
        http = app.config["server"]["http"]
        game = app.config["server"]["game"]
        http["accessAddress"] = "not-local.invalid"
        app.save()
        self.reject("JOIN_DISPATCH_NOT_LOCAL")
        http["accessAddress"] = system.HOST
        game["accessAddress"] = "not-local.invalid"
        app.save()
        self.reject("JOIN_REGION_NOT_LOCAL")
        self.reject("JOIN_REGION_NOT_LOCAL", "local")
        game.update(accessAddress=system.HOST, accessPort=app.web)
        app.save()
        self.reject("JOIN_REGION_NOT_LOCAL")
        game.update(accessPort=0, bindAddress="not-local.invalid")
        app.config["native"]["allowPlaintext"] = True
        app.save()
        self.reject("JOIN_BIND_NOT_LOCAL")
        self.assertFalse((app.root / "astaps.sqlite3").exists())

    @unittest.skipUnless(shutil.which("openssl"), "temporary certificate requires OpenSSL CLI")
    def test_tls_never_downgrades(self):
        app = self.app
        app.seed_demo()
        subprocess.run(["openssl", "req", "-new", "-x509", "-newkey", "rsa:2048", "-nodes", "-days", "1",
                        "-subj", "/CN=private-test", "-addext", "subjectAltName=IP:127.0.0.1,DNS:localhost",
                        "-keyout", "test.key", "-out", "test.pem"], cwd=app.root, capture_output=True,
                       check=True, timeout=30)
        app.config["server"]["http"]["encryption"]["useEncryption"] = True
        app.config["native"].update(tlsCertificate="test.pem", tlsPrivateKey="test.key")
        app.config["server"]["http"]["accessAddress"] = "localhost"
        app.save()
        self.reject("JOIN_CA_REQUIRED", "--ca-file=missing.pem")
        app.context = ssl.create_default_context(cafile=str(app.root / "test.pem"))
        with app.running():
            report, = self.invoke(self.command("CN"), app.password + "\n", status=1)
            self.assertEqual((report["stage"], report["error"], report["transport"]),
                             ("discovery", "TRANSPORT_FAILED", "https"))
            self.play("OS", "--ca-file=test.pem", tls=True)


if __name__ == "__main__":
    unittest.main(verbosity=2)
