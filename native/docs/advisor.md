# 培养与装备顾问

登录后请求 `GET /api/v1/advisor?avatarId=7`，只读取本账号的角色、库存和规则。返回的 `data` 含 `uid`、玩家存档 `version` 和 `advice`。不需要新增配置或迁移存档。

## 阅读与确认

- `current` 和 `projected` 是当前及建议穿戴后的参战数值。查看 `delta` 可比较攻击、防御和最大生命的变化，个别数值可能降低。
- `changes` 按槽位列出原装备实例号 `before` 和推荐实例号 `id`，0 表示原来空着。只有实际持有的装备能入选。已被其他角色使用的装备不会被调走。锁定、收藏、等待属性确认的物品保持现状。
- `canWear` 为真时，可用本次查询的存档版本和完整的 `ids` 确认 `advisor.wear`。例如新建演示账号 7001 的角色 7 可提交 `{"avatarId":7,"ids":[2,3]}`。角色 8 保留装备 1。穿戴后从 `state.equipment.items` 的 `avatarId` 查看实际归属。
- 服务器在提交时重新计算。缺件、重复编号、候选变化或存档冲突时须重新查询。战斗中、多人战斗占用或遇险时不能穿戴。整套最多 32 槽，换装不消耗材料。
- `skills` 和可选的 `talent` 显示下一步所需等级、突破等级、材料与当前能否执行。每一项都独立使用同一份现有库存试算，执行其中一步后应刷新。达到战斗加成上限的选项标记为 `ADVISOR_CAP`。技能与天赋仍需分别确认 `avatar.skill` 或 `avatar.talent`。

## 推荐依据

当前战斗同时限制总升阶与精炼加成。顾问逐槽组合，在相同有效升阶、精炼总量下保留总等级最高的方案。再通过 `combat::party_member` 比较实际攻击、防御、最大生命，依次优先。效果相同优先少换装备，仍相同按槽位选择较小的实例编号。顾问不会修改装备方案、自动锁定或回收设置。

## 本地协议

| 请求 | 本服字段与行为 |
| --- | --- |
| `GetGameplayRecommendationReq` | `type=1` 搭配 `WeaponRequest`，返回推荐装备中具备武器定义的自有型号。没有额外使用率数据 |
| `GetGameplayRecommendationReq` | `type=2` 搭配 `SkillRequest`，返回当前可提升且有战斗收益的技能编号。可选 `skill_depot_id` 使用对应角色编号 |
| `WearTpsEquipReq` | `avatar_guid` 是角色编号，`equip_guid_list` 是完整的装备实例编号。确认后返回实际穿戴的编号 |

查询没有有效候选时返回 `NO_RECOMMENDATION`。元素专属推荐、群体使用率和来源推断均不在本服协议范围内。
