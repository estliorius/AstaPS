# 观测站手册

[图鉴示例](../examples/journal.json) 串起[教程](onboarding.md)、[场景](scenes.md)、[限时试炼](trials.md)和[航标试灯](stories.md)。完整规则可用 [workshop.json](../examples/workshop.json)。已有角色的存档可以直接参加。新账号先选初始角色。未配置 `journal` 时返回 `JOURNAL_DISABLED`，没有永久角色时返回 `EMPTY_ROSTER`。

## 找回雾中的回信

在新进度下，向 `POST /api/v1/actions` 逐条发送下表动作。每次带上登录令牌，用最近一次成功请求的 `ETag` 作为 `If-Match`。先读取 `GET /api/v1/player`，已经完成的步骤可跳过。

| 动作 | 参数 | 进展 |
| --- | --- | --- |
| `onboarding.tutorial` | `{"tutorialId":1}` | 读完《第一支队伍》 |
| `story.start` | `{"storyId":1}` | 开始《航标试灯》 |
| `scene.enter` | `{"sceneId":1}` | 进入潮汐观测站 |
| `scene.interact` | `{"entityId":11}` | 在出生点转动引水轮 |
| `journal.read` | `{"typeId":1,"codexId":401}` | 读《引水轮的刻度》，记下口令 |
| `onboarding.tutorial` | `{"tutorialId":2}` | 读完《观测站的补给》，出现试炼入口 1 的提示 |
| `trials.enter` | `{"trialId":301}` | 进入守桥练习 |
| `trials.turn` | `{"skill":"guard"}` | 防守一次 |
| `trials.turn` | `{"skill":"basic"}` | 连续提交两次普攻，获胜后入口提示消失 |
| `journal.read` | `{"typeId":2,"codexId":402}` | 读《桥头的口令》 |
| `story.choose` | `{"storyId":1,"stageId":3,"choiceId":1}` | 选择近岸夜渡船 |
| `combat.start` | `{"encounterId":1}` | 用自己的队伍进入晨雾练习场 |
| `combat.turn` | `{"skill":"basic"}` | 普攻到胜利，剧情出现结局 |
| `journal.read` | `{"typeId":3,"codexId":403}` | 读《雾中的回信》 |

最后一次领取两个教程的奖励。也可在读完 401 后先领第 1 份，读完 403 后单独领第 2 份。试炼、剧情奖励仍按各自规则领取。

```json
{"action":"journal.claim","args":{"tutorialIds":[1,2]}}
```

成功后得到 2 份材料 101、1 份 102 和 1 份 109。一次可提交 1 至 32 个不同编号。任一项重复、已领、缺少阅读记录或无法放入背包，整批都不发放。清理背包或核对收据后再重试。不要把奖励或数量写入请求。

## 查进度和调整提示

- `state.onboarding.tutorials` 保留原有教程阅读时间。图鉴另用 `state.journal.read` 按图鉴编号记首次阅读时间。重复阅读不覆盖首次时间。图鉴条目需要已读对应教程、具备游戏进度、读完前置条目。旧存档可用已经取得的进度。
- `state.journal.claims` 按教程编号记领取时间。只读教程不能直接领奖。服务端再次核对当前图鉴条件和整条前置链，按配置发放。收据跨日、重启和重新载入配置后都有效。
- `journal.set` 使用 `{"key":9001,"value":0}` 关闭试炼提示，改为 1 恢复。9002 控制网页是否隐藏已读条目。偏好保存在 `state.journal.options`，值为布尔型。只允许修改配置列明的显示选项，不能改等级、角色、场景权限或领取状态。

## 规则

`journal.entries` 配置 1 至 128 个条目。每个编号唯一，包含 `typeId`、`title`、`text`、`tutorialId` 和至少一项真实进度条件。可用 `requiresEntry` 串接条目，禁止循环。多个条件要求同时满足。

| 条件 | 服务端依据 |
| --- | --- |
| `sceneId`、`entityId`、`flagId` | 当前或曾到访该场景。实体要求同时指定场景，并核对实际互动的 `usedAt`，只召出剧情角色无效。标记须已触发 |
| `avatarId`、`questId` | 永久角色已入队伍名册、世界任务已完成 |
| `storyId`、`encounterId`、`trialId` | 剧情已有结局、普通战斗已有胜场、试炼已有胜场。三类进度分别核对 |

`journal.rewards` 以教程编号为键，指定同一教程下的 `entryId` 和 `items`。每个教程只发一次，避免复用旧编号。每个账号的图鉴阅读、领取和偏好各保留至多 1024 条。公开目录含文章正文和条件，网页可在解锁前只展示标题和要求。

`journal.options` 以自定义正整数为键，配置 `kind` 和布尔值 `default`。仅支持 `trialHints` 与 `hideRead`，每种最多一项。未设置提示开关时默认展示试炼线索。

## 本地协议

| 请求 | 用途 |
| --- | --- |
| `GetMapMarkTipsReq` | 只读。返回满足前置要求、仍未通过的试炼入口 `point_id_list`，按编号排序去重。检查开放时段、等级、前置试炼与每日次数。战斗、落水、坐下或乘车时隐藏 |
| `SetCodexPushtipsReadReq` | 写入。核对 `type_id`、`codex_id` 及所有条件，记录首次阅读时间 |
| `GetPushTipsRewardReq` | 写入。按 `push_tips_id_list` 批量领取，成功后返回已领取的教程编号 |
| `SetOpenStateReq` | 写入。只接受手册中的 `key` 及 0 或 1。`value` 省略时按 proto3 的零值关闭 |

沿用 `PushTipsReadFinishReq` 记录教程已读。地图提示类型只有试炼一种，枚举值为 0，编码时可省略。不会自动发现世界传送点。通用 `SetPlayerPropReq` 没有可路由的同名应答，未启用。
