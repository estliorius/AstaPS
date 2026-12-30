# 运行状态、探针和监控指标

混合模式和独立调度模式使用现有的 HTTP 监听地址、端口及 TLS 设置。纯游戏模式没有这个 HTTP 服务。新增接口只读，不会启动数据库连接、触发重启或更改游戏状态。

## 探针

| GET 路径 | 200 | 503 |
| --- | --- | --- |
| `/health/live` | 服务正在启动或已就绪 | 尚未启动、停止中、已停止、启动失败或无法读取状态 |
| `/health/ready` | 服务已就绪，且依赖检查通过 | 启动尚未完成、正在退出、已知数据库故障、JVM 死锁、游戏循环未就绪或无法读取状态 |

返回值只包含 `status` 和 `reason`。例如，独立调度节点启动成功后访问 `/health/ready` 会得到 `{"status":"UP","reason":"READY"}`，数据库监视器报告中断时会得到 `{"status":"DOWN","reason":"DATABASE_DOWN"}`。

用 `/health/live` 检查进程，用 `/health/ready` 决定何时转发流量。数据库故障会让服务暂时退出流量分配，进程仍存活时可由监视器等待数据库恢复。部分旧路由会将未知路径转成 HTTP 200，接入监控时请同时校验响应体。

| `reason` | 含义和排查方法 |
| --- | --- |
| `LIVE`、`READY` | 对应探针成功 |
| `NEW`、`STARTING`、`STOPPING`、`STOPPED`、`FAILED` | 当前生命周期阶段。启动或退出期间检查启动日志和服务端口 |
| `JVM_DEADLOCK` | 检测到锁循环。采集线程转储，检查锁顺序 |
| `DATABASE_DOWN` | 数据库监视器报告故障。检查 MongoDB 连通性，观察后续的监视器状态 |
| `GAME_UNAVAILABLE` | 当前运行模式需要游戏服务，但服务实例尚不可用 |
| `WAITING_FOR_TICK` | 等待首次游戏循环完成。独立调度节点跳过游戏循环检查 |
| `GAME_TICK_STALLED` | JVM 启动超过 120 秒仍未完成首次循环，或距上次循环完成超过 30 秒与 10 倍配置循环间隔中的较大值 |
| `UNAVAILABLE` | 探针采样失败。检查本机日志和 JVM 监控能力 |

就绪检查复用数据库监视器的最近状态。启用时，监视器在应用启动期间执行首次检查。混合模式只查询一个数据源。独立部署会依次检查游戏库和账号库，任意一方离线都会撤销就绪信号。监视器关闭时，探针不能确认数据库的实时可达性。JVM 不支持完整死锁检测时，状态页会提示检测能力受限，探针不会据此断言存在死锁。JVM、宿主机和死锁探测结果最多复用一秒，生命周期、游戏循环和数据库故障标记按请求读取。

## 原有状态接口

`GET /api/status` 保留原有响应字段和 `retcode` 语义，新增 `lifecycle.phase`，取值为 `NEW`、`STARTING`、`READY`、`STOPPING`、`STOPPED` 或 `FAILED`。启动中还会显示 `lifecycle.currentStage`。已完成步骤按执行顺序列在 `lifecycle.completedStages`，每项含 `step` 和 `millis`。`lifecycle.startupMillis` 是各已完成步骤的耗时之和，不包含 JVM 初始化、启动前的配置读取或当前未完成步骤。该接口仍提供历史兼容的线程池名称和诊断细节。对外只需基础健康检查时，建议只转发探针路径。原有 `GET /api/help` 和 `GET /status/server` 保持原状。

## Prometheus

`GET /metrics` 默认返回 403。在 JVM 启动参数中显式开启指标，属性需放在 `-jar` 前。

```sh
java -Dastaps.metrics.enabled=true -jar grasscutter-7.3.0.jar
```

采集器应和服务进程共用网络命名空间，通过回环地址直接访问。请求的主机名使用 `127.0.0.1`、`localhost` 或 `[::1]`。带有 `Origin`、`Forwarded`、`X-Forwarded-*`、`X-Real-IP`、`CF-Connecting-IP` 或 `Via` 的请求会被拒绝。请在反向代理上禁止转发 `/metrics`，特别是本机代理可能重写主机名且不保留转发头的场景。采样失败返回 503。

以下示例适用于本地开启明文 HTTP、监听端口为 8088 的实例。按实际部署调整监听端口和协议。

```yaml
scrape_configs:
  - job_name: astaps
    metrics_path: /metrics
    scrape_interval: 15s
    static_configs:
      - targets: ['127.0.0.1:8088']
```

返回 Prometheus 0.0.4 文本。时间单位为秒，内存单位为字节，CPU 占用为 0 至 1 的比率。不可用的数值会省略。以 `_total` 结尾的指标是计数器，其余为当前值。

| 指标 | 说明 |
| --- | --- |
| `astaps_ready` | 当前就绪状态，1 为就绪 |
| `astaps_database_watchdog_enabled`、`astaps_database_down` | 是否开启数据库监视、监视器是否报告故障。关闭监视时省略故障指标 |
| `astaps_process_uptime_seconds`、`astaps_process_cpu_ratio` | JVM 运行时长及进程 CPU 占用 |
| `astaps_jvm_memory_used_bytes`、`astaps_jvm_memory_max_bytes` | JVM 已用内存和最大内存 |
| `astaps_jvm_deadlock_check_available`、`astaps_jvm_deadlocked_threads` | 是否有明确检测结果以及死锁线程数。结果未知时省略线程数 |
| `astaps_jvm_gc_collections_total`、`astaps_jvm_gc_duration_seconds_total` | 垃圾回收次数和累计耗时 |
| `astaps_players_online`、`astaps_logic_queued_tasks`、`astaps_game_ticks_total`、`astaps_game_last_tick_age_seconds`、`astaps_game_last_tick_duration_seconds` | 有游戏服务时提供的在线人数、逻辑队列和游戏循环指标。首次循环完成后才提供最近一次循环的时间指标 |
| `astaps_pool_active_threads`、`astaps_pool_queued_tasks` | 按固定枚举标签 `type` 聚合的活动线程数和排队任务数 |
| `astaps_writer_snapshot_available` | 能否无等待地读取数据库写入队列。队列尚未建立或锁繁忙时为 0，省略其余写入指标 |
| `astaps_writer_accepting`、`astaps_writer_maintenance` | 写入接收状态及维护标记 |
| `astaps_writer_async_running`、`astaps_writer_async_pending`、`astaps_writer_synchronous_active` | 正在执行及等待执行的异步写入、正在执行的同步写入 |
| `astaps_writer_ordered_successors`、`astaps_writer_ordered_capacity` | 等待前序写入的任务数和有序队列容量 |
| `astaps_writer_coalesced_saves_total`、`astaps_writer_caller_runs_total` | 已合并的重复保存数和由提交线程执行的写入次数 |

指标仅使用固定线程池类型作为标签。插件自定义名称、线程名、玩家标识、连接字符串及异常文本不会写入指标。
