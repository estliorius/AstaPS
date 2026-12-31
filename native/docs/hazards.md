# 水域救援与场景通行

[水域示例](../examples/hazards.json) 使用 [观测站场景](../examples/scenes.json)。需要测试传送点时再加载 [世界规则](../examples/world.json)。玩家只能操作当前账号的出战角色。时间取自服务器，跳转和复活均由服务器选择目标。

## 落水与复活

进入场景 1，从出生点用 `scene.move` 移动到 `[0,0,-3]`。以下请求均使用 `POST /api/v1/actions`，附登录令牌和最新的 `If-Match`。

```json
{"action":"scene.move","args":{"position":[0,0,-3]}}
```

此时 `state.hazards.active.phase` 为 `water`。在 `deadline` 前可用同一动作游到 `[0,0,-1]`，离开后恢复正常行动。若继续停留，示例的 8 秒窗口结束后按以下顺序救援。

| 动作 | 参数 | 结果 |
| --- | --- | --- |
| `hazards.drown` | `{}` | 核对场景、角色、实际位置和截止时间，确认倒地，阶段变为 `down` |
| `hazards.animation` | `{"avatarId":7}` | 确认当前角色已播放倒地动画，每次倒地只能确认一次 |
| `hazards.revive` | `{}` | 到达 `reviveAt` 且已确认动画，移动至安全点，清除活动状态 |

示例中 `reviveAt` 为入水截止时间加 3 秒。计时不依赖客户端在线，服务器在下一次有效动作时核验。执行 `scene.tick` 也可结算超时倒地。超过截止时间后直接步行会收到 `DROWN_REQUIRED`。入水或倒地时无法开战、换队、登车、入座或跳转到其他场景。复活记录保存在 `state.hazards.lastRevive`。

### 运营配置

- `water` 的每条规则指定场景、闭区间 `min` 和 `max`、可停留的 `seconds`、岸边 `revive` 坐标与等待的 `reviveSeconds`。所有坐标均为整数。平面水域可以让上下界的 Y 坐标相同。
- 水域内连续移动不会重置倒计时。从岸上直接跨过水域会收到 `WATER_CROSSING`，需先进入水域或绕行。场景出生点、座位和轨车线路不得落入水中。
- 水域任意角落必须能用一次合法移动到达安全点。启动时检查水域与安全点的包围盒，不允许穿过障碍或其他水域。复活调用场景移动逻辑，正常处理区域事件。规则更新后按当前位置重新确认水域，原位置已干燥时原地恢复。
- 修改配置后，若旧存档已在新水域中，可先结束已有战斗或离开已撤销的设施，再通过 `scene.tick` 或移动进入正常流程。

## 机关、闸门与传送点

`hazards.trigger` 的 `{"source":"intake","entityId":11}` 只能启动配置中名为 `intake` 的引水轮。等待 3 秒，走到 `[4,0,0]` 并用 `scene.interact` 打开 12 号浮箱。再走到 `[7,0,0]`，使用 `hazards.jump` 和 `{"pointId":61}` 乘升降梯前往场景 2。两个动作均调用已有场景交互，保留距离、视线、前置条件、一次性限制、冷却和脚本效果。跳转编号只映射到已配置的闸门。

启用场景规则后，成功发现传送点会在 `state.hazards.region` 中记录进入的点位。同场景内距离该点超过 2 个单位后，可执行 `hazards.exit`，参数为 `{"sceneId":1,"pointId":1}`。此操作只清除区域标记，保留永久解锁记录。

## 数据包

所有写入均需当前版本。三个同名响应编号为 0 的请求使用已定义的状态通知。

| 请求 | 响应与约束 |
| --- | --- |
| `SceneEntityDrownReq` | `entity_id` 必须为本人 UID，服务端确认倒地后返回 `LifeStateChangeNotify`，本服以 2 表示倒地 |
| `AvatarDieAnimationEndReq` | `die_guid` 必须为当前倒地角色编号的十进制字符串，拒绝指定复活位置或技能。返回同名响应 |
| `WorldPlayerReviveReq` | 空请求，返回 `ScenePlayerLocationNotify` 中的真实场景与坐标 |
| `PersonalSceneJumpReq` | 用 `point_id` 选择闸门，返回同名响应中的目标场景和坐标 |
| `ExecuteGroupTriggerReq` | 校验 `source_entity_id` 为本人 UID、`source_name` 与 `target_entity_id` 匹配。返回 `GadgetStateNotify`，状态编号从定义列表的 1 开始 |
| `ExitTransPointRegionNotify` | 校验当前场景、点位和距离，成功后回传已离开的区域 |
