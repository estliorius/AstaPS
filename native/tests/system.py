"""Black-box acceptance tests against an installed or freshly built C++ binary.

Everything is disposable and bound to loopback. No Java, MongoDB, proprietary
resources, customer database, or service credentials are used.
"""
from __future__ import annotations

from concurrent.futures import ThreadPoolExecutor
from contextlib import contextmanager
import http.client
import json
import os
from pathlib import Path
import secrets
import shutil
import socket
import sqlite3
import ssl
import struct
import subprocess
import sys
import tempfile
import time
import unittest
import zipfile

BINARY = Path(sys.argv.pop(1)).resolve()
SOURCE = Path(__file__).resolve().parents[2]
HOST = "127.0.0.1"


@contextmanager
def ports(count=2):
    reserved = []
    try:
        for _ in range(count):
            s = socket.socket()
            s.bind((HOST, 0))
            s.listen()
            reserved.append(s)
        yield tuple(s.getsockname()[1] for s in reserved)
    finally:
        for s in reserved:
            s.close()


def frame(opcode, payload, head=b"\x18\x39"):
    return struct.pack(">HHHI", 0x4567, opcode, len(head), len(payload)) + head + payload + b"\x89\xab"


class Native(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory(prefix="AstaPS 测试 ")
        self.addCleanup(directory.cleanup)
        self.root = Path(directory.name)
        self.file = self.root / "config.json"
        self.password = secrets.token_hex(18)
        self.account = {"username": "test-account", "password": self.password}
        self.context = None
        self.configure()

    def configure(self):
        self.cli("--init-config")
        self.config = json.loads(self.file.read_text(encoding="utf-8"))
        with ports() as (web, game):
            self.web, self.game = web, game
        self.config["server"]["http"]["bindPort"] = self.web
        self.config["server"]["game"]["bindPort"] = self.game
        self.config["server"]["game"]["tickRateMs"] = 20
        self.config["native"].update(workers=3, queueSize=16)
        self.save()

    def save(self):
        self.file.write_text(json.dumps(self.config), encoding="utf-8")

    def cli(self, *args, code=0, stdin=""):
        p = subprocess.run([BINARY, *args, "--json", "--root", self.root],
                           input=stdin.encode(), capture_output=True, timeout=30)
        for out in (p.stderr, p.stdout):
            self.assertNotIn(self.password.encode(), out)
        self.assertEqual(p.returncode, code, (args[0], p.stderr[:400], p.stdout[:200]))
        return json.loads(p.stdout)

    def create_user(self):
        user = self.cli("account", "create", self.account["username"], "7001", stdin=self.password + "\n")
        self.assertEqual(user["uid"], 7001)
        self.assertFalse(user["disabled"])

    @contextmanager
    def running(self, mode="HYBRID", *flags):
        port = self.game if mode == "GAME_ONLY" else self.web
        with tempfile.TemporaryFile() as log:
            p = subprocess.Popen([BINARY, "--mode", mode, "-noconsole", *flags], cwd=self.root,
                                 stdout=log, stderr=log, stdin=subprocess.DEVNULL)
            try:
                deadline = time.monotonic() + 25
                while time.monotonic() < deadline and p.poll() is None:
                    try:
                        code, _, body = self.call("/health/ready", port=port)
                        if code == 200 and body == {"status": "UP", "reason": "READY"}:
                            break
                    except OSError:
                        pass
                    time.sleep(0.04)
                else:
                    log.seek(0)
                    self.fail(f"Server did not reach readiness. {log.read(500)!r}")
                yield p
            finally:
                if p.poll() is None:
                    p.terminate()
                    try:
                        p.wait(12)
                    except subprocess.TimeoutExpired:
                        p.kill()
                        p.wait()
                        self.fail("Server did not stop in time")
                log.seek(0)
                text = log.read()
                self.assertNotIn(self.password.encode(), text)
                if os.name == "posix":
                    self.assertEqual(p.returncode, 0, text[:400])
                    self.assertIn(b"Server shutdown complete", text)

    def call(self, path, data=None, *, token=None, port=None, headers=None, method=None):
        connection = (http.client.HTTPSConnection(HOST, port or self.web, context=self.context, timeout=6)
                      if self.context else http.client.HTTPConnection(HOST, port or self.web, timeout=6))
        sent = dict(headers or {})
        if token:
            sent["Authorization"] = "Bearer " + token
        if isinstance(data, dict):
            data = json.dumps(data).encode()
            sent.setdefault("Content-Type", "application/json")
        elif data is not None:
            sent.setdefault("Content-Type", "application/octet-stream")
        try:
            connection.request(method or ("GET" if data is None else "POST"), path, data, sent)
            response = connection.getresponse()
            payload = response.read()
            if response.getheader("Content-Type", "").startswith("application/json"):
                payload = json.loads(payload)
            return response.status, response.headers, payload
        finally:
            connection.close()

    def login(self, *, port=None):
        code, headers, login = self.call("/api/v1/login", self.account, port=port)
        self.assertEqual(code, 200)
        self.assertEqual(headers.get("Cache-Control"), "no-store")
        token = login["data"]["token"]
        self.assertEqual(len(token), 64)
        return token

    def test_offline_modes_and_import(self):
        before = self.file.read_bytes()
        self.assertEqual(self.cli("--plan")["mode"], "HYBRID")
        for mode in ["HYBRID", "GAME_ONLY", "DISPATCH_ONLY"]:
            result = self.cli("--doctor", "--mode", mode)
            self.assertTrue(result["ok"])
            self.assertEqual("GAME_LISTENER" in result["stages"], mode != "DISPATCH_ONLY")
            self.assertEqual("HTTP_LISTENERS" in result["stages"], mode != "GAME_ONLY")
        self.assertEqual(self.cli("--doctor", "--plan", code=2)["error"], "USAGE")
        self.assertEqual(self.cli("--doctr", code=2)["error"], "USAGE")
        self.assertEqual(self.cli("--init-config", code=1)["error"], "CONFIG_EXISTS")
        self.assertEqual(before, self.file.read_bytes())
        self.assertEqual(list(self.root.iterdir()), [self.file])
        legacy = self.root / "legacy.json"
        legacy.write_text(json.dumps({"version": 17, "extension": self.password,
                                      "server": {"http": {"bindAddress": "0.0.0.0", "bindPort": self.web}}}))
        backup = legacy.read_bytes()
        self.assertEqual(self.cli("--config=legacy.json", "account", "list", code=1)["error"],
                         "NATIVE_CONFIG_REQUIRED")
        self.assertTrue(self.cli("--import-config=legacy.json", "--config=new.json")["ok"])
        self.assertEqual(legacy.read_bytes(), backup)
        imported = json.loads((self.root / "new.json").read_bytes())
        self.assertEqual(imported["extension"], self.password)
        self.assertEqual(imported["server"]["http"]["bindAddress"], HOST)
        self.assertEqual(imported["server"]["http"]["bindPort"], self.web)
        self.assertTrue(self.cli("--config=new.json", "--doctor")["ok"])
        if os.name == "posix":
            self.assertFalse(self.file.stat().st_mode & 0o077)

    def test_exclusive_init_and_redaction(self):
        self.file.unlink()
        def init(_):
            return subprocess.run([BINARY, "--init-config", "--json"], cwd=self.root,
                                  capture_output=True, timeout=20).returncode
        with ThreadPoolExecutor(4) as pool:
            self.assertEqual(sorted(pool.map(init, range(4))), [0, 1, 1, 1])
        self.file.write_text('{"native":{},"value":"' + self.password + '","value":2}')
        self.assertFalse(self.cli("--doctor", code=1)["ok"])
        self.assertEqual(list(self.root.iterdir()), [self.file])

    def test_auth_profiles_transactions_and_recovery(self):
        self.create_user()
        self.cli("give", "7001", "42", "9")
        self.config["native"]["rules"] = "tables.zip"
        with zipfile.ZipFile(self.root / "tables.zip", "w", zipfile.ZIP_DEFLATED) as z:
            z.write(SOURCE / "native/examples/economy.json", "operator/rules.json")
        self.save()
        self.assertTrue(self.cli("--doctor")["ok"])
        with self.running("HYBRID", "--metrics"):
            self.assertEqual(self.call("/api/v1/register", self.account)[0], 403)
            self.assertEqual(self.call("/api/v1/login", {**self.account, "password": "wrong password"})[0], 401)
            self.assertEqual(self.call("/api/v1/player")[0], 401)
            self.assertEqual(self.call("/api/v1/login", b'{"username":"a","username":"b"}',
                                       headers={"Content-Type": "application/json"})[0], 400)
            self.assertEqual(self.call("/api/v1/login", b"X", headers={"Content-Type": "text/plain"})[0], 415)
            old = self.login()
            token = self.login()
            self.assertNotEqual(token, old)
            self.assertEqual(self.call("/api/v1/session", token=old)[0], 401)
            code, headers, player = self.call("/api/v1/player", token=token)
            self.assertEqual((code, headers["ETag"], player["data"]["version"]), (200, '"1"', 1))
            action = {"action": "shop.buy", "args": {"id": 1, "count": 1}}
            self.assertEqual(self.call("/api/v1/actions", action, token=token)[0], 428)
            self.assertEqual(self.call("/api/v1/actions", {"action":"inventory.give", "args":{"items":{"42":10}},
                                                           "version":1}, token=token)[0], 403)
            def buy(_):
                return self.call("/api/v1/actions", {**action, "version":1}, token=token, port=self.game)[0]
            with ThreadPoolExecutor(6) as pool:
                self.assertEqual(sorted(pool.map(buy, range(6))), [200] + [409]*5)
            result = self.call("/api/v1/player", token=token)[2]["data"]
            self.assertEqual(result["state"]["inventory"], {"42": 6, "43": 1})
            self.assertEqual(result["version"], 2)
            self.assertEqual(self.call("/api/v1/actions", action, token=token,
                                       headers={"If-Match": '"2"'})[0], 200)
            self.assertEqual(self.call("/api/v1/actions", {**action, "version":3}, token=token)[0], 422)
            self.assertEqual(self.call("/api/status")[2]["game"]["players"], 1)
            self.assertEqual(self.call("/status/server")[2]["status"]["playerCount"], 1)
            metrics = self.call("/metrics")
            self.assertIn(b"astaps_ready 1\n", metrics[2])
            for marker in (self.password, self.account["username"], token):
                self.assertNotIn(marker.encode(), metrics[2])
            for key in ("X-Forwarded-For", "Origin", "Via", "Forwarded", "Sec-Fetch-Site"):
                self.assertEqual(self.call("/metrics", headers={key:HOST})[0], 403)
            self.assertEqual(self.call("/metrics", headers={"Host": "public.example"})[0], 403)
            self.assertTrue(self.cli("backup","snapshot.db")["ok"])
            self.cli("backup","snapshot.db",code=1)
            self.cli("account","disable","7001")
            self.assertEqual(self.call("/api/v1/session",token=token)[0],401)
            self.assertEqual(self.call("/api/v1/login",self.account)[0],401)
            self.cli("account","resetpassword","7001",stdin=self.password)
            self.cli("account","enable","7001")
        self.assertTrue(self.cli("check-db")["ok"])
        with sqlite3.connect(self.root / "snapshot.db") as db:
            self.assertEqual(db.execute("SELECT version FROM players").fetchone(), (3,))
            self.assertEqual(db.execute("SELECT disabled FROM accounts").fetchone(), (0,))
        for file in (self.root / "snapshot.db", self.root / "astaps.sqlite3"):
            self.assertNotIn(token.encode(), file.read_bytes())
            self.assertNotIn(self.password.encode(), file.read_bytes())
        with self.running():
            self.assertEqual(self.call("/metrics")[0],403)
            token = self.login()
            saved = self.call("/api/v1/player", token=token)[2]["data"]
            self.assertEqual(saved["state"]["inventory"], {"42": 3,"43":2})
            self.assertEqual(self.call("/api/v1/session",token=token,method="DELETE")[0],200)
            self.assertEqual(self.call("/api/v1/player",token=token)[0],401)

    def test_split_nodes_binary_roundtrip(self):
        self.config["native"]["allowRegistration"] = True
        self.save()
        with self.running("DISPATCH_ONLY"), self.running("GAME_ONLY"):
            self.assertEqual(self.call("/api/v1/register", self.account)[0], 201)
            self.assertEqual(self.call("/api/v1/register", self.account)[0], 409)
            self.assertEqual(self.call("/api/v1/login", self.account, port=self.game)[0], 404)
            token = self.login()
            self.assertEqual(self.call("/api/v1/player",token=token)[0],404)
            self.assertEqual(self.call("/api/v1/player",token=token,port=self.game)[0],200)
            path = "/api/v1/packet"
            ping = frame(7921,b"\x60\x0b\x68\x25")
            self.assertEqual(self.call(path,ping,port=self.game)[0],401)
            code, headers, result = self.call(path,ping,token=token,port=self.game)
            self.assertEqual(code,200)
            self.assertEqual(headers["Content-Type"],"application/octet-stream")
            begin, op, hlen, size = struct.unpack(">HHHI",result[:10])
            self.assertEqual((begin,op,size,len(result)),(0x4567,25922,4,12+hlen+size))
            self.assertIn(b"\x18\x39", result[10:10+hlen])
            self.assertEqual(result[10+hlen:],b"\x28\x25\x48\x0b\x89\xab")
            self.assertEqual(self.call(path,ping[:-1],token=token,port=self.game)[0],400)
            self.assertEqual(self.call(path,frame(65535,b""),token=token,port=self.game)[0],422)
            change = frame(27790,b"\x7a\x03Ada")
            self.assertEqual(self.call(path,change,token=token,port=self.game)[0],428)
            code, headers, _ = self.call(path,change,token=token,port=self.game,headers={"If-Match":'"0"'})
            self.assertEqual((code,headers.get("ETag")),(200,'"1"'))
            self.assertEqual(self.cli("player","show","1")["state"]["profile"]["nickname"], "Ada")
            self.assertEqual(self.call("/api/v1/session",token=token,method="DELETE")[0],200)
            self.assertEqual(self.call(path,ping,token=token,port=self.game)[0],401)

    def test_rollback_after_conflict(self):
        with ports(1) as (occupied,):
            self.config["server"]["game"]["bindPort"] = occupied
            self.save()
            result = subprocess.run([BINARY, "-noconsole"],cwd=self.root,timeout=15,capture_output=True)
            self.assertEqual(result.returncode,1)
            self.assertIn(b"GAME_LISTENER",result.stderr)
            self.assertNotIn(b"Server ready",result.stderr)
        with self.running():
            self.assertEqual(self.call("/health/live")[2], {"status":"UP","reason":"LIVE"})
            self.assertEqual(self.call("/not-real")[0],404)
            if (SOURCE/"tools/astactl").is_dir():
                subprocess.run([sys.executable,"-B",SOURCE/"tools/astactl","status",
                                "--url",f"http://{HOST}:{self.web}"],check=True,capture_output=True,timeout=15)

    @unittest.skipUnless(shutil.which("openssl"),"OpenSSL CLI required to create temporary test certificate")
    def test_https_and_key_mismatch(self):
        def certificate(prefix):
            subprocess.run(["openssl","req","-new","-x509","-newkey","rsa:2048","-nodes","-days","1",
                            "-subj","/CN=localhost","-addext",f"subjectAltName=IP:{HOST}",
                            "-keyout",prefix+".key","-out",prefix+".pem"],cwd=self.root,
                           check=True,timeout=20,capture_output=True)
        certificate("test")
        self.config["server"]["http"]["encryption"]["useEncryption"] = True
        self.config["native"].update(tlsCertificate="test.pem",tlsPrivateKey="test.key")
        self.save()
        self.create_user()
        self.context = ssl.create_default_context(cafile=str(self.root/"test.pem"))
        with self.running():
            token = self.login()
            self.assertEqual(self.call("/api/v1/player",port=self.game,token=token)[0],200)
        certificate("unrelated")
        self.config["native"]["tlsPrivateKey"] = "unrelated.key"
        self.save()
        p = subprocess.run([BINARY],cwd=self.root,timeout=10,capture_output=True)
        self.assertEqual(p.returncode,1)
        self.assertNotIn(b"Server ready",p.stderr)


if __name__ == "__main__":
    unittest.main(verbosity=2)
