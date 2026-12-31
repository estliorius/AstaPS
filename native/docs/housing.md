# 私人家园

[家园示例](../examples/housing.json) 在顶层 `housing` 中定义一座 12 × 12 方格的私人庭院。每名玩家独立保存制作队列、家具、布局、模板与收益。只有本人能管理家园，模板仅在本人的存档内使用。也可主动开放[好友来访](visits.md)。

## 从制作到领取收益

示例需要背包里至少有 1 件材料 42。可与[经济规则示例](../examples/economy.json) 合并，先通过 `daily.claim` 领取材料。

| 动作 | 参数 | 效果 |
| --- | --- | --- |
| `home.enter` | `{}` | 首次创建家园，再次进入保留上次状态并结算已满的产出周期 |
| `home.make` | `{"furnitureId":801}` | 消耗 1 件材料，在首个空闲工位制作漂木凳 |
| `home.take` | `{"slotId":1,"furnitureId":801}` | 至少过 5 个服务器秒后领取，加入家园家具库存 |
| `home.edit` | `{"enabled":true}` | 开始加载编辑状态，暂停产出 |
| `home.editReady` | `{}` | 完成加载，允许编辑 |
| `home.arrange` | `{"placements":[{"furnitureId":801,"x":1,"z":2,"rotation":90}]}` | 用完整布局替换当前摆放，漂木凳提供 2 点舒适度 |
| `home.blueprint.save` | `{"slotId":1}` | 在空槽位保存当前布局 |
| `home.edit` | `{"enabled":false}` | 结束编辑，记录历史最高舒适度，重新开始产出周期 |
| `home.reward` | `{"level":1}` | 达到门槛后领取一次等级奖励 |
| `home.collect` | `{}` | 退出编辑满 30 秒后可领取 1 枚物品 810，离线时也可累计 |

制作完成前可使用 `home.cancel`，参数与 `home.take` 相同，成功取消会全额退还开工时消耗的材料。完成后只能领取。可选的 `avatarId` 必须为已拥有的角色，且不能同时出现在两个家园工位上。材料与工时在开工时保存，后续修改配方不会影响这笔订单。产出的家具保存在 `state.housing.furniture`，按类型记录总持有件数，摆放不会重复扣除。

## 布局和收益

编辑模式按 `view`、`opening`、`edit` 顺序切换，关闭时回到 `view`。每件家具占一格，X、Z 为从 0 到 `gridSize - 1` 的整数，旋转角度为 0、90、180 或 270。每次至多提交 128 件，空数组清空摆放。重叠、越界、超出持有数量均会拒绝整个布局。

可用 `home.blueprint.apply` 或 `home.blueprint.delete` 恢复或删除模板，参数均为 `{"slotId":1}`。每名玩家有 8 个槽位。保存前须先删除同槽位的旧模板。恢复时要求处于编辑模式，重新检查当前的家具定义、持有数量和方格边界。保存模板不增加持有量。

每个完整周期产出所有摆放家具的 `coins` 之和，达到 `coinLimit` 后停止累计。开始编辑先结算完整周期，未满周期的零头舍弃。编辑期间不能领取，退出时以新布局重启周期。领取仅用服务器时间，游戏时钟暂停或调快不影响收益。背包已满或触及堆叠上限时，取消、领奖和领取收益都会整笔回滚。

`state.housing` 保存工位 `jobs`、布局 `placements`、模板 `blueprints`、当前和历史最高舒适度 `comfort` 与 `bestComfort`、已领取等级 `claimed`、每周期产量 `income`、已存收益 `coins`、当前周期起点 `intervalStartedAt` 和最近结算时间 `lastAt`。读取存档显示上次结算值。修改规则后，已提交布局的产量和舒适度会保留到下次提交布局。应保留历史家具与货币 ID 的含义。

## 规则边界

| 字段 | 要求 |
| --- | --- |
| `sceneId`、`coinItemId` | 正整数，分别标识私家庭院与收益物品 |
| `gridSize`、`workstations` | 方格边长 1 至 128，工位数 1 至 8，工位从 1 编号 |
| `intervalSeconds`、`coinLimit` | 周期 1 至 86400 秒，储存上限为正且不得超过经济系统堆叠上限 |
| `furniture` | 1 至 128 种，名称不超过 64 字符，`seconds` 为 1 至 604800，`cost` 为非空材料清单，`comfort` 为 1 至 10000，`coins` 为 0 至 10000，每种最多拥有 9999 件 |
| `levels` | 最多 32 级，从 1 连续编号，`comfort` 门槛严格递增，`rewards` 为非空物品清单 |

## 数据包

写入需要玩家版本，查询只读同一份玩家快照。所有响应从服务端状态生成。

| 请求 | 对应操作 |
| --- | --- |
| `TryEnterHomeReq` | 进入本人家园。指定好友的 `target_uid` 会发起独立的[参观请求](visits.md) |
| `FurnitureMakeReq` | 查询工位、当前制作订单和累计持有数量 |
| `FurnitureMakeStartReq`、`FurnitureMakeCancelReq`、`TakeFurnitureMakeReq` | 以 `make_id` 表示家具编号，开工可指定 `avatar_id`，取消与领取还需工位 `index`。不支持立即完成 |
| `HomeChangeEditModeReq`、`HomeEnterEditModeFinishReq` | 通过 `is_enter_edit_mode` 开始或结束编辑，后者确认编辑已准备就绪 |
| `HomeGetArrangementInfoReq`、`GetFurnitureCurModuleArrangeCountReq` | 查询本庭院完整布局或各类家具的摆放数量，后者返回 `FurnitureCurModuleArrangeCountNotify` |
| `HomeUpdateArrangementInfoReq` | 提交 `scene_arrangement_info`。仅支持编号 1 的单个区块，`deploy_furniture_list` 使用 `furniture_id`、`spawn_pos.x/z`、`spawn_rot.y`。服务端重新计算舒适度，`guid` 仅为本次列表序号 |
| `HomeGetBlueprintSlotInfoReq`、`HomePreviewBlueprintReq` | 查询已保存槽位，按 `slot_id` 预览布局 |
| `HomeCreateBlueprintReq`、`HomeDeleteBlueprintReq` | 按 `slot_id` 保存或删除。创建时如携带布局，必须与当前布局一致。不接受分享码 |
| `HomeResourceTakeHomeCoinReq`、`GetHomeLevelUpRewardReq` | 领取已累计的收益，或按 `level` 领取已达成的等级奖励 |
