# 用目录加入本机服务器

`join` 适用于已启动的本服实例。新建演示时，在第一个终端执行以下命令。若已有演示目录，略过第一行。

```sh
astaps --root demo-dir demo local-user
astaps --root demo-dir serve
```

在另一个终端用同一个目录加入，等提示后输入创建账号时的密码。

```sh
astaps --root demo-dir join CN local-user
```

如需验证 OS 分区，先用 `quit` 正常退出，再执行以下命令。重新登录会撤销同一账号的上一个会话。

```sh
astaps --root demo-dir join OS local-user
```

进入后输入 `help` 查看命令，`status` 查看剧情，`reconnect` 恢复当前已登录的连接。新建的演示角色可用 `start 1`、`enter 1`、`interact 11` 体验开场。完整操作见[交互客户端](probe.md)。密码只从标准输入读取，不要放到命令行里。

## 选区与端口

- 必须明确给出 `--root`。默认使用目录内的 `config.json`，可通过 `--config` 指定其他配置文件。客户端只读取配置，不启动服务、不创建数据库，也不读取服务端私钥。
- `join` 只选当前分区中地址为本机且端口与本地游戏监听端口一致的地区。优先使用名为 `local` 的本机地区，否则选择唯一可用的本机地区。若有多个候选，使用 `astaps --root demo-dir join OS local-user west` 明确选择地区。地区名区分大小写。
- 支持本机单进程及分别运行的调度、游戏节点。两个监听地址都必须允许本机通过 IPv4 连接，调度访问端口应为 0 或与调度监听端口相同。客户端还会核对两个节点实时发布的地区与端口。
- HTTP 只允许 `127.0.0.1`。开启加密时强制使用 HTTPS，可使用 `127.0.0.1` 或 `localhost`。后者仍固定连接到 IPv4 回环地址，并按 `localhost` 校验证书。默认使用系统信任库。使用私有签发机构时，可加 `--ca-file roots.pem` 明确提供受信任证书。证书不受信任、主机名不匹配或任一节点不支持 HTTPS 时连接会失败。
- `join` 不接受 `--game-host` 和 `--mode`。需要手工指定地址、使用本机 KCP 或从另一台设备连接受信任的 HTTPS 实例时，请使用 `play`。

## 常见错误

| 错误 | 检查项 |
| --- | --- |
| `JOIN_CONFIG_REQUIRED` | 找不到配置文件，请检查目录和文件名 |
| `REGION_UNAVAILABLE` | 本服未发布该分区或指定地区 |
| `JOIN_REGION_REQUIRED` | 在用户名后追加本机地区名 |
| `JOIN_REGION_NOT_LOCAL` | 游戏地址不属于允许的本机地址，或地区端口与游戏监听端口不一致 |
| `JOIN_BIND_NOT_LOCAL`、`JOIN_DISPATCH_NOT_LOCAL` | 检查监听地址、调度访问地址和端口 |
| `JOIN_CA_REQUIRED`、`JOIN_TLS_REQUIRED` | 检查证书文件路径和本服是否已启用 HTTPS |
| `TRANSPORT_FAILED` | 检查两个节点是否已启动、证书链和证书名称是否匹配 |
