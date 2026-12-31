"""Play through the local demo's story, scene and battle from the player center."""
import os
from pathlib import Path
import shutil
from urllib.parse import urlsplit

from playwright.sync_api import expect, sync_playwright

import system


def exercise(test, browser):
    origin = f"http://{system.HOST}:{test.web}"
    page = browser.new_page(viewport={"width": 1366, "height": 860}, locale="zh-CN", service_workers="block")
    page.set_default_timeout(10000)
    failures = []
    page.on("pageerror", lambda error: failures.append(str(error)))
    def console_message(msg):
        if msg.type != "error":
            return
        # Chromium reports the intentional, version-conflicting tick below.
        if msg.location.get("url") == origin + "/api/v1/actions" and "409" in msg.text:
            return
        failures.append(msg.text)

    page.on("console", console_message)

    def restrict(route):
        if urlsplit(route.request.url).netloc != urlsplit(origin).netloc:
            failures.append("unexpected external request")
            route.abort()
        else:
            route.continue_()

    page.route("**/*", restrict)

    def snapshot(label):
        if target := os.environ.get("ASTAPS_TEST_SNAPSHOTS"):
            out = Path(target)
            out.mkdir(parents=True, exist_ok=True)
            page.screenshot(path=out / f"{label}.png", full_page=True, animations="disabled")

    def control(name):
        return page.get_by_role("button", name=name, exact=True)

    def click(name):
        control(name).click()
        expect(page.locator('[aria-busy="true"]')).to_have_count(0)

    def state():
        return test.cli("player", "show", "7001")["state"]

    def check_widths():
        for width in [320, 390, 768, 960, 1366]:
            page.set_viewport_size({"width": width, "height": 860})
            test.assertTrue(page.evaluate("document.documentElement.scrollWidth <= innerWidth + 1"), width)

    page.goto(origin + "/console/")
    page.locator("#username").fill(test.account["username"])
    page.locator("#password").fill(test.password)
    click("登录")
    click("冒险")
    expect(page.locator("#heading")).to_have_text("冒险")
    check_widths()
    snapshot("adventure-map")
    click("开始故事")
    click("进入潮汐观测站")
    click("定位引水轮")
    click("启动引水轮")
    expect(page.locator("#story-book")).to_contain_text("值班员")
    click("给近岸的夜渡船引路。")
    expect(control("更新机关")).to_be_enabled(timeout=12000)
    click("更新机关")
    expect(page.locator(".scene-clock")).to_have_count(0)

    # The lift lies seven units away. Its shortcut must only move four units.
    click("选择地标 · 堤顶升降梯")
    click("靠近堤顶升降梯")
    test.assertEqual(state()["scene"]["position"], [4, 0, 0])
    control("选择地标 · 浮箱").press("Enter")
    expect(page.locator("#pick-point")).to_have_value("e12")
    click("打开浮箱")
    test.assertEqual(state()["inventory"]["42"], 3)
    page.get_by_label("选择地标", exact=True).select_option(label="堤顶升降梯")
    click("靠近堤顶升降梯")
    expect(page.locator("#journey-view")).to_contain_text("到访 1 / 2")
    page.get_by_label("选择地标", exact=True).select_option(label="浮箱")
    click("靠近浮箱")
    click("定位区域 #71")
    click("靠近堤顶升降梯")
    expect(page.locator("#journey-view")).to_contain_text("到访 2 / 2")
    click("乘坐堤顶升降梯")
    expect(page.locator("#pick-scene")).to_have_value("2")
    click("交谈 · 值班员")
    expect(page.locator(".map-actions button:disabled")).to_contain_text("冷却")
    page.get_by_label("选择地标", exact=True).select_option(label="航标控制台")
    click("照亮西堤")
    saved = state()
    test.assertEqual(saved["scene"]["sceneId"], 2)
    test.assertEqual(saved["scene"]["entities"]["22"]["optionId"], 2)
    test.assertTrue(saved["scene"]["flags"]["107"])
    test.assertEqual(saved["stories"]["1"]["choices"], {"3": 1})

    click("前往晨雾练习场")
    click("开始战斗")
    click("普攻 单体攻击")
    expect(page.locator("#journey-view")).to_contain_text("第 2 / 8 回合")
    click("刷新")
    expect(page.locator(".battle-log")).to_contain_text("反击")
    click("普攻 单体攻击")
    expect(page.locator(".battle-result")).to_contain_text("战斗胜利")
    expect(page.locator("#story-book")).to_contain_text("夜渡船在灯下靠岸")
    click("领取故事奖励")
    click("下一章 · 长夜巡检")
    click("开始故事")
    expect(page.locator("#story-book")).to_contain_text("巡检")
    won = state()
    test.assertEqual(won["combat"]["records"]["1"]["wins"], 1)
    test.assertIn("claimedAt", won["stories"]["1"])
    test.assertEqual(won["inventory"]["101"], saved["inventory"]["101"] + 3)

    # Deliver only at the configured region. Map guidance must not move the player.
    page.get_by_label("选择故事", exact=True).select_option("3")
    click("开始故事")
    expect(control("交付物品")).to_be_disabled()
    expect(page.locator("#story-book")).to_contain_text("持有 / 需要")
    click("定位交付地点")
    expect(page.locator("#pick-scene")).to_have_value("1")
    expect(page.locator("#pick-point")).to_have_value("e13")
    test.assertEqual(state()["scene"]["sceneId"], 2)
    click("进入场景")
    click("靠近堤顶升降梯")
    expect(control("交付物品")).to_be_disabled()
    click("靠近堤顶升降梯")
    expect(control("交付物品")).to_be_enabled()
    check_widths()
    snapshot("adventure-delivery")
    page.once("dialog", lambda dialog: dialog.dismiss())
    click("交付物品")
    test.assertEqual(state()["inventory"], won["inventory"])
    page.once("dialog", lambda dialog: dialog.accept())
    click("交付物品")
    click("领取故事奖励")
    delivered = state()
    test.assertEqual(delivered["inventory"]["101"], won["inventory"]["101"] - 2)
    test.assertEqual(delivered["inventory"]["102"], won["inventory"]["102"] - 1)
    test.assertEqual(delivered["inventory"]["109"], 2)
    test.assertIn("claimedAt", delivered["stories"]["3"])

    click("任务")
    page.get_by_label("调查章节", exact=True).select_option("2")
    expect(page.locator("#content")).to_contain_text("击败 1 次")
    check_widths()
    click("领取调查 #201")
    click("地图定位 #1")
    expect(page.locator("#pick-scene")).to_have_value("1")
    expect(page.locator("#pick-point")).to_have_value("e11")
    click("任务")
    click("前往晨雾练习场")
    expect(page.locator("#pick-encounter")).to_have_value("1")
    click("开始战斗")
    click("普攻 单体攻击")
    click("普攻 单体攻击")
    click("任务")
    click("领取调查 #202")
    expect(page.locator("#content")).to_contain_text("击败 2 次")
    click("挑战图鉴 #2")
    page.get_by_label("选择关卡", exact=True).select_option("2")
    click("开始战斗")
    click("选择队员 角色 #8")
    click("选择目标 2 · 锡翼")
    click("火花 强化攻击 · 灼烧")
    expect(page.locator("#skill-flare")).to_be_disabled()
    expect(page.locator("#skill-flare")).to_contain_text("冷却 2 回合")
    expect(page.locator("#enemies-2")).to_be_disabled()
    check_widths()
    snapshot("adventure-battle")
    page.set_viewport_size({"width": 390, "height": 840})
    click("选择队员 角色 #7")
    expect(page.locator("#skill-flare")).to_be_enabled()
    click("火花 强化攻击 · 灼烧")
    expect(page.locator("#journey-view")).to_contain_text("第 2 / 2 波")
    snapshot("adventure-mobile")
    click("疗愈 恢复全队生命")
    click("格挡 本回合减伤")
    page.once("dialog", lambda dialog: dialog.accept())
    click("撤退")
    test.assertEqual(state()["combat"]["last"]["result"], "retreat")
    click("试炼塔")
    page.get_by_label("试炼阵容", exact=True).select_option("a7")
    click("挑战本层")
    click("进入第 1 关")
    click("裂帆 · 敌方生命降低 25%")
    click("火花 强化攻击 · 灼烧")
    click("进入第 2 关")
    click("轻型绞盘 · 敌方生命降低 35%")
    for _ in range(7):
        click("普攻 单体攻击")
    expect(page.locator("#journey-view")).to_contain_text("含星级奖励")
    click("领取第 1 层奖励")
    tower = state()["tower"]
    test.assertGreaterEqual(tower["floors"]["1"]["bestStars"], 4)
    test.assertFalse(tower["pending"])
    page.get_by_label("试炼楼层", exact=True).select_option("2")
    click("挑战本层")
    page.once("dialog", lambda dialog: dialog.accept())
    click("退出本层")

    click("实时遭遇")
    page.get_by_label("遭遇地点", exact=True).select_option("1")
    click("开始遭遇")
    expect(page.locator(".field-map td")).to_have_count(49)
    click("向上")
    test.assertEqual(state()["field"]["active"]["position"], [0, 0, -1])
    click("向下")
    check_widths()
    snapshot("field")
    # Another writer changes the revision. A conditional tick may be rejected,
    # but it must never replay on top of the newer snapshot.
    with page.expect_response(lambda r: r.status == 409 and r.url == origin + "/api/v1/actions") as conflict:
        test.cli("give", "7001", "106", "1")
        expect(page.locator("#field-status")).to_contain_text("自动同步已暂停", timeout=12000)
    test.assertEqual(conflict.value.request.post_data_json["action"], "field.tick")
    click("刷新")
    expect(page.locator("#field-status")).to_have_text("自动同步中")
    click("同步战况")
    page.locator("#field-cell-111").click()
    expect(page.locator("#field-target-111")).to_have_attribute("aria-pressed", "true")
    click("自动选择最近目标")
    page.locator("#field-target-111").click()
    expect(page.locator("#field-cell-111")).to_have_attribute("aria-pressed", "true")
    before = state()["inventory"]["102"]
    click("爆发 射程 4 格")
    expect(page.locator(".battle-result")).to_contain_text("遭遇胜利")
    test.assertEqual(state()["inventory"]["102"], before + 2)
    page.get_by_label("遭遇地点", exact=True).select_option("2")
    page.set_viewport_size({"width": 320, "height": 840})
    click("开始遭遇")
    click("防御 减免伤害")
    expect(page.locator("#field-guard")).to_be_disabled()
    expect(page.locator(".field-map .enemy-cell")).to_have_count(2)
    test.assertTrue(page.evaluate("document.documentElement.scrollWidth <= innerWidth + 1"))
    snapshot("field-mobile")
    page.once("dialog", lambda dialog: dialog.accept())
    click("撤离遭遇")
    test.assertEqual(state()["field"]["last"]["result"], "retreat")

    click("连战")
    page.get_by_label("连战难度", exact=True).select_option("1")
    member = page.get_by_label("第 2 轮队员 1", exact=True)
    member.select_option("7")
    click("保存连战阵容")
    expect(page.locator("#notice")).to_contain_text("每名角色只能出战一次")
    member.select_option("8")
    click("保存连战阵容")
    test.assertEqual(state()["challenge"]["draft"]["teams"], [[7], [8]])
    click("进入连战")
    page.get_by_text("调整第 2 轮阵容", exact=True).click()
    page.get_by_label("第 2 轮队员 2", exact=True).select_option("9")
    click("更新第 2 轮阵容")
    test.assertEqual(state()["challenge"]["active"]["teams"], [[7], [8, 9]])
    check_widths()
    click("开始第 1 轮")
    click("普攻 单体攻击")
    page.once("dialog", lambda dialog: dialog.accept())
    click("重试本轮")
    test.assertEqual(state()["challenge"]["active"]["retries"], 1)
    click("火花 强化攻击 · 灼烧")
    click("开始第 2 轮")
    snapshot("challenge")
    for _ in range(16):
        if not page.locator("#skill-flare").count():
            break
        if page.locator("#skill-flare").is_enabled():
            click("火花 强化攻击 · 灼烧")
        else:
            click("普攻 单体攻击")
    expect(page.locator("#journey-view")).to_contain_text("连战通关")
    before = state()["inventory"].get("110", 0)
    click("领取连战奖励")
    test.assertEqual(state()["inventory"]["110"], before + 2)
    click("进入连战")
    page.once("dialog", lambda dialog: dialog.accept())
    click("终止连战")
    test.assertEqual(state()["challenge"]["last"]["result"], "terminated")
    click("探索地图")
    page.locator("#civic-1 summary").click()
    amount = page.get_by_label("提交数量", exact=True)
    amount.fill("3")
    click("提交材料")
    test.assertFalse(amount.evaluate("input => input.validity.valid"))
    amount.fill("1")
    before = state()["inventory"]["101"]
    page.once("dialog", lambda dialog: dialog.accept())
    click("提交材料")
    test.assertEqual(state()["civic"]["1"]["paid"], 1)
    page.once("dialog", lambda dialog: dialog.accept())
    click("提交材料")
    test.assertEqual(state()["inventory"]["101"], before - 2)
    check_widths()
    snapshot("civic")
    click("领取建设 #1")
    click("领取声望 #1")
    click("领取探索 #1")
    city = state()["civic"]["1"]
    test.assertEqual((city["stage"], city["level"], city["exp"]), (1, 1, 15))
    for kind in ["stage", "level", "explore"]:
        test.assertIn("1", city["claimed"][kind])
    # Scripted landmarks are only visible in their own story stage.
    expect(page.locator('#pick-point option[value="e31"]')).to_have_count(0)
    page.locator("#pick-point").select_option("spawn")
    click("靠近出发点")
    click("靠近出发点")
    page.locator("#pick-story").select_option("4")
    click("开始故事")
    click("定位守塔员")
    expect(control("交谈 · 守塔员")).to_have_count(0)
    click("召入守塔员")
    click("移出守塔员")
    click("召入守塔员")
    click("交谈 · 守塔员")
    expect(page.locator('#pick-point option[value="e31"]')).to_have_count(0)
    click("定位检修台")
    click("召入检修台")
    click("启动检修台")
    expect(page.locator("#story-book")).to_contain_text("玻璃罩里的声音")
    expect(page.locator("#story-book")).to_contain_text("记录员")
    expect(page.locator('#pick-point option[value="e32"]')).to_have_count(0)
    check_widths()
    snapshot("interlude")
    click("继续故事")
    click("领取故事奖励")
    test.assertIn("claimedAt", state()["stories"]["4"])
    click("退出登录")
    expect(page.locator("#content")).to_be_empty()
    test.assertFalse(failures, failures)
    page.close()


def main():
    test = system.Native()
    try:
        test.setUp()
        test.seed_demo()
        with test.running(), sync_playwright() as pw:
            executable = os.environ.get("CHROMIUM") or shutil.which("chromium") or shutil.which("google-chrome")
            browser = pw.chromium.launch(executable_path=executable, headless=True)
            try:
                exercise(test, browser)
            finally:
                browser.close()
    finally:
        test.doCleanups()
    print("Verified maps, scene choices, regions, stories, deliveries, combat, tower, multi-round challenges, civic rewards, timed field encounters and settlement across five widths.")


if __name__ == "__main__":
    main()
