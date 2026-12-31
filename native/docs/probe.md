# 本机登录与进场诊断

`astaps probe` 用 AstaPS 自带的 C++ 客户端检查从选区、登录到加载场景的完整流程。它使用[本服连接接口](connections.md)和项目内置的 7.3.0 消息描述。`CN` 和 `OS` 是本服配置的分区标签。

**请用独立的本地测试账号。** 登录成功会让该账号原有的会话立即失效，包括已打开的玩家中心。即使后续进场失败，旧会话也不会恢复。诊断不执行存档写入操作。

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

参数依次为分区、地区名、回环地址、调度端口、游戏端口、用户名和可选的传输方式。默认使用 `http`。客户端直接访问指定端口，不读取本机的服务配置或数据库。分开运行 `DISPATCH_ONLY` 和 `GAME_ONLY` 时，两端需共享账号数据库，且都应发布所选地区和相同的游戏地址。

只接受字面地址 `127.0.0.1`，不解析主机名，不跟随重定向。诊断只支持明文 HTTP 和本机 KCP。请先确认两个端口都由自己启动的 AstaPS 实例监听，发现接口无法验证进程身份。不要输入第三方账号或密码。

要检查 [KCP](kcp.md)，先停止游戏节点，将配置中的 `native.localKcp` 设为 `true` 后重新启动。以下示例用默认的 `OS` 分区，通过游戏端口的 UDP 监听发送五次进场请求。发现、登录、连接管理、快照和退出仍走 HTTP。

```sh
astaps probe OS local 127.0.0.1 8088 22101 local-test kcp --json
```

## 读取结果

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
| `input` | 地址必须是 `127.0.0.1`，两个端口均须在 1 到 65535 之间。 |
| `discovery` | 检查两个节点是否就绪、分区与地区是否匹配、公布的游戏地址及端口是否正确。若出现 `KCP_UNAVAILABLE`，检查游戏节点的 KCP 开关。此阶段尚未发送密码。 |
| `login` | 检查测试账号、密码和调度端口。 |
| `connect` | 分服时若收到 `UNAUTHORIZED`，检查两端是否使用同一数据库。 |
| `handshake`、`ready`、`snapshot` | 核对协议版本、进场流程和初始化数据。使用 KCP 时也要检查本机 UDP 监听。 |
| `cleanup` | 进场验证通过，但关闭连接或撤销会话未获确认。 |

取得有效令牌后，即使中途出错，客户端也会尝试撤销会话。若清理同时失败，报告保留原来的失败阶段，另用 `connectionClosed` 和 `sessionRevoked` 标明已尝试的清理结果。若进程被中断或登录响应丢失，客户端可能无法撤销新会话。可重新登录该测试账号后退出，使先前的令牌失效。

在项目根目录运行 `ctest --test-dir build/native -R '^probe$' --output-on-failure` 可用临时实例复测。
