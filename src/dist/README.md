# AstaPS 服务端发行包

使用 Java 21 启动服务。Windows 可将下文的 `./bin/Grasscutter` 换成 `.\bin\Grasscutter.bat`。也可以直接使用 `java -jar lib/grasscutter-7.3.0.jar`。自定义构建请替换为 `lib/` 下的实际文件名。启动脚本和 JAR 都以当前工作目录为运行目录。

## 从空目录开始

在可信的本机环境解压。将运行目录与程序分开，便于更新和回滚。从解压后的发行包根目录运行以下命令。

```sh
./bin/Grasscutter --version
mkdir ../astaps-state
cd ../astaps-state
../Grasscutter-7.3.0/bin/Grasscutter --init-config
../Grasscutter-7.3.0/bin/Grasscutter --plan
../Grasscutter-7.3.0/bin/Grasscutter --doctor --json
```

- 如果解压目录改过名称，请相应调整上面的路径。已有部署请先停服并备份，跳过初始化，直接对现有目录运行诊断。配置可能包含密码，只向管理员开放。
- 默认混合模式需要独立的 MongoDB 7.0 服务和外部资源。发行包不包含数据库、资源包或私人配置。缺少运行条件时，`--doctor` 会列出需要处理的问题并返回非零退出码。
- 独立调度节点可在初始化时加 `--mode=DISPATCH_ONLY`，需要配置调度区域、游戏库和账号库。部署前核实监听地址、端口、防火墙和节点间的私有配置。先限制在可信网络中。
- 从运行目录执行 `../Grasscutter-7.3.0/bin/Grasscutter -noconsole` 可在前台无控制台运行。更新时先等待原进程完成停服，再替换程序。需要回滚时恢复与旧版本对应的配置和数据。

## 运维

Python 3.10 以上版本可使用附带的命令行工具。以下命令从发行包根目录执行。

```sh
python3 -B tools/astactl --help
python3 -B tools/astactl wait-ready --timeout 90
python3 -B tools/astactl status --json
```

[状态与监控](docs/operations-monitoring.md)介绍了各类探针和指标的含义。[文件备份与恢复](docs/astactl.md)说明了归档范围和恢复步骤。文件备份不含 MongoDB，数据库请另行备份。开发、测试和 Compose 步骤需要完整源码检出。

本项目采用 [GPL v3](LICENSE)。源码见 [AstaPS](https://github.com/estliorius/AstaPS)，可按 `--version` 中的提交短哈希定位对应源代码。
