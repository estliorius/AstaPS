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
game.quests.insertOne({
    ownerUid: NumberInt(99), parentQuestId: NumberInt(7100), state: "PARENT_QUEST_STATE_FINISHED",
    isFinished: true, completionRewardGranted: true, childQuests: {"11": {note: canary}}, talks: canary
});
game.quests.insertOne({
    ownerUid: NumberInt(99), parentQuestId: NumberInt(7104), state: "PARENT_QUEST_STATE_NONE",
    isFinished: false, completionRewardGranted: false, childQuests: {"41": {
        mainQuestId: NumberInt(7104), subQuestId: NumberInt(41), state: "QUEST_STATE_UNFINISHED",
        acceptTime: NumberInt(111), finishTime: NumberInt(0), triggers: canary, questVars: canary
    }}
});
game.achievements.insertOne({
    uid: NumberInt(99), achievementList: {
        "7101": {id: NumberInt(7101), status: "Status_REWARD_TAKEN", curProgress: NumberInt(2),
                 totalProgress: NumberInt(2), finishTimestampSec: NumberInt(123), note: canary},
        "7102": {id: NumberInt(7102), status: "Status_UNFINISHED", curProgress: NumberInt(1),
                 totalProgress: NumberInt(3), rewardClaimed: false, data: canary}
    }, takenGoalRewardIdList: [NumberInt(7103)], plugin: canary
});
game.mail.insertMany([false, true].map(claimed => ({
    ownerUid: NumberInt(99), stateValue: NumberInt(1), importance: NumberInt(1),
    isRead: claimed, isAttachmentGot: claimed, sendTime: NumberLong("1700000000"),
    expireTime: NumberLong("4102444800"), plugin: canary,
    mailContent: {title: "快递", content: "mail-private-text", sender: "管理员", extra: canary},
    itemList: [{itemId: NumberInt(45), itemCount: NumberInt(3), itemLevel: NumberInt(1), ghost: canary}]
})));
print(game.runCommand({dbHash: 1}).md5, dispatch.runCommand({dbHash: 1}).md5);
""")


def exercise(container, uri, root, exporter, astaps, original):
    config = root / "synthetic.json"
    source = {"databaseInfo": {
        "game": {"connectionUri": uri, "collection": "fake_game"},
        "server": {"connectionUri": uri, "collection": "fake_dispatch"}},
        "server": {"runMode": "HYBRID"}, "ignored": "excluded-marker"}
    env = dict(os.environ, MONGODB_LOG_ALL="trace", MONGODB_LOG_PATH="stderr")

    ids = root / "mapping.json"
    progress_rules = root / "progress-rules.json"

    def export(target, error=None, *, mail=False, progress=False):
        before = json.dumps(source)
        config.write_text(before)
        options = ["--include-mail"] if mail else []
        if progress:
            options.extend([f"--progress-map={ids}", f"--rules={progress_rules}"])
        p = subprocess.run([exporter, f"--config={config}", f"--output={target}", *options], cwd=root,
                           capture_output=True, text=True, timeout=30, env=env)
        assert p.stderr == "", p.stderr
        assert all(s not in p.stdout for s in ("excluded-marker", "HybridName", "SplitName",
                                                "mongodb://", "mail-private-text", str(root)))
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

    progress_rules.write_text(json.dumps({"world": {
        "quests": {"1": {"target": 1}, "5": {"target": 2, "requires": [1]}},
        "achievements": {"2": {"target": 1, "requiresQuests": [1]}, "3": {"target": 3}},
        "achievementGroups": {"4": {"name": "First", "requires": [2], "rewards": {"45": 1}}}
    }}))
    ids.write_text(json.dumps({"quests": {"7100": 1}}))
    selected = root / "quests-only"
    quest_report = export(selected, progress=True)
    assert quest_report["records"]["quests"] == 2 and "achievements" not in quest_report["records"]
    assert quest_report["validation"]["counts"]["quests"] == 1
    assert quest_report["validation"]["skipped"]["unmappedQuests"] == 1
    assert not (selected / "achievements.jsonl").exists()
    ids.write_text(json.dumps({"quests": {"7100": 999}}))
    export(root / "invalid-map", "UNKNOWN_PROGRESS_TARGET", progress=True)
    ids.write_text(json.dumps({"quests": {"7100": 1, "7104": 5}, "achievements": {"7101": 2, "7102": 3},
                               "achievementGroups": {"7103": 4}}))
    combined = root / "combined"
    report = export(combined, progress=True, mail=True)
    assert report["records"]["achievements"] == 1 and report["records"]["mail"] == 2
    counts = report["validation"]["counts"]
    assert counts["acceptedQuests"] == 1
    assert counts["achievements"] == counts["partialAchievements"] == counts["achievementGroupClaims"] == 1
    for path in combined.iterdir():
        assert stat.S_IMODE(path.stat().st_mode) == 0o600 and "excluded-marker" not in path.read_text()
    assert json.loads((combined / "progress-map.json").read_text()) == json.loads(ids.read_text())
    records = json.loads((combined / "achievements.jsonl").read_text())["achievementList"]
    assert "rewardClaimed" not in records["7101"] and records["7102"]["rewardClaimed"] is False
    assert not (root / "HYBRID" / "quests.jsonl").exists()
    assert not (root / "HYBRID" / "achievements.jsonl").exists()

    with_mail = root / "with-mail"
    projection = export(with_mail, mail=True)
    assert projection["records"]["mail"] == 2
    assert projection["validation"]["counts"]["unclaimedMail"] == 1
    mail_file = with_mail / "mail.jsonl"
    assert stat.S_IMODE(mail_file.stat().st_mode) == 0o600
    assert "excluded-marker" not in mail_file.read_text() and "mail-private-text" in mail_file.read_text()
    assert not (root / "HYBRID" / "mail.jsonl").exists()
    refused = subprocess.run([astaps, "migrate", with_mail, "--json"], cwd=root,
                             capture_output=True, text=True, timeout=30)
    assert refused.returncode == 1 and json.loads(refused.stdout)["error"]["code"] == "MAIL_NOT_REQUESTED"
    imported = subprocess.run([astaps, "migrate", with_mail, "mail.db", "--include-mail", "--json"],
                              cwd=root, text=True, capture_output=True, timeout=30)
    assert imported.returncode == 0 and json.loads(imported.stdout)["published"]
    assert "mail-private-text" not in imported.stdout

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
    settings["native"].update(database="combined.db", rules=progress_rules.name)
    (root / "native.json").write_text(json.dumps(settings))
    full = native("migrate", "combined", "combined.db", "--include-progress", "--include-mail")
    assert full["published"] and full["counts"] == counts
    world = native("player", "show", "99")["state"]["world"]
    assert world["achievements"]["2"]["completedAt"] == 123 and world["achievements"]["3"]["progress"] == 1
    assert world["quests"]["5"] == {"target": 2, "startedAt": 111, "progress": 0}
    assert world["achievementGroups"]["4"]["claimedAt"] == 0 and world["quests"]["1"]["claimedAt"] == 0
    settings["native"].pop("rules")
    settings["native"].update(database="mail.db")
    (root / "native.json").write_text(json.dumps(settings))
    inbox = native("player", "show", "99")["state"]
    assert inbox["lastMailId"] == 2 and inbox["inventory"]["45"] == 2
    assert sorted(m["claimed"] for m in inbox["mail"]) == [False, True]
    unclaimed = next(m for m in inbox["mail"] if not m["claimed"])
    paid = subprocess.run([astaps, "--config=native.json", "player", "apply", "99", "mail.claim", "--json"],
                          input=json.dumps({"id": unclaimed["id"]}), cwd=root, capture_output=True,
                          text=True, timeout=30)
    assert paid.returncode == 0 and native("player", "show", "99")["state"]["inventory"]["45"] == 5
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
