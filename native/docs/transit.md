# 巡堤轨车与栈桥换乘

[线路示例](../examples/transit.json) 依赖[设施](facilities.md)中的两辆轨车和[场景](scenes.md)中的潮汐观测站。玩家到站后召车，选定同一线路上的终点。服务端按顺序经停，执行沿途区域脚本，并记录首次到达的站点。

| 图层 | 车号 | 经停顺序 | 开放条件 |
| --- | --- | --- | --- |
| 91 巡堤主线 | 81 | 811 观测站 → 812 货场 → 813 升降梯 | 进入场景 1 |
| 92 栈桥支线 | 82 | 812 货场 → 814 栈桥 → 815 远堤 | 乘主线首次到达或途经 812 |

## 坐一次全程

准备已入队的角色。向 `POST /api/v1/actions` 分别提交以下动作，每次携带登录令牌和最新的 `If-Match`。已在场景 1 出生点时可跳过首行。

```jsonl
{"action":"scene.enter","args":{"sceneId":1}}
{"action":"transit.call","args":{"trackId":81,"stationId":811}}
{"action":"transit.ride","args":{"sourceId":811,"destId":813}}
{"action":"transit.layer","args":{"layerId":92}}
```

抵达升降梯时，轨车已在货场经停，支线图层开放。切换图层只改变交通标记。等到 `state.facilities.rideReadyAt` 后回到货场并换乘。

```jsonl
{"action":"transit.ride","args":{"sourceId":813,"destId":812}}
{"action":"transit.call","args":{"trackId":82,"stationId":812}}
```

换车不会缩短原有冷却时间。示例中每次乘车后等待 3 秒。再次到达可出发时间后提交以下请求。

```json
{"action":"transit.ride","args":{"sourceId":812,"destId":815}}
```

经栈桥到达远堤 `[4,0,8]`。此时仍在车上。使用 `state.facilities.vehicle.entityId` 调用 `facilities.leave` 下车或 `facilities.dismiss` 收车，例如 `{"entityId":1000002}`。换车会生成新实例，必须读取当前实际编号。若在别处停有车辆，请先收车。

## 存档与安全

- 站号是交通网络的全局编号，车内的 `stationId` 仍是设施线路内从 1 开始的序号。必须站在站点所在格。只有位置相同、站号相同的共用站允许直接换乘。召车会自动上车并选择该线路的图层。旧存档的设施轨车只要线路、位置与当前角色匹配，就可以继续乘坐。
- 服务端逐段使用设施的 `scene.move` 和现有障碍检查，沿途执行区域进入、离开、完成和计时事件。越界、被阻挡、角色不匹配或后续操作失败，整个事务回滚。战斗、落水和坐下时禁止乘车。下车、收车仍可使用原有设施接口。
- `state.transit.selected` 按场景保存图层，`arrived` 保存首次到站时间，`lastTrip` 保留最近一次完整行程。每个站号首次到达时发出一次 `transit.arrive`，包括经停站，不含出发站。剧情可使用 `{"signal":"transit.arrive","id":812,"target":1}` 作为目标条件。首次到站由 `transit.ride` 确认。单纯步行、召车、换乘、原有设施试车或切换图层不触发到站事件。受限线路在原有召车、上车和试车入口也检查解锁条件。
- 场景交通快照仅包含已解锁的图层和选中图层的线路、站点标记。切换图层不会解锁隐藏实体、开放传送点或修改角色坐标。

## 配置与协议

`tracks` 的键与 `facilities.vehicles` 编号一致。每条线路的 `stations` 和设施站点按下标一一对应，`curves` 为相邻站之间的唯一段号。坐标和冷却只在设施表维护。最多配置 32 条线路、32 个图层与 256 个站点。图层可指定同一场景的 `requiresArrival`。解锁条件必须能从已有开放线路逐步满足。

| 请求 | 服务端处理 |
| --- | --- |
| `SnezhnayaTrainCallReq` | `vine_man_run_platform.track_id` 选择车号。可选 `start_index` 为从 0 开始的线路下标，实际起点由服务器按位置确定。不接收速度、进度或时间 |
| `SnezhnayaTrainSetDestReq` | `source_id` 和 `dest_id` 使用全局站号。响应返回包括起终点的 `station_id_list` 和每段一组的 `curve_group_list`。输入如包含路径，只用于和服务器计算结果核对 |
| `_EnterMapLayerReq` | 通过 `_map_layer_id` 选择当前场景已开放的图层，返回 `EnterMapLayerRsp` |

三个请求都写入本人存档，必须携带当前版本。
