# 烹饪和随身补给

将 [supplies.json](../examples/supplies.json) 中的 `supplies` 加入规则文件，重启后从 `GET /api/v1/catalog` 查看配方。下例还使用了[初始角色](onboarding.md)的材料。已有角色的玩家准备 4 件材料 101 即可直接开始。

## 从第一份潮麦饼到批量制作

新存档先选择测潮员（7）。读取 `GET /api/v1/player`，向 `POST /api/v1/actions` 逐行提交动作与参数。每次将最新 `ETag` 原样放入 `If-Match`。例如第一份饼的请求体为 `{"action":"supplies.cook","args":{"recipeId":1,"count":1}}`。

| 动作 | 参数 | 结果 |
| --- | --- | --- |
| `supplies.cook` | `{"recipeId":1,"count":1}` | 消耗 1 件材料 101，获得 1 份潮麦饼（106），熟练度升到 1 |
| `supplies.cook` | `{"recipeId":1,"count":1}` | 再获得 1 份，熟练度达到 2，解锁批量制作和灯塔汤配方 |
| `supplies.cook` | `{"recipeId":1,"count":2}` | 消耗 2 件材料 101，获得 4 份饼，背包共有 6 份 |
| `supplies.slots` | `{"itemIds":[106],"slot":1}` | 将饼放入快捷栏，选中第 1 格 |
| `supplies.use` | `{}` | 消耗当前栏 1 份饼，获得 1 件材料 103，进入 3 秒冷却 |
| `supplies.use` | `{"itemId":106}` | 冷却结束后可直接从背包消耗 1 份，快捷栏不变 |

再准备 101、102 各 1 件，提交 `supplies.cook` 和 `{"recipeId":2,"count":1}`，可得到灯塔汤（107）。使用后获得 1 件材料 108，冷却 6 秒。补给效果只涉及背包。

## 存档和限制

- 烹饪默认使用当前出战成员，可指定已拥有的 `avatarId`。熟练度按存档、配方分别保存在 `state.supplies.proficiency`。掌握前一次限做一份，掌握后的订单产量翻倍，熟练度封顶。更换角色不重置进度。
- `itemIds` 最多 4 个互不重复的补给编号，设置时须有库存。`slot` 从 1 开始，默认选第一格。用 `{"itemIds":[]}` 清空快捷栏。吃完最后一份仍保留快捷方式，补货后可继续使用。
- 背包、饭盒和快捷栏共用 `nextUseAt`（Unix 秒）、`day` 与 `uses`。示例每天最多使用 8 份，在 UTC+8 的 04:00 换日。换日不会提前结束已开始的冷却。切换栏位和修改配置也不能缩短已保存的冷却。
- 服务器拒绝时钟回退、未掌握前置配方、材料不足、背包溢出或超出限额的操作。失败时不会消耗材料、增加熟练度或占用次数。

## 编写规则

`dailyLimit` 为 1 至 10000。配方表 `recipes` 和补给表 `meals` 各有 1 至 128 项，用正整数编号作键。每项必填 `name`，最多 64 个 Unicode 码点。

- 配方填写材料表 `cost`、产出补给 `itemId`、掌握门槛 `mastery`（1 至 10000）和单次上限 `maxBatch`（1 至 100）。可用 `requiresRecipe` 要求掌握另一道菜。整条前置链都要满足，不能成环。每个存档最多保留 1024 个历史配方编号，请勿将旧编号用于新菜。
- 补给填写使用产物 `items` 和 `cooldownSeconds`（1 至 86400）。补给本身不能列入材料表、使用产物或 `economy.usable`。成本与产物均为非空物品表，沿用背包容量和堆叠限制。
- 未配置 `supplies` 时，目录返回空对象，相关操作返回 `SUPPLIES_DISABLED`。

## 本地二进制接口

遵循[存档版本规则](packets.md)。前三项只读，其余要求写入版本。以下为本地字段约定。

| 请求 | 对应行为 |
| --- | --- |
| `PlayerCookArgsReq` | 检查配方、前置和可选助手，`qte_range_ratio` 为 1 加掌握进度比例，最高 2 |
| `GetWidgetSlotReq` | 当前快捷物品、是否仍有库存及尚未结束的冷却时间 |
| `_GetWidgetQuickSlotListReq` | 全部快捷物品和当前栏号 |
| `PlayerCookReq` | 按 `recipe_id` 和 `cook_count` 制作，可提供 `assist_avatar`。可选 `qte_quality` 只校验预测值，掌握前为 1，掌握后为 2。额外产出见 `extral_item_list` |
| `_SetWidgetQuickSlotListReq` | 用 `_material_id_list` 和 `_current_slot_num` 替换快捷栏 |
| `SetWidgetSlotReq` | 只支持快速使用标签。装备时选择已有物品或替换当前格。卸下时要求匹配当前物品，移除后选择剩余第一格 |
| `SetUpLunchBoxWidgetReq` | `lunch_box_data.slot_material_map` 从 1 连续编号，替换快捷栏并选择第一格 |
| `QuickUseWidgetReq` | 消耗当前快捷物品，回显 `client_sequence`。拒绝强制跳过冷却和额外操作参数 |
| `WidgetDoBagReq` | 直接消耗 `material_id` 指定的一份补给 |
