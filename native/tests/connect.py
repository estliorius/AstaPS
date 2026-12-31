"""Exercise authenticated edition routing and initial native data on live local nodes."""
import json
import struct
import unittest

import system


def frames(raw):
    while raw:
        magic, opcode, hlen, size = struct.unpack_from(">HHHI", raw)
        stop = 10 + hlen + size
        if magic != 0x4567 or raw[stop:stop + 2] != b"\x89\xab":
            raise ValueError("malformed server frame")
        yield opcode, raw[10 + hlen:stop]
        raw = raw[stop + 2:]


class Connections(unittest.TestCase):
    def setUp(self):
        app = self.app = system.Native()
        self.addCleanup(app.doCleanups)
        app.setUp()
        self.setup = {"edition": "CN", "region": "local", "version": "7.3.0"}

    def test_native_regions(self):
        app = self.app
        app.config["server"]["dispatch"]["regions"] = [
            {"Name": k, "Title": "测试" + k, "Ip": "127.0.0.1", "Port": app.game,
             "privateExtension": "never-disclose"} for k in ["east", "west"]]
        app.config["native"]["clientRegions"] = {"CN": ["east"], "OS": ["west"]}
        app.save()
        app.create_user()
        with app.running("DISPATCH_ONLY"), app.running("GAME_ONLY"):
            token = app.login()
            self.assertEqual(app.call("/api/v1/connect", self.setup, token=token)[0], 404)
            code, _, discovery = app.call("/api/v1/discovery")
            self.assertEqual(code, 200)
            self.assertNotIn("never-disclose", json.dumps(discovery))
            self.assertEqual(app.call("/api/v1/discovery", port=app.game)[2], discovery)
            for edition, target in (("CN", "east"), ("OS", "west")):
                profile = discovery["data"]["editions"][edition]
                self.assertEqual([r["name"] for r in profile], [target])
                opts = dict(self.setup, edition=edition, restart=True)
                code, _, problem = app.call("/api/v1/connect", opts, token=token, port=app.game)
                self.assertEqual((code, problem["error"]), (422, "REGION_UNAVAILABLE"))
                opts["region"] = target
                self.assertEqual(app.call("/api/v1/connect", opts, token=token, port=app.game)[0], 200)
        for bad in ({"CN": ["absent"]}, {"OS": []}, {"CN": ["east", "east"]}, {"XX": ["east"]}, []):
            app.config["native"]["clientRegions"] = bad
            app.save()
            self.assertFalse(app.cli("--doctor", code=1)["ok"])

    def test_ordered_kcp(self):
        app = self.app
        app.config["native"]["localKcp"] = True
        app.save()
        app.create_user()
        ops = {r["request"]: r for r in app.cli("protocol", "handlers")}
        login = self.encode(ops["PlayerLoginReq"], {"client_version": "7.3.0"})
        with app.running():
            token = app.login()
            meta = app.call("/api/v1/connect", self.setup, token=token)[2]["data"]
            param = {"enter_scene_token": meta["enterSceneToken"]}
            wire = [login, *[self.encode(ops[key], param) for key in
                ["EnterSceneReadyReq", "SceneInitFinishReq", "EnterSceneDoneReq", "PostEnterSceneReq"]]]
            def stream(packets, code=0):
                data = json.dumps({"token": token, "packets": [{"hex": w.hex()} for w in packets]})
                result = app.cli("kcp-stream", str(app.game), stdin=data, code=code)
                self.assertNotIn(token, json.dumps(result))
                return result
            result = stream(wire)
            self.assertTrue(result["ok"])
            self.assertEqual([r["status"] for r in result["responses"]], [200] * 5)
            self.assertEqual(app.call("/api/v1/connect", token=token)[2]["data"]["phase"], "ready")
            self.assertEqual(app.call("/api/v1/session", token=token, method="DELETE")[0], 200)
            self.assertEqual(stream(wire, code=1), {"ok": False, "responses": [
                {"ok": False, "error": "UNAUTHORIZED", "status": 401}]})

    def test_bootstrap(self):
        app = self.app
        app.seed_demo()
        ops = {r["request"]: r for r in app.cli("protocol", "handlers")}
        login = self.encode(ops["PlayerLoginReq"], {"client_version": "7.3.0"})
        endpoint, packet = "/api/v1/connect", "/api/v1/packet"
        with app.running():
            self.assertEqual(app.call(endpoint, self.setup)[0], 401)
            token = app.login()
            self.assertEqual(app.call(packet, login, token=token)[2]["error"], "CONNECTION_REQUIRED")
            meta = app.call(endpoint, self.setup, token=token)[2]["data"]
            self.assertEqual(meta["next"], "PlayerLoginReq")
            self.assertEqual(app.call(endpoint + "/snapshot", token=token)[2]["error"], "LOGIN_REQUIRED")
            self.assertEqual(app.call(packet, login, token=token)[0], 200)
            code, headers, raw = app.call(endpoint + "/snapshot", token=token)
            self.assertEqual(code, 200)
            self.assertNotIn(token.encode(), raw)
            _, record_headers, player = app.call("/api/v1/player", token=token)
            self.assertEqual(headers["ETag"], record_headers["ETag"])
            batch = list(frames(raw))
            self.assertEqual([op for op, _ in batch], [28404, 29090, 28546, 3249, 5424, 23781, 28255])
            avatar = app.cli("protocol", "decode", "AvatarDataNotify", stdin=batch[3][1].hex())
            self.assertEqual(sorted(e["avatar_id"] for e in avatar["avatar_list"]), [7, 8, 9])
            arrival = app.cli("protocol", "decode", "PlayerEnterSceneNotify", stdin=batch[-1][1].hex())
            self.assertEqual(arrival["target_uid"], player["data"]["uid"])
            self.assertEqual(arrival["enter_scene_token"], meta["enterSceneToken"])
            arg = {"enter_scene_token": meta["enterSceneToken"]}
            steps = ["EnterSceneReadyReq", "SceneInitFinishReq", "EnterSceneDoneReq", "PostEnterSceneReq"]
            wire = [self.encode(ops[k], arg) for k in steps]
            self.assertEqual(app.call(packet, wire[2], token=token)[2]["error"], "CONNECTION_SEQUENCE")
            for index, frame in enumerate(wire):
                resume = app.call(endpoint, self.setup, token=token)[2]["data"]
                self.assertEqual(resume["next"], steps[index])
                self.assertEqual(resume["enterSceneToken"], meta["enterSceneToken"])
                code, _, answer = app.call(packet, frame, port=app.game, token=token)
                self.assertEqual(code, 200)
                self.assertEqual(list(frames(answer))[0][0], ops[steps[index]]["responseOpcode"])
            self.assertEqual(app.call(endpoint, token=token)[2]["data"]["phase"], "ready")
            self.assertEqual(app.call("/api/v1/player", token=token)[2], player)
            renewed = app.login()
            self.assertEqual(app.call(endpoint, token=token)[0], 401)
            self.assertEqual(app.call(endpoint, token=renewed)[2]["error"], "CONNECTION_REQUIRED")
            app.call(endpoint, self.setup, token=renewed)
            self.assertEqual(app.call(packet, login, token=renewed)[0], 200)
            self.assertEqual(app.call(packet, wire[0], token=renewed)[2]["error"], "STALE_SCENE")
            self.assertEqual(app.call(endpoint, token=renewed, method="DELETE")[0], 200)
            self.assertEqual(app.call(endpoint, token=renewed)[2]["error"], "CONNECTION_REQUIRED")
            app.call(endpoint, self.setup, token=renewed)
        with app.running():
            self.assertEqual(app.call(endpoint, token=renewed)[2]["error"], "CONNECTION_REQUIRED")
            self.assertEqual(app.call(endpoint, self.setup, token=renewed)[0], 200)

    def encode(self, route, message):
        data = self.app.cli("protocol", "encode", route["request"], stdin=json.dumps(message))
        return system.frame(route["opcode"], bytes.fromhex(data["hex"]))


if __name__ == "__main__":
    unittest.main(verbosity=2)
