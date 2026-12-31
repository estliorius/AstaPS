# AstaPS · C++20

[English](README.md) · 简体中文 · **[原生版快速开始](native/README.md)** · [运维与 API](native/docs/operations.md) · [迁移指南](native/docs/migration.md)

这个分支使用 C++20 重写服务端，包名为 `io.xiaohua.astaps`，代码位于 [native/](native/)。可使用单个 `astaps` 程序和 SQLite 启动，支持账号、存档、物品交易、锻造、队伍、装备、任务、成就、好友、私聊及备份恢复。

```sh
docker compose -f compose.native.yaml up --build --wait
curl --fail http://127.0.0.1:8088/health/ready
docker compose -f compose.native.yaml exec astaps astaps account create local-test 7001
```

创建账号后，用浏览器打开 [中文玩家中心](http://127.0.0.1:8088/console/)。想体验完整示例，可用独立程序[新建带规则的演示实例](native/README.md#体验中文玩家中心)。

![AstaPS 玩家中心示例账号](native/docs/screenshots/player-center.png)

默认只在本机开放端口。使用自有客户端时，请阅读[认证和协议清单](native/docs/packets.md)。原生版能编解码 2,199 个命令，每种请求的实际支持情况见[移植对照表](native/docs/coverage.md)。支持[本服分区和进场](native/docs/connections.md)、[回合战斗](native/docs/combat.md)、[场景脚本](native/docs/scenes.md)、[分支剧情](native/docs/stories.md)和[多人副本](native/docs/dungeons.md)。**尚不支持原版 OS/CN 客户端直连**。原生玩法使用自定义规则，无法直接运行旧服脚本或 Java 插件。请保留旧库备份，先在独立目录进行[迁移预演](native/docs/migration.md)。

<details>
<summary>展开 Java 21 参考版本的原始说明和功能清单</summary>

## Java 21 参考版本

[English](README.md) · 简体中文 · [功能状态](docs/features/README.md)

一个基于 Grasscutter 的《原神》**7.3.0**（支持国际服 OS 与国服 CN 客户端）私人服务器。

> 这是一个研究与保存性质的项目，与 HoYoverse / miHoYo 没有任何从属、背书或关联，亦不作商业用途。

> [!TIP]
> **Windows 一键启动器**：**[AstaLauncher](https://github.com/MeChen618/AstaLauncher)**（`https://github.com/MeChen618/AstaLauncher`）—— 支持一键拉取 AstaPS 服务端，自动配置便携版 Java 21、MongoDB 7.0 LTS 与 7.3.0 资源包，并内置**国服（CN）与国际服（OS）7.3.0** 补丁及退出自动无损还原。

> [!WARNING]
> 7.3.0 适配仍在测试中。[协议更新说明](docs/protocol-generation-7.3.md)列出了覆盖范围、待确认的映射和重新生成 Java 源码的方法。

## 环境与前置准备

| 项目 | 说明 |
| --- | --- |
| Java | 编译需要 **JDK 21**，运行需要 **Java 21**（使用了虚拟线程等 Java 21 API）。 |
| MongoDB | 推荐使用 **MongoDB 7.0.x（LTS）** Community Server（与 `docker-compose.yaml` 的 `mongo:7.0` 一致；官方支持列表面向 Windows 11 / Windows Server 2019+，社区实测可在 Windows 10 22H2 上正常运行，而 8.x 等更高版本在 Windows 10 上可能无法启动），必须在启动服务端前运行。 |
| 游戏客户端 | 原神 **国际服 OS 7.3.0**（`GenshinImpact.exe`，配合本仓库自带补丁 [patch/Astrolabe.dll](patch/Astrolabe.dll)）或 **国服 CN 7.3.0**（`YuanShen.exe`，服务端已原生适配国服接口；国服与国际服双版本补丁均内置于 [AstaLauncher](https://github.com/MeChen618/AstaLauncher)）。 |
| 资源文件 | 将 [AstaPS-Resource](https://github.com/MeChen618/AstaPS-Resource/tree/228a5c3f22bf61702f419a5665508c7d24fae92d) 解压到 `resources/` 目录（在 7.2 基础上更新了 7.3 运行时数据）。 |

## 快速开始

### 1. 编译服务端

确认 `java -version` 与 `javac -version` 均指向 **Java 21**，然后执行：

```sh
# Linux / macOS
./gradlew jar -PskipHandbook=1

# Windows (PowerShell / CMD)
.\gradlew.bat jar -PskipHandbook=1
```

编译产物 `grasscutter-7.3.0.jar` 会生成在项目根目录。仅在需要编译游戏内手册时才去掉 `-PskipHandbook=1`（需要 Node.js，当前构建已损坏，运行服务端不依赖手册）。

以下命令可查看构建版本并在 `build/` 下独立运行回归测试和打包检查。无需启动服务端、安装资源包或连接 MongoDB。Windows 下将 `./gradlew` 替换为 `.\gradlew.bat`。

```sh
java -jar grasscutter-7.3.0.jar --version
./gradlew test checkArchitecture persistenceTest verifyServerJar -PexcludeTags=integration -PskipHandbook=1
```

升级前请阅读[服务端优化与验证](docs/server-optimization.md)，了解配置迁移、MongoDB 索引冲突处理、独立数据库测试和性能复测方法。

### 2. 启动服务端

新部署可以先生成配置，再离线检查。已有配置请跳过第一条命令。`--init-config` 拒绝覆盖现有文件。`--doctor` 和 `--plan` 只读取本地文件。

```sh
java -jar grasscutter-7.3.0.jar --init-config
java -jar grasscutter-7.3.0.jar --plan
java -jar grasscutter-7.3.0.jar --doctor --json
```

默认混合模式需要在检查前将资源放入 `resources/`。确认 MongoDB 可用后，从运行目录执行 `java -jar grasscutter-7.3.0.jar`。默认 HTTP 端口为 `8088`，游戏端口为 `22101`。仅运行调度服务时无需游戏资源，但需要设置可用的 `server.dispatch.regions`。

参阅[架构、运行模式和升级指南](docs/architecture.md)、[健康检查和监控](docs/operations-monitoring.md)、[文件备份和恢复](docs/astactl.md)。服务端仍使用单个 JAR，运维工具可选装 Python 3.10 及以上版本。

使用 `./gradlew :distZip -PskipHandbook=1` 可生成[便携发行包](src/dist/README.md)。压缩包位于 `build/distributions/Grasscutter-7.3.0.zip`，包含同一份可执行 JAR、Linux 和 Windows 启动脚本、运维工具与操作指南。

### 3. 安装客户端补丁

官方客户端会校验 region 签名，直连本地私服需要安装客户端补丁。Windows 用户可直接使用 [AstaLauncher](https://github.com/MeChen618/AstaLauncher) 自动管理国服/国际服 7.3.0 补丁并在退出后无损还原，也可按以下步骤手动安装本仓库附带的 OS 7.3.0 补丁：

1. 关闭游戏客户端，打开 `GenshinImpact_Data/Plugins/` 目录。
2. 备份原版 `Astrolabe.dll` 并将其重命名为 `Astrolabe_orig.dll`（同目录需保留配套的 OS 7.3.0 原版 `HYPass.dll`）。
3. 将本仓库的 [patch/Astrolabe.dll](patch/Astrolabe.dll) 复制到 `GenshinImpact_Data/Plugins/Astrolabe.dll`。

补丁默认连接 `http://127.0.0.1:8088`，并保留客户端原版 UID 显示。若服务端使用自定义登录 RSA 密钥，可通过环境变量 `ASTAPS_PASSPORT_PUBLIC_KEY` 指定对应的 XML 公钥文件。也可以改用 [GrasscutterTools](https://github.com/jie65535/GrasscutterCommandGenerator) 自带代理、Fiddler 或 mitmproxy 转发流量。

## Docker 部署

Docker Compose 已集成 Java 21、Gradle 和 MongoDB，无需在宿主机手动安装：

```sh
cp .env.example .env
# Linux 宿主机需先在 .env 中设置 ASTAPS_UID/ASTAPS_GID 为当前用户 ID，并预建挂载目录：
mkdir -p docker_volumes/astaps-run docker_volumes/astaps-dev/gradle-cache docker_volumes/astaps-dev/handbook-node-modules

docker compose up --build
```

后台启动可使用 `docker compose up -d`，接入服务端控制台使用 `docker compose attach astaps-run`。完整的端口说明（`docker-compose.yaml`）、MongoDB 连接、`astaps-dev` 开发容器与容器排错请参见 [Docker 指南](docs/docker.md)。

## 常用命令

游戏内命令以 `/` 开头，服务端控制台不需要。输入 `help` 查看命令列表，输入 `help <命令> [子命令...]` 查看语法与别名。控制台支持 Tab 补全，参数错误时会提示匹配语法。

玩家选择器支持 `@UID`、`username@` 和 `username@UID`。账号管理仅限服务端控制台。

```text
help teleport pos
give 202 --amount 3 @10001
```

详细说明见 [CLI 迁移文档](docs/cli-picocli-migration.md)；插件开发请参阅 [命令 API v5](docs/plugin-command-api-v5.md)。

## 常见问题与说明

<details>
<summary>旧安装升级后任务列表为空</summary>

新生成的配置默认开启任务。旧安装若任务列表为空，请检查 `config.json`（Docker 对应 `docker_volumes/astaps-run/config.json`）中的 `server.game.gameOptions.questing.enabled` 和 `server.game.enableScriptInBigWorld`，两项均应为 `true`。升级会保留已有配置中显式关闭的选项。`questing.triggerAllOnLogin` 保持 `false` 即可（仅控制登录时批量接取，并非任务总开关）。修改后请重启服务端。

</details>

<details>
<summary>编译报错提交方式与 Windows 终端编码</summary>

- 提交编译报错时，请保留控制台从 `FAILURE: Build failed with an exception` 开始至第一条 `error:` / `Caused by:` 的输出；`build/reports/problems/problems-report.html` 可能仅含弃用警告，不能单独定位编译失败。可使用 `.\gradlew.bat jar -PskipHandbook=1 --stacktrace` 获取完整报错。
- Windows 10 建议使用带中文字体的 Windows Terminal；在传统命令提示符中请先执行 `chcp 65001` 再启动 Java。日志文件统一以 UTF-8 写入。

</details>

## 参与贡献

欢迎提交 Issue 与 Pull Request，构建、测试及提交规范见 [`CONTRIBUTING.md`](CONTRIBUTING.md)。

## 许可

以 **GNU General Public License v3.0** 发布。见 [`LICENSE`](LICENSE)。

构建生成的 `grasscutter-7.3.0.jar` 中打包的第三方运行依赖均在归档内保留其各自的许可声明。

## 致谢

本服务器基于 **Grasscutter**。参考项目：**LunaGC**、**HunkyMeow**。

本仓库附带的客户端补丁 [patch/Astrolabe.dll](patch/Astrolabe.dll)（GPL-3.0）基于 [hk4e-patch-universal](https://github.com/KitsukiDev/hk4e-patch-universal)、[xeondev](https://git.xeondev.com/reversedrooms/hk4e-patch) 最初的 hk4e-patch 以及 [oureveryday](https://github.com/oureveryday/) 最初的 hk4e-patch-universal。

本仓库根目录的导入提交，按姓名列出了其承载作品的作者。

## 协议来源

协议定义来源于 **Shizuki♡**。NT 来自 **Shizuki♡**。

</details>
