"""Black-box acceptance tests against an installed or freshly built C++ binary.

Everything is disposable and bound to loopback. No Java, MongoDB, proprietary
resources, customer database, or service credentials are used.
"""
from __future__ import annotations

from concurrent.futures import ThreadPoolExecutor
from contextlib import closing, contextmanager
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

    def seed_demo(self):
        # Use a new child to prove the caller's ordinary config and database remain untouched.
        parent = self.root
        before = self.file.read_bytes()
        self.root = parent / "独立实例"
        self.file = self.root / "config.json"
        self.assertEqual(self.cli("demo", self.account["username"], code=1, stdin="short")["error"],
                         "INVALID_PASSWORD")
        self.assertFalse(self.root.exists())
        result = self.cli("demo", self.account["username"], stdin=self.password + "\n")
        self.assertEqual((result["uid"], result["action"]), (7001, "DEMO_CREATED"))
        self.assertEqual(self.cli("demo", "other", code=1)["error"], "DEMO_TARGET_EXISTS")
        self.assertEqual((parent / "config.json").read_bytes(), before)
        self.assertFalse((parent / "astaps.sqlite3").exists())
        self.config = json.loads(self.file.read_bytes())
        self.config["server"]["http"]["bindPort"] = self.web
        self.config["server"]["game"]["bindPort"] = self.game
        self.save()

    def test_interactive_demo_and_console_distribution(self):
        self.seed_demo()
        self.assertTrue(self.config["native"]["playerConsole"])
        self.assertFalse(self.config["native"]["allowRegistration"])
        self.assertEqual(json.loads((self.root / "rules.json").read_bytes()),
                         json.loads((SOURCE / "native/examples/workshop.json").read_bytes()))
        self.assertTrue(self.cli("--doctor")["ok"])
        if os.name == "posix":
            for p in (self.root, self.file, self.root / "rules.json", self.root / "astaps.sqlite3"):
                self.assertFalse(p.stat().st_mode & 0o077)
        with self.running():
            for url, source in (("/console", "index.html"), ("/console/", "index.html"),
                                ("/console/style.css","style.css"), ("/console/app.js","app.js")):
                code, headers, content = self.call(url)
                self.assertEqual(code, 200)
                self.assertEqual(content, (SOURCE / "native/web" / source).read_bytes())
                self.assertEqual(headers["Cache-Control"], "no-store")
                self.assertEqual(headers["Cross-Origin-Resource-Policy"], "same-origin")
                self.assertEqual(len(headers.get_all("Content-Security-Policy")), 1)
                self.assertIn("frame-ancestors 'none'", headers["Content-Security-Policy"])
                self.assertNotIn("unsafe-inline", headers["Content-Security-Policy"])
            self.assertEqual(self.call("/console/config.json")[0], 404)
            self.assertEqual(self.call("/console/", port=self.game)[0], 404)
            self.assertIn("/console/", self.call("/api/help")[2]["data"]["endpoints"])
            self.assertEqual(self.call("/api/v1/player")[0], 401)
            token = self.login()
            player = self.call("/api/v1/player", token=token)[2]["data"]
            self.assertEqual(player["state"]["inventory"]["101"], 12)
            self.assertEqual(len(player["state"]["world"]["avatars"]), 3)
            self.assertIn("1",player["state"]["world"]["quests"])
        self.config["native"]["playerConsole"] = False
        self.save()
        with self.running():
            self.assertNotIn("/console/", self.call("/api/help")[2]["data"]["endpoints"])
            for url in ("/console/", "/console/style.css", "/console/app.js"):
                self.assertEqual(self.call(url)[0], 404)

    def test_advisor(self):
        self.seed_demo()
        with self.running():
            path = "/api/v1/advisor"
            self.assertIn(path, self.call("/api/help")[2]["data"]["endpoints"])
            self.assertEqual(self.call(path + "?avatarId=7")[0], 401)
            token = self.login()
            for suffix in ["", "?avatarId=1&avatarId=7", "?avatarId=07", "?uid=7002&avatarId=7",
                           "?avatarId=0", "?avatarId=9999", "?avatarId=2147483648"]:
                self.assertEqual(self.call(path + suffix, token=token)[0], 422, suffix)

            def player():
                return self.call("/api/v1/player", token=token)[2]["data"]
            def get():
                status, headers, body = self.call(path + "?avatarId=7", token=token)
                self.assertEqual(status, 200)
                data = body["data"]
                self.assertEqual(headers["ETag"], '"' + str(data["version"]) + '"')
                self.assertEqual(data["uid"], 7001)
                self.assertEqual(data["advice"]["avatarId"], 7)
                return data
            before = player()
            first = get()
            self.assertEqual(player(), before)
            self.assertEqual(first["version"], before["version"])
            self.assertEqual(first["advice"]["ids"], [2, 3])
            self.assertTrue(first["advice"]["canWear"])
            command = {"action": "advisor.wear", "version": first["version"],
                       "args": {"avatarId": 7, "ids": [2, 3]}}
            operation = "/api/v1/actions"
            self.assertEqual(self.call(operation, command, token=token)[0], 200)
            after = get()
            self.assertEqual(after["version"], first["version"] + 1)
            self.assertEqual(after["advice"]["current"], first["advice"]["projected"])
            self.assertFalse(after["advice"]["canWear"])
            self.assertEqual(self.call(operation, command, token=token)[0], 409)
            self.assertEqual(get(), after)

    def test_draw_commit(self):
        self.seed_demo()
        with self.running():
            token = self.login()
            def player():
                return self.call("/api/v1/player", token=token)[2]["data"]
            def post(path, body, version):
                return self.call("/api/v1/actions" + path, dict(body, version=version), token=token)
            before = player()
            draw = {"action": "draws.pull", "args": {"type": 93, "scheduleId": 931, "sequence": 1, "count": 3}}
            for suffix, data in [("/preview", draw), ("/preview", {"actions": [draw]}),
                                 ("/batch", {"actions": [draw]})]:
                result = post(suffix, data, before["version"])
                self.assertEqual((result[0], result[2]["error"]), (422, "SINGLE_ACTION_REQUIRED"))
            self.assertEqual(before, player())
            code, _, response = post("", draw, before["version"])
            self.assertEqual(code, 200, response.get("error"))
            after = player()
            self.assertEqual(after, response["data"])
            self.assertEqual(after["version"], before["version"] + 1)
            self.assertEqual(len(after["state"]["draws"]["history"]), 3)
            self.assertEqual(post("", draw, before["version"])[0], 409)
            self.assertEqual(post("", draw, after["version"])[2]["error"], "DRAW_STALE")
            self.assertEqual(after, player())

    def test_committed_market(self):
        self.seed_demo()
        with self.running():
            token = self.login()
            def get(route="player"):
                return self.call("/api/v1/" + route, token=token)[2]["data"]
            def post(suffix, body):
                return self.call("/api/v1/actions" + suffix, body, token=token)
            initial = get()
            self.assertNotIn("reserve", get("catalog")["bargains"]["81"])
            action = {"action": "bargains.offer", "args": {"bargainId": 81, "price": 1, "version": 1}}
            enter = {"action": "scene.enter", "args": {"sceneId": 1}}
            for path, body in [("/preview", action), ("/preview", {"actions": [enter, action]}),
                               ("/batch", {"actions": [enter, action]})]:
                result = post(path, dict(body, version=initial["version"]))
                self.assertEqual((result[0], result[2]["error"]), (422, "SINGLE_ACTION_REQUIRED"))
            self.assertEqual(get(), initial)
            def apply(body):
                code, _, data = post("", dict(body, version=get()["version"]))
                self.assertEqual(code, 200, data.get("error"))
                return data["data"]["state"]
            apply(enter)
            first = apply(action)
            self.assertEqual(first["bargains"]["records"]["81"]["status"], "counter")
            self.assertEqual(first["inventory"], initial["state"]["inventory"])
            action["args"]["price"] = 5
            settled = apply(action)
            self.assertEqual(settled["bargains"]["records"]["81"]["paid"], 5)
            self.assertNotIn("reserve", json.dumps(settled["bargains"]))
            self.assertEqual(settled["inventory"]["101"], initial["state"]["inventory"]["101"] - 5)
            started = apply({"action": "story.start", "args": {"storyId": 7}})
            self.assertEqual(started["stories"]["7"]["stageId"], 2)
            self.assertEqual(post("", dict(action, version=initial["version"]))[0], 409)
            self.assertEqual(get()["state"], started)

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

    def test_wal_backup_across_live_nodes(self):
        self.assertEqual(self.cli("journal", "status", code=1)["error"], "DATABASE_MISSING")
        self.assertEqual(self.cli("journal", "off", code=2)["error"], "USAGE")
        self.create_user()
        self.assertEqual(self.cli("journal", "status")["journal"], "delete")
        self.assertEqual(self.cli("journal", "wal")["journal"], "wal")
        with self.running("DISPATCH_ONLY"), self.running("GAME_ONLY"):
            token = self.login()
            def update(version):
                return self.call("/api/v1/actions", {"action":"profile.update",
                                 "args":{"signature":f"user-{version}"}, "version":version},
                                 token=token, port=self.game)[0]
            self.assertEqual(update(0), 200)
            self.assertTrue(self.cli("backup", "online.db")["ok"])
            self.assertEqual(update(1), 200)
            self.assertTrue(self.cli("verify-backup", "online.db")["ok"])
            self.assertTrue(self.cli("restore", "online.db", "restored.db")["ok"])
            self.assertFalse((self.root / "online.db-wal").exists())
            self.assertFalse((self.root / "online.db-shm").exists())
        self.assertEqual(self.cli("player", "show", "7001")["version"], 2)
        self.assertEqual(self.cli("journal", "delete")["journal"], "delete")
        self.config["native"]["database"] = "restored.db"
        self.save()
        self.assertEqual(self.cli("journal", "status")["journal"], "delete")
        with self.running():
            self.assertEqual(self.call("/api/v1/player", token=token)[0], 401)
            state = self.call("/api/v1/player", token=self.login())[2]["data"]
            self.assertEqual((state["version"],state["state"]["profile"]["signature"]), (1,"user-0"))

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

    def test_utf8_zip_from_independent_writer(self):
        archive = "资源包.zip"
        path = "本地/数据/规则.json"
        with zipfile.ZipFile(self.root / archive, "w", zipfile.ZIP_DEFLATED) as z:
            z.writestr(path, '{"名称":"示例"}'.encode("utf8"))
        self.assertEqual(self.cli("table", archive, path), {"名称":"示例"})
        self.assertEqual(self.cli("table", archive, "规则.json"), {"名称":"示例"})

    def test_import_mapped_quest(self):
        source = self.root / "任务进度"
        source.mkdir()
        quest = {"_id": "quest1", "ownerUid": 7001, "parentQuestId": 7001,
                 "state": "PARENT_QUEST_STATE_FINISHED", "isFinished": True, "completionRewardGranted": False}
        for name, row in {"accounts": {"_id": "a", "username": self.account["username"]},
                          "players": {"_id": 7001, "accountId": "a", "nickname": "任务测试"},
                          "quests": quest, "avatars": None, "items": None}.items():
            (source / (name + ".jsonl")).write_text(json.dumps(row) + "\n" if row else "", encoding="utf-8")
        (source / "progress-map.json").write_text(json.dumps({"quests": {"7001": 1}}), encoding="utf-8")
        self.config["native"]["rules"] = "world.json"
        shutil.copy(SOURCE / "native/examples/world.json", self.root / "world.json")
        self.save()
        self.assertEqual(self.cli("migrate", source.name, code=1)["error"]["code"], "PROGRESS_NOT_REQUESTED")
        args = ["migrate", source.name, "--config", "config.json", "--include-progress"]
        result = self.cli(*args, "astaps.sqlite3", code=1)
        self.assertEqual(result["error"]["code"], "PENDING_QUEST_REWARD")
        self.assertFalse((self.root / "astaps.sqlite3").exists())
        quest["completionRewardGranted"] = True
        (source / "quests.jsonl").write_text(json.dumps(quest) + "\n", encoding="utf-8")
        preview = self.cli(*args)
        self.assertTrue(preview["dryRun"])
        self.assertEqual(preview["counts"]["quests"], 1)
        self.assertFalse((self.root / "astaps.sqlite3").exists())
        imported = self.cli(*args, "astaps.sqlite3")
        self.assertTrue(imported["published"])
        self.assertEqual(imported["counts"], preview["counts"])
        saved = self.cli("player", "show", "7001")["state"]
        completed = saved["world"]["quests"]["1"]
        self.assertEqual((completed["progress"], completed["target"], completed["claimedAt"]), (2, 2, 0))
        self.assertNotIn("pendingRewards", completed)
        self.assertEqual(saved["inventory"], {})

    def test_import_requires_an_explicit_password_reset_and_activation(self):
        source = self.root / "旧服导出"
        source.mkdir()
        def collection(name, *rows):
            (source / (name + ".jsonl")).write_text(
                "".join(json.dumps(row) + "\n" for row in rows), encoding="utf-8")

        collection("accounts", {"_id": "a", "username": self.account["username"], "password": self.password})
        collection("players", {"_id": 7001, "accountId": "a", "nickname": "迁移测试"})
        collection("avatars")
        collection("items")
        collection("mail", {"_id": "m1", "ownerUid": 7001, "isRead": False, "isAttachmentGot": False,
                            "mailContent": {"title": "领取", "content": "导入测试", "sender": "管理员"},
                            "sendTime": 1700000000, "expireTime": {"$numberLong": "4102444800"},
                            "stateValue": 1, "importance": 1,
                            "itemList": [{"itemId": 201, "itemCount": 7, "itemLevel": 1}]})
        self.assertEqual(self.cli("migrate", source.name, code=1)["error"]["code"], "MAIL_NOT_REQUESTED")
        dry = self.cli("migrate", source.name, "--include-mail")
        self.assertTrue(dry["dryRun"] and dry["accountsRequireResetAndEnable"])
        self.assertFalse((self.root / "astaps.sqlite3").exists())
        result = self.cli("migrate", source.name, "astaps.sqlite3", "--include-mail")
        self.assertTrue(result["published"])
        self.assertEqual(result["counts"], dry["counts"])
        self.assertTrue(self.cli("account", "show", "7001")["passwordResetRequired"])
        self.assertEqual(self.cli("account", "enable", "7001", code=1)["error"], "PASSWORD_RESET_REQUIRED")
        with self.running():
            self.assertEqual(self.call("/api/v1/login", self.account)[0], 401)
            reset = self.cli("account", "resetpassword", "7001", stdin=self.password + "\n")
            self.assertTrue(reset["disabled"])
            self.assertFalse(reset["passwordResetRequired"])
            self.assertEqual(self.call("/api/v1/login", self.account)[0], 401)
            self.cli("account", "enable", "7001")
            token = self.login()
            original = self.call("/api/v1/player", token=token)[2]["data"]
            self.assertEqual(original["state"]["profile"]["nickname"], "迁移测试")
            self.assertEqual(original["state"]["inventory"], {})
            claim = {"version": original["version"], "action": "mail.claim", "args": {"id": 1}}
            code, _, response = self.call("/api/v1/actions", claim, token=token)
            self.assertEqual(code, 200)
            self.assertEqual(response["data"]["state"]["inventory"], {"201": 7})
            claim["version"] = response["data"]["version"]
            self.assertEqual(self.call("/api/v1/actions", claim, token=token)[2]["error"], "MAIL_ALREADY_CLAIMED")
        self.assertEqual(self.cli("player", "show", "7001")["state"]["inventory"], {"201": 7})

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
        original = (self.root/"snapshot.db").read_bytes()
        self.assertTrue(self.cli("verify-backup", "snapshot.db")["ok"])
        self.assertTrue(self.cli("restore", "snapshot.db", "restored.db")["ok"])
        self.cli("restore", "snapshot.db", "astaps.sqlite3", code=1)
        self.assertEqual(original, (self.root/"snapshot.db").read_bytes())
        with closing(sqlite3.connect(self.root / "restored.db")) as db:
            self.assertEqual(db.execute("SELECT count(*) FROM sessions").fetchone(), (0,))
        with closing(sqlite3.connect(self.root / "snapshot.db")) as db:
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

    def test_local_kcp_requires_current_session(self):
        self.config["native"]["localKcp"] = True
        self.create_user()
        self.save()
        with self.running():
            token = self.login()
            ping = self.cli("kcp-ping", str(self.game), stdin=token + "\n")
            self.assertEqual((ping["status"], bytes.fromhex(ping["hex"])[2:4]), (200, struct.pack(">H",25922)))
            request = {"token": token, "hex": frame(27790, b"\x7a\x03Ada").hex(), "version": 0}
            first = self.cli("kcp-packet", str(self.game), stdin=json.dumps(request))
            self.assertEqual(first["version"], 1)
            self.assertEqual(self.cli("kcp-packet", str(self.game), stdin=json.dumps(request), code=1)["status"], 409)
            self.assertEqual(self.call("/api/v1/player", token=token)[2]["data"]["state"]["profile"]["nickname"],"Ada")
            self.call("/api/v1/session", token=token, method="DELETE")
            rejected = self.cli("kcp-ping", str(self.game), stdin=token + "\n", code=1)
            self.assertEqual(rejected["status"], 401)
            self.assertNotIn(token, str(rejected))

    def test_social_persistence_and_blocking(self):
        self.create_user()
        self.cli("account", "create", "second", "7002", stdin=self.password)
        path = "/api/v1/social"
        with self.running():
            a = self.login()
            b = self.call("/api/v1/login", {**self.account,"username":"second"})[2]["data"]["token"]
            def execute(token, target, action, **kwargs):
                return self.call(path, {"action":action, "args":{"targetUid":target, **kwargs}}, token=token)
            self.assertEqual(self.call(path)[0],401)
            self.assertNotEqual(execute(a,7002,"chat.send",text="before")[0],200)
            self.assertEqual(execute(a,7002,"friend.request")[0],200)
            self.assertEqual(execute(b,7001,"friend.accept")[0],200)
            code, _, result = execute(a,7002,"chat.send",text="你好")
            self.assertEqual(code,200)
            message = result["data"]["id"]
            self.assertEqual(self.call(path,token=b)[2]["data"]["unread"],1)
        with self.running():
            history = execute(b,7001,"chat.history")[2]["data"]
            self.assertEqual(history["messages"][0]["text"],"你好")
            self.assertEqual(execute(b,7001,"chat.read",messageId=message)[0],200)
            self.assertEqual(self.call(path,token=b)[2]["data"]["unread"],0)
            self.assertEqual(execute(b,7001,"friend.block")[0],200)
            self.assertNotEqual(execute(a,7002,"chat.send",text="after")[0],200)
            self.assertNotEqual(execute(a,7002,"friend.request")[0],200)
            self.assertEqual(self.call(path,token=a)[2]["data"]["friends"],[])

    def test_batch_commits_once_or_not_at_all(self):
        self.create_user()
        self.config["native"]["rules"] = "events.json"
        shutil.copyfile(SOURCE / "native/examples/events.json", self.root / "events.json")
        self.save()
        with self.running():
            token = self.login()
            path = "/api/v1/actions/batch"
            actions = [
                {"action": "daily.claim"},
                {"action": "quest.accept", "args": {"questId": 1}},
                {"action": "shop.buy", "args": {"id": 11, "count": 2}},
            ]
            def post(entries, expected=0):
                return self.call(path, {"actions": entries}, token=token, headers={"If-Match": f'"{expected}"'})

            self.assertEqual(self.call(path, {"actions": actions}, token=token)[0], 428)
            for invalid in ([], actions * 11, actions + [{"action": "daily.claim"}],
                            actions + [{"action": "profile.update", "version": 0}]):
                self.assertEqual(post(invalid)[0], 422)
            self.assertEqual(post(actions + [{"action": "inventory.give", "args": {"items": {"17": 1}}}])[0], 403)
            self.assertEqual(self.call("/api/v1/player", token=token)[2]["data"]["version"], 0)
            preview = "/api/v1/actions/preview"
            plan = {"actions": actions, "version": 0}
            self.assertEqual(self.call(preview, plan)[0], 401)
            self.assertEqual(self.call(preview, {"actions":actions}, token=token)[0], 428)
            self.assertEqual(self.call(preview, {**plan, "action":"daily.claim"}, token=token)[0], 422)
            self.assertEqual(self.call(preview, {"version":0, "action":"inventory.give",
                                                "args":{"items":{"17":1}}}, token=token)[0], 403)
            status, etags, result = self.call(preview, plan, token=token, port=self.game)
            self.assertEqual((status, etags["ETag"], result["data"]["version"]), (200, '"0"', 0))
            self.assertIs(result["data"]["preview"], True)
            self.assertEqual(result["data"]["state"]["inventory"], {"102": 4})
            self.assertEqual(result["data"]["state"]["world"]["quests"]["1"]["progress"], 2)
            self.assertEqual(self.call(preview, {"action":"daily.claim"}, token=token,
                                       headers={"If-Match":'"0"'})[2]["data"]["state"]["inventory"], {"101": 6})
            live = self.call("/api/v1/player", token=token)[2]["data"]
            self.assertEqual((live["version"], live["state"]["inventory"]), (0, {}))
            code, headers, body = post(actions)
            self.assertNotIn("preview", body["data"])
            self.assertEqual(self.call(preview, plan, token=token)[0], 409)
            self.assertEqual((code, headers["ETag"], body["data"]["version"]), (200, '"1"', 1))
            self.assertEqual(body["data"]["state"]["inventory"], {"102": 4})
            self.assertEqual(body["data"]["state"]["world"]["quests"]["1"]["progress"], 2)
            self.assertEqual(post(actions)[0], 409)
        self.assertEqual(self.cli("player", "show", "7001")["version"], 1)

    def test_rules_progression_and_offline_orders(self):
        self.create_user()
        rules = {}
        for name in ("events", "production"):
            file = SOURCE / f"native/examples/{name}.json"
            rules.update(json.loads(file.read_text(encoding="utf-8")))
        rules["production"]["recipes"]["1"]["seconds"] = 3600
        self.config["native"]["rules"] = "rules.json"
        source = self.root / "rules.json"
        source.write_text(json.dumps(rules), encoding="utf-8")
        self.save()
        self.assertTrue(self.cli("--doctor")["ok"])
        version = 0

        def act(name, code=200, **args):
            nonlocal version
            status, _, response = self.call("/api/v1/actions", {"version": version, "action": name, "args": args},
                                            token=token)
            self.assertEqual(status, code, (name, response.get("error")))
            if code == 200:
                version += 1
                self.assertEqual(response["data"]["version"], version)
                return response["data"]["state"]

        with self.running():
            token = self.login()
            catalog = self.call("/api/v1/catalog", token=token)[2]["data"]
            self.assertEqual(catalog["production"]["recipes"]["1"]["cost"], {"101": 2})
            first = act("daily.claim")
            self.assertIn("completedAt", first["world"]["achievements"]["1"])
            act("daily.claim", 422)
            act("quest.accept", questId=1)
            order = act("forge.start", id=1, count=3)
            self.assertEqual(order["inventory"], {})
            act("shop.buy", 422, id=11)
            self.assertEqual(order["world"]["quests"]["1"]["progress"], 0)
        # A removed recipe must not strand an existing order or change its price.
        del rules["production"]
        source.write_text(json.dumps(rules), encoding="utf-8")
        with self.running():
            token = self.login()
            self.assertEqual(act("forge.cancel", jobId=1)["inventory"], {"101": 6})
            act("forge.cancel", 422, jobId=1)
            act("shop.buy", 422, id=11, count=3)
            state = act("shop.buy", id=11, count=2)
            self.assertEqual(state["world"]["quests"]["1"]["progress"], 2)
            state = act("quest.claim", questId=1)
            self.assertIn("completedAt", state["world"]["achievements"]["2"])
            act("quest.claim", 422, questId=1)
            act("quest.accept", questId=2)
            state = act("craft", id=21, count=2)
            self.assertIn("completedAt", state["world"]["quests"]["2"])
            state = act("achievement.claim", achievementId=2)
            self.assertIn("completedAt", state["world"]["achievements"]["3"])
            self.assertEqual(state["inventory"], {"103": 2, "104": 1, "107": 1})
        self.assertEqual(self.cli("player", "show", "7001")["version"], version)

    def test_invalid_rules_do_not_initialize_the_database(self):
        self.config["native"]["rules"] = "restricted.json"
        self.save()
        rules = self.root / "restricted.json"
        for bad in (
            {"economy": {"shop": {"5": {"items": {"42": 1}, "cost": {"43": -1}}}}},
            {"production": {"queueLevels": [5, 1]}},
            {"events": [{"action": "mail.claim", "questId": 9}]},
        ):
            rules.write_text(json.dumps(bad), encoding="utf-8")
            self.assertFalse(self.cli("--doctor", code=1)["ok"])
            failed = subprocess.run([BINARY], cwd=self.root, timeout=10, capture_output=True)
            self.assertEqual(failed.returncode, 1)
            self.assertFalse((self.root / "astaps.sqlite3").exists())
        for secret in ("PRIVATE_MARKER", "root.test"):
            self.config["native"]["rules"] = secret
            self.save()
            result = self.cli("--doctor",code=1)
            self.assertNotIn(secret,json.dumps(result))
        self.assertFalse((self.root/"astaps.sqlite3").exists())

    def test_snapshot_validation_matches_restore(self):
        self.create_user()
        with self.running():
            self.cli("backup", "before.db")
        for index, sql in enumerate((
            "UPDATE social_meta SET version=999",
            "DROP TABLE social_messages",
            "CREATE TRIGGER do_nothing BEFORE DELETE ON sessions BEGIN SELECT 1; END",
            "INSERT INTO players(uid,version,state) VALUES(7001,1,'{broken')",
        )):
            damaged = self.root / f"bad{index}.db"
            shutil.copyfile(self.root / "before.db", damaged)
            damaged.chmod(0o600)
            db = sqlite3.connect(damaged)
            with db:
                db.execute(sql)
            db.close()
            self.cli("verify-backup", damaged.name, code=1)
            self.cli("restore", damaged.name, "unusable.db", code=1)
            self.assertFalse((self.root / "unusable.db").exists())

    @unittest.skipUnless(os.name == "posix", "POSIX ownership and permissions")
    def test_private_database_preflight(self):
        self.create_user()
        db = self.root / "astaps.sqlite3"
        db.chmod(0o644)
        self.assertIn("DATABASE_PERMISSIONS",str(self.cli("--doctor",code=1)))
        db.chmod(0o600)
        (self.root/"pointer").symlink_to(db.name)
        self.config["native"]["database"] = "pointer"
        self.save()
        self.assertIn("DATABASE_PATH",str(self.cli("--doctor",code=1)))
        self.config["native"]["database"] = db.name
        self.config["server"]["game"]["watchdog"].update(enableDatabaseMonitor=False,
                                                         databaseCheckIntervalSeconds=0)
        self.save()
        self.assertTrue(self.cli("--doctor")["ok"])
        with self.running():
            # Session, idle connection and inactive room cleanup stay enabled.
            self.assertEqual(self.call("/api/status")[2]["native"]["schedulerPending"], 3)
        self.config["server"]["game"]["watchdog"].update(enableDatabaseMonitor=True,
                                                         databaseCheckIntervalSeconds=60)
        self.save()
        with self.running():
            self.assertEqual(self.call("/api/status")[2]["native"]["schedulerPending"], 4)

    def test_damaged_database_is_never_initialized(self):
        db = self.root / "astaps.sqlite3"
        self.cli("check-db", code=1)
        self.assertFalse(db.exists())
        db.touch(mode=0o600)
        for args in [("check-db",), ("backup", "broken-copy.db"), ("account","list"),
                     ("account","create","new-user"), ("verify-backup", db.name),
                     ("restore", db.name, "broken-copy.db")]:
            self.cli(*args, code=1, stdin=self.password)
            self.assertEqual(db.read_bytes(), b"")
            self.assertFalse((self.root/"broken-copy.db").exists())
        p = subprocess.run([BINARY],cwd=self.root,timeout=10,capture_output=True)
        self.assertEqual(p.returncode,1)
        self.assertEqual(db.read_bytes(), b"")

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

    @unittest.skipUnless(shutil.which("openssl"), "OpenSSL CLI required")
    def test_encrypted_key_never_prompts_or_creates_storage(self):
        subprocess.run(["openssl", "req", "-new", "-x509", "-newkey", "rsa:2048", "-days", "1",
                        "-subj", "/CN=localhost", "-keyout", "protected.key", "-out", "public.pem",
                        "-passout", "stdin"], input=(self.password + "\n").encode(), cwd=self.root, check=True,
                       timeout=20, capture_output=True)
        self.config["server"]["http"]["encryption"]["useEncryption"] = True
        self.config["native"].update(tlsCertificate="public.pem", tlsPrivateKey="protected.key")
        self.save()
        self.assertFalse(self.cli("--doctor", code=1)["ok"])
        server = subprocess.run([BINARY], cwd=self.root, timeout=8, capture_output=True, input=b"")
        self.assertEqual(server.returncode, 1)
        self.assertIn(b"TLS_CONFIGURATION_INVALID", server.stderr)
        self.assertNotIn(b"pass phrase", server.stderr)
        self.assertFalse((self.root / "astaps.sqlite3").exists())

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
        self.assertTrue(self.cli("--doctor")["ok"])
        self.create_user()
        self.context = ssl.create_default_context(cafile=str(self.root/"test.pem"))
        with self.running():
            token = self.login()
            self.assertEqual(self.call("/api/v1/player",port=self.game,token=token)[0],200)
        certificate("unrelated")
        self.config["native"]["tlsPrivateKey"] = "unrelated.key"
        self.save()
        report = self.cli("--doctor", code=1)
        self.assertIn("TLS_CONFIGURATION_INVALID", [row["code"] for row in report["findings"]])
        self.assertNotIn("unrelated.key", json.dumps(report))
        p = subprocess.run([BINARY],cwd=self.root,timeout=10,capture_output=True)
        self.assertEqual(p.returncode,1)
        self.assertNotIn(b"Server ready",p.stderr)


if __name__ == "__main__":
    unittest.main(verbosity=2)
