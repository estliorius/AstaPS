# 用脚本编排分支任务

[完整示例](../examples/workshop.json) 同时配置了场景、战斗、副本和剧情。将它设为 `native.rules` 后启动服务。[stories.json](../examples/stories.json) 只列出剧情部分，单独使用会缺少外部引用。剧情使用 JSON 配置，C++ 服务端检查脚本，记录选择，并根据同一玩家事务内的操作结果推进阶段。

## 试玩《航标试灯》

使用已有活动队伍的玩家。若为新建存档，可由管理员执行 `avatar.grant`，参数为 `{"avatarId":7}`，首位成员会自动入队。玩家通过 `GET /api/v1/player` 读取存档版本，按顺序向 `POST /api/v1/actions` 提交操作，每次填写最新版本。若当前版本为 1，第一条请求如下。

```json
{"version":1,"action":"story.start","args":{"storyId":1}}
```

| 动作 | 参数 | 结果 |
| --- | --- | --- |
| `story.start` | `{"storyId":1}` | 接取《航标试灯》 |
| `scene.enter` | `{"sceneId":1}` | 到达潮汐观测站 |
| `scene.interact` | `{"entityId":11}` | 转动引水轮，显示值班员的对话 |
| `story.choose` | `{"storyId":1,"stageId":3,"choiceId":1}` | 选择给近岸的夜渡船引路，进入阶段 4 |
| `combat.start` | `{"encounterId":1}` | 进入晨雾练习场 |
| `combat.turn` | `{"skill":"basic"}` | 每次攻击一回合，直到胜利。一级无装备角色需要两回合 |
| `story.claim` | `{"storyId":1}` | 领取剧情奖励，获得 1 件物品 101 |
| `story.start` | `{"storyId":2}` | 接取《长夜巡检》，目标为通关副本 1「灯塔巡检」 |
| `story.claim` | `{"storyId":2}` | 通关后领取 1 件物品 103 |

对话选择 2 会为渔队指路，经过阶段 5 到达结局 7，领取 1 件物品 102。剧情与战斗分别结算奖励。若玩家已在场景 1 或已经转动引水轮，先查看 `state.stories["1"].stageId`，跳过已满足的步骤。

## 编写脚本

顶层 `stories` 以剧情 ID 为键。每条剧情填写标题 `title`、起始阶段编号 `start` 和阶段表 `stages`。可选的 `requires` 数组最多列出 16 个不同的前置剧情 ID，全部完成即可接取，无须先领奖。每个阶段都要写 `type` 和 `text`。

| 类型 | 其他字段与行为 |
| --- | --- |
| `objective` | `signal` 和 `id` 共同限定来源。累计达到 `target` 后跳至 `next`。可选 `retroactive` 决定是否检查已保存的场景状态 |
| `dialogue` | `speaker` 指定说话人。`choices` 按选项 ID 提供 1 至 16 项，每项含 `text` 和 `next`。不同分支可以再次汇合 |
| `ending` | 自动完成。可选 `rewards` 按物品 ID 列出数量，领取时按当前背包限制检查 |

所有 ID 和目标为 1 至 2147483647 的整数，对象键使用无前导零的十进制字符串。标题、阶段正文、说话人、选项文字的上限分别为 128、1024、64、256 个 Unicode 码点。最多配置 1024 条剧情，每条最多 128 个阶段，紧凑 JSON 不超过 64 KiB。启服时检查未知字段、外部编号、奖励上限以及前置关系和阶段图。起点不能是结局，所有阶段都要能从起点到达，每个分支都要走向结局，禁止循环和缺失引用。若某分支要求通关的副本以本剧情或其后续剧情为解锁条件，会返回 `CYCLIC_STORY_DUNGEON`。

## 事件和历史条件

| `signal` | `id` 对应的来源 |
| --- | --- |
| `scene.enter`、`scene.interact`、`scene.flag` | 场景、交互实体、脚本标记。标记须有对应的场景脚本设置步骤 |
| `combat.win`、`dungeon.clear` | 战斗遭遇、副本 |
| `quest.claim`、`achievement.claim` | `world` 中的任务、成就 |
| `waypoint.teleport` | `world.scenes` 中的传送点，跨场景同号的点都能触发 |
| `shop.buy`、`craft`、`item.use` | 商品、配方、可用物品，按成交或使用份数计数 |
| `daily.claim` | 固定编号 1，须配置每日奖励 |

每次成功操作只对当时的阶段计数。一次操作产生多个事件时，后续阶段不会收到余量或同次操作中的其他事件。一次性交互、任务领奖、成就领奖和场景标记只能设置 `target: 1`。请确保一次性事件发生前已接取相应目标。

仅目标为 1 的场景事件可启用 `"retroactive":true`。接取和换阶段时，服务端依次检查已经保存的事实。进入场景要求当前位置匹配，交互要求实体有大于零的 `usedAt`，标记要求值为真。本次操作新产生的事件暂不作为历史使用。若一次交互同时满足下一步的标记条件，可以再次调用 `story.start` 复查历史，不会重置任务。

## 存档和重试

每位玩家最多同时进行 16 条剧情，累计记录上限为 1024 条。进行中的 `state.stories[id]` 保存接取时间 `startedAt`、脚本快照 `script`、当前阶段 `stageId`、计数 `progress` 和按对话阶段编号记录的 `choices`。显示当前内容时读取快照中的 `stages[stageId]`。修改或移除剧情定义不改变已接取的分支和奖励。仍须保留能触发旧目标的场景和战斗等外部内容。

到达结局后，存档释放脚本快照，保留标题 `title`、结局文字 `ending`、选择记录和完成时间 `completedAt`。背包不足时保留 `pendingRewards`，腾出空间后可再次领取。成功后改记 `claimedAt`，重复领取返回 `REWARD_ALREADY_CLAIMED`。旧对话请求携带过期的阶段号时返回 `STALE_STORY_STAGE`。网络超时后先重新读取存档，重试同一操作时沿用原版本号。
