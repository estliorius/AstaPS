# 回收与定向打造

[工作台示例](../examples/reclamation.json) 配合[饰品规则](../examples/gear.json)使用。现有饰品沿用原实例号。未配置工作台时，相关请求返回 `RECLAMATION_DISABLED`。

## 打造一枚铜叶潮扣

准备 5 份材料 101。向 `POST /api/v1/actions` 依次提交以下动作，每次使用最新存档版本。先用 3 份材料换 3 积分，再花 3 积分和 1 份材料指定饰品及属性。

```jsonl
{"action":"reclamation.offer","args":{"scheduleId":91,"items":{"101":3}}}
{"action":"reclamation.purchase","args":{"scheduleId":91,"configId":601,"slot":3,"main":81,"append":[82]}}
```

新饰品从 1 级开始。用返回的 `state.equipment.lastId` 替换以下示例中的实例号 1。改造预览消耗 1 份材料 101，确认后才替换附属性。每人同时只能保留一件待确认饰品，断线后可继续选择。传入 `useNew:false` 保留原属性，不退还改造材料。

```jsonl
{"action":"reclamation.dust","args":{"id":1,"append":[83]}}
{"action":"reclamation.select","args":{"id":1,"useNew":true}}
```

属性编号来自 `gear.types[类型].properties`，主属性与唯一的附属性不能相同。旧饰品默认取第一个标签作主属性，无附属性。标签用于定向制作和个人筛选，战斗强度仍由现有等级、升阶等规则决定。

## 推荐与回收

| 动作 | 参数 | 效果 |
| --- | --- | --- |
| `reclamation.equip` | `{"avatarId":7}` | 从本人现有饰品中推荐并穿戴。可先发往 `/api/v1/actions/preview` 查看 `state.reclamation.lastRecommendation.ids` |
| `reclamation.offer` | `{"scheduleId":91,"ids":[1]}` | 消耗饰品换积分，不发分解材料。材料供货和饰品供货每次只能选一种 |
| `reclamation.transfer` | `{"ids":[1,2]}` | 消耗饰品，发放原分解配方的材料，按每件的 `value` 增加回收进度 |

推荐沿用 `gear.filter` 的套装及对应槽位的主附属性条件。排除其他角色穿戴、待改造或未配置的实例。同槽位每种主属性只保留最强的一件，按两倍等级加升阶数排序。并列时优先保留已穿戴的，再选编号小的。通过原换装逻辑整批提交。

**回收和供货都会永久移除实例。** 一次最多提交 32 个不同实例，强化、升阶投入不返还。穿戴中、锁定、收藏、已被穿搭方案引用或待确认改造的饰品不能消耗。先卸下装备并解除保护。启用规则后，旧分解入口也保护工作台配方下的方案引用及待确认实例。库存不足、超过限额或背包满时整批回滚。

示例每累计 4 点进度额外获得 1 件材料 109，多余进度顺延。`state.reclamation` 中的 `credit` 为积分，`exp` 为回收进度，`lastTransfer.items` 为最近一次回收所得合计。`items` 和 `pending` 分别保存已确定与待确认的属性。每日上限在 UTC+8 的 04:00 刷新。供货、回收按件计数，一包材料视为一件。打造和改造按次数计数。积分、回收进度不随日期或方案编号重置。

## 配置与本地协议

`scheduleId` 标识当前配方版本，修改价格或供货要求时请递增。每项 `recipes` 以类型号为键，须有现成的饰品定义、至少两个标签和分解配方。打造扣除 `credit` 与 `cost`，该件供货或回收价值 `value` 必须低于所需积分。

| 请求 | 用途 |
| --- | --- |
| `GetReliquaryOfferingReq` | 写入。提交 `schedule_id` 与精确的 `item_list` 或 `reliquary_guid_list` |
| `GetReliquaryPurchaseReq` | 写入。核对方案、类型、槽位与主附属性后打造 |
| `GetReliquaryDustReq`、`GetReliquaryDustSelectReq` | 写入。按实例号创建改造提案，再确认或放弃 |
| `GetReliquaryTransferReq` | 写入。返回进度原值、增量、余量和实际材料清单 |
| `GetReliquaryRecommendationReq` | 只读。按已拥有的角色返回槽位及主属性评分占比，单位为千分比。当前规则没有元素专属加成，拒绝非零 `element_type` |

二进制装备 GUID 使用十进制字符串。提交写操作时附存档版本，响应丢失应先核对存档，避免用新版本重复供货。
