# 客户端连接与进场诊断

本机已有演示目录时，可用 [join 快速加入](join.md)，自动读取本机端口和分区。

`astaps probe` 用 AstaPS 自带的 C++ 客户端检查从选区、登录到加载场景的完整流程。它使用[本服连接接口](connections.md)和项目内置的 7.3.0 消息描述。`CN` 和 `OS` 是本服配置的分区标签。

**请用独立的本地测试账号。** `probe` 和 `play` 登录成功都会让该账号原有的会话立即失效，包括已打开的玩家中心。即使后续进场失败，旧会话也不会恢复。`probe` 不执行存档写入操作，`play` 中的剧情和战斗动作会写入本服存档。

退出时先关闭游戏连接，再向登录节点撤销会话。只有关闭连接时遇到网络中断，客户端才会向同一个已核验节点再试一次。明确拒绝、会话撤销、战斗和领奖操作都不会被自动重发。

## 运行一次诊断

在第一个终端建立演示实例并启动服务。创建时按提示设置测试密码。若已有运行中的演示实例，可直接使用第二个终端。

```sh
astaps --root native-demo demo local-test
astaps --root native-demo serve
```

在第二个终端运行以下命令，按提示从标准输入提供同一密码。密码不要写在命令行中。

```sh
astaps probe CN local 127.0.0.1 8088 22101 local-test --json
```

参数依次为分区、地区名、调度主机、调度端口、游戏端口、用户名和可选的传输方式。默认使用 `http`。客户端直接访问指定端口，不读取本机的服务配置或数据库。分开运行 `DISPATCH_ONLY` 和 `GAME_ONLY` 时，两端需共享账号数据库，且都应发布所选地区和相同的游戏地址。

明文 HTTP 和 KCP 只接受字面地址 `127.0.0.1`。所有模式均不跟随重定向。请先确认两个端口都由自己启动的 AstaPS 实例监听，发现接口无法验证进程身份。不要输入第三方账号或密码。

要检查 [KCP](kcp.md)，先停止游戏节点，将配置中的 `native.localKcp` 设为 `true` 后重新启动。以下示例用默认的 `OS` 分区，通过游戏端口的 UDP 监听发送五次进场请求。发现、登录、连接管理、快照和退出仍走 HTTP。

```sh
astaps probe OS local 127.0.0.1 8088 22101 local-test kcp --json
```

## 跨设备连接自建节点

在自己的调度与游戏节点启用 [HTTPS](operations.md)，为两个主机分别配置有效的 TLS 证书，或使用覆盖两者的证书。HTTPS 模式下，连接本机 IPv4 监听器时，`localhost` 的套接字地址为 `127.0.0.1`，证书仍须匹配 DNS 名称 `localhost`。客户端验证证书链和主机名，不会回退到明文。可以使用包含 ASCII 字母、数字和连字符的 DNS 主机名或标准点分十进制 IPv4。暂不接受 URL、IPv6 字面地址、尾部点或端口后缀。调度和游戏使用同名主机时可以省略 `--game-host`。

```sh
astaps probe CN east auth.example.test 8443 22443 test-user https --game-host east.example.test --ca-file lab-ca.pem --json
astaps play OS west arena.example.test 8443 22443 test-user https
```

示例域名仅作占位。请填写自己运营或信任的本服节点。两端发布的分区目录都必须把所选地区精确指向指定的游戏主机和端口，传输协议必须为 `https`。程序在提交密码前检查两个节点，拒绝未经配置的跳转。未指定 `--ca-file` 时使用 TLS 库的默认信任来源。私有证书可指定本地 PEM 证书文件，路径相对于 `--root`，默认是当前目录。不要把服务器私钥分发给玩家。

## 交互式任务与战斗

启动同一演示实例后，在另一个终端选择一种方式进入。密码单独输入第一行，等待 `ready`。进场前仍核对两个节点、当前分区、五次进场应答和七帧快照。

```sh
astaps play CN local 127.0.0.1 8088 22101 local-test
astaps play OS local 127.0.0.1 8088 22101 local-test kcp
```

初次游玩可以逐行输入以下命令，完成[剧情](stories.md)「航标试灯」，再打一次[实时遭遇](field.md)「岸边演练」。场景 1 中的引水轮编号为 11，第一场回合战使用角色 7。最后用爆发技能攻击木偶 111。已完成的剧情不能重复领取奖励。

```text
status
needs 3
start 1
enter 1
interact 11
choose 1 3 1 1
fight 1 7
turn basic
turn basic
claim 1
field.start 1 7
field.tick
field.skill burst 111
status
quit
```

| 命令 | 用途 |
| --- | --- |
| `help`、`quit` | 显示命令格式、结束本次会话。标准输入结束也会退出 |
| `reconnect` | 使用当前有效会话重新核对节点、连接、七帧快照和房间 |
| `status`、`sync` | 读取故事状态。遇到版本冲突后，`sync` 才会接纳新版本并恢复写入 |
| `map` | 查看当前场景的可交互实体、商贩报价和解锁车站。场内战斗请用 `scene` |
| `scene` | 读取当前场景实体或场内敌人的位置、生命、警戒和冷却。不会推进战斗或修改存档 |
| `needs 故事` | 查询未完成的前置剧情编号和未到达的区域编号 |
| `start 故事`、`claim 故事` | 开始剧情、领取已经达成的结局奖励 |
| `choose 故事 阶段 序号 选项` | 提交当前对话的一次选择，序号从 1 开始，每次选择成功后加 1 |
| `enter 场景`、`interact 实体` | 进入场景、与范围内的实体交互 |
| `fight 遭遇 角色`、`turn 技能 [目标]` | 回合战。技能可选 `basic`、`flare`、`guard`、`mend`，攻击目标为当波敌人的序号 |
| `field.start 场次 角色`、`field.tick`、`field.retreat` | 开始实时遭遇、按服务器时间推进、撤退 |
| `scene.move X Y Z` | 走到场景内的绝对位置，整数坐标可为负数 |
| `story.spawn 故事 阶段 实体`、`story.despawn 故事 阶段 实体` | 让当前剧情阶段指定的临时实体出现或撤出。仍用 `interact 实体` 交互 |
| `story.review 故事 阶段` | 复核当前可追溯阶段的历史记录。不能提交数量、结果或奖励 |
| `story.continue 故事 阶段` | 确认已经开始的文字过场，由服务器检查最短等待时间 |
| `story.deliver 故事 阶段 物品 数量 [物品 数量 ...]` | 确认本阶段的完整交付清单。物品不可重复，数量必须匹配，成功会扣除材料 |
| `daily.claim`、`shop.buy 商品 数量`、`craft 配方 数量` | 领取当日补给、按商店价格购买、消耗材料制作 |
| `quest.accept 任务`、`quest.claim 任务` | 接取世界任务和领取已完成任务的奖励。世界任务和故事使用独立的编号 |
| `objective.submit 目标 数量 [阶段]` | 提交已核实的目标数量。可传阶段编号，拒绝过期提交 |
| `objective.cancel 任务` | 放弃进行中的分阶段任务。重新接取从头开始，已消耗材料不退还 |
| `trials.enter 试炼`、`trials.turn 技能 [目标]` | 进入或续战试炼，使用本关允许的回合战技能，目标是当波敌人序号 |
| `trials.exit`、`trials.claim 试炼` | 提前退出会消耗本次机会。首胜后另行领取试炼奖励 |
| `field.move X Z` | 走到实时遭遇中相邻的目标格，坐标为场内绝对坐标，Y 固定为 0 |
| `field.focus enter X Z`、`field.focus update X Z`、`field.focus exit` | 进入瞄准、改变方向、退出瞄准。方向向量不能为零 |
| `field.lock 目标` | 锁定可见敌人，目标填 0 时取消 |
| `field.skill 技能 [目标]` | 即时施法。技能可用名字或编号，目标为敌人实体编号 |
| `field.prepare 技能 ...`、`field.change 技能 ...` | 装配一至四个不同技能，或在冷却结束后替换整组。装配后所有施法都受当前列表限制 |
| `field.invoke 技能 序号 [目标]` | 用本次装配的 `nextCast` 确认施法，初始为 1，每次成功调用递增 |
| `field.claim 场次` | 背包放不下奖励时，腾出空间后补领 |

命令每行最多 512 字节。编号和数量使用不带前导零的十进制正整数，取消锁定用 0。输入不支持原始帧、账号切换、任意 API 路径或管理动作。

### 场景剧情与交付

以下示例均在已登录的 `play` 中逐行输入。体验[雨声校准](scenarios.md)时，可在场景 1 的出生点完成交互。已经进入场景时省略第一行。

```text
enter 1
start 4
story.spawn 4 1 31
interact 31
story.spawn 4 2 32
interact 32
story.continue 4 3
claim 4
```

通关故事 1 后，可从场景 1 出生点按以下步骤完成[桥头的修灯包](stories.md)。最后的交付需要两份物品 101 和一份 102。位置不符、材料不足或清单不一致时，原有材料不变。

```text
start 3
scene.move 4 0 0
scene.move 7 0 0
story.deliver 3 1 101 2 102 1
claim 3
```

### 无声航标训练

`beacons.list` 显示本服课目和版本，`beacons.status` 显示当前场次、上次结果、待领取课目、私人槽位和版本。两项查询都不会提交方向。操作规则详见[航标反应训练](beacons.md)。

1. 用 `beacons.start 971 1 practice` 开始练习。正式记分时把 `practice` 换成 `ranked`。静态课目的正式场次在开始时消耗当日机会，取消也不退还。
2. 查看返回的场次号 `runId`、服务端起始秒 `startedAt`、窗口长度 `window` 和各点相对秒数 `offset`。在命中窗口内手动输入 `beacons.tap 场次号 点位号 输入序号 方向`，方向限 `north`、`east`、`south`、`west`。例如第一场练习在起始后第 2 至 4 秒可输入 `beacons.tap 1 1 1 north`。时间、命中和得分由服务端判定。
3. 断线后先 `reconnect`，按提示同步，再查 `beacons.status`。计时不会暂停。若有错过的窗口，点位号从 `index` 起跳过已过期的点，输入序号仍用 `sequence`。所有点完成或时间到后用 `beacons.settle 1` 结算，也可用 `beacons.cancel 1` 放弃。首次正式通过课目 971 后用 `beacons.claim 971` 领奖。将示例场次号 1 替换为自己的 `runId`。

私人练习示例为 `beacons.save 1 0 3 2 2 north 7 west 13 east`。依次填槽号、当前槽版本、窗口秒数、通过所需命中数和三至十二组偏移秒数与方向。客户端按槽号生成固定名称。空白新槽初始版本为 0。若返回课目号 900001、版本 1，可输入 `beacons.start 900001 1 practice`。用 `beacons.delete 1 1` 删除该版本，删除后槽版本仍会递增。改写和删除会重置该私人课目的成绩。

### 手作展厅与家园访问

用本服演示账号依次输入以下命令。进入家园和布置展厅不会打开访问权限。

```text
home.enter
gallery.create 1 981
gallery.avatar 7
gallery.picture 8
gallery.outfit 7 1 9806 9802 9801
gallery.review
```

先检查 `gallery.draft` 中即将展示的编号。只有 `gallery.canPublish=true` 且愿意向已获家园访问授权的好友展示时，才输入 `gallery.publish 1 confirm`。其中 1 是预览中的展厅号。确认只用一次，换厅、写入、重新预览、同步或重连后需再次查看。个人版本冲突时先 `sync`，再 `gallery.review`。已展出的内容见 `gallery.exhibit`，用 `gallery.hide` 一步撤下。**退出编辑用的 `gallery.leave` 会保留展品。**

- 用 `gallery.enter 1` 回到已有展厅。`gallery.template 1 982` 更换当前厅的模板。`gallery.avatar 8` 更换角色并清空穿戴，`gallery.picture 0` 移除画像。
- 穿戴命令按角色号、展厅返回的 `sequence` 和一至四个配件号输入。若下一序号是 2，输入 `gallery.outfit 7 2 clear` 可取下全部配件。已拥有本地收藏卡时可用 `gallery.card 931 9301` 摆放，或 `gallery.card clear` 收起。修改布置或换厅会撤下原展品。

访问沿用[家园访客](visits.md)的好友关系、开放策略、登录状态、屏蔽规则和授权时限。请事先自行在网页中配置。命令行不会修改策略、添加好友或自动申请。两人分别登录本服客户端，保持各自会话在线。

1. 访客主动输入 `visit.request 7001`。若需审批，房主用 `visit.list` 查 `incoming`。假设访客为 7002，访问号为 12，输入 `visit.respond 7002 12 accept` 批准或以 `reject` 拒绝。
2. 访客用 `visit.list` 确认 `outgoing.status` 为 `visiting` 后输入 `visit.layout 7001 12`。输出仅含本次展品的数字编号，未展出时 `exhibit` 为 `null`。
3. 访客可输入 `visit.leave 7001 12` 撤回或离开。房主可用 `visit.kick 7002 12` 结束这次访问。示例中的 UID 和访问号请替换为各自查看到的值。重新登录后旧授权失效。

### 装备顾问

使用 `advisor 7` 查看角色 7 的当前属性 `current`、整套装备的预计属性 `projected`、差值 `delta` 和各槽位变化 `changes`。技能和天赋建议会显示自己的材料成本、条件和可提升数值。查询不会自动换装或消耗材料，详见[装备顾问](advisor.md)。

在新演示存档中，可先输入 `advisor 7`。若返回 `canWear=true` 且 `ids` 恰为 `[2,3]`，输入 `advisor.wear 7 2 3` 确认穿戴整套，再输入 `advisor 7` 验证结果。使用自己的存档时，请按刚才返回的顺序输入完整实例编号，保留无需更换的槽位。

每次确认只允许提交一次。若编号、顺序或角色有误，出现 `ADVISOR_REVIEW_REQUIRED` 时先重新查询。执行写入、`sync` 或 `reconnect` 后也需重新查看。遇到存档冲突时客户端不会重试，请先同步再核对最新建议。每项材料成本最多显示 64 种，超出上限时整份建议不接受确认。

### 查看首领下一招

`battle` 读取当前单人回合战斗，重连后也可以使用。没有进行中的单人战斗时返回 `NO_ACTIVE_COMBAT`。副本用 `room.sync`。两个命令都只读，不会推进回合。若发现个人版本变化，先执行 `sync` 再查看。

`fight 71 7` 与 `room.quick 71` 分别进入单人战斗与私密副本。首领招式在 `combat.enemies` 或 `room.fight.enemies` 中查看。每个存活敌人的 `intent` 可给出下一回合编号 `turn`、当前阶段 `phase`、招式 `kind` 和可选的应对技能 `answer`。示例中首领生命值降至一半后，下一招进入第二阶段。

| 招式 | 单人操作 | 副本操作 |
| --- | --- | --- |
| `slam` 重击 | `turn guard` | `room.turn guard` |
| `sweep` 横扫 | `turn flare 1` | `room.turn flare 1` |
| `shell` 护壳 | `turn basic 1` | `room.turn basic 1` |
| `siphon` 汲取 | `turn mend` | `room.turn mend` |
| `strike` 普通攻击 | 可自行选择，如 `turn basic` | 可自行选择，如 `room.turn basic` |

表里的目标 1 指第一名敌人，其他目标请用对应的 `target`。客户端只展示预告，玩家自行决定行动。体验剧情 11 时，先 `start 11`，再用 `choose 11 1 1 1` 选择单人路线或 `choose 11 1 1 2` 选择副本路线。获胜后若提示需同步，先完成同步，再执行 `story.continue 11 4` 和 `claim 11`。

### 冰灯与信号焰火

在场景 1 的出生点可按以下顺序放置冰灯并发射焰火。材料 101 至少需要两份，若已经领过当日补给，可以略过 `daily.claim`。

```text
daily.claim
enter 1
interact 11
sculpture.select 96 961 off 1
sculpture.build 961 91 2 0 -1 1 90 1
map
fireworks.reform 9511 1 1 1 1
fireworks.reform 9512 3 3 2 1
fireworks.launch 951 1 2 1 9511 9512
map
```

- `sculpture.select 类型 模型 on/off 版本` 选择模型并指定是否允许替换。上例使用 961，关闭替换，规则版本为 1。
- `sculpture.build 模型 图层 X Y Z 图标 朝向 版本 [原实体编号]` 在图层 91 的灯座上建造。朝向只接受 0、90、180、270。替换已有冰灯时，先选择 `on`，再附加原实体的 `entityId`。
- `map` 的 `sculptures` 列出本层冰灯。使用实际的 `entityId` 执行 `sculpture.like 实体编号` 或 `sculpture.remove 实体编号 1`，移除命令最后的 1 是场景编号。
- `fireworks.reform 效果 颜色 高度 尺寸 版本` 调整一个槽位，颜色和高度各有 6 档，尺寸有 3 档。具体可选值由每个槽位的配置决定。
- `fireworks.launch 方案 重复次数 间隔秒数 版本 效果编号 效果编号 …` 按方案顺序提交 2 至 6 个不同效果。上例单轮播放两帧，每帧两秒。发射返回 `frames`、`endsAt` 和下次允许发射的时间 `readyAt`。播放过程中 `map` 的 `fireworks.frame` 显示当前帧，结束后不再显示。

### 本服免费收藏

`draws.list` 查询自己的免费次数和可选藏品，`free` 为真。这里不涉及充值、真实货币或第三方服务。示例中每天可收集 3 件，每件入册时直接获得材料。上限和心愿保底由服务端决定，详见[每日藏品](draws.md)。

在全新的图册中，先查看类型 93、期号 931、候选藏品编号 `cards` 和余量 `left`，再选择 9301 作为心愿。

```text
draws.list
draws.open 93 931
draws.wish 93 931 9301
draws.list
draws.pull 93 931 3 3
draws.history 931
```

`draws.pull` 的四个参数依次为类型、期号、数量、本人当前序号。数量为 1 至 10。示例最后的 3 是第二次查询看到的 `sequence`，实际使用时请按自己的返回值填写。开启心愿、更换心愿和收集成功都会递增序号。用 `draws.wish 93 931 0` 取消心愿，更换或取消时会清空保底进度。

`owned` 按编号统计累计件数。`results` 中的 `isNew` 标记首获，`guaranteed` 标记保底，`items` 列出到账材料。领取命令只展示本次结果。`draws.history 931` 从最近 50 件全局记录中筛选第 931 期。若尚无该期图册，返回 `DRAW_ALBUM_EMPTY`。遇到 `DRAW_STALE` 或未收到写入结果，重新连接后先用 `draws.list` 和 `draws.history` 核对序号和历史。客户端不会重放请求。

### 集市、体力和回归任务

`exchange.list` 每页最多显示 10 件商品，收到 `next` 后可用 `exchange.list 游标` 继续查看。每件商品列出单件材料成本 `cost`、消耗体力 `energy`、所得物品 `items`、累计限额 `stock` 和每日限额 `dailyLimit`。客户端按商品编号排序，单个材料清单最多展示 64 种，超出时拒绝展示不完整的报价。货单的开放起止时间是服务器 Unix 秒。

新档案可执行以下步骤。若当天已领补给且有足够的材料 101，可略过 `daily.claim`。

```text
daily.claim
exchange.list
exchange.buy 911 2 1 0
exchange.refill
exchange.buy 912 1 1 0
exchange.list
```

`exchange.buy` 的四个参数依次为商品编号、数量、货单版本 `exchange.version`、本人该商品此前累计购买量 `purchased`。与个人存档版本分别核对。遇到 `EXCHANGE_STALE` 请重新查价并核对数量。示例中先花 2 点体力和两份材料 101 换两份 109，再消耗两份 101 补充 4 点体力，最后用 2 点体力和一份 109 换两份 106。

`savedEnergy` 是上次成功操作时的体力，首次操作前显示初始体力。`savedAt` 为保存时间，`recoveredAt` 为恢复计时起点，`seconds` 为每点恢复间隔，`capacity` 为上限。`period`、`bought` 和 `refilled` 反映上次记录的结算日、该日购买量和补给状态。只读列表不会刷新存档，实际恢复和换日由服务器在下一次操作时结算。

若触发回归任务，`returning` 中可查看目标和进度。在有效期内达标后执行 `exchange.claim 任务编号 开始时间`，两个参数取自 `missionId` 和 `startAt`。同一轮只能领取一次。详见[集市与补给](exchange.md)。

### 分阶段任务与试炼

在新的演示存档中体验[出航检查](objectives.md)。领取过当天补给可略过 `daily.claim`。订单的 `pending` 是本阶段可提交的数量，`submitted` 是已提交数量。购买、制作和两次战斗必须发生在对应阶段，不能直接填报完成情况。

```text
quest.accept 3
daily.claim
shop.buy 12 2
craft 22 1
objective.submit 301 2 1
objective.submit 302 1 1
enter 1
field.start 1 7
field.skill burst 111
fight 1 7
turn basic
turn basic
objective.submit 303 1 2
objective.submit 304 1 2
quest.claim 3
```

[试炼](trials.md) 301 使用临时角色。必须使用一次防御并在三回合内胜利。若只打倒敌人而未使用指定技能，结果为 `objective`，没有首胜奖励。

```text
trials.enter 301
trials.turn guard
trials.turn basic
trials.turn basic
trials.claim 301
```

### 场内移动与施法

[实时遭遇](field.md)中编号 1 至 6 依次为 `strike`、`burst`、`guard`、`mend`、`bolt`、`dash`。只有 1、2、5 接受可选目标。飞弹沿单轴飞行，突进要求事先沿单轴瞄准且连续两格可通行。走路或突进会消耗当秒移动机会。

从场景 1 的出生点开始，尝试装配、锁定、发射。最后一行在发射两秒后执行，服务器会结算飞行与碰撞。

```text
field.start 1 7
field.prepare strike guard bolt dash
field.lock 111
field.invoke 5 1
field.tick
```

在另一场遭遇中可以用 `field.focus enter 0 -1` 朝负 Z 方向瞄准，然后 `field.skill dash` 突进两格。未装配时可直接用 `field.skill`。

每个事件独占一行 JSON。故事状态 `locked`、`available`、`active`、`completed`、`claimed` 分别表示未解锁、可开始、进行中、待领奖和已领奖。部分场景与战斗操作会返回 `stages`（进行中故事的阶段编号）以及 `combat`、`field` 或 `trials` 的战斗结果。任务指令返回 `quest` 状态，分阶段目标见 `objectives`。看每条命令的 `ok` 判断本次操作是否成功。最后的 `session.ok`（即 `event=session` 行的 `ok`）表示会话流程和清理成功，`rejected` 另计被拒绝的指令数。

### 查看当前场景

进入场景后输入 `scene`，读取[场景与战斗快照](scene-sync.md)。普通场景的 `sceneFrames` 为 3，`entities` 按当前实体编号索引。设备的 `templateId` 可以不同于实体编号。交互时用实体编号。没有进入场景会返回 `NO_ACTIVE_SCENE`，可继续输入 `enter 1` 后重试。

场内战斗会收到 6 帧，只显示存活敌人。`position` 是场内局部坐标，`path` 表示是否有路径接近玩家。`threat` 中的 `chase`、`range`、`windup` 分别表示追击、进入攻击范围和正在蓄力。`attackIn` 和 `moveIn` 是攻击与移动冷却的剩余秒数，蓄力时的 `strikeIn` 表示距离落点判定的秒数。

`scene` 可以在重连后使用。连续查看不会推进场内时钟，需要结算已过去的时间时使用 `field.tick`。客户端核对单一玩家身份、帧时间、实体集合与存档版本后才显示完整结果。读取失败时不会展示部分实体，版本变化仍需 `sync`。即使选用 KCP，快照也通过游戏节点的 HTTP 接口读取。HTTPS 模式全程校验证书和主机名。

### 查看地图、换线和复核故事

进入场景后可输入 `map`，只读查询游戏节点的 `/api/v1/connect/map`。客户端核对 UID、个人版本、坐标和站点线路，只在所有检查通过后显示结果。`entityCount`、`deviceCount` 是可见总数，`interactions`、`controls` 分别列出当前可用的实体和设备编号，`offers` 显示附近可以报价的商品、版本和要价。实时战斗中会返回 `FIELD_IN_PROGRESS`，可改用 `scene` 查看战况。

用尚未到过支线的新演示账号体验[轨道交通](transit.md)。下列命令依次从观测站 811 到货场 812，换乘支线到远堤 815。先看地图中的 `transit.layers`、`tracks`、`stations`，带 `here: true` 的站点在脚下。解锁支线 92 后再次查看地图可以看到新的车站。

```text
enter 1
start 9
map
transit.call 81 811
transit.ride 811 812
transit.layer 92
map
transit.call 82 812
transit.ride 812 815
map
story.review 9 2
claim 9
```

- `transit.call 线路 [站号]` 在当前站点召车并上车。指定站号时必须和当前位置相符。两条线路的换乘站相同时可以直接召另一辆车。
- `transit.layer 图层` 切换已解锁的地图图层，角色与车辆都不移动。`transit.ride 起点 终点` 只指定两端，途经站由服务端计算。换车不会清除冷却，若返回 `VEHICLE_COOLDOWN`，可在地图中比较服务器 Unix 秒 `at` 和最早发车时间 `transit.readyAt`，到时再输入乘车命令。
- 由 812 一次乘到 815 会经过 814，故事 9 先到阶段 2。`story.review 9 2` 复核已记录的 815 到达事实。条件未满足返回 `STORY_HISTORY_PENDING`，非追溯阶段返回 `NOT_STORY_HISTORY`。已完成的阶段不会因重复复核发奖。
- `transit.leave 实体号` 下车，`transit.dismiss 实体号` 收车。使用最近召车结果中的 `transit.entityId`。换线后车辆实体号可能变化。

### 两个终端组队

用两个不同的测试账号启动 `astaps play`。两个账号要在同一实例中拥有参战角色。下面假设房主和队员都拥有角色 7，队员的 UID 为 7002。输入 `room.sync` 可在 `selfUid` 查看本人的 UID。示例中的房间号 1 请换成第一步返回的 `room.id`。每行按顺序执行，分行的命令要逐条输入。

| 步骤 | 房主 | 队员 |
| --- | --- | --- |
| 1 | `room.create 4 7 approval` | |
| 2 | | `room.sync`、`room.apply 1` |
| 3 | `room.sync`，确认申请人后输入 `room.respond 7002 accept` | |
| 4 | | `room.sync`，确认 `invited` 后输入 `room.join 1 7`、`room.ready on` |
| 5 | `room.sync`、`room.ready on`、`room.start` | |
| 6 | `room.startCoop 401`、`room.handoff 7002` | |
| 7 | | `room.sync`、`room.turn basic 1` |
| 8 | `room.sync`、`room.turn basic` | |

按 `room.turnUid` 轮流行动，每次接手先 `room.sync`，查看队员血量、技能冷却、剩余敌人和行动截止时间 `turnDeadline`。目标编号从 1 开始，不指定目标时由服务端选取存活敌人。演示副本 4 的合作奖励需要至少两人亲自行动并通关，单纯交接或超时防御不计贡献。输入 `quit` 会断开客户端并撤销登录，保留房间席位。换终端或重启服务后重新登录，先 `room.sync` 恢复房间。查询不会续期，战斗计时也不会因断线暂停。

| 命令 | 作用 |
| --- | --- |
| `room.quick 副本` | 用自己的当前出战角色直接开启私密单人副本。可用 `room.quick 3` 体验复活点，多人副本仍需组队 |
| `room.sync [游标]` | 查看当前房间。没有入队时列出至多 50 个可见大厅，下一页使用上次返回的 `next`。只允许向当前页列出的房间申请、撤回或加入 |
| `room.create 副本 角色 [private/public/approval]`、`room.match 副本 角色` | 默认私密，`public` 可直接加入，`approval` 需要邀请。快速匹配只使用可直接加入的公开房间，找不到会创建一个 |
| `room.apply 房间`、`room.withdraw 房间`、`room.respond UID accept/reject` | 申请、撤回和审批。批准只产生邀请，队员自己执行 `room.join 房间 角色` |
| `room.invite UID`、`room.cancelInvite UID`、`room.kick UID`、`room.leave` | 发出或取消邀请、非战斗期间移出成员、本人离队。战斗中离队会放弃本轮 |
| `room.ready on/off [角色]`、`room.start`、`room.restart` | 准备或取消，所有人准备好后房主开战，结算后房主可返回大厅再准备 |
| `room.turn basic/flare [目标]`、`room.turn guard/mend`、`room.skip` | 仅当前行动者可选技能。到达截止时间后，任一队员可以代为防御 |
| `room.aid` | 倒地且具备救援条件时向队友求援。成员的 `rescueRequestedAt` 表示求援时间。每次倒地只能发出一次，救起后清除 |
| `room.align 步骤 位置`、`room.resolve 步骤` | 按当前提示选位，或在截止后结算超时。步骤为 1 至 8，位置为 1 至 4。选位无需等待自己的战斗回合 |
| `room.startCoop 点位`、`room.handoff UID`、`room.rescue UID` | 开启合作点、将当前回合交给存活队友、救起一位倒地队友。查看 `room.coop` 了解贡献者和剩余救援次数 |
| `room.relay 点位`、`room.bindRevive 点位`、`room.revive` | 激活中继、本人预先绑定复活点、倒地后消耗一次额度自救。副本 3 首关可绑定 301，第二关先激活 303 再绑定 302。全灭时注意 `rescueUntil` |
| `dungeon.claim 副本` | 背包满时奖励会暂存。腾出空间并同步后补领，重复领取返回 `REWARD_NOT_READY` |

可在入队前各自执行 `start 10`，接取要求全队参与并答对三题的剧情。副本 5 可由两人分别执行 `room.match 5 7` 组队，准备后由房主开战。出现 `room.raid.prompt` 时先解谜。查看 `required` 中需要选位的存活队员、`choices` 中已选位置和 `deadline` 截止时间。第一题 `spread` 要求各选不同位置，可由一人执行 `room.align 1 1`，另一人先 `room.sync` 再执行 `room.align 1 2`。第二波的 `focus` 要求全选 `target`，两人依次同步并执行 `room.align 2 2`。下一关的第三题再次分散。每题每人限选一次，同时提交遇到 `ROOM_CONFLICT` 时先 `room.sync` 并核对步骤和已选位置，再自行决定是否提交。

所有人选好后，服务端立即判定，`last` 记录本题结果。超时后必须显式执行 `room.resolve 步骤`，该题计为失败。成功得到 `exposed`，失败得到 `pressure`，持续回合数见 `effect.turnsLeft`。`cursor` 是已结算题数，`cleared` 是其中成功的题数。三次对位都成功、每次均全员参与（`fullTeam`）并最终通关后，双方先后执行 `room.sync` 和 `sync`，确认剧情 10 已完成后可用 `claim 10` 领取故事奖励。

在公开多人副本战斗期间主动离开，可能进入公开匹配冷却。执行 `room.sync` 查看 `publicCooldown.dungeonId` 和 `publicCooldown.expiresAt`。当前大厅的 `public` 可区分公开房间和私密邀请。冷却期间仍可接受私密邀请或用 `room.quick` 开始单人副本。

[房间](dungeons.md)使用游戏节点的 `/api/v1/dungeons`，只显示必要的数字、状态与固定标签，不显示房间聊天、账号名或令牌。客户端自动使用最近一次可见的房间版本 `room.version`。遇到 `ROOM_CONFLICT` 或 `roomSyncRequired: true` 时，请先 `room.sync`，确认当前房间和行动者，再决定是否重新输入命令。客户端不会自动重放。战斗中不能同时开始个人遭遇，遇到 `ROOM_BATTLE_ACTIVE` 时先查看当前副本。

事件最外层的 `version` 是个人存档版本。房间通关会给所有成员结算。首次看到本轮 `cleared` 时会提示 `syncRequired: true`，每位成员各自输入 `sync` 后才能继续写入。个人存档同步和房间同步相互独立。

### 单人换人与灯台

[灯台](resonance.md)和 [议价](bargains.md)使用个人存档。新演示账号可在场景 1 完成下列流程。每行单独输入，最后两次脉冲间隔 1 到 5 秒。

```text
enter 1
bargains.offer 81 1 1
bargains.offer 81 5 1
start 8
team.switch 7
resonance.attune 1 91
team.switch 8
resonance.attune 1 92
field.start 3 7 party
field.pulse
field.switch 8
field.pulse
claim 8
```

`bargains.offer 商品 报价 商品版本` 会立即提交报价，成交时立即扣款交货。示例中的商品版本为 1。第一次报价 1 时看 `bargain.quote`，第二次报价 5 后看 `bargain.paid`。若收到 `BARGAIN_TERMS_CHANGED`，先核对当前条款，不要盲目加价。

`team.switch` 切换场外角色。`resonance.attune 场景 灯台` 将当前角色绑定到灯台。`field.start 遭遇 角色 party` 携带当前小队，战斗内用 `field.switch 角色` 换人。查看 `field.avatarId`、`field.bench` 与 `field.lastPulse` 确认前台角色、后备血量和最近脉冲。只有触发连锁并获胜后才能完成故事 8，错过时机可继续战斗或撤退重试。

### 断线后继续

连接空闲过久或服务重启时，保留当前 `astaps play` 窗口。等待原节点就绪后输入 `reconnect`。无需再次输入密码。如果窗口已退出，请重新启动客户端并正常登录。

- 客户端在每条操作前检查场景连接。检查阶段返回 `CONNECTION_REQUIRED`、`NODE_UNAVAILABLE` 或 `TRANSPORT_FAILED` 时，操作尚未发出。出现 `reconnectRequired: true` 后可使用 `help`、`reconnect`、`quit`，其他操作会被拒绝。若检查时节点仍不可达，稍后可以再手动重连。
- `reconnect` 会重新核对调度和游戏节点、地区、分区、传输方式、入口能力和本次登录的账号。仍处于就绪状态时返回 `reconnect: resumed`。当服务明确报告场景连接已失效时，客户端使用当前会话重新执行进场流程，成功后返回 `reconnect: rebuilt`。两种情况都会校验七帧快照、本人的存档版本以及最新房间或大厅。
- 重连不会替你确认存档和房间的变化。若 `syncRequired` 为真，先输入 `sync`。若 `roomSyncRequired` 为真，先输入 `room.sync`。两项都为真时两条命令都要输入。确认进度和当前行动者后，再决定是否重新输入先前的操作。
- 重连不会保存密码、重新登录或延长会话期限。账号已在另一端登录、会话过期或已撤销时，客户端会退出。节点或分区不符时，也不会向未通过校验的节点发送清理请求。此时请核实原节点地址，在原实例重新登录以替换旧会话。

例如已经组队的玩家可以在服务重启后逐行检查以下状态。请根据实际战斗状态选择下一步。

```text
reconnect
sync
room.sync
status
```

如果先前的写入已经发出但应答丢失，客户端会结束本次会话。请重新登录后先查存档和房间，避免重复提交。输入结束和 `quit` 都会尝试关闭连接并撤销本次登录。

### 版本和传输

客户端从快照的 `ETag` 读取个人存档版本，写入时自动使用 HTTP `If-Match` 或 KCP 版本字段。`status`、`sync`、`needs`、`start`、`choose`、`claim` 经本服 Protobuf 处理器执行，每次主请求后用 `_AnecdoteGetDataReq` 读取进度。KCP 模式用一条 XK02 会话完成五次进场，上述每条二进制命令再用一条 XK02 会话顺序发送两帧，避免等待用户输入时触发短连接的空闲超时。所有命令沿用同一个登录会话。房间命令和个人动作分别使用房间接口和本服 JSON 动作接口。HTTPS 模式下仍使用验证证书的加密通道，KCP 模式下 JSON 走本机 HTTP。

遇到 `CONFLICT` 或两帧之间存档发生变化的 `VERSION_CHANGED` 时，后续写入返回 `SYNC_REQUIRED`。请执行 `sync` 检查现状，再决定要不要操作。客户端不会自动重放写入。若出现传输中断、`FOLLOWUP_FAILED` 或无法校验响应，写入可能已经提交，客户端会退出并尝试清理。再登录前先核对存档。

## 读取诊断结果

成功时退出码为 0。第一条诊断命令的输出如下。

```json
{
  "application": "io.xiaohua.astaps",
  "connectionClosed": true,
  "edition": "CN",
  "ok": true,
  "packets": 6,
  "phase": "ready",
  "sessionRevoked": true,
  "snapshotFrames": 7,
  "transport": "http"
}
```

客户端优先使用[二进制入口](connections.md#二进制入口)，核对一次选区取票和五次进场应答的消息类型、序号、玩家身份和进场编号。KCP 模式先单独取票，再在一个会话中完成剩余五步。两个节点都没有发布 `binaryEntry` 时，客户端兼容早期版本的 JSON 选区，`packets` 为 5。能力不一致或二进制进场失败时不会切换流程重试。确认阶段达到 `ready` 后，它逐帧解码七条初始化通知，检查顺序、时间戳及到达场景的玩家和进场编号。最后先在游戏节点关闭连接，再在调度节点撤销会话。报告不含账号、密码、令牌、存档或原始响应。

诊断失败时退出码为 1，查看 `stage` 和 `error` 定位问题。

| 阶段 | 检查项 |
| --- | --- |
| `input` | 明文地址必须为 `127.0.0.1`。HTTPS 需要合法主机名或 IPv4，两个端口均须在 1 到 65535 之间。 |
| `discovery` | 检查两个节点是否就绪、分区与地区是否匹配、公布的游戏地址及端口是否正确。若出现 `KCP_UNAVAILABLE`，检查游戏节点的 KCP 开关。此阶段尚未发送密码。 |
| `login` | 检查测试账号、密码和调度端口。 |
| `connect` | 分服时若收到 `UNAUTHORIZED`，检查两端是否使用同一数据库。 |
| `handshake`、`ready`、`snapshot` | 核对协议版本、进场流程和初始化数据。使用 KCP 时也要检查本机 UDP 监听。 |
| `cleanup` | 进场验证通过，但关闭连接或撤销会话未获确认。 |

取得有效令牌后，即使中途出错，客户端也会尝试撤销会话。若清理同时失败，报告保留原来的失败阶段，另用 `connectionClosed` 和 `sessionRevoked` 标明已尝试的清理结果。若进程被中断或登录响应丢失，客户端可能无法撤销新会话。可重新登录该测试账号后退出，使先前的令牌失效。

在项目根目录运行 `ctest --test-dir build/native -R '^(probe|play_rooms|reconnect)$' --output-on-failure` 可用临时实例复测。
