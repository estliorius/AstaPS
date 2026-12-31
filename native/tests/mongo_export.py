"""Manual integration test. Requires a local Docker daemon with mongo:7.0 cached."""

import json
import os
from pathlib import Path
import stat
import subprocess
import sys
import tempfile
import time


def docker(*args, **options):
    return subprocess.run(["docker", *args], capture_output=True, text=True, timeout=40,
                          check=True, **options).stdout.strip()


def seed(container):
    # Artificial canaries only. No connection to the operator's database.
    return docker("exec", "-i", container, "mongosh", "--quiet", "--norc", "--file", "/dev/stdin",
                  input="""
const game = db.getSiblingDB("fake_game");
const dispatch = db.getSiblingDB("fake_dispatch");
const canary = "excluded-marker";
const account = {_id: "17", reservedPlayerId: NumberInt(99), password: canary, token: canary,
                 permissions: [canary], sessionKey: canary, bannedByIp: canary, email: canary};
game.accounts.insertOne({...account, username: "HybridName"});
dispatch.accounts.insertOne({...account, username: "SplitName"});
game.players.insertOne({
    _id: NumberLong("99"), accountId: "17", nickname: "测试", signature: "你好",
    profileFrameId: NumberInt(4), nameCardList: [NumberInt(6),NumberInt(7)],
    showNameCardList: canary, showAvatars: canary, flyCloakList: [NumberInt(12)],
    chatEmojiIdList: [NumberInt(22), NumberInt(11)],
    mapMarks: {[canary]: {sceneId: NumberInt(3), mapLayerId: NumberInt(2), name: "海边",
                        position: {x: -3.5, y: NumberInt(0), z: 4.25, flag: canary}, secret: canary,
                        mapMarkPointType: "MapMarkPointType_MINE", mapMarkFromType: "MapMarkFromType_NOE"}},
    birthday: {month: NumberInt(2), day: NumberInt(29), note: canary},
    properties: {"10013": NumberInt(55), "10015": NumberLong("8"), "10014": canary},
    teamManager: {currentTeamIndex: NumberInt(2), currentCharacterIndex: NumberInt(0),
                  secret: canary, teams: {"1": null, "2": {name: "探索", avatars: [NumberInt(20)],
                                                         token: canary}}},
    unlockedScenePoints: {"3": [NumberInt(9), NumberInt(12)]},
    forceLockedScenePoints: {"3": []}, pendingTransPointRewards: {}, transPointRewardSnapshots: {},
    privateData: canary, sessionKey: canary
});
game.avatars.insertMany([
    {ownerId: NumberInt(99), avatarId: NumberInt(20), trialAvatarId: NumberInt(0), flyCloak:NumberInt(12),
     costume:NumberInt(13), skillLevelMap: {"701": NumberInt(2)}, talentIdList: [NumberInt(7101)],
     fetterLevel:NumberInt(4), rewardedFetterLevels:[NumberInt(2)], extra: canary},
    {ownerId: NumberInt(99), avatarId: NumberInt(30), trialAvatarId: NumberInt(1)}
]);
game.items.insertMany([
    {ownerId: NumberInt(99), itemId: NumberInt(45), count: NumberLong("2"), level: NumberInt(0),
     flags: canary},
    {ownerId: NumberInt(99), itemId: NumberInt(46), count: NumberInt(1), level: NumberInt(1),
     affixes: [NumberInt(1)], locked: true, equipCharacter: NumberInt(20)}
]);
print(game.runCommand({dbHash: 1}).md5, dispatch.runCommand({dbHash: 1}).md5);
""")


def exercise(container, uri, root, exporter, astaps, original):
    config = root / "synthetic.json"
    source = {"databaseInfo": {
        "game": {"connectionUri": uri, "collection": "fake_game"},
        "server": {"connectionUri": uri, "collection": "fake_dispatch"}},
        "server": {"runMode": "HYBRID"}, "ignored": "excluded-marker"}
    env = dict(os.environ, MONGODB_LOG_ALL="trace", MONGODB_LOG_PATH="stderr")

    def export(target, error=None):
        before = json.dumps(source)
        config.write_text(before)
        p = subprocess.run([exporter, f"--config={config}", f"--output={target}"], cwd=root,
                           capture_output=True, text=True, timeout=30, env=env)
        assert p.stderr == "", p.stderr
        assert all(s not in p.stdout for s in ("excluded-marker", "HybridName", "SplitName",
                                                "mongodb://", str(root)))
        assert config.read_text() == before
        assert not list(root.glob(".astaps-export-*"))
        result = json.loads(p.stdout)
        assert result["ok"] == (error is None), result
        assert p.returncode == int(error is not None), result
        if error:
            assert result["error"]["code"] == error, result
            if error != "DESTINATION_EXISTS":
                assert not target.exists()
        return result

    for mode in ["HYBRID", "DISPATCH_ONLY", "GAME_ONLY"]:
        source["server"]["runMode"] = mode
        target = root / mode
        result = export(target)
        assert result["records"] == {"accounts": 1, "players": 1, "avatars": 2, "items": 2}
        assert stat.S_IMODE(target.stat().st_mode) == 0o700
        assert {f.name for f in target.iterdir()} == {k + ".jsonl" for k in result["records"]}
        for file in target.iterdir():
            assert stat.S_IMODE(file.stat().st_mode) == 0o600
            assert "excluded-marker" not in file.read_text()
        account = json.loads((target / "accounts.jsonl").read_text())
        assert account["username"] == ("HybridName" if mode == "HYBRID" else "SplitName")
        assert set(account) == {"_id", "username", "reservedPlayerId"}
        player = json.loads((target / "players.jsonl").read_text())
        assert player["_id"] == {"$numberLong": "99"}
        assert player["properties"] == {"10013": {"$numberInt": "55"}, "10015": {"$numberLong": "8"}}
        assert player["teamManager"]["teams"]["2"]["name"] == "探索"
        assert player["mapMarks"][0]["position"]["x"] == {"$numberDouble": "-3.5"}
        assert player["chatEmojiIdList"] == [{"$numberInt": "22"}, {"$numberInt": "11"}]
        items = [json.loads(line) for line in (target / "items.jsonl").read_text().splitlines()]
        gear = next(item for item in items if item["itemId"] == {"$numberInt": "46"})
        assert gear["locked"] is True and gear["equipCharacter"] == {"$numberInt": "20"}
        validation = result["validation"]
        assert validation["dryRun"] and not validation["published"]
        assert validation["counts"]["teams"] == validation["counts"]["balances"] == 1
        assert validation["counts"]["waypoints"] == validation["counts"]["stacks"] == 2
        assert validation["counts"]["mapMarks"] == 1 and validation["counts"]["emojiIds"] == 2
        assert validation["skipped"]["equipmentRows"] == validation["skipped"]["trialAvatars"] == 1
        assert validation["skipped"]["emptyTeams"] == 1
        export(target, "DESTINATION_EXISTS")

    empty = root / "empty"
    empty.mkdir()
    export(empty, "DESTINATION_EXISTS")
    assert not list(empty.iterdir())
    link = root / "link"
    link.symlink_to(root / "missing")
    export(link, "DESTINATION_EXISTS")
    assert link.is_symlink()

    bad = root / "failed"
    source["server"]["runMode"] = "excluded-marker"
    export(bad, "INVALID_MODE")
    source["server"]["runMode"] = "GAME_ONLY"
    game = source["databaseInfo"]["game"]
    game["collection"] = "fake_missing"
    export(bad, "MISSING_COLLECTION")
    game["collection"] = "fake_game"
    game["connectionUri"] = "mongodb://localhost:excluded-marker/"
    export(bad, "DRIVER_FAILED")
    game["connectionUri"] = uri
    unchanged = docker("exec", "-i", container, "mongosh", "--quiet", "--norc", "--file", "/dev/stdin",
                       input="""
const game = db.getSiblingDB("fake_game");
const dispatch = db.getSiblingDB("fake_dispatch");
print(game.runCommand({dbHash: 1}).md5, dispatch.runCommand({dbHash: 1}).md5);
game.players.updateOne({}, {$set:{transPointRewardSnapshots:{"3:9":{privateData:"excluded-marker"}}}});
""")
    assert original and unchanged == original
    failed = export(bad, "UNSETTLED_WAYPOINT_REWARD")
    assert failed["validation"]["error"] == failed["error"]
    assert failed["error"]["collection"] == "players" and failed["error"]["line"] == 1

    migrated = subprocess.run([astaps, "migrate", "HYBRID", "new.sqlite3", "--json"], cwd=root,
                              text=True, capture_output=True, timeout=30)
    report = json.loads(migrated.stdout)
    assert migrated.returncode == 0 and report["published"], report
    assert report["counts"] == validation["counts"]

    def native(*args):
        result = subprocess.run([astaps, "--config=native.json", *args, "--json"], cwd=root,
                                text=True, capture_output=True, check=True, timeout=30)
        return json.loads(result.stdout)

    native("--init-config")
    settings = json.loads((root / "native.json").read_text())
    settings["native"].update(database="equipment.sqlite3", rules="rules.json")
    (root / "native.json").write_text(json.dumps(settings))
    (root / "rules.json").write_text(json.dumps({"equipment": {"types": {"46": {"slot": 2}}}}))
    dry = native("migrate", "HYBRID")
    assert dry["dryRun"] and dry["counts"]["equipmentRows"] == 1 and dry["skipped"]["equipmentRows"] == 0
    assert not (root / "equipment.sqlite3").exists()
    run = native("migrate", "HYBRID", "equipment.sqlite3")
    assert run["published"] and run["counts"] == dry["counts"]
    state = native("player", "show", "99")["state"]
    assert state["profile"]["emoji"] == {"emojiIds": [22, 11], "setIds": []}
    assert state["markers"] == [{"sceneId": 3, "layerId": 2, "name": "海边", "position": [-3.5, 0, 4.25],
                                 "type": 3, "source": 0, "monsterId": 0, "questId": 0}]
    assert state["equipment"] == {"lastId": 1, "items": {
        "1": {"itemId": 46, "slot": 2, "avatarId": 20, "locked": True, "level": 1}}}
    assert "46" not in state["inventory"]
    assert state["profile"]["frameId"] == 4 and "showcase" not in state["profile"]
    assert state["profile"]["unlocks"] == {"frame":[4], "nameCard":[6,7], "flyCloak":[12], "costume":[13]}
    avatar = state["world"]["avatars"]["20"]
    assert avatar["appearance"] == {"flyCloak":12, "costume":13}
    assert avatar["skillLevelMap"] == {"701":2} and avatar["talentIdList"] == [7101]
    assert avatar["rewardedFetterLevels"] == [2] and "fetterRewardFloor" not in avatar


def main():
    if len(sys.argv) != 3:
        raise SystemExit("Usage: python3 mongo_export.py PATH_TO_EXPORTER PATH_TO_ASTAPS")
    exporter, astaps = [Path(name).resolve(strict=True) for name in sys.argv[1:]]
    container = docker("run", "--rm", "--detach", "--pull=never", "--cpus=1",
                       "--name", "astaps-native-mongo-test", "-p", "127.0.0.1::27017",
                       "--tmpfs", "/data/db", "--tmpfs", "/data/configdb", "mongo:7.0",
                       "--wiredTigerCacheSizeGB", "0.25", "--quiet")
    try:
        address = docker("port", container, "27017/tcp")
        assert address.startswith("127.0.0.1:") and address.split(":")[1].isdigit()
        for attempt in range(20):
            try:
                docker("exec", container, "mongosh", "--quiet", "--norc", "--eval",
                       "db.runCommand({ping: 1})")
                break
            except subprocess.CalledProcessError:
                if attempt == 19:
                    raise
                time.sleep(0.25)
        original = seed(container)
        with tempfile.TemporaryDirectory() as tmp:
            exercise(container, f"mongodb://{address}/?directConnection=true", Path(tmp),
                     exporter, astaps, original)
        print("MongoDB projection and migration passed")
    finally:
        docker("rm", "--force", container)


if __name__ == "__main__":
    main()
