# 世界进度与队伍

`io::xiaohua::domain::world` 负责玩家的传送点、任务、成就和队伍。规则来自服务端的 `world` 配置，进度按玩家保存在 `state.world`。没有配置时仍可发放角色 ID、编辑队伍。传送点、任务和成就只接受已配置的 ID。

[最小配置](../examples/world.json) 包含一个场景、两个传送点、两个任务和一个成就。可将其中的 `world` 与现有的 `economy` 并列放进同一个规则文件。示例的数字只用于演示。

## 用示例验证一次任务和传送

每行给出动作名和参数对象。玩家通过 `Players::execute` 请求操作，管理员通过 `Players::administer` 记录可信事件。请求参数中不接受权限标记、奖励表或传送坐标。

| 顺序 | 执行方 | 动作 | 参数 | 预期结果 |
| --- | --- | --- | --- | --- |
| 1 | 管理员 | `waypoint.unlock` | `{"sceneId":1,"pointId":1}` | 探索度 50%，背包获得 2 件物品 101 |
| 2 | 玩家 | `quest.accept` | `{"questId":1}` | 接取第一个任务，目标为 2 |
| 3 | 管理员 | `quest.progress` | `{"questId":1,"progress":2}` | 完成任务，开放后续条件 |
| 4 | 玩家 | `quest.claim` | `{"questId":1}` | 领取 1 件物品 101，再次领取会失败 |
| 5 | 管理员 | `waypoint.unlock` | `{"sceneId":1,"pointId":2}` | 探索度达到 100% |
| 6 | 玩家 | `waypoint.teleport` | `{"sceneId":1,"pointId":2}` | `world.location.position` 更新为 `[9,0,-3.5]` |
| 7 | 玩家 | `quest.accept` | `{"questId":2}` | 接取第二个任务 |
| 8 | 管理员 | `quest.progress` | `{"questId":2,"progress":1}` | 满足成就 1 的任务条件 |
| 9 | 管理员 | `achievement.progress` | `{"achievementId":1,"progress":1}` | 完成成就 |
| 10 | 玩家 | `achievement.claim` | `{"achievementId":1}` | 领取 1 件物品 102 |

## 规则和状态

- 所有 ID、目标、物品数量和提交的进度均为 1 至 2147483647 的整数。JSON 对象键使用无前导零的十进制字符串。奖励 `rewards` 为物品 ID 到数量的映射，可省略。启动时会检查配置字段和背包容量限制。
- `scenes` 最多有 128 个场景。每个场景的 `points` 包含 1 至 4096 个点，全服规则合计最多 16384 个。每点必填 `position`，按 X、Y、Z 排列，三个坐标均须为绝对值不超过一百万的有限数。可选的 `locked: true` 会禁止解锁和传送，已获奖励仍可领取。不同场景下相同编号的点相互独立。
- 每次新解锁一个点，服务端都会重算该场景的 `exploration`。其中 `unlocked` 只统计当前配置内已解锁的点，`total` 为当前配置的点数，`basisPoints` 为两者比值乘以 10000 后向下取整。修改配置后，已有快照会保留至该场景下次解锁。
- `quests` 和 `achievements` 各最多 8192 条。每条必填 `target`。同类前置条件写在 `requires` 数组中。成就和传送点还可用 `requiresQuests` 指定前置任务。每个数组最多 16 项，禁止重复、缺失引用和循环依赖。所有前置目标完成后即满足条件，无须先领取奖励。
- 任务需先接取，成就在首次记录进度时开始。开始时记录目标值。管理员提交 `progress` 的累计值，服务端取历史最大值并以目标值为上限。重复接取、重复提交进度或较早的进度事件都不会清空或叠加进度。这里的可信事件由管理员提供，模块不自行判定战斗或脚本目标。
- 完成任务或成就时保存奖励快照。首次解锁传送点会立即尝试发奖，背包不足时仍保留解锁记录和 `pendingRewards`。清理背包后，玩家可用 `waypoint.claim` 和同一组 `sceneId`、`pointId` 补领。成功发奖后删除快照并记录 `claimedAt`，重复领取返回 `REWARD_ALREADY_CLAIMED`。修改规则时请保留未领完的 ID，删除规则会暂停该 ID 的领取，也应避免把历史 ID 分配给新目标。

## 角色 ID 与队伍

| 执行方 | 动作 | 参数示例 | 行为 |
| --- | --- | --- | --- |
| 管理员 | `avatar.grant` | `{"avatarId":7}` | 将 ID 加入 `world.avatars`。首个 ID 自动进入一队并成为当前成员 |
| 玩家 | `team.set` | `{"teamId":2,"avatarIds":[7,8]}` | 创建或替换指定队伍，所有成员必须已拥有 |
| 玩家 | `team.rename` | `{"teamId":2,"name":"探索队"}` | 修改已有队伍名称，最多 16 个 Unicode 码点 |
| 玩家 | `team.select` | `{"teamId":2}` | 切换至已配置的队伍 |
| 玩家 | `team.switch` | `{"avatarId":8}` | 切换当前队伍中的成员 |

最多拥有 1024 个不同的角色 ID，重复发放同一 ID 不产生额外物品。队伍编号为 1 至 20，每队允许 1 至 4 个不同成员。编辑或切换队伍后，如果当前成员还在队内就保留该成员，否则切换至第一位。队伍和成员分别由 `activeTeamId` 和 `activeAvatarId` 标记，与个人资料中的头像字段分开保存。

## 私人地图标记

`map.add` 的参数示例为 `{"mark":{"sceneId":1,"layerId":2,"position":[3.75,0,-8.5],"name":"营地","type":3}}`。`map.remove` 也接收 `mark`。`map.move` 同时接收原标记 `from` 与新标记 `mark`，可改名、移动和更换图标。列表保存在本人的 `state.markers`。上限 150 个，达到上限时仍能修改已有标记。

坐标按单精度浮点数保存，绝对值不得超过一百万。场景、图层和向零取整后的 X、Z 决定同一位置。不同图层可以有相同坐标，移动到已占用的位置会保留原标记。名称最多 64 个 Unicode 码点。可选的 `type` 范围 0–6，`source` 范围 0–2，`questId` 和 `monsterId` 只用作标签。地图标记不能改变实际位置、解锁传送点或推进任务。
