# 二进制请求与存档版本

游戏节点提供 `POST /api/v1/packet`。登录后在 HTTP 请求头中传入 `Authorization: Bearer <token>` 和 `Content-Type: application/octet-stream`。每次提交一帧，成功后返回一帧。数据来自当前账号的存档、社交记录和节点规则。账号认证由本服 HTTP 接口处理。[连接与进场](connections.md)定义认证后的状态转换与初始化快照。该接口接收完整、未压缩的帧，可使用 HTTPS。

修改存档前，先用 `GET /api/v1/player` 读取自己的存档。响应头中的 `ETag` 标识存档版本，例如 `"0"`。每次写入存档时都要把该值连同引号放入 `If-Match`。写入成功后，后续操作使用最新的 `ETag`。同一版本只能提交一次。读取存档的请求会返回实际读取的版本。心跳和社交操作无需 `If-Match`，也不返回存档版本。

`GET /api/v1/protocol` 的 `data.handlers` 列出可执行的请求。命令表中其他消息可以通过命令行检查和编解码。可以离线运行 `astaps protocol handlers --json` 查看请求和应答命令号以及存档版本要求。服务只执行本页所列的处理器。

## 心跳示例

帧按顺序包含以下字段。固定长度的整数使用大端序。头和正文分别遵循 Protobuf 编码。

| 字段 | 长度 | 示例十六进制 |
| --- | --- | --- |
| 起始标记 | 2 字节 | `45 67` |
| 命令号 | 2 字节 | `1e f1`，即 `PingReq` 的 7921 |
| 头长度 | 2 字节 | `00 02` |
| 正文长度 | 4 字节 | `00 00 00 04` |
| `PacketHead` | 最多 4096 字节 | `18 39`，即 `client_sequence_id = 57` |
| `PingReq` | 最多 1 MiB | `60 0b 68 25`，即 `seq = 11`、`client_time = 37` |
| 结束标记 | 2 字节 | `89 ab` |

可在本地用以下命令查看消息定义并验证示例正文。命令行处理的是单条 Protobuf 消息。

```sh
astaps protocol show PingReq
printf '%s' '{"seq":11,"client_time":37}' | astaps protocol encode PingReq
printf '%s' '600b6825' | astaps protocol decode 7921
```

完整请求帧为 `45671ef10002000000041839600b682589ab`。发送时使用这些十六进制数表示的 18 个原始字节。回复命令为 `PingRsp`（25922），头部保留序号 57，并用服务器当前 Unix 毫秒时间写入 `sent_ms`。正文返回相同的 `seq` 和 `client_time`。Protobuf 默认值可以省略，成功响应中的 `retcode = 0` 也遵循此规则。

## 心跳与玩家存档

表中的 `Req` 对应同名前缀的 `Rsp`。使用通知的请求单独标明回复类型。

| 请求 | 写存档 | 字段及行为 |
| --- | --- | --- |
| `UnionCmdNotify` | 是 | [批量个人请求](#批量个人请求)，读操作共享快照，所有写入一次提交 |
| `PingReq` | 否 | 回传 `seq` 和 `client_time` |
| `GetPlayerSocialDetailReq` | 否 | `uid` 仅限本人，返回个人资料、生日和已完成成就数，回传 `param` |
| `GetOnlinePlayerInfoReq` | 否 | 按 `target_uid` 读取本人基本资料，不支持外部账号标识 |
| `SetPlayerNameReq` | 是 | `nick_name`，最多 16 个 Unicode 码点 |
| `SetPlayerSignatureReq` | 是 | `signature`，最多 140 个码点，空字符串可清除签名 |
| `SetPlayerBirthdayReq` | 是 | `birthday.month`、`birthday.day`，只能设置一次 |
| `GetAllUnlockNameCardReq` | 否 | 查询已解锁的名片编号，也包括导入的当前名片 |
| `GetProfilePictureDataReq` | 否 | 查询已解锁的特殊头像和头像框编号 |
| `SetNameCardReq` | 是 | `name_card_id` 需要本人已解锁 |
| `AvatarChangeCostumeReq` | 是 | `avatar_guid` 和已解锁的 `costume_id`，0 表示恢复默认 |
| `_AvatarChangeTraceEffectReq` | 是 | `avatar_guid` 和已解锁的 `_trace_effect_id`，0 表示恢复默认 |
| `AvatarWearFlycloakReq` | 是 | 按 `avatar_guid_list` 批量设置已解锁的 `flycloak_id`，0 表示恢复默认 |
| `_AvatarChangeWeaponSkinReq` | 是 | 按 `avatar_guid_list` 批量设置已解锁的 `weapon_skin_id`，0 表示恢复默认 |
| `SetPlayerHeadImageReq` | 是 | `profile_picture_id` 选择本人已拥有的角色编号或已解锁头像 |
| `SetPlayerProfileFrameReq` | 是 | `profile_frame_id` 选择已解锁头像框，0 表示取消 |
| `UpdatePlayerShowAvatarListReq` | 是 | `show_avatar_id_list` 有序展示列表，`is_show_avatar` 控制好友可见性 |
| `UpdatePlayerShowNameCardListReq` | 是 | `show_name_card_id_list` 设置好友可以查看的名片编号，空列表表示取消展示 |
| `GetChatEmojiCollectionReq` | 否 | 返回本人的表情与分组收藏编号 |
| `SetChatEmojiCollectionReq` | 是 | `chat_emoji_collection_data` 中保存 `emoji_id_list` 和 `_emoji_set_id_list` |
| `ChangeMailStarNotify` | 是 | 按 `mail_id_list` 与 `is_star` 设置星标，不改变已读状态，回复 `MailChangeNotify` |
| `GetAllMailReq` | 否 | 获取未过期邮件 |
| `GetAllMailNotify` | 否 | 返回一页 `GetAllMailResultNotify`，含未过期邮件 |
| `ReadMailNotify` | 是 | 按 `mail_id_list` 标为已读，返回 `MailChangeNotify` |
| `GetMailItemReq` | 是 | 按 `mail_id_list` 领取附件，返回实际发放清单 |
| `DelMailReq` | 是 | 按 `mail_id_list` 删除邮件，有效且有未领附件的邮件不能删除 |
| `UseItemReq` | 是 | `guid` 是堆叠物品编号，`count` 是使用数量。可选包指定 `option_idx` 或只有一个编号的 `_option_idx_list`，同时传入时必须一致。仅支持无目标的物品包 |
| `DestroyMaterialReq` | 是 | 按 `material_list` 的 `guid` 和 `count` 丢弃本人物品，不返还材料 |
| `DailyAttendanceTakeRewardReq` | 是 | 领取规则中配置的固定每日奖励，未启用时拒绝。没有每日任务计分 |
| `CombineReq` | 是 | `combine_id`、`combine_count`，可选 `avatar_guid` 须已拥有。回复列出总消耗和单次产出 |
| `GetShopReq` | 否 | `shop_type = 1`，显示服务器商品、单价、限额及本期限购计数 |
| `_GetShopBatchReq` | 否 | `shop_type_list = [1]`，返回同一商店 |
| `BuyGoodsReq` | 是 | `shop_type = 1`、`goods.goods_id`、`buy_count`，忽略客户端声明的商品内容与价格 |
| `BatchBuyGoodsReq` | 是 | `shop_type = 1`，`buy_goods_list` 中各项指定 `goods.goods_id` 和 `buy_count` |
| `MarkMapReq` | 视操作 | `Operation_GET` 只读。用 `mark` 新增或删除，移动时还需 `old` |
| `GetScenePointReq` | 否 | `scene_id`、可选本人 `belong_uid`，返回已解锁和配置中强制锁定的传送点 |
| `SceneTransToPointReq` | 是 | `scene_id`、`point_id`，只传送至已解锁且满足条件的点，坐标来自规则 |
| `_QuestQuickLaunchReq` | 是 | 按 `quest_id` 接取任务，不支持专注模式 |
| `TakeAchievementRewardReq` | 是 | 按 `id_list` 领取成就完成时保存的奖励快照 |
| `SetUpAvatarTeamReq` | 是 | `team_id` 和 `avatar_team_guid_list`，只编辑成员，当前角色由服务端队伍状态决定 |
| `ChangeTeamNameReq` | 是 | `team_id`、`team_name`，最多 16 个码点 |
| `ChooseCurAvatarTeamReq` | 是 | 切换至已有的 `team_id` |
| `ChangeAvatarReq` | 是 | 按 `guid` 切换队内成员，不接受同时移动或释放技能 |
| `MoveTeamReq` | 是 | 将 `source_team_id` 移到 `target_team_id` 的位置，按编号顺移中间的现有队伍 |
| `AddBackupAvatarTeamReq` | 是 | 在 5 至 20 之间的首个空闲编号创建空队伍 |
| `DelBackupAvatarTeamReq` | 是 | 删除非当前的备用队伍 `backup_avatar_team_id` |
| `AvatarExpeditionAllDataReq` | 否 | 返回当前等级可用的路线、上限和按角色 GUID 索引的派遣状态 |
| `AvatarExpeditionStartReq` | 是 | 传入 `_basic_info_list`，每项含 `avatar_guid`、`exp_id` 和 `hour_time`。仅支持原始时长 |
| `AvatarExpeditionCallBackReq` | 是 | 按 `avatar_guid` 列表召回尚未完成的派遣，整批成败一致 |
| `AvatarExpeditionGetRewardReq` | 是 | 按 `avatar_guid` 领取，或只传 `_is_claim_all = true` 领取全部已完成的派遣 |
| `GetCompoundDataReq` | 否 | 返回等级已达标的加工配方、队列完成数、等待数和下次产出时间 |
| `PlayerCompoundMaterialReq` | 是 | `compound_id` 和 `count`，建立订单或追加同一配方 |
| `TakeCompoundOutputReq` | 是 | `compound_id`、`compound_group_id` 或 `_is_claim_all = true` 三选一，合并同类产物 |
| `ForgeStartReq` | 是 | 按 `forge_id` 和 `forge_count` 下单，可选本人已拥有的 `avatar_id` |
| `ForgeGetQueueDataReq` | 否 | 返回可用队列数、订单 ID、已完成和未完成数量、下一件与整单完成时间 |
| `ForgeQueueManipulateReq` | 是 | `forge_queue_id` 指定订单，`manipulate_type` 为 0 时领取，为 1 时取消并退还材料 |
| `_TakeAllForgeOutputReq` | 是 | 一次领取当前所有已完成的部分，任何一笔超出容量时整体回滚 |
| `AvatarUpgradeReq` | 是 | `avatar_guid` 与 `item_param_list`，每种升级材料只能出现一次 |
| `AvatarSkillUpgradeReq` | 是 | `avatar_guid`、`avatar_skill_id` 和 `old_level`，按规则扣除材料并返回新旧等级 |
| `UnlockAvatarTalentReq` | 是 | 按 `avatar_guid` 解锁下一项 `talent_id`，不能跳级 |
| `AvatarFetterLevelRewardReq` | 是 | `avatar_guid` 和 `fetter_level`，成功后返回一帧 `AvatarFetterRewardGetNotify` |
| `AvatarPromoteReq` | 是 | 按 `guid` 突破，校验当前等级上限、玩家等级和材料 |
| `TakePlayerLevelRewardReq` | 是 | 按 `level` 领取已解锁的等级奖励，返回冻结的 `reward_id` |
| `SetEquipAvatarPreviewReq` | 否 | 传 `avatar_guid`、非空 `equip_guid_list` 和 0 至 2 的 `index`。返回 `avatar_info` 试穿后和 `_preview_avatar_info` 试穿前的编号、技能及外观，不含战斗属性 |
| `SetEquipBatchReq` | 是 | 一次给 `avatar_guid` 穿戴 `equip_guid_list` 中的 1 至 32 件实例，槽位不可重复，服务端不自动挑选装备 |
| `WearEquipReq` | 是 | 将 `equip_guid` 实例穿戴给 `avatar_guid` 对应的角色 |
| `TakeoffEquipReq` | 是 | 卸下 `avatar_guid` 的 `slot` 槽位装备 |
| `SetEquipLockStateReq` | 是 | `target_equip_guid` 和 `is_locked`，解锁时布尔字段可以省略 |
| `SetEquipLockStateBatchReq` | 是 | `equip_guid_list` 和 `is_locked`，重复或未知实例导致整批失败 |
| `WeaponUpgradeReq` | 是 | 按 `target_weapon_guid` 强化一级，`item_param_list` 须与规则的本级价格完全一致，不接受用装备做材料 |

角色 GUID 使用本人角色 ID，装备 GUID 使用本人装备实例 ID，二者在 Protobuf JSON 中都用十进制字符串表示。锻造队列编号使用单调递增的订单 ID。超过无符号 32 位 Unix 秒范围的时间戳无法用队列消息表达，此时请使用 JSON 存档。所有写存档的协议先在内存中计算变更并编码应答。若应答无法编码，数据库保留原来的存档。

## 场景与交互

[详细参数和状态约束](areas.md)列出场景准入、实体编号和位置检查。除单独标明的通知外，均返回同名的 Rsp。

| 请求 | 行为 |
| --- | --- |
| `GetSceneAreaReq` | 返回场景编号，已到访时 `area_id_list` 含该区域。可选 `belong_uid` 只接受本人 |
| `GetMapAreaReq` | 列出配置中的全部区域，`is_open` 表示本人是否到访过 |
| `GetAreaExplorePointReq` | 按输入顺序返回各区累计探索点数 |
| `_GetMultiAreaExplorePercentReq` | 返回所选区域总点数占总上限的整数百分比 `_area_explore_percent` |
| `GetSceneNpcPositionReq` | 返回已到访场景中所选 NPC 的配置位置。省略列表时返回该场景全部 NPC，指定时最多 32 个不同 ID |
| `EnterWorldAreaReq` | 进入脚本场景。`area_type` 默认 1，禁止直接进入要求通过门到达的场景 |
| `SceneEntityMoveReq` | 仅允许移动本人。`motion_info` 仅接收 `pos`，坐标为有限整数，省略轴为零。服务端检查最大步长和场景半径 |
| `GadgetInteractReq` | 操作本场景的开关、门或宝箱。可选 `gadget_id` 必须与实体一致，`interact_count` 只能为 1。仅处理默认完成操作，不支持付费参数或开始阶段 |
| `NpcTalkReq` | 仅操作当前场景的 NPC。可选 `entity_id` 必须是本人 UID，`talk_id` 必须匹配 NPC 编号。响应中的 `cur_talk_id` 为该 NPC 编号 |
| `UnlockTransPointReq` | 调用 [`waypoint.discover`](world.md)，同时要求配置同号脚本场景与传送点，并在服务端确认玩家距传送点不超过 2 个单位 |
| `SelectWorktopOptionReq` | 校验当前实体、交互距离和可用选项，执行已配置的选项 |
| `_ExecuteGroupInterActionReq` | 仅接受当前场景内的交互和选项事件，来源必须为本人 |
| `EnterTransPointRegionNotify` | 服务端确认距离和前置条件后解锁传送点，返回 `ScenePointUnlockNotify` |
| `QuestTransmitReq` | 任务已完成且传送点已解锁时，前往对应目标 |
| `GetRegionSearchReq` | 读取区域的探索情况，返回 `RegionSearchNotify` |

## 世界时钟和路线

[规则与示例](navigation.md)

| 请求 | 写存档 | 行为 |
| --- | --- | --- |
| `PathfindingEnterSceneReq` | 否 | 检查当前场景、导航版本和返回出生点的路线 |
| `ToTheMoonEnterSceneReq` | 否 | 验证三维导航场景，拒绝客户端写入障碍物 |
| `ChangeGameTimeReq` | 是 | 按服务器配置调整个人世界时钟 |
| `ClientSetGameTimeReq` | 是 | 设定当日分钟数，拒绝超过上限的调整 |
| `ClientLockGameTimeNotify` | 是 | 暂停或恢复场景时钟，返回 `PlayerGameTimeNotify` |
| `QueryPathReq` | 否 | 从本人当前坐标计算满足场景步长限制的移动路径 |
| `ToTheMoonQueryPathReq` | 否 | 在当前脚本场景内计算路径，仍需逐步提交移动 |

## 活动与免费通行证

[规则与示例](seasons.md)

| 请求 | 写存档 | 行为 |
| --- | --- | --- |
| `GetActivityInfoReq` | 否 | 读取本服活动窗口与个人进度 |
| `ActivityTakeWatcherRewardReq` | 是 | 按活动和任务编号领取达标任务积分 |
| `SetBattlePassViewedReq` | 是 | 记录当前赛季的查看状态 |
| `TakeBattlePassMissionPointReq` | 是 | 领取已完成任务的通行证积分 |
| `TakeBattlePassRewardReq` | 是 | 领取已解锁的免费奖励档位 |
| `_BattlePassSetRewardPlanReq` | 是 | 选择服务端配置的奖励计划 |
| `_TakeDailyTaskScoreRewardReq` | 是 | 领取当日达标奖励或签到奖励 |

## 家园与家具

[规则与示例](housing.md)

| 请求 | 写存档 | 行为 |
| --- | --- | --- |
| `TryEnterHomeReq` | 条件 | 进入自己的家园需要存档版本。指定好友的 `target_uid` 发起[家园参观](visits.md)，由社交服务单独处理 |
| `HomeChangeEditModeReq` | 是 | 请求切换编辑模式 |
| `HomeEnterEditModeFinishReq` | 是 | 确认进入编辑模式 |
| `HomeUpdateArrangementInfoReq` | 是 | 校验家具库存与坐标并保存布置 |
| `FurnitureMakeReq` | 否 | 查询家具制作队列 |
| `FurnitureMakeStartReq` | 是 | 扣除材料，排队制作家具 |
| `FurnitureMakeCancelReq` | 是 | 取消制作并退还材料 |
| `TakeFurnitureMakeReq` | 是 | 领取已完成的家具 |
| `HomeResourceTakeHomeCoinReq` | 是 | 领取累积的家园币 |
| `GetHomeLevelUpRewardReq` | 是 | 领取家园等级奖励 |
| `GetFurnitureCurModuleArrangeCountReq` | 否 | 统计当前家具布置数量，返回 FurnitureCurModuleArrangeCountNotify |
| `HomeGetArrangementInfoReq` | 否 | 读取当前布置 |
| `HomeGetBlueprintSlotInfoReq` | 否 | 列出自己的蓝图 |
| `HomePreviewBlueprintReq` | 否 | 预览一个已保存的蓝图 |
| `HomeCreateBlueprintReq` | 是 | 保存当前布置为蓝图 |
| `HomeDeleteBlueprintReq` | 是 | 删除自己的蓝图 |

## 装备进阶

[规则与示例](gear.md)

| 请求 | 写存档 | 行为 |
| --- | --- | --- |
| `WeaponPromoteReq` | 是 | 按等级和材料条件突破武器 |
| `ReliquaryPromoteReq` | 是 | 按等级和材料条件突破饰品 |
| `WeaponAwakenReq` | 是 | 消耗指定副本精炼武器，保护已装备或锁定物品 |
| `ReliquaryUpgradeReq` | 是 | 升级饰品并校验材料 |
| `ReliquaryDecomposeReq` | 是 | 拆解指定饰品并发放材料 |
| `_SetReliquaryStarStateReq` | 是 | 标记或取消收藏饰品 |
| `SaveAvatarReliquaryFilterReq` | 是 | 保存角色筛选条件 |
| `SaveReliquaryWearCustomDataReq` | 是 | 保存配装预设 |
| `DeleteReliquaryWearCustomDataReq` | 是 | 删除配装预设 |
| `CalcWeaponUpgradeReturnItemsReq` | 否 | 计算单次升级多余的材料 |
| `GetAvatarReliquaryFilterReq` | 否 | 获取角色筛选条件 |
| `GetReliquaryWearCustomDataReq` | 否 | 获取已保存的配装预设 |

## 周期挑战塔

[规则与示例](tower.md)

| 请求 | 写存档 | 行为 |
| --- | --- | --- |
| `TowerAllDataReq` | 否 | 读取本周期楼层和个人进度 |
| `TowerTeamSelectReq` | 是 | 选取楼层和本人角色组成挑战队伍 |
| `TowerEnterLevelReq` | 是 | 开始下一关或重试未通过的关卡 |
| `TowerBuffSelectReq` | 是 | 选择本关提供的增益 |
| `TowerSurrenderReq` | 是 | 退出当次挑战 |
| `TowerGetFloorStarRewardReq` | 是 | 按楼层达成情况领取本期奖励 |

## 副本入口

使用玩家的只读存档版本。可在副本配置中成对指定 `sceneId` 和 `pointId`，指向一个已配置的世界传送点。无显式位置时，场景编号默认为 1，入口编号为副本编号。等级和剧情条件、领奖状态和冷却都由服务器判断。

| 请求 | 行为 |
| --- | --- |
| `DungeonEntryInfoReq` | 按 `scene_id`、`point_id` 或 `scene_point_id_list` 场景与点位对查询通关信息、推荐副本及下次开放时间 |
| `GetDailyDungeonEntryInfoReq` | 读取当前副本列表和个人开放状态，可按 `scene_id` 过滤 |
| `GetDungeonEntryExploreConditionReq` | 用 `dungeon_entry_config_id` 查询等级或前置剧情门槛。传入的位置必须与规则相符 |

## 多人匹配与房间

`scope=room` 的消息使用[房间](dungeons.md)版本。写操作请使用当前房间的 `version`，在 HTTP 的 `If-Match` 中放入带引号的十进制数，或在本机 KCP 的 `version` 字段中传入该整数。不要从个人存档、条件查询标签或上一场战斗推算版本。成功后如仍在房间，回复中的版本就是本次操作后的房间版本。进入新房间后，旧房间的版本立即失效。每位队员的 UID 来自当前会话。

| 请求 | 需要房间版本 | 行为 |
| --- | --- | --- |
| `_DungeonQuickOpenReq` | 否 | 按 `dungeon_entry_config_id` 用当前角色直接开始可单人参加的私密副本 |
| `PlayerGetForceQuitBanInfoReq` | 否 | 返回当前公开组队冷却的来源副本 `match_id` 与到期秒 `expire_time`，无冷却时均为零 |
| `DungeonPlayerDieReq` | 是 | 附 `dungeon_id`，只对本账号服务端判定的倒地状态发出求援，不会扣血或延长复活窗口 |
| `GetWorldMpInfoReq` | 否 | 读取本人当前是否已与其他成员组成队伍 |
| `PlayerApplyEnterMpReq` | 是 | 按大厅公布的房主 `target_uid` 和大厅版本提交申请。申请在等待期间不占位 |
| `PlayerApplyEnterMpResultReq` | 是 | 房主处理 `apply_uid` 的申请。仅 `is_agreed=true` 发出邀请，申请人仍需加入 |
| `PlayerStartMatchReq` | 否 | 用当前出战角色公开匹配。传 `match_type=1` 和 `dungeon_id`，此处 `match_id` 约定为副本编号 |
| `PlayerCancelMatchReq` | 是 | 在大厅阶段主动离队，要求 `match_type=1` |
| `PlayerConfirmMatchReq` | 是 | 房主设置准备状态，传 `match_type=1` 和 `is_agreed` |
| `PlayerGuestConfirmMatchReq` | 是 | 其他成员设置自己的准备状态 |
| `ChangeMpTeamAvatarReq` | 是 | 传自己的角色 GUID 及只包含同一 GUID 的列表，角色切换后需重新准备 |
| `PlayerEnterDungeonReq` | 是 | 房主确认副本编号后开战，其他人必须已准备 |
| `StartCoopPointReq` | 是 | 指定本场 `coop_point`，激活队员间的合作目标 |
| `DungeonWayPointActivateReq` | 是 | 用 `way_point_id` 激活当前关的团队中继点 |
| `DungeonSlipRevivePointActivateReq` | 是 | 传入当前关的 `slip_revive_point_id`，为自己绑定复活点 |
| `DungeonDieOptionReq` | 是 | 仅支持 `die_option=3`，服务器检查自己的倒地状态和剩余次数 |
| `DungeonRestartReq` | 是 | 房主在战斗结束后重置为大厅状态 |
| `PlayerQuitDungeonReq` | 是 | 离队，可校验 `point_id`。进行中的试炼会被放弃 |
| `BackMyWorldReq` | 是 | 主动离队，最后一位成员离开时关闭房间 |
| `SceneKickPlayerReq` | 是 | 房主在非战斗阶段移出 `target_uid` |
| `PlayerChatReq` | 是 | 仅接受 `chat_info.text` 文本。可选 `chat_info.uid` 必须是本人，`channel_id` 必须是房间编号 |

完整队伍、邀请、消息和行动者使用 `GET /api/v1/dungeons` 同步。轮到本人时通过同一接口 POST 提交 `turn`，超时则提交 `skip`。服务器不会根据客户端自报的伤害或击败结果直接发奖。

## 调查目标与章节

[规则与示例](investigation.md)

| 请求 | 写存档 | 行为 |
| --- | --- | --- |
| `TakeInvestigationRewardReq` | 是 | 领取服务端确认完成的调查章节奖励 |
| `TakeInvestigationTargetRewardReq` | 是 | 领取调查目标奖励，按章节周期防止重复领取 |
| `GetInvestigationMonsterReq` | 否 | 读取配置在场景地标的调查对象与个人进度 |
| `QueryCodexMonsterBeKilledNumReq` | 否 | 按战斗胜利快照统计对应目标的击败次数 |

## 新玩家入门

[规则与示例](onboarding.md)

| 请求 | 写存档 | 行为 |
| --- | --- | --- |
| `SetPlayerBornDataReq` | 是 | 仅无角色的存档可选取一次配置中的初始角色，可同时设置昵称 |
| `_UiSettingInputTypeNotify` | 是 | 保存输入方式并原样应答，支持键盘、手柄和触屏 |
| `PushTipsReadFinishReq` | 是 | 按 push_tips_id 标记服务器配置的教程已读 |

## 料理和快捷补给

[规则与示例](supplies.md)

| 请求 | 写存档 | 行为 |
| --- | --- | --- |
| `PlayerCookArgsReq` | 否 | 按食谱和持有材料查询料理参数 |
| `PlayerCookReq` | 是 | 扣除材料并按熟练度和每日限制制作料理 |
| `GetWidgetSlotReq` | 否 | 查看已配备的快捷栏 |
| `_GetWidgetQuickSlotListReq` | 否 | 查看快捷栏设置与物品编号 |
| `_SetWidgetQuickSlotListReq` | 是 | 设置多项快捷补给 |
| `SetWidgetSlotReq` | 是 | 切换已配备的快捷栏 |
| `SetUpLunchBoxWidgetReq` | 是 | 保存餐盒中的料理选择 |
| `QuickUseWidgetReq` | 是 | 使用当前选中的补给，检查数量和冷却 |
| `WidgetDoBagReq` | 是 | 使用背包内指定的补给 |

## 场景剧情与临时实体

[场景剧情规则和消息字段](scenarios.md)

| 请求 | 写存档 | 行为 |
| --- | --- | --- |
| `QuestCreateEntityReq` | 是 | 按当前剧情与阶段在本场景召入一名已声明的角色或机关。位置来自脚本 |
| `QuestDestroyEntityReq` | 是 | 按当前场景和阶段撤出指定的临时实体，保留使用记录 |
| `QuestDestroyNpcReq` | 是 | 撤出正在参与该剧情的临时 NPC |
| `ClientScriptEventNotify` | 是 | 操作当前任务演员，事件 1 交互，事件 2 选择已声明的选项 |
| `ExecuteGadgetLuaReq` | 是 | 触发当前剧情开关的服务端配置步骤，可用 `param1` 指定选项。不接受代码 |
| `CutSceneFinishNotify` | 是 | 确认唯一匹配的剧情过场，校验当前阶段和最短停留时间 |

## 剧情与交付

[任务链与对话](stories.md)

| 请求 | 写存档 | 行为 |
| --- | --- | --- |
| `PersonalLineAllDataReq` | 否 | 查询已解锁剧情与前置任务 |
| `UnlockPersonalLineReq` | 是 | 接取符合前置条件的剧情 |
| `GetQuestLackingResourceReq` | 否 | 按剧情编号查询尚未满足的前置条件 |
| `_AnecdoteGetDataReq` | 否 | 列出剧情进度和完成状态 |
| `_AnecdoteFinishReq` | 是 | 仅在剧情真正完成后领取奖励 |
| `QuestUpdateQuestVarReq` | 是 | 仅接受当前对话阶段、顺序号与一项已定义的选项 |
| `ItemGivingReq` | 是 | 核对剧情阶段、交付区域和完整材料清单，扣除物品后推进剧情 |

## 多轮连战

[规则与示例](challenge.md)

| 请求 | 写存档 | 行为 |
| --- | --- | --- |
| `LeyLineChallengeGetDataReq` | 否 | 查询连战赛程、当前轮次和奖励状态 |
| `LeyLineChallengeGetAvatarListReq` | 否 | 列出可供组队的已拥有角色 |
| `LeyLineChallengeSetTeamReq` | 是 | 保存各轮编队草稿，同一角色只能参加一轮 |
| `LeyLineChallengeEnterReq` | 是 | 核验编队并进入挑战，固定关卡规则和角色属性 |
| `LeyLineChallengeSetRoundTeamReq` | 是 | 调整指定轮次的编队 |
| `LeyLineChallengeStartReq` | 是 | 开启本轮。回合操作使用 `challenge.turn` |
| `LeyLineChallengeRetryReq` | 是 | 按原编队重试，已经使用的回合仍计入成绩 |
| `LeyLineChallengeTerminateReq` | 是 | 提前退出，不发首通奖励 |
| `LeyLineChallengeTakeRewardReq` | 是 | 整笔领取已结算的首通物品 |

## 实时遭遇与移动

[瞄准、技能和批量操作的约定](field.md)

| 请求 | 写存档 | 行为 |
| --- | --- | --- |
| `EntityForceSyncReq` | 是 | 只接受自己的实体和整格位置，按所在场景或实时遭遇检查速度与障碍物 |
| `EvtDoSkillSuccNotify` | 是 | 依据服务器属性、目标、射程及冷却执行技能 |
| `EvtAvatarEnterFocusNotify` | 是 | 开启水平瞄准，非零的 `focus_forward` 指定中心线 |
| `EvtAvatarUpdateFocusNotify` | 是 | 仅在已进入瞄准时调整方向 |
| `EvtAvatarExitFocusNotify` | 是 | 离开瞄准 |
| `EvtSetAttackTargetNotify` | 是 | 锁定可见目标，省略目标编号取消锁定 |
| `SeeMonsterReq` | 是 | 保存指定敌人在当前时刻的可见状态 |
| `MonsterAlertChangeNotify` | 是 | 核对 1 至 8 名敌人的攻击预警，拒绝客户端改写仇恨 |
| `CombatInvocationsNotify` | 是 | 同一事务中最多移动和选敌各一次，不接收命中、治疗或伤害结算 |

## 区域建设和声望

[规则与示例](civic.md)

| 请求 | 写存档 | 行为 |
| --- | --- | --- |
| `PlayerOfferingReq` | 是 | 按配置捐建当前区域，服务端计算材料和本阶段上限 |
| `TakeOfferingLevelRewardReq` | 是 | 领取已达到的建设阶段奖励 |
| `LevelupCityReq` | 是 | 提交当前城市的升级材料，最多推进到下一阶段 |
| `GetCityReputationMapInfoReq` | 否 | 查询已配置区域的声望进度 |
| `GetCityReputationInfoReq` | 否 | 查看对应区域任务、探索及声望等级 |
| `TakeCityReputationLevelRewardReq` | 是 | 领取声望等级奖励 |
| `TakeCityReputationExploreRewardReq` | 是 | 核验探索记录后领取区域奖励 |
| `TakeCityReputationParentQuestReq` | 是 | 按已完成的任务领取声望与物品 |

## 换装和物品保护

[规则与示例](presets.md)

| 请求 | 写存档 | 行为 |
| --- | --- | --- |
| `GetReliquarySetSchemeReq` | 否 | 读取套装筛选方案 |
| `SaveReliquarySetSchemeReq` | 是 | 保存或删除套装筛选方案 |
| `SetReliquaryDefaultSchemeReq` | 是 | 变更套装的默认方案，返回当前锁定选项 |
| `GetReliquaryLockGeneralOptionReq` | 否 | 查询自动保护选项与默认方案 |
| `SetReliquaryLockGeneralOptionReq` | 是 | 修改保护偏好，返回当前锁定选项 |
| `ReliquaryFilterStateSaveNotify` | 是 | 保存筛选条件，返回确认后的过滤状态 |

## 目标升级和成就组

[规则与示例](progression.md)

| 请求 | 写存档 | 行为 |
| --- | --- | --- |
| `AvatarPromotionLevelReq` | 是 | 按目标等级自动核算材料与费用，不越过突破上限 |
| `TakeAchievementGoalRewardReq` | 是 | 按编号批量领取已完成的成就组奖励，使用完成时保存的奖励清单 |

## 场景设施

[规则与示例](facilities.md)

| 请求 | 写存档 | 行为 |
| --- | --- | --- |
| `EvtAvatarLockChairReq` | 是 | 在附近预约已配置的座位，核对位置和朝向 |
| `EvtAvatarSitDownNotify` | 是 | 本人在预约有效时坐下 |
| `EvtAvatarStandUpNotify` | 是 | 本人起立并释放当前座位 |
| `HitTreeNotify` | 是 | 按当前位置、可见性和冷却采集指定树木 |
| `GetHomeExchangeWoodInfoReq` | 否 | 查询家园木材兑换额度和已用数量 |
| `CreateVehicleReq` | 是 | 在附近站点调度配置中的载具 |
| `VehicleInteractReq` | 是 | 本人上下车，行程由设施规则和场景坐标约束 |

## 家园邀约与互动

[规则与示例](residents.md)

| 请求 | 写存档 | 行为 |
| --- | --- | --- |
| `HomeAvatarSummonEventReq` | 是 | 按已摆放的家具和角色发起限时邀约，返回可互动事件 |
| `HomeAvatarSummonFinishReq` | 是 | 核对邀约、谈话、费用和有效期，完成后生成待领奖励 |
| `HomeAvatarTalkReq` | 是 | 每日交流或为当前邀约选择一个话题 |
| `HomeAvatarRewardEventGetReq` | 是 | 领取结算时保存的物品和好感奖励 |
| `HomeResourceTakeFetterExpReq` | 是 | 按角色提取累积的家园好感经验 |

## 实时战斗技能与投射物

[规则与示例](field.md)

| 请求 | 写存档 | 行为 |
| --- | --- | --- |
| `ClientAbilityInitFinishNotify` | 是 | 为当前角色选择一至四个场内技能 |
| `ClientAbilitiesInitFinishCombineNotify` | 是 | 在自己的实体上初始化技能列表 |
| `ClientAbilityChangeNotify` | 是 | 更换已装配技能，保留原有冷却和序号 |
| `AbilityInvocationsNotify` | 是 | 按递增事件号使用一次已装配技能 |
| `EvtBulletMoveNotify` | 是 | 核验指定弹体的当前整数坐标 |
| `EvtBulletHitNotify` | 是 | 按服务端判定核对命中点和敌人编号 |
| `EvtBulletDeactiveNotify` | 是 | 确认指定弹体的最终位置 |

## 场景水域与交互

[规则与示例](hazards.md)

| 请求 | 写存档 | 行为 |
| --- | --- | --- |
| `WorldPlayerReviveReq` | 是 | 按倒地记录与复活倒计时移到服务端安全坐标 |
| `AvatarDieAnimationEndReq` | 是 | 本人确认倒地动画已结束，复活仍须满足时间条件 |
| `SceneEntityDrownReq` | 是 | 核对本人所在水域与经过时间后确认倒地 |
| `PersonalSceneJumpReq` | 是 | 按服务端映射的入口校验场景、标记与距离 |
| `ExitTransPointRegionNotify` | 是 | 核对玩家已经离开已发现的传送点区域 |
| `ExecuteGroupTriggerReq` | 是 | 按场景配置的名称和实体号执行开关交互 |

## 临时角色试炼

[规则与示例](trials.md)

| 请求 | 写存档 | 行为 |
| --- | --- | --- |
| `EnterTrialAvatarActivityDungeonReq` | 是 | 选择当前开放的试炼，进入或恢复服务器配置的临时队伍 |
| `ReceivedTrialAvatarActivityRewardReq` | 是 | 领取试炼首胜奖励快照 |
| `GetAllSceneGalleryInfoReq` | 否 | 查询当前试炼的回合与目标进度，或实时战斗的时限、击败数、存活队员数和连锁次数 |

## 分阶段组合任务

[规则与示例](objectives.md)

| 请求 | 写存档 | 行为 |
| --- | --- | --- |
| `AddQuestContentProgressReq` | 是 | 按目标类型和编号提交已积累的进度 |
| `_AddQuestContentProgressBatchReq` | 是 | 在同一存档版本提交多个不同的目标，失败时全部回滚 |
| `WatcherEventNotify` | 是 | 按观察目标编号提交已验证数量 |
| `WatcherEventStageNotify` | 是 | 同时核对当前阶段，不能重放以前的任务记录 |
| `WatcherEventTypeNotify` | 是 | 按触发类型、编号和当前阶段核验提交 |
| `CancelCoopTaskReq` | 是 | 放弃未完成的组合任务，重新接取时从头开始 |

## 场内敌人状态

[规则与示例](scene-sync.md)

| 请求 | 写存档 | 行为 |
| --- | --- | --- |
| `EntityAiSyncNotify` | 否 | 查询存活敌人的寻路可达性和警戒状态 |
| `EvtAiSyncCombatThreatInfoNotify` | 否 | 读取敌人对当前角色的追击、警戒与攻击预警 |
| `EvtAiSyncSkillCdNotify` | 否 | 查询各敌人的下一次移动、攻击和预警剩余秒数 |

## 场景装置与浮台

[规则与示例](devices.md)

| 请求 | 写存档 | 行为 |
| --- | --- | --- |
| `EvtCreateGadgetNotify` | 是 | 按实例所有者、模板和场景校验材料与距离，返回本次实例号 |
| `EvtDestroyGadgetNotify` | 是 | 拆除玩家在场景内放置的实例 |
| `UpdateAbilityCreatedMovingPlatformNotify` | 是 | 沿预设线路载人往返，按段检查移动与区域脚本 |
| `ObstacleModifyNotify` | 是 | 根据已配置的盒形路障启用或停用碰撞 |

## 商贩与议价

[规则与示例](bargains.md)

| 请求 | 写存档 | 行为 |
| --- | --- | --- |
| `GetAllActivatedBargainDataReq` | 否 | 查询当前地点可交易的全部商贩公开报价 |
| `GetBargainDataReq` | 否 | 读取指定交易的报价与剩余耐心 |
| `BargainOfferPriceReq` | 是 | 独立提交报价。成交时按实际价格扣费发货，未成交时记录还价和冷却 |

## 图鉴与线索

[规则与示例](journal.md)

| 请求 | 写存档 | 行为 |
| --- | --- | --- |
| `GetPushTipsRewardReq` | 是 | 逐项核对教程与图鉴条件，整批领取一次性奖励 |
| `SetCodexPushtipsReadReq` | 是 | 在满足前置图鉴和行动条件后记录阅读 |
| `GetMapMarkTipsReq` | 否 | 读取可用试炼的地图提示，遵循个人提示开关 |
| `SetOpenStateReq` | 是 | 仅修改配置准许的个人显示开关 |

## 实时换人和属性脉冲

[规则与示例](resonance.md)

| 请求 | 写存档 | 行为 |
| --- | --- | --- |
| `AvatarChangeElementTypeReq` | 是 | 在当前灯台切换出场角色的属性。应答使用 AvatarSkillDepotChangeNotify |
| `MassiveEntityElementOpBatchNotify` | 是 | 以本人当前格为中心施放范围脉冲，确认受理。命中与伤害由服务端结算 |

## 庭院方案与室内参观

[规则与示例](estates.md)

| 请求 | 写存档 | 行为 |
| --- | --- | --- |
| `HomeChooseModuleReq` | 是 | 检查舒适度和来访条件，解锁庭院方案 |
| `HomeChangeModuleReq` | 是 | 结算生产并切换庭院，保存当前布置 |
| `HomeModuleSeenReq` | 是 | 记录已经查看的已解锁庭院 |
| `HomeSaveArrangementNoChangeReq` | 是 | 核验未改动的布局并退出编辑 |
| `HomeSceneInitFinishReq` | 是 | 完成入户并返回可用传送点 |
| `HomeTransferReq` | 是 | 传送至当前庭院解锁的目标 |
| `HomeSceneJumpReq` | 是 | 往返庭院与对应观景室 |

## 饰品工坊与定向制作

[规则与示例](reclamation.md)

| 请求 | 写存档 | 行为 |
| --- | --- | --- |
| `GetReliquaryTransferReq` | 是 | 回收符合配方、未受保护的饰品，按累计进度发放奖励 |
| `GetReliquaryOfferingReq` | 是 | 向工作台供货换取积分，支持规则定义的材料或合格实例 |
| `GetReliquaryPurchaseReq` | 是 | 扣除积分和材料，按配方定向制作一件饰品 |
| `GetReliquaryDustReq` | 是 | 消耗材料申请新的副属性标签，等待确认 |
| `GetReliquaryDustSelectReq` | 是 | 选择采用新标签或保留原方案，结束本次改造 |
| `GetReliquaryRecommendationReq` | 否 | 根据已拥有的装备及筛选条件计算角色推荐方案 |

## 轨道交通与换乘

[规则与示例](transit.md)

| 请求 | 写存档 | 行为 |
| --- | --- | --- |
| `SnezhnayaTrainCallReq` | 是 | 在本人所在站点按已解锁线路召车并上车 |
| `SnezhnayaTrainSetDestReq` | 是 | 服务端校验起终站、经停顺序和轨道，逐站执行移动与区域脚本 |
| `_EnterMapLayerReq` | 是 | 切换当前场景已开放的交通图层 |

## 集市与补给

[规则与示例](exchange.md)

| 请求 | 写存档 | 行为 |
| --- | --- | --- |
| `GetShopmallDataReq` | 否 | 列出本服集市。可按指定类型查询 |
| `GetActivityShopSheetInfoReq` | 否 | 查询当前开放的集市货单 |
| `BuyResinReq` | 是 | 按规则扣除游戏内材料补充集市体力，每天最多一次 |
| `ReunionBriefInfoReq` | 否 | 查询本人已触发的集市回归委托和有效期 |

## 每日免费藏品

[规则与示例](draws.md)

| 请求 | 写存档 | 行为 |
| --- | --- | --- |
| `GetGachaInfoReq` | 否 | 查看本服每日免费藏品、心愿、余量和本人序号 |
| `GachaOpenWishNotify` | 是 | 打开本期心愿栏，原样返回已开启的期号和类型 |
| `GachaWishReq` | 是 | 在已开启的心愿栏中选取或取消目标 |
| `DoGachaReq` | 是 | 提交最新序号，领取藏品、重复件材料并结算保底 |

## 场景信号焰火

[规则与示例](fireworks.md)

| 请求 | 写存档 | 行为 |
| --- | --- | --- |
| `ReformFireworksReq` | 是 | 在信号台保存本服用的色彩、高度和大小方案 |
| `LaunchFireworksReq` | 是 | 按队列消耗物品并启动限时信号展示 |

## 冰灯工坊

[规则与示例](sculpture.md)

| 请求 | 写存档 | 行为 |
| --- | --- | --- |
| `IceCreatureSetTypeGadgetReq` | 是 | 选择已经解锁的工坊模型和替换选项 |
| `IceCreatureBuildReq` | 是 | 核验图层、位置、已选模型和旧作品，再建造或替换冰灯 |
| `IceCreatureGadgetRemoveReq` | 是 | 移除对应场景的一件作品 |
| `IceCreatureLikeReq` | 是 | 将自己的作品设为个人心选，每件至多一次 |

## 培养与装备顾问

[确认和角色战斗加成](advisor.md)

| 请求 | 写存档 | 行为 |
| --- | --- | --- |
| `GetGameplayRecommendationReq` | 否 | 读取本服账号实际持有的武器推荐或技能培养建议 |
| `WearTpsEquipReq` | 是 | 按角色和完整装备实例清单确认当前整套穿戴 |

## 独立手作展厅

[规则与示例](gallery.md)

| 请求 | 写存档 | 行为 |
| --- | --- | --- |
| `_BeyondCreateHallReq` | 是 | 建立本服个人展厅，默认隐藏 |
| `BeyondEnterDefaultHallReq` | 是 | 进入编号最小的展厅，返回选定场景与展位模板 |
| `BeyondHallSwitchSceneTemplateReq` | 是 | 更换当前展厅的模板并撤下旧展卡 |
| `BeyondChangeHallAvatarReq` | 是 | 选择自己拥有的角色并卸下本厅旧装扮 |
| `BeyondSaveCostumeReq` | 是 | 按保存序号校验外观编号、槽位和收藏条件 |
| `SetBeyondProfilePictureReq` | 是 | 设置或取消本服展厅专用头像 |
| `_GetBeyondPlayerInfoReq` | 否 | 查看本人的展厅进场状态 |
| `_GetBeyondPlayerSocialInfoReq` | 否 | 查看本人昵称、展厅头像与玩家等级 |
| `GetBeyondGachaInfoReq` | 否 | 查看与每日藏品共用的本服相册与领取序号 |
| `_BeyondDoGachaReq` | 是 | 使用每日藏品的免费额度，分享个人图册、心愿、保底和历史 |

## 无声航标训练

[规则与示例](beacons.md)

| 请求 | 写存档 | 行为 |
| --- | --- | --- |
| `CheckUgcUpdateReq` | 否 | 列出本服公开课目和本账号的私人训练引用 |
| `GetUgcBriefInfoReq` | 否 | 按版本化编号查看航标训练摘要 |
| `GetUgcReq` | 否 | 读取公开或本人的课目摘要，方向点列由本服规则和个人存档提供 |
| `MusicGameStartReq` | 是 | 启动本服无声灯位反应训练，采用现有的训练开始响应 |
| `_MusicGameBookStartReq` | 是 | 启动所选航标训练，冻结服务端判定窗口 |
| `_MusicGameBookSettleReq` | 是 | 按已保存的输入与服务端时间结算，拒绝客户端报分 |

## 已认证连接与进场

以下 6 种请求仅在游戏节点接入连接服务时生效。请求无需存档版本，不能变更账号或绕过认证。

| 请求 | 行为 |
| --- | --- |
| `GetOnlinePlayerListReq` | 读取当前节点中完成进场并自愿公开的队友。隐藏自己与双向屏蔽的账号 |
| `GetPlayerTokenReq` | 通过[本服二进制入口](connections.md#二进制入口)选择分区并获取短期进场票据。要求已经通过本服 Bearer 认证 |
| `PlayerLoginReq` | 校验本服会话、客户端版本与可选的本人 UID。只有二进制入口需要同时提交本次进场票据 |
| `EnterSceneReadyReq` | 核对进场编号，从 loading 进入 preparing |
| `SceneInitFinishReq` | 确认初始化完成 |
| `EnterSceneDoneReq` | 确认进入场景 |
| `PostEnterSceneReq` | 标记本次连接就绪 |
| `PlayerSetPauseReq` | 更新已就绪连接的暂停标记，不能暂停服务端时钟 |

## 好友、屏蔽、私聊和家园参观（14 种）

游戏节点接入 `social::Service` 后增加以下 14 个社交请求。直接构造 `Dispatcher` 时若省略第三个参数，以下请求不会列入 `data.handlers`，调用会返回 `UNSUPPORTED_PACKET`。社交操作与 [JSON 社交接口](social.md) 共用数据库和权限规则，无需创建玩家存档。凡有 `target_uid` 的社交请求都必须指定对方的 UID，范围为 1 至 2147483647。操作者和消息发送人只取自已认证会话。

| 请求 | 行为 |
| --- | --- |
| `GetPlayerFriendListReq` | 返回自己的好友 `friend_list`，不添加机器人 |
| `GetPlayerAskFriendListReq` | 返回自己收到的申请 `ask_friend_list` |
| `GetPlayerBlacklistReq` | 返回自己屏蔽的账号 `friend_brief_list` |
| `AskAddFriendReq` | 发出申请，忽略 `source_id`。对方已先申请时返回 `INCOMING_REQUEST`，由本人决定是否接受 |
| `DealAddFriendReq` | `deal_add_friend_result` 为 1 表示接受，0 或省略表示拒绝。其他值返回 `INVALID_FRIEND_DECISION` |
| `DeleteFriendReq` | 解除好友关系，同时删除双方在当前数据库中的对话和已读位置 |
| `PrivateChatReq` | 只接受 `text`，最多 256 个 Unicode 码点。保存后向发送方返回一帧 `PrivateChatNotify`，含 `chat_info` |
| `PullPrivateChatReq` | 查询一位好友的历史记录，`pull_num` 为 1 至 50，默认 20。用 `from_sequence` 获取严格早于该编号的消息 |
| `PullRecentChatReq` | 每位可私聊的好友只取最新一条消息，再按 `begin_sequence` 筛出编号更小的条目。取最近的 `pull_num` 条，范围 1 至 60，默认 60 |
| `GetFriendShowAvatarInfoReq` | 使用 `uid` 指定好友，返回其选择公开的角色编号。未公开时列表为空 |
| `SetFriendEnterHomeOptionReq` | 设置好友访问策略，返回 `PlayerHomeCompInfoNotify` |
| `PlayerApplyEnterHomeResultReq` | 审批当前 `apply_uid` 的请求，`is_agreed` 省略表示拒绝 |
| `HomeKickPlayerReq` | 指定 `target_uid` 请离一人，或只传 `is_kick_all:true` 取消全部访问和申请 |
| `ReadPrivateChatReq` | 请求没有消息编号。标记至服务端查询时该对话的最新一条，之后到达的消息仍未读。空对话无需更新 |

除 `PrivateChatReq`、`SetFriendEnterHomeOptionReq` 外，回复为同名前缀的 `Rsp`。列表中的 `FriendBrief` 仅填充 `uid`，不读取对方的存档、在线状态或已读位置。当前命令表没有添加和移除屏蔽的请求。屏蔽、解除屏蔽和撤回已发申请请使用 `POST /api/v1/social` 的 `friend.block`、`friend.unblock` 和 `friend.cancel`。

只有双方账号可用、互为好友且没有屏蔽时才可私聊。接收方主动拉取消息，支持离线保存。文本中的命令前缀没有特殊含义，图标和分享内容返回 `UNSUPPORTED_CHAT_CONTENT`。两个拉取请求都返回按编号升序排列的 `chat_info`，不会自动标为已读。分页参数为 0 等同省略。翻到上一页时传入当前页首条的 `sequence`。

`ChatInfo.uid` 是发送人，`to_uid` 是接收人，`is_read` 以本次调用者为准，本人发送的消息始终视为已读。`sequence` 使用数据库消息编号，`time` 使用 Unix 秒。这两个字段均为无符号 32 位整数，超出范围时省略对应字段。需要完整的 64 位编号或按指定编号确认已读时，请用 JSON 的 `chat.history` 和 `chat.read`。

## 批量个人请求

将 1 至 16 个个人请求按顺序放入 `UnionCmdNotify.cmd_list`。每项填写命令号 `message_id` 与序列化后的 Protobuf 正文 `body`，无需嵌套帧头。空正文可省略。单项正文不超过 64 KiB，整批输入正文合计不超过 256 KiB，返回正文合计不超过 512 KiB。回复为同名通知，列表顺序与输入一致，每项带相应的应答命令号和二进制正文。

整批需要同一份个人存档版本。所有操作共享一个时间点和私有存档副本，后面的查询可看到前面的修改。只包含读取的请求保留原版本。含写入的批次在所有应答编码成功后只提交一次，最多执行 32 个实际动作。个人资料、背包交易和任务等均遵守单条消息的授权与业务校验。嵌套批次、心跳、登录、房间和跨用户社交操作会被拒绝。遇到版本冲突，请先重新读取存档并核对实际状态。

## 数据约定与限制

- 玩家身份只取自会话。查询本人资料或传送点时，UID 省略或为 0 代表本人。管理员发放物品、强制解锁传送点、记录任务或成就进度等操作均未开放为玩家数据包。
- 原生存档每种材料只保留一个堆叠，每种角色只保留一条记录。因此材料 GUID 使用物品编号，角色 GUID 使用角色编号。两者分别在自己的类别内查找。Protobuf JSON 中以十进制字符串表示 64 位 GUID，允许的编号范围为 1 至 2147483647。
- 邮件操作、批量购买、材料丢弃及成就领取每次接受 1 至 32 个不同编号，按输入顺序处理。整批共用一个版本，任一项失败都会取消整批。邮箱仅支持普通邮件，不接受 `is_collected = true`。
- `ShopGoods` 只有一个产出字段。二进制商店只列出单种产出的商品，多种产出的组合包可以通过 `GET /api/v1/catalog` 查询，再用 `POST /api/v1/actions` 的 `shop.buy` 购买。商店仅对限购商品记录购买次数。
- 邮箱与商店清单需能装入单帧。超大清单、完整背包与其他进度可用玩家或目录 JSON 接口查看。更多规则见[背包、邮件与交易](economy.md)和[世界进度与队伍](world.md)。

## 失败与重试

失败时先检查 HTTP 状态码，再读取 JSON 的 `error` 字段。无效帧返回 400。写入存档时缺少版本返回 428 和 `REVISION_REQUIRED`。版本冲突返回 409 和 `CONFLICT`。未支持的命令返回 422 和 `UNSUPPORTED_PACKET`，规则拒绝也返回 422 并附带具体错误码。网络中断后重试存档写入时应保留原始 `If-Match`。若出现冲突，先重新获取存档并核对交易结果。私聊不使用存档版本，重发会新增消息。发送结果不明时先拉取历史记录核对。
