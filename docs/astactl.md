# astactl 运维工具

`astactl` 提供离线文件备份、逐文件校验、暂存恢复、服务状态查询和就绪等待。它只依赖 Python 3.10 及以上版本的标准库，服务端运行时无需安装 Python。

从仓库根目录运行 `python3 -B tools/astactl --help`。Windows 可将 `python3` 换成 `py -3`。每个子命令后均可加 `--json`，方便部署脚本读取结果。

## 升级前备份

先停止会改写配置或运行状态的进程，准备一个仅管理员可访问的备份目录。归档文件和恢复目录都必须使用新名称，父目录需要提前创建。下例将文件放在仓库外。

```sh
mkdir -p ../astaps-backups
python3 -B tools/astactl backup ../astaps-backups/before-upgrade.zip --root . --include-config
python3 -B tools/astactl verify ../astaps-backups/before-upgrade.zip --list
```

**ZIP 没有加密。** 默认跳过根目录的 `config.json`，显式使用 `--include-config` 才会加入它。这个文件可能包含数据库连接凭据或控制台密码，其他配置和状态文件也可能包含敏感信息。请保护整个归档，不要提交到 GitHub。

| 文件位置 | 备份范围 |
| --- | --- |
| `config.json` | 仅在指定 `--include-config` 时包含，此时找不到文件会报错 |
| `config-born.json` | 存在时包含 |
| `config/`、`rewards/`、`data/` | 递归收集扩展名为 `.json`、`.yaml`、`.yml`、`.lcss`、`.tsv`、`.tsj`、`.csv`、`.toml`、`.properties` 的文件，包括本地运行状态 |
| MongoDB、外部资源、插件、日志、缓存、隐藏文件 | 不在备份范围内 |

工具按上述固定路径读取，不解析配置里自定义的目录。若更改了数据目录，请另行备份并核实 `verify --list` 的清单。请使用部署环境的 MongoDB 备份工具另存数据库，恢复前确保数据库与本地状态对应同一时点。

使用仓库内 [Docker Compose 部署](docker.md) 时，指定检出目录和 `--compose`。工具从 `docker_volumes/astaps-run/` 读取运行目录，从检出目录的 `data/` 读取实际挂载的数据。

```sh
python3 -B tools/astactl backup ../astaps-backups/compose.zip --root . --compose --include-config
```

## 校验与恢复演练

备份完成时会输出整个归档的 `sha256`。请将它与归档分开保管。下例的 `BACKUP_SHA256` 需提前设置为备份时记录的值。没有可信摘要时，可以省略 `--sha256` 进行内部一致性检查。归档中的清单本身不能证明来源。

```sh
python3 -B tools/astactl verify ../astaps-backups/before-upgrade.zip --sha256 "$BACKUP_SHA256" --json
python3 -B tools/astactl restore ../astaps-backups/before-upgrade.zip ../astaps-review --sha256 "$BACKUP_SHA256"
```

恢复成功后检查 `../astaps-review` 的内容、权限和版本。工具只会创建暂存目录，不会将文件写回运行目录、改动数据库或启动服务。Compose 用户需区分暂存目录内的 `data/` 和其余运行文件，分别对应检出目录和 `docker_volumes/astaps-run/`。

- 备份写入同目录临时文件，重新检查文件清单及大小、修改时间等信息，校验归档后发布。它无法提供跨文件或跨数据库的事务快照。
- 每次校验或恢复都会核对清单、路径、字节数和 SHA-256。恢复先写入私有临时目录，所有文件校验通过后统一改名。文件系统需要支持同目录改名，在 POSIX 上备份还需要支持硬链接。
- 工具拒绝路径穿越、链接、重复或大小写冲突的文件名、Windows 保留名和特殊设备。只应处理来自可信来源的备份。每份归档最多 10,000 个文件、512 MiB 未压缩数据和 8 MiB 清单。恢复保留文件内容，不复制源文件的所有者、时间戳或 ACL。

## 查询状态与等待部署

```sh
python3 -B tools/astactl status --json
python3 -B tools/astactl wait-ready --url http://127.0.0.1:8088 --timeout 90 --interval 2
```

- `status` 在默认 5 秒的总时限内依次请求 `/health/live`、`/health/ready`、`/api/status`，显示存活、就绪、健康等级、启动阶段及累计耗时、玩家数和 JVM 内存摘要。三个请求均成功、两个探针都为 `UP`，且 `/api/status` 返回有效健康等级时，退出码为 0。仅返回 HTTP 200 和 `retcode=0` 的兼容页面无法通过检查。
- `wait-ready` 只请求 `/health/ready`，默认每秒重试一次，最长等待 60 秒。HTTP 200 且 JSON 中的 `status` 为 `UP`、`reason` 为 `READY` 才会成功。部署脚本可以按退出码决定是否继续。
- 默认地址为 `http://127.0.0.1:8088`。可指定 HTTP 或 HTTPS 的主机和端口。工具不接受带凭据或路径的 URL，不跟随重定向，不使用环境代理，HTTPS 使用系统证书校验。详细探针语义见[服务监控](operations-monitoring.md)。

| 退出码 | 含义 |
| --- | --- |
| 0 | 操作成功 |
| 1 | 文件操作或校验失败 |
| 2 | 参数不合法 |
| 3 | 服务不可用、未就绪或等待超时 |
| 130 | 用户中断 |

## 运行测试

```sh
python3 -B -m unittest discover -s tools/astactl/tests -v
```

测试使用临时目录和回环 HTTP 服务。安装 Docker Compose v2 后还会验证开发与运行配置，测试无需启动容器、Java 服务或 MongoDB。
