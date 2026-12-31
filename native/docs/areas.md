# 区域与交互数据包

这些请求沿用[数据包接口](packets.md)的身份校验、编解码和版本检查。以下映射用于本项目的[场景规则](scenes.md)，一个脚本场景对应一个区域，区域 ID 等于场景 ID。实体 ID 同时作为该实体的机关编号或 NPC 对话编号。玩家本人的移动实体 ID 为已验证的 UID。

## 查询

查询读取同一份玩家快照，不结算定时任务。重复字段为空和标量为零时，Proto3 可能省略整项。

| 请求 | 参数示例 | 结果 |
| --- | --- | --- |
| `GetSceneAreaReq` | `{"scene_id":1}` | 返回场景编号，已到访时 `area_id_list` 含该区域。可选 `belong_uid` 只接受本人 |
| `GetMapAreaReq` | `{}` | 列出配置中的全部区域，`is_open` 表示本人是否到访过 |
| `GetAreaExplorePointReq` | `{"area_id_list":[2,1]}` | 按输入顺序返回各区累计探索点数 |
| `_GetMultiAreaExplorePercentReq` | `{"area_id_list":[2,1]}` | 返回所选区域总点数占总上限的整数百分比 `_area_explore_percent` |
| `GetSceneNpcPositionReq` | `{"scene_id":2,"npc_id_list":[21]}` | 返回已到访场景中所选 NPC 的配置位置。省略列表时返回该场景全部 NPC，指定时最多 32 个不同 ID |
| `GetRegionSearchReq` | `{}` | 通过 `RegionSearchNotify` 返回各场景中配置了 `regionId` 的区域，列出到访次数、当前是否在区域内及目标达成状态 |

探索列表接受 1 至 128 个不同区域 ID。每个区域首次到访计 1 点，每个实体首次交互另计 1 点。重复交谈、仅被脚本改变状态的实体均不再计分。综合百分比向下取整。例如示例场景 1 上限为 4 点，场景 2 为 3 点。只进入场景 1、启动引水轮并开箱后，按顺序查询 `[2,1]` 得到 `[0,3]`，合计为 42%。

## 写入

每次写入都需要当前玩家版本。数据包只能请求一次领域动作，失败时不提交版本、移动或奖励。表中移动示例假设当前 UID 为 42。

| 请求 | 参数示例 | 约束 |
| --- | --- | --- |
| `EnterWorldAreaReq` | `{"area_type":1,"area_id":1}` | 进入脚本场景。`area_type` 默认 1，禁止直接进入要求通过门到达的场景 |
| `SceneEntityMoveReq` | `{"entity_id":42,"motion_info":{"pos":{"x":4}}}` | 仅允许移动本人。`motion_info` 仅接收 `pos`，坐标为有限整数，省略轴为零。服务端检查最大步长、场景半径和整段路径上的[静态障碍](navigation.md) |
| `GadgetInteractReq` | `{"gadget_entity_id":11}` | 操作本场景的开关、门或宝箱。可选 `gadget_id` 必须与实体一致，`interact_count` 只能为 1。仅处理默认完成操作，不支持付费参数或开始阶段 |
| `NpcTalkReq` | `{"npc_entity_id":21}` | 仅操作当前场景的 NPC。可选 `entity_id` 必须是本人 UID，`talk_id` 必须匹配 NPC 编号。响应中的 `cur_talk_id` 为该 NPC 编号 |
| `UnlockTransPointReq` | `{"scene_id":1,"point_id":1}` | 调用 [`waypoint.discover`](world.md)，同时要求配置同号脚本场景与传送点，并在服务端确认玩家距传送点不超过 2 个单位 |
| `EnterTransPointRegionNotify` | `{"scene_id":1,"point_id":1}` | 与手动发现使用同一套位置、场景和任务检查，成功后返回 `ScenePointUnlockNotify` |
| `QuestTransmitReq` | `{"quest_id":1,"point_id":2}` | 仅允许当前脚本场景内、明确要求该任务且已解锁的传送点，仍须完成该点的全部前置任务。只更新 `world.location` |
| `SelectWorktopOptionReq` | `{"gadget_entity_id":22,"option_id":1}` | 在当前场景内选择开关选项，要求满足距离、标记和任务条件 |
| `_ExecuteGroupInterActionReq` | `{"group_id":1,"source_entity_id":42,"target_entity_id":13,"event_type":1}` | `group_id` 必须是当前场景，来源必须是本人。事件 1 请求实体交互，事件 2 另用 `param1` 选择选项。可选 `token` 仅原样回传，不能指定脚本名 |

移动请求的 `reliable_seq` 与 `scene_time` 只在响应中回传，不改变服务端时间和玩家版本判定。交互执行与 JSON 动作相同的距离、标记、状态、冷却或一次性检查。NPC 交互产生经过验证的场景信号，剧情分支仍由独立剧情动作处理。
