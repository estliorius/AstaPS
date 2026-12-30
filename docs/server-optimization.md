# 服务端优化与验证

## 升级前检查

- 备份现有 `config.json` 和数据库。无版本号的旧配置会按旧版迁移，已有开关、数组和自定义字段会保留。加载当前版本或更高版本的文件时不会自动改写。显式调用保存接口按服务端配置类型重新序列化，插件应把自己的长期设置放在插件数据目录。
- 配置和语言缓存先写入目标目录内的临时文件，再替换原文件。文件系统不支持原子移动时会退回普通替换。替换会跟随符号链接并保留已有 POSIX 权限位。使用硬链接、特殊所有者或 ACL 时请检查部署环境的权限。只读配置无法写回时，服务端会记录警告并使用内存中的升级结果。
- MongoDB 遇到索引定义冲突（错误码 85 或 86）时会停止初始化。先根据日志定位集合，用 `db.getCollection("集合名").getIndexes()` 检查索引名、键顺序及唯一性等选项，在备份和确认影响后单独迁移冲突项。服务端不会自动删除其他索引。
- 周期任务的周期必须为正整数。一次性任务使用 `-1`。初始延迟为 `0` 时在下一次调度执行，为 `-1` 时采用周期作为初始延迟。请检查传入零周期的旧插件。
- 插件共用类路径，插件资源一直可用到 `onDisable` 返回。批量停用按加载顺序逆序执行，下一次批量启用会重新发现插件。只安装可信的插件。
- 停机时先停止接收新请求，再执行插件和服务关闭流程，最后等待数据库写入并关闭客户端。数据库写入沿用 5 秒的总等待时间。日志中出现 `Database shutdown incomplete` 表示仍有任务未完成，需检查数据和数据库响应时间。

## 构建与检查

推荐使用 JDK 21。Windows 下将 `./gradlew` 替换为 `.\gradlew.bat`。

```sh
./gradlew clean test persistenceTest verifyServerJar -PexcludeTags=integration -PskipHandbook=1
java -jar grasscutter-7.3.0.jar --version
```

| 任务 | 检查范围 |
| --- | --- |
| `test -PexcludeTags=integration` | 在 `build/standalone-test` 下运行，执行前同步测试所需文件。需要外部数据的少数用例会按原有条件跳过。 |
| `persistenceTest` | 使用模拟数据库，每个会替换全局数据存储的测试类在独立 JVM 中运行。 |
| `mongoTest` | 连接回环地址的 27017 和 27018 端口。每个测试创建独立的临时数据库，结束后删除。测试不会复用上次结果。 |
| `verifyServerJar` | 在新 JVM 中读取语言缓存和 JAR 内置资源，检查是否产生运行文件，再核对入口、元数据、路径唯一性、依赖类、服务提供者及许可文件。 |
| `lintGeneratedProtocolJava` | 以严格的编译器警告设置检查生成的 Java 源码，无需对这些文件进行 Lombok 处理。 |

[贡献指南](../CONTRIBUTING.md#building--testing--构建与测试)提供了使用临时 MongoDB 7.0 容器的命令。请勿将这些端口指向生产实例。若需要用本机资源执行独立测试，显式添加 `-PuseLocalTestData`。不带标签过滤的 `test` 会从工作区启动完整集成测试，需要额外配置和资源。

构建版本、Git 提交和时间保存在 `META-INF/astaps-build.properties`。缺少 Git 元数据时，提交标识为 `unknown`。设置环境变量 `SOURCE_DATE_EPOCH` 可以用固定的 Unix 秒数生成构建时间。仅查询版本时，程序无需加载配置、日志系统和数据库。

### 调度服务启动检查

Linux 下将 `JAVA_HOME` 指向独立安装的 JDK 21（例如 Temurin），先构建 JAR，再运行 [tools/smoke-dispatch.sh](../tools/smoke-dispatch.sh)。脚本使用 Docker 和 `mongo:7.0` 镜像。容器禁用外部网络，JDK 和 JAR 以只读方式挂载，临时数据库和配置保存在内存文件系统中。两次启动使用同一个数据库，检查 `/api/status`、旧版配置的自定义字段、第二次启动时配置文件的校验和，以及收到终止信号后的退出状态。脚本使用空的资源目录，仅覆盖调度服务。

注册文档路由时不会读取游戏表。首次访问 `/documentation/gachamapping` 仍需完整资源，可能需要等待加载完成。并发请求共用生成结果，服务端只保留配置语言的响应。关闭网页手册时不再读取内置 HTML，启用请求限制时沿用原有拒绝阈值，并在请求到达时按固定时间窗口更新计数。

## 性能复测

测试程序 [TsvBenchmark.java](../tools/benchmarks/TsvBenchmark.java) 生成 20,000 行、12 列的临时 TSV，包含基础类型、嵌套对象、稀疏数组、列表和映射。每次解析后逐行校验结果。每个 JAR 启动独立 JVM，预热 3 轮，再记录 7 轮的中位数。计时不含生成文件和结果校验。以下是同一台 Linux 云端机器上使用 Temurin 21.0.13.1 的一次结果。

| 指标 | 基线 `f28b6f0a` | 优化版 | 变化 |
| --- | ---: | ---: | ---: |
| 每轮耗时中位数 | 1,172.3 ms | 150.9 ms | 降低 87.1% |
| 每轮 JVM 累计分配量中位数 | 882.6 MiB | 41.8 MiB | 降低 95.3% |

时间会随系统负载和即时编译状态变化。此轮原版耗时范围为 1,024.3 至 1,582.7 ms，优化版为 65.8 至 304.3 ms。累计分配量来自 `ThreadMXBean.getTotalThreadAllocatedBytes()`，覆盖 JVM 所有线程，包括并行解析线程。它衡量处理一张表时分配的对象总量，无法据此推算峰值内存、整服吞吐量或在线人数。

在优化版仓库根目录执行以下命令。基线工作区和当前工作区应使用同一 JDK 和相同编译参数。

```sh
git worktree add --detach ../AstaPS-baseline f28b6f0a
(cd ../AstaPS-baseline && sh gradlew jar -PskipHandbook=1)
./gradlew jar -PskipHandbook=1
for jar in ../AstaPS-baseline/grasscutter-7.3.0.jar ./grasscutter-7.3.0.jar; do
  echo "$jar"
  java -XX:ActiveProcessorCount=2 -Xms256m -Xmx256m -cp "$jar" tools/benchmarks/TsvBenchmark.java
done
```

### 线程池的对象分配量

[ExecutorBenchmark.java](../tools/benchmarks/ExecutorBenchmark.java) 用一个提交线程、一个工作线程和有界队列执行 100,000 次计数操作。程序在两个线程都存活时分别读取累计分配量，再检查提交、开始、完成、失败和拒绝计数。使用相同的 JVM 参数、预热及测量次数，独立启动两次得到以下中位数。

| 测量批次 | 原版分配量 | 优化版分配量 | 原版整批耗时 | 优化版整批耗时 |
| --- | ---: | ---: | ---: | ---: |
| 1 | 243.7 字节/任务 | 32.2 字节/任务 | 50.4 ms | 49.5 ms |
| 2 | 242.4 字节/任务 | 32.0 字节/任务 | 61.5 ms | 32.6 ms |

两次测量中每个任务的对象分配量均减少约 87%。耗时波动较大，测试没有模拟数据库访问或业务计算，不能由此推断线上写入延迟。复测时在上述循环中将 `tools/benchmarks/TsvBenchmark.java` 替换成 `tools/benchmarks/ExecutorBenchmark.java`。

### 依赖图校验

[GraphBenchmark.java](../tools/benchmarks/GraphBenchmark.java) 和现有回归测试使用同一个[固定数据集读取器](../src/test/java/emu/grasscutter/game/drop/NativeDropGraphFixture.java)。每轮从仓库里的快照读取 16,895 张表，构建依赖图并生成校验报告，包含文件读取、JSON 解析、权重归一化和完整校验。校验按原有精度和舍入方式预先计算固定权重。每一轮结束后统一更新结果，下一轮只重算依赖项有变化的节点。节点数和深度的阈值保持不变。

| 指标 | 基线 `f28b6f0a` | 优化版 | 变化 |
| --- | ---: | ---: | ---: |
| 每轮耗时中位数 | 19,926.5 ms | 1,184.4 ms | 降低 94.1% |
| 校验线程每轮累计分配量中位数 | 38,393.0 MiB | 1,338.4 MiB | 降低 96.5% |

原版各轮耗时为 16,885.3 至 32,206.8 ms，优化版为 1,050.0 至 1,383.3 ms。两份报告按名称排序后逐字节相同，覆盖每张表的期望节点数、节点数超限概率上界和深度超限概率上界。分配量使用 `ThreadMXBean.getCurrentThreadAllocatedBytes()` 读取，仅统计执行校验的线程。预热 3 轮、测量 7 轮，报告比对和写入不计时。此结果仅适用于仓库中的固定快照，未覆盖外部表。

在上述两个版本均已构建后，从优化版仓库根目录执行以下命令。

```sh
classes=$(mktemp -d)
for version in baseline current; do
  jar=./grasscutter-7.3.0.jar
  if [ "$version" = baseline ]; then
    jar=../AstaPS-baseline/grasscutter-7.3.0.jar
  fi
  javac --release 21 -proc:none -cp "$jar" -d "$classes" \
    tools/benchmarks/GraphBenchmark.java \
    src/test/java/emu/grasscutter/game/drop/NativeDropGraphFixture.java
  java -XX:ActiveProcessorCount=2 -Xms1g -Xmx1g -cp "$classes:$jar" \
    emu.grasscutter.game.drop.GraphBenchmark "$classes/$version.txt"
done
cmp "$classes/baseline.txt" "$classes/current.txt"
```

### 数据库与运行状态

- ID 分配在正常路径下通过一次 MongoDB `findAndModify` 完成。并发首次创建时如发生重复键冲突，会再尝试一次受条件限制的更新。非法和耗尽的计数器不会被重置。`DatabaseManagerMongoTest` 检查命令计数、64 路首次并发分配、异常值和索引冲突。
- 写入队列只合并同一对象尚未执行的连续保存。正在写入时发生的新变化会留下后续保存。删除操作及具有相同持久化键的不同对象保持顺序。
- `/api/status` 的 CPU、内存、GC 和 JVM 死锁探测结果最多复用一秒。每次请求仍读取当前队列、玩家数和最近完成的 tick。连续请求得到相同的主机指标属于预期行为。
