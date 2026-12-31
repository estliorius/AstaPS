"""Exercise travel, investigations, season rewards, furniture and equipment."""
import json
import os
from pathlib import Path
import shutil
from urllib.parse import urlsplit

from playwright.sync_api import expect, sync_playwright

import system
from web_layout import check_controls


def exercise(test, browser, weapon, artifact):
    origin = f"http://{system.HOST}:{test.web}"
    page = browser.new_page(viewport={"width": 1366, "height": 860}, locale="zh-CN", service_workers="block")
    page.set_default_timeout(12000)
    failures = []
    page.on("pageerror", lambda error: failures.append(str(error)))
    page.on("console", lambda msg: failures.append(msg.text) if msg.type == "error" else None)

    def local_only(route):
        if urlsplit(route.request.url).netloc == urlsplit(origin).netloc:
            route.continue_()
        else:
            failures.append("unexpected external request")
            route.abort()

    page.route("**/*", local_only)

    def click(name):
        page.get_by_role("button", name=name, exact=True).click()
        expect(page.locator('[aria-busy="true"]')).to_have_count(0)

    def state():
        return test.cli("player", "show", "7001")["state"]

    def label(name):
        return page.get_by_label(name, exact=True)

    def check_layout(name):
        for width in [320, 390, 768, 960, 1366]:
            page.set_viewport_size({"width": width, "height": 860})
            check_controls(test, page)
            if width in [390, 1366] and (target := os.environ.get("ASTAPS_TEST_SNAPSHOTS")):
                output = Path(target)
                output.mkdir(parents=True, exist_ok=True)
                page.screenshot(path=output / f"{name}-{width}.png", full_page=True, animations="disabled")

    page.goto(origin + "/console/")
    page.locator("#username").fill(test.account["username"])
    page.locator("#password").fill(test.password)
    click("登录")
    click("赛季")
    click("标为已阅")
    click("前往概览")
    click("领取")
    click("赛季")
    click("领取积分 #1")
    check_layout("season")
    click("领取今日里程")
    label("奖励方案").select_option("2")
    expect(page.locator("#content")).to_contain_text("方案预览")
    click("切换方案")
    click("领取第 1 档")
    season = state()["seasons"]["1"]
    test.assertEqual(season["score"], 10)
    test.assertEqual(season["tiers"]["1"]["planId"], 2)

    click("任务")
    click("更新调查册")
    click("领取调查 #101")
    click("前往仓库")
    for _ in range(2):
        page.locator(".row").filter(has_text="商品 11").get_by_role("button", name="购买").click()
        expect(page.locator('[aria-busy="true"]')).to_have_count(0)
    click("任务")
    check_layout("investigation")
    click("领取章节奖励")
    click("领取调查 #102")
    board = state()["investigation"]["chapters"]["1"]
    test.assertIn("claimedAt", board)
    test.assertTrue(all("claimedAt" in goal for goal in board["goals"].values()))

    click("冒险")
    click("游戏时钟")
    click("同步时钟")
    click("暂停时钟")
    test.assertTrue(state()["navigation"]["paused"])
    click("恢复时钟")
    label("目标时刻").fill("08:00")
    label("额外天数").fill("1")
    click("推进时间")
    navigation = state()["navigation"]
    test.assertEqual((navigation["day"], navigation["minute"]), (1, 480))
    click("探索地图")
    click("进入场景")
    page.locator("#hazard-guide summary").click()
    click("触发引水轮")
    test.assertIn("usedAt", state()["scene"]["entities"]["11"])
    page.once("dialog", lambda dialog: dialog.dismiss())
    click("靠近回流浅滩")
    test.assertEqual(state()["scene"]["position"], [0, 0, 0])
    page.once("dialog", lambda dialog: dialog.accept())
    click("靠近回流浅滩")
    click("游向安全点")
    test.assertEqual(state()["scene"]["position"], [0, 0, -1])
    page.locator("#hazard-guide summary").click()
    page.once("dialog", lambda dialog: dialog.accept())
    click("靠近回流浅滩")
    check_layout("water")
    expect(page.get_by_role("button", name="结算落水")).to_be_visible(timeout=14000)
    click("结算落水")
    expect(page.get_by_role("button", name="在安全点复活")).to_be_disabled()
    click("确认倒地")
    click("在安全点复活")
    test.assertNotIn("active", state()["hazards"])
    page.locator("#pick-point").select_option("spawn")
    click("靠近出发点")
    page.get_by_text("坐标移动与传送点", exact=True).click()
    label("目的地 X").fill("4")
    click("向目的地移动一步")
    label("目的地 Z").fill("8")
    click("向目的地移动一步")
    test.assertEqual(state()["scene"]["position"], [4, 0, 4])
    click("向目的地移动一步")
    click("发现传送点")
    expect(page.get_by_role("button", name="结束区域记录")).to_be_disabled()
    label("目的地 X").fill("0")
    click("向目的地移动一步")
    click("结束区域记录")
    test.assertNotIn("region", state()["hazards"])
    click("传送至世界坐标")
    test.assertEqual(state()["world"]["location"]["pointId"], 1)

    click("家园")
    click("进入家园")
    click("制作漂木凳")
    click("领取漂木凳")
    click("编辑庭院")
    click("方格 1 / 1")
    page.locator("#tile").press("ArrowDown")
    expect(page.locator("#tile")).to_have_attribute("aria-label", "方格 1 / 2")
    click("放置家具")
    click("旋转 90°")
    click("保存模板")
    check_layout("garden")
    click("收回家具")
    page.once("dialog", lambda dialog: dialog.accept())
    click("应用模板")
    click("结束编辑")
    click("领取等级 1")
    click("领取收益")
    home = state()["housing"]
    test.assertEqual(home["placements"], [{"furnitureId": 801, "x": 1, "z": 2, "rotation": 90}])
    test.assertEqual(home["bestComfort"], 2)
    test.assertGreaterEqual(state()["inventory"]["810"], 1)

    click("交谈 #901")
    expect(page.locator("#residents")).to_contain_text("一群小鱼")
    click("邀请伙伴 #91")
    page.once("dialog", lambda dialog: dialog.accept())
    click("取消邀约")
    click("邀请伙伴 #91")
    before = state()["inventory"]
    click("选择「修好凳边的木牌」")
    test.assertEqual(state()["inventory"], before)
    expect(page.locator("#residents")).to_contain_text("不会再走错路")
    check_layout("residents")
    page.once("dialog", lambda dialog: dialog.accept())
    click("完成邀约")
    test.assertIn("91", state()["residents"]["pending"])
    click("领取邀约奖励 #91")
    record = state()
    test.assertEqual(record["inventory"]["101"], before["101"] + 3)
    test.assertEqual(record["residents"]["balances"]["7"], 10)
    click("收取好感经验")
    test.assertEqual(state()["world"]["avatars"]["7"]["fetterExp"], 10)
    click("队伍")
    label("管理装备").select_option("1")
    click("锁定装备")
    click("强化装备")
    click("装备升阶")
    label("精炼材料装备").select_option(str(weapon))
    page.once("dialog", lambda dialog: dialog.accept())
    click("精炼武器")
    record = state()
    test.assertNotIn(str(weapon), record["equipment"]["items"])
    test.assertTrue(record["equipment"]["items"]["1"]["locked"])
    test.assertEqual(record["gear"]["items"]["1"]["refinement"], 1)
    test.assertEqual(record["gear"]["items"]["1"]["promotion"], 1)
    label("管理装备").select_option(str(artifact))
    click("收藏饰品")
    expect(page.get_by_role("button", name="分解装备")).to_be_disabled()
    click("强化装备")
    click("装备升阶")
    page.get_by_text("角色筛选与预设", exact=True).click()
    label("附加属性").select_option("82")
    click("保存筛选")
    click("保存预设")
    gear = state()["gear"]
    test.assertEqual(gear["filters"]["7"]["slots"][0]["affixes"], [82])
    test.assertEqual(gear["presets"]["7"]["1"]["priority"], [81])
    check_layout("gear")
    page.once("dialog", lambda dialog: dialog.accept())
    click("删除预设")

    page.locator("#loadouts summary").click()
    label("更换槽位 2").select_option("3")
    label("方案名称").fill("观测站轮值")
    click("保存换装方案")
    before = state()
    test.assertIn(3, before["presets"]["loadouts"]["7"]["1"]["ids"])
    click("预览方案")
    test.assertEqual(state(), before)
    click("确认应用方案")
    test.assertEqual(state()["equipment"]["items"]["3"]["avatarId"], 7)
    page.locator("#lock-manager summary").click()
    click("启用 · 正在穿戴")
    label("锁定槽位 2").select_option("2")
    expect(page.get_by_role("button", name="预览批量锁定")).to_be_disabled()
    click("保存锁定筛选")
    before = state()
    click("预览批量锁定")
    expect(page.locator("#lock-manager .proposal")).to_contain_text("装备 #3")
    test.assertEqual(state(), before)
    click("确认批量锁定")
    test.assertTrue(state()["equipment"]["items"]["3"]["locked"])
    click("保存套装规则")
    test.assertEqual(state()["presets"]["schemes"]["41"]["1"]["main"], [{"slot": 3, "properties": [81]}])
    page.get_by_text("高级条件", exact=True).click()
    label("槽位 3 · 属性 #82").select_option("main")
    label("槽位 3 · 属性 #83").select_option("required")
    label("槽位 4 · 属性 #84").select_option("optional")
    minimum = label("槽位 4 · 可选至少匹配")
    minimum.fill("2")
    click("保存高级条件")
    test.assertFalse(minimum.evaluate("input => input.validity.valid"))
    minimum.fill("1")
    check_layout("presets")
    click("保存高级条件")
    rule = state()["presets"]["schemes"]["41"]["1"]
    test.assertEqual(rule["main"], [{"slot": 3, "properties": [81, 82]}])
    test.assertEqual(rule["append"], [
        {"slot": 3, "required": [83], "optional": [], "minimum": 0},
        {"slot": 4, "required": [], "optional": [84], "minimum": 1},
    ])
    page.get_by_text("高级条件", exact=True).click()
    expect(label("槽位 3 · 属性 #83")).to_have_value("required")
    page.once("dialog", lambda dialog: dialog.accept())
    click("删除套装规则")
    page.once("dialog", lambda dialog: dialog.accept())
    click("删除换装方案")

    click("仓库")
    label("烹饪角色").select_option("8")
    expect(page.get_by_role("button", name="烹饪 #2")).to_have_count(0)
    click("烹饪 #1")
    expect(label("烹饪角色")).to_have_value("8")
    click("烹饪 #1")
    count = label("食谱 #1 的份数")
    count.fill("6")
    click("烹饪 #1")
    test.assertFalse(count.evaluate("input => input.validity.valid"))
    count.fill("2")
    click("烹饪 #1")
    click("烹饪 #2")
    cooked = state()
    test.assertEqual(cooked["supplies"]["proficiency"], {"1": 2, "2": 1})
    test.assertEqual(cooked["inventory"]["106"], 6)
    label("快捷栏 1").select_option("106")
    label("快捷栏 2").select_option("106")
    click("保存快捷栏")
    expect(page.locator("#notice")).to_contain_text("不同的补给")
    label("快捷栏 2").select_option("107")
    label("使用栏位").select_option("2")
    click("保存快捷栏")
    check_layout("supplies")
    click("快捷使用")
    expect(page.get_by_role("button", name="食用 #106")).to_be_disabled()
    expect(page.get_by_role("button", name="食用 #106")).to_be_enabled(timeout=12000)
    click("食用 #106")
    used = state()
    test.assertEqual(used["supplies"]["uses"], 2)
    test.assertEqual(used["inventory"]["106"], 5)
    test.assertNotIn("107", used["inventory"])
    click("清空快捷栏")
    test.assertEqual(state()["supplies"]["itemIds"], [])
    click("退出登录")
    test.assertFalse(failures, failures)
    page.close()


def main():
    test = system.Native()
    try:
        test.setUp()
        test.seed_demo()
        # Keep the same eligibility, costs and rewards, shorten only the test's wait.
        path = test.root / "rules.json"
        rules = json.loads(path.read_bytes())
        rules["housing"]["intervalSeconds"] = 2
        path.write_text(json.dumps(rules), encoding="utf-8")
        test.cli("give", "7001", "42", "1")
        instances = []
        for kind in [501, 601]:
            record = test.cli("player", "apply", "7001", "equipment.grant", stdin=json.dumps({"itemId": kind}))
            instances.append(record["state"]["equipment"]["lastId"])
        with test.running(), sync_playwright() as pw:
            executable = os.environ.get("CHROMIUM") or shutil.which("chromium") or shutil.which("google-chrome")
            browser = pw.chromium.launch(executable_path=executable, headless=True)
            try:
                exercise(test, browser, *instances)
            finally:
                browser.close()
    finally:
        test.doCleanups()
    print("Verified clock controls, water recovery, waypoints, investigations, seasons, garden editing, residents, gear, loadouts, conditional locks, cooking and supplies.")


if __name__ == "__main__":
    main()
