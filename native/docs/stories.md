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

## 支线《桥头的修灯包》

《航标试灯》的任意结局都会开放故事 3。它与《长夜巡检》可以分别接取。晨雾练习场的首胜奖励足够完成交付。若材料已用掉，可领取每日奖励，并用 3 件物品 101 在商店购买商品 11，得到 2 件物品 102。

在玩家中心的「冒险」页打开故事手册，选择《桥头的修灯包》并开始故事。手册会列出每种材料的持有量和需求量。点「定位交付地点」查看地图。抵达后点「交付物品」，核对扣除清单并确认，再领取故事奖励。若服务器提示 `FIELD_IN_PROGRESS`，先结束当前野外战斗。

通过 JSON 接口操作时可按以下步骤进行。

1. 用 `story.start` 接取 `{"storyId":3}`。
2. 在场景 1 走到堤顶升降梯附近。从出生点出发可用两次 `scene.move`，依次提交 `{"position":[4,0,0]}` 和 `{"position":[7,0,0]}`。只需进入区域 71，无需使用升降梯。
3. 用 `story.deliver` 提交 `{"storyId":3,"stageId":1,"items":{"101":2,"102":1}}`。服务端核对当前区域、材料种类和数量，再从背包一次性扣除两种材料并推进至结局。
4. 用 `story.claim` 提交 `{"storyId":3}`，领取 2 件物品 109。

离开区域后即使曾完成区域探索，也需要走回交付地点。位置不符返回 `STORY_REGION_REQUIRED`，清单不符返回 `STORY_COST_MISMATCH`，材料不足返回 `INSUFFICIENT_ITEMS`。失败时不扣除任何材料。已经交付后重发旧请求会因版本冲突或阶段已变更而失败。

## 支线《沿线听潮》

接取 `story.start {"storyId":9}` 后，在观测站通过[轨车](transit.md)乘主线 81 到货场 812，换乘支线 82。可以先在栈桥 814 停靠，再坐到远堤 815，或从货场直达远堤。

一次行动只推进当时的任务目标。直达的行程会记录两个站点的到站事实，完成第一阶段。此时用 `story.review {"storyId":9,"stageId":2}` 复核远堤的到站记录，然后用 `story.claim {"storyId":9}` 领奖。如果在到达两个站点后接取，服务端会在接取时自动核对历史。

`story.review` 只允许当前阶段明确配置了 `retroactive:true` 的目标。支持的轨车信号为 `transit.arrive`，编号为站点编号。历史只认轨车的首次到站记录。与所有可追溯目标一样，未达成时返回 `STORY_HISTORY_PENDING`，重复或过期阶段返回 `STALE_STORY_STAGE`。复核不会接受玩家提供的进度、时钟或信号。

## 编写脚本

除目标、对话、交付和结局外，可插入 `interlude` 文字过场。使用阶段限定角色与开关时，参阅[场景剧情与临时实体](scenarios.md)。

顶层 `stories` 以剧情 ID 为键。每条剧情填写标题 `title`、起始阶段编号 `start` 和阶段表 `stages`。可选的 `requires` 数组最多列出 16 个不同的前置剧情 ID，全部完成即可接取，无须先领奖。每个阶段都要写 `type` 和 `text`。

| 类型 | 其他字段与行为 |
| --- | --- |
| `objective` | `signal` 和 `id` 共同限定来源。累计达到 `target` 后跳至 `next`。可选 `retroactive` 决定是否检查已保存的场景状态 |
| `dialogue` | `speaker` 指定说话人。`choices` 按选项 ID 提供 1 至 16 项，每项含 `text` 和 `next`。不同分支可以再次汇合 |
| `delivery` | `cost` 按物品 ID 列出 1 至 128 种材料及正整数数量。`next` 指向交付后的阶段。可选的 `regionId` 必须对应场景中已有的区域，省略时可在任意地点交付 |
| `ending` | 自动完成。可选 `rewards` 按物品 ID 列出数量，领取时按当前背包限制检查 |

所有 ID 和目标为 1 至 2147483647 的整数，对象键使用无前导零的十进制字符串。标题、阶段正文、说话人、选项文字的上限分别为 128、1024、64、256 个 Unicode 码点。最多配置 1024 条剧情，每条最多 128 个阶段，紧凑 JSON 不超过 64 KiB。启服时检查未知字段、外部编号、奖励上限以及前置关系和阶段图。起点不能是结局，所有阶段都要能从起点到达，每个分支都要走向结局，禁止循环和缺失引用。若某分支要求通关的副本以本剧情或其后续剧情为解锁条件，会返回 `CYCLIC_STORY_DUNGEON`。

每条剧情最多有一个交付阶段。二进制交付消息仅用剧情编号定位交付，限制阶段数量能防止重复提交扣除下一笔材料。制作多次交付任务时可拆为多条剧情，并用 `requires` 串联。客户端应显示已接取脚本中的 `cost` 和背包余额，按该清单确认交付。规则更新后，仍需保留进行中剧情依赖的区域。

## 夜渡小记

支线 6 可以随时接取。到场景 1 的入口，放置提灯 601 和浮台 603，走到 `[0,0,3]` 后乘浮台到对岸。两件[装置](devices.md)总共需要物品 101 两件。完成后回复船工，选择记录水位或绘制路线图，然后领取对应结局奖励。已坐过浮台的玩家接取时可以直接回复船工，拆除和过期不会清除已完成的步骤。

## 迟来的零件

接取支线 7，到场景 1 入口与港口木匠[议价](bargains.md)。交易 81 成交后，选择亲自送件或请学徒帮忙。亲自送件需要到升降梯旁的区域 71，交付物品 102 两件。该目标和交易都可以在服务重启后继续。已成交的存档接取此任务时会直接进入对话。

## 事件和历史条件

| `signal` | `id` 对应的来源 |
| --- | --- |
| `scene.enter`、`scene.interact`、`scene.flag` | 场景、交互实体、脚本标记。标记须有对应的场景脚本设置步骤 |
| `dungeon.coop` | 开启合作点、达到贡献人数且最终通关的实际贡献者，编号使用副本号 |
| `field.react`、`field.chain` | [小队战斗](resonance.md)中的属性连锁命中数、触发过连锁并获胜的场次，编号均为实时遭遇编号 |
| `combat.win`、`field.clear`、`dungeon.clear` | 回合战斗、[实时遭遇](field.md)、多人副本 |
| `quest.claim`、`achievement.claim` | `world` 中的任务、成就 |
| `device.activate` | [装置](devices.md)模板编号，仅首次启用产生事件，支持回查放置或启用的历史 |
| `bargain.complete` | [议价交易](bargains.md)编号。仅实际成交时产生一次，支持历史查询 |
| `waypoint.teleport` | `world.scenes` 中的传送点，跨场景同号的点都能触发 |
| `shop.buy`、`craft`、`item.use` | 商品、配方、可用物品，按成交或使用份数计数 |
| `daily.claim` | 固定编号 1，须配置每日奖励 |

每次成功操作只对当时的阶段计数。一次操作产生多个事件时，后续阶段不会收到余量或同次操作中的其他事件。一次性交互、任务领奖、成就领奖和场景标记只能设置 `target: 1`。请确保一次性事件发生前已接取相应目标。

仅目标为 1 的场景事件、装置首次启用和议价成交事件可启用 `"retroactive":true`。接取和换阶段时，服务端依次检查已经保存的事实。进入场景要求当前位置匹配，交互要求实体有大于零的 `usedAt`，标记要求值为真。本次操作新产生的事件暂不作为历史使用。若一次交互同时满足下一步的标记条件，可以再次调用 `story.start` 复查历史，不会重置任务。

## 存档和重试

每位玩家最多同时进行 16 条剧情，累计记录上限为 1024 条。进行中的 `state.stories[id]` 保存接取时间 `startedAt`、脚本快照 `script`、当前阶段 `stageId`、计数 `progress` 和按对话阶段编号记录的 `choices`。显示当前内容时读取快照中的 `stages[stageId]`。修改或移除剧情定义不改变已接取的分支和奖励。仍须保留能触发旧目标的场景和战斗等外部内容。

到达结局后，存档释放脚本快照，保留标题 `title`、结局文字 `ending`、选择记录和完成时间 `completedAt`。背包不足时保留 `pendingRewards`，腾出空间后可再次领取。成功后改记 `claimedAt`，重复领取返回 `REWARD_ALREADY_CLAIMED`。旧对话请求携带过期的阶段号时返回 `STALE_STORY_STAGE`。网络超时后先重新读取存档，重试同一操作时沿用原版本号。

## 本服二进制消息

以下为[二进制接口](packets.md)使用的本服约定。剧情编号与 `world.quests` 的任务编号各自独立。读取消息使用当前玩家的同一份快照。四种写入均要求最新存档版本，并由对应的剧情操作校验。

| 请求 | 语义 |
| --- | --- |
| `PersonalLineAllDataReq` | 空请求。`locked_personal_line_list` 列出尚缺前置剧情的未接取故事，`quest_param.quest_id` 为首个未满足的前置剧情编号 |
| `GetQuestLackingResourceReq` | `quest_id` 填剧情编号。`_lacking_resource_info` 的 `_focused_parent_quest_id_list` 给出未满足的前置剧情，`lacked_place_list` 给出当前交付尚未到达的区域。材料余量从背包读取 |
| `_AnecdoteGetDataReq` | 空请求。`_anecdote_info_list` 按剧情编号列出状态，0 表示前置未满足，1 可接取，2 进行中，3 已完成待领奖，4 已领奖。`finish_count` 为 0 或 1。协议默认值 0 可能省略 |
| `UnlockPersonalLineReq` | `personal_line_id` 填剧情编号，执行 `story.start`。拒绝重复解锁 |
| `QuestUpdateQuestVarReq` | 只允许在当前对话中选择一个有效选项。调用 `story.choose` 时核对剧情、阶段和选择序号。拒绝累加、批量写入和进度上报 |
| `ItemGivingReq` | `giving_id` 填剧情编号。按 `item_param_list` 或 `item_guid_count_map` 核对清单，执行 `story.deliver`。本服材料堆叠 GUID 为十进制物品编号。列表内编号不可重复，若同时提供两种表示，两者必须一致 |
| `_AnecdoteFinishReq` | `_anecdote_id` 填剧情编号。只调用 `story.claim` 领取已完成剧情的待领奖励。未完成的剧情会被拒绝 |

选择《航标试灯》的第一个选项时，`parent_quest_id` 是剧情编号，`quest_id` 和操作的 `index` 都填当前阶段编号，`value` 填选项编号。`parent_quest_var_seq` 等于该剧情已保存的对话选择数加一。

```json
{"parent_quest_id":1,"quest_id":3,"parent_quest_var_seq":1,"quest_var_op_list":[{"index":3,"value":1}]}
```

交付《桥头的修灯包》所需材料的请求正文如下。

```json
{"giving_id":3,"item_param_list":[{"item_id":101,"count":2},{"item_id":102,"count":1}]}
```

在项目根目录运行 `ctest --test-dir build/native -R '^(stories|story_packets)$' --output-on-failure` 可验证剧情规则和上述消息的往返处理。

## 多人合作与单人交付

完成《长夜巡检》后接取剧情 5《交班之前》。向守灯人选择第一个答复，进入副本 4《双灯守夜》。一位队员激活合作点 401 后，自己和至少一名队友需要各自主动行动，并共同赢得本轮，才能完成这个目标。普通通关仍会给出常规奖励。未参与的队员无法获得合作剧情进度。若想独自完成，选择第二个答复，按剧情提示到区域 71 向接班人交付三件物品 101。两条路线的选择和奖励互斥。

规则加载时 `dungeon.coop` 引用的副本必须定义合作点，也会像 `dungeon.clear` 一样检查剧情和副本之间的循环解锁。
