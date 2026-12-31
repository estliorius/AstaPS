# 场景设施、采集与轨车

[设施示例](../examples/facilities.json) 使用 [场景](../examples/scenes.json) 的坐标和 [家园](../examples/housing.json) 的材料。工作坊示例已合并这些规则。座椅、树木冷却和轨车均归当前账号所有，不同玩家互不占用。所有动作都可用 `POST /api/v1/actions/preview` 试运行，提交时使用 `POST /api/v1/actions`、登录令牌和当前的 `If-Match`。

## 在观测站试用

进入场景 1（`scene.enter`，参数 `{"sceneId":1}`）。有出战角色时，可在出生点按顺序操作。

| 动作 | 参数 | 结果 |
| --- | --- | --- |
| `facilities.reserve` | `{"chairId":61}` | 为当前出战角色预留长凳 15 秒 |
| `facilities.sit` | `{"chairId":61}` | 移动到长凳，面向 90°，入座后不再倒计时 |
| `facilities.stand` | `{"chairId":61}` | 起立或取消预约 |
| `facilities.harvest` | `{"treeId":71}` | 取得材料 42 两份，30 秒后可再采集 |
| `facilities.create` | `{"vehicleId":81,"stationId":1}` | 在脚下站点召唤巡堤轨车 |

从响应 `data.state.facilities.vehicle.entityId` 读取本次轨车实例编号。假设为 1000001，将下列请求发到预览接口。核对 `data.state.scene.position` 为 `[7,0,0]`，并查看 `scene.regions["71"]` 的访问进度。

```json
{"actions":[
  {"action":"facilities.board","args":{"entityId":1000001}},
  {"action":"facilities.ride","args":{"entityId":1000001,"stationId":3}}
]}
```

确认提交后，轨车经过货场到达升降梯，乘客仍在车内。等待 3 秒可指定第 1 站返程。用 `facilities.leave` 离车，用 `facilities.dismiss` 收回，参数均为 `{"entityId":1000001}`。异地也可收回。收回不重置行驶冷却，重新召唤会产生新编号。

步行、切换队伍会取消未入座的预约。已坐下或乘车时需先起立或离车，才可步行、交互或开始战斗。切换场景、通过闸门、传送或进入家园会清空座椅和轨车，保留采集与行驶冷却。管理员移除旧定义后，仍可起立、离车和收回。

## 采集与家园兑换

在 `home.enter` 后的查看模式下执行以下动作。示例消耗 4 份材料 101，获得 2 份榆木 42，可用于制作家具 801 和 802。每账号每日最多兑换 5 份榆木，按 UTC+8 的 04:00 刷新。直接采集不占兑换额度。

```json
{"action":"facilities.exchange","args":{"itemId":42,"count":2}}
```

服务端按配置核对距离、障碍、掉落、冷却、库存和每日额度。背包已满或材料不足时，成本、产出、冷却和额度均保持原值。`state.facilities.trees` 按树编号记录 `readyAt`，`wood` 按物品编号记录 `period` 和 `used`。

## 自定义与协议

- `chairs` 与 `trees` 以场景坐标和交互半径定义。座椅范围不能超过单步上限。每条 `vehicles` 线路按 `stations` 排列 2 至 16 个不同站点，编号从 1 开始。相邻站点必须在单步限制内且连线无障碍。乘车逐站调用场景移动逻辑，途中触发的区域事件与整段位移一起提交或回滚。
- `EvtAvatarLockChairReq` 预约，`EvtAvatarSitDownNotify` 入座，`EvtAvatarStandUpNotify` 起立。实体编号沿用当前账号 UID，座椅编号通过十进制字符串传输。提交坐标和朝向时必须与服务器一致。
- `HitTreeNotify` 的 `tree_type` 对应树编号，`tree_pos` 和可选的 `drop_pos` 必须等于树坐标。`GetHomeExchangeWoodInfoReq` 查询限额和下次刷新时间。本服约定 `MHGBBALLLOG` 表示木材编号，`FJEFLFODENL` 表示当日已兑换量。本地协议未提供兑换请求，扣费兑换通过 JSON 动作执行。
- `CreateVehicleReq` 的 `vehicle_id` 指定线路，`scene_point_id` 指定当前站号。`VehicleInteractReq` 支持单人上下车，座位编号为 1，下车可指定 `_is_need_destroy` 同时收回。目的站通过 `facilities.ride` 指定。写请求均需当前存档版本。
