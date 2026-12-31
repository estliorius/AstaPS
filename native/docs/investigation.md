# 每日委托、航道调查和图鉴

[调查示例](../examples/investigation.json) 使用 [workshop.json](../examples/workshop.json) 里的剧情、场景、战斗、塔层、副本和经济配置。新玩家可先读 `GET /api/v1/player`，再通过 `POST /api/v1/actions` 逐步操作，每次写入带上最新存档版本。任务进度只来自服务器成功结算的事件。

## 完成今日委托

今天还未签到的玩家可按下表完成委托。首次产生事件时会自动开板，`investigation.refresh` 可提前查看目标，也可手动更新到当天。

| 动作 | 参数 | 结果 |
| --- | --- | --- |
| `investigation.refresh` | `{}` | 创建调查记录或更新过期委托 |
| `daily.claim` | `{}` | 完成报到目标 101，解锁采购目标 102 |
| `investigation.target` | `{"goalId":101}` | 领取报到奖励 |
| `shop.buy` | `{"id":11,"count":2}` | 一次买齐两份零件，也可以分两次购买 |
| `investigation.target` | `{"goalId":102}` | 领取采购奖励 |
| `investigation.claim` | `{"investigationId":1}` | 领取本章奖励 |

目标完成后就能解锁后续任务。各项目标和整章分别领取，顺序不限。每日委托在 UTC+8 的 04:00 换日，上期未领的奖励过期。旧记录尚未刷新时领取会返回 `COMMISSION_EXPIRED`。重复领取返回 `REWARD_ALREADY_CLAIMED`。背包空间不足、物品超限或存档版本冲突都不会消费领取资格，换日前可重读存档再试。

## 长期调查「灯下的足迹」

1. 在启用了调查规则的存档中完成[航标试灯](stories.md)，用 `story.claim` 领取剧情 1 的奖励。目标 201 完成。服务端核对本次领奖时间并记录剧情编号，重复事件无法再次推进。
2. 目标 202 读取玩家在第 3 阶段的对话选择。选近岸路线需要再打赢晨雾练习场（遭遇 1），选外海路线需要打赢风车哨站（遭遇 2）。为完成剧情而打的那场战斗发生在解锁前，不计入复查次数。
3. 通关[雾钟塔](tower.md)第一层和[灯塔巡检](dungeons.md)副本 1，完成 203、204，顺序不限。
4. 用 `investigation.target` 分别领取各目标奖励，再用 `investigation.claim` 和 `{"investigationId":2}` 领取整章奖励。跨日保留进度和领取记录。

## 编写规则

- `investigation.chapters` 按章节编号索引。每章填写 `title`、`reset`（`daily` 或 `never`）、`goals` 和 `rewards`。章节编号、目标编号和图鉴编号各自唯一，目标编号跨章唯一，键均为无前导零的正整数。
- 每个目标有 `title`、正整数 `target`、物品表 `rewards`，以及事件 `signal` 和来源编号 `id`。来源沿用[剧情事件](stories.md#事件和历史条件)，包括 `story.claim`、`tower.clear` 和 `dungeon.clear`。一次性来源仅允许用于目标为 1 的长期调查。每日签到委托目标必须为 1。
- 可选 `requires` 是同章前置目标编号数组，要求全部完成。服务端拒绝不存在、重复或循环依赖的前置。一次操作开始时已解锁的各项目标可同时进展。重复命中同一目标时取本次最大数量，累计到目标值封顶。
- 可用 `branch` 替换固定的 `signal` 和 `id`。其中 `storyId`、`stageId` 必须指向存在的对话阶段，`choices` 为每个选项配置一对事件和编号。没有对应的已保存选择时目标等待。设计时应保证玩家路线会经过该对话，且一次性事件发生在目标解锁之后。启用规则前已结束的事件不补算。
- `state.investigation.chapters[id]` 保存定义快照 `definition`、周期 `period`、进度 `progress`、目标数 `target` 和各项 `goals`。达标与领奖分别写 `completedAt` 和 `claimedAt`。已开章节沿用原条件和奖励，日更章节换日后才采用新配置。移除章节会暂停其进度，已达标且未过期的奖励仍可领取。请保留旧任务引用的来源，避免重用历史编号。
- 每个存档最多保存 32 章和 128 项图鉴记录。每章 1 至 16 个目标，紧凑 JSON 上限 24 KiB，标题最多 128 个 Unicode 码点。

## 图鉴与二进制请求

`investigation.monsters` 将图鉴编号关联到 `encounterId`、从 1 开始的波次 `wave` 和位置 `slot`。同一敌方位置只能登记一次。另填 `sceneId` 和 `entityId` 指定地图上的调查地点。目录中的名称取自敌人配置，坐标取自场景实体。坐标表示调查地点，敌人存活状态由当前战斗判定。

| 请求 | 服务端行为 |
| --- | --- |
| `TakeInvestigationTargetRewardReq` | 用 `quest_id` 领取目标奖励，要求写入版本 |
| `TakeInvestigationRewardReq` | 用 `id` 领取整章奖励，要求写入版本 |
| `GetInvestigationMonsterReq` | 本地将 `city_id_list` 解释为场景编号，省略时列出所有调查地点。`is_for_mark=true` 时仅返回已访问场景。详情中的 `is_alive` 要求当前普通战斗的遭遇、波次、位置和名称相符，且生命值大于零 |
| `QueryCodexMonsterBeKilledNumReq` | 按 `codex_id_list` 查询已结算击败数。本地约定用所附描述中的第 6 号字段 `EPMPBOOADMH`（重复 uint32）按请求顺序返回计数 |

两个查询只读，列表最多 32 项，拒绝未知或重复编号。普通战斗获胜后，服务端核对结算时间、遭遇编号、冻结波次的敌人名称和累计胜场，在 `state.investigation.codex` 记一次击败。撤退、战败、重复事件以及规则替换后名称不符的敌人均不计数。图鉴仅统计启用后实际记录的战斗。
