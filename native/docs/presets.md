# 配装和批量保护

复用 [装备](equipment.md) 的实例和槽位，以及 [进阶装备](gear.md) 的套装与属性。无需新增规则。所有动作仅访问当前账号的存档。

## 保存和试穿

在示例账号 7001 的初始存档中，把下面的动作发往 `POST /api/v1/actions`，带上登录令牌和当前版本的 `If-Match`。

```json
{"action":"presets.save","args":{"avatarId":7,"index":1,"name":"先锋","ids":[1,3]}}
```

省略 `ids` 可保存角色当前穿戴的装备。每个角色可存 8 套，同一编号再次保存会覆盖，名称限 1 至 32 个字符。每套可选 1 至 32 件，槽位不能重复。保存时只记录实例编号、类型和槽位，强化后的属性会随实例更新。读取 `state.presets.loadouts["7"]["1"]` 可查看这套方案。

将下列动作先发往 `POST /api/v1/actions/preview`，核对 `data.state.equipment.items`。确认后用相同的版本和请求体提交到动作接口。

```json
{"action":"presets.use","args":{"avatarId":7,"index":1}}
```

在上述示例中，角色 7 穿上 1 和 3，角色 8 接收同槽换下的 2。其余槽位保留。已开始的战斗沿用开战时的属性。若装备已被分解或用作精炼材料，返回 `STALE_LOADOUT`，整套换装均不生效。更改配置后也会重验槽位。用同样参数执行 `presets.delete` 可删除失效方案，不会卸下、解锁或销毁装备。

## 保护装备

以下动作按顺序启用“方案引用”策略，再只锁定槽位 1 中闲置的匹配装备和其他未筛选槽位中的匹配装备。整批可先预览，核对各实例的 `locked`。

```json
{"actions":[
  {"action":"presets.option","args":{"optionId":3,"enabled":true}},
  {"action":"presets.filter","args":{"slots":{"1":1}}},
  {"action":"presets.protect","args":{}}
]}
```

- `presets.option` 的 1 至 4 分别代表已穿戴、已强化或升阶或精炼、被配装引用、已收藏。满足任一已开启的条件即可。传 `enabled:false` 关闭该项。
- `presets.default` 使用 `{"setId":41,"enabled":false}` 暂停套装 41 的通用策略。自定义条件仍有效。
- `presets.filter` 整体替换槽位筛选。模式 1 只选闲置，2 只选已穿戴，3 跳过该槽位。省略的槽位均可选，`{"slots":{}}` 清空筛选。
- 只有执行 `presets.protect` 才会批量加锁。未开启策略时返回 `NO_LOCK_POLICY`，没有新的匹配实例时返回 `NO_LOCK_MATCH`。删除方案和关闭选项均保留原锁定。

自定义条件从本服 `gear.types` 读取属性标签。例如下列方案匹配示例类型 601，在槽位 3 上要求主属性命中 81、附加属性包含 82 并至少命中 1 个可选属性。

```json
{"action":"presets.scheme","args":{"setId":41,"index":1,"main":[{"slot":3,"properties":[81]}],"append":[{"slot":3,"required":[82],"optional":[83],"minimum":1}]}}
```

同槽位的条件需同时满足，不同槽位独立匹配。可以将 `main` 或 `append` 之一设为空数组。每个套装可保存 8 套规则，命中任意一套即可。用 `presets.scheme.delete` 和 `{"setId":41,"index":1}` 删除。套装或属性下线后若规则已失效，先更新或删除再批量保护。

## 二进制接口

`SaveReliquarySetSchemeReq` 和 `GetReliquarySetSchemeReq` 读写上述自定义保护条件，版本为 1。空查询返回已保存的套装。确切实例的配装通过 JSON 动作管理。

`SetReliquaryDefaultSchemeReq`、`SetReliquaryLockGeneralOptionReq` 和 `GetReliquaryLockGeneralOptionReq` 均以 `GetReliquaryLockGeneralOptionRsp` 返回保存后的通用选项和禁用套装。`ReliquaryFilterStateSaveNotify` 用键值对传递槽位和模式，返回 `ReliquaryFilterStateNotify`。写请求均需当前版本。
