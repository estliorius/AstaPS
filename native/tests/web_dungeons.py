"""Drive two isolated Chromium sessions against a disposable local co-op server."""
import json
import os
from pathlib import Path
import re
import secrets
import shutil
from urllib.parse import urlsplit

from playwright.sync_api import expect, sync_playwright

import system
from web_layout import check_controls


def exercise(test, browser, guest_password):
    origin = f"http://{system.HOST}:{test.web}"
    failures = []

    def local_only(route):
        if urlsplit(route.request.url).netloc == urlsplit(origin).netloc:
            route.continue_()
        else:
            failures.append("external request")
            route.abort()

    def click(page, name):
        page.get_by_role("button", name=name, exact=True).click()
        expect(page.locator('[aria-busy="true"]')).to_have_count(0)

    def login(name, password, width):
        page = browser.new_page(viewport={"width": width, "height": 840}, locale="zh-CN", service_workers="block")
        page.set_default_timeout(10000)
        page.set_default_navigation_timeout(30000)
        page.on("pageerror", lambda error: failures.append(str(error)))
        page.route("**/*", local_only)
        page.goto(origin + "/console/")
        page.locator("#username").fill(name)
        page.locator("#password").fill(password)
        click(page, "登录")
        click(page, "副本")
        return page

    def check_page(page, label):
        check_controls(test, page)
        if output := os.environ.get("ASTAPS_TEST_SNAPSHOTS"):
            target = Path(output)
            target.mkdir(parents=True, exist_ok=True)
            page.screenshot(path=target / f"{label}.png", full_page=True, animations="disabled")

    def join(page):
        page.get_by_role("button", name=re.compile(r"^加入 #\d+$")).click()
        expect(page.locator("#room-status")).to_be_visible()

    host = login(test.account["username"], test.password, 1366)
    guest = login("guest", guest_password, 320)
    click(host, "暂停自动同步")
    click(host, "冒险")
    click(host, "开始故事")
    click(host, "进入潮汐观测站")
    click(host, "定位引水轮")
    click(host, "启动引水轮")
    click(host, "给近岸的夜渡船引路。")
    click(host, "前往晨雾练习场")
    click(host, "开始战斗")
    click(host, "普攻 单体攻击")
    click(host, "普攻 单体攻击")
    click(host, "领取故事奖励")
    click(host, "下一章 · 长夜巡检")
    click(host, "开始故事")
    click(host, "前往副本")
    click(host, "创建房间")
    click(guest, "同步大厅")
    expect(guest.get_by_role("button", name=re.compile("^加入 #"))).to_have_count(0)
    host.get_by_label("邀请玩家 UID").fill("7002")
    click(host, "发出邀请")
    click(host, "撤回邀请 7002")
    click(guest, "同步大厅")
    expect(guest.get_by_role("button", name=re.compile("^加入 #"))).to_have_count(0)
    host.get_by_label("邀请玩家 UID").fill("7002")
    click(host, "发出邀请")
    expect(guest.locator("#content")).to_contain_text("收到邀请", timeout=12000)
    with guest.expect_response(lambda response: response.request.method == "POST" and
                               response.url.endswith("/api/v1/dungeons")) as joined:
        join(guest)
    joined_tag = joined.value.headers["etag"]

    # Guest polls conditionally. The paused host must see a conflict rather
    # than replaying their draft after the roster changed.
    expect(host.locator(".room-auto")).to_contain_text("自动同步已暂停")
    draft = "先打 <b>锡翼</b>"
    host.get_by_label("输入队伍消息").fill(draft)
    with guest.expect_response(lambda response: response.status == 304 and
                               response.url.endswith("/api/v1/dungeons") and
                               response.request.headers.get("if-none-match") == joined_tag):
        click(host, "发送消息")
        expect(host.locator("#notice")).to_contain_text("房间已变化")
    expect(host.get_by_label("输入队伍消息")).to_have_value(draft)
    expect(host.locator(".chat-entry")).to_have_count(0)
    message = guest.get_by_label("输入队伍消息")
    message.fill("未发送的草稿")
    message.evaluate("input => input.setSelectionRange(1, 3)")
    click(host, "发送消息")
    expect(guest.locator(".chat-entry p")).to_have_text(draft, timeout=12000)
    expect(message).to_be_focused()
    expect(message).to_have_value("未发送的草稿")
    test.assertEqual(message.evaluate("input => [input.selectionStart, input.selectionEnd]"), [1, 3])
    expect(guest.locator(".chat-entry b")).to_have_count(0)
    check_page(guest, "dungeon-lobby-mobile")
    click(guest, "准备就绪")
    click(host, "同步房间")
    click(host, "恢复自动同步")
    expect(host.get_by_role("button", name="开始副本")).to_be_disabled()
    click(host, "准备就绪")
    click(host, "开始副本")
    expect(host.locator("#room-fight")).to_contain_text("轮到你行动")
    click(host, "选择目标 2 · 锡翼")
    check_page(host, "dungeon-fight")
    click(host, "火花 强化攻击 · 灼烧")
    expect(host.locator("#room-fight")).to_contain_text("等待 UID 7002")
    expect(host.locator("#skill-basic")).to_have_count(0)

    # Both players picked avatar 7. Each user has a separate set of cooldowns.
    expect(guest.locator("#room-fight")).to_contain_text("轮到你行动", timeout=12000)
    check_page(guest, "dungeon-fight-mobile")
    click(guest, "火花 强化攻击 · 灼烧")
    expect(guest.locator("#room-fight")).to_contain_text("第 2 / 2 波")
    for page, skill in [(host, "普攻 单体攻击"), (guest, "普攻 单体攻击"),
                        (host, "火花 强化攻击 · 灼烧"), (guest, "普攻 单体攻击")]:
        expect(page.locator("#room-fight")).to_contain_text("轮到你行动", timeout=12000)
        click(page, skill)
    for page, uid in [(host, "7001"), (guest, "7002")]:
        expect(page.locator("#room-status")).to_contain_text("副本通关", timeout=12000)
        click(page, "暂停自动同步")
        record = test.cli("player", "show", uid)
        test.assertEqual(record["state"]["dungeons"]["1"]["clears"], 1)
        expect(page.locator("#revision")).to_have_text("存档 v" + str(record["version"]))
        if uid == "7001":
            test.assertEqual(record["state"]["inventory"]["110"], 1)
        else:
            # The guest's full stack must not delay the host's grant.
            test.assertEqual(record["state"]["dungeons"]["1"]["pendingRewards"], {"101": 3, "110": 1})
            test.cli("take", uid, "110", "2147483647")
            click(page, "刷新")
            click(page, "补领 #1")
            expect(page.locator("#content")).not_to_contain_text("待领通关奖励")
            test.assertEqual(test.cli("player", "show", uid)["state"]["inventory"], {"101": 3, "110": 1})

    click(host, "重新集结")
    host.once("dialog", lambda dialog: dialog.accept())
    click(host, "移出 7002")
    click(guest, "同步房间")
    expect(guest.locator("#room-status")).to_have_count(0)
    click(host, "离开房间")
    host.get_by_label("房间可见性", exact=True).select_option("public")
    click(host, "创建房间")
    click(guest, "同步大厅")
    click(guest, "快速匹配（公开）")
    expect(guest.locator("#room-status")).to_contain_text("公开")
    click(host, "同步房间")
    click(host, "离开房间")
    click(guest, "同步房间")
    expect(guest.locator("#content")).to_contain_text("房主 7002")
    click(guest, "离开房间")

    host.get_by_label("房间可见性", exact=True).select_option("approval")
    click(host, "创建房间")
    expect(host.locator("#room-status")).to_contain_text("公开申请")
    click(guest, "同步大厅")
    expect(guest.get_by_role("button", name=re.compile(r"^加入 #"))).to_have_count(0)
    guest.get_by_role("button", name=re.compile(r"^申请加入 #")).click()
    expect(guest.locator("#room-list")).to_contain_text("等待房主审批")
    expect(guest.get_by_role("button", name=re.compile(r"^撤回申请 #"))).to_be_enabled()
    click(host, "同步房间")
    expect(host.locator("#content")).to_contain_text("加入申请")
    expect(guest.locator("#content")).not_to_contain_text("同意 7002")
    check_page(guest, "dungeon-application-mobile")
    click(host, "同意 7002")
    expect(host.locator("#content")).not_to_contain_text("队员 7002")
    click(guest, "同步大厅")
    expect(guest.locator("#room-list")).to_contain_text("收到邀请")
    join(guest)
    click(host, "同步房间")
    expect(host.locator("#content")).to_contain_text("队员 7002")
    click(guest, "离开房间")
    click(host, "同步房间")
    click(host, "离开房间")
    host.get_by_label("选择副本", exact=True).select_option("104")
    click(host, "单人快速进入")
    expect(host.locator("#room-status")).to_contain_text("仅限邀请")
    expect(host.locator("#room-status")).to_contain_text("第 1 / 2 关")
    click(host, "绑定复活点 #301")
    click(host, "火花 强化攻击 · 灼烧")
    expect(host.locator("#room-status")).to_contain_text("第 2 / 2 关")
    expect(host.get_by_role("button", name="绑定复活点 #302")).to_have_count(0)
    click(host, "激活团队中继 #303")
    click(host, "绑定复活点 #302")
    click(host, "普攻 单体攻击")
    expect(host.locator("#content")).to_contain_text("限时自救")
    host.set_viewport_size({"width": 320, "height": 840})
    click(host, "发出呼救")
    expect(host.locator("#room-status")).to_contain_text("已发出呼救")
    check_page(host, "dungeon-rescue-mobile")
    click(host, "立即复活")
    expect(host.locator("#content")).to_contain_text("剩余 1 / 2 次")
    click(host, "普攻 单体攻击")
    expect(host.locator("#room-status")).to_contain_text("副本通关")
    record = test.cli("player", "show", "7001")["state"]["dungeons"]["104"]
    test.assertEqual((record["clears"], record["bestTurns"]), (1, 3))
    click(host, "离开房间")
    # A two-player drill verifies handoff, rescue and separate participation.
    before = {uid: test.cli("player", "show", uid)["state"]["inventory"].get("110", 0)
              for uid in ["7001", "7002"]}
    click(host, "冒险")
    click(host, "领取故事奖励")
    click(host, "下一章 · 交班之前")
    click(host, "开始故事")
    click(host, "我带队去守灯。")
    click(host, "前往副本")
    expect(host.get_by_label("选择副本", exact=True)).to_have_value("4")
    host.get_by_label("房间可见性", exact=True).select_option("public")
    click(host, "创建房间")
    click(guest, "同步大厅")
    join(guest)
    click(guest, "准备就绪")
    click(host, "同步房间")
    click(host, "准备就绪")
    click(host, "开始副本")
    expect(host.get_by_role("button", name="交给 7002 行动")).to_have_count(0)
    click(host, "激活协作点 #401")
    host.once("dialog", lambda dialog: dialog.accept())
    click(host, "交给 7002 行动")
    click(guest, "同步房间")
    expect(guest.locator("#room-fight")).to_contain_text("轮到你行动")
    expect(guest.get_by_role("button", name="交给 7001 行动")).to_have_count(0)
    click(guest, "普攻 单体攻击")
    click(guest, "发出呼救")
    click(host, "同步房间")
    expect(host.locator("#room-status")).to_contain_text("UID 7002 正在呼救")
    expect(host.locator("#cooperation")).to_contain_text("1 / 2 人")
    check_page(host, "dungeon-handoff-mobile")
    host.once("dialog", lambda dialog: dialog.accept())
    click(host, "救援 7002")
    expect(host.locator("#room-status")).not_to_contain_text("正在呼救")
    expect(host.locator("#cooperation")).to_contain_text("队伍救援剩余 0 次")
    click(host, "火花 强化攻击 · 灼烧")
    expect(host.locator("#room-status")).to_contain_text("副本通关")
    expect(host.locator("#cooperation")).to_contain_text("已达标")
    click(guest, "同步房间")
    for uid in before:
        test.assertEqual(test.cli("player", "show", uid)["state"]["inventory"]["110"], before[uid] + 1)
    click(guest, "离开房间")
    click(host, "同步房间")
    click(host, "离开房间")
    click(host, "冒险")
    expect(host.locator("#story-book")).to_contain_text("两座灯塔同时亮了")
    click(host, "领取故事奖励")
    record = test.cli("player", "show", "7001")["state"]
    test.assertIn("claimedAt", record["stories"]["5"])
    test.assertEqual(record["inventory"]["110"], before["7001"] + 3)
    # Both players answer every prompt. The team uses the regular battle
    # controls between prompts, including changing waves and stages.
    previous_stock = {uid: test.cli("player", "show", uid)["state"]["inventory"] for uid in ("7001", "7002")}
    host.get_by_label("选择故事", exact=True).select_option("10")
    click(host, "开始故事")
    click(host, "前往副本")
    expect(host.get_by_label("选择副本", exact=True)).to_have_value("5")
    host.get_by_label("房间可见性", exact=True).select_option("public")
    click(host, "创建房间")
    click(guest, "同步大厅")
    join(guest)
    click(guest, "准备就绪")
    click(host, "同步房间")
    click(host, "准备就绪")
    click(host, "开始副本")
    click(guest, "同步房间")
    prompts = []
    for _ in range(32):
        if "副本通关" in host.locator("#room-status").inner_text():
            break
        if host.locator("#raid-slot-1").count():
            expect(host.locator("#skill-basic")).to_have_count(0)
            expect(host.get_by_role("button", name="代为格挡")).to_have_count(0)
            spread = "分散" in host.locator("#room-fight").inner_text()
            prompts.append("spread" if spread else "focus")
            if len(prompts) == 1:
                check_page(guest, "raid-spread-mobile")
            click(host, "选择位置 1" if spread else "选择位置 2")
            click(guest, "同步房间")
            expect(guest.locator("#room-fight")).to_contain_text("UID 7001 · 位置")
            click(guest, "选择位置 2")
            click(host, "同步房间")
            expect(host.locator("#raid-report")).to_contain_text("破绽")
        else:
            actor, other = (host, guest) if host.locator("#skill-basic").count() else (guest, host)
            expect(actor.locator("#skill-basic")).to_be_visible()
            if actor.locator("#skill-flare").is_enabled():
                click(actor, "火花 强化攻击 · 灼烧")
            else:
                click(actor, "普攻 单体攻击")
            click(other, "同步房间")
    expect(host.locator("#room-status")).to_contain_text("副本通关")
    test.assertEqual(prompts, ["spread", "focus", "spread"])
    expect(host.locator("#raid-report")).to_contain_text("已通过 3 / 3")
    click(guest, "离开房间")
    click(host, "同步房间")
    click(host, "离开房间")
    for uid, old in previous_stock.items():
        earned = test.cli("player", "show", uid)["state"]["inventory"]
        test.assertGreaterEqual(earned["109"], old.get("109", 0) + 2)
        test.assertGreaterEqual(earned["110"], old.get("110", 0) + 1)
    stock = test.cli("player", "show", "7001")["state"]["inventory"]
    click(host, "冒险")
    click(host, "领取故事奖励")
    record = test.cli("player", "show", "7001")["state"]
    test.assertIn("claimedAt", record["stories"]["10"])
    test.assertEqual(record["inventory"]["103"], stock.get("103", 0) + 2)
    # Use the co-op branch with two participants. Both clients see the
    # current intent even when it is another participant's turn.
    host.get_by_label("选择故事", exact=True).select_option("11")
    click(host, "开始故事")
    click(host, "一起去。有人看锤，有人护着炉子。")
    click(host, "前往副本")
    expect(host.get_by_label("选择副本", exact=True)).to_have_value("71")
    host.get_by_label("房间可见性", exact=True).select_option("public")
    click(host, "创建房间")
    click(guest, "同步大厅")
    join(guest)
    click(guest, "准备就绪")
    click(host, "同步房间")
    click(host, "准备就绪")
    click(host, "开始副本")
    click(guest, "同步房间")
    expect(guest.locator("#intent-1")).to_contain_text("重砸")
    check_page(guest, "boss-mobile")
    late_phase = False
    for _ in range(24):
        if "副本通关" in host.locator("#room-status").inner_text():
            break
        actor, other = (host, guest) if host.locator("#skill-basic").count() else (guest, host)
        intent = actor.locator("#intent-1")
        expect(other.locator("#intent-1")).to_have_text(intent.inner_text())
        late_phase |= "阶段 2" in intent.inner_text()
        answer = intent.get_attribute("data-answer") or "basic"
        skill = actor.locator("#skill-" + answer)
        (skill if skill.is_enabled() else actor.locator("#skill-basic")).click()
        expect(actor.locator('[aria-busy="true"]')).to_have_count(0)
        click(other, "同步房间")
    test.assertTrue(late_phase)
    expect(host.locator("#room-status")).to_contain_text("副本通关")
    click(guest, "离开房间")
    click(host, "同步房间")
    click(host, "离开房间")
    click(host, "冒险")
    click(host, "继续故事")
    click(host, "领取故事奖励")
    test.assertIn("claimedAt", test.cli("player", "show", "7001")["state"]["stories"]["11"])
    # An early public departure restricts only the player who left.
    click(host, "副本")
    host.get_by_label("选择副本", exact=True).select_option("4")
    host.get_by_label("房间可见性", exact=True).select_option("public")
    click(host, "创建房间")
    click(guest, "同步大厅")
    join(guest)
    click(guest, "准备就绪")
    click(host, "同步房间")
    click(host, "准备就绪")
    click(host, "开始副本")
    click(guest, "同步房间")
    guest.once("dialog", lambda dialog: dialog.accept())
    click(guest, "离开房间")
    click(guest, "同步大厅")
    expect(guest.locator("#content")).to_contain_text("公开组队冷却")
    guest.get_by_label("选择副本", exact=True).select_option("1")
    guest.get_by_label("房间可见性", exact=True).select_option("public")
    expect(guest.get_by_role("button", name="创建房间")).to_be_disabled()
    expect(guest.get_by_role("button", name="快速匹配（公开）")).to_be_disabled()
    guest.get_by_label("房间可见性", exact=True).select_option("private")
    expect(guest.get_by_role("button", name="创建房间")).to_be_enabled()
    click(guest, "单人快速进入")
    expect(guest.locator("#room-status")).to_contain_text("仅限邀请")
    guest.once("dialog", lambda dialog: dialog.accept())
    click(guest, "离开房间")
    click(host, "同步房间")
    click(host, "离开房间")
    expect(host.locator("#content")).not_to_contain_text("公开组队冷却")
    # Visit a friend's actual arrangement without initializing the guest's home.
    click(host, "家园")
    click(host, "进入家园")
    click(host, "制作漂木凳")
    click(host, "领取漂木凳")
    click(host, "编辑庭院")
    click(host, "方格 1 / 1")
    click(host, "放置家具")
    click(host, "结束编辑")
    # The exhibit is an opt-in copy. Editing it hides the public copy;
    # publishing does not change the visitor policy or combat equipment.
    host.locator("#gallery summary").click()
    host.get_by_label("选择展厅", exact=True).select_option("1")
    host.get_by_label("展厅模板", exact=True).select_option("981")
    click(host, "创建展厅")
    host.get_by_label("展厅模板", exact=True).select_option("982")
    click(host, "更换模板")
    host.get_by_label("展示角色", exact=True).select_option("7")
    click(host, "选用展示角色")
    host.get_by_label("展示头像", exact=True).select_option("8")
    click(host, "保存展示头像")
    outfit = host.get_by_label("外观槽位 1", exact=True)
    expect(outfit.locator('[value="9803"]')).to_have_js_property("disabled", True)
    outfit.select_option("9801")
    host.get_by_label("外观槽位 2", exact=True).select_option("9802")
    click(host, "保存展示外观")
    first_card = test.cli("player", "show", "7001")["state"]
    test.assertNotIn("exhibit", first_card["gallery"])
    host.once("dialog", lambda dialog: dialog.dismiss())
    click(host, "向获准访客展出")
    test.assertEqual(test.cli("player", "show", "7001")["state"], first_card)
    host.once("dialog", lambda dialog: dialog.accept())
    click(host, "向获准访客展出")
    host.get_by_label("外观槽位 4", exact=True).select_option("9806")
    click(host, "保存展示外观")
    expect(host.get_by_role("button", name="撤下展卡")).to_have_count(0)
    host.once("dialog", lambda dialog: dialog.accept())
    click(host, "向获准访客展出")
    check_page(host, "gallery-owner")
    click(host, "离开展厅")
    owner = test.cli("player", "show", "7001")["state"]
    test.assertEqual(owner["gallery"]["exhibit"]["pieces"], [9801, 9802, 9806])
    test.assertEqual(owner["equipment"], first_card["equipment"])
    original = test.cli("player", "show", "7001")["state"]["housing"]
    click(host, "好友")
    host.get_by_label("输入玩家 UID", exact=True).fill("7002")
    click(host, "发出申请")
    click(guest, "好友")
    click(guest, "接受")
    click(host, "刷新")
    for page in (host, guest):
        click(page, "查看庭院来访")
        expect(page.get_by_label("我的庭院访问权限")).to_have_value("closed")

    def permission(value, accept=True):
        host.get_by_label("我的庭院访问权限").select_option(value)
        host.once("dialog", lambda dialog: dialog.accept() if accept else dialog.dismiss())
        click(host, "保存访问权限")

    expect(guest.get_by_label("我的庭院访问权限").locator('[value="friends"]')).to_have_js_property("disabled", True)
    permission("approval")
    click(guest, "申请参观")
    click(guest, "撤回来访申请")
    click(guest, "申请参观")
    click(host, "同步来访")
    click(host, "拒绝来访 7002")
    click(guest, "同步来访")
    expect(guest.get_by_role("button", name="查看好友布局")).to_have_count(0)
    click(guest, "申请参观")
    click(host, "同步来访")
    click(host, "允许来访 7002")
    click(guest, "同步来访")
    expect(guest.locator("#guest-layout")).to_have_count(0)
    click(guest, "查看好友布局")
    layout = guest.locator("#guest-layout")
    expect(layout).to_contain_text("只读")
    expect(layout).to_contain_text("漂木凳")
    expect(layout).to_contain_text("手作展卡 #1 · 灯匠阁楼")
    expect(layout).to_contain_text("角色 #7 · 头像 #8")
    expect(layout).to_contain_text("灰蓝围裙、铜扣短披、帆布帽")
    expect(layout.locator("svg.chart g")).to_have_count(1)
    expect(layout.locator("input, button, select, textarea, [contenteditable]")).to_have_count(0)
    for width in [320, 390, 768, 960, 1366]:
        guest.set_viewport_size({"width": width, "height": 840})
        check_controls(test, guest)
        test.assertTrue(layout.evaluate("""el => {
            const heading = el.querySelector("h3").getBoundingClientRect();
            const chart = el.querySelector("svg").getBoundingClientRect();
            return heading.width >= 200 && chart.width >= 200 && heading.bottom <= chart.top;
        }"""))
    guest.set_viewport_size({"width": 320, "height": 840})
    check_page(guest, "visit-mobile")
    check_page(host, "visit-host")
    click(host, "请离访客 7002")
    click(guest, "同步来访")
    expect(layout).to_have_count(0)
    permission("friends", accept=False)
    click(host, "同步来访")
    expect(host.get_by_label("我的庭院访问权限")).to_have_value("approval")
    permission("friends")
    click(guest, "申请参观")
    click(guest, "离开好友庭院")
    click(guest, "申请参观")
    click(guest, "查看好友布局")
    click(host, "家园")
    host.locator("#gallery summary").click()
    click(host, "撤下展卡")
    click(guest, "查看好友布局")
    expect(layout).to_contain_text("漂木凳")
    expect(layout).not_to_contain_text("手作展卡")
    click(host, "好友")
    click(host, "查看庭院来访")
    permission("closed")
    click(guest, "同步来访")
    expect(layout).to_have_count(0)
    expect(guest.get_by_role("button", name="查看好友布局")).to_have_count(0)
    test.assertEqual(test.cli("player", "show", "7001")["state"]["housing"], original)
    test.assertNotIn("housing", test.cli("player", "show", "7002")["state"])
    for page in [host, guest]:
        click(page, "退出登录")
        expect(page.locator("#content")).to_be_empty()
        test.assertEqual(page.evaluate("[localStorage.length, sessionStorage.length, document.cookie]"), [0, 0, ""])
        page.close()
    test.assertFalse(failures, failures)


def main():
    test = system.Native()
    try:
        test.setUp()
        test.seed_demo()
        # An isolated two-stage drill guarantees the second encounter knocks
        # out the solo fighter, without changing the regular demo rooms.
        path = test.root / "rules.json"
        rules = json.loads(path.read_bytes())
        rules["combat"]["encounters"]["4"] = {
            "name": "自救演练", "turnLimit": 8, "waves": [[{"name": "反击木偶", "hp": 32, "attack": 120}]]}
        drill = rules["dungeons"]["3"]
        rules["dungeons"]["104"] = {**drill, "name": "中继演练",
                                  "nextStages": [{**drill["nextStages"][0], "encounterId": 4}]}
        # Force a predictable knockout while retaining the original cooperative
        # objective, participation rules and story dependency for dungeon 4.
        rules["dungeons"]["4"]["encounterId"] = 4
        path.write_text(json.dumps(rules), encoding="utf-8")
        password = secrets.token_hex(16)
        test.cli("account", "create", "guest", "7002", stdin=password)
        test.cli("player", "apply", "7002", "avatar.grant", stdin='{"avatarId":7}')
        test.cli("give", "7002", "110", "2147483647")
        test.cli("give", "7001", "42", "1")
        with test.running(), sync_playwright() as pw:
            executable = os.environ.get("CHROMIUM") or shutil.which("chromium") or shutil.which("google-chrome")
            browser = pw.chromium.launch(executable_path=executable, headless=True)
            try:
                exercise(test, browser, password)
            finally:
                browser.close()
    finally:
        test.doCleanups()
    print("Verified private and approved rooms, version conflicts, polling, turns, relays, revival, handoffs, rescue, participation rewards, story settlement and private courtyard visits.")


if __name__ == "__main__":
    main()
