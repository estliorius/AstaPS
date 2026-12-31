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

    def test_binary_entry(self):
        app = self.app
        app.create_user()
        ops = {r["request"]: r for r in app.cli("protocol", "handlers")}
        take = ops["GetPlayerTokenReq"]
        login = ops["PlayerLoginReq"]
        info = {"client_version": self.setup["version"], "auth_appid": "io.xiaohua.astaps",
                "channel_id": 2, "sub_channel_id": 1, "uid": 7001}
        packet, connect = "/api/v1/packet", "/api/v1/connect"
        with app.running("DISPATCH_ONLY"), app.running("GAME_ONLY"):
            data = app.call("/api/v1/discovery", port=app.game)[2]["data"]
            self.assertEqual(data["binaryEntry"]["channels"], {"CN": 2, "OS": 1})
            self.assertEqual(data["binaryEntry"]["ticketSeconds"], 30)
            start = self.encode(take, info)
            self.assertEqual(app.call(packet, start, port=app.game)[0], 401)
            token = app.login()
            def send(wire, key=token):
                return app.call(packet, wire, token=key, port=app.game)
            code, _, raw = send(start)
            self.assertEqual(code, 200)
            self.assertNotIn(token.encode(), raw)
            op, value = next(frames(raw))
            self.assertEqual(op, take["responseOpcode"])
            grant = app.cli("protocol", "decode", "GetPlayerTokenRsp", stdin=value.hex())
            self.assertEqual(grant["uid"], 7001)
            self.assertTrue(grant["token"].startswith("local."))
            self.assertEqual(send(start, grant["token"])[0], 401)
            current = app.call(connect, port=app.game, token=token)[2]["data"]
            self.assertEqual(current["enterSceneToken"], grant["tag"])
            self.assertTrue(current["ticketRequired"])
            self.assertNotIn(grant["token"], json.dumps(current))
            entry = {"client_version": self.setup["version"]}
            self.assertEqual(send(self.encode(login, entry))[2]["error"], "ENTRY_TICKET_REQUIRED")
            params = self.encode(login, dict(entry, token=grant["token"]))
            self.assertEqual(send(params)[0], 200)
            self.assertEqual(send(start)[2]["error"], "CONNECTION_SEQUENCE")
            refreshed = app.login()
            self.assertEqual(send(params)[0], 401)
            self.assertEqual(send(params, refreshed)[2]["error"], "CONNECTION_REQUIRED")
            self.assertEqual(send(start, refreshed)[0], 200)
            self.assertEqual(send(params, refreshed)[2]["error"], "INVALID_ENTRY_TICKET")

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

    def test_opt_in_directory(self):
        app = self.app
        app.create_user()
        app.cli("account", "create", "private-second", "7002", stdin=app.password)
        app.cli("player", "apply", "7002", "profile.update",
                stdin=json.dumps({"nickname": "Courier", "level": 7, "avatarId": 12, "signature": "private"}))
        endpoint = "/api/v1/connect"
        online, web = endpoint + "/online", endpoint + "/web"
        ops = {r["request"]: r for r in app.cli("protocol", "handlers")}
        request = self.encode(ops["GetOnlinePlayerListReq"], {})
        expected = [{"uid": 7002, "nickname": "Courier", "level": 7, "avatarId": 12}]

        def get(token, path=online, body=None, status=200):
            code, _, result = app.call(path, body, token=token, port=app.game)
            self.assertEqual(code, status)
            return result["data"] if code == 200 else result["error"]

        def other():
            return app.call("/api/v1/login", dict(app.account, username="private-second"))[2]["data"]["token"]

        def share(token):
            result = get(token, web, self.setup)
            self.assertEqual(result["phase"], "ready")
            self.assertFalse(result["visible"])
            self.assertTrue(get(token, online, {"visible": True})["visible"])

        with app.running("DISPATCH_ONLY"), app.running("GAME_ONLY"):
            a, b = app.login(), other()
            self.assertEqual(get(None, web, self.setup, 401), "UNAUTHORIZED")
            self.assertEqual(get(a, status=422), "CONNECTION_REQUIRED")
            self.assertEqual(get(a, web, dict(self.setup, uid=7002), 422), "INVALID_FIELDS")
            get(a, endpoint, self.setup)
            self.assertEqual(get(a, online, {"visible": True}, 422), "SCENE_NOT_READY")
            share(a)
            self.assertFalse(get(b, web, self.setup)["visible"])
            self.assertEqual(get(a), {"edition": "CN", "region": "local", "visible": True, "players": []})
            self.assertEqual(get(b, online, {"visible": 1}, 422), "INVALID_FIELDS")
            self.assertEqual(get(b, online, {"uid": 7001, "visible": True}, 422), "INVALID_FIELDS")
            share(b)
            self.assertEqual(get(a)["players"], expected)
            self.assertEqual(get(a, online + "?after=7002")["players"], [])
            for query in ("after=-1", "after=2147483648", "after=1&after=2", "other=1"):
                self.assertEqual(get(a, online + "?" + query, status=422), "INVALID_CURSOR")
            code, _, packed = app.call("/api/v1/packet", request, token=a, port=app.game)
            self.assertEqual(code, 200)
            opcode, body = next(frames(packed))
            self.assertEqual(opcode, ops["GetOnlinePlayerListReq"]["responseOpcode"])
            self.assertEqual(app.cli("protocol", "decode", "GetOnlinePlayerListRsp", stdin=body.hex()),
                             {"player_info_list": [{"uid": 7002, "nickname": "Courier",
                                                    "player_level": 7, "avatar_id": 12}]})
            get(b, online, {"visible": False})
            self.assertEqual(get(a)["players"], [])
            get(b, online, {"visible": True})
            get(a, "/api/v1/social", {"action": "friend.block", "args": {"targetUid": 7002}})
            self.assertEqual(get(a)["players"], [])
            self.assertEqual(get(b)["players"], [])
            get(a, "/api/v1/social", {"action": "friend.unblock", "args": {"targetUid": 7002}})
            self.assertEqual(get(a)["players"], expected)
            self.assertFalse(get(b, web, dict(self.setup, edition="OS", restart=True))["visible"])
            get(b, online, {"visible": True})
            self.assertEqual(get(a)["players"], [])
            self.assertEqual(get(b)["players"], [])
            get(b, web, dict(self.setup, restart=True))
            share(b)
            self.assertEqual(get(a)["players"], expected)
            b = other()
            self.assertEqual(get(a)["players"], [])
            share(b)
            self.assertEqual(get(a)["players"], expected)
            self.assertEqual(app.call("/api/v1/session", token=b, method="DELETE")[0], 200)
            self.assertEqual(get(a)["players"], [])
            b = other()
            share(b)
            app.cli("account", "disable", "7002")
            self.assertEqual(get(a)["players"], [])
            self.assertEqual(get(b, status=401), "UNAUTHORIZED")

    def test_scene_snapshot(self):
        app = self.app
        app.seed_demo()
        path = "/api/v1/connect/scene"
        world = "/api/v1/connect/map"
        with app.running():
            endpoints = app.call("/api/help")[2]["data"]["endpoints"]
            self.assertIn(world, endpoints)
            self.assertIn(path, endpoints)
            self.assertEqual(app.call(path)[0], 401)
            for profile in ["OS", "CN"]:
                token = app.login()
                previous = app.call("/api/v1/player", token=token)[2]["data"]
                self.assertEqual(app.call(path, token=token)[2]["error"], "CONNECTION_REQUIRED")
                opts = dict(self.setup, edition=profile)
                self.assertEqual(app.call("/api/v1/connect", opts, token=token)[0], 200)
                self.assertEqual(app.call(path, token=token)[2]["error"], "SCENE_NOT_READY")
                self.assertEqual(app.call(world, token=token)[2]["error"], "SCENE_NOT_READY")
                self.assertEqual(app.call("/api/v1/connect/web", opts, token=token)[0], 200)
                def apply(action, **args):
                    nonlocal previous
                    body = {"version": previous["version"], "action": action, "args": args}
                    code, _, result = app.call("/api/v1/actions", body, token=token)
                    self.assertEqual(code, 200, result.get("error"))
                    previous = result["data"]

                def pull(expected):
                    status, headers, raw = app.call(path, token=token, port=app.game)
                    self.assertEqual(status, 200)
                    self.assertNotIn(token.encode(), raw)
                    self.assertNotIn(b"pendingRewards", raw)
                    _, other, player = app.call("/api/v1/player", token=token)
                    self.assertEqual(headers["ETag"], other["ETag"])
                    self.assertEqual(player["data"]["version"], previous["version"])
                    batch = list(frames(raw))
                    self.assertEqual([op for op, _ in batch], expected)
                    return [body for _, body in batch]

                basic = [28216, 28560, 23648]
                if profile == "OS":
                    self.assertEqual(app.call(path, token=token)[2]["error"], "NO_ACTIVE_SCENE")
                    apply("scene.enter", sceneId=1)
                    self.assertEqual(pull(basic), pull(basic))
                    status, headers, content = app.call(world, token=token)
                    self.assertEqual(status, 200)
                    view = content["data"]
                    self.assertEqual(headers["ETag"], '"' + str(previous["version"]) + '"')
                    self.assertEqual(view["version"], previous["version"])
                    self.assertEqual(view["position"], [0, 0, 0])
                    self.assertEqual(view["uid"], 7001)
                    self.assertTrue(view["entities"])
                    self.assertFalse(view["devices"])
                    self.assertEqual(view["offers"][0]["bargainId"], 81)
                    self.assertEqual(view["sculptures"], [])
                    self.assertEqual(view["fireworks"], {})
                    self.assertEqual([entry["id"] for entry in view["transit"]["layers"]], [91])
                    for key in ("inventory", "reserve", "onInteract", "pendingRewards", "token"):
                        self.assertNotIn(key, json.dumps(view))
                    apply("field.start", fieldId=1, avatarId=7)
                self.assertEqual(app.call(world, token=token)[2]["error"], "FIELD_IN_PROGRESS")
                # Renewing the login on a new profile must reuse the committed simulation.
                active = pull(basic + [20522, 118, 27528])
                self.assertEqual(active, pull(basic + [20522, 118, 27528]))
                pos = app.cli("protocol", "decode", "ScenePlayerLocationNotify", stdin=active[1].hex())
                self.assertEqual([p["uid"] for p in pos["player_loc_list"]], [7001])
                self.assertEqual(app.call("/api/v1/session", method="DELETE", token=token)[0], 200)
                self.assertEqual(app.call(path, token=token)[0], 401)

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
