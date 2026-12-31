# 二进制请求与存档版本

游戏节点提供 `POST /api/v1/packet`。登录后在 HTTP 请求头中传入 `Authorization: Bearer <token>` 和 `Content-Type: application/octet-stream`。每次提交一帧，成功后返回一帧。数据来自当前账号的存档和节点规则。该接口不处理客户端登录、加密传输、分片、压缩或异步推送。

先用 `GET /api/v1/player` 读取自己的存档。响应头中的 `ETag` 标识存档版本，例如 `"0"`。每次写入时都要把该值连同引号放入 `If-Match`。写入成功后，后续操作使用最新的 `ETag`。同一版本只能提交一次。只读请求会返回实际读取的版本，心跳无需读取存档。

`GET /api/v1/protocol` 的 `data.handlers` 列出可执行的请求。命令表中其他消息可以通过命令行检查和编解码。服务只执行本页所列的处理器。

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

## 支持的 26 种请求

表中的 `Req` 对应同名前缀的 `Rsp`。两个使用通知的请求单独标明回复类型。

| 请求 | 写存档 | 字段及行为 |
| --- | --- | --- |
| `PingReq` | 否 | 回传 `seq` 和 `client_time` |
| `GetPlayerSocialDetailReq` | 否 | `uid` 仅限本人，返回个人资料、生日和已完成成就数，回传 `param` |
| `GetOnlinePlayerInfoReq` | 否 | 按 `target_uid` 读取本人基本资料，不支持外部账号标识 |
| `SetPlayerNameReq` | 是 | `nick_name`，最多 16 个 Unicode 码点 |
| `SetPlayerSignatureReq` | 是 | `signature`，最多 140 个码点，空字符串可清除签名 |
| `SetPlayerBirthdayReq` | 是 | `birthday.month`、`birthday.day`，只能设置一次 |
| `GetAllMailReq` | 否 | 获取未过期邮件 |
| `GetAllMailNotify` | 否 | 返回一页 `GetAllMailResultNotify`，含未过期邮件 |
| `ReadMailNotify` | 是 | 按 `mail_id_list` 标为已读，返回 `MailChangeNotify` |
| `GetMailItemReq` | 是 | 按 `mail_id_list` 领取附件，返回实际发放清单 |
| `DelMailReq` | 是 | 按 `mail_id_list` 删除邮件，有效且有未领附件的邮件不能删除 |
| `DestroyMaterialReq` | 是 | 按 `material_list` 的 `guid` 和 `count` 丢弃本人物品，不返还材料 |
| `DailyAttendanceTakeRewardReq` | 是 | 领取规则中配置的固定每日奖励，未启用时拒绝。没有每日任务计分 |
| `CombineReq` | 是 | `combine_id`、`combine_count`，可选 `avatar_guid` 须已拥有。回复列出总消耗和单次产出 |
| `GetShopReq` | 否 | `shop_type = 1`，显示服务器商品、单价、限额及本期限购计数 |
| `_GetShopBatchReq` | 否 | `shop_type_list = [1]`，返回同一商店 |
| `BuyGoodsReq` | 是 | `shop_type = 1`、`goods.goods_id`、`buy_count`，忽略客户端声明的商品内容与价格 |
| `BatchBuyGoodsReq` | 是 | `shop_type = 1`，`buy_goods_list` 中各项指定 `goods.goods_id` 和 `buy_count` |
| `GetScenePointReq` | 否 | `scene_id`、可选本人 `belong_uid`，返回已解锁和配置中强制锁定的传送点 |
| `SceneTransToPointReq` | 是 | `scene_id`、`point_id`，只传送至已解锁且满足条件的点，坐标来自规则 |
| `_QuestQuickLaunchReq` | 是 | 按 `quest_id` 接取任务，不支持专注模式 |
| `TakeAchievementRewardReq` | 是 | 按 `id_list` 领取成就完成时保存的奖励快照 |
| `SetUpAvatarTeamReq` | 是 | `team_id` 和 `avatar_team_guid_list`，只编辑成员，当前角色由服务端队伍状态决定 |
| `ChangeTeamNameReq` | 是 | `team_id`、`team_name`，最多 16 个码点 |
| `ChooseCurAvatarTeamReq` | 是 | 切换至已有的 `team_id` |
| `ChangeAvatarReq` | 是 | 按 `guid` 切换队内成员，不接受同时移动或释放技能 |

## 数据约定与限制

- 玩家身份只取自会话。查询中的 UID 省略或为 0 时使用本人 UID。管理员授予物品、解锁传送点、记录任务或成就进度等操作均未开放为玩家数据包。
- 原生存档每种材料只保留一个堆叠，每种角色只保留一条记录。因此材料 GUID 使用物品编号，角色 GUID 使用角色编号。两者分别在自己的类别内查找。Protobuf JSON 中以十进制字符串表示 64 位 GUID，允许的编号范围为 1 至 2147483647。
- 邮件操作、批量购买、材料丢弃及成就领取每次接受 1 至 32 个不同编号，按输入顺序处理。整批共用一个版本，任一项失败都会取消整批。邮箱仅支持普通邮件，不接受 `is_collected = true`。
- `ShopGoods` 只有一个产出字段。二进制商店只列出单种产出的商品，多种产出的组合包可以通过 `GET /api/v1/catalog` 查询，再用 `POST /api/v1/actions` 的 `shop.buy` 购买。商店仅对限购商品记录购买次数。
- 邮箱与商店清单需能装入单帧。超大清单、完整背包与其他进度可用玩家或目录 JSON 接口查看。更多规则见[背包、邮件与交易](economy.md)和[世界进度与队伍](world.md)。

## 失败与重试

失败时先检查 HTTP 状态码，再读取 JSON 的 `error` 字段。无效帧返回 400。缺少写入版本返回 428 和 `REVISION_REQUIRED`。版本冲突返回 409 和 `CONFLICT`。未支持的命令返回 422 和 `UNSUPPORTED_PACKET`，规则拒绝也返回 422 并附带具体错误码。网络中断后重试原请求时应保留原始 `If-Match`。若出现冲突，先重新获取存档并核对交易结果。
