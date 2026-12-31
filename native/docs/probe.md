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

在自己的调度与游戏节点启用 [HTTPS](operations.md)，为两个主机分别配置有效的 TLS 证书，或使用覆盖两者的证书。客户端验证证书链和主机名，不会回退到明文。可以使用包含 ASCII 字母、数字和连字符的 DNS 主机名或标准点分十进制 IPv4。暂不接受 URL、IPv6 字面地址、尾部点或端口后缀。调度和游戏使用同名主机时可以省略 `--game-host`。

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
| `needs 故事` | 查询未完成的前置剧情编号和未到达的区域编号 |
| `start 故事`、`claim 故事` | 开始剧情、领取已经达成的结局奖励 |
| `choose 故事 阶段 序号 选项` | 提交当前对话的一次选择，序号从 1 开始，每次选择成功后加 1 |
| `enter 场景`、`interact 实体` | 进入场景、与范围内的实体交互 |
| `fight 遭遇 角色`、`turn 技能 [目标]` | 回合战。技能可选 `basic`、`flare`、`guard`、`mend`，攻击目标为当波敌人的序号 |
| `field.start 场次 角色`、`field.tick`、`field.retreat` | 开始实时遭遇、按服务器时间推进、撤退 |
| `field.skill 技能 [目标]` | 实时技能可选 `strike`、`burst`、`guard`、`mend`，攻击目标为实体编号 |

命令每行最多 512 字节，编号使用十进制正整数。技能中的防御和治疗不接受目标。输入不支持原始帧、账号切换、任意 API 路径或管理动作。

每个事件独占一行 JSON。故事状态 `locked`、`available`、`active`、`completed`、`claimed` 分别表示未解锁、可开始、进行中、待领奖和已领奖。部分场景与战斗操作会返回 `stages`（进行中故事的阶段编号）以及 `combat` 或 `field` 的战斗结果。看每条命令的 `ok` 判断本次操作是否成功。最后的 `session.ok`（即 `event=session` 行的 `ok`）表示会话流程和清理成功，`rejected` 另计被拒绝的指令数。

### 版本和传输

客户端从快照的 `ETag` 读取个人存档版本，写入时自动使用 HTTP `If-Match` 或 KCP 版本字段。剧情命令经本服 Protobuf 处理器执行，每次主请求后用 `_AnecdoteGetDataReq` 读取进度。KCP 模式用一条 XK02 会话完成五次进场，每条剧情命令再用一条 XK02 会话顺序发送两帧，避免等待用户输入时触发短连接的空闲超时。所有命令沿用同一个登录会话。场景、回合战和实时遭遇命令走本服 HTTP 动作接口。

遇到 `CONFLICT` 或两帧之间存档发生变化的 `VERSION_CHANGED` 时，后续写入返回 `SYNC_REQUIRED`。请执行 `sync` 检查现状，再决定要不要操作。客户端不会自动重放写入。若出现传输中断、`FOLLOWUP_FAILED` 或无法校验响应，写入可能已经提交，客户端会退出并尝试清理。再登录前先核对存档。

## 读取诊断结果

成功时退出码为 0。第一条诊断命令的输出如下。

```json
{
  "application": "io.xiaohua.astaps",
  "connectionClosed": true,
  "edition": "CN",
  "ok": true,
  "packets": 5,
  "phase": "ready",
  "sessionRevoked": true,
  "snapshotFrames": 7,
  "transport": "http"
}
```

客户端核对五次应答的消息类型、序号、玩家身份和进场编号。确认阶段达到 `ready` 后，它逐帧解码七条初始化通知，检查顺序、时间戳及到达场景的玩家和进场编号。最后先在游戏节点关闭连接，再在调度节点撤销会话。报告不含账号、密码、令牌、存档或原始响应。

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
