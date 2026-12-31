# 从 MongoDB 只读导出旧服进度

`astaps-mongo-export` 是独立的 Linux 工具，用来替代[离线迁移](migration.md)第 1 步的四次 `mongoexport`。它通过 MongoDB 官方 C 驱动在服务端筛选字段，默认写出四个规范扩展 JSON Lines 文件，随后自动执行一次完整的迁移预演。整个过程不启动 Java，不修改旧配置或 MongoDB，也不创建 SQLite 数据库。

**先停服，并停止所有其他写入。** 工具逐个读取集合，没有跨集合或跨数据库的快照隔离。请保留完整、可恢复的一致性备份，优先从该备份的隔离副本导出。只迁移[映射表](migration.md#映射和取舍)中的部分数据。

## 构建

在原生服务的构建依赖之外，安装 `pkg-config` 和提供 `libmongoc-1.0` 的官方驱动 1.x 开发包（例如 Debian 的 `libmongoc-dev`）。导出工具默认关闭，服务端无需链接 MongoDB 驱动。以下命令在仓库根目录执行。

```sh
cmake -S . -B build-native -DASTAPS_MONGO_EXPORT=ON
cmake --build build-native --target astaps-mongo-export astaps
```

投影使用 MongoDB 4.2 引入的 `$regexMatch` 等聚合表达式。集成测试使用 MongoDB 7.0。发布目录需要文件系统支持 Linux 的 `renameat2(RENAME_NOREPLACE)`。

## 配置和访问权限

使用可信的旧版 JSON 配置或仅包含所需项的私有副本。每个用到的数据源都要明确填写 `connectionUri` 和 `collection`。后者是数据库名。下面仅演示本地隔离副本的无认证配置。

```json
{
  "server": { "runMode": "HYBRID" },
  "databaseInfo": {
    "game": {
      "connectionUri": "mongodb://127.0.0.1:27017",
      "collection": "grasscutter"
    }
  }
}
```

| 旧版 server.runMode | accounts | players、avatars、items |
| --- | --- | --- |
| HYBRID 或省略 | databaseInfo.game | databaseInfo.game |
| GAME_ONLY、DISPATCH_ONLY | databaseInfo.server | databaseInfo.game |

分服时在 `databaseInfo` 下增加同格式的 `server` 对象。旧服若通过启动参数覆盖模式，请在副本中写明实际模式。工具只读取指定文件，配置上限为 4 MiB，不自动猜测连接地址或数据库名。

- 使用最小权限的只读账号，只允许查询所需集合。工具还会用 `nameOnly` 和 `authorizedCollections` 检查指定集合是否可见。四个集合必须实际存在，视图、不可见或缺失的集合会导致失败。允许空集合，但账号至少一条。
- 认证信息仅写入受保护的配置副本，建议文件权限为 `0600`。不要把连接串、口令放进命令行或日志。请核对 TLS 和副本集读取设置，避免读到滞后副本。
- 只投影迁移需要的字段，跳过邮箱、密码、密钥、会话、令牌、权限和封禁信息。玩家属性仅保留等级与六种货币，队伍仅保留选择索引、队名和成员。奖励快照只检查是否为空。保留名片、头像框、外观编号、技能等级、天赋编号和好感奖励领取记录，保留个人地图标记和收藏表情编号，忽略好友展示列表与可见性。地图标记只导出值中的指定字段，省略旧的键名和附加属性。未投影的字段不计入预演的跳过数量。用户名、昵称、生日、地图标记名和签名仍属敏感资料，请保护导出目录。

## 导出普通邮件

仅在有意迁移收件箱时加入 `--include-mail`。此时还需读取游戏数据库的 `mail` 集合。只读工具额外生成权限为 `0600` 的 `mail.jsonl`，其中包含个人邮件和附件信息。工具会过滤插件附加字段。过期邮件和礼物箱记录也会出现在导出文件中，预演和正式导入时分别统计跳过的数量。

```sh
umask 077
build-native/astaps-mongo-export --config=private/old.json --output=private/export-with-mail --include-mail
build-native/astaps migrate private/export-with-mail --include-mail --json
```

请先核对[邮件映射、附件限制和未领取数量](migration.md#可选的普通邮件迁移)。默认命令不会查询或输出邮件集合。

## 导出任务和成就

需要迁移进度时按[任务和成就迁移](migration.md#可选的任务和成就迁移)准备 ID 映射和目标规则。两个选项成对传入。这里的 `--config` 指向旧版数据库配置，`--rules` 指向新服的规则 JSON 文件本身，最多 4 MiB。后续 `astaps migrate` 使用指向同一规则文件的新服配置。

```sh
umask 077
build-native/astaps-mongo-export --config=private/old.json --output=private/with-progress \
  --progress-map=private/progress-map.json --rules=private/rules.json
build-native/astaps --config=private/new.json migrate private/with-progress --include-progress --json
```

工具先验证映射，再按所选类别从游戏数据库读取 `quests` 或 `achievements`。请给只读账号增加对应集合的读取权限。导出目录中会保留一份校验过的 `progress-map.json`，不复制规则文件和旧配置。任务投影归属、父任务编号、状态和领奖标志。状态为 NONE 时，额外投影子任务的父子编号、状态、接取与完成时间，用于判断是否已接。成就只投影归属、编号、状态、计数、完成时间和领取记录。每个集合还保留原始文档 ID。子任务条件计数、对话、任务变量和插件扩展字段不会写入。

检查 `records.quests`、`records.achievements` 与预演报告中的任务行数和成就文档数。文件内包含未映射条目，导入时会单独统计跳过数。明确待发的历史奖励会中止导出，需在旧服核对处理。若同时迁移邮件，以上两条命令都加 `--include-mail`。

## 导出和核对

选择自己控制的父目录，输出路径必须尚不存在。以下示例假定已准备好 `private/old.json`。

```sh
umask 077
build-native/astaps-mongo-export --config=private/old.json --output=private/export
build-native/astaps migrate private/export --json
```

第一条工具命令在同一父目录创建权限为 `0700` 的随机暂存目录，文件权限为 `0600`。预演通过后一次性发布目录，已有文件、目录和符号链接都不会被替换。普通错误会清理暂存目录。若进程被强制退出，请检查残留的 `.astaps-export-*` 目录并按敏感数据处理。

退出码为 0 且顶层 `ok` 为真表示导出成功。`records` 给出每个集合写出的行数。`validation` 是内置迁移预演报告，因此其中的 `dryRun` 为真、`published` 为假。第二条命令可独立复核该报告。请逐项对照旧库记录数，并核查跳过的装备、试用角色、空队伍和其他未迁移的内容。

导出文件保留装备的 `level`、`locked` 和 `equipCharacter`。未指定 `--rules` 时内置预演不读原生规则，所有装备均计入 `skipped.equipmentRows`。需要迁入装备时，请按[可选的装备迁移](migration.md#可选的装备迁移)设置型号和槽位，再用原生配置单独预演，例如 `build-native/astaps --config=config.json migrate private/export --json`。核对 `counts.equipmentRows` 后使用同一配置正式迁移。

失败时退出码为 1。`error` 提供错误码、阶段或集合名及行号。读源失败时请检查地址、认证、权限和 MongoDB 版本。`MISSING_COLLECTION` 表示未找到可见的普通集合。`validation.error` 表示投影未通过迁移校验，请查阅[拒绝导入的情况](migration.md#拒绝导入的情况)。驱动日志及原始错误文本不会写入报告。

每个集合的查询执行时间上限为 5 分钟，每批至多 128 条。单行至多 1 MiB，全部文件合计至多 1 GiB、100 万条记录、25000 个账号。通过预演后再按[创建独立新库并激活账号](migration.md#3-创建独立新库并激活账号)执行正式迁移。迁入账号默认禁用，须另行核实身份并重设密码。

## 手动集成测试

仅在本地 Docker 已缓存 `mongo:7.0` 时执行。脚本以临时端口绑定本机回环地址，数据库存放在临时内存文件系统中。它只使用合成数据和临时配置，结束时删除自己创建的容器。

```sh
python3 native/tests/mongo_export.py build-native/astaps-mongo-export build-native/astaps
```
