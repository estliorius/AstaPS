# 潮汐观测站的两笔生意

[议价示例](../examples/bargains.json) 配合[场景](../examples/scenes.json)使用。每个交易编号对应一个常驻商贩和一份货物。商贩位置由规则指定，独立于场景机关，不计入探索进度。每个账号对每个编号只能成交一次。

## 在码头试价

准备至少 5 份材料 101 和两格空位。从 `GET /api/v1/player` 获取当前存档。下面每行单独向 `POST /api/v1/actions` 提交一次，附带登录令牌和最新的 `If-Match`。已在场景 1 出生点时跳过第一行。

```jsonl
{"action":"scene.enter","args":{"sceneId":1}}
{"action":"bargains.offer","args":{"bargainId":81,"price":1,"version":1}}
{"action":"bargains.offer","args":{"bargainId":81,"price":5,"version":1}}
```

港口木匠开价 7。第一次出价 1，木匠还价 6，背包不变。120 秒内出价 5 即成交，扣 5 份材料 101，取得 3 份 42 和 2 份 102。**商贩接受报价时立即交付**。服务器按出价和当前要价两者中较低的金额结账。可选的 `args.version` 是商品版本，网页应带上当前公开值。它与 `If-Match` 所指的玩家存档版本相互独立。

在出生点操作引水轮 11，再往西移动两格。以下三行仍需分别提交。

```jsonl
{"action":"scene.interact","args":{"entityId":11}}
{"action":"scene.move","args":{"position":[-2,0,0]}}
{"action":"bargains.offer","args":{"bargainId":82,"price":2,"version":1}}
```

西堤钟表匠要求完成交易 81 并取得场景标记 101。若开启了[检修路障](devices.md) 602，当前位置与钟表匠之间的视线会被挡住。先关闭路障、等它过期或绕行。所有报价都重新检查当前场景、距离和视线。战斗中、落水后、坐着或乘车时无法交易。

## 还价、冷却和收据

读取 `state.bargains.records["81"]`。查询不会启动、延长或重置谈判。每次有效出价都会更新存档版本。报价只支持单独提交，不可预演、组合多个动作或通过 `UnionCmdNotify` 提交。收到版本冲突时重新读取存档，先检查收据。

| status | 含义 |
| --- | --- |
| `counter` | `round` 次出价后，`quote` 是新要价，`mood` 为剩余机会占比，取整到 0 至 100。下一次出价须大于 `lastOffer`。到 `expiresAt` 自动结束本轮，等到 `readyAt` 再开始 |
| `cooldown` | 用尽次数，从最后一次出价起冷却到 `readyAt`。可在未购买的账号依次报 1、2、3 观察 15 秒冷却 |
| `complete` | `paid`、`currencyId`、`items` 和 `completedAt` 共同构成永久收据。配置升级、重启和跨日都不恢复购买次数 |

时间为服务器 Unix 秒。过期状态保留到下一次有效报价，查询按当前时间计算。每次提交都先验证支付能力和扣费后背包容量，余额不足、背包已满、视线受阻等拒绝不会消耗次数。存档、货物与剧情进度由同一事务提交。

## 运营配置与剧情

- 在 `bargains` 下以正整数模板号定义 `name`、`merchant`、`sceneId`、`position` 与 `range`。交谈距离不超过场景 `maxStep`。可用 `requiresFlag` 和 `requiresBargain` 组合门槛。依赖链须无环。
- `currencyId` 指定支付物品，`items` 指定交付内容，不能包含支付物品。价格和数量均为正整数。每次未成交且还有机会时，商贩的公开要价降低 1。`reserve` 是服务端内部接受门槛，范围为 2 至 `ask - attempts`。生产环境请自定门槛并妥善保管原始规则文件。公开目录、玩家存档和协议均不附带该字段。
- `attempts` 为 1 至 8 次，`seconds` 为 1 至 3600 秒，`cooldownSeconds` 为 1 至 86400 秒。首次出价开始计时，途中离开或断线仍计时。最多配置 128 个编号，每人保留至多 1024 个编号记录。不要复用已售商品编号。
- 调整商品或内部价格时递增正整数 `version`。公开条件或版本变化后，未结束的谈判返回 `BARGAIN_TERMS_CHANGED`，等到原 `readyAt` 后按新条件重新谈。历史收据保持不变。
- 首次成交发出一次 `bargain.complete`，编号为交易模板号。在[剧情](../examples/stories.json)的阶段表中可使用以下目标。开启追溯时，已成交玩家凭收据推进剧情。

```json
{
  "1": {"type":"objective","text":"向港口木匠买齐修潮表的材料。","signal":"bargain.complete","id":81,"target":1,"retroactive":true,"next":2},
  "2": {"type":"ending","text":"木匠递来一张便条，上面画着通往西堤钟表铺的小路。"}
}
```

## 本地协议

| 请求 | 用途 |
| --- | --- |
| `GetAllActivatedBargainDataReq` | 只读当前位置可议价的商品快照。已售、冷却、不可达或未解锁的商品不出现 |
| `GetBargainDataReq` | 提交 `bargain_id`，返回该商品当前的 `expected_price` 与 `cur_mood`，省略 `lowest_price` |
| `BargainOfferPriceReq` | 携带存档版本并提交 `bargain_id` 与 `price`。成交、还价、次数用尽时，`result_param` 依次表示实付金额、商贩新要价、冷却秒数 |

协议请求不含商品版本。修改规则后应重新读取报价。成功枚举值为 0，按 proto3 默认行为可省略。
