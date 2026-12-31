"""Two independent clients against disposable loopback AstaPS services."""
from concurrent.futures import ThreadPoolExecutor
from contextlib import closing, contextmanager
import json
import re
import secrets
import sqlite3
import subprocess
import threading
import time
import unittest

import system


class PlayRooms(unittest.TestCase):
    def setUp(self):
        app = self.app = system.Native()
        self.addCleanup(app.doCleanups)
        app.setUp()
        app.seed_demo()
        app.config["native"]["localKcp"] = True
        app.save()
        self.other = {"username": "crew-mate", "password": secrets.token_hex(18)}
        app.cli("account", "create", self.other["username"], "7002", stdin=self.other["password"])
        app.cli("player", "apply", "7002", "avatar.grant", stdin='{"avatarId":7}')
        # Keep a live turn across a slow CI restart and make the result deterministic.
        path = app.root / "rules.json"
        rules = json.loads(path.read_bytes())
        rules["dungeons"]["4"].update(encounterId=1, turnSeconds=180)
        path.write_text(json.dumps(rules), encoding="utf-8")

    def safe(self, raw):
        for account in (self.app.account, self.other):
            self.assertFalse(any(value.encode() in raw for value in account.values()))
        forbidden = rb"[0-9a-fA-F]{64}|Authorization|token|accountId|messages|nickname|signature|mail|rewards"
        self.assertIsNone(re.search(forbidden, raw), "unexpected private content in client output")

    @contextmanager
    def client(self, guest=False, *, disconnect=False):
        app = self.app
        login = self.other if guest else app.account
        args = [system.BINARY, "play", "OS" if guest else "CN", "local", system.HOST, str(app.web), str(app.game),
                login["username"], "kcp" if guest else "http", "--json"]
        with ThreadPoolExecutor(max_workers=1) as pool, subprocess.Popen(
                args, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE) as proc:
            def exchange(text):
                proc.stdin.write((text + "\n").encode())
                proc.stdin.flush()
                raw = pool.submit(proc.stdout.readline).result(timeout=20)
                self.safe(raw)
                self.assertTrue(raw, "client terminated without a response")
                return json.loads(raw)

            def run(line, error=None):
                reply = exchange(line)
                self.assertEqual(reply.get("event"), "command", reply)
                expected = error if isinstance(error, tuple) else (error,)
                self.assertIn(reply.get("error"), expected, reply)
                self.assertEqual(reply["ok"], reply.get("error") is None, reply)
                return reply

            try:
                ready = exchange(login["password"])
                self.assertEqual(ready.get("event"), "ready", ready)
                yield run
                if disconnect:
                    proc.kill()
                    proc.wait(timeout=10)
                    self.safe(proc.stderr.read())
                    self.assertEqual(proc.stdout.read(), b"")
                    return
                report = exchange("quit")
                self.assertTrue(report["ok"] and report["sessionRevoked"] and report["connectionClosed"], report)
                self.assertEqual(proc.wait(timeout=10), 0)
                self.safe(proc.stderr.read())
                self.assertEqual(proc.stdout.read(), b"")
            finally:
                if proc.poll() is None:
                    proc.kill()

    def no_sessions(self):
        with closing(sqlite3.connect(self.app.root / "astaps.sqlite3")) as db:
            self.assertEqual(db.execute("SELECT COUNT(*) FROM sessions").fetchone()[0], 0)

    @contextmanager
    def raid(self, seconds, *, story=False):
        path = self.app.root / "rules.json"
        rules = json.loads(path.read_bytes())
        dungeon = rules["dungeons"]["5"]
        dungeon["turnSeconds"] = 180
        for step in dungeon["raid"]["steps"]:
            step["seconds"] = seconds
        path.write_text(json.dumps(rules), encoding="utf-8")
        with self.app.running(), self.client() as host, self.client(True) as guest:
            if story:
                for player in (host, guest):
                    self.assertEqual(player("start 10")["stories"]["10"], "active")
            host("room.match 5 7")
            guest("room.match 5 7")
            guest("room.ready on")
            host("room.sync")
            host("room.ready on")
            opened = host("room.start")["room"]
            self.assertEqual(guest("room.sync")["room"], opened)
            yield host, guest, opened
        self.no_sessions()

    def test_gallery_explicit_visits(self):
        app = self.app
        app.cli("player", "apply", "7001", "home.enter", stdin="{}")
        with app.running():
            # Establish an existing friendship and opt into approval separately.
            owner = app.login()
            peer = app.call("/api/v1/login", self.other)[2]["data"]["token"]

            def setup(token, action, **args):
                status, _, _ = app.call("/api/v1/social", {"action": action, "args": args}, token=token)
                self.assertEqual(status, 200)

            setup(owner, "friend.request", targetUid=7002)
            setup(peer, "friend.accept", targetUid=7001)
            setup(owner, "visit.options", access="approval")
            with self.client() as host, self.client(True) as guest:
                host("gallery.create 1 981")
                host("gallery.avatar 7")
                host("gallery.picture 8")
                changed = host("gallery.outfit 7 1 9806 9802 9801")["gallery"]
                self.assertEqual(changed["draft"]["pieces"], [9801, 9802, 9806])
                host("gallery.publish 1 confirm", "GALLERY_REVIEW_REQUIRED")
                self.assertNotIn("outgoing", guest("visit.list")["visit"])
                first = guest("visit.request 7001")["visit"]
                self.assertEqual(first["status"], "pending")
                self.assertEqual(host("visit.list")["visit"]["incoming"], [{**first, "uid": 7002}])
                visit = first["visitId"]
                guest(f"visit.layout 7001 {visit}", "VISIT_UNAVAILABLE")
                host(f"visit.respond 7002 {visit} reject")
                request = guest("visit.request 7001")["visit"]
                self.assertGreater(request["visitId"], visit)
                host(f"visit.respond 7002 {visit} accept", "VISIT_CHANGED")
                visit = request["visitId"]
                host(f"visit.respond 7002 {visit} accept")
                self.assertEqual(guest("visit.list")["visit"]["outgoing"]["status"], "visiting")
                layout = f"visit.layout 7001 {visit}"
                self.assertEqual(guest(layout)["visit"], {"exhibit": None})
                preview = host("gallery.review")["gallery"]
                self.assertTrue(preview["canPublish"])
                session = host("gallery.publish 1 confirm")
                self.assertEqual(session["gallery"]["exhibit"], preview["draft"])
                self.assertEqual(guest(layout)["visit"], {"exhibit": preview["draft"]})
                host("gallery.leave")
                self.assertEqual(guest(layout)["visit"], {"exhibit": preview["draft"]})
                host("gallery.hide")
                self.assertEqual(guest(layout)["visit"], {"exhibit": None})
                guest(f"visit.leave 7001 {visit}")
                guest(layout, "VISIT_UNAVAILABLE")
                renewed = guest("visit.request 7001")["visit"]["visitId"]
                host(f"visit.respond 7002 {renewed} accept")
                host(f"visit.kick 7002 {renewed}")
                guest(f"visit.layout 7001 {renewed}", "VISIT_UNAVAILABLE")
                final = guest("visit.request 7001")["visit"]["visitId"]
                host(f"visit.respond 7002 {final} accept")
            with self.client() as host, self.client(True) as guest:
                guest(f"visit.layout 7001 {final}", "VISIT_UNAVAILABLE")
                self.assertEqual(host("visit.list")["visit"]["visitors"], [])
        self.no_sessions()

    def test_raid_choice_conflict(self):
        with self.raid(180) as (host, guest, opened):
            prompt = opened["raid"]["prompt"]
            self.assertEqual((prompt["step"], prompt["kind"], prompt["choices"]), (1, "spread", {}))
            self.assertEqual(sorted(prompt["required"]), [7001, 7002])
            host("room.turn basic", "RAID_PENDING")
            host("room.resolve 1", "RAID_NOT_EXPIRED")
            guest("room.align 2 3", "RAID_STEP_CHANGED")
            barrier = threading.Barrier(2, timeout=20)
            commands = [(host, "room.align 1 1"), (guest, "room.align 1 2")]

            def submit(pair):
                barrier.wait()
                return pair[0](pair[1], (None, "ROOM_CONFLICT"))

            with ThreadPoolExecutor(max_workers=2) as pool:
                results = list(pool.map(submit, commands))
            self.assertEqual(sum(item["ok"] for item in results), 1)
            success = 0 if results[0]["ok"] else 1
            winner, accepted = commands[success]
            loser, retry = commands[1 - success]
            self.assertTrue(results[1 - success]["roomSyncRequired"])
            winner(accepted, "RAID_ALREADY_ALIGNED")
            loser(retry, "ROOM_SYNC_REQUIRED")
            fresh = loser("room.sync")["room"]
            self.assertEqual(fresh["raid"]["prompt"]["choices"], {str(7001 + success): success + 1})
            solved = loser(retry)["room"]
            raid = solved["raid"]
            self.assertEqual((raid["cleared"], raid["cursor"]), (1, 1))
            self.assertEqual(raid["last"], {"won": True, "timeout": False, "step": 1})
            self.assertEqual(raid["effect"], {"kind": "exposed", "step": 1, "turnsLeft": 2})
            self.assertEqual(solved["fight"]["turn"], opened["fight"]["turn"])
            self.assertEqual(winner("room.sync")["room"], solved)
            loser("room.align 1 1", "RAID_NOT_READY")
            # Drive normal server-computed turns until the second wave.
            players = {7001: host, 7002: guest}
            current = solved
            for _ in range(20):
                if "prompt" in current["raid"]:
                    break
                actor = players[current["turnUid"]]
                actor("room.sync")
                current = actor("room.turn basic")["room"]
            prompt = current["raid"]["prompt"]
            self.assertEqual((prompt["step"], prompt["kind"], prompt["target"]), (2, "focus", 2))
            host("room.sync")
            host("room.align 2 1")
            guest("room.sync")
            mistake = guest("room.align 2 2")["room"]["raid"]
            self.assertEqual(mistake["last"], {"step": 2, "won": False, "timeout": False})
            self.assertEqual(mistake["effect"]["kind"], "pressure")
            self.assertEqual((mistake["cursor"], mistake["cleared"]), (2, 1))
            guest("room.leave")
            host("room.sync")
            host("room.leave")

    def test_raid_perfect_reconnect_and_story(self):
        with self.raid(180, story=True) as (host, guest, current):
            players = {7001: host, 7002: guest}
            for step, kind in enumerate(("spread", "focus", "spread"), start=1):
                prompt = current["raid"]["prompt"]
                self.assertEqual((prompt["step"], prompt["kind"]), (step, kind))
                self.assertEqual(sorted(prompt["required"]), sorted(players))
                guest("room.sync")
                partial = guest(f"room.align {step} 2")["room"]
                if step == 1:
                    resumed = guest("reconnect")
                    self.assertEqual(resumed["room"], partial)
                    self.assertFalse(resumed["roomSyncRequired"])
                    guest("room.align 1 1", "RAID_ALREADY_ALIGNED")
                self.assertEqual(host("room.sync")["room"], partial)
                current = host(f"room.align {step} {prompt.get('target', 1)}")["room"]
                self.assertEqual(current["raid"]["cleared"], step)
                self.assertEqual(current["raid"]["effect"]["kind"], "exposed")
                for _ in range(20):
                    if current["phase"] != "active" or "prompt" in current["raid"]:
                        break
                    actor = players[current["turnUid"]]
                    actor("room.sync")
                    current = actor("room.turn basic")["room"]
            self.assertEqual((current["phase"], current["stageIndex"]), ("cleared", 2))
            self.assertTrue(current["raid"]["fullTeam"])
            for player in players.values():
                self.assertTrue(player("room.sync")["syncRequired"])
                player("claim 10", "SYNC_REQUIRED")
                self.assertEqual(player("sync")["stories"]["10"], "completed")
                self.assertEqual(player("claim 10")["stories"]["10"], "claimed")
                player("dungeon.claim 5", "REWARD_NOT_READY")
            host("room.leave")
            guest("room.sync")
            guest("room.leave")
        for uid in ("7001", "7002"):
            record = self.app.cli("player", "show", uid)["state"]["dungeons"]["5"]
            self.assertEqual((record["clears"], record["perfectRaids"]), (1, 1))

    def test_raid_timeout_requires_resolution(self):
        with self.raid(5) as (host, guest, opened):
            delay = max(0, opened["raid"]["prompt"]["deadline"] - time.time() + 0.15)
            self.assertLess(delay, 10)
            time.sleep(delay)
            guest("room.align 1 2", "RAID_EXPIRED")
            self.assertEqual(host("room.sync")["room"], opened)
            settled = guest("room.resolve 1")["room"]
            self.assertEqual(settled["raid"]["last"], {"step": 1, "won": False, "timeout": True})
            self.assertEqual(settled["raid"]["effect"]["kind"], "pressure")
            self.assertEqual(settled["fight"]["turn"], opened["fight"]["turn"])
            guest("room.resolve 1", "RAID_NOT_READY")
            host("room.sync")
            host("room.leave")
            guest("room.sync")
            guest("room.leave")

    def test_coop_restart_and_single_settlement(self):
        app = self.app
        app.cli("give", "7002", "110", "2147483647")
        with app.running(), self.client() as host, self.client(True) as guest:
            created = host("room.create 4 7 approval")["room"]
            rid = created["id"]
            guest(f"room.join {rid} 7", "ROOM_SYNC_REQUIRED")
            page = guest("room.sync")
            self.assertEqual((page["selfUid"], page["lobbies"][0]["hostUid"]), (7002, 7001))
            self.assertTrue(page["lobbies"][0]["public"])
            guest(f"room.join {rid + 1} 7", "ROOM_NOT_LISTED")
            applied = guest(f"room.apply {rid}")
            self.assertTrue(applied["lobbies"][0]["applied"])
            self.assertGreater(applied["applicationVersion"], created["version"])
            conflict = host("room.invite 7002", "ROOM_CONFLICT")
            self.assertTrue(conflict["roomSyncRequired"])
            self.assertFalse(conflict["syncRequired"])
            host("room.ready on", "ROOM_SYNC_REQUIRED")
            before = host("room.sync")["room"]
            self.assertEqual(before["applications"][0]["uid"], 7002)
            self.assertEqual(before["invites"], [])
            invitation = host("room.respond 7002 accept")["room"]
            self.assertEqual(invitation["invites"], [7002])
            self.assertEqual(len(invitation["members"]), 1)
            self.assertTrue(guest("room.sync")["lobbies"][0]["invited"])
            guest(f"room.join {rid} 7")
            guest("room.start", "HOST_REQUIRED")
            guest("room.ready on")
            host("room.sync")
            host("room.ready on 7")
            self.assertEqual(host("room.start")["room"]["turnUid"], 7001)
            host("fight 1 7", "ROOM_BATTLE_ACTIVE")
            host("room.skip", "TURN_NOT_EXPIRED")
            host("room.handoff 7002", "COOP_NOT_STARTED")
            host("room.startCoop 401")
            handoff = host("room.handoff 7002")["room"]
            self.assertEqual(handoff["turnUid"], 7002)
            self.assertEqual(guest("room.sync")["room"], handoff)
            active = guest("room.turn basic 1")["room"]
            self.assertEqual(active["coop"]["contributors"], [7002])
            self.assertEqual(active["turnUid"], 7001)
            self.assertEqual(active["fight"]["turn"], 1)
        self.no_sessions()

        # Both new sessions see the persisted turn. Neither process remembers
        # a token, pending input or room version from before the restart.
        with app.running(), self.client() as host, self.client(True) as guest:
            self.assertEqual(host("room.sync")["room"], active)
            self.assertEqual(guest("room.sync")["room"], active)
            won = host("room.turn basic")
            self.assertEqual(won["room"]["phase"], "cleared")
            self.assertTrue(won["syncRequired"])
            self.assertTrue(won["room"]["coop"]["qualified"])
            host("room.restart", "SYNC_REQUIRED")
            self.assertEqual(host("sync")["version"], won["version"] + 1)
            self.assertFalse(host("room.sync")["syncRequired"])
            guest("room.turn basic", "ROOM_CONFLICT")
            guest("room.turn basic", "ROOM_SYNC_REQUIRED")
            self.assertTrue(guest("room.sync")["syncRequired"])
            guest("dungeon.claim 4", "SYNC_REQUIRED")
            guest("sync")
            guest("dungeon.claim 4", "STACK_LIMIT")
            app.cli("player", "apply", "7002", "inventory.discard", stdin='{"items":{"110":1}}')
            guest("dungeon.claim 4", "CONFLICT")
            guest("sync")
            claim = guest("dungeon.claim 4")
            self.assertEqual(claim["dungeon"], {"id": 4, "clears": 1, "coopClears": 1, "pending": False})
            self.assertEqual(guest("dungeon.claim 4", "REWARD_NOT_READY")["version"], claim["version"])
            self.assertEqual(host("room.restart")["room"]["phase"], "lobby")
            self.assertIsNone(host("room.leave")["room"])
            self.assertEqual(guest("room.sync")["room"]["hostUid"], 7002)
            guest("room.leave")
        self.no_sessions()
        for uid in ["7001", "7002"]:
            record = app.cli("player", "show", uid)["state"]["dungeons"]["4"]
            self.assertEqual((record["clears"], record["coopClears"], record["roomId"], record["attempt"]),
                             (1, 1, rid, 1))
            self.assertNotIn("pendingRewards", record)

    def test_rescue_reconnect_revive_and_relay(self):
        app = self.app
        path = app.root / "rules.json"
        rules = json.loads(path.read_bytes())
        rules["combat"]["encounters"]["1"]["waves"][0][0]["attack"] = 999
        rules["dungeons"]["3"]["turnSeconds"] = 180
        path.write_text(json.dumps(rules), encoding="utf-8")
        with app.running(), self.client() as host:
            host("room.match 4 7")
            with self.client(True) as guest:
                guest("room.match 4 7")
                guest("room.ready on")
                host("room.sync")
                host("room.ready on")
                host("room.start")
                host("room.startCoop 401")
                host("room.aid", "PLAYER_NOT_DOWN")
                host("room.rescue 7002", "TARGET_NOT_DOWN")
                wiped = host("room.turn basic")["room"]
                self.assertEqual(wiped["members"][0]["hp"], 0)
                alerted = host("room.aid")["room"]
                self.assertGreater(alerted["members"][0]["rescueRequestedAt"], 0)
                for key in ("turnUid", "turnDeadline", "fight"):
                    self.assertEqual(alerted[key], wiped[key])
                host("room.aid", "RESCUE_ALREADY_REQUESTED")
                self.assertEqual(guest("room.sync")["room"], alerted)
                recovered = guest("room.rescue 7001")["room"]
                self.assertEqual(recovered["coop"]["rescuesLeft"], 0)
                self.assertGreater(recovered["members"][0]["hp"], 0)
                self.assertNotIn("rescueRequestedAt", recovered["members"][0])
                self.assertEqual(recovered["turnUid"], 7002)
                guest("room.leave")
                cooldown = guest("room.sync")["publicCooldown"]
                self.assertEqual(cooldown["dungeonId"], 4)
                self.assertGreater(cooldown["expiresAt"], 0)
                guest("room.match 1 7", "PUBLIC_MATCH_COOLDOWN")
                self.assertFalse(guest("room.quick 1")["room"]["public"])
                guest("room.leave")
            self.assertEqual(host("room.sync")["room"]["phase"], "abandoned")
            host("room.leave")
            host("room.quick 4", "DUNGEON_PARTY_SIZE")
            self.assertIsNone(host("room.sync")["room"])
            quick = host("room.quick 3")["room"]
            self.assertEqual((quick["phase"], quick["turnUid"], quick["public"]), ("active", 7001, False))
            self.assertEqual(len(quick["members"]), 1)
            host("room.bindRevive 301")
            host("room.revive", "PLAYER_NOT_DOWN")
            wiped = host("room.turn basic")["room"]
            self.assertEqual(wiped["phase"], "defeat")
            self.assertIn("rescueUntil", wiped)
            wiped = host("room.aid")["room"]
            self.assertIn("rescueRequestedAt", wiped["members"][0])
            with self.client(True) as guest:
                self.assertIsNone(guest("room.sync")["room"])
        with app.running(), self.client() as host:
            self.assertEqual(host("room.sync")["room"], wiped)
            revived = host("room.revive")["room"]
            self.assertEqual(revived["phase"], "active")
            self.assertNotIn("rescueRequestedAt", revived["members"][0])
            self.assertEqual(revived["members"][0]["revivesLeft"], 1)
            host("room.revive", "PLAYER_NOT_DOWN")
            stage = host("room.turn basic")["room"]
            self.assertEqual(stage["stageIndex"], 2)
            self.assertFalse(stage["revive"]["relayActive"])
            host("room.bindRevive 302", "RELAY_REQUIRED")
            host("room.relay 303")
            self.assertTrue(host("room.bindRevive 302")["room"]["members"][0]["reviveBound"])
            host("room.leave")
        self.no_sessions()

    def test_unexpected_disconnect(self):
        with self.app.running(), self.client() as host:
            rid = host("room.create 4 7 approval")["room"]["id"]
            with self.client(True) as guest:
                guest("room.sync")
                guest(f"room.apply {rid}")
                host("room.sync")
                rejected = host("room.respond 7002 reject")["room"]
                self.assertEqual((rejected["invites"], rejected["applications"]), ([], []))
                self.assertFalse(guest("room.sync")["lobbies"][0]["applied"])
                host("room.invite 7002")
            with self.client(True, disconnect=True) as guest:
                guest("room.sync")
                guest(f"room.join {rid} 7")
                waiting = guest("room.ready on")["room"]
            self.assertNotIn("applications", waiting)
            self.assertEqual(host("room.sync")["room"], dict(waiting, applications=[]))
            with self.client(True) as guest:
                guest("room.leave", "ROOM_SYNC_REQUIRED")
                self.assertEqual(guest("room.sync")["room"], waiting)
                guest("room.leave")
            host("room.sync")
            host("room.leave")
        self.no_sessions()

    def test_withdraw(self):
        with self.app.running(), self.client() as host, self.client(True) as guest:
            rid = host("room.create 4 7 approval")["room"]["id"]
            guest("room.sync")
            guest(f"room.apply {rid}")
            self.assertFalse(guest(f"room.withdraw {rid}")["lobbies"][0]["applied"])
            self.assertEqual(host("room.sync")["room"]["applications"], [])
            host("room.leave")
        self.no_sessions()

    def test_private_match_and_bounds(self):
        with self.app.running(), self.client() as host, self.client(True) as guest:
            for line in ("room.create 1 7 1", "room.chat private", "room.ready true", "room.ready on 1 2",
                         "room.join 01 7", "room.sync 9007199254740992", "room.sync -1", "room.kick 2147483648",
                         "room.turn basic 7", "room.turn mend 1", "room.turn basic 1 999", "room.revive 1",
                         "room.align 1", "room.align 0 1", "room.align 9 1", "room.align 1 5", "room.align 1 2 7001",
                         "room.resolve 1 2", "room.resolve 0", "room.resolve 9", "room.quick 1 7", "room.quick 0", "room.aid 7002", "room.handoff 0", "room.respond 7002 yes", "room.rescue -1", "dungeon.claim 4 110 1"):
                self.assertNotIn("command", host(line, "INVALID_COMMAND"))
            rid = host("room.create 1 7")["room"]["id"]
            self.assertEqual(guest("room.sync")["lobbies"], [])
            host("room.invite 7002")
            invitation = guest("room.sync")["lobbies"][0]
            self.assertTrue(invitation["invited"])
            self.assertFalse(invitation["public"])
            host("room.cancelInvite 7002")
            guest(f"room.join {rid} 7", "INVITATION_REQUIRED")
            guest(f"room.join {rid} 7", "ROOM_SYNC_REQUIRED")
            host("room.invite 7002")
            guest("room.sync")
            guest(f"room.join {rid} 7")
            guest("room.ready off 7")
            host("room.sync")
            self.assertEqual(len(host("room.kick 7002")["room"]["members"]), 1)
            guest("room.ready on", "NOT_IN_ROOM")
            self.assertIsNone(guest("room.sync")["room"])
            host("room.leave")
            rid = host("room.match 1 7")["room"]["id"]
            self.assertEqual(guest(f"room.sync {rid}")["lobbies"], [])
            self.assertEqual(guest("room.match 1 7")["room"]["id"], rid)
            guest("room.leave")
            host("room.sync")
            host("room.leave")
        self.no_sessions()


if __name__ == "__main__":
    unittest.main()
