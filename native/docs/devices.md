# 引航提灯、检修路障与夜航浮台

[设备示例](../examples/devices.json) 配合 [场景规则](../examples/scenes.json) 使用。每个账号管理自己的实例。设备只能部署在规则指定的位置，启用的路障同时影响场景移动和寻路。

## 从观测站出发

先进入场景 1，准备出战角色和至少 2 份材料 101。在出生点提交以下动作。使用 `POST /api/v1/actions`、登录令牌和当前的 `If-Match`，也可以先把同一请求发往 `POST /api/v1/actions/preview`。

```json
{
  "actions": [
    {"action":"devices.place","args":{"deviceId":601}},
    {"action":"devices.place","args":{"deviceId":603}},
    {"action":"scene.move","args":{"position":[0,0,3]}}
  ]
}
```

提灯部署后自动点亮，浮台初始停在近岸。读取 `data.state.devices.instances["603"].entityId`，将下例中的编号替换为本次实际编号。

```json
{"action":"devices.set","args":{"entityId":2000000002,"enabled":true}}
```

浮台经 `[-3,0,3]` 抵达 `[-6,0,3]`。每段都检查步长、地形和碰撞，并按正常移动处理区域事件。中途受阻时整段操作回滚。等待 3 秒后在对岸用同一编号和 `enabled:false` 原路返回。返程时即使灯已熄灭也可操作。

## 路障与拆除

在出生点使用 `scene.interact` 操作 11 号引水轮，取得场景标记 101。再用 `devices.place` 和 `{"deviceId":602}` 部署路障，按实例编号执行 `devices.set` 开启。中心 `[-4,0,0]`，从中心向三轴各延伸一格，边界也会阻挡。直接走向中心会收到 `SCENE_OBSTRUCTED`。寻路到 `[-6,0,0]` 时可查看绕行路线。

- 灯和路障均须在配置的 `range` 内操作，视线不能穿过障碍，玩家不能站在设备占用区内启用。关闭路障或熄灯使用 `enabled:false`。
- 每种设备同时只能有一件，单账号最多保留 16 件有效设备。部署时扣除材料。使用 `devices.remove` 和 `{"entityId":2000000002}` 可按实际编号拆除，不要求靠近，不退材料，也不会移动玩家。
- `expiresAt` 和 `readyAt` 都是服务器时间。到期或规则定义变更后旧实例停止生效，下次成功部署时清理失效记录。重新部署会分配新编号。过期不会使玩家自动回到浮台起点。
- 每个设备编号仅在首次启用时发出 `device.activate` 信号，`state.devices.activated` 保存首次时间。示例中 601 对应首次点灯，603 对应首次到达对岸。剧情可依次监听这两个编号，关闭、拆除或重建不会重置进度。

## 配置校验

每项规则包含 `kind`、`name`、`sceneId`、`position`、`range`、`cost`、`seconds` 和 `cooldownSeconds`。可用 `requiresFlag` 设置场景条件。部署和开启要求满足条件，关闭与拆除保留恢复通路。

| 类型 | 专用规则 |
| --- | --- |
| `lamp` | 部署后点亮，可作为浮台去程的电源 |
| `barrier` | `extents` 为三个半长，各 1 至 3 格。路障外预留一圈可绕行的格子，静态与动态障碍总数每场景最多 32 |
| `platform` | `route` 按行驶顺序列出 1 至 8 个站点，不含起点。可用 `requiresLamp` 指定同场景提灯 |

配置不能覆盖出生点、场景实体、传送点、轨车站线或水域救援区。浮台路径需满足场景步长与障碍限制。装置不接受客户端设置坐标、速度、路线、时长或奖励。

## 只读场景快照

`devices::visible` 只列出当前场景内仍然生效的实例。每条包含实例号 `id`、模板号 `deviceId`、名称、类型、实际位置、状态和此刻的可操作性。`state` 为 1 表示未启用，2 表示已启用。`available` 复用开关校验，受距离、视线、状态、冷却、门槛、浮台起点与灯具影响。读取快照不会清除过期记录、扣除材料或移动玩家。

## 本地协议

四种通知均要求当前存档版本，成功后返回同名通知。

| 通知 | 本服校验 |
| --- | --- |
| `EvtCreateGadgetNotify` | `owner_entity_id` 为本人 UID，`config_id` 指定设备。可选 `init_pos` 须匹配配置。服务端分配 `entity_id` |
| `EvtDestroyGadgetNotify` | 只拆除本人 `entity_id` 对应的实例 |
| `UpdateAbilityCreatedMovingPlatformNotify` | `entity_id` 为浮台实例，`OpType_OP_ACTIVATE` 发往对岸，`OpType_OP_DEACTIVATE` 返回近岸 |
| `ObstacleModifyNotify` | `scene_id` 须匹配当前场景。添加时 `obstacle_id` 为已部署的路障实例，`shape` 为 `ShapeType_OBSTACLE_SHAPE_BOX`，`center` 和 `extents` 必须完全匹配配置。移除列表仅关闭路障。重复编号或任一失败使整批作废 |
