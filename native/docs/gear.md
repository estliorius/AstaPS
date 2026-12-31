# 武器与饰品扩展

[示例配置](../examples/gear.json) 同时包含 `equipment` 与可选的 `gear`。原有装备实例仍由 `state.equipment.items` 保存。扩展将升阶、精炼与收藏状态保存在 `state.gear.items`，与装备共用实例编号。实例编号只属于当前玩家。没有 `gear` 配置时可继续按原流程发放、装备、强化和分解。

## 规则与动作

`gear.types` 中每个键都要引用已配置的 `equipment.types`。未列入 `gear.types` 的装备不能参加扩展动作。武器的 `kind` 为 `weapon`，饰品为 `artifact`。饰品还需声明正整数套装编号 `setId` 和 1 至 16 个不重复的筛选属性编号 `properties`。

- `promotions` 可选，最多 16 段。每段指定最低强化等级 `level` 与背包材料 `cost`。最低等级必须递增，且可通过装备原有的 `costs` 达到。
- `refinements` 仅用于武器，最多 16 段。每段指定 1 至 8 件副本 `copies` 以及材料 `cost`。副本必须与目标同类型、同槽位，不能重复、包含目标、被锁定、正在穿戴、已收藏或曾经强化、升阶或精炼。
- 强化等级、升阶等级和精炼等级分别保存。升阶与精炼各从 0 开始，成功一次增加 1。它们不修改原有强化费用。已穿戴装备每升一阶为角色增加 4 点生命上限、1 点攻击和 1 点防御，每精炼一级增加 2 点攻击。两类等级分别按角色合计，最多各计 16 级，详见[战斗属性和快照](combat.md)。

下表示例假定管理员依次使用 `equipment.grant` 发放了类型 501、501、601、602，得到实例 1 至 4，且背包有足够的材料 101。

| 玩家动作 | 参数 | 效果 |
| --- | --- | --- |
| `equipment.enhance` | `{"id":1}` | 用原有强化规则将武器升至 2 级 |
| `gear.promote` | `{"id":1,"kind":"weapon"}` | 消耗规则指定的材料，武器升阶至 1 |
| `gear.refine` | `{"id":1,"copies":[2]}` | 消耗实例 2 和材料，实例 1 精炼至 1 |
| `gear.upgrade` | `{"id":3,"items":{"101":2}}` | 报价与下一级费用完全一致时强化饰品 |
| `gear.promote` | `{"id":3,"kind":"artifact","materialId":101}` | 饰品升阶。可选的 `materialId` 仅用于确认只有一种材料的配方 |
| `gear.favorite` | `{"id":4,"favorite":true}` | 收藏饰品，阻止分解。改为 `false` 取消收藏 |
| `gear.salvage` | `{"ids":[3,4]}` | 取消收藏后可批量分解。奖励来自各自的 `equipment.types.*.salvage` |

分解一次接受 1 至 32 个不同的饰品实例。可用 `itemId` 额外要求它们全部属于同一指定类型。锁定、穿戴、收藏、缺少配方或背包容量不足都会中止整批操作。原有 `equipment.salvage` 同样检查收藏状态。分解或精炼消耗实例后，对应扩展记录也会清理，原有实例编号不再复用。

## 个人筛选与预设

对已拥有的角色，`gear.filter` 保存一份筛选设置。以下示例要求角色 7 已拥有，指定套装 41、槽位 3、主属性 81 和附加属性 82。

```json
{"avatarId":7,"sets":[41],"slots":[{"slot":3,"main":81,"affixes":[82]}]}
```

`gear.preset.save` 保存或替换该角色的一份预设。以下预设可用 `gear.preset.delete` 和参数 `{"avatarId":7,"index":1}` 删除。

```json
{"avatarId":7,"index":1,"sets":[41],"slots":[{"slot":4,"main":84}],"priority":[81],"secondary":[82],"all":false}
```

筛选和预设分别支持最多 128 名角色，每名角色最多保存 8 份预设。套装、槽位和属性列表各最多 16 项，不允许重复。空套装列表表示不限制套装。主属性和附加属性必须存在于选定套装的对应槽位，优先与次优先列表不能重叠。预设只保存偏好，实际换装仍通过 `equipment.loadout` 检查所有权与槽位。

## 数据包

所有写入都要求当前玩家版本。装备 GUID 是实例编号的十进制字符串。查询不扣材料、不递增版本。

| 请求 | 行为 |
| --- | --- |
| `WeaponPromoteReq`、`ReliquaryPromoteReq` | 分别按 `target_weapon_guid` 和 `target_guid` 升阶。后者可用 `item_guid` 确认材料编号 |
| `WeaponAwakenReq` | 以 `item_guid_list` 指定精炼副本，不支持额外材料数量覆盖 |
| `CalcWeaponUpgradeReturnItemsReq` | 查询持有的 `item_param_list` 扣除武器下一级费用后的剩余材料。正式 `WeaponUpgradeReq` 仍需提交精确费用 |
| `ReliquaryUpgradeReq` | 校验 `item_param_list` 后强化 `target_reliquary_guid`，不接受以其他装备代替背包材料 |
| `ReliquaryDecomposeReq` | 批量分解 `guid_list`。可选 `target_count` 必须等于列表长度，`config_id` 对应饰品类型 |
| `_SetReliquaryStarStateReq` | 为 `target_reliquary_guid` 设置 `_is_relic_starred`，省略该布尔值表示取消收藏 |
| `SaveAvatarReliquaryFilterReq`、`GetAvatarReliquaryFilterReq` | 保存筛选设置，按 `avatar_id_list` 查询 1 至 32 名不同角色 |
| `SaveReliquaryWearCustomDataReq`、`GetReliquaryWearCustomDataReq`、`DeleteReliquaryWearCustomDataReq` | 保存、读取和删除角色的个人预设，仅支持角色本身的设置 |
