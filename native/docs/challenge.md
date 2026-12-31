# 风前接力：单人多轮连战

将 [challenge.json](../examples/challenge.json) 与 [combat.json](../examples/combat.json) 中的两个顶层规则放在一起。每轮派出一支队伍，角色只能参加其中一轮。示例难度 1 有两轮，难度 2 有三轮。演示账号 7001 已有角色 7、8、9，可以直接组队。

## 打完一次灯塔轮值

读取 `GET /api/v1/player`，向 `POST /api/v1/actions` 逐次发送动作与参数。每次将最新的 `ETag` 原样放入 `If-Match`。遇到版本冲突先重新读取进度，避免重复出招。

| 动作 | 参数 | 服务端行为 |
| --- | --- | --- |
| `challenge.team` | `{"difficulty":1,"teams":[[7],[8,9]]}` | 保存编队草稿。每轮 1 至 4 名己方角色，轮内和跨轮都不能重复 |
| `challenge.enter` | `{"difficulty":1}` | 使用同一期同难度的草稿进入挑战。也可在此直接提交 `teams` 跳过上一步 |
| `challenge.round` | `{"roundId":2,"avatarIds":[8]}` | 可选。第一轮开战前调整指定队伍，重新校验全部队员并更新草稿 |
| `challenge.start` | `{}` | 开始第一轮 |
| `challenge.turn` | `{"skill":"basic"}` | 逐次提交，胜利后自动进入第二轮准备阶段 |
| `challenge.start` | `{}` | 开始第二轮 |
| `challenge.turn` | `{"skill":"basic"}` | 逐次提交。最后一轮胜利时自动记录成绩和待领取的首通奖励 |
| `challenge.claim` | `{}` | 领取 2 件材料 110。背包已满时保留领取资格 |

以未装备的一级角色为例，第一轮普通攻击 2 次，第二轮 9 次。装备和角色成长会影响实际回合数。观察 `state.challenge.active.phase` 决定下一步。处于 `ready` 时先开战，`fighting` 时可按[战斗规则](combat.md)使用技能并指定可选的 `avatarId`、`target`。处于 `defeat` 时可以重试或终止。

## 重试、结算与存档

- 战斗中或战败后，`challenge.retry` 接受 `{}`，恢复本轮初始队伍并立即重开。已通过的轮次保留。整次挑战共用 `maxRetries`，之前花费的回合仍计入成绩。耗尽次数后仍可通过 `challenge.terminate` 和 `{}` 退出。
- 进入时检查各轮等级门槛，并保存遭遇、角色属性、重试上限与首通奖励。开战前改队会同步刷新所有队员属性。第一轮开始后锁定编队。即使后续替换规则或移除挑战，原有进度仍可继续或终止。
- `state.challenge.active` 保存当前轮次 `roundId`、战况 `fight`、已通过轮次 `results` 和累计回合数 `turns`。进行中不能同时进入普通战斗、塔层或野外战。结束后清除 `active`，在 `last` 记录 `win` 或 `terminated`。
- 每个期号和难度的首次通关各有一次奖励，保存在 `pending`，领取后才能进入下一场。重复通关只更新 `records[期号][难度]` 的次数和最少总回合记录。各轮不发普通遭遇掉落，不计普通战斗胜场。换回已用期号不会重发首通奖励。

## 规则和本地协议

`challenge` 需要正整数 `scheduleId`、标题 `title` 和按正整数编号索引的 `difficulties`。每个难度有标题、2 至 8 个按序排列的 `rounds`、0 至 10 次 `maxRetries` 和非空物品表 `firstRewards`。各轮的 `encounterId` 引用战斗规则。标题最多 64 个 Unicode 码点，每个难度的遭遇快照不超过 64 KiB。每个存档最多保留 16 个期号，每期最多 8 个难度。

以下[本地协议](packets.md)请求均带 `LeyLineChallenge` 前缀，返回同名 `Rsp`。仅前两项只读，具体出招通过 `challenge.turn` 提交。没有客户端上报胜利或任意写入成绩的接口。

| 请求后缀 | 行为 |
| --- | --- |
| `GetDataReq` | 读取当前期号和各期最佳通关队伍。本地用 `cost_time` 表示本轮累计回合数，含重试消耗 |
| `GetAvatarListReq` | 读取已拥有且尚未在本次挑战通过轮次的角色 |
| `SetTeamReq` | 按 `difficulty`、`team_list[].avatar_list[].avatar_id` 保存草稿，不接受试用角色 |
| `EnterReq` | 按 `difficulty` 进入，可附完整编队。若附 `avatar_id_list`，必须与第一轮编队一致 |
| `SetRoundTeamReq` | 用 `round_id` 和 `team` 或 `avatar_id_list` 改队。第一轮开始后只允许在下一轮准备阶段确认原队 |
| `StartReq` | 开始当前轮，可附完整编队或当前轮名单供核对 |
| `RetryReq` | 重开本轮，可附当前轮名单供核对 |
| `TerminateReq` | 空请求，终止当前挑战 |
| `TakeRewardReq` | 空请求，按已保存的首通奖励发放材料并返回 `item_list`。拒绝额外消耗参数 |
