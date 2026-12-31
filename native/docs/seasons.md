# 赛季任务、每日里程与免费通行证

[灯港值勤簿](../examples/seasons.json) 是一组独立的赛季规则。将其中的 `seasons` 与 [workshop.json](../examples/workshop.json) 中的经济、战斗和副本配置放进同一份规则文件。每个档位提供两套免费奖励，玩家可在领取前切换方案。任务、积分和奖励都由服务端校验。

## 领取第一档奖励

玩家从 `GET /api/v1/player` 读取当前版本，再依次向 `POST /api/v1/actions` 发送操作。每次写入都使用最新版本。下表假设玩家今天尚未签到，也还没购买商品 11。

| 动作 | 参数 | 结果 |
| --- | --- | --- |
| `season.view` | `{"seasonId":1}` | 记录首次查看时间，可省略 |
| `daily.claim` | `{}` | 签到，获得 6 件物品 101，任务 1 达标 |
| `season.task` | `{"seasonId":1,"taskId":1}` | 领取 10 分，解锁第一档 |
| `shop.buy` | `{"id":11,"count":2}` | 购买 2 份，任务 2 达标 |
| `season.task` | `{"seasonId":1,"taskId":2}` | 每日里程分和赛季积分均达到 20 |
| `season.milestones` | `{"seasonId":1}` | 一次领取当天已达标的 10 分和 20 分里程奖励 |
| `season.plan` | `{"seasonId":1,"planId":2}` | 将未领取档位切换至方案 2 |
| `season.tier` | `{"seasonId":1,"tierId":1,"planId":2}` | 领取第一档的 1 件物品 102 |

`season.tier` 可省略 `planId`。填写后，服务端会检查它是否与当前方案一致。已领档位保留当时的方案和时间。切换方案不会恢复领取次数。背包不足时整次领取回滚，腾出空间后可以重试。网络超时后先读取存档核对结果，重试同一笔操作时沿用原版本。

## 配置和结算

- `seasons` 按赛季 ID 索引。每季必填 `title`、`startsAt`、`endsAt`、`weeklyCap`、`scoreLimit`、`tasks` 和 `tiers`。可选 `claimUntil` 和 `milestones`。时间为 0 至 4294967295 的 Unix 秒。起始秒计入，结束秒不计入，各赛季连同补领期不能重叠。ID 为 1 至 2147483647 的整数，对象键使用无前导零的十进制字符串。
- `tasks` 每条指定 `signal`、`id`、`target`、`points` 和 `reset`，可加标题 `title`。沿用[剧情的事件与来源编号](stories.md#事件和历史条件)。成功操作自动累积进度，上限为目标值。每个周期达标后只可领一次分，不回补赛季开始前的操作。
- `reset` 取 `daily`、`weekly` 或 `never`。按 UTC+8 的每日 04:00 或周一 04:00 切换周期，未领任务分不会跨期保留。`never` 只在换季时重置。一次性交互、场景标记和任务或成就领奖只适用于目标为 1 的 `never` 任务。签到任务的每日目标只能是 1，每周目标不能超过 7。
- 领取任务分时，计入赛季的分值取任务分、当周剩余额度、赛季剩余额度三者的最小值。例如每周最多 60 分，本周已有 40 分，领取 25 分任务只增加 20 分。超额部分不结转。每日任务的完整分值仍计入当天里程分。
- `milestones` 按每日里程分设置不同门槛 `points`，每项用 `rewards` 指定物品表。每天可分别领取一次，换日清空。周任务和整个赛季只可完成一次的任务不计入每日里程。
- `tiers` 按档位 ID 递增设置 `points`，不能超过 `scoreLimit`。每档的 `plans` 是方案 ID 到物品表的映射。每档提供相同的一组方案 ID，默认方案 1 必须存在。允许 1 至 8 个方案。没有付费解锁或充值入口。
- 最多配置 64 个赛季，每季 1 至 128 项任务、1 至 64 个档位、最多 16 个每日里程门槛。每季紧凑 JSON 上限为 48 KiB，标题最多 128 个 Unicode 码点。

## 跨期、补领与配置变更

`endsAt` 起停止新增进度。若配置了更晚的 `claimUntil`，玩家可在该时刻前继续领取已达标任务分、档位和每日里程奖励，日周周期固定在最后一个可积累进度的时刻。默认没有补领期。

`state.seasons[id]` 保存首次参与时的 `definition` 快照、当前方案 `planId`、累计积分 `score`、日周分数和周期、任务进度及已领取的档位。日周数据在事件和操作时更新，查询活动信息时按服务器当前时刻计算，不写入存档。重新加载配置不会改动已参与玩家的任务目标、积分上限或奖励。下架赛季会暂停参与和领取。不要复用历史 ID，更改时间窗口也应使用新 ID。每个存档保留最近 64 条赛季记录。

## 二进制请求

| 请求 | 行为 |
| --- | --- |
| `GetActivityInfoReq` | 只读。可用 `activity_id_list` 过滤赛季。返回起止时间、积分、任务进度和已领取档位 |
| `SetBattlePassViewedReq` | `schedule_id` 对应赛季 ID，记录首次查看时间 |
| `ActivityTakeWatcherRewardReq` | `activity_id` 和 `watcher_id` 指定赛季与任务，领取该任务分 |
| `TakeBattlePassMissionPointReq` | 按 `mission_id_list` 批量领取当前赛季的任务分。与上一入口共用领取记录 |
| `_BattlePassSetRewardPlanReq` | `_battle_pass_plan` 选择方案，`_is_no_remind` 保存免提醒偏好，返回受影响的未领取档位 |
| `TakeBattlePassRewardReq` | `take_option_list` 每项用 `tag.level` 指定档位，若给出 `tag.reward_id` 必须与档位相同。仅接受免费档位。可用 `_battle_pass_plan` 核对方案 |
| `_TakeDailyTaskScoreRewardReq` | 默认领取当前已达标的每日里程奖励。若 `_is_claim_daily_attendance` 为真，执行当天的签到操作，与 `daily.claim` 共用领取次数 |

写入请求须携带存档版本。单次最多批量处理 32 个不同任务或档位。任意一项失败，整批操作都不提交。
