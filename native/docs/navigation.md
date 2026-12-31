# 游戏时钟和路径查询

[时钟示例](../examples/navigation.json) 可单独运行。路径查询另需配置[脚本场景](scenes.md)，可以只启用其中一种功能。游戏时间按玩家单独保存，不改变服务器 Unix 时间，也不会加快宝箱定时、交互冷却、派遣、生产或商店刷新。

## 游戏时钟

`navigation` 是规则文件的顶层字段。当天的第 0 分钟表示 00:00，第 1439 分钟表示 23:59。

| 字段 | 取值与含义 |
| --- | --- |
| `startMinute` | 首次执行时钟动作时，从第 0 天的该分钟开始 |
| `secondsPerMinute` | 每个游戏分钟消耗 1 至 3600 个真实秒 |
| `maxAdvanceMinutes` | 每次手动推进最多 0 至 10080 分钟，0 禁止手动推进 |
| `allowPause` | 是否允许暂停。已暂停的玩家即使遇到规则变更也可恢复运行 |
| `sunrise`、`sunset` | 可选，默认分别为 360 和 1080。日出必须早于日落，白天包含日出时刻，不含日落时刻 |
| `lockedQuests` | 可选，最多 32 个不重复的 `world.quests` 编号。任意一个已接取且未完成时禁止手动推进或暂停，仍可同步或恢复运行 |

| 玩家动作 | 参数示例 | 行为 |
| --- | --- | --- |
| `clock.sync` | `{}` | 根据服务器时间结算至当前秒并保存 |
| `clock.pause` | `{"paused":true}` | 先结算再暂停。改为 `false` 时从暂停位置继续 |
| `clock.set` | `{"minute":480,"extraDays":1}` | 前进到下一次 08:00，再增加一天。`extraDays` 可省略，取值 0 至 7 |

目标分钟早于当前分钟时跨过午夜，相同分钟时仅增加明确指定的整天数。超过单次上限、暂停期间手动调时、时钟回退以及天数超出有符号 32 位范围都会使操作失败。

`state.navigation` 保存最近一次成功结算的 `day`、`minute`、`isDay`、`paused`、`updatedAt` 和 `remainderSeconds`。读取旧快照不会隐式写库，要看当前值可执行 `clock.sync`。离线时间按服务器秒差结算。暂停期间不累计时间，暂停前的余秒会保留，手动前进后余秒归零。

## 路径查询

查询从服务端 `state.scene.position` 出发，只能前往当前场景范围内的整数坐标。路径直接可达时只返回终点，原地查询返回空路径。较长路径先移动使半径缩小的坐标轴，再处理使半径增大的轴。这样每个中间位置都在场景球体内。单步长度不超过场景的 `maxStep`。最多返回 256 步，超出时返回 `PATH_TOO_LONG`。

此算法适用于本项目的无障碍球形活动区，不模拟地形、碰撞或最短路径。查询不会更改位置或触发区域。按顺序向 `scene.move` 提交各个坐标时，服务端仍会逐步检查移动并运行区域脚本。途中位置改变后应重新查询。

## 数据包

写入请求需要玩家版本。`ChangeGameTimeReq` 接收 `game_time` 和可选 `extra_days`，响应 `ChangeGameTimeRsp` 返回 `cur_game_time` 和 `extra_days`。`ClientSetGameTimeReq` 接收 `game_time`，可选 `client_game_time` 仅原样回传。两者均拒绝强制设置。Proto3 省略的 `game_time` 为 0，即午夜。`ClientLockGameTimeNotify` 的 `is_lock` 控制暂停，省略表示恢复。响应 `PlayerGameTimeNotify` 包含本人 UID 和服务器计算的分钟值。

只读查询 `QueryPathReq` 接收单个目的地组成的数组，`ToTheMoonQueryPathReq` 的 `destination_pos` 直接使用单个向量。可省略 `source_pos`，提供时必须与当前坐标一致。仅支持默认或普通查询模式。成功返回 `query_id`、`query_status` 和按移动顺序排列的 `corners`。例如从示例场景 1 的出生点发送以下 `QueryPathReq`。

```json
{
  "scene_id": 1,
  "query_id": 18,
  "source_pos": {"x": 0, "y": 0, "z": 0},
  "destination_pos": [{"x": 8, "y": 0, "z": 3}]
}
```

按示例步长 4，返回的三个目标依次是 `[0,0,3]`、`[4,0,3]` 和 `[8,0,3]`。向量中省略的轴按零处理。
