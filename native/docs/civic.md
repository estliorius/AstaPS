# 区域捐建与声望

[区域示例](../examples/civic.json) 使用[场景](../examples/scenes.json)和[世界任务](../examples/world.json)。一个项目对应一个场景，城市编号与场景编号相同。完成建设可以获得声望，任务和探索也有各自的声望及物品奖励。所有进度按玩家保存。

## 修缮观测站

准备 5 件材料 101，进入场景 1。使用演示账号 7001 时背包已有材料。先读取 `GET /api/v1/player`，逐条向 `POST /api/v1/actions` 发送下表动作和参数，每次将最新的 `ETag` 原样填入 `If-Match`。首次分批缴纳的请求体为 `{"action":"civic.offer","args":{"cityId":1,"count":1}}`。

| 动作 | 参数 | 结果 |
| --- | --- | --- |
| `scene.enter` | `{"sceneId":1}` | 到达潮汐观测站，已在场景内则跳过 |
| `civic.offer` | `{"cityId":1,"count":1}` | 缴纳 1 件材料 101，第一阶段还差 1 件 |
| `civic.offer` | `{"cityId":1}` | 自动补齐本阶段。声望累计 10，达到 1 级 |
| `civic.claim` | `{"cityId":1,"kind":"stage","id":1}` | 领取第一阶段奖励，获得 1 件材料 102 |
| `civic.claim` | `{"cityId":1,"kind":"level","id":1}` | 领取声望 1 级奖励，获得 1 件材料 109 |
| `civic.offer` | `{"cityId":1}` | 消耗 3 件材料 101 完成第二阶段，声望累计 25 |
| `scene.interact` | `{"entityId":11}` | 操作引水轮。若已操作过则跳过，探索进度至少为 50% |
| `civic.claim` | `{"cityId":1,"kind":"explore","id":1}` | 获得 1 件材料 103 和 5 点声望，达到 2 级 |

第三阶段需要完成世界任务 1。任务完成后，使用 `civic.claim` 和 `{"cityId":1,"kind":"quest","id":1}` 领取该地区的任务奖励。这不会影响原任务的领奖状态。

## 如何判定进度

- 只允许在对应场景捐建。省略 `count` 时缴纳当前阶段全部剩余材料，指定数量不能超过差额。完工时立即计入声望，多余材料不会自动转入下一阶段。
- 访问过该场景后可异地领奖。探索百分比按到访 1 点、每个实际操作过的常驻实体各 1 点计算，除以场景常驻实体总数加 1，再乘 100 向下取整。临时剧情角色不计入分母。任务检查 `state.world.quests[id].completedAt`。客户请求不能提供完成度。
- `state.civic[城市编号]` 中的 `stage` 是已完成阶段数，`paid` 是当前阶段已缴数量，`exp` 是累计声望，`level` 是已达等级。`claimed[类别][编号]` 保存首次领取的 Unix 秒数。任务和探索在领取时计入声望。每项仅可领取一次，背包不足时保留原进度。
- 每个项目第一次成功捐建或领奖时保存 `definition`，包括材料、奖励和用于计算探索率的实体编号。配置变化后已有项目继续沿用快照。请保留被引用的场景、实体和任务，避免原有目标无法完成。

## 配置

`civic` 最多 32 个城市，每个城市需填写 `name`（最多 64 个 Unicode 码点）、材料编号 `itemId`、建设阶段 `stages` 和声望等级 `levels`。可选 `quests`、`explore`。四张表各至多 32 项，每项都有非空物品表 `rewards`。每个项目含实体编号的定义快照最多 16 KiB。

- `stages` 和 `levels` 分别从 1 连续编号。阶段的 `amount` 为本阶段所需材料，`exp` 为完工声望，可选 `requiresQuest` 指定前置世界任务。
- `quests` 以世界任务编号作键。`explore` 为每个档次指定 1 到 100 的整数 `percent`，同城门槛不得重复。两者均需填写声望 `exp`。
- `levels` 的 `threshold` 为累计声望门槛，须严格递增，不能超过全部来源的声望总和。等级奖励本身不增加声望。

## 本地二进制接口

以下[请求](packets.md)中的 `city_id`、`offering_id` 和 `area_id` 均使用城市编号。两个查询只读，其他请求均须提供存档版本。

| 请求 | 本地映射 |
| --- | --- |
| `PlayerOfferingReq` | 补齐下一阶段，返回已完成阶段和已领奖励列表 |
| `LevelupCityReq` | `scene_id` 必须与 `area_id` 相同，按 `item_num` 缴纳。`city_info.crystal_num` 为当前阶段已缴数量 |
| `TakeOfferingLevelRewardReq` | 按 `level` 领取建设阶段奖励 |
| `GetCityReputationInfoReq` | 查询声望、探索率及已领奖励。本地约定任务字段 `EOIKEGGKCNB` 为待领编号，`ALNNJOJMNCF` 为已领编号 |
| `GetCityReputationMapInfoReq` | 按声望等级、任务、探索分类。`EHJFGNGHIKB` 为有待领奖励的城市编号，`FPOEMNAPIOK` 为曾领奖的城市编号，一城可同时出现 |
| `TakeCityReputationLevelRewardReq` | 按 `level` 领取声望等级奖励 |
| `TakeCityReputationExploreRewardReq` | 领取 `explore_id_list` 指定的探索奖励 |
| `TakeCityReputationParentQuestReq` | 领取 `parent_quest_list` 指定的任务奖励 |

批量领取接受 1 至 32 个不同编号。只要其中一项未达标、已领取或放不进背包，整批回滚。成功时返回合并后的材料表，存档版本只增加一次。
