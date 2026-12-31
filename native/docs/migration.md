# 从 Java 版 MongoDB 离线迁移到 SQLite

`astaps migrate` 从本地四个 JSON Lines 文件迁移账号、玩家资料、货币和背包中的堆叠物品、常驻角色、队伍、已解锁的传送点、个人地图标记和收藏表情。显式配置型号和槽位后还可以[迁移装备](#可选的装备迁移)。[普通邮件](#可选的普通邮件迁移)和[任务、成就](#可选的任务和成就迁移)需要单独开启。**这是一部分游戏进度，不能用导出文件代替完整备份。** 请先让旧服停止写入，保留可回滚的 MongoDB 一致性备份。先在独立目录试迁，核对预演报告和玩家存档，再切换服务。

## 1. 从同一份快照导出

示例在 Bash 下使用 MongoDB Database Tools，假定本机数据库名为 `grasscutter`。请按旧配置调整数据库和连接方式。混合模式的四个集合都来自 `databaseInfo.game`。分服时，`accounts` 来自 `databaseInfo.server`，其余集合来自 `databaseInfo.game`。需要认证时使用交互提示或妥善保护的工具配置文件，不把口令写进命令行或历史记录。

```sh
set -eu
umask 077
mkdir export
mongoexport --db grasscutter --collection accounts --jsonFormat=canonical \
  --fields '_id,username,reservedPlayerId' --out export/accounts.jsonl
mongoexport --db grasscutter --collection players --jsonFormat=canonical \
  --fields '_id,accountId,nickname,signature,headImage,nameCardId,profileFrameId,nameCardList,costumeList,flyCloakList,traceEffectList,weaponSkinList,mapMarks,chatEmojiIdList,birthday,properties,teamManager,unlockedScenePoints,forceLockedScenePoints,pendingTransPointRewards,transPointRewardSnapshots' \
  --out export/players.jsonl
mongoexport --db grasscutter --collection avatars --jsonFormat=canonical \
  --fields '_id,ownerId,avatarId,trialAvatarId,bornTime,level,exp,promoteLevel,fetterLevel,fetterExp,flyCloak,costume,traceEffect,weaponSkinId,skillLevelMap,talentIdList,rewardedFetterLevels' \
  --out export/avatars.jsonl
mongoexport --db grasscutter --collection items --jsonFormat=canonical \
  --fields '_id,ownerId,itemId,count,level,exp,totalExp,promoteLevel,refinement,mainPropId,equipCharacter,locked,affixes,appendPropIdList,purchasedAppendPropIdList,definiteAppendPropIdList,tpsAccessoryIds' \
  --out export/items.jsonl
```

请保留完整的字段清单，包括区分装备和试用角色的 `level`、`trialAvatarId`。用户名、昵称、生日、地图标记名和签名都可能含个人信息，按敏感数据保护导出目录。不要导出密码、邮箱、IP 地址、会话、密钥、令牌或权限。迁移器只投影指定字段，额外的顶层字段只计数，不进入新库或诊断。手动使用 `mongoexport` 时会导出所选字段内的整个子文档。如果插件在地图标记或其他对象内保存了额外信息，建议改用[只读工具](mongo-export.md)在 MongoDB 端按字段筛选。

默认只允许目录中出现这四个普通文件，空集合也要有对应的空文件。`accounts` 至少有一条记录。使用 UTF-8，每行一个完整对象，不加空行，不用 `--jsonArray` 或 `--pretty`。支持 LF、CRLF 和无末尾换行。整数可用 JSON 整数、`{"$numberInt":"42"}` 或 `{"$numberLong":"42"}`，不会经浮点数转换。对象标识符支持 `{"$oid":"0123456789abcdef01234567"}`。拒绝重复键、过深嵌套、非法 UTF-8、符号链接文件和超限数据。

## 2. 预演和核对

```sh
astaps migrate export --json
```

省略目标路径时，`dryRun` 为真，不打开数据库。请核对四次导出的记录数与下表。预演无法识别导出前已过滤或遗漏的记录和字段。默认不读取生产服规则，跳过所有装备。

| MongoDB 集合 | 预演结果 |
| --- | --- |
| accounts | `counts.accounts` |
| players | `counts.players` |
| avatars | `counts.avatars + skipped.trialAvatars` |
| items | `counts.stackRows + counts.equipmentRows + skipped.equipmentRows`，未启用装备迁移时省略的 `counts.equipmentRows` 按 0 计 |

`counts.stacks` 是合并同类物品并加入货币后的总格数。`counts.balances` 是从玩家属性转换的正余额种类数之和。`counts.teams` 只统计来自原始数据的非空队伍，自动补建的队伍另计入 `counts.defaultTeams`。`skipped.extraFields` 和 `skipped.otherProperties` 分别统计未映射的顶层字段与玩家属性条目。嵌套对象仅取下表列出的内容。请一并检查 `excludedCategories`，它列出本工具不迁移的类别。

失败时退出码为 1，迁移报告的 `error` 含固定错误码、集合和从 1 开始的行号。行号 0 表示规则、文件或发布阶段错误。诊断不会输出路径、原始内容、账号标识或用户名。失败时只统计出错前已处理的部分，修复源数据并重新导出后再次预演。

### 可选的装备迁移

如需保留装备，在原生配置文件 `config.json` 的 `native` 对象内设置 `"rules": "rules.json"`。由管理员在 `rules.json` 里按旧服的 `itemId` 指定[装备槽位](equipment.md)。以下编号仅作演示。

```json
{"equipment":{"capacity":1024,"types":{"501":{"slot":1},"502":{"slot":1},"503":{"slot":2}}}}
```

预演和正式迁移都要显式指定同一份配置。第二条命令会创建新库，核对预演结果后再执行。使用这组命令时跳过第 3 步中的初始化和默认迁移命令。

```sh
astaps --config=config.json migrate export --json
astaps --config=config.json migrate export astaps.sqlite3 --json
```

仅当规则中存在 `equipment.types` 才启用。每名玩家按导出行序从 1 重新分配实例编号，同型号装备分别保留。迁入的实例计入 `counts.equipmentRows`，未映射的装备计入 `skipped.equipmentRows`，两者都不占普通背包格。

- 每件已映射装备要求 `count` 为 1、`level` 为 1 至 255。`equipCharacter` 对应本玩家的常驻角色 `avatarId`，缺失或为 0 表示未穿戴。`locked` 必须为布尔值，缺失时按未锁定处理。旧导出若遗漏这两个字段，应重新导出。
- 同一角色的同一槽位重复、穿戴者不存在或仅为试用角色、装备数超过 `capacity`（默认 1024），以及同一型号同时出现装备与堆叠或货币记录时，整批拒绝导入。
- `excludedCategories` 中的 `equipmentDetails` 包括经验、突破、精炼、主副属性、词缀、配件和收藏标记。这些细节不迁移。请在启用强化和分解前核对新服规则。

### 可选的普通邮件迁移

默认不读邮件。需要迁移时，先核实每封邮件的归属、附件和领取状态，按[只读导出说明](mongo-export.md#导出普通邮件)增加第五个文件 `mail.jsonl`。文件含发信人、标题和正文，须像原数据库一样保护。手工导出可以在完成上述四个集合导出后执行下列第一条命令。如果使用只读导出工具，直接从第二条命令开始。

```sh
mongoexport --db grasscutter --collection mail --jsonFormat=canonical \
  --fields '_id,ownerUid,mailContent,itemList,sendTime,expireTime,importance,isRead,isAttachmentGot,stateValue' \
  --out export/mail.jsonl
astaps migrate export --include-mail --json
astaps migrate export astaps.sqlite3 --include-mail --json
```

第二条命令只执行预演。核对结果后再用第三条命令建库，此后跳过第 3 步的默认迁移命令。可以同时加上 `--config=config.json` 校验装备类型和附件的背包限制。预演和正式迁移应使用相同配置。文件存在但没有传 `--include-mail` 时，命令返回 `MAIL_NOT_REQUESTED`。传入开关但缺文件也会失败。

- 每条记录都要有唯一的 `_id`，`ownerUid` 必须对应已迁移的玩家。普通收件箱的 `stateValue` 为 1。按每位玩家的文件行序重新分配邮件编号，保留发件人、标题、正文、发信和过期时间、星标、已读和已领状态。时间为 Unix 秒，范围不超过 4294967295，发信时间不能在未来。每人最多迁入 500 封，若超过新服配置的收件箱容量，先清理再发送新邮件。
- 导出邮件数应等于 `counts.mail + skipped.expiredMail + skipped.giftMail`。其中 `counts.unclaimedMail` 是迁入的、仍有附件待领取的邮件数。先按本次运行的时钟排除过期邮件，再跳过礼物箱（`stateValue=3`）。两次运行之间新过期的邮件会影响计数。其他邮箱类别会中止本次迁移。
- 迁移过程不会向背包发放物品。必须显式保存布尔值 `isRead` 和 `isAttachmentGot`。缺少标记时拒绝导入，已领取的附件在新服无法再领。每封最多 128 行附件，同种物品合并计数。仅接受 `itemLevel=1`、确认是普通堆叠物品的附件。依据是六种已知货币或同一份导出中有普通堆叠记录，且无装备记录或装备规则冲突。
- 收到 `UNSUPPORTED_MAIL_ITEM` 或领取状态无法确认时，先在旧服核对处理，再重新导出。也可以不迁移邮箱，另行导出默认四个集合。不要通过手动补写领取状态或改动等级让预演通过。

### 可选的任务和成就迁移

先核对两个服的规则和奖励语义。在旧服处理明确待发的任务奖励，领取待领的成就和成就组奖励，再从同一停写快照重新导出所有集合。迁移器只写进度和历史标志，不发物品，不把旧服待发奖励转换为新服奖励。

1. 在新服配置文件的 `native.rules` 指定目标规则文件。新服必须有对应的 `world.quests`、`world.achievements` 和涉及的 `world.achievementGroups` 定义。
2. 在导出目录内创建 `progress-map.json`。它是单个 JSON 对象，最多 1 MiB。示例把旧服父任务 7100 映射为新服任务 1，把两个旧成就映射为新服成就 2、3，把旧成就组 7103 映射为新服组 4。示例编号均为演示值。

```json
{
  "quests": {"7100": 1},
  "achievements": {"7101": 2, "7102": 3},
  "achievementGroups": {"7103": 4}
}
```

每类映射都从旧服正整数编号指向不同的新服正整数编号。两个服编号相同也必须显式填写。仅迁移父任务可以只保留 `quests`，仅迁移成就可以省去 `quests`。省略不使用的类别，不写空对象。新服中凡包含已映射成就的组都必须映射，其他组不填。核实双方组内条件一致，避免旧组和新组的领奖资格不对应。

3. 在第 1 步的四个文件之外，只导出映射选中的集合。下列两个例子分别用于任务和成就。只读工具可[在数据库端进一步筛选嵌套字段](mongo-export.md#导出任务和成就)。

```sh
mongoexport --db grasscutter --collection quests --jsonFormat=canonical \
  --fields '_id,ownerUid,parentQuestId,state,isFinished,completionRewardGranted,childQuests' \
  --out export/quests.jsonl
mongoexport --db grasscutter --collection achievements --jsonFormat=canonical \
  --fields '_id,uid,achievementList,takenGoalRewardIdList' \
  --out export/achievements.jsonl
```

4. 先预演，确认记录数、映射及奖励历史后再执行第二条命令建库。两次应使用相同配置和同一份导出目录。有邮件文件时两次均加 `--include-mail`。这份配置中的装备映射和背包限制同样会生效。

```sh
astaps --config=config.json migrate export --include-progress --json
astaps --config=config.json migrate export astaps.sqlite3 --include-progress --json
```

**任务**按 `ownerUid` 和 `parentQuestId` 关联。同一玩家同一父任务只能有一份。仅 `state=PARENT_QUEST_STATE_FINISHED` 且 `isFinished=true` 才写入完成记录。接受 Java 枚举名或对应整数。失败和取消都跳过，不推断子任务分支。完成记录按目标规则写满进度，未知时间为 0。`completionRewardGranted` 为真时标记已领，旧档缺失或为 null 时也不补发，并统计为 `counts.unknownQuestHistories`。

**已接任务**仅在父任务状态为 `PARENT_QUEST_STATE_NONE`、`isFinished` 和 `completionRewardGranted` 均明确为假时检查 `childQuests`。其中至少一个子任务要处于 `QUEST_STATE_UNFINISHED`，有有效的正数 `acceptTime` 且没有结束时间。编号和所属父任务必须匹配，同一玩家的子任务不能重复归属。以当前进行中子任务最早的接取时间作为 `startedAt`，进度置 0，仍须满足所有新服前置条件。未导出子任务、时间不详或没有活动证据时跳过。涉及新服 `objectives` 分阶段目标的已接任务计入 `skipped.objectiveQuests`，请玩家进服后重新接取以初始化目标。时间均为 Unix 秒，不能晚于迁移时钟。手工导出 `childQuests` 会包含额外脚本数据，建议优先用只读工具。

**成就**按 `uid` 关联，每名玩家最多一份。逐个检查 `achievementList` 的十进制键与记录内的 `id` 相同。支持 `Status_UNFINISHED`、`Status_FINISHED`、`Status_REWARD_TAKEN` 或对应整数 1、2、3。总进度 `totalProgress` 必须为正，当前进度 `curProgress` 和完成状态必须一致。已完成条目写入目标规则的满进度，保留 `finishTimestampSec`，缺失时填 0。未完成的正进度仅在两服目标数相同时保留。

- `Status_REWARD_TAKEN` 或 `rewardClaimed=true` 都表示已经领取。撤销后仍按未完成保存，重新完成也不会再次发奖。旧档中未完成且缺少 `rewardClaimed` 的成就同样保护。即使当前进度为 0，也会为这两类记录保留禁止重发的标志。明确未领且进度为 0 的条目跳过。
- 映射成就组时需要数组 `takenGoalRewardIdList`。保留组的已领历史，即使组内成就后来被撤销。组已满足新服条件却没有领取记录会拒绝导入。
- 任务或成就已有进度时，导入记录必须满足新服的 `requires` 和 `requiresQuests`。仅保存防止重发标志的零进度条目不会解锁后续内容。

| 核对项 | 报告 |
| --- | --- |
| 任务行数 | `counts.quests + counts.acceptedQuests + skipped.unfinishedQuests + skipped.objectiveQuests + skipped.unmappedQuests` |
| 成就文档数 | `counts.achievementDocuments` |
| 全部成就条目 | `counts.achievements + counts.partialAchievements + skipped.untouchedAchievements + skipped.unmappedAchievements` |
| 未完成条目中的已领奖撤销记录、未知领奖历史 | `counts.revokedAchievements`、`counts.unknownAchievementHistories` |
| 组领取条目 | `counts.achievementGroupClaims + skipped.unmappedGroupClaims` |

`PROGRESS_NOT_REQUESTED` 表示目录里有进度文件但未开启选项。`PROGRESS_GROUP_MAP_MISMATCH` 表示成就组映射与关联成就不匹配。`PROGRESS_PREREQUISITE_MISSING` 表示缺少新服要求的前置完成记录。`PENDING_QUEST_REWARD`、`PENDING_ACHIEVEMENT_REWARD` 或 `PENDING_GROUP_REWARD` 表示存在待结算记录。请在旧服确认实际领取状态、核对映射，再从一致快照重新导出。不要直接改写领奖标志或删减行来通过校验。预演无法发现导出时遗漏的玩家、成就条目或映射。未映射的历史在新服没有防重复领取保护，启用奖励规则前应逐项确认。

### 映射和取舍

| 数据 | 处理 |
| --- | --- |
| 身份 | 用 `accounts._id` 关联 `players.accountId`，保留区分大小写的用户名和精确的 `players._id` 作为 UID。SQLite 内部账号 ID 重新分配。无玩家存档的账号必须有正的 `reservedPlayerId`，保留该 UID，暂不创建玩家存档。 |
| 资料 | 迁移昵称、签名、头像 `headImage`、名片 `nameCardId`、生日和 `properties.10013` 冒险等级。生日 0 月 0 日表示未设置。缺少昵称时用 Player 加 UID，缺少签名时留空，缺少头像或名片时填 0，缺少等级时填 1。 |
| 货币 | 按 Java `Inventory.getVirtualItemCount` 将属性 10015、10016、10025、10020、10027、10042 分别转成物品 201、202、203、106、107、204。零余额不占格。负余额及同一货币同时来自属性和背包的情况需要人工核实。原版树脂恢复、消费限制等逻辑不会继承。 |
| 物品 | 用 `ownerId` 关联玩家 UID。同一玩家、同一物品 ID 的普通堆叠文档累加。等级非零或含装备属性的记录按[装备迁移规则](#可选的装备迁移)处理，默认跳过。 |
| 角色 | 迁移常驻角色 ID，`bornTime` 对应 `obtainedAt`，缺失时为 0。保留等级、经验、突破等级和好感等级、经验作为存档字段。原生队伍功能只使用角色 ID。试用角色计入 `skipped.trialAvatars`，不授予永久所有权。战斗属性不迁移。 |
| 技能和天赋 | 按编号保留至多 128 个技能等级、64 个已解锁的天赋，等级范围 1 至 255。若非空，报告在 `counts.skillLevels` 和 `counts.talents` 中列出条目数。启用[训练规则](progression.md#角色技能天赋和好感)时请核对天赋顺序。 |
| 好感奖励 | 存在 `rewardedFetterLevels` 数组时，保留领取过的等级，已领数量记入 `counts.friendshipClaims`。缺失或为 null 且好感等级大于 1 时，设置 `fetterRewardFloor`，不再发放当前和此前等级的奖励。这类角色数记入 `counts.unknownFriendshipHistories`。无记录的计数项省略。 |
| 解锁和外观 | 保留 `profileFrameId`、已解锁的名片和四类外观列表，以及常驻角色的 `flyCloak`、`costume`、`traceEffect`、`weaponSkinId` 选择。选中的非零外观会并入对应列表，每类最多 4096 个，单个源列表中重复的编号会导致整批拒绝。仅保留数字，好友展示仍为私密。若有导入，报告的 `counts.cosmeticUnlocks` 为写入解锁列表的编号数，`counts.avatarCosmetics` 为常驻角色选中的非零外观数。 |
| 地图标记 | `mapMarks` 可以是手工导出的对象或只读工具导出的数组。忽略旧键，按场景、图层及向零取整后的 X、Z 识别同一位置。保留名称、坐标、类型、来源、任务与目标编号。坐标支持 JSON 数值和 MongoDB 的 `$numberInt`、`$numberLong`、`$numberDouble`，每轴必须有限且绝对值不超过 1000000。最多 150 个标记。位置重复、无效类型或坐标会中止迁移。导入数量记入 `counts.mapMarks`。 |
| 收藏表情 | 按原始顺序保留 `chatEmojiIdList`，最多 100 个不重复的正整数编号，分组列表初始为空。条目数记入 `counts.emojiIds`。不导入任何聊天内容。 |
| 队伍 | 读取 `teamManager.teams` 中的名称和角色顺序。`currentTeamIndex` 是队伍编号，`currentCharacterIndex` 从 0 开始。忽略空槽并计入 `skipped.emptyTeams`。未指定队伍时选编号最小的非空队，未指定成员时选首位。有角色但没有非空队伍时，取最小角色 ID 创建一队。 |
| 传送点 | 读取 `unlockedScenePoints`，把未知解锁时间和已结算标记写为 0，避免再次发奖。须在新服规则中存在对应场景和点位才可传送。探索度在下次新解锁时重算。旧服有强制锁定点、待结算奖励或奖励快照时拒绝迁移，先在旧服核查锁定条件和发奖流水。 |

**不迁移**旧密码或哈希、邮箱、权限、封禁状态、会话和令牌。未开启的普通邮件、未映射的任务与成就、子任务分支、礼物箱、好友、聊天、抽卡、活动、家园、商店限购、其他领奖流水及未列明的进度也不迁移。新服启用奖励规则前，请核查旧服已领取的奖励和限额，避免重复发放。

### 拒绝导入的情况

- 用户名必须非空白，最多 64 字节，不能含 `@`、句点或 ASCII 控制字符。昵称、队名最多 16 个 Unicode 码点，签名最多 140 个。等级范围为 1 至 255。
- 重复的账号、用户名、UID、文档 ID、同一账号的多份玩家档案、预留 UID 与玩家 UID 冲突、找不到所有者都会失败。没有 UID 的账号报 `MISSING_UID`，不会自动分配。请核查导出是否完整，在旧服完成账号和 UID 的绑定。
- ID 和堆叠数量为 1 至 2147483647 的整数。某一堆叠相加溢出或背包超过默认 4096 格时拒绝导入。每名玩家最多 1024 个常驻角色，每队 1 至 4 个不同且已拥有的角色，队号为 1 至 20。每人最多 128 个非空场景，每场景最多 4096 个点，合计最多 16384 个点。
- 按行读取，单行最多 1 MiB，全部文件合计最多 1 GiB、100 万条记录、25000 个账号。每名玩家的序列化存档最多 16 MiB，投影后的玩家存档合计最多 128 MiB。关联索引和 SQLite 暂存还会占用额外内存。超限会中止，不能把不同批次追加到同一数据库。

## 3. 创建独立新库并激活账号

仅当上述范围和跳过项都可接受时执行。示例在一个新的运行目录中使用默认配置的 `native.database` 路径，导出目录和目标数据库分开放置。

```sh
astaps --init-config
astaps migrate export astaps.sqlite3 --json
astaps check-db
astaps account list
astaps player show 99
```

请将示例 UID 99 换为实际 UID。路径相对于 `--root=DIR`。使用已有原生配置时省略初始化步骤，保证 `--config=FILE` 指向的配置中 `native.database` 与目标路径一致。迁移命令本身不修改配置。目标必须为全新文件，所在文件系统须支持硬链接。工具完成全部校验后在内存 SQLite 中创建账号和存档，通过 `Repository::backup` 校验并独占发布快照。已有目标、遗留 SQLite 日志文件或发布异常会导致失败，不会覆盖旧库。只有 `ok` 和 `published` 同时为真才表示发布成功。

迁入账号默认禁用，没有可用的登录密码。新库中会保存“待设置密码”标志，并用独立的随机字节填充固定长度的凭据字段。迁移不生成临时口令。管理员设置新口令时，服务器使用独立随机盐和 600000 次 PBKDF2-HMAC-SHA256 迭代。

`account show` 的 `passwordResetRequired` 为真时，直接启用会返回 `PASSWORD_RESET_REQUIRED`。设置密码和清除此标志在一次事务中完成，失败时仍保持锁定。重设密码不会自动启用账号。旧版原生数据库没有这个字段，打开时仍按原有格式处理。对于早期已迁入的账号，应继续手动确认是否完成了密码重设。

逐个确认身份、旧服封禁记录与访问资格后，先重设密码，再启用账号。密码从标准输入读取，长度为 8 至 1024 字节。

```sh
astaps account resetpassword 99
astaps account enable 99
astaps account show 99
```

启用前还应核对新服的背包容量、堆叠上限、场景和点位规则。切换后保留旧库只读备份。若要回滚，停止新服并恢复旧服和原数据库，切换后的新进度不会自动回写到 MongoDB。

## 4. 在临时目录测量批量导入

可用下面的命令评估本机的迁移时间。脚本只接收程序路径和合成账号数，不读取现有配置或真实导出。建议先用少量账号确认旧版耗时。

```sh
python3 -B native/tools/benchmark_migration.py astaps --accounts 32
python3 -B native/tools/benchmark_migration.py astaps --accounts 1000
```

`seconds` 包含启动进程、读取四个文件、建库、校验和发布快照的时间。计时不含生成数据和独立复核的时间。每个账号只有一个简短的玩家档案和一笔余额，不代表复杂存档的真实耗时。脚本逐个复核 UID、用户名、版本、昵称和余额，并检查外键、停用状态和是否存在会话。`pendingResets` 为待设置密码的账号数量。旧版本没有这个字段时输出 null。
