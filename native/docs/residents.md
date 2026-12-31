# 家园住客与好感度

将 [住客规则](../examples/residents.json) 与 [家园](housing.md)、[角色培养](../examples/training.json) 配合使用。示例中的住客是当前账号拥有的角色 7。进入自己的家园，结束编辑，准备已摆放的漂木凳 801 和潮汐灯 802。每日聊天无需家具。

## 体验两次来访

下例假定凳子和灯分别排在 `state.housing.placements` 的第一、第二位。动作中的 `guid` 从 1 开始编号，布局调整后须按最新列表确定。通过 `POST /api/v1/actions` 提交，带登录令牌和当前 `If-Match`。也可先把同一请求发往 `POST /api/v1/actions/preview`。

```json
{
  "actions": [
    {"action":"residents.talk","args":{"avatarId":7,"talkId":901}},
    {"action":"residents.summon","args":{"avatarId":7,"eventId":91,"guid":1}},
    {"action":"residents.talk","args":{"avatarId":7,"talkId":911}},
    {"action":"residents.finish","args":{"eventId":91}},
    {"action":"residents.claim","args":{"avatarId":7,"eventId":91}},
    {"action":"residents.collect","args":{}}
  ]
}
```

这条路线选择“一起画航线”，完成时扣除 1 件材料 101，领奖获得 2 件材料 102。当天初次聊天和事件奖励合计 10 点好感，足够把初始角色从 1 级升到 2 级。若已聊过 901，省略第一步。好感达到 2 级后，使用 `avatar.friendship.claim` 和 `{"avatarId":7,"level":2}` 领取培养规则中的一次性等级奖励。

另一条路线选择 912，完成时消耗 1 件榆木 42，领奖获得 3 件材料 101。两条路线只能选一条。第一场领奖且好感达到 2 级后，将召唤参数改为 `{"avatarId":7,"eventId":92,"guid":2}`，选择话题 921，再完成事件 92、领奖和领取好感。潮汐灯旁的互动需消耗 1 件材料 102。

## 状态与限制

- 每账号同时只能有一场来访。`state.residents.active` 保存到期时间、角色、家具摆放和接待时的事件定义。选择话题和完成时都会重验家具。材料只在完成时扣除。变更规则不会改写已接受的成本和奖励。
- 选择后不能直接改选。可用 `residents.cancel` 和 `{"eventId":91}` 取消后重新召唤。示例有效期为 900 秒，过期可直接重召。编辑布局期间只允许取消，计时照常进行。
- 完成后奖励存入 `pending`，不随预约过期。成功领奖后转到 `claimed`，同一事件只能领一次。背包已满或好感余额空间不足时整笔回滚，清理空间后可再次领取。
- 每个 `daily` 话题按 UTC+8 的 04:00 刷新。`balances` 按角色分开记录，共享 `storeLimit`。仅存入角色升级仍需要的好感度，满级仍可领取物品。`residents.collect` 一次领取全部余额并按各自培养曲线升级。角色与数额由服务端确定。
- 每个事件的 `requiresEvent` 指向同一角色已领奖的前置事件。配置不能成环，可选的 `minFriendship` 不能超过好感等级上限。所有日常话题和事件选项的编号应互不重复。维护旧存档时请保留已使用编号的含义和对应好感曲线。

## 协议

五个命令都需要当前版本。两个召唤命令的同名响应编号为 0，使用本地协议已定义的通知传递实际状态。

| 请求 | 返回内容 |
| --- | --- |
| `HomeAvatarSummonEventReq` | `suit_id` 选择事件，`guid` 指定家具。返回 `HomeAvatarSummonAllEventNotify`，含事件编号和到期时间 |
| `HomeAvatarTalkReq` | `HomeAvatarTalkRsp` 返回该角色当日话题、有效选择和已完成事件的话题编号 |
| `HomeAvatarSummonFinishReq` | `HomeAvatarRewardEventNotify` 返回刚完成的事件与待领列表 |
| `HomeAvatarRewardEventGetReq` | `HomeAvatarRewardEventGetRsp` 返回此次实际获得的物品 |
| `HomeResourceTakeFetterExpReq` | `HomeResourceTakeFetterExpRsp` 返回领取后的余额、储存上限和日常刷新时间 |
