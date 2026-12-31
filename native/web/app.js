"use strict";

(() => {
  // No cookies or Web Storage. All credentials live only in this document.
  const $ = id => document.getElementById(id);
  const entries = obj => Object.entries(obj || {});
  const now = () => Math.floor(Date.now() / 1000);
  const when = seconds => new Date(seconds * 1000).toLocaleString("zh-CN", {hour12: false});
  const names = {overview: "概览", inventory: "仓库", goals: "任务", team: "队伍", mail: "邮件", friends: "好友"};
  const failures = {
    UNAUTHORIZED: "登录已失效，请重新登录。", INVALID_CREDENTIALS: "账号或密码不正确。",
    RATE_LIMITED: "尝试过于频繁，请稍后再试。", SERVER_FULL: "在线人数已达上限。",
    CONFLICT: "存档已在其他位置更新。请刷新核对，未自动重试。", UNAVAILABLE: "服务暂时不可用，请稍后刷新。",
    INVALID_TEXT: "请检查输入内容。", EMPTY_TEXT: "请填写有效文字。", TEXT_TOO_LONG: "输入内容太长。",
    DAILY_ALREADY_CLAIMED: "今天的奖励已经领取。", LIMIT_REACHED: "已达本期购买上限。",
    INSUFFICIENT_ITEMS: "所需材料不足。", INVENTORY_FULL: "背包已满，请先整理背包。",
    STACK_LIMIT: "本次操作会超过物品堆叠上限。", PREREQUISITE_NOT_MET: "前置条件尚未完成。",
    REWARD_NOT_READY: "奖励尚未开放。", MAIL_EXPIRED: "这封邮件已过期。",
    EXPEDITION_LIMIT: "派遣名额已满。", EXPEDITION_OCCUPIED: "当前路线已有派遣。",
    AVATAR_ON_EXPEDITION: "该角色已在派遣中。", EXPEDITION_NOT_READY: "派遣尚未完成。",
    EXPEDITION_FINISHED: "派遣已完成，请刷新后领奖。", LEVEL_REQUIRED: "玩家等级不足。",
    COMPOUND_NOT_READY: "还没有完成的加工品。", COMPOUND_QUEUE_FULL: "队列已满，请先领取成品。",
    COMPOUND_RECIPE_CHANGED: "配方已经变更，请先领完旧订单。", INVALID_ITEM_OPTION: "请选择有效的物品包。",
    SKILL_LEVEL_CHANGED: "技能等级已变化，请刷新后再试。", TALENT_OUT_OF_ORDER: "请依次解锁天赋。",
    TRAINING_REQUIREMENTS: "角色等级或突破阶段不足。", REWARD_ALREADY_CLAIMED: "已领取过该奖励。",
    ACCOUNT_UNAVAILABLE: "账号不存在或当前不可用。", SELF_TARGET: "请选择其他玩家。",
    ALREADY_FRIENDS: "你们已经是好友。", NOT_FRIENDS: "当前无法向此玩家发送消息。"
  };
  let token = "", etag = "", page = "overview", busy = false, toast;
  let player, catalog, contacts, chat, queueTimer, trainedAvatar = "";
  const make = (tag, cls = "", ...children) => {
    const node = document.createElement(tag);
    if (cls) node.className = cls;
    node.append(...children);
    return node;
  };
  const div = (cls, ...children) => make("div", cls, ...children);
  const icon = id => {
    const svg = document.createElementNS("http://www.w3.org/2000/svg", "svg");
    const use = document.createElementNS(svg.namespaceURI, "use");
    use.setAttribute("href", "#" + id);
    svg.setAttribute("class", "icon");
    svg.setAttribute("aria-hidden", "true");
    svg.append(use);
    return svg;
  };
  const button = (label, fn, cls = "") => {
    const el = make("button", cls, label);
    el.type = "button";
    el.addEventListener("click", () => perform(fn));
    return el;
  };
  const input = (name, value = "", max = 64) => {
    const el = make("input");
    el.value = value;
    el.placeholder = name;
    el.setAttribute("aria-label", name);
    el.maxLength = max;
    el.autocomplete = "off";
    return el;
  };
  function select(name, options) {
    const el = make("select");
    el.setAttribute("aria-label", name);
    for (const [value, text] of options) el.add(new Option(text, value));
    return el;
  }
  const label = (name, field) => make("label", "", name, field);
  const text = value => make("p", "", String(value));
  const small = value => make("small", "", String(value));
  const tag = value => make("span", "tag", String(value));
  const hint = value => make("p", "empty", value);
  const panel = (title, ...children) => make("section", "panel", make("h2", "", title), ...children);
  const info = (heading, detail) => div("", make("h3", "", heading), text(detail));
  const row = (primary, ...controls) => div("row", primary, div("tools", ...controls));
  const items = obj => entries(obj).map(([id, count]) => "#" + id + " × " + count).join("、");
  const badge = (title, value, dest) => {
    const el = button(icon(dest), () => open(dest), "panel");
    el.append(small(title), make("strong", "", String(value)));
    return el;
  };
  function list(panel, data, render, empty) {
    if (!data.length) panel.append(hint(empty));
    // Large operator catalogs and imported inventories should remain responsive.
    let offset = 0;
    const more = button("显示更多", () => next(), "quiet");
    function next() {
      more.remove();
      for (const entry of data.slice(offset, offset + 40)) panel.append(render(entry));
      offset += 40;
      if (offset < data.length) panel.append(more);
    }
    next();
    return panel;
  }

  async function request(path, method = "GET", body, revision) {
    const headers = {};
    if (token) headers.Authorization = "Bearer " + token;
    if (body) headers["Content-Type"] = "application/json";
    if (revision) headers["If-Match"] = revision;
    const controller = new AbortController();
    const timer = setTimeout(() => controller.abort(), 15000);
    try {
      const response = await fetch(path, {method, headers, mode: "same-origin", credentials: "omit",
        cache: "no-store", redirect: "error", referrerPolicy: "no-referrer",
        body: body ? JSON.stringify(body) : undefined, signal: controller.signal});
      const parsed = await response.json();
      if (!response.ok) throw Object.assign(new Error(), {code: parsed.error, status: response.status});
      return {data: parsed.data ?? parsed, etag: response.headers.get("ETag")};
    } finally {
      clearTimeout(timer);
    }
  }

  function message(value, error = false) {
    clearTimeout(toast);
    const note = $("notice");
    note.textContent = value;
    note.className = error ? "error" : "";
    note.hidden = false;
    toast = setTimeout(() => { note.hidden = true; }, error ? 8500 : 3700);
  }

  function forget(feedback = "") {
    token = etag = "";
    player = catalog = contacts = chat = null;
    page = "overview";
    $("workspace").hidden = true;
    $("content").replaceChildren();
    clearInterval(queueTimer);
    trainedAvatar = "";
    $("who").textContent = $("revision").textContent = "";
    $("notice").hidden = true;
    $("signin").hidden = false;
    $("password").value = "";
    $("feedback").textContent = feedback;
  }

  async function perform(action) {
    if (busy) return;
    busy = true;
    const area = $("workspace").hidden ? $("login") : $("workspace");
    area.setAttribute("aria-busy", "true");
    try {
      await action();
    } catch (error) {
      const msg = failures[error.code] || (error.status ? "操作未完成，请检查数据和服务器规则。" :
        "未能确认操作结果，请刷新核对后再试。");
      if (error.status === 401 || $("workspace").hidden) {
        forget(error.status === 401 && !token ? failures.INVALID_CREDENTIALS : msg);
      } else {
        message(msg, true);
      }
    } finally {
      busy = false;
      area.removeAttribute("aria-busy");
    }
  }

  function record(snapshot) {
    if (!snapshot.etag || !snapshot.data?.state) throw new Error("Missing versioned snapshot");
    player = snapshot.data;
    etag = snapshot.etag;
  }
  async function change(action, args = {}, feedback = "已保存") {
    // A failed or ambiguous response is never retried against a new version.
    const snapshot = await request("/api/v1/actions", "POST", {action, args}, etag);
    record(snapshot);
    render();
    message(feedback);
  }
  async function refresh() {
    const [snapshot, rules] = await Promise.all([request("/api/v1/player"), request("/api/v1/catalog")]);
    record(snapshot);
    catalog = rules.data;
    if (page === "friends") await loadFriends();
    render();
  }
  async function open(dest) {
    if (dest === "friends") await loadFriends();
    clearTimeout(toast);
    $("notice").hidden = true;
    page = dest;
    render();
    $("heading").focus({preventScroll: true});
    window.scrollTo(0, 0);
  }
  function render() {
    clearInterval(queueTimer);
    $("who").textContent = "UID " + player.uid;
    $("revision").textContent = "存档 v" + player.version;
    $("heading").textContent = names[page];
    for (const el of $("nav").children) {
      if (el.dataset.page === page) el.setAttribute("aria-current", "page");
      else el.removeAttribute("aria-current");
    }
    const result = {overview, inventory, goals, team, mail, friends}[page](player.state);
    $("content").replaceChildren(...result);
  }

  function overview(state) {
    const p = state.profile;
    const profile = make("section", "panel hero", icon("team"), small("UID " + player.uid + "    /    Lv. " + p.level),
      make("h2", "", p.nickname), text(p.signature || "还没有设置签名"));
    const stats = div("stats", badge("物品种类", entries(state.inventory).length, "inventory"),
      badge("已获角色", entries(state.world?.avatars).length, "team"),
      badge("未读邮件", state.mail.filter(m => !m.read && m.expiresAt > now()).length, "mail"));
    const nick = input("昵称", p.nickname, 32);
    const bio = input("签名", p.signature, 280);
    const edit = panel("修改资料", div("stack", label("昵称", nick), label("签名", bio),
      button("保存资料", () => change("profile.update", {nickname: nick.value, signature: bio.value}, "个人资料已更新"), "primary")));
    const todo = panel("今日安排");
    const daily = catalog.economy.daily;
    if (daily) {
      const claimed = state.dailyDay >= Math.floor((now() + 14400) / 86400);
      todo.append(row(info("每日奖励", items(daily)), claimed ? tag("已领取") :
        button("领取", () => change("daily.claim", {}, "每日奖励已放入背包"))));
    }
    const active = entries(state.world?.quests).filter(([, q]) => !q.claimedAt).length;
    todo.append(row(info("任务进度", active + " 个进行中或待领奖"), button("查看任务", () => open("goals"))));
    const jobs = entries(state.expeditions);
    todo.append(row(info("离线派遣", jobs.filter(([, j]) => j.finishAt <= now()).length + " 个可领取"),
      button("管理队伍", () => open("team"))));
    return [profile, stats, div("grid", todo, edit)];
  }

  function inventory(state) {
    const econ = catalog.economy;
    const grid = list(div("items"), entries(state.inventory), ([id, count]) =>
      div("item", small("物品 #" + id), make("strong", "", "× " + count)), "背包里暂无物品。");
    const bag = panel("背包    " + entries(state.inventory).length + " / " + econ.slots, grid);
    function offers(key, title, verb, action) {
      return list(panel(title), entries(econ[key]), ([id, definition]) => {
        const limit = definition.limit ? " · 限 " + definition.limit + " 份" : "";
        const details = info(items(definition.items), "消耗 " + items(definition.cost) + limit);
        details.prepend(small((key === "shop" ? "商品 " : "配方 ") + id));
        return row(details, button(verb, () => change(action, {id: Number(id), count: 1}, verb + "成功")));
      }, "本服暂未配置" + title + "。");
    }
    const result = [bag, div("grid", offers("shop", "商店", "购买", "shop.buy"), offers("recipes", "合成", "合成", "craft"))];
    const packs = entries(state.inventory).filter(([id]) => econ.usable?.[id]);
    if (packs.length) result.push(list(panel("可使用物品"), packs, ([id, count]) => {
      const pack = econ.usable[id];
      const choices = entries(pack.choices).map(([key, value]) => [key, "选项 " + key + " · " + items(value)]);
      const pick = choices.length ? select("物品 #" + id + " 的奖励", choices) : null;
      const use = button("使用 #" + id, () => {
        const args = {id: +id, count: 1};
        if (pick) args.option = +pick.value;
        return change("item.use", args, "物品已兑换");
      });
      const desc = info("物品 #" + id + " · 剩余 " + count + " 件",
        pick ? "选择一份奖励，每次使用 1 件。" : "每件可兑换 " + items(pack.items));
      return pick ? row(desc, pick, use) : row(desc, use);
    }));
    const work = processing(state);
    if (work) result.push(work);
    return result;
  }

  function processing(state) {
    const recipes = catalog.production?.compounds || {};
    const jobs = state.compounds || {};
    const ids = [...new Set([...Object.keys(jobs), ...Object.keys(recipes)])];
    if (!ids.length) return null;
    const updates = [];
    const work = panel("离线加工");
    if (entries(jobs).length) {
      work.append(row(info("已下单的配方将按原条件结算", "同一种配方按顺序加工，完成一份即可领取。"),
        button("领取全部成品", () => change("compound.claim", {all: true}, "成品已放入背包"))));
    }
    list(work, ids, id => {
      const job = jobs[id], recipe = recipes[id];
      const controls = [];
      const desc = info("配方 #" + id, recipe ?
        "每份消耗 " + items(recipe.cost) + "，产出 " + items(recipe.items) + " · " + recipe.seconds + " 秒" :
        "配方已停用，仍可领取旧订单。");
      if (recipe && state.profile.level < (recipe.minLevel || 1)) {
        controls.push(tag("玩家等级 " + recipe.minLevel + " 开放"));
      } else if (recipe && (job?.count || 0) < recipe.maxCount) {
        const remaining = recipe.maxCount - (job?.count || 0);
        const count = input("加工 #" + id + " 的数量", "1");
        count.type = "number";
        count.min = "1";
        count.max = String(remaining);
        count.required = true;
        controls.push(count, button((job ? "追加 #" : "加工 #") + id, () => {
          if (!count.reportValidity()) return;
          return change("compound.start", {id: +id, count: count.valueAsNumber}, "已加入加工队列");
        }));
      }
      if (job) {
        const progress = small("");
        const claim = button("领取成品 #" + id, () => change("compound.claim", {id: +id}, "成品已放入背包"));
        const update = () => {
          const elapsed = Math.max(0, now() - job.startedAt);
          const ready = Math.min(job.count, Math.floor(elapsed / job.seconds));
          const next = ready < job.count ? " · 下一份还需 " + (job.seconds - elapsed % job.seconds) + " 秒" : "";
          progress.textContent = "已完成 " + ready + " / " + job.count + " · 每份 " + items(job.items) + next;
          claim.disabled = !ready;
        };
        updates.push(update);
        update();
        desc.append(progress);
        controls.push(claim);
      }
      return row(desc, ...controls);
    });
    if (updates.length) queueTimer = setInterval(() => updates.forEach(update => update()), 1000);
    return work;
  }

  function goals(state) {
    function group(key, type, title) {
      const quests = key === "quests";
      return list(panel(title), entries(catalog.world[key]), ([id, def]) => {
        const progress = state.world?.[key]?.[id];
        const current = progress?.progress || 0;
        const target = progress?.target || def.target;
        const desc = info((quests ? "任务 #" : "成就 #") + id + " · " + current + " / " + target,
          items(progress?.pendingRewards || def.rewards) || "无物品奖励");
        const meter = make("progress");
        meter.max = target;
        meter.value = current;
        meter.setAttribute("aria-label", "当前进度");
        desc.append(meter);
        const args = {[type + "Id"]: Number(id)};
        let control;
        if (progress?.claimedAt) control = tag("已领取");
        else if (progress?.completedAt) control = button("领取奖励", () => change(type + ".claim", args, "奖励已领取"));
        else if (!progress && quests) control = button("接取", () => change("quest.accept", args, "已接取任务"));
        else control = tag("进行中");
        return row(desc, control);
      }, "暂无" + title + "。");
    }
    return [div("grid", group("quests", "quest", "任务列表"), group("achievements", "achievement", "成就"))];
  }

  function team(state) {
    const world = state.world || {};
    const rosters = list(panel("队伍"), entries(world.teams), ([id, t]) => {
      const members = t.avatarIds.map(a => "#" + a).join("、") || "尚未编入成员";
      const current = world.activeTeamId === Number(id);
      const controls = [];
      if (current) {
        for (const a of t.avatarIds) {
          controls.push(world.activeAvatarId === a ? tag("当前 #" + a) :
            button("切换 #" + a, () => change("team.switch", {avatarId: a})));
        }
      } else if (t.avatarIds.length) {
        controls.push(button("使用队伍", () => change("team.select", {teamId: Number(id)})));
      }
      return row(info(t.name || "队伍 #" + id, members), ...controls);
    }, "暂无队伍。获得首个角色后会自动建队。");
    const jobs = state.expeditions || {};
    const routes = catalog.expeditions.routes || {};
    const max = catalog.expeditions.limit || 0;
    const log = panel("离线派遣    " + entries(jobs).length + " / " + max);
    for (const [key, job] of entries(jobs)) {
      const ready = now() >= job.finishAt;
      const caption = ready ? "领取奖励" : "召回";
      log.append(row(info("角色 #" + key + " · 路线 " + job.routeId, when(job.finishAt) + " 完成"),
        button(caption, () => {
          if (ready || confirm("提前召回不会获得奖励。确定召回吗？")) {
            return change(ready ? "expedition.claim" : "expedition.recall", {avatarId: Number(key)});
          }
        })));
    }
    const free = entries(world.avatars).filter(([a]) => !jobs[a]).map(([a]) => [a, "角色 #" + a]);
    const options = [];
    for (const [id, route] of entries(routes)) {
      if (state.profile.level < (route.minLevel || 1) || Object.values(jobs).some(j => j.routeId === +id)) continue;
      for (const [hours, rewards] of entries(route.hours)) {
        options.push([id + "/" + hours, "路线 " + id + " · " + hours + " 小时 · " + items(rewards)]);
      }
    }
    if (entries(jobs).length < max && free.length && options.length) {
      const member = select("选择角色", free);
      const itinerary = select("选择路线", options);
      log.append(div("stack", label("角色", member), label("路线与奖励", itinerary),
        button("开始派遣", () => {
          const [routeId, hours] = itinerary.value.split("/").map(Number);
          return change("expedition.start", {routeId, hours, avatarId: +member.value}, "派遣已开始");
        }, "primary")));
    } else if (!entries(jobs).length) {
      log.append(hint(max ? "暂无可派遣的角色或路线。" : "本服暂未开启派遣。"));
    }
    const result = [div("grid", rosters, log)];
    const eligible = entries(world.avatars).filter(([id]) => catalog.training?.[id]);
    const gear = fittingRoom(world.avatars, state.equipment?.items);
    if (gear) result.push(gear);
    if (eligible.length) result.push(training(eligible));
    return result;
  }

  function fittingRoom(avatars, gear) {
    const roster = entries(avatars).map(([id]) => [id, "角色 #" + id]);
    if (!roster.length || !entries(gear).length) return null;
    const owner = id => id ? "角色 #" + id : "仓库";
    const slots = new Map();
    for (const [id, item] of entries(gear)) {
      if (catalog.equipment.types[item.itemId]?.slot !== item.slot) continue;
      if (!slots.has(item.slot)) slots.set(item.slot, []);
      slots.get(item.slot).push([id, item]);
    }
    if (!slots.size) return null;
    const member = select("试穿角色", roster);
    const options = div(""), changes = div("");
    const picks = new Map();
    const requestArgs = () => ({
      avatarId: +member.value,
      ids: [...picks.values()].map(pick => +pick.value).filter(Boolean)
    });
    const preview = button("预览换装", async () => {
      const args = requestArgs();
      const version = etag;
      const response = await request("/api/v1/actions/preview", "POST", {action: "equipment.loadout", args}, version);
      // A changed selection or a re-render makes this proposal obsolete.
      if (version !== etag || JSON.stringify(requestArgs()) !== JSON.stringify(args)) return;
      const proposed = response.data;
      if (!proposed.preview || proposed.version !== player.version) throw new Error("Invalid preview");
      const after = proposed.state.equipment.items;
      const changed = entries(gear).filter(([id, item]) => item.avatarId !== after[id].avatarId);
      const summary = div("proposal", make("strong", "", "换装预览 · 尚未保存"));
      for (const [id, item] of changed) {
        summary.append(text("装备 #" + id + "　" + owner(item.avatarId) + " → " + owner(after[id].avatarId)));
      }
      const submit = button("确认换装", () => {
        if (version !== etag || JSON.stringify(requestArgs()) !== JSON.stringify(args)) return reset();
        return change("equipment.loadout", args, "已保存换装方案");
      }, "primary");
      summary.append(div("tools", submit, button("取消预览", reset, "quiet")));
      changes.replaceChildren(summary);
    });
    function reset() {
      changes.replaceChildren();
      const count = requestArgs().ids.length;
      preview.disabled = !count || count > 32;
      if (count > 32) changes.append(hint("每次最多更换 32 件装备。"));
    }
    function choose() {
      picks.clear();
      options.replaceChildren();
      list(options, [...slots].sort(([a], [b]) => a - b), ([slot, items]) => {
        const current = items.find(([, item]) => item.avatarId === +member.value);
        const choices = [["", "保持原状"]];
        for (const [id, item] of items) {
          if (item.avatarId !== +member.value) {
            choices.push([id, "装备 #" + id + " · 型号 " + item.itemId + " · 等级 " + item.level + " · " + owner(item.avatarId)]);
          }
        }
        const pick = select("更换槽位 " + slot, choices);
        pick.disabled = choices.length === 1;
        picks.set(slot, pick);
        pick.addEventListener("change", reset);
        return row(info("槽位 " + slot, current ? "当前装备 #" + current[0] + " · 型号 " + current[1].itemId : "当前未穿戴"), pick);
      });
      reset();
    }
    member.addEventListener("change", choose);
    choose();
    return panel("批量换装", label("试穿角色", member), options, preview, changes);
  }

  function training(eligible) {
    const pick = select("培养角色", eligible.map(([id, a]) => [id, "角色 #" + id + " · 等级 " + (a.level || 1)]));
    const details = div("");
    if (eligible.some(([id]) => id === trainedAvatar)) pick.value = trainedAvatar;
    function fill() {
      trainedAvatar = pick.value;
      const avatarId = +pick.value;
      const avatar = player.state.world.avatars[avatarId];
      const config = catalog.training[avatarId];
      const level = avatar.level || 1;
      const stage = avatar.promoteLevel || 0;
      const rows = [];
      const control = (step, title, action, args) => {
        if (level < (step.minLevel || 1)) return tag("角色等级 " + step.minLevel + " 开放");
        if (stage < (step.minPromoteLevel || 0)) return tag("突破 " + step.minPromoteLevel + " 阶开放");
        return button(title, () => change(action, {avatarId, ...args}, "角色培养已更新"));
      };
      for (const [id, steps] of entries(config.skills)) {
        const oldLevel = avatar.skillLevelMap?.[id] || 1;
        const step = steps[oldLevel - 1];
        const desc = info("技能 #" + id + " · 等级 " + oldLevel, step ? "升级消耗 " + items(step.cost) : "已达当前等级上限");
        rows.push(step ? row(desc, control(step, "升级技能 #" + id, "avatar.skill", {skillId: +id, oldLevel})) : row(desc));
      }
      if (config.talents?.length) {
        const talents = avatar.talentIdList || [];
        const step = config.talents[talents.length];
        const desc = info("天赋 · 已解锁 " + talents.length + " / " + config.talents.length,
          step ? "下一项 #" + step.id + " · 消耗 " + items(step.cost) : "已解锁全部天赋");
        rows.push(step ? row(desc, control(step, "解锁天赋 #" + step.id, "avatar.talent", {talentId: step.id})) : row(desc));
      }
      if (config.friendship) {
        const current = avatar.fetterLevel || 1;
        rows.push(row(info("好感等级 " + current, "当前好感经验 " + (avatar.fetterExp || 0))));
        for (const [lv, reward] of entries(config.friendship.rewards)) {
          const got = +lv <= (avatar.fetterRewardFloor || 0) || avatar.rewardedFetterLevels?.includes(+lv);
          const action = got ? tag("已领取") : current < +lv ? tag("未达到") :
            button("领取好感奖励", () => change("avatar.friendship.claim", {avatarId, level: +lv}, "奖励已领取"));
          rows.push(row(info("好感 " + lv + " 级奖励", items(reward.items)), action));
        }
      }
      details.replaceChildren(...rows);
    }
    pick.addEventListener("change", fill);
    fill();
    return panel("角色培养", label("培养角色", pick), details);
  }

  function mail(state) {
    const letters = [...state.mail].sort((a, b) => Number(!!b.starred) - Number(!!a.starred) || b.id - a.id);
    return [list(panel("收件箱"), letters, m => {
      const desc = info(m.title, m.content);
      desc.prepend(small(m.sender + " · " + when(m.sentAt) + (m.read ? "" : " · 未读")));
      const attachment = items(m.items);
      if (attachment) desc.append(small(attachment + (m.claimed ? " · 已领取" : "")));
      const expired = m.expiresAt <= now();
      const controls = [];
      if (expired) controls.push(tag("已过期"));
      else {
        controls.push(button(m.starred ? "取消星标" : "星标", () =>
          change("mail.star", {id: m.id, starred: !m.starred}), "quiet"));
        if (!m.read) controls.push(button("标为已读", () => change("mail.read", {id: m.id}), "quiet"));
        if (attachment && !m.claimed) controls.push(button("领取附件", () => change("mail.claim", {id: m.id}, "附件已领取")));
      }
      if (expired || !attachment || m.claimed) {
        controls.push(button("删除", () => {
          if (confirm("确定删除这封邮件吗？")) return change("mail.delete", {id: m.id}, "已删除邮件");
        }, "danger"));
      }
      return row(desc, ...controls);
    }, "暂时没有邮件。")];
  }

  const social = (action, targetUid, extra = {}) => request("/api/v1/social", "POST", {action, args: {targetUid, ...extra}});
  async function loadFriends() {
    contacts = (await request("/api/v1/social")).data;
    if (chat && contacts.friends.some(f => f.uid === chat.uid)) await history(chat.uid);
    else chat = null;
  }
  async function history(uid) {
    const result = (await social("chat.history", uid, {limit: 50})).data;
    chat = {uid, ...result};
  }
  async function relation(action, uid) {
    await social("friend." + action, uid);
    await loadFriends();
    render();
    message("好友列表已更新");
  }
  function friends() {
    const uid = input("输入玩家 UID", "", 10);
    uid.inputMode = "numeric";
    const add = panel("添加好友", div("tools", uid, button("发出申请", () => {
      if (!/^[1-9][0-9]{0,9}$/.test(uid.value) || +uid.value > 2147483647) return message("请输入正确的 UID。", true);
      return relation("request", +uid.value);
    }, "primary")));
    const inbox = list(panel("收到的申请"), contacts.incoming, c =>
      row(info("UID " + c.uid, "请求添加好友"), button("接受", () => relation("accept", c.uid)),
        button("拒绝", () => relation("decline", c.uid), "quiet")), "暂无好友申请。");
    for (const c of contacts.outgoing) {
      add.append(row(info("UID " + c.uid, "等待对方确认"), button("撤回", () => relation("cancel", c.uid))));
    }
    const saved = list(panel("我的好友"), contacts.friends, c =>
      row(info("UID " + c.uid, c.unread + " 条未读"), button("会话", async () => {
        await history(c.uid);
        render();
      })), "暂无好友。");
    const stack = div("stack", add, inbox, saved);
    if (!chat) return [stack];
    const lines = div("messages");
    for (const m of chat.messages) {
      const line = make("p", m.senderUid === player.uid ? "self" : "", m.text);
      line.title = when(m.sentAt);
      lines.append(line);
    }
    if (!chat.messages.length) lines.append(hint("开始你们的对话。"));
    const draft = input("输入消息", "", 512);
    const send = async () => {
      if (!draft.value.trim()) return;
      await social("chat.send", chat.uid, {text: draft.value});
      await loadFriends();
      render();
    };
    draft.addEventListener("keydown", event => {
      if (event.key === "Enter" && !event.isComposing) perform(send);
    });
    const pane = panel("UID " + chat.uid + " · 最近 50 条", lines, div("tools", draft, button("发送", send, "primary")));
    if (chat.unread && chat.messages.length) pane.append(button("标为已读", async () => {
      await social("chat.read", chat.uid, {messageId: chat.messages.at(-1).id});
      await loadFriends();
      render();
    }, "plain"));
    requestAnimationFrame(() => { lines.scrollTop = lines.scrollHeight; });
    return [div("grid", stack, pane)];
  }

  async function connect() {
    if (!window.isSecureContext) {
      $("status").textContent = "连接未加密";
      $("feedback").textContent = "请使用 HTTPS 或本机回环地址访问。";
      return;
    }
    try {
      const response = await request("/health/ready");
      if (response.data.status !== "UP") throw new Error();
      $("status").textContent = "服务器在线";
      $("status").classList.add("ready");
      $("enter").disabled = false;
    } catch {
      $("status").textContent = "等待服务器就绪";
      setTimeout(connect, 5000);
    }
  }

  for (const [id, label] of entries(names)) {
    const item = button(icon(id), () => open(id));
    item.append(label);
    item.dataset.page = id;
    $("nav").append(item);
  }
  $("login").addEventListener("submit", event => {
    event.preventDefault();
    if (busy || $("enter").disabled || !window.isSecureContext) return;
    perform(async () => {
      $("feedback").textContent = "";
      const login = {username: $("username").value, password: $("password").value};
      $("password").value = "";
      const data = (await request("/api/v1/login", "POST", login)).data;
      token = data.token;
      try {
        await refresh();
      } catch (error) {
        await request("/api/v1/session", "DELETE").catch(() => {});
        throw error;
      }
      $("signin").hidden = true;
      $("workspace").hidden = false;
      $("heading").focus();
    });
  });
  $("sync").addEventListener("click", () => perform(async () => {
    await refresh();
    message("已读取最新存档");
  }));
  $("logout").addEventListener("click", () => perform(async () => {
    let msg = "";
    try { await request("/api/v1/session", "DELETE"); }
    catch (error) { if (error.status !== 401) msg = "已清除本页登录信息，未确认服务器是否注销。"; }
    forget(msg);
  }));
  window.addEventListener("pageshow", event => {
    if (event.persisted) forget("页面已恢复，请重新登录。");
  });
  connect();
})();
