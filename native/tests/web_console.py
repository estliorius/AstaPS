"""Optional headless UI test. Run with an astaps path and an isolated local Chromium."""
from pathlib import Path
import os
import secrets
import shutil
from urllib.parse import urlsplit

from playwright.sync_api import expect, sync_playwright

import system
from web_layout import check_controls


def exercise(test, browser, *, empty_rules=False):
    url = f"http://{system.HOST}:{test.web}"
    page = browser.new_page(viewport={"width": 1366, "height": 825}, locale="zh-CN", service_workers="block")
    failures = []
    connection_requests = []
    page.on("pageerror", lambda error: failures.append(str(error)))

    def local_only(route):
        target = urlsplit(route.request.url)
        if target.scheme == "http" and target.netloc == urlsplit(url).netloc:
            if target.path.startswith("/api/v1/connect"):
                connection_requests.append(target.path)
            route.continue_()
        else:
            failures.append("unexpected external request")
            route.abort()

    page.route("**/*", local_only)
    page.set_default_timeout(8000)

    def screenshot(label, element=None):
        if target := os.environ.get("ASTAPS_TEST_SNAPSHOTS"):
            output = Path(target)
            output.mkdir(parents=True, exist_ok=True)
            path = output / (label + ".png")
            if element is None:
                page.screenshot(path=path, full_page=True, animations="disabled")
            else:
                element.screenshot(path=path, animations="disabled")

    def click(name, first=False):
        control = page.get_by_role("button", name=name, exact=True)
        (control.first if first else control).click()
        expect(page.locator('[aria-busy="true"]')).to_have_count(0)

    def no_overflow():
        check_controls(test, page)

    def sign_in(password, username=None):
        page.locator("#username").fill(username or test.account["username"])
        page.locator("#password").fill(password)
        click("登录")
        expect(page.locator("#password")).to_have_value("")
        expect(page.locator("#username")).to_have_value("")

    page.goto(url + "/console/")
    expect(page.locator("#status")).to_have_text("服务器在线")
    ids = page.locator("[id]").evaluate_all("nodes => nodes.map(el => el.id)")
    test.assertEqual(len(ids),len(set(ids)))
    if empty_rules:
        page.set_viewport_size({"width": 320, "height": 840})
        sign_in(test.password)
        expect(page.locator("#workspace")).to_be_visible()
        expect(page.locator("#starter-setup, #guide")).to_have_count(0)
        for name in ["概览", "冒险", "副本", "仓库", "任务", "队伍", "赛季", "家园", "邮件", "好友"]:
            click(name)
            expect(page.locator("#heading")).to_have_text(name)
            expect(page.locator("#notice.error")).not_to_be_visible()
            no_overflow()
        click("退出登录")
        test.assertFalse(failures, failures)
        page.close()
        return
    screenshot("sign-in")
    sign_in("invalid test password")
    expect(page.locator("#feedback")).to_have_text("账号或密码不正确。")
    expect(page.locator("#content")).to_be_empty()
    test.assertEqual(page.evaluate("[localStorage.length, sessionStorage.length, document.cookie]"), [0, 0, ""])
    sign_in(test.password)
    expect(page.locator("#workspace")).to_be_visible()
    expect(page.locator("#heading")).to_have_text("概览")
    expect(page.locator("#starter-setup")).to_have_count(0)
    screenshot("overview")
    page.set_viewport_size({"width":390, "height":840})
    screenshot("mobile")
    page.set_viewport_size({"width":1366, "height":825})
    no_overflow()
    click("领取")
    expect(page.locator("#content")).to_contain_text("已领取")
    # A second writer advances the version. An out-of-date action must not be replayed.
    test.cli("give", "7001", "106", "1")
    page.get_by_label("签名", exact=True).fill("过期的签名")
    click("保存资料")
    expect(page.locator("#notice")).to_contain_text("其他位置更新")
    click("刷新")
    test.assertNotEqual(page.get_by_label("签名", exact=True).input_value(), "过期的签名")
    page.get_by_label("签名", exact=True).fill("字符文本 <b>记录</b>")
    click("保存资料")
    expect(page.locator(".hero p")).to_have_text("字符文本 <b>记录</b>")
    expect(page.locator(".hero p b")).to_have_count(0)
    click("仓库")
    order = page.get_by_label("商品 11 的份数", exact=True)
    order.fill("3")
    click("购买", True)
    test.assertFalse(order.evaluate("input => input.validity.valid"))
    order.fill("2")
    page.once("dialog", lambda dialog: dialog.dismiss())
    click("购买", True)
    expect(order).to_have_value("2")
    page.once("dialog", lambda dialog: dialog.accept())
    click("购买", True)
    expect(page.locator("#notice")).to_have_text("购买成功")
    click("任务")
    expect(page.locator("#content")).to_contain_text("备齐物资")
    expect(page.locator("#content")).to_contain_text("按配方 21")
    click("领取奖励", True)
    expect(page.locator("#notice")).to_have_text("奖励已领取")
    page.locator("#quest-card-2").get_by_role("button", name="接取", exact=True).click()
    expect(page.locator('[aria-busy="true"]')).to_have_count(0)
    click("仓库")
    page.get_by_label("配方 21 的份数", exact=True).fill("2")
    page.once("dialog", lambda dialog: dialog.accept())
    click("合成", True)
    click("任务")
    click("领取奖励", True)
    record = test.cli("player", "show", "7001")["state"]
    test.assertEqual(record["inventory"]["105"], 1)
    test.assertIn("claimedAt", record["world"]["quests"]["2"])
    click("仓库")
    page.get_by_label("物品 #105 的奖励", exact=True).select_option("2")
    click("使用 #105")
    expect(page.locator("#notice")).to_have_text("物品已兑换")
    click("加工 #31")
    expect(page.locator("#notice")).to_have_text("已加入加工队列")
    click("队伍")
    before = test.cli("player", "show", "7001")
    page.get_by_label("更换槽位 1", exact=True).select_option("1")
    page.get_by_label("更换槽位 2", exact=True).select_option("3")
    click("预览换装")
    expect(page.locator(".proposal")).to_contain_text("角色 #8 → 角色 #7")
    test.assertEqual(test.cli("player", "show", "7001"), before)
    click("取消预览")
    expect(page.locator(".proposal")).to_have_count(0)
    click("预览换装")
    page.get_by_label("更换槽位 2", exact=True).select_option("")
    expect(page.locator(".proposal")).to_have_count(0)
    page.get_by_label("更换槽位 2", exact=True).select_option("3")
    click("预览换装")
    screenshot("fitting-room", page.locator(".panel").filter(has=page.locator(".proposal")))
    click("确认换装")
    after = test.cli("player", "show", "7001")
    test.assertEqual(after["version"], before["version"] + 1)
    test.assertEqual([after["state"]["equipment"]["items"][str(i)]["avatarId"] for i in [1,2,3]], [7,8,7])
    # The advisor only sees this character and spare items. Switching
    # recipients invalidates the visible proposal; a competing edit never
    # applies the old suggestion to the fresher player record.
    page.get_by_label("管理装备", exact=True).select_option("3")
    click("卸下装备")
    page.locator("#advisor summary").click()
    actor = page.get_by_label("建议角色", exact=True)
    actor.select_option("7")
    before = test.cli("player", "show", "7001")
    click("查看培养建议")
    proposal = page.locator("#advisor .proposal")
    expect(proposal).to_contain_text("空 → #3")
    test.assertEqual(test.cli("player", "show", "7001"), before)
    actor.select_option("8")
    expect(proposal).to_have_count(0)
    actor.select_option("7")
    click("查看培养建议")
    click("取消整套建议")
    expect(proposal).to_have_count(0)
    test.cli("give", "7001", "106", "1")
    click("查看培养建议")
    expect(page.locator("#notice")).to_contain_text("装备或角色已变化")
    expect(proposal).to_have_count(0)
    test.cli("take", "7001", "106", "1")
    click("刷新")
    click("查看培养建议")
    expect(page.locator("#advisor")).to_contain_text("天赋 #7101")
    page.set_viewport_size({"width":320, "height":840})
    no_overflow()
    screenshot("advisor-mobile", page.locator("#advisor"))
    page.set_viewport_size({"width":1366, "height":825})
    before = test.cli("player", "show", "7001")
    click("确认穿戴推荐整套")
    expect(proposal).to_have_count(0)
    worn = test.cli("player", "show", "7001")
    test.assertEqual(worn["version"], before["version"] + 1)
    test.assertEqual(worn["state"]["inventory"], before["state"]["inventory"])
    test.assertEqual(worn["state"]["equipment"]["items"]["2"]["avatarId"], 8)
    test.assertEqual(worn["state"]["equipment"]["items"]["3"]["avatarId"], 7)
    click("查看培养建议")
    expect(page.locator("#advisor")).to_contain_text("当前穿戴已符合建议")
    click("前往角色培养", True)
    expect(page.locator("#training-actor")).to_have_value("7")
    click("领取好感奖励")
    click("升级技能 #701")
    click("解锁天赋 #7101")
    expect(page.locator("#content")).to_contain_text("技能 #701 · 等级 2")
    expect(page.locator("#content")).to_contain_text("天赋 · 已解锁 1 / 2")
    click("仓库")
    expect(page.get_by_role("button", name="领取成品 #31")).to_be_enabled(timeout=10000)
    click("领取成品 #31")
    expect(page.locator("#notice")).to_have_text("成品已放入背包")
    record = test.cli("player", "show", "7001")["state"]
    test.assertEqual(record["inventory"]["109"], 2)
    test.assertNotIn("108", record["inventory"])
    test.assertNotIn("105", record["inventory"])
    test.assertFalse(record["compounds"])
    test.assertEqual(record["world"]["avatars"]["7"]["talentIdList"], [7101])
    test.assertEqual(record["world"]["avatars"]["7"]["skillLevelMap"], {"701":2})
    click("队伍")
    click("切换 #8")
    click("开始派遣")
    expect(page.locator("#content")).to_contain_text("召回")
    page.once("dialog", lambda dialog: dialog.accept())
    click("召回")
    expect(page.locator("#content")).to_contain_text("开始派遣")
    click("邮件")
    click("星标")
    click("领取附件")
    expect(page.locator("#content")).to_contain_text("已领取")
    click("好友")
    # Opening this section never publishes a profile. Both test accounts
    # must opt in explicitly before they can be found by other players.
    opts = {"edition": "CN", "region": "local", "version": "7.3.0"}
    online = "/api/v1/connect/online"

    def other_players():
        code, _, result = test.call(online, token=test.other)
        test.assertEqual(code, 200)
        for entry in result["data"]["players"]:
            test.assertEqual(set(entry), {"uid", "nickname", "level", "avatarId"})
        return [entry["uid"] for entry in result["data"]["players"]]

    test.assertEqual(test.call("/api/v1/connect/web", opts, token=test.other)[0], 200)
    click("查找在线队友")
    test.assertEqual(connection_requests, [])
    click("连接并查看")
    expect(page.locator("#online")).to_contain_text("我的资料已隐藏")
    expect(page.locator("#online")).not_to_contain_text("UID 7002")
    test.assertNotIn(7001, other_players())
    page.once("dialog", lambda dialog: dialog.dismiss())
    click("公开我的资料")
    test.assertNotIn(7001, other_players())
    page.once("dialog", lambda dialog: dialog.accept())
    click("公开我的资料")
    test.assertIn(7001, other_players())
    click("隐藏我的资料")
    test.assertNotIn(7001, other_players())
    test.assertEqual(test.call(online, {"visible": True}, token=test.other)[0], 200)
    click("刷新在线列表")
    expect(page.locator("#online")).to_contain_text("UID 7002")
    visible_text = page.locator("#workspace").inner_text()
    for private in (test.account["username"], test.password, test.other, "second"):
        test.assertFalse(private in visible_text, "private account data appeared on screen")
    page.set_viewport_size({"width": 320, "height": 840})
    no_overflow()
    screenshot("online-mobile")
    page.get_by_label("分区和地区").select_option(label="OS · local")
    page.once("dialog", lambda dialog: dialog.accept())
    click("切换分区")
    expect(page.locator("#online")).not_to_contain_text("UID 7002")
    expect(page.locator("#online")).to_contain_text("我的资料已隐藏")
    page.get_by_label("分区和地区").select_option(label="CN · local")
    page.once("dialog", lambda dialog: dialog.accept())
    click("切换分区")
    click("填入 UID 7002")
    expect(page.get_by_label("输入玩家 UID")).to_have_value("7002")
    click("断开并隐藏")
    page.set_viewport_size({"width": 1366, "height": 825})
    expect(page.get_by_label("输入玩家 UID")).to_have_value("7002")
    click("发出申请")
    expect(page.locator("#content")).to_contain_text("等待对方确认")
    test.assertEqual(test.call("/api/v1/social", {"action":"friend.accept", "args":{"targetUid":7001}},
                               token=test.other)[0], 200)
    click("刷新")
    click("会话")
    page.get_by_label("输入消息").fill("本地联调完成")
    click("发送")
    expect(page.locator(".messages .self")).to_have_text("本地联调完成")
    test.assertEqual(test.call("/api/v1/social", token=test.other)[2]["data"]["unread"], 1)
    click("概览")
    click("领取等级奖励 #2")
    click("任务")
    click("领取成就组 #1")
    click("队伍")
    target = page.get_by_label("目标等级", exact=True)
    target.fill("3")
    before = test.cli("player", "show", "7001")
    click("预览升级")
    expect(page.locator(".proposal")).to_contain_text("#105 × 6")
    test.assertEqual(test.cli("player", "show", "7001"), before)
    target.fill("2")
    expect(page.locator(".proposal")).to_have_count(0)
    target.fill("3")
    click("预览升级")
    click("确认升级")
    click("预览突破")
    expect(page.locator(".proposal")).to_contain_text("#103 × 1")
    click("确认突破")
    after = test.cli("player", "show", "7001")["state"]
    avatar = after["world"]["avatars"]["7"]
    test.assertEqual((avatar["level"], avatar["promoteLevel"]), (3, 1))
    test.assertNotIn("105", after["inventory"])
    test.assertIn("claimedAt", after["profile"]["levelRewards"]["2"])
    test.assertIn("claimedAt", after["world"]["achievementGroups"]["1"])
    screenshot("growth")
    click("任务")
    click("领取成就组 #2")
    click("队伍")
    page.get_by_label("成长角色", exact=True).select_option("8")
    page.get_by_text("手动选择升级材料", exact=True).click()
    page.get_by_label("经验材料", exact=True).select_option("105")
    page.get_by_label("材料数量", exact=True).fill("2")
    click("预览材料升级")
    expect(page.locator(".proposal")).to_contain_text("#105 × 2")
    click("确认材料升级")
    after = test.cli("player", "show", "7001")["state"]
    test.assertEqual(after["world"]["avatars"]["8"]["level"], 2)
    test.assertEqual(after["inventory"]["105"], 4)
    for width in [390, 320, 768, 960, 1280]:
        page.set_viewport_size({"width": width, "height": 840})
        for name in ["概览", "邮件", "队伍", "仓库", "任务", "好友"]:
            click(name)
            no_overflow()

    test.assertEqual(page.evaluate("() => [localStorage.length, sessionStorage.length, document.cookie]"), [0,0,""])
    click("退出登录")
    expect(page.locator("#signin")).to_be_visible()
    expect(page.locator("#username")).to_have_value("")
    expect(page.locator("#notice")).to_be_empty()
    expect(page.locator("#content")).to_be_empty()
    test.assertEqual(test.call("/api/status")[2]["game"]["players"], 1)

    # The demo's original roster stays intact. Test onboarding on a different
    # player, including cancellation, Unicode validation and session cleanup.
    sign_in(test.password, "starter")
    expect(page.locator("#starter-setup")).to_be_visible()
    expect(page.get_by_role("button", name="确认选择")).to_be_disabled()
    for width in [1366, 960, 768, 390, 320]:
        page.set_viewport_size({"width": width, "height": 840})
        no_overflow()
    page.get_by_role("radio", name="修缮师").check()
    nickname = page.get_by_label("初始昵称", exact=True)
    nickname.fill("星" * 17)
    click("确认选择")
    test.assertFalse(nickname.evaluate("input => input.validity.valid"))
    name = "海" * 15 + "🌊"
    nickname.fill(name)
    no_overflow()
    screenshot("starter-mobile")
    page.once("dialog", lambda dialog: dialog.dismiss())
    click("确认选择")
    test.assertEqual(test.cli("player", "show", "7003")["version"], 0)
    page.once("dialog", lambda dialog: dialog.accept())
    click("确认选择")
    expect(page.locator("#starter-setup")).to_have_count(0)
    expect(page.locator(".hero h2")).to_have_text(name)
    expect(page.locator("#guide")).to_contain_text("已读 0 / 2")
    no_overflow()
    click("标为已读 · 第一支队伍")
    page.get_by_label("常用操作方式").select_option("touchscreen")
    click("保存偏好")
    click("退出登录")
    sign_in(test.password, "starter")
    expect(page.locator("#starter-setup")).to_have_count(0)
    page.locator("#guide summary").click()
    expect(page.locator("#guide")).to_contain_text("已读 1 / 2")
    expect(page.get_by_label("常用操作方式")).to_have_value("touchscreen")
    no_overflow()
    screenshot("guide-mobile")
    record = test.cli("player", "show", "7003")["state"]
    test.assertEqual(record["onboarding"]["avatarId"], 8)
    test.assertEqual(record["world"]["activeAvatarId"], 8)
    test.assertEqual(record["inventory"], {"102": 2})
    test.assertEqual(record["profile"]["nickname"], name)
    click("退出登录")
    test.assertEqual(page.evaluate("[localStorage.length, sessionStorage.length, document.cookie]"), [0, 0, ""])
    test.assertFalse(failures, failures)
    page.close()


def main():
    test = system.Native()
    try:
        test.setUp()
        with sync_playwright() as pw:
            executable = os.environ.get("CHROMIUM") or shutil.which("chromium") or shutil.which("google-chrome")
            browser = pw.chromium.launch(executable_path=executable, headless=True)
            try:
                test.seed_demo()
                password = secrets.token_hex(16)
                test.cli("account", "create", "second", "7002", stdin=password)
                test.cli("account", "create", "starter", "7003", stdin=test.password)
                with test.running():
                    response = test.call("/api/v1/login", {"username":"second", "password":password})
                    test.other = response[2]["data"]["token"]
                    exercise(test, browser)
                # Reuse the disposable instance with an empty catalog and a fresh account.
                (test.root / "rules.json").write_text("{}", encoding="utf-8")
                test.account["username"] = "empty"
                test.cli("account", "create", "empty", "7004", stdin=test.password)
                with test.running():
                    exercise(test, browser, empty_rules=True)
            finally:
                browser.close()
    finally:
        test.doCleanups()
    print("Verified private sign-in, onboarding, stale edits, bulk purchases, crafting, gear previews, quests, growth, mail, online visibility, chat and logout at five viewport widths.")


if __name__ == "__main__":
    main()
