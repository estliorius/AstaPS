# 运维与 API

本页假设已按[快速开始](../README.md)创建 `native-run`，并将 `astaps` 加到 PATH 中。所有相对路径以 `--root` 为基准，默认是当前工作目录。线上部署建议指定绝对路径，使用独立的非特权账号和权限为 `0700` 的数据目录。

## 配置和启动

`--init-config` 创建版本 18 的原生配置，目标已存在时失败。新配置只包含原生服务端会读取的 `native`、`account.maxPlayer`、`server` 和版本号，默认连接本机 SQLite。它不生成旧版调度密钥，不读取旧版 MongoDB 主机环境变量。`--plan` 显示启动阶段，`--doctor` 离线核对配置、规则和路径。两者均不会启动监听或创建数据库。旧版配置可以离线检查，只有带 `native` 配置段的文件能用于启动原生服务。

```sh
astaps --root native-run --config=native.json --import-config=/private/original/config.json
astaps --root native-run --config=native.json --doctor --json
astaps --root native-run --config=native.json --plan
```

导入保留扩展字段，目标文件可能含旧连接串或密钥。请不要提交或分享该文件。核对绑定地址、TLS、运行模式和对外公布的地址。Java 密钥库与原生 PEM 文件格式不同。导入配置不会连接 MongoDB，也不会自动迁移存档。

| 运行方式 | 默认监听 | 职责 |
| --- | --- | --- |
| `--mode=HYBRID` | 127.0.0.1 的 8088 和 22101 | 8088 可访问全部路由，22101 可访问玩家、协议和监控路由 |
| `--mode=DISPATCH_ONLY` 或 `-dispatch` | 127.0.0.1 的 8088 | 区域、登录、注册、会话和监控 |
| `--mode=GAME_ONLY` 或 `-game` | 127.0.0.1 的 22101 | 接受调度节点签发的令牌，提供玩家、协议和监控路由 |

分服时，在同一台主机上以相同用户启动两个进程，使用同一份本地 SQLite 文件。不要通过网络文件系统或多个容器副本共享 SQLite。必须使用独立主机时，应先引入专门的数据库服务和跨节点会话层。

| 配置字段 | 默认值与行为 |
| --- | --- |
| `server.runMode` | HYBRID。命令行模式只覆盖本次运行 |
| `server.http`、`server.game` | `bindAddress`、`bindPort` 控制监听。`server.dispatch.regions` 和游戏节点的 `accessAddress`、`accessPort` 用于公布地址 |
| `native.database` | `astaps.sqlite3`。父目录必须存在，数据库应只允许服务用户读写 |
| `native.rules` | 默认无规则。可指定一份 JSON 或含唯一 `rules.json` 的 ZIP，重启生效。无配置时不会开放可获利的交易 |
| `native.workers`、`native.queueSize` | 每个 HTTP 监听器默认 4 个工作线程和 64 个等待位置。范围分别为 1–64 和 1–1024。队列满时拒绝连接 |
| `account.maxPlayer` | -1 表示不限。按未过期会话数计算，每个账号最多保留一个会话 |
| `native.sessionHours` | 24 小时，允许 1–720 小时。重新登录会撤销旧会话 |
| `native.playerConsole` | 新建配置及容器示例开启，导入或已有配置缺少该字段时保持关闭。只在 HYBRID 的 HTTP 端口提供 |
| `native.allowRegistration` | 默认 false。建议管理员在本机开户 |
| `native.metrics` | 默认 false。可用 `--metrics` 为本次运行开启，仅允许本机直连访问 |
| `native.localKcp` | 默认 false。启用后额外监听游戏节点同端口的回环 UDP，见[传输格式](kcp.md) |
| `server.game.watchdog` | 默认每 10 秒检查数据库。定时重启默认关闭，启用后到期退出并返回 75，需进程管理器重新启动 |

两个 TCP 监听器共用 TLS 设置。将 `server.http.encryption.useEncryption` 设为 true，同时设置 `native.tlsCertificate` 和 `native.tlsPrivateKey` 的 PEM 路径。证书须在有效期内，私钥必须匹配且不含口令。请限制私钥权限并使用可信证书。服务端只接受 TLS 1.2 及以上版本。默认拒绝在非回环地址运行明文 HTTP。`native.allowPlaintext=true` 仅适合受隔离的容器网络，不能保护公网口令和令牌。不要直接向公网暴露管理和状态接口。

## 浏览器登录

访问 `/console/`。网页使用下表中的 API，无法创建管理员或直接修改数据库。登录限 HTTPS 或浏览器认可的本机安全环境。反向代理需将 `/console/`、`/health/ready` 和 `/api/v1/` 保持同源，传递 `Authorization`、`If-Match` 和 `ETag`，不缓存响应。关闭网页入口时将 `native.playerConsole` 设为 false 并重启，不影响脚本调用。

令牌只在当前页面内存中保存。关闭页面或刷新浏览器会丢失本地登录状态，服务端会话仍可能有效，离开共享电脑前请先点“退出登录”。查看最新存档请使用页面内的“刷新”。同一账号重新登录时，先前会话会失效。管理操作引起存档冲突时，页面会提示刷新核对，不自动重发。展示的时间以浏览器时钟为参考，领取和限额由服务器判定。

## 从登录到批量提交

下面的脚本只用 Python 标准库。先启动混合节点并创建 `local-test`。将下列示例保存为本地脚本，从交互终端运行。它会更新签名，打印版本号，最后注销。登录口令和令牌只保留在进程内存中。**不向日志写入请求头或登录响应。**

```python
import getpass
import http.client
import json

def api(method, path, data=None, token=None, etag=None):
    client = http.client.HTTPConnection("127.0.0.1", 8088, timeout=5)
    headers = {"Content-Type": "application/json"}
    if token:
        headers["Authorization"] = "Bearer " + token
    if etag is not None:
        headers["If-Match"] = etag
    try:
        body = json.dumps(data).encode() if data is not None else None
        client.request(method, "/api/v1/" + path, body, headers)
        reply = client.getresponse()
        result = json.loads(reply.read())
        if reply.status >= 400:
            raise RuntimeError(reply.status, result.get("error"))
        return result["data"], reply.getheader("ETag")
    finally:
        client.close()

session, _ = api("POST", "login", {"username": "local-test", "password": getpass.getpass()})
token = session["token"]
try:
    player, version = api("GET", "player", token=token)
    actions = [{"action": "profile.update", "args": {"signature": "Hello"}}]
    planned, _ = api("POST", "actions/preview", {"actions": actions}, token, version)
    assert planned["preview"]
    print("预计背包", planned["state"]["inventory"])
    updated, _ = api("POST", "actions/batch", {"actions": actions}, token, version)
    print(player["uid"], player["version"], updated["version"])
finally:
    api("DELETE", "session", token=token)
```

JSON 接口返回 `{"retcode":0,"data":...}` 或含稳定 `error` 码的失败响应。写入请求需要 `Content-Type: application/json`。登录和注册正文上限 4 KiB，其他 JSON 请求上限 64 KiB。请使用确定的 Content-Length，不要发送压缩或分块请求。

| 方法与路径 | 身份 | 用途 |
| --- | --- | --- |
| GET `/api/help` | 无 | 获取该节点提供的路由 |
| GET `/api/v1/regions` | 无 | 区域地址和标题 |
| POST `/api/v1/login`、`/api/v1/register` | 无 | 仅传 `username`、`password`。注册需显式开启，成功后另行登录 |
| GET、DELETE `/api/v1/session` | Bearer | 查看或撤销本次会话 |
| GET `/api/v1/player` | Bearer | 本人 UID、版本、存档和响应头 ETag |
| GET `/api/v1/catalog` | Bearer | 当前服务器生效的规则目录 |
| POST `/api/v1/actions` | Bearer + 版本 | 执行一个动作，如 `{"action":"profile.update","args":{"nickname":"小花"}}` |
| POST `/api/v1/actions/preview` | Bearer + 版本 | 接受单个动作或 `{"actions":[...]}`。返回 `preview: true`、原版本和模拟后的 `state`，无存档写入 |
| POST `/api/v1/actions/batch` | Bearer + 版本 | `{"actions":[...]}`，1–32 个动作按顺序执行，同批共享时间和版本，全部成功只增加一次版本 |
| GET、POST `/api/v1/social` | Bearer | [好友、屏蔽和聊天](social.md)，独立于玩家存档版本 |
| GET `/api/v1/protocol` | 无 | 当前编解码范围和已注册处理器 |
| POST `/api/v1/packet` | Bearer，写存档时加版本 | [Protobuf 请求](packets.md)，正文为一帧二进制数据 |

预演执行和正式提交相同的权限检查、规则和任务联动。它只计算玩家私有副本，返回的版本与 ETag 均为原值。预演不锁定物品，也不保留领取资格。确认后请用原版本提交同一请求。若遇到版本冲突、活动到期或跨过每日结算时刻，请重新读取并核对。

修改存档时带上 `If-Match`，值是包含双引号的 ETag。JSON 也允许在最外层提供整数 `version`，两者同时出现时要一致。成功会返回新版本。若响应丢失，保留原版本重试，然后根据 409 和最新存档判断执行结果。**不要在冲突后自动换用新版本重新扣费。** 社交操作不使用此版本，私聊发送结果不明时先检查历史。

| 状态码 | 处理方法 |
| --- | --- |
| 400、415、422 | 检查格式、媒体类型、动作参数和规则约束 |
| 401、403 | 检查会话、注册策略和管理员权限。管理员动作仅可在本机执行 |
| 409、428 | 版本冲突或未提供版本。先读取存档 |
| 429 | 登录或注册频率超限，遵循 Retry-After |
| 503 | 服务器未就绪或会话数已满，检查状态与配置 |

## 管理和恢复

用户名区分大小写，1–64 字节，不能包含 `@`、点号或控制字符。口令为 8–1024 字节。重置密码、禁用账号和重新登录都会撤销旧令牌。管理员命令需要操作系统层面的数据库访问权限，请限制谁可以运行它们。

开户时可指定 1 至 2147483647 的 UID。未指定或已被占用时，服务端从分配计数和已存档的最大 UID 之后查找空位。到达上限才回头使用空号。停用的账号、已预留但尚未创建存档的账号仍占用原编号。自动化工具应读取开户结果中的 `uid`。

```sh
astaps --root native-run account list 0 20
astaps --root native-run account show 7001
astaps --root native-run give 7001 101 10
printf '%s' '{"title":"欢迎","content":"测试邮件","items":{"101":2}}' |
  astaps --root native-run player apply 7001 mail.send
astaps --root native-run player show 7001
astaps --root native-run check-db
astaps --root native-run backup snapshot.db
astaps --root native-run verify-backup snapshot.db
astaps --root native-run restore snapshot.db recovered.sqlite3
```

备份命令可以在线执行。数据库检查、读取存档、备份校验与恢复均拒绝存在重复 JSON 字段的存档，包括转义后相同的键。遇到此类错误时请保留原库，先用已验证的旧快照恢复到新文件，避免直接重写含歧义的记录。备份包含口令校验数据与会话摘要，应像生产数据库一样保护。恢复只写新文件，撤销快照中的会话。切换时先停服，修改 `native.database` 指向新文件，运行 `check-db` 和 `--doctor`，再启动并重新登录。原库和备份均保留。切勿直接复制仍在写入的数据库主文件或手动删除 WAL。

监控用 `GET /health/live` 和 `GET /health/ready`，后者就绪时返回 200。`GET /api/status` 提供启动阶段、线程池和时钟数据。`/status/server` 和 `/api/status` 的人数按有效登录会话统计，可能包括暂时未发请求的用户。`/metrics` 默认返回 403。开放后仍会拒绝带转发标头、Origin 或非本机 Host 的访问。

命令正常结束返回 0，操作失败返回 1，用法错误返回 2，计划重启返回 75。自动化脚本优先使用 `--json`。数据库检查失败时先保护原件，在副本上确认文件权限、可用空间和备份完整性。

## 日志模式与本机性能测量

新文件沿用 SQLite 默认的回滚日志，`journal status` 会显示实际模式。需要提高本地并发读写能力时，可先备份、停止所有访问这个库的节点，再执行 `astaps journal wal`。用 `astaps journal delete` 切换回回滚日志。两个命令只操作已有数据库，切换成功后在下次启动时继续生效。服务端在两种模式下均使用 `synchronous=FULL`。切换失败时请检查连接占用、磁盘空间、文件系统支持以及目录权限。

WAL 只用于同机、本地文件系统。务必将库和同目录的 `-wal`、`-shm` 文件保存在同一个持久卷。在线执行 `backup` 会生成独立的单文件副本，副本和恢复库都使用回滚日志。需要时在恢复库上重新启用 WAL。分服的不同节点必须指向同一个本地目录。

使用以下命令测量 Release 构建在本机的表现。脚本只从指定的二进制启动临时回环实例，不会读写现有实例的配置或数据库。需要 Python 3.10 或更高版本。

```sh
python3 -B native/tools/benchmark.py astaps --clients 4 --requests 250 --journal delete
python3 -B native/tools/benchmark.py astaps --clients 4 --requests 250 --journal wal
```

每个并发连接使用独立账号。脚本预热后分别测量带会话校验的存档读取、二进制心跳、带版本校验和提交的签名修改。输出包括各阶段的请求数、吞吐量、平均耗时和 P50、P95、P99 延迟，Linux 还会提供进程峰值常驻内存。账号创建、登录和预热不计入吞吐量。任一请求失败、关服后版本或签名不一致、数据库检查失败都会使脚本报错退出。

这是客户端观察到的端到端时间，包含本机网络、Python 验证和序列化成本。测试数据很小，未开启 TLS。请用同一台空闲机器、相同编译参数和存储重复测量，避免把一次结果当作生产容量。

### 验证强制中断与原版本重试

Linux 上可在源码根目录运行 `python3 -B native/tests/durability.py build/native/astaps`，最后一个参数为可执行文件的相对或绝对路径。脚本创建临时账号和数据库，仅会强制结束自己启动的本机进程。

每种日志模式下，脚本让 8 个请求同时对一个存档版本提交两步合成，连续测试 8 轮。每轮只有一个请求应成功。随后它在写入过程中在线备份并强制结束进程，重启后核对版本和材料总量，检查恢复副本里的会话是否已撤销。每种日志模式重复 3 次。

进程可能在提交成功后、回复到达前停止。这里每次只允许一个请求在途，因此恢复的版本可能比最后收到的成功回复高一。脚本使用中断前的原版本号重试，并检查这笔操作总共只生效一次。多名写入者同时操作时，版本前进只能说明存档被更新过，还需要核对具体内容。
