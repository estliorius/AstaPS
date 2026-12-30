# 持久化模块与写入诊断

服务端和插件仍通过 `emu.grasscutter.database.DatabaseHelper` 和 `DatabaseManager` 访问数据库。现有包名、公开方法、配置键和集合名称保持不变，无需迁移数据。

## 依赖和所有权

| 位置 | 职责 |
| --- | --- |
| `:persistence` | 只依赖 JDK 21。`DatabaseWriterManager` 负责接收任务、按键排序、合并保存、维护屏障和限时关闭。`PlayerUidReservation` 通过 `Store` 接口申请 UID。 |
| `DatabaseWriterPools`、`DatabaseWrites` | 在应用层创建通用、账号、物品和场景四个有界线程池，根据对象类型选择执行器、排序键和数据源。执行写入时再获取数据源，局部字段更新沿用编码时的数据源。 |
| `DatabaseManager.Clients`、`MongoDatastores` | 混合模式共用一个客户端，分离模式分别创建。实体映射和索引检查全部成功后才发布数据源。初始化失败时关闭已打开的客户端，索引冲突时保留原索引。 |
| `MongoCounterStore` | 用 MongoDB 原子更新分配递增编号，通过唯一的 `_id` 预留 UID。计数器仍保存在游戏库。 |
| `GachaRecordRepository` | 分页和计数共用筛选条件，页码从 0 开始，默认每页 10 条。自定义页大小同时用于查询和总页数计算。同一毫秒内按 `_id` 降序排序。拒绝非正页大小和超出 MongoDB 范围的偏移量。 |

## 写入约定

- 同一排序键只派发队首。仅当队尾是同一实例在同一执行器上尚未开始的保存时，才合并重复提交。删除和不同实例的保存会保留顺序。
- 执行器由写入管理器统一关闭。队列满时，执行器必须明确抛出拒绝异常，管理器会在提交线程执行任务。直接向兼容接口返回的执行器提交任务会绕过排序、维护屏障和写入统计。
- 维护时用 `try` 资源语句持有 `DatabaseWriteBarrier.acquire()`。它暂停接受外部写入，等待已接收任务结束，持有线程仍可同步写入。屏障只协调当前进程。
- 停服先调用 `DatabaseHelper.shutdownWriters(timeout)`，检查返回报告，再关闭客户端。超时报告分别记录仍在执行和尚未启动的任务。强制停止会取消待执行任务，内存队列没有持久化重放能力。

## 读取状态

`DatabaseHelper.writerSnapshot()` 返回不可变快照。写入器尚未初始化或锁正忙时返回空值，此时应跳过本次采样。读取快照不会启动线程池或访问 MongoDB。

| 字段 | 含义 |
| --- | --- |
| `accepting`、`maintenance` | 当前是否接受外部任务，是否在等待或持有维护屏障 |
| `asyncRunning`、`asyncPending` | 正在执行和等待执行的任务数，包括通过管理器提交的异步查询 |
| `synchronousActive` | 独立进入的同步操作数，嵌套调用不重复计入 |
| `orderedSuccessors`、`orderedCapacity` | 排在队首之后的任务数及普通有序提交的容量限制。后续任务已计入 `asyncPending`。豁免限额的提交也参与统计，数值可能超过容量 |
| `coalescedSaves`、`callerRuns` | 自写入器启动以来合并的保存次数、因线程池饱和在提交线程执行的任务数 |

## 验证

`./gradlew :persistence:compileJava` 单独编译核心模块。`./gradlew :test -PexcludeTags=integration --tests 'emu.grasscutter.database.*'` 验证数据库适配层的重试、路由和资源关闭。`./gradlew :persistence:test` 验证写入顺序、屏障、快照和 UID 预留。准备好本机 MongoDB 后可运行 `./gradlew mongoTest --tests '*DatabaseManagerMongoTest'`，使用回环地址上的临时数据库验证计数器、UID、索引和分页，测试结束后删除临时库。
