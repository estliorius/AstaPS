# 好友、屏蔽与离线私聊

游戏服务在 `/api/v1/social` 提供这组接口。所有请求都要带上 `Authorization: Bearer <token>`。服务端从会话中取得操作者 UID，参数里的 `targetUid` 只指定对方。UID 必须是 1 到 2147483647 的 JSON 整数。双方都要有账号，好友和私聊操作无需创建玩家存档或同时在线。[好友来访](visits.md)另要求双方会话有效且房主开放权限。

## 从添加好友到阅读第一条消息

下面假设两名玩家的 UID 分别为 101 和 202。每一步都由表中指定的玩家使用自己的令牌发送 `POST /api/v1/social`，并设置 `Content-Type: application/json`。请求只接受 `action` 和 `args` 两个字段，无需提供玩家存档版本。

| 玩家 | 请求体 | 成功时的 `data` |
| --- | --- | --- |
| 101 | `{"action":"friend.request","args":{"targetUid":202}}` | `{"targetUid":202,"status":"outgoing"}` |
| 202 | `{"action":"friend.accept","args":{"targetUid":101}}` | `{"targetUid":101,"status":"friends"}` |
| 101 | `{"action":"chat.send","args":{"targetUid":202,"text":"明晚一起探索吗？"}}` | 一条带有服务端编号和时间的消息 |
| 202 | `{"action":"chat.history","args":{"targetUid":101,"limit":20}}` | 最近一页消息和当前未读数 |
| 202 | `{"action":"chat.read","args":{"targetUid":101,"messageId":73}}` | `{"readThrough":73,"unread":0}` |

最后一步的 73 是示例值，请替换为已展示消息的实际 `id`。202 可以在下次登录后再执行最后两步。私聊只保存在本地数据库，客户端主动拉取消息。聊天内容按纯文本处理，斜杠开头的文本也不会执行命令。

## 查看自己的列表

`GET /api/v1/social` 一次返回四个按 UID 升序排列的列表和未读消息总数。下面是上例中 202 在标记已读之前的响应。

```json
{
  "retcode": 0,
  "data": {
    "friends": [{"uid": 101, "readThrough": 0, "unread": 1}],
    "incoming": [],
    "outgoing": [],
    "blocked": [],
    "unread": 1
  }
}
```

`incoming` 是收到的好友申请，`outgoing` 是已发出的申请，`blocked` 是自己屏蔽的账号。这三个列表中的每一项只有 `uid`。好友列表还会返回自己在该对话中的已读位置和未读数。接口不展示登录名、其他玩家的存档、屏蔽名单或已读位置。

## 好友与屏蔽

以下动作的 `args` 均只包含 `targetUid`，响应的 `data` 包含 `targetUid` 和 `status`。

| 动作 | 规则 |
| --- | --- |
| `friend.request` | 发出申请后返回 `outgoing`。重复申请不会新增记录。对方已有申请时返回 `incoming`，仍需显式接受。已是好友时返回 `ALREADY_FRIENDS`。 |
| `friend.accept` | 仅接收方可接受待处理的申请。成功后双方都是好友，返回 `friends`。已是好友时重试仍返回 `friends`。 |
| `friend.decline` | 接收方拒绝申请，返回 `none`。 |
| `friend.cancel` | 发起方撤销申请，返回 `none`。 |
| `friend.remove` | 任一好友可解除关系，返回 `none`。 |
| `friend.block` | 加入自己的屏蔽名单，同时取消双方的申请或好友关系。重复操作均返回 `blocked`。 |
| `friend.unblock` | 移除自己设置的屏蔽，返回 `none`。双方都屏蔽过对方时，另一方的屏蔽仍然有效。 |

**解除好友关系或屏蔽对方会删除双方在当前数据库中的对话和已读位置。** 解除屏蔽后需重新申请好友，之前的消息不会恢复。账号停用后无法再发起操作，其他玩家仍可清理与该账号已有的关系。

每个账号最多有 60 名好友、50 个收到的申请、50 个发出的申请和 100 个屏蔽对象。发送申请和接受时都会检查双方的好友名额。达到限制分别返回 `FRIEND_LIMIT`、`REQUEST_LIMIT` 或 `BLOCK_LIMIT`。若接受时已满，原申请保留。

## 历史记录与已读位置

- `chat.send` 需要 `targetUid` 和 `text`。消息须为有效 UTF-8，最多 256 个 Unicode 码点，禁止空串、全由半角空格组成的文本和 ASCII 控制字符。返回的消息包含 `id`、`senderUid`、`targetUid`、`text` 和 `sentAt`，时间为 Unix 秒。编号递增，可能不连续。重发同一文本会产生新消息。
- `chat.history` 需要 `targetUid`，可选 `limit` 和 `beforeId`。每次默认获取最近 20 条，允许 1 到 50 条。每页的 `messages` 从旧到新排列，`hasMore` 为真时将本页首条的 `id` 作为下一次的 `beforeId`，获得严格早于它的消息。查询不会自动标记已读。
- `chat.read` 需要 `targetUid` 和 `messageId`。指定的消息必须仍在当前对话中，否则返回 `MESSAGE_NOT_FOUND`。该操作把自己的已读位置推进至指定编号，包含该条消息。较早的确认不会让位置倒退。
- 每对好友合计仅保留最近 200 条消息，超出后最早的消息会被淘汰，即使尚未阅读。`chat.history` 和 `chat.read` 均返回当前对话的 `readThrough` 和 `unread`。初始位置为 0，未读数只统计仍然保留、由对方发送且编号大于已读位置的消息。

只有双方仍为好友且账号可用时才能收发、查看和标记消息。未建立好友关系会返回 `NOT_FRIENDS`。账号不存在、不可用或双方之间存在屏蔽时，申请和私聊会返回 `ACCOUNT_UNAVAILABLE`。业务错误通过响应中的 `error` 字段返回。

## 存储与备份

`io::xiaohua::social::Service` 在 `storage::Repository` 初始化数据库后打开同一 SQLite 文件。社交数据使用独立的 `social_*` 表和版本记录，不修改玩家存档版本。写操作在同一事务内检查账号、权限、屏蔽和名额，再更新关系与消息。数据库备份包含好友关系、屏蔽名单、已读位置和私聊原文。请限制数据库和备份的读取权限。删除当前对话不会清除已有备份中的数据。

## 资料展示与隐私

登录后可在 [玩家动作接口](operations.md) 使用以下操作。修改资料需要最新的玩家存档版本。所有编号仅表示本服记录，服务不提供图片或表情资源。

| 动作 | 参数示例 | 行为 |
| --- | --- | --- |
| `profile.unlock` | `{"type":"nameCard","id":51}` | 仅本地管理员。类型为 `nameCard`、`picture`、`frame`、`costume`、`flyCloak`、`traceEffect` 或 `weaponSkin`，每类最多 4096 个 |
| `avatar.appearance` | `{"avatarId":7,"type":"costume","id":81}` | 为本人角色选用已解锁的 `costume`、`flyCloak`、`traceEffect` 或 `weaponSkin`，0 表示恢复默认。仅记录编号，不校验模型适配性或提供美术资源 |
| `profile.nameCard` | `{"nameCardId":51}` | 选择已解锁名片 |
| `profile.picture` | `{"pictureId":7}` | 使用已拥有角色的编号或已解锁特殊头像 |
| `profile.frame` | `{"frameId":0}` | 0 移除头像框，其他值需先解锁 |
| `profile.showAvatars` | `{"avatarIds":[7,8],"visible":true}` | 顺序保存最多 12 个本人角色编号。默认隐藏，设为 false 时仍保留自己的选择 |
| `profile.showCards` | `{"nameCardIds":[51]}` | 最多 9 个已解锁名片编号。默认空列表，清空即取消展示 |
| `profile.emoji` | `{"emojiIds":[12,13],"setIds":[2]}` | 仅本人能查看。最多 100 个表情和 32 个分组，每个列表不得重复 |
| `mail.star` | `{"id":1,"starred":true}` | 标记或取消星标，不会自动领取、续期或标为已读 |

在 `POST /api/v1/social` 提交 `{"action":"friend.showcase","args":{"targetUid":101}}` 可查看好友主动展示的内容。只有双方账号可用、已成为好友并且没有屏蔽关系时才能读取。返回值只有 `avatarIds` 和 `nameCardIds` 两个列表。查询不会返回昵称、签名、生日、表情、其他角色或未公开的进度。
