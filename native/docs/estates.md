# 三座庭院与观景室

[庭院示例](../examples/estates.json) 依赖[私人家园](housing.md)。房主可保存多套摆放，切换后只有当前庭院产生收益。进入家园时，旧存档的布局直接归入默认庭院。家园场景编号仍取自 `housing.sceneId`。

## 从漂木小院到观星台

先准备一张漂木凳 801。没有家具时，按家园教程用 1 份材料 42 制作并领取。向 `POST /api/v1/actions` 逐条提交下表动作，带上登录令牌和最新的 `If-Match`。

| 动作 | 参数 | 结果 |
| --- | --- | --- |
| `home.enter` | `{}` | 进入本人的庭院，保留原来的工位、家具和摆放 |
| `home.edit` | `{"enabled":true}` | 进入编辑，记录进入前的摆放 |
| `home.editReady` | `{}` | 准备好后允许修改布局 |
| `home.arrange` | `{"placements":[{"furnitureId":801,"x":3,"z":1,"rotation":0}]}` | 在空院摆放一张凳子。此操作会替换完整布局，已有布置时请先保留原有摆放 |
| `home.edit` | `{"enabled":false}` | 保存，历史最高舒适度至少达到 2 |
| `estates.transfer` | `{"target":"furniture","guid":1}` | 传送到当前摆放列表中第一件家具旁 |
| `estates.transfer` | `{"target":"door"}` | 来到屋门口 |
| `estates.jump` | `{"indoor":true}` | 进入观景室，查看对应庭院的 `note`，记下首次参观时间 |
| `estates.choose` | `{"moduleId":2}` | 满足舒适度和参观要求后解锁晒网台 |
| `estates.jump` | `{"indoor":false}` | 回到屋门口 |
| `estates.seen` | `{"moduleIds":[1,2]}` | 确认看过两个已解锁的方案 |
| `estates.change` | `{"moduleId":2}` | 保存小院，首次打开空置的晒网台 |

在晒网台将潮汐灯 802 和之前的漂木凳放在不同格子里，退出编辑。历史最高舒适度达到 7 后参观晒网台的观景室，即可选择庭院 3。退出房间再切换。回到庭院 1 时，漂木凳仍在原来的位置。

## 切换、复用与回滚

- `state.housing` 是唯一生效的家园记录。`state.estates.moduleId` 指向当前庭院，`layouts` 仅保存未启用方案的 `placements` 和 `savedAt`。可以在两套方案中记住同一张凳子。两个方案不会同时生效。
- 切换时先按原庭院的产量结算完整周期，保留已累计收益。未满的周期和普通编辑一样舍弃。恢复目标摆放时，用当前配置与实际持有数重新校验和计算。新周期从切换时刻开始。工单开始时间、库存、蓝图、已领奖记录和住客账本在各庭院间共享。
- 目标布局越界、含已移除家具或库存数量不足时整次切换回滚，原布局和产出时间均不变。运营方应保留家具定义和网格兼容性。旧庭院退役后可用 `home.enter` 返回室外，再切换到已解锁的其他庭院。
- 只在室外浏览模式切换。未到期的住客召唤会阻止切换和进入室内，先完成或取消事件。已完成待领取的事件不受影响。观景室只用于参观和查阅线索，回到室外后再编辑、召唤或对话。
- 进入编辑后未改动摆放时，可用 `estates.noChange` 和 `{"sceneId":301}` 退出。服务端核对本次编辑前的 `baseline`。缺少基线或摆放有变化时返回 `HOME_LAYOUT_CHANGED`，请按正常编辑流程保存。

## 位置与配置

`estates.init` 接受空参数，将房主送回本庭院安全点并刷新位置。`estates.transfer` 的 `target` 允许 `safe`、`door` 和 `furniture`。家具序号从 1 开始，只在当前摆放顺序下有效。传送只更改 `state.estates.location`，不改外部世界位置。位置包含场景编号、目标和三维坐标，家具旁还含 `guid`。进入外部场景或使用世界传送点会清除庭院位置。

安全点被家具占用时选择最近空格，距离相同先比较 Z 再比较 X。屋门和家具只允许目标格或相邻的四格，家具自身占用的格子不能落脚。没有合适空格返回 `HOME_POINT_BLOCKED`。满格的旧存档仍可编辑。进入观景室前须先传送至屋门，服务端再次核对门口落点。

`estates.modules` 最多 8 个庭院，每个定义 `name`、庭院安全点 `safe`、屋门 `door`、唯一室内场景编号 `roomSceneId`、室内落点 `roomSafe` 和参观文字 `note`。坐标采用 `[x,0,z]`，受家园网格限制。可用 `requiresComfort` 要求历史最高舒适度，用 `requiresVisit` 要求参观指定庭院的观景室。禁止循环依赖，默认庭院 `defaultModuleId` 必须无条件可用。每名玩家最多保留 32 个历史方案编号。编号请勿复用。

## 本地协议

所有请求写入当前房主的存档，需携带当前版本。此模块不接受目标玩家编号。

| 请求 | 本服行为 |
| --- | --- |
| `HomeChooseModuleReq`、`HomeChangeModuleReq` | 按 `module_id` 解锁，按 `target_module_id` 切换 |
| `HomeModuleSeenReq` | 一次确认 1 至 8 个不同的已解锁编号，保留首次时间 |
| `HomeSaveArrangementNoChangeReq` | 核对 `scene_id` 和原布局，再结束编辑 |
| `HomeSceneInitFinishReq` | 返回 `HomeMarkPointNotify`，含当前方案、安全点和实际摆放的家具序号 |
| `HomeTransferReq` | 只接受 `guid`、`is_transfer_to_safe_point`、`_is_transfer_to_main_house_point` 三者之一，返回 `ScenePlayerLocationNotify` |
| `HomeSceneJumpReq` | `is_enter_room_scene` 为真时进入观景室，为假或省略时返回庭院，返回 `ScenePlayerLocationNotify` |

观景室没有独立家具库存、工位或收益。没有启用房间自由坐标传送、客人操作或跨账号访问。
