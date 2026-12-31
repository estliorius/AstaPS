"""Run the C++ diagnostic against disposable local AstaPS nodes."""
from concurrent.futures import ThreadPoolExecutor
from contextlib import closing
import json
import shutil
import sqlite3
import ssl
import subprocess
import time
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
            expected.update(edition=edition, packets=6, phase="ready", snapshotFrames=7,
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

        app.seed_demo()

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
        with app.running("DISPATCH_ONLY"), app.running("GAME_ONLY"):
            self.probe("CN", "east", "https", failure=("discovery", "TRANSPORT_FAILED"))
            self.probe("CN", "east", "https", ca="wrong-host.pem", failure=("discovery", "TRANSPORT_FAILED"))
            self.probe("OS", "west", "https", ca="server.pem", failure=("discovery", "REGION_MISMATCH"))
            self.assert_no_sessions()
            self.probe("CN", "east", "https", ca="server.pem")
            self.probe("OS", "west", "https", game_host="localhost", ca="server.pem")
            events = self.script(
                "status\ntrials.enter 301\ntrials.exit\ntrials.enter 301\ntrials.turn flare\n"
                "trials.turn guard\ntrials.turn basic\ntrials.turn basic\ntrials.claim 301\n"
                "trials.claim 301\nroom.create 1 7\nroom.sync\nroom.leave\nquit\n", region="east", transport="https", ca=app.root / "server.pem")
            self.assertEqual(events[0]["transport"], "https")
            self.assertEqual(events[2]["trials"]["requiredSkill"], "guard")
            self.assertEqual(events[3]["trials"]["result"], "retreat")
            self.assertEqual(events[5]["error"], "TRIAL_SKILL_LOCKED")
            self.assertEqual(events[6]["trials"]["usedSkills"], {"guard": 1})
            self.assertEqual(events[8]["trials"]["result"], "win")
            self.assertTrue(events[8]["trials"]["rewardReady"])
            self.assertFalse(events[9]["trials"]["rewardReady"])
            self.assertEqual(events[10]["error"], "REWARD_ALREADY_CLAIMED")
            self.assertEqual(events[11]["room"]["phase"], "lobby")
            self.assertEqual(events[12]["room"], events[11]["room"])
            self.assertIsNone(events[13]["room"])
            self.assertEqual(events[-1]["rejected"], 2)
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

    def test_play_story_actors_and_delivery(self):
        app = self.app
        app.seed_demo()
        app.config["native"]["localKcp"] = True
        app.save()
        with app.running():
            events = self.script(
                "enter 1\nstart 4\nstory.spawn 4 1 31\nstory.despawn 4 1 31\ninteract 31\n"
                "story.spawn 4 1 31\ninteract 31\nstory.spawn 4 2 32\ninteract 32\n"
                "story.continue 4 3\nclaim 4\nquit\n", edition="OS", transport="kcp")
            self.assertEqual(events[5]["error"], "ACTOR_NOT_SPAWNED")
            self.assertEqual(events[5]["version"], events[4]["version"])
            self.assertEqual(events[7]["stages"]["4"], 2)
            self.assertEqual(events[9]["stages"]["4"], 3)
            self.assertNotIn("4", events[10]["stages"])
            self.assertEqual(events[11]["stories"]["4"], "claimed")
            self.assertEqual(events[-1]["rejected"], 1)
            self.assertNotIn("守塔员", json.dumps(events, ensure_ascii=False))
            delivery = self.script(
                "start 1\ninteract 11\nchoose 1 3 1 1\nfight 1 7\nturn basic\nturn basic\nclaim 1\n"
                "start 3\nstory.deliver 3 1 101 2 102 1\nscene.move 4 0 0\nscene.move 7 0 0\n"
                "story.deliver 3 1 101 2\nstory.deliver 3 1 101 2 102 1\n"
                "story.deliver 3 1 101 2 102 1\nclaim 3\nquit\n")
            self.assertEqual(delivery[9]["error"], "STORY_REGION_REQUIRED")
            self.assertEqual(delivery[11]["position"], [7, 0, 0])
            self.assertEqual(delivery[12]["error"], "STORY_COST_MISMATCH")
            self.assertTrue(delivery[13]["ok"])
            self.assertEqual(delivery[14]["error"], "STALE_STORY_STAGE")
            self.assertEqual(delivery[14]["version"], delivery[13]["version"])
            self.assertEqual(delivery[15]["stories"]["3"], "claimed")
            self.assertEqual(delivery[-1]["rejected"], 3)
        self.assert_no_sessions()

    def test_play_quests_and_objectives(self):
        app = self.app
        app.seed_demo()
        with app.running():
            events = self.script(
                "quest.accept 3\nobjective.submit 301 2\nobjective.cancel 3\nquest.accept 3\n"
                "daily.claim\nshop.buy 12 2\ncraft 22 1\nobjective.submit 301 2 2\n"
                "objective.submit 301 2 1\nobjective.submit 302 1\nenter 1\n"
                "field.start 1 7\nfield.skill burst 111\nfight 1 7\nturn basic\nturn basic\n"
                "objective.submit 303 1 2\nobjective.submit 304 1 2\nquest.claim 3\nquest.claim 3\n")
        self.assertEqual(events[1]["quest"], {"id": 3, "status": "active", "target": 2, "progress": 0})
        self.assertEqual(events[2]["error"], "OBJECTIVE_CREDIT_REQUIRED")
        self.assertEqual(events[3]["quest"]["status"], "inactive")
        self.assertEqual(events[6]["objectives"]["3"]["goals"]["301"]["pending"], 2)
        self.assertEqual(events[8]["error"], "OBJECTIVE_STAGE_MISMATCH")
        self.assertEqual(events[9]["objectives"]["3"]["goals"]["301"]["submitted"], 2)
        self.assertEqual(events[10]["objectives"]["3"]["stage"], 2)
        self.assertEqual(events[18]["objectives"], {})
        self.assertEqual(events[19]["quest"]["status"], "claimed")
        self.assertEqual(events[20]["error"], "REWARD_ALREADY_CLAIMED")
        self.assertEqual(events[-1]["rejected"], 3)
        self.assertEqual(events[-1]["version"], events[0]["version"] + 17)
        self.assert_no_sessions()

    def test_play_field_loadout(self):
        app = self.app
        app.seed_demo()
        with app.running():
            events = self.script(
                "enter 1\nfield.start 1 7\nfield.move 0 -1\nfield.focus enter 1 0\n"
                "field.focus update 0 -1\nfield.focus exit\nfield.lock 111\nfield.lock 0\n"
                "field.retreat\nfield.start 1 7\nfield.prepare strike 3 bolt 6\nfield.skill burst 111\n"
                "field.invoke 5 2 111\nfield.invoke bolt 1 111\nfield.retreat\nfield.start 1 7\n"
                "field.focus enter 0 -1\nfield.skill 6\nfield.change 1 2\nfield.retreat\n")
        self.assertEqual(events[3]["field"]["position"], [0, 0, -1])
        self.assertEqual(events[5]["field"]["focus"], [0, 0, -1])
        self.assertNotIn("focus", events[6]["field"])
        self.assertEqual(events[7]["field"]["lock"], 111)
        self.assertNotIn("lock", events[8]["field"])
        self.assertEqual(events[11]["field"]["abilities"], [1, 3, 5, 6])
        self.assertEqual(events[12]["error"], "ABILITY_NOT_EQUIPPED")
        self.assertEqual(events[13]["error"], "INVALID_CAST_SEQUENCE")
        self.assertEqual(events[13]["version"], events[11]["version"])
        self.assertEqual(events[14]["field"]["projectile"]["position"], [0, 0, 0])
        self.assertEqual(events[14]["field"]["nextCast"], 2)
        self.assertEqual(events[18]["field"]["position"], [0, 0, -2])
        self.assertEqual(events[19]["error"], "ABILITIES_NOT_BOUND")
        self.assertEqual(events[-1]["rejected"], 3)
        self.assert_no_sessions()

    def test_scene_is_read_only(self):
        app = self.app
        app.seed_demo()
        app.config["native"]["localKcp"] = True
        app.save()
        with app.running():
            events = self.script(
                "scene\nenter 1\nscene\nstart 4\nstory.spawn 4 1 31\nscene\n"
                "story.despawn 4 1 31\nscene\nfield.start 1 7\nscene\nscene\n",
                edition="OS", transport="kcp")
            self.assertEqual(events[1]["error"], "NO_ACTIVE_SCENE")
            self.assertFalse(events[1]["syncRequired"])
            self.assertEqual(events[3]["sceneFrames"], 3)
            self.assertIn("11", events[3]["entities"])
            self.assertNotIn("31", events[3]["entities"])
            self.assertEqual(events[6]["entities"]["31"]["kind"], "npc")
            self.assertNotIn("31", events[8]["entities"])
            self.assertEqual(events[10]["sceneFrames"], 6)
            self.assertEqual(events[10]["position"], [0, 0, 0])
            self.assertEqual(set(events[10]["entities"]), {"111"})
            enemy = events[10]["entities"]["111"]
            self.assertEqual((enemy["hp"], enemy["maxHp"], enemy["position"]), (32, 32, [2, 0, 0]))
            self.assertTrue(enemy["path"])
            self.assertEqual((enemy["alert"], enemy["threat"], enemy["attackIn"]), (False, "chase", 1))
            self.assertEqual(events[10], events[11])
            for index in (1, 3, 6, 8, 10, 11):
                self.assertEqual(events[index]["version"], events[index - 1]["version"])
                self.assertNotIn("uid", json.dumps(events[index]))
            before = app.cli("player", "show", "7001")
            reconnect = self.script("scene\nscene\nquit\n")
            self.assertEqual(reconnect[1], events[10])
            self.assertEqual(reconnect[1], reconnect[2])
            self.assertEqual(app.cli("player", "show", "7001"), before)
        self.assert_no_sessions()

    def test_scene_device_handle_and_template(self):
        app = self.app
        app.seed_demo()
        with app.running():
            # Place a lamp via the ordinary authenticated player API, then
            # revoke that session before opening the independent CLI client.
            token = app.login()
            try:
                status, headers, _ = app.call("/api/v1/player", token=token)
                self.assertEqual(status, 200)
                for action, args in (("scene.enter", {"sceneId": 1}), ("devices.place", {"deviceId": 601})):
                    status, headers, _ = app.call("/api/v1/actions", {"action": action, "args": args},
                                                  headers={"If-Match": headers["ETag"]}, token=token)
                    self.assertEqual(status, 200)
            finally:
                self.assertEqual(app.call("/api/v1/session", token=token, method="DELETE")[0], 200)
            self.assert_no_sessions()
            before = app.cli("player", "show", "7001")
            saved = before["state"]["devices"]["instances"]["601"]
            handle = str(saved["entityId"])
            self.assertNotEqual(handle, "601")
            events = self.script("scene\nmap\nquit\n")
            self.assertEqual(events[2]["deviceCount"], 1)
            self.assertEqual(events[2]["version"], before["version"])
            view = events[1]
            self.assertEqual(view["sceneFrames"], 3)
            self.assertEqual(view["version"], before["version"])
            lamp = view["entities"][handle]
            self.assertEqual((lamp["kind"], lamp["templateId"], lamp["state"]), ("gadget", 601, 2))
            self.assertEqual(lamp["position"], saved["position"])
            self.assertIsInstance(lamp["interactive"], bool)
            self.assertNotIn("引航提灯", json.dumps(events, ensure_ascii=False))
            self.assertTrue(events[-1]["connectionClosed"] and events[-1]["sessionRevoked"])
            self.assertEqual(app.cli("player", "show", "7001"), before)
        self.assert_no_sessions()

    def test_beacons_manual_and_private(self):
        app = self.app
        app.seed_demo()
        with app.running():
            events = self.script(
                "beacons.list\nbeacons.status\nbeacons.start 972 1 ranked\nbeacons.start 971 1 practice\n"
                "beacons.tap 1 1 2 north\nbeacons.status\nreconnect\nbeacons.status\nbeacons.cancel 1\n"
                "beacons.claim 971\nbeacons.save 1 0 3 2 2 north 7 west 13 east\n"
                "beacons.start 900001 1 practice\nbeacons.delete 1 1\nbeacons.cancel 2\n"
                "beacons.delete 1 1\nbeacons.save 1 0 3 2 2 north 7 west 13 east\nbeacons.status\n")
            courses = events[1]["beacons"]["courses"]
            self.assertEqual(courses["971"]["points"][0], {"offset": 2, "direction": "north"})
            self.assertEqual(courses["972"]["requiresCourse"], 971)
            self.assertEqual(events[2]["version"], events[0]["version"])
            self.assertEqual(events[3]["error"], "BEACON_LOCKED")
            active = events[4]["beacons"]["active"]
            self.assertTrue(active["practice"])
            self.assertEqual(active["runId"], 1)
            self.assertEqual(events[5]["error"], "BEACON_SEQUENCE")
            for n in (6, 8):
                self.assertEqual(events[n]["beacons"]["active"], active)
                self.assertEqual(events[n]["version"], events[4]["version"])
            self.assertEqual(events[9]["beacons"]["last"]["reason"], "cancelled")
            self.assertEqual(events[10]["error"], "BEACON_NO_REWARD")
            private = events[11]["beacons"]["private"]["1"]
            self.assertEqual(private["courseId"], 900001)
            self.assertEqual(events[12]["beacons"]["active"]["points"], private["points"])
            self.assertEqual(events[13]["error"], "BEACON_ACTIVE")
            self.assertEqual(events[14]["beacons"]["last"]["runId"], 2)
            self.assertEqual(events[15]["beacons"]["versions"], {"1": 2})
            self.assertEqual(events[16]["error"], "BEACON_STALE")
            self.assertEqual(events[17]["beacons"]["private"], {})
            self.assertNotIn("Practice 1", json.dumps(events))
        self.assert_no_sessions()

    def test_gallery_review_required(self):
        app = self.app
        app.seed_demo()
        with app.running():
            events = self.script(
                "home.enter\ngallery.create 1 981\ngallery.avatar 7\ngallery.review\ngallery.publish 2 confirm\n"
                "gallery.publish 1 confirm\ngallery.review\nsync\ngallery.publish 1 confirm\ngallery.review\n"
                "gallery.template 1 982\ngallery.publish 1 confirm\ngallery.outfit 7 2 9801\n"
                "gallery.outfit 7 1 9801\ngallery.review\nadvisor 7\ngallery.publish 1 confirm\n"
                "gallery.review\ngallery.publish 1 confirm\ngallery.picture 8\ngallery.outfit 7 2 clear\n"
                "gallery.leave\ngallery.enter 1\ngallery.card 931 9301\ngallery.card clear\n")
            for n in (5, 6, 9, 12, 17):
                self.assertEqual(events[n]["error"], "GALLERY_REVIEW_REQUIRED")
            self.assertTrue(events[1]["gallery"]["homeReady"])
            self.assertEqual(events[13]["error"], "GALLERY_STALE")
            self.assertEqual(events[14]["gallery"]["sequence"], 2)
            self.assertEqual(events[18]["gallery"]["draft"], events[19]["gallery"]["exhibit"])
            self.assertEqual(events[18]["version"] + 1, events[19]["version"])
            self.assertNotIn("exhibit", events[20]["gallery"])
            self.assertEqual(events[21]["gallery"]["draft"]["pieces"], [])
            self.assertNotIn("draft", events[22]["gallery"])
            self.assertEqual(events[23]["gallery"]["draft"]["templateId"], 982)
            self.assertEqual(events[24]["error"], "GALLERY_CARD_LOCKED")
            self.assertEqual(events[25]["error"], "GALLERY_UNCHANGED")
            after = self.script("gallery.review\nreconnect\ngallery.publish 1 confirm\n")
            self.assertEqual(after[1]["gallery"], events[23]["gallery"])
            self.assertEqual(after[3]["error"], "GALLERY_REVIEW_REQUIRED")
        self.assert_no_sessions()

    def test_advisor_review_required(self):
        app = self.app
        app.seed_demo()
        app.config["native"]["localKcp"] = True
        app.save()
        with app.running():
            events = self.script(
                "advisor.wear 7 2 3\nadvisor 7\nadvisor.wear 7 3 2\nadvisor.wear 7 2 3\n"
                "advisor 7\nreconnect\nadvisor.wear 7 2 3\nadvisor 7\nadvisor.wear 7 2 3\n"
                "advisor 7\nadvisor 8\nadvisor.wear 7 2 3\n", edition="OS", transport="kcp")
            for n in (1, 3, 4, 7, 12):
                self.assertEqual(events[n]["error"], "ADVISOR_REVIEW_REQUIRED")
            plan = events[2]["advice"]
            self.assertEqual(plan["ids"], [2, 3])
            self.assertTrue(plan["canWear"])
            self.assertTrue(any(row["skillId"] == 701 and row["ready"] for row in plan["skills"]))
            self.assertEqual(plan, events[8]["advice"])
            self.assertEqual(events[8]["version"], events[0]["version"])
            self.assertEqual(events[9]["worn"], {"avatarId": 7, "ids": [2, 3]})
            self.assertEqual(events[9]["version"], events[8]["version"] + 1)
            self.assertEqual(events[10]["advice"]["current"], plan["projected"])
            self.assertEqual(events[10]["advice"]["reason"], "ADVISOR_UNCHANGED")
            self.assertEqual(events[11]["advice"]["weapons"], [501])
            self.assertEqual(events[12]["version"], events[9]["version"])
        with app.running():
            after = self.script("advisor 7\nfight 1 7\nadvisor 7\n")
            self.assertEqual(after[1]["advice"], events[10]["advice"])
            self.assertEqual(after[3]["advice"]["reason"], "BATTLE_IN_PROGRESS")
            self.assertFalse(after[3]["advice"]["canWear"])
        self.assert_no_sessions()

    def test_intent_solo_and_room(self):
        app = self.app
        app.seed_demo()
        app.config["native"]["localKcp"] = True
        app.save()
        path = app.root / "rules.json"
        rules = json.loads(path.read_bytes())
        rules["dungeons"]["71"]["turnSeconds"] = 180
        path.write_text(json.dumps(rules), encoding="utf-8")
        skills = ("guard", "flare", "basic", "mend", "basic", "flare", "guard", "mend", "basic", "basic")
        answers = {"slam": "guard", "sweep": "flare", "shell": "basic", "siphon": "mend"}
        with app.running():
            first = self.script("battle\nstart 11\nchoose 11 1 1 1\nfight 71 7\nbattle\nturn guard\n",
                                edition="OS", transport="kcp")
        self.assertEqual(first[1]["error"], "NO_ACTIVE_COMBAT")
        self.assertEqual(first[4]["version"], first[5]["version"])
        self.assertEqual(first[4]["combat"], first[5]["combat"])
        with app.running():
            resumed = self.script("battle\n" + "".join(f"turn {skill}\n" for skill in skills[1:]) +
                                  "story.continue 11 4\nclaim 11\nbattle\n")
            self.assertEqual(resumed[1]["combat"], first[6]["combat"])
            fights = [first[4]["combat"]] + [step["combat"] for step in resumed[1:10]]
            for turn, (skill, fight) in enumerate(zip(skills, fights), 1):
                intent = fight["enemies"][0]["intent"]
                self.assertEqual(intent["turn"], turn)
                self.assertEqual(intent.get("answer"), answers.get(intent["kind"]))
                self.assertEqual(intent.get("answer", "basic"), skill)
            self.assertEqual(fights[0]["enemies"][0]["intent"], {"kind": "slam", "phase": 1, "turn": 1,
                                                                  "answer": "guard"})
            self.assertEqual(fights[5]["enemies"][0]["intent"]["phase"], 2)
            self.assertEqual(resumed[10]["combat"]["result"], "win")
            self.assertEqual(resumed[12]["stories"]["11"], "claimed")
            self.assertEqual(resumed[13]["error"], "NO_ACTIVE_COMBAT")
            room = self.script("room.quick 71\nroom.turn guard\nroom.sync\nroom.turn flare\nroom.leave\n")
            self.assertEqual(room[1]["room"]["fight"]["enemies"][0]["intent"], fights[0]["enemies"][0]["intent"])
            self.assertEqual(room[2]["room"], room[3]["room"])
            self.assertEqual(room[3]["room"]["fight"]["enemies"][0]["intent"], fights[1]["enemies"][0]["intent"])
            self.assertEqual(room[4]["room"]["fight"]["turn"], 2)
            self.assertIsNone(room[5]["room"])
        self.assert_no_sessions()

    def test_sculpture_and_fireworks(self):
        app = self.app
        app.seed_demo()
        with app.running():
            first = self.script(
                "daily.claim\nenter 1\nsculpture.select 96 961 off 1\nfireworks.reform 9511 1 1 1 1\n"
                "interact 11\nsculpture.select 96 961 off 1\nsculpture.build 961 91 2 0 -1 1 90 1\nmap\n"
                "sculpture.build 961 91 2 0 -1 2 90 1\n")
            self.assertEqual(first[3]["error"], "SCULPTURE_LOCKED")
            self.assertEqual(first[4]["error"], "FIREWORKS_LOCKED")
            self.assertFalse(first[6]["sculpture"]["autoReplace"])
            work = first[7]["sculpture"]["work"]
            self.assertEqual(first[8]["sculptures"], [work])
            self.assertEqual(first[8]["version"], first[7]["version"])
            self.assertEqual((work["siteId"], work["layerId"], work["position"]), (9611, 91, [2, 0, -1]))
            self.assertEqual(first[9]["error"], "SCULPTURE_OCCUPIED")
            entity = work["entityId"]
        with app.running():
            second = self.script(
                f"map\nsculpture.like {entity}\nsculpture.like {entity}\nsculpture.remove {entity} 1\n"
                f"map\nsculpture.like {entity}\nfireworks.reform 9511 1 1 1 2\nfireworks.reform 9511 1 1 1 1\n"
                "fireworks.launch 951 2 3 1 9511 9512\nfireworks.reform 9512 3 3 2 1\n"
                "fireworks.launch 951 2 3 1 9512 9511\nfireworks.launch 951 2 3 1 9511 9512\nmap\n")
            self.assertEqual(second[1]["sculptures"], [work])
            self.assertTrue(second[2]["sculpture"]["work"]["liked"])
            self.assertEqual(second[3]["error"], "SCULPTURE_LIKED")
            self.assertEqual(second[4]["sculpture"]["removed"], entity)
            self.assertEqual(second[5]["sculptures"], [])
            self.assertEqual(second[6]["error"], "UNKNOWN_SCULPTURE")
            self.assertEqual(second[7]["error"], "FIREWORKS_STALE")
            self.assertEqual(second[9]["error"], "FIREWORKS_INCOMPLETE")
            self.assertEqual(second[11]["error"], "FIREWORKS_ORDER")
            show = second[12]["fireworks"]
            self.assertEqual(show["frames"], [second[i]["fireworks"]["effect"] for i in (8, 10)])
            self.assertEqual((show["total"], show["endsAt"] - show["startedAt"]), (1, 12))
            view = second[13]
            self.assertEqual(view["version"], second[12]["version"])
            if view["at"] < show["endsAt"]:
                slot = ((view["at"] - show["startedAt"]) // 3) % 2
                self.assertEqual(view["fireworks"]["frame"], show["frames"][slot])
                self.assertEqual(view["fireworks"]["slot"], slot + 1)
            else:
                self.assertNotIn("fireworks", view)
        self.assert_no_sessions()

    def test_free_draws(self):
        app = self.app
        app.seed_demo()
        app.config["native"]["localKcp"] = True
        app.save()
        with app.running():
            events = self.script(
                "draws.list\ndraws.history 931\ndraws.wish 93 931 9301\ndraws.open 93 931\n"
                "draws.wish 93 931 9301\ndraws.list\ndraws.pull 93 931 3 3\ndraws.pull 93 931 3 3\n"
                "draws.pull 93 931 4 4\ndraws.history 931\ndraws.list\ndraws.wish 93 931 0\n",
                edition="OS", transport="kcp")
            first = events[1]
            self.assertEqual((first["request"], first["packets"]), ("GetGachaInfoReq", 2))
            self.assertTrue(first["draws"]["free"])
            self.assertEqual(first["draws"]["sequence"], 1)
            spec = first["draws"]["schedules"][0]
            self.assertEqual((spec["type"], spec["id"], spec["left"]), (93, 931, 3))
            self.assertEqual(spec["cards"], [9301, 9302, 9303])
            self.assertEqual(events[2]["error"], "DRAW_ALBUM_EMPTY")
            self.assertEqual(events[3]["error"], "DRAW_WISH_CLOSED")
            self.assertTrue(events[4]["draws"]["opened"])
            self.assertEqual(events[5]["draws"]["wishId"], 9301)
            self.assertEqual(events[6]["draws"]["sequence"], 3)
            album = events[7]["draws"]
            self.assertEqual((album["sequence"], album["total"]), (4, 3))
            self.assertGreaterEqual(album["owned"]["9301"], 1)
            self.assertEqual(sum(album["owned"].values()), 3)
            self.assertEqual([row["slot"] for row in album["results"]], [1, 2, 3])
            for row in album["results"]:
                self.assertEqual(row["sequence"], 3)
                self.assertIn(row["itemId"], spec["cards"])
                self.assertEqual(row["items"], {"109": 2 if row["isNew"] else 1})
            self.assertEqual(events[8]["error"], "DRAW_STALE")
            self.assertEqual(events[9]["error"], "LIMIT_REACHED")
            self.assertEqual(events[10]["draws"], album)
            self.assertEqual(events[11]["draws"]["sequence"], 4)
            self.assertEqual(events[11]["version"], events[7]["version"])
            self.assertEqual(events[12]["draws"]["wishId"], 0)
        with app.running():
            replay = self.script("draws.history 931\ndraws.pull 93 931 1 3\n")
            self.assertEqual(replay[1]["draws"]["results"], album["results"])
            self.assertEqual(replay[2]["error"], "DRAW_STALE")
        self.assert_no_sessions()

    def test_exchange_goods_and_return(self):
        app = self.app
        app.seed_demo()
        with app.running():
            events = self.script(
                "exchange.list\ndaily.claim\nexchange.buy 911 2 1 0\nexchange.buy 911 2 1 0\n"
                "exchange.buy 912 1 1 0\nexchange.refill\nexchange.buy 912 1 1 0\nexchange.list 911\n"
                "exchange.claim 91 1\nexchange.buy 911 1 2 2\n")
        shop = events[1]["exchange"]
        self.assertEqual((shop["version"], shop["savedEnergy"], shop["capacity"], shop["seconds"]), (1, 2, 6, 300))
        self.assertEqual(shop["refillCost"], {"101": 2})
        self.assertEqual([r["id"] for r in shop["goods"]], [911, 912])
        self.assertEqual(shop["goods"][0]["cost"], {"101": 1})
        self.assertEqual(shop["goods"][0]["items"], {"109": 1})
        self.assertEqual(events[3]["exchange"]["purchased"], 2)
        self.assertEqual(events[3]["exchange"]["savedEnergy"], 0)
        self.assertEqual(events[4]["error"], "EXCHANGE_STALE")
        self.assertEqual(events[5]["error"], "EXCHANGE_ENERGY")
        self.assertEqual(events[5]["version"], events[3]["version"])
        self.assertTrue(events[6]["exchange"]["refilled"])
        self.assertEqual(events[6]["exchange"]["savedEnergy"], 4)
        self.assertEqual(events[7]["exchange"]["savedEnergy"], 2)
        self.assertEqual([r["purchased"] for r in events[8]["exchange"]["goods"]], [1])
        self.assertEqual(events[9]["error"], "EXCHANGE_MISSION")
        self.assertEqual(events[10]["error"], "EXCHANGE_STALE")
        # Move only the disposable offline fixture's last visit back four
        # days. The server still creates the mission and computes all credit.
        with closing(sqlite3.connect(app.root / "astaps.sqlite3")) as db, db:
            state = json.loads(db.execute("SELECT state FROM players WHERE uid=7001").fetchone()[0])
            record = state["exchange"]
            record["lastAt"] -= 4 * 86400
            record["recoveredAt"] = record["lastAt"]
            record["daily"]["period"] -= 4
            db.execute("UPDATE players SET state=? WHERE uid=7001", (json.dumps(state),))
        with app.running():
            second = self.script("exchange.buy 911 2 1 2\nexchange.list\n")
            task = second[2]["exchange"]["returning"]
            self.assertEqual((task["missionId"], task["count"], task["target"]), (91, 2, 2))
            command = f"exchange.claim 91 {task['startAt']}\n"
            claim = self.script(command + command)
            self.assertTrue(claim[1]["exchange"]["returning"]["claimed"])
            self.assertEqual(claim[2]["error"], "EXCHANGE_CLAIMED")
            self.assertEqual(claim[1]["version"], claim[2]["version"])
        self.assert_no_sessions()

    def test_map_and_transit(self):
        app = self.app
        app.seed_demo()
        app.config["native"]["localKcp"] = True
        app.save()
        with app.running():
            first = self.script(
                "map\nenter 1\nmap\nmap\nstart 8\nstory.review 8 1\nstart 9\nstory.review 9 1\n"
                "transit.layer 92\ntransit.call 81 812\ntransit.call 81 811\n"
                "transit.ride 812 813\ntransit.ride 811 812\ntransit.layer 92\nmap\n"
                "transit.call 82 812\nquit\n", edition="OS", transport="kcp")
            self.assertEqual(first[1]["error"], "NO_ACTIVE_SCENE")
            view = first[3]
            self.assertEqual((view["scene"], view["position"]), (1, [0, 0, 0]))
            self.assertEqual(first[2]["version"], first[4]["version"])
            self.assertIn(11, view["interactions"])
            self.assertIn({"id": 81, "quote": 7, "version": 1}, view["offers"])
            self.assertEqual(view["transit"]["layers"], [91])
            self.assertEqual(view["transit"]["tracks"], [{"id": 81, "stations": [811, 812, 813]}])
            self.assertNotIn("观测站", json.dumps(view, ensure_ascii=False))
            self.assertEqual(first[6]["error"], "NOT_STORY_HISTORY")
            self.assertEqual(first[8]["error"], "STORY_HISTORY_PENDING")
            self.assertEqual(first[9]["error"], "MAP_LAYER_LOCKED")
            self.assertEqual(first[10]["error"], "STATION_REQUIRED")
            self.assertTrue(first[11]["transit"]["aboard"])
            self.assertEqual(first[12]["error"], "STATION_REQUIRED")
            self.assertEqual(first[13]["transit"]["stations"], [811, 812])
            self.assertEqual(first[14]["transit"]["layerId"], 92)
            self.assertEqual(first[15]["transit"]["tracks"], [{"id": 82, "stations": [812, 814, 815]}])
            self.assertEqual(first[16]["transit"]["vehicleId"], 82)
            entity = first[16]["transit"]["entityId"]
            self.assertNotEqual(entity, first[11]["transit"]["entityId"])
            # The departure clock belongs to the player and survives transfers.
            ready = first[13]["transit"]["readyAt"]
            self.assertEqual(first[16]["transit"]["readyAt"], ready)
            delay = max(0, ready - time.time() + 0.1)
            self.assertLess(delay, 10)
            time.sleep(delay)
            second = self.script(
                "transit.ride 812 815\nmap\nstory.review 9 2\nstory.review 9 2\nclaim 9\n"
                f"transit.leave {entity}\ntransit.dismiss {entity}\nquit\n")
            self.assertEqual(second[1]["transit"]["stations"], [812, 814, 815])
            self.assertEqual(second[1]["transit"]["curves"], [8201, 8202])
            self.assertEqual(second[1]["stages"]["9"], 2)
            self.assertEqual(second[2]["position"], [4, 0, 8])
            self.assertEqual([row["id"] for row in second[2]["transit"]["stations"] if row["here"]], [815])
            self.assertEqual(second[3]["story"], {"id": 9, "stageId": 3, "status": "completed"})
            self.assertEqual(second[4]["error"], "STALE_STORY_STAGE")
            self.assertEqual(second[4]["version"], second[3]["version"])
            self.assertEqual(second[5]["stories"]["9"], "claimed")
            self.assertFalse(second[6]["transit"]["aboard"])
            self.assertTrue(second[7]["transit"]["dismissed"])
        self.assert_no_sessions()

    def test_map_field_rejection(self):
        app = self.app
        app.seed_demo()
        with app.running():
            events = self.script("enter 1\nfield.start 1 7\nmap\nfield.retreat\nmap\nquit\n")
        self.assertEqual(events[3]["error"], "FIELD_IN_PROGRESS")
        self.assertNotIn("transit", events[3])
        self.assertEqual(events[5]["scene"], 1)
        self.assert_no_sessions()

    def test_play_party_pulses(self):
        app = self.app
        app.seed_demo()
        # Exercise each school in a fresh encounter. The domain test verifies
        # the six-second reaction window with a controlled clock.
        with app.running():
            events = self.script(
                "enter 1\nstart 8\nteam.switch 7\nresonance.attune 1 91\nteam.switch 8\n"
                "resonance.attune 1 92\nfield.start 3 7 party\nfield.pulse\nfield.switch 8\nfield.retreat\n"
                "field.start 3 7 party\nfield.switch 8\nfield.pulse\nfield.retreat\nquit\n")
        self.assertEqual(events[-1]["rejected"], 0, events)
        self.assertEqual((events[3]["avatarId"], events[4]["school"], events[6]["school"]), (7, "ember", "frost"))
        active = events[7]["field"]
        self.assertEqual((active["avatarId"], list(active["bench"])), (7, ["8"]))
        self.assertEqual(events[8]["field"]["lastPulse"]["hits"], 3)
        self.assertEqual(events[9]["field"]["school"], "frost")
        self.assertEqual(events[10]["field"]["lastPulse"]["school"], "ember")
        self.assertEqual(events[12]["field"]["avatarId"], 8)
        self.assertEqual(events[13]["field"]["lastPulse"]["school"], "frost")
        self.assertEqual(events[14]["field"]["result"], "retreat")
        self.assert_no_sessions()

    def test_bargain_terms_and_receipt(self):
        app = self.app
        app.seed_demo()
        with app.running():
            events = self.script("enter 1\nbargains.offer 81 1 2\nbargains.offer 81 1 1\n"
                                 "bargains.offer 81 1 1\nbargains.offer 81 5 1\nbargains.offer 81 6 1\nquit\n")
        self.assertEqual(events[2]["error"], "BARGAIN_TERMS_CHANGED")
        self.assertEqual(events[3]["bargain"]["status"], "counter")
        self.assertEqual(events[3]["bargain"]["quote"], 6)
        self.assertEqual(events[4]["error"], "BARGAIN_RAISE_REQUIRED")
        self.assertEqual(events[5]["bargain"], {"id": 81, "status": "complete", "paid": 5, "round": 2,
                                                "version": 1, "currencyId": 101})
        self.assertEqual(events[6]["error"], "BARGAIN_COMPLETED")
        self.assertEqual(events[5]["version"], events[6]["version"])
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
                    self.assertEqual(command("enter 1")["scene"], 1)
                    app.cli("give", "7001", "101", "1")
                    changed = command("scene")
                    self.assertEqual(changed["error"], "VERSION_CHANGED")
                    self.assertTrue(changed["syncRequired"])
                    self.assertNotIn("entities", changed)
                    self.assertEqual(command("start 1")["error"], "SYNC_REQUIRED")
                    self.assertFalse(command("sync")["syncRequired"])
                    self.assertEqual(command("scene")["sceneFrames"], 3)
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
            denied = ["beacons.list 1", "beacons.start 971 1", "beacons.start 971 1 yes",
                      "beacons.tap 1 1 1 up", "beacons.tap 1 13 1 east", "beacons.tap 1 1 1 west 123",
                      "beacons.settle 1 999", "beacons.claim 900001", "beacons.delete 5 1",
                      "beacons.save 1 0 3 2 1 east 3 west 7 east", "beacons.save 1 0 3 2 1 east 5 west 9 east",
                      "gallery.create 0 981", "gallery.enter 5", "gallery.hide 1", "gallery.publish 1",
                      "gallery.publish 1 yes", "gallery.publish 1 confirm 2", "gallery.outfit 7 1",
                      "gallery.outfit 7 1 9801 9801", "gallery.outfit 7 1 1 2 3 4 5", "gallery.card 0 1",
                      "visit.list 7001", "visit.options friends", "visit.layout 7 01", "visit.leave 7001",
                      "visit.kick all", "visit.respond 77 1 yes", "visit.layout 77 9007199254740992",
                      "advisor", "advisor 7 7002", "advisor -1", "advisor.wear 7", "advisor.wear 7 2 2",
                      "advisor.wear 7 3 0", "advisor.wear 7 " + " ".join(map(str, range(1, 34))), "battle 7001", "sculpture.select 96 961 yes 1", "sculpture.build 961 91 2 0 -1 1 91 1",
                      "sculpture.like 1 2", "sculpture.remove 1", "sculpture.build 961 91 2 0 -1 4 90 1",
                      "fireworks.reform 9511 7 1 1 1", "fireworks.launch 951 1 2 1 9511",
                      "fireworks.launch 951 1 2 1 9511 9511", "fireworks.launch 951 1 6 1 9511 9512",
                      "draws.open 93", "draws.pull 93 931 0 1", "draws.pull 93 931 11 1", "draws.pull 93 931 1",
                      "draws.pull 93 931 1 1 9301", "draws.history 0", "draws.list 7001", "draws.wish 93 931 -1",
                      "exchange.list -1", "exchange.buy 911 1 1", "exchange.buy 911 1 1 -1", "exchange.refill 99",
                      "exchange.claim 91 4294967296", "exchange.claim 91 1 7001", "quest.progress 1 99", "objective.submit 301 0", "story.spawn 4 1",
                      "story.deliver 3 1 101 1 101 2", "story.deliver 3 1 101", "trials.turn guard 1",
                      "field.focus update 0 0", "field.lock -1", "field.move -0 1", "field.move 1.0 0",
                      "field.invoke 6 1 111", "field.prepare 1 strike", "field.change 1 2 3 4 5",
                      "field.skill 7", "field.report 1 hit", "scene.move 1000001 0 0",
                      "bargains.offer 81 1", "bargains.offer 81 0 1", "bargains.offer 81 5 1 9",
                      "field.start 3 7 true", "field.switch 0", "field.pulse 7", "resonance.attune 1 91 frost",
                      "map 1", "transit.call 81 811 0", "transit.ride 811 813 812", "transit.layer 0",
                      "transit.leave -1", "transit.dismiss 1 2", "story.review 9 2 done", "story.review 9 0",
                      "team.switch 7 8", "daily.claim 1", "shop.buy 1 -1", "craft 22 2147483648", "account list"]
            events = self.script("\n".join(denied))
            self.assertEqual([event["error"] for event in events[1:-1]], ["INVALID_COMMAND"] * len(denied))
            self.assertEqual(events[-1]["version"], before["version"])
            report = self.script("x" * 800 + "\nstart 1\n", code=1)[-1]
            self.assertEqual(report["error"], "COMMAND_INPUT_FAILED")
            self.assertTrue(report["sessionRevoked"] and report["connectionClosed"])
        self.assertEqual(app.cli("player", "show", "7001"), before)
        self.assert_no_sessions()


if __name__ == "__main__":
    unittest.main(verbosity=2)
