# AstaPS 服务架构与升级指南

构建产物仍为一个 Java 21 可执行文件 `grasscutter-7.3.0.jar`。启动入口、资源布局和插件使用的包名保持兼容。Python 3.10 以上版本可运行独立的运维工具，部署服务端时无需安装 Python。

## 升级现有服务

1. 停止原服务并保留原 JAR。使用[文件备份工具](astactl.md)保管配置和本地数据表。MongoDB、插件和大型资源需要单独备份。用 `--include-config` 收录的配置可能含凭据，归档未加密。
2. 将新 JAR 放在单独目录，使用 `--root` 指向实际运行目录。先检查，再决定何时让新版本写入配置。
3. 检查 `--plan` 输出，确认运行模式、监听顺序和资源需求。首次正常启动可能执行配置迁移。当前版本仍为 18，旧版本中的未知 JSON 字段会保留。版本更新的配置会触发诊断错误，服务端不会将它自动降级。
4. 从实际运行目录启动服务。具备 HTTP 服务时，使用 `/health/ready` 判断能否接入流量。需要回滚时先停止新进程，再恢复旧 JAR 和匹配的配置。如果已经写入数据库，先确认数据兼容性或使用对应的数据库备份。

```sh
java -jar grasscutter-7.3.0.jar --doctor --root=/srv/astaps --json
java -jar grasscutter-7.3.0.jar --plan --root=/srv/astaps
python3 -B tools/astactl wait-ready --url http://127.0.0.1:8088 --timeout 90
```

## 离线命令

| 命令 | 行为 |
| --- | --- |
| `--version`、`-version`、`-v` | 显示版本和提交短哈希 |
| `--help` | 显示参数与退出码 |
| `--init-config` | 在已有目录创建新配置，拒绝覆盖已有文件或符号链接。默认模式为 `HYBRID` |
| `--plan` | 根据实际启动计划列出执行顺序。缺少配置时预览默认值并提示 |
| `--doctor` | 只读检查已有配置、MongoDB 主机列表、SRV 地址、调度地址和端口范围、监听端口、调度区域、线程池、监视器和资源布局。输出只列出固定的字段名、诊断码和处理建议 |

后三个命令互斥，均支持 `--json`、`--mode=HYBRID|GAME_ONLY|DISPATCH_ONLY`、`--root=DIR`、`--config=FILE`。相对配置文件路径和资源路径以 `--root` 为基准，默认使用当前工作目录。拼写错误的双横线参数会返回使用错误。离线命令不启动服务或连接数据库。只有 `--init-config` 会创建文件。退出码 0 表示通过，可以含警告。1 表示检查或创建失败，2 表示参数错误。

`--doctor` 不查询 DNS、不连接远端、不尝试占用端口，也不会验证每张资源表、插件实现或证书密码。请在部署环境实际启动后复查。遇到重复字段、同时设置新旧别名、非法版本或过深的 JSON，请先离线整理，避免含义不清的配置进入自动迁移。

生成新配置时，支持硬链接的文件系统会一次性发布完整文件。其他文件系统使用禁止覆盖的复制操作，复制中断可能留下不完整的新文件。请在初始化完成后再启动其他进程。完整保存保留未识别的对象字段和未修改数组中的扩展字段。替换数组、删除整个配置区段或外部程序同时写入时，请先备份并避免并发编辑。

## 三种运行模式

| 模式 | HTTP | 独立调度监听 | 游戏监听 | 外部游戏资源 | 数据库 |
| --- | --- | --- | --- | --- | --- |
| `HYBRID` | 有 | 无 | 有 | 需要 | 游戏和账号共用 `databaseInfo.game` |
| `DISPATCH_ONLY` 或 `-dispatch` | 有 | 有 | 无 | 不需要 | 分别读取 `databaseInfo.game` 和 `databaseInfo.server` |
| `GAME_ONLY` 或 `-game` | 无 | 无 | 有 | 需要 | 分别读取两个数据库配置 |

- 混合模式下 `server.http.startImmediately=true` 允许先启动 HTTP 再加载游戏数据。此时存活探针可成功，就绪探针会等待后续步骤。
- 独立调度模式要求 `server.dispatch.regions` 非空。内部监听使用 `server.dispatch.bindAddress` 和 `bindPort`，默认分别为 `0.0.0.0` 和 `1111`。限制为私有网络，单机可设为 `127.0.0.1`。独立游戏节点的 `server.dispatch.dispatchUrl` 需与监听地址对应。分别初始化的节点会生成不同的内部凭据。配对部署时需通过安全配置渠道设置匹配的 `encryptionKey` 和 `dispatchKey`，不要将这些值提交到仓库。
- 游戏模式需要可读的 `BinOutput` 和 `ExcelBinOutput` 目录。ZIP 可带最多两层包装目录。纯游戏模式不提供 HTTP 探针。
- 三种模式都接受 `-noconsole`。后台运行保留标准输出，服务日志不会自行打开终端。

## 模块与依赖

```mermaid
flowchart TD
    app["应用与插件兼容接口"] --> runtime[":runtime"]
    app --> telemetry[":telemetry"]
    app --> persistence[":persistence"]
    app --> config[":configuration"]
    app --> table[":data-io"]
    app --> protocol[":protocol"]
    config --> runtime
    config --> table
    ops["Python astactl"] -. "只读 HTTP" .-> app
```

| 位置 | 职责 |
| --- | --- |
| 根应用 | `ServerLauncher` 选择离线命令或正常启动。`ServerApplication` 装配服务和清理动作。`Grasscutter` 保留配置、插件和历史静态接口。游戏逻辑、MongoDB、Javalin、JLine 和日志适配仍在应用层 |
| [runtime](../modules/runtime) | 仅依赖 JDK。负责启动计划、生命周期、回滚和任务调度 |
| [telemetry](../modules/telemetry) | 仅依赖 JDK。负责进程采样、线程池计数、死锁和游戏循环判断。详见[监控说明](operations-monitoring.md) |
| [persistence](../modules/persistence) | 仅依赖 JDK。负责写入顺序、维护屏障、限时排空和 UID 预留。数据库适配和查询在根应用。详见[持久化架构](persistence-architecture.md) |
| [data-io](../modules/data-io) | 封装 ZIP 资源、文件创建与替换、[TSV 和 TSJ 解析](table-reader.md)。应用注入自己的 JSON 类型适配器 |
| [configuration](../modules/configuration) | 解析与规范化 JSON 文档，复用运行时启动计划，生成离线诊断。通过回调请求应用生成默认配置 |
| [protocol](../modules/protocol) | 单独严格编译已有的 `src/generated/java`，只有显式重新生成时才需要 protoc |
| [astactl](../tools/astactl) | 使用 Python 标准库备份、校验、暂存恢复和读取服务状态，不加载 JVM 或插件 |

## 启停与故障处理

`NEW → STARTING → READY → STOPPING → STOPPED` 是正常路径。组件获取资源前先登记释放动作。失败时会包含正在启动的组件，跳过尚未开始的步骤，保留原始异常和清理失败，最终进入 `FAILED`。每个组件的清理动作应允许初始化尚未完成。

停止请求立即撤销就绪信号。监视器先停，随后关闭入口和定时工作、卸载插件、保存会话、停止工作线程、排空数据库写入，最后关闭 MongoDB 客户端。同一组按登记的逆序清理。启动线程与 JVM 停机钩子竞争时，钩子最多等待 30 秒获取控制权。这个等待上限不代表所有插件和 I/O 都会在 30 秒内停止。强制结束进程或断电也可能使未保存的写入丢失。

WebSocket 监听最多等待 15 秒确认绑定，失败会回滚已经开放的 HTTP 服务。底层 KCP 库独立注册了 JVM 钩子，并且不返回异步 UDP 绑定结果。应用会防止重复关闭，无法保证第三方钩子的执行先后。游戏节点仍需检查实际 UDP 连通性。健康检查不会执行客户端登录或游戏操作。

## 开发和验证

```sh
./gradlew checkArchitecture
./gradlew :runtime:test :configuration:test :data-io:test
./gradlew test persistenceTest verifyServerJar :distZip -PexcludeTags=integration -PskipHandbook=1
python3 -B -m unittest discover -s tools/astactl/tests -v
python3 -B tools/smoke-offline.py
python3 -B tools/smoke-distribution.py
# Linux、Docker、独立 JDK 21，JAVA_HOME 指向该 JDK
tools/smoke-dispatch.sh
```

`checkArchitecture` 检查模块编译和运行时的直接依赖，包括第三方库与本地 JAR，并运行模块测试。运行 `./gradlew :javadocJar :sourcesJar` 可生成包含各模块的 API 文档与源码包。生成的协议类型仅收录源码。应用的 `check` 任务也包含这些检查。涉及数据库的测试见[贡献指南](../CONTRIBUTING.md)。调度冒烟测试在无外部网络的容器中创建两套临时 MongoDB，验证绑定冲突、配置升级、连续启动、监控访问限制、账号库掉线恢复和 SIGTERM。完整的游戏联调还需单独准备合法的外部资源。
