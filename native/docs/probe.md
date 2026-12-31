# 客户端连接与进场诊断

`astaps probe` 用 AstaPS 自带的 C++ 客户端检查从选区、登录到加载场景的完整流程。它使用[本服连接接口](connections.md)和项目内置的 7.3.0 消息描述。`CN` 和 `OS` 是本服配置的分区标签。

**请用独立的本地测试账号。** `probe` 和 `play` 登录成功都会让该账号原有的会话立即失效，包括已打开的玩家中心。即使后续进场失败，旧会话也不会恢复。`probe` 不执行存档写入操作，`play` 中的剧情和战斗动作会写入本服存档。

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
| `status`、`sync` | 读取故事状态。遇到版本冲突后，`sync` 才会接纳新版本并恢复写入 |
| `scene` | 读取当前场景实体或场内敌人的位置、生命、警戒和冷却。不会推进战斗或修改存档 |
| `needs 故事` | 查询未完成的前置剧情编号和未到达的区域编号 |
| `start 故事`、`claim 故事` | 开始剧情、领取已经达成的结局奖励 |
| `choose 故事 阶段 序号 选项` | 提交当前对话的一次选择，序号从 1 开始，每次选择成功后加 1 |
| `enter 场景`、`interact 实体` | 进入场景、与范围内的实体交互 |
| `fight 遭遇 角色`、`turn 技能 [目标]` | 回合战。技能可选 `basic`、`flare`、`guard`、`mend`，攻击目标为当波敌人的序号 |
| `field.start 场次 角色`、`field.tick`、`field.retreat` | 开始实时遭遇、按服务器时间推进、撤退 |
| `scene.move X Y Z` | 走到场景内的绝对位置，整数坐标可为负数 |
| `story.spawn 故事 阶段 实体`、`story.despawn 故事 阶段 实体` | 让当前剧情阶段指定的临时实体出现或撤出。仍用 `interact 实体` 交互 |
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

### 版本和传输

客户端从快照的 `ETag` 读取个人存档版本，写入时自动使用 HTTP `If-Match` 或 KCP 版本字段。`status`、`sync`、`needs`、`start`、`choose`、`claim` 经本服 Protobuf 处理器执行，每次主请求后用 `_AnecdoteGetDataReq` 读取进度。KCP 模式用一条 XK02 会话完成五次进场，上述每条二进制命令再用一条 XK02 会话顺序发送两帧，避免等待用户输入时触发短连接的空闲超时。所有命令沿用同一个登录会话。其他写入操作，包括 `story.*`，使用本服 JSON 动作接口。HTTPS 模式下仍使用验证证书的加密通道，KCP 模式下 JSON 走本机 HTTP。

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

在项目根目录运行 `ctest --test-dir build/native -R '^probe$' --output-on-failure` 可用临时实例复测。
