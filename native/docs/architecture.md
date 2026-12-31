# 原生服务端架构

`io.xiaohua.astaps` 是应用标识。公开头文件从 `io/xiaohua/` 开始，C++ 命名空间和 CMake 目标使用 `io::xiaohua::` 前缀。协议类型使用 `io.xiaohua.protocol`。应用版本、配置格式和协议版本分别演进，可以用 `astaps --version --json` 查询。

## 数据流与模块

```text
astaps / CLI
  ├─ configuration → settings → tables
  ├─ operator → migration / client → storage / transport
  └─ server → runtime
       ├─ transport (HTTP / TLS) + kcp (local UDP)
       ├─ dispatcher → protocol / connections
       ├─ social → SQLite
       ├─ rooms → dungeons / combat / SQLite
       └─ players → Rules
            ├─ economy / world / production / expeditions / supplies
            ├─ equipment / gear / progression / training / profile / onboarding / civic
            ├─ combat / field / tower / challenge
            ├─ scenes / navigation / markers / housing / facilities / residents / hazards
            ├─ events / stories / investigation / seasons / objectives
            └─ storage → SQLite
```

- `configuration` 解析版本 18 的配置，保留未知扩展，校验地址、私有路径和 TLS 输入。`settings` 选出进程需要的字段，限制端口、容量和定时器范围。原生运行只使用 `native.database`。旧版 MongoDB 连接参数只供迁移工具读取。
- `runtime` 提供启动步骤、失败回滚、关闭顺序、限长线程池、定时器和 Tick 统计。关闭时先停止接收请求并等待工作线程结束，再销毁处理器、社交服务和数据库。SIGINT 和 SIGTERM 仅设置停止标记。
- `transport` 基于 cpp-httplib 和 OpenSSL，让每个监听端口独立使用有界的工作队列。`kcp` 只处理回环 UDP，在自定义封包内传递令牌、版本和数据帧。两种入口共用同一份会话和权限检查。
- `protocol` 在构建时检查仓库中的描述符和命令索引，把包名和类型引用一起改写，压缩后编入程序。运行时在内存中建立动态消息注册表。`dispatcher` 显式列出处理器，每个请求都有确定的返回类型和写权限。能解码的消息只有在注册处理器后才能执行。
- `connections` 维护[自有客户端的分区、进场和在线可见性](connections.md)。本服账号的会话与进场进度分别过期。命令行 [`probe`](probe.md) 通过真实网络请求验证进场及存档快照。
- `domain/rules.cpp` 在启动时检查规则，建立事件索引，缓存用于展示的商品与配方目录。按已排序的动作前缀定位模块，编译期拒绝重复前缀。域逻辑使用整数 ID 和数量，所有价格、消耗、前置条件和奖励由服务端决定。角色或装备的编号只在当前玩家存档中解析。
- `storage` 负责账号、令牌摘要、版本化存档和一致性副本。社交服务在同一个数据库中维护跨账号关系及消息，使用独立事务，避免把好友请求混入玩家存档的版本冲突。
- `rooms` 区分[组队房间](dungeons.md)版本与个人存档版本。邀请、待审批申请和房间成员分别建立索引。副本获胜时，在同一 SQLite 事务内核对房间与每个成员的个人版本，写入全部进度和奖励。任何成员发生冲突都会取消这次结算。
- `migration` 负责只读 JSON Lines 预演并把投影结果发布到新库。可选的 Linux 进程 `astaps-mongo-export` 负责从指定旧库读取数据。原生服务器本身不链接 MongoDB 客户端。

## 一次写入怎样完成

1. 入口核验会话，从会话读取身份。写存档的请求必须携带版本号。
2. `Players::Transaction` 读出该版本的私有副本，并为整批动作记录同一个时间点。任一动作失败即关闭这次事务。未提交的副本随作用域结束而丢弃。
3. 业务动作成功后再应用事件索引。战斗胜利、实时遭遇通关和多人副本通关可以触发场景脚本。产生的信号用于剧情、赛季和调查任务，客户端无法直接提交信号。管理员发放、回滚和已失败的动作都不会自动推进任务。材料的减少、产品的增加以及相应进度随存档一起发布。
4. 二进制入口先编码应答，再提交写入。即使遇到 Protobuf 字段超出范围，也不会留下部分扣款。
5. SQLite 只接受与当前版本相符的写入，两名并发写入者最多有一名成功。新版本随成功应答返回。无客户端版本的本地管理操作可以基于更新后的快照重新计算。

### 批处理和跨节点互斥

`UnionCmdNotify` 中的个人操作共享一份 `Players::Transaction`。后续读取能见到前面的修改，只有包含写入的成功批次才会递增版本。连接、房间与社交操作不能混入个人批次。[批处理约定](packets.md#批量个人请求)给出了请求个数和正文大小限制。

个人战斗和占用角色的场景设施在写存档时同时检查多人房间。即使是同一批次中间的一步也会保留该要求。SQLite 的 `BEGIN IMMEDIATE` 覆盖房间检查与版本比对，房间开战时也会检查个人状态和版本。两条路径使用同一数据库，避免不同进程同时将角色投入两场战斗。进行中和允许限时救援的房间都占用角色。

## 新增和验证功能

新增业务模块时，把公开接口放在 `native/include/io/xiaohua/`，实现放在 `native/src/`。为配置添加启动校验，清楚区分管理员和玩家动作。新增请求处理器要在 `protocol/dispatcher.cpp` 的路由表中声明输入、输出和是否写入，并在 `native/tests/dispatcher.cpp` 中覆盖真实序列化、失败回滚和版本冲突。按功能拆分的路由可以通过 `native/tests/packet_fixture.hpp` 构建真实协议帧，校验写入冲突、返回类型和失败前后的完整状态。社交、房间和连接处理器有独立的测试和事务机制。

`native/tests/examples.py` 用 `--doctor` 按示例声明的依赖逐份验证配置，拒绝重复 JSON 键，并核对内置演示使用的同名章节。场景、战斗等模块可以单独加载，也可合并其他字段。下表只列有依赖的示例。

| 示例 | 配套章节 |
| --- | --- |
| `facilities` | `scenes`、`housing` |
| `hazards` | `scenes`、`world` |
| `residents` | `housing`、`training` |
| `civic` | `scenes`、`world` |
| `field`、`scenarios` | `scenes` |
| `dungeons`、`tower`、`challenge` | `combat` |
| `stories` | `scenes`、`combat`、`dungeons` |
| `trials` | `combat` |
| `objectives` | 演示的 `world`、`economy`、`combat`、`field`、`scenes` |
| `seasons` | 演示的 `economy`、`combat`、`dungeons` |
| `investigation` | 演示的 `economy`、`scenes`、`stories`、`combat`、`dungeons`、`tower` |

```sh
cmake -S . -B build/check -G Ninja -DCMAKE_BUILD_TYPE=Debug -DASTAPS_WARNINGS_AS_ERRORS=ON
cmake --build build/check --parallel 2
ctest --test-dir build/check --output-on-failure --parallel 2
cmake -S . -B build/sanitized -G Ninja -DCMAKE_BUILD_TYPE=Debug -DASTAPS_SANITIZE=ON
cmake --build build/sanitized --parallel 2
UBSAN_OPTIONS=halt_on_error=1 ctest --test-dir build/sanitized --output-on-failure
```

完整仓库额外运行 `schema_index` 和 `handler_coverage`，逐项对照旧版源码的命令号与[请求移植表](coverage.md)。独立源码包不包含 Java 文件，因此跳过这两项。两种构建都运行全量协议表验证、模块测试和启动真实进程的系统测试。`native/tests/system.py` 使用随机回环端口和临时目录，覆盖混合、分服、TLS、账号、交易、冲突、备份与故障恢复。

Linux 上需要验证迁移时，另用 `-DASTAPS_MONGO_EXPORT=ON` 编译，确保本机可用 Docker 和 `mongo:7.0` 镜像，再运行下面的命令。它使用独立测试容器、临时数据卷和自动生成的测试数据。

```sh
python3 -B native/tests/mongo_export.py build/native/astaps-mongo-export build/native/astaps
```

## 玩家页面

`native/web` 包含 HTML、CSS 和 JavaScript。构建时按明确的文件清单生成字节数组，编入 `astaps`。HTTP 路由只返回这三份资源，拒绝把 URL 用作本地文件路径。无需单独启动前端服务。系统测试逐字节核对资源，并检查访问范围和安全响应头。

使用 Python 3.10 以上版本、Playwright 和本机 Chromium 可以运行可选的无头界面测试。四套脚本使用临时目录、单独的浏览器上下文和本机测试账号。`web_console.py` 检查账号、空规则、入门、隐私和会话管理。`web_adventure.py` 覆盖场景交互、剧情选择、交付和战斗。`web_workshop.py` 验证制作、装备、补给和家园。`web_dungeons.py` 使用多个会话验证房间申请、加入和副本结算。测试还包含存档冲突与不同宽度的页面检查。可将 `CHROMIUM` 设为浏览器可执行文件的绝对路径。

```sh
python3 -m venv build/web-test
build/web-test/bin/python -m pip install playwright==1.62.0
for suite in console adventure workshop dungeons
do
    build/web-test/bin/python -B "native/tests/web_${suite}.py" build/native/astaps || exit 1
done
```

源代码由 GPL-3.0 授权。KCP 是独立编译的 C 语言依赖，保留上游 MIT 授权。其他依赖通过发行版软件包或 CMake 导入，构建脚本不会自动下载外部游戏数据。
