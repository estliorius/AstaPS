"""Two authenticated accounts and two actual game nodes sharing a local SQLite file."""
from concurrent.futures import ThreadPoolExecutor
from contextlib import contextmanager
import json
import secrets
import threading
import unittest

import system


PATH = "/api/v1/dungeons"


class Dungeons(unittest.TestCase):
    def setUp(self):
        app = self.app = system.Native()
        self.addCleanup(app.doCleanups)
        app.setUp()
        app.seed_demo()
        self.guest = {"username": "crew", "password": secrets.token_hex(18)}
        app.cli("account", "create", "crew", "7002", stdin=self.guest["password"])
        app.cli("player", "apply", "7002", "avatar.grant", stdin='{"avatarId":7}')
        app.cli("give", "7002", "110", "2147483647")
        # A deterministic two-hit encounter isolates the last-turn write.
        rules_path = app.root / "rules.json"
        rules = json.loads(rules_path.read_bytes())
        rules["dungeons"]["1"]["encounterId"] = 1
        rules["dungeons"]["1"]["minPlayers"] = 2
        rules_path.write_text(json.dumps(rules), encoding="utf-8")

    @contextmanager
    def second_node(self):
        app = self.app
        original = app.game
        with system.ports(1) as (spare,):
            app.game = app.config["server"]["game"]["bindPort"] = spare
        app.save()
        try:
            with app.running("GAME_ONLY"):
                yield spare
        finally:
            app.game = app.config["server"]["game"]["bindPort"] = original
            app.save()

    def request(self, user, payload=None, *, status=200, error=None, port=None):
        code, headers, result = self.app.call(PATH, payload, token=user, port=port)
        self.assertEqual(code, status, result)
        self.assertEqual(headers["Cache-Control"], "no-store")
        if error:
            self.assertEqual(result["error"], error)
        if code == 200:
            return result["data"]

    def player(self, user):
        return self.app.call("/api/v1/player", token=user)[2]["data"]

    def personal(self, user, action, args, code=200):
        revision = self.player(user)["version"]
        request = {"action": action, "args": args, "version": revision}
        result = self.app.call("/api/v1/actions", request, token=user)
        self.assertEqual(result[0], code, result[2])

    def test_concurrent_matching(self):
        app = self.app
        with app.running(), self.second_node() as second:
            host = app.login()
            guest = app.call("/api/v1/login", self.guest)[2]["data"]["token"]
            payload = {"action": "match", "args": {"dungeonId": 1, "avatarId": 7}}
            gate = threading.Barrier(2, timeout=10)

            def match(user, port):
                gate.wait()
                return self.request(user, payload, port=port)["room"]

            with ThreadPoolExecutor(max_workers=2) as pool:
                first = pool.submit(match, host, app.web)
                other = pool.submit(match, guest, second)
                left, right = first.result(), other.result()
            self.assertEqual(left["id"], right["id"])
            self.assertNotEqual(left["version"], right["version"])
            result = self.request(host)["room"]
            self.assertTrue(result["public"])
            self.assertEqual({m["uid"] for m in result["members"]}, {7001, 7002})
            self.assertEqual(result, self.request(guest, port=second)["room"])
            code, headers, _ = app.call(PATH, token=host)
            self.assertEqual(code, 200)
            cached = {"If-None-Match": headers["ETag"]}
            code, same, body = app.call(PATH, token=host, headers=cached, port=second)
            self.assertEqual((code, body, same["ETag"]), (304, b"", cached["If-None-Match"]))
            self.assertEqual(app.call(PATH, token=guest, headers=cached)[0], 200)
            self.assertEqual(app.call(PATH, headers=cached)[0], 401)
            self.request(guest, {"roomId": result["id"], "version": result["version"],
                                 "action": "chat", "args": {"text": "Visible"}})
            code, headers, messages = app.call(PATH, token=host, headers=cached)
            self.assertEqual(code, 200)
            self.assertEqual(messages["data"]["room"]["messages"][-1]["text"], "Visible")
            blocked = {"action": "friend.block", "args": {"targetUid": 7002}}
            self.assertEqual(app.call("/api/v1/social", blocked, token=host)[0], 200)
            code, _, hidden = app.call(PATH, token=host, headers={"If-None-Match": headers["ETag"]}, port=second)
            self.assertEqual(code, 200)
            self.assertEqual(hidden["data"]["room"]["messages"], [])
            self.request(guest, payload, status=422, error="ALREADY_IN_ROOM")

    def test_restart_and_concurrent_claim(self):
        app = self.app
        room = None

        def command(action, **args):
            payload = {"action": action, "args": args}
            if action != "create":
                payload.update(version=room["version"], roomId=room["id"])
            return payload

        def act(token, action, **args):
            nonlocal room
            room = self.request(token, command(action, **args))["room"]

        with app.running():
            self.request(None, status=401)
            host = app.login()
            guest = app.call("/api/v1/login", self.guest)[2]["data"]["token"]
            for query in ["after=-1", "after=4.0", "after=0&after=1", "uid=7001"]:
                self.assertEqual(app.call(PATH + "?" + query, token=guest)[0], 422)
            act(host, "create", dungeonId=1, avatarId=7)
            self.assertEqual(self.request(guest), {"room": None, "lobbies": []})
            self.request(guest, command("join", avatarId=7), status=422, error="INVITATION_REQUIRED")
            act(host, "invite", uid=7002)
            invitation = self.request(guest)["lobbies"][0]
            self.assertEqual(set(invitation), {"id", "version", "dungeonId", "hostUid", "count", "invited", "public"})
            self.assertIs(invitation["public"], False)
            self.assertTrue(invitation["invited"])
            act(host, "cancelInvite", uid=7002)
            self.request(guest, command("join", avatarId=7), status=422, error="INVITATION_REQUIRED")
            act(host, "invite", uid=7002)
            act(guest, "join", avatarId=7)
            self.request(guest, command("start"), status=422, error="HOST_REQUIRED")
            self.request(host, command("chat", text="🛶" * 161), status=422, error="TEXT_TOO_LONG")
            act(host, "chat", text="灯塔集合")
            self.assertEqual(self.request(guest)["room"]["messages"][-1]["uid"], 7001)
            act(host, "ready", ready=True)
            act(guest, "ready", ready=True)
            act(host, "start")
            self.assertEqual(room["turnUid"], 7001)
            self.request(guest, command("turn", skill="basic"), status=422, error="TURN_REQUIRED")
            self.request(host, command("turn", skill="basic", damage=999), status=422)
            self.request(guest, command("skip"), status=422, error="TURN_NOT_EXPIRED")
            act(host, "turn", skill="basic")
            self.assertEqual(room["turnUid"], 7002)
            self.assertNotIn("definition", room)
            self.assertNotIn("waves", room["fight"])
            before = [self.player(t) for t in (host, guest)]
        with app.running(), self.second_node() as second:
            self.assertEqual(self.request(guest, port=second)["room"], room)
            final_turn = command("turn", skill="basic")
            gate = threading.Barrier(2, timeout=10)

            def submit(port):
                gate.wait()
                return app.call(PATH, final_turn, token=guest, port=port)[0]

            with ThreadPoolExecutor(max_workers=2) as pool:
                self.assertEqual(sorted(pool.map(submit, [app.web, second])), [200, 409])
            self.request(guest, final_turn, status=409, error="CONFLICT")
            room = self.request(host)["room"]
            self.assertEqual(room["phase"], "cleared")
            self.assertEqual(self.request(guest, port=second)["room"], room)
            for token, prior in zip((host, guest), before):
                current = self.player(token)
                self.assertEqual(current["version"], prior["version"] + 1)
                self.assertEqual(current["state"]["dungeons"]["1"]["clears"], 1)
            self.assertEqual(self.player(guest)["state"]["dungeons"]["1"]["pendingRewards"], {"101": 3, "110": 1})
            self.personal(guest, "dungeon.claim", {"dungeonId": 1}, 422)
            self.personal(guest, "inventory.discard", {"items": {"110": 1}})
            self.personal(guest, "dungeon.claim", {"dungeonId": 1})
            self.personal(guest, "dungeon.claim", {"dungeonId": 1}, 422)
            self.assertEqual(self.player(guest)["state"]["inventory"], {"101": 3, "110": 2147483647})
            act(host, "restart")
            act(guest, "ready", ready=True)
            act(host, "ready", ready=True)
            act(host, "start")
            act(guest, "leave")
            room = self.request(host)["room"]
            self.assertEqual(room["phase"], "abandoned")
            self.assertEqual(self.player(host)["state"]["dungeons"]["1"]["clears"], 1)
            act(host, "leave")
            act(guest, "create", dungeonId=1, avatarId=7, public=True)
            lobbies = self.request(host)["lobbies"]
            self.assertEqual(len(lobbies), 1)
            self.assertIs(lobbies[0]["public"], True)
            self.assertEqual(app.call(PATH + "?after=" + str(room["id"]), token=host)[2]["data"]["lobbies"], [])
            act(host, "join", avatarId=7)
            app.call("/api/v1/session", token=guest, method="DELETE")
            self.request(guest, command("leave"), status=401, port=second)
            guest = app.call("/api/v1/login", self.guest)[2]["data"]["token"]
            act(guest, "leave")
            self.assertEqual(self.request(host)["room"]["hostUid"], 7001)


if __name__ == "__main__":
    unittest.main()
