# AstaPS · C++20

**`io.xiaohua.astaps`** 是可独立启动的原生服务器。它使用 SQLite 保存账号与进度，支持同机分服、本地命令行管理、HTTP JSON 接口和有版本保护的 Protobuf 请求。首次运行不需要 Java、MongoDB、游戏安装包或外部资源。示例使用自定义的数字编号。

当前版本面向服务端开发、联调和数据迁移。协议表能描述和编解码 7.3.0 的 2,199 个命令，实际实现范围见[协议处理器清单](docs/packets.md)与[旧服请求移植对照](docs/coverage.md)。[自有客户端](docs/connections.md)可使用 OS、CN 分区和本服认证，**未经修改的原版 OS/CN 客户端不能直接登录**。本机 KCP 使用独立的会话封包。原生版提供[实时遭遇](docs/field.md)、回合战斗、场景脚本、分支剧情和联机副本。它们使用独立的规则与存档，不能直接加载原作内容、旧服脚本或 Java 插件。旧服切换前请对照[存档映射和缺项](docs/migration.md)。

## 启动一个本地实例

下面的源码命令均从含 `CMakeLists.txt` 的项目根目录执行。已安装 Debian 包时可以直接运行 `astaps`，跳过编译和设置 PATH 的步骤。

### 在 Debian 上从源码构建

已在 Debian 13、GCC 14、CMake 3.31 上验证。Debian 13 可使用以下依赖。最后一行包含可选的 MongoDB 导出和 Debian 打包工具。

```sh
sudo apt-get update
sudo apt-get install --no-install-recommends \
  cmake ninja-build pkg-config g++ libarchive-dev libssl-dev libsqlite3-dev \
  libprotobuf-dev nlohmann-json3-dev libcpp-httplib-dev zlib1g-dev python3 openssl \
  libmongoc-dev dpkg-dev file

cmake -S . -B build/native -G Ninja -DCMAKE_BUILD_TYPE=Release -DASTAPS_MONGO_EXPORT=ON
cmake --build build/native --parallel 2
ctest --test-dir build/native --parallel 2 --output-on-failure
export PATH="$PWD/build/native:$PATH"
astaps --version
astaps protocol verify
```

只需要服务器时省略 `-DASTAPS_MONGO_EXPORT=ON` 和 `libmongoc-dev`。使用 `-DBUILD_TESTING=OFF` 可省去 Python 测试依赖。CMake 在构建时读取仓库自带的描述符，运行时无需安装 protoc 或 Gradle。打包命令为 `(cd build/native && cpack -G TGZ && cpack -G DEB && sha256sum -c ./*.sha256)`。

### 在 Windows x64 上构建

如果使用已经打包的 ZIP，将它解压到可写目录。在解压后的项目目录打开 PowerShell，运行 `$env:Path = "$PWD\bin;$env:Path"`，然后执行下一节的演示命令。压缩包包含服务器、文档和第三方许可证。MongoDB 导出工具目前只在 Linux 构建。

从源码构建需要 Visual Studio Build Tools 的“使用 C++ 的桌面开发”工作负载、Git、CMake、Ninja 和 Python 3.10 或更新版本。请从项目根目录运行。首次安装依赖需要联网，建议选用较短的工作路径。以下命令把 vcpkg 放到项目的上级目录。

```powershell
git clone --branch 2026.10.16 --depth 1 https://github.com/microsoft/vcpkg.git ..\astaps-vcpkg
$env:VCPKG_ROOT = (Resolve-Path ..\astaps-vcpkg).Path
& "$env:VCPKG_ROOT\bootstrap-vcpkg.bat" -disableMetrics
.\native\tools\windows-build.cmd configure
.\native\tools\windows-build.cmd build
ctest --preset windows
Push-Location build\windows
cpack -C Release -G ZIP
Pop-Location
$env:Path = "$PWD\build\windows;$env:Path"
astaps --version
```

### 体验中文玩家中心

下面两条命令使用独立的演示目录。第一条会提示设置密码。第二条在前台启动服务。打开 <http://127.0.0.1:8088/console/>，用 `local-test` 和刚才的密码登录。按 Ctrl+C 停止服务。下次只需执行第二条命令。

```sh
astaps --root native-demo demo local-test
astaps --root native-demo serve
```

![玩家概览](docs/screenshots/player-center.png)

[登录界面](docs/screenshots/sign-in.png) · [手机布局](docs/screenshots/player-center-mobile.png) · [批量换装预览](docs/screenshots/fitting-room.png)

`demo` 要求指定一个尚不存在的目录，父目录必须已存在。它会生成本机配置、可编辑的 [rules.json](examples/workshop.json) 和独立数据库。示例账号 UID 为 7001，含 3 个角色、起始材料和一封带附件的邮件。可以试试下面的流程。

1. 在概览领取每日奖励，到邮件里领取附件。
2. 在仓库购买两次商品 11，打开任务页领取任务 1 的奖励。
3. 接取任务 2，然后在仓库合成两次配方 21。回到任务页领奖。
4. 在仓库使用物品 105，选择第 2 项获得物品 108。到队伍页升级技能 701 并解锁天赋 7101。
5. 回到仓库，为配方 31 下单 2 份，完成后领取 4 件物品 109。可以用它们解锁下一项天赋。
6. 在队伍页选择试穿角色 7，把槽位 1 和 2 分别换成装备 1 和 3。点“预览换装”核对交换结果，再选择确认或取消。
7. 在队伍页选择角色和路线开始派遣。重新启动服务，确认派遣记录仍在。完成前可以召回，完成后可以领奖。

也可以直接进入“冒险”，接取「航标试灯」，前往潮汐观测站，启动引水轮并选择分支。在晨雾练习场获胜后回到剧情领取奖励。多人流程见[双人体验](docs/dungeons.md#双人体验)，两名玩家可以在不同浏览器中共享同一场战斗。示例规则可在服务停止后编辑，修改前请保留副本。

玩家页面适用于混合节点的 HTTP 端口，另有独立的 [API 和安全说明](docs/operations.md)。账号创建、重设密码、发放物品和备份只通过本机命令行进行。准备真实实例时请按下一节单独初始化。

### 新建私有目录和账号

使用普通用户运行。下列命令会交互读取密码，不把密码写进命令参数。若账号 UID 已被占用，请以创建结果为准。

```sh
umask 077
mkdir native-run
astaps --root native-run --init-config
astaps --root native-run --doctor
astaps --root native-run account create local-test 7001
astaps --root native-run serve
```

在另一个终端检查两个监听端口。两条请求均应返回 `{"reason":"READY","status":"UP"}`。按 Ctrl+C 或发送 SIGTERM 可停止服务。

```sh
curl --fail http://127.0.0.1:8088/health/ready
curl --fail http://127.0.0.1:22101/health/ready
```

新建实例默认关闭公开注册、监控指标和 UDP。默认规则为空。要试用任务与交易，将 [events.json](examples/events.json) 复制到 `native-run/rules.json`，在 `native-run/config.json` 已有的 `native` 对象里增加 `"rules": "rules.json"`，运行 `--doctor` 并重启。规则也可放在 ZIP 的唯一一个 `rules.json` 中。服务器不自动套用示例规则。

### 用 Docker Compose 启动

在源码根目录执行。若前面的实例仍在运行，请先停止它，或设置 `ASTAPS_DISPATCH_PORT` 和 `ASTAPS_GAME_PORT` 改用空闲端口。

```sh
docker compose -f compose.native.yaml up --build --wait
docker compose -f compose.native.yaml exec astaps astaps account create local-test 7001
docker compose -f compose.native.yaml exec astaps astaps check-db
docker compose -f compose.native.yaml down
```

新建卷的容器同样提供 <http://127.0.0.1:8088/console/>。容器以 UID 10001 运行，文件系统只读，配置和数据库保存在命名卷的 `/var/lib/astaps`。首次创建卷时复制容器配置，以后升级镜像不会替换该卷内容。`down` 保留数据，**不要对需要保留的实例执行 `down -v`**。默认只发布到宿主机的回环地址。容器内部是明文 HTTP，请保持容器网络隔离。

## 使用 C++ 终端客户端

服务启动后，在第二个终端运行下面的命令，按提示输入本服测试密码。将 `CN` 改成 `OS` 可以验证另一分区。末尾传 `http` 可切换传输方式。登录会让这个测试账号已有的网页会话失效。

```sh
astaps play CN local 127.0.0.1 8088 22101 local-test kcp
```

使用 `help` 查看指令，`sync` 重新读取状态和版本，`quit` 退出。操作演示及传输限制见[终端客户端指南](docs/probe.md)。

## 按用途查阅

| 需要做的事 | 入口 |
| --- | --- |
| 登录、查询存档、批量操作、TLS、分服、备份与故障恢复 | [运维与 API](docs/operations.md) |
| 了解目录布局、模块依赖、数据一致性和测试方法 | [架构与开发](docs/architecture.md) |
| 验证旧配置、离线迁移并核对进度 | [只读导出工具](docs/mongo-export.md) · [迁移范围](docs/migration.md) |
| 接收和发送消息 | [二进制协议](docs/packets.md) · [本机 KCP](docs/kcp.md) · [好友与私聊](docs/social.md) |
| 配置材料、商店、合成、邮件与定时订单 | [经济规则](docs/economy.md) · [锻造](docs/production.md) · [补给](docs/supplies.md) |
| 配置队伍、离线派遣、传送点、任务、成就和升级 | [世界进度](docs/world.md) · [事件联动](docs/events.md) · [升级、突破与技能](docs/progression.md) · [装备](docs/equipment.md) |
| 使用本服账号登录并进入场景 | [新玩家初始角色](docs/onboarding.md) · [分区与进场](docs/connections.md) · [场景快照](docs/scene-sync.md) · [实时换人与连锁](docs/resonance.md) · [场景装置](docs/devices.md) · [商贩议价](docs/bargains.md) · [好友来访](docs/visits.md) · [饰品工坊](docs/reclamation.md) · [轨道交通](docs/transit.md) · [集市补给](docs/exchange.md) · [每日藏品](docs/draws.md) · [手作展厅](docs/gallery.md) · [航标训练](docs/beacons.md) · [装备与培养顾问](docs/advisor.md) · [冰灯工坊](docs/sculpture.md) · [信号焰火](docs/fireworks.md) · [风暴阵列](docs/raid.md) · [多庭院方案](docs/estates.md) · [图鉴与提示](docs/journal.md) · [终端客户端与连通性测试](docs/probe.md) · [区域交互](docs/areas.md) · [时钟和路线](docs/navigation.md) |
| 编写场景和任务 | [脚本与区域](docs/scenes.md) · [临时实体](docs/scenarios.md) · [分阶段任务](docs/objectives.md) · [角色试炼](docs/trials.md) · [场景设施](docs/facilities.md) · [水域和复活](docs/hazards.md) · [分支剧情](docs/stories.md) · [赛季活动](docs/seasons.md) · [调查目标](docs/investigation.md) · [区域声望](docs/civic.md) |
| 配置战斗与多人房间 | [实时遭遇](docs/field.md) · [回合战斗](docs/combat.md) · [联机副本](docs/dungeons.md) · [周期挑战](docs/tower.md) · [多轮连战](docs/challenge.md) |
| 管理家园与进阶装备 | [家园与家具](docs/housing.md) · [家园邀约](docs/residents.md) · [装备突破与筛选](docs/gear.md) · [换装和保护方案](docs/presets.md) |
| 读取数据表和 ZIP | [表格工具](docs/tables.md) |

本项目保留上游 GPL-3.0 许可和作者署名。KCP 参考实现遵循 MIT 许可，随发行包提供独立许可证。
