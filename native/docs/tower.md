# 雾钟塔挑战

[雾钟塔](../examples/tower.json) 使用[战斗配置](../examples/combat.json)中的遭遇 1 和 2。可直接加载[完整规则](../examples/workshop.json)，或将两个示例中的 `tower` 和 `combat` 合并。每层要连胜两个关卡。每关开战前选择一次增益，角色满血入场，技能冷却归零。中途退出客户端不会结束挑战。

## 用一级角色通过第一层

新建存档可由管理员通过 `avatar.grant` 发放 `{"avatarId":7}`。以下操作使用未装备物品的一级角色。向 `GET /api/v1/player` 查询存档版本，再向 `POST /api/v1/actions` 依次提交表中操作。每次写入均带上最新版本。例如发放角色后版本为 1，第一条请求如下。

```json
{"version":1,"action":"tower.select","args":{"floorId":1,"avatarIds":[7]}}
```

| 玩家动作 | 参数 | 结果 |
| --- | --- | --- |
| `tower.select` | `{"floorId":1,"avatarIds":[7]}` | 选择第一层，锁定队伍属性 |
| `tower.enter` | `{}` | 进入校钟室第一关，可选增益 1、2 |
| `tower.buff` | `{"buffId":1}` | 选择「裂帆」，哨兵生命从 32 降至 24 |
| `tower.turn` | `{"skill":"flare"}` | 一回合击败哨兵，获得 3 星 |
| `tower.enter` | `{}` | 进入第二关，可选增益 2、3 |
| `tower.buff` | `{"buffId":3}` | 选择「轻型绞盘」，削减两波敌人的生命 |
| `tower.turn` | `{"skill":"basic"}` | 每回合提交一次，七回合后胜利，获得 2 星 |
| `tower.claim` | `{"floorId":1}` | 合计 5 星，领取 2 件物品 101 和 1 件物品 110 |

同一周期再次通关第一层只获得 2 件物品 101。进入第二层可用 `tower.select` 和 `{"floorId":2}` 复用上次队伍。再次选队会重新检查角色归属、装备和等级。

## 操作与存档

- `tower.select` 只接受玩家拥有的 1 至 4 名不同角色。队伍记录在 `state.tower.team`。当前楼层、关卡序号、阶段和战斗状态分别保存在 `active.floorId`、`active.levelIndex`、`active.phase` 和 `active.fight`。阶段依次为 `selected`、`choice`、`fighting`。下一关重新从 `selected` 开始。
- `tower.turn` 接受[战斗技能](combat.md#回合内的选择)以及可选的 `avatarId` 和 `target`。默认由首名存活队员出手。客户端不能填写伤害、剩余生命、结算星级或掉落。
- `tower.enter` 可传入 `{"restart":true}` 从本层第一关重来，丢弃本次未完成的关卡成绩。可选的 `entryId` 必须等于本层编号。使用 `tower.retreat` 和 `{}` 主动撤退，或用 `{"reconfigure":true}` 同时清除队伍选择。战败或撤退不会获得本次奖励。
- 每关有三个独立条件。条件 1 为获胜，条件 2 为在 `parTurns` 回合内获胜，条件 3 为胜利时全队剩余生命总和占最大生命总和的比例至少达到 `minHpPercent`。每项 1 星。整层胜利才登记成绩，解锁下一层并生成一次 `tower.clear` 事件，事件编号为楼层 ID。剧情与赛季任务可订阅。塔内胜利不产生普通遭遇的奖励或 `combat.win` 事件。
- `floors[id]` 记录通关次数、最高星级、最佳成绩对应的各关条件和总回合数。同星级保留回合较少的那次。不能合并多次通关的条件。每次通关获得 `repeatRewards`，每周期首次达到 `requiredStars` 时额外获得 `starRewards`。
- 奖励快照保存在 `pending[id]`。使用 `tower.claim` 一次领取该层全部奖励。背包不足会保留待领物品，清理后可以重试。领取前不能重新挑战该层，仍可挑战其他已解锁楼层。领取只使用服务端保存的清单，旧周期的奖励也可以补领。
- 断线后先读取当前存档。如果写入结果未知，重试同一操作时使用原版本号。重复发送一条普攻并附上新版本号会再次行动。

## 周期和配置上限

`startsAt` 与 `endsAt` 为 Unix 秒，取值范围为 0 至 4294967295，包含起点、不包含终点。每过 `cycleSeconds` 秒开启新周期，末期截止于 `endsAt`。示例以 Unix 纪元为锚点，每七天切换一次。周期长度为 3600 秒至 366 天。首次选队时保存本周期的关卡和规则快照。规则下架后允许在原周期内完成已开始的挑战，不能重新开局。新周期重新从第一层开始，过期的未完成挑战不再生效，不会自动发奖。更换时间配置时避免让新周期与上期重叠。

`floors` 最多 32 层，楼层编号从 1 连续递增，每层 1 至 8 关。每关引用 `encounterId`，`parTurns` 不能小于该关所有敌人的数量或超过战斗回合上限。`minHpPercent` 为 1 至 100。每关的 `buffIds` 含 1 至 8 个不同选项。全塔最多定义 64 项增益，`reduceHp` 降低敌人生命，`reduceAttack` 降低敌人攻击。削减百分比为 1 至 75，计算后的属性向上取整。塔、楼层和增益标题最多 64 个 Unicode 码点。含引用遭遇的配置快照最多 128 KiB。每层必填达标奖励，重复奖励可省略，合并奖励必须能放入空背包。

## 二进制接口

| 请求 | 作用 |
| --- | --- |
| `TowerAllDataReq` | 只读查询本周期、队伍、增益、关卡成绩和领奖状态。首次交互标记以本周期是否选过队为准 |
| `TowerTeamSelectReq` | `floor_id` 指定楼层。`tower_team_list` 只接受一支编号为 1 的队伍，`avatar_guid_list` 填写角色编号的十进制字符串 |
| `TowerEnterLevelReq` | 进入下一关，返回 `tower_buff_id_list`。可传 `enter_point_id` 核对楼层或用 `_is_restart_floor` 重来 |
| `TowerBuffSelectReq` | 选择 `tower_buff_id` 并开战。逐回合决策通过玩家动作 `tower.turn` 提交 |
| `TowerSurrenderReq` | 撤退，可使用 `is_reconfigure_party` 清除队伍 |
| `TowerGetFloorStarRewardReq` | 按 `floor_id` 领取待发物品，适用于首次达标和重复通关 |

除查询外，所有请求均需提供存档版本。二进制请求与 JSON 操作共享同一份挑战存档。
