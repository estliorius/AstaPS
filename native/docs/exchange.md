# 集市与补给

把 `examples/exchange.json` 的顶层配置合入规则。旧存档第一次成功操作时建立 `state.exchange`，没有配置时返回 `EXCHANGE_DISABLED`。货单的开放区间为 `[startsAt, endsAt)`，时间以服务器 Unix 秒计。所有材料都来自本服背包。

## 从潮堤集市开始

1. 用日常报到或任务获得材料 101。初始体力为 2 点。
2. 提交 `exchange.buy` 和 `{"version":1,"goodsId":911,"count":2,"purchased":0}`。花费 2 点体力和两份 101，得到两份 109。
3. 提交 `exchange.refill` 和 `{}`。用两份 101 补 4 点体力，每日一次。超过上限、所有货单关闭或开放货单全部售罄时不扣材料。
4. 提交 `exchange.buy` 和 `{"version":1,"goodsId":912,"count":1,"purchased":0}`，用一份 109 与 2 点体力换两份 106。启用 `supplies` 后可食用。

每笔购买须携带当前配置 `version` 及该账号该商品此前累计购买量 `purchased`，首次为 0，之后取 `state.exchange.stock[goodsId]`。重复请求返回 `EXCHANGE_STALE`。商品的 `stock` 为该账号总限额，`dailyLimit` 是当日限额，每日北京时间 04:00 换日。总限额不会随换日、删货或升版重置。换商品请使用新编号，改规则应递增版本。账号最多保留 4096 个商品计数。

体力从首次成功操作开始每 300 秒恢复 1 点，最多 6 点。记录 `recoveredAt` 保留未满一个周期的时间，满体力时停止积累。日限、库存、任务、材料与体力一起提交。失败、只读、预演和整批回滚都不改变存档。服务器时钟早于已提交的 `lastAt` 时拒绝操作。

## 回归和赛季

示例按集市活跃度判断回归。上次成功操作后满 72 小时，下一次成功购买或补给开启 24 小时的采购任务。首笔使用不触发。开启当笔也计数，累计买满两件即可领取一份 110。向 `exchange.claim` 传入 `state.exchange.returning` 内的 `missionId` 和 `startAt`。旧请求无法领取新一轮奖励。过期、已领或升版失效的任务不能再领取。背包满可在有效期内腾出空间重试。移除 `returning` 配置可关闭任务。

普通玩家购买成功产生 `exchange.buy`，编号为商品号，数量为购买件数。可在赛季任务中加入 `{"title":"巡堤备料","signal":"exchange.buy","id":911,"target":2,"reset":"daily","points":5}`。进度和领取仍受赛季时间、任务目标与积分上限约束。

## 本地协议

| 请求 | 行为 |
| --- | --- |
| `GetShopmallDataReq` | 默认列出开放集市，`request_type=1` 时按 `param` 指定单个集市 |
| `GetActivityShopSheetInfoReq` | 按 `shop_type` 列出开放货单及其起止时间 |
| `BuyResinReq` | 执行每日补给，返回补给后体力 `cur_value` |
| `ReunionBriefInfoReq` | 只读查询当前未领取的有效回归任务及起止时间 |

购买货物和领取回归奖励走上述领域动作。没有引入商业商品、付费货币、赛季直升或过期物品返还。后者需要真实的删除账本。
