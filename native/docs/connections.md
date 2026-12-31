# 自有客户端连接与进场

游戏节点可以在同一账号下恢复进场步骤。OS、CN 是本服可配置的分区标签，使用项目自带的 7.3.0 消息描述。仅支持使用本服账号、可配置入口和传输方式的客户端。没有接入第三方账号或官方调度服务，未经修改的原版客户端不能直接连接。客户端不得发送第三方账号、设备标识、凭据或文件校验信息。

## 配置地区

`GET /api/v1/discovery` 返回应用名、协议版本 `7.3.0`、`editions` 和传输信息。默认两种分区都列出 `server.dispatch.regions` 中的公开地址，地区为空时使用 `local`。需要分流时，在已有配置中合并以下字段。所有分服节点都应使用相同的路由配置。

```json
{
  "native": {"clientRegions": {"OS": ["west"], "CN": ["east"]}},
  "server": {"dispatch": {"regions": [
    {"Name": "west", "Title": "西区", "Ip": "127.0.0.1", "Port": 22101},
    {"Name": "east", "Title": "东区", "Ip": "127.0.0.1", "Port": 22101}
  ]}}
}
```

设置了 `clientRegions` 后只发布列出的分区。未知名称、空列表和重复地区会令启动检查失败。地区信息只用于地址选择，同一个数据库中的访问范围由账号和会话决定。仅向验证过的本服地址发送登录凭据。外部网络部署需要有效的 TLS 证书。可用 [C++ 客户端的 HTTPS 模式](probe.md#跨设备连接自建节点)验证两个节点，执行进场流程并游玩。

## 二进制入口

自有客户端在登录节点取得本服 Bearer 会话后，可以直接向游戏节点的 `/api/v1/packet` 发送 `GetPlayerTokenReq`。也可以在开启本机 KCP 时通过该通道发送同样的二进制帧。每个请求都要携带与登录时相同的本服会话。正式跨设备部署应使用验证证书的 HTTPS。

客户端先从 `GET /api/v1/discovery` 核对应用、版本和地区地址。只对 `binaryEntry.request` 为 `GetPlayerTokenReq` 的节点使用这条流程。选择 `binaryEntry.channels` 中的分区编号，OS 为 1，CN 为 2。`sub_channel_id` 是对应 `editions` 列表中目标地区从 1 开始的下标。下例选择 CN 列表中的第一个地区。

```json
{"auth_appid":"io.xiaohua.astaps","client_version":"7.3.0","channel_id":2,"sub_channel_id":1}
```

- 可选 `uid` 与十进制字符串 `account_uid` 必须属于当前本服账号。请求不能附带 `account_token`、第三方认证或设备字段。
- 确认 `GetPlayerTokenRsp` 中的账号、UID、应用、版本和两个分区编号与请求一致。`tag` 为本次进场编号，`token` 为前缀 `local.` 的 30 秒票据。它只用于当前节点、账号、会话与本次进场，请勿记录、持久化或用它替换 Bearer。
- 发送 `PlayerLoginReq` 时同时填写 `client_version`、`target_uid` 和 `token`，随后按下节步骤 4 和 5 读取快照、完成进场。客户端可用 `GET /api/v1/connect` 确认当前地区与进场编号。没有额外的 `POST /api/v1/connect` 步骤。
- 响应丢失或票据过期时，尚未通过 `PlayerLoginReq` 的连接可以重新取票，原票立即失效。登录已通过时先查进场阶段，按 `next` 恢复。进入准备阶段后删除票据摘要。当前连接使用不同地区时要显式关闭再重新选区。
- 网页自动进场不能接管正在等待票据的连接。要切换到网页流程，先关闭连接或显式传入 `restart:true` 重新建连。账号退出和令牌更换同样使旧票据失效。

## 首次进入

1. 在登录节点调用 `POST /api/v1/login`，使用本地账号密码。后续每个请求都需要这个账号的 Bearer 会话，游戏节点每次都检查会话是否有效。
2. 在选定游戏节点执行 `POST /api/v1/connect`。默认实例的 JSON 参数为 `{"version":"7.3.0","edition":"CN","region":"local"}`。返回的 `data` 包含阶段、下一步消息名、进场编号 `enterSceneToken` 和空闲秒数。进场编号仅用于防止过期的进场操作，不能用来登录。
3. 向 [二进制接口](packets.md) 发送 `PlayerLoginReq`。必填字段为 `client_version`。可选字段为 `account_uid`、`target_uid`、`language_type`、`platform_type` 和 `platform`。用户名与账户编号不同。传入的编号必须与当前会话相符。
4. 读取 `GET /api/v1/connect/snapshot`。响应为七个顺序拼接的二进制帧，按每帧的头长度和正文长度读取。它们依次为 `PlayerDataNotify`、`PlayerTimeNotify`、`PlayerStoreNotify`、`AvatarDataNotify`、`QuestListNotify`、`AchievementAllDataNotify`、`PlayerEnterSceneNotify`。所有帧来自同一个玩家版本，HTTP 的 `ETag` 表示这个版本。内容是个人资料、材料、队伍、基础任务与成就的投影，全部存档仍通过 `GET /api/v1/player` 获取。
5. 按照 `next` 顺序发送 `EnterSceneReadyReq`、`SceneInitFinishReq`、`EnterSceneDoneReq` 和 `PostEnterSceneReq`。字段 `enter_scene_token` 填入步骤 2 的编号。上一步响应遗失时允许重复该步。跳步、回退和过期编号均会被拒绝。就绪后的 `PlayerSetPauseReq` 只改变界面暂停标记。

就绪后，进入已有场景的玩家还可以通过 [场景快照](scene-sync.md)重新取得实体、角色位置、敌人和攻击倒计时。初次进场的七帧保持原样。

## 网页进场和在线队友

新连接默认隐藏。登录账号、创建房间、浏览队友列表都不会自动公开自己。在玩家中心的好友页点击“查找在线队友”，选择分区和地区，再点“连接并查看”。希望别人找到你时，点“公开我的资料”并确认。点“隐藏我的资料”即可取消公开。若切换分区，需重新确认是否公开。

已经按上面的二进制流程进场的客户端可以直接使用在线接口。网页客户端可在登录后向游戏节点发送 `POST /api/v1/connect/web`，请求正文与 `POST /api/v1/connect` 相同。

```json
{"edition":"CN","region":"local","version":"7.3.0"}
```

服务端从有效会话读取本人身份，用同一套进场逻辑按顺序完成剩余步骤，返回 `phase:"ready"` 和当前可见性 `visible`。网页请求不能传入其他玩家的 UID 或指定进场阶段。恢复同一个未过期的连接会保留可见性。显式重建连接、切换分区、重新登录或连接超时后再次进场时默认隐藏。

| 接口 | 用法 |
| --- | --- |
| `POST /api/v1/connect/online` | 只接受一个布尔字段，例如 `{"visible":true}`。改为 `false` 可随时停止公开，不会离开房间 |
| `GET /api/v1/connect/online` | 查询同一游戏节点、分区和地区内已主动公开的其他玩家。每页最多 50 人，按 UID 升序排列。响应中有 `next` 时，用 `?after=<next>` 读取下一页 |
| `GetOnlinePlayerListReq` | 通过[二进制接口](packets.md)发送空请求。`GetOnlinePlayerListRsp.player_info_list` 返回第一页，字段为 `uid`、`nickname`、`player_level` 和 `avatar_id` |

查询和修改可见性都要求本人已进场。下例是隐藏自己时查询得到的 `data`。仅公开 UID、昵称、玩家等级和头像编号。账号名、签名、登录信息、屏蔽名单和存档内容不会出现在队友列表里。

```json
{"edition":"CN","region":"local","visible":false,"players":[{"uid":7002,"nickname":"修灯人","level":7,"avatarId":12}]}
```

任一方屏蔽对方后，双方都无法在列表中看到彼此。每次查询还会核对数据库中的有效会话。即使调度节点与游戏节点分开运行，注销、重新登录、账号停用或会话过期后，旧连接也不会继续公开。队友列表只反映当前节点进场状态，不保证对方有可加入的房间。组队仍遵循[副本房间与审批规则](dungeons.md)。

## 探索地图

`GET /api/v1/connect/map` 在完成进场后返回本人世界的 JSON 投影，需要现有场景。返回的 `data` 包含 `uid`、`version`、`sceneId`、`position`、服务器采样时间 `at`（Unix 秒）、可见实体 `entities`、场景装置 `devices`、当前可议价的商品 `offers` 和交通图层 `transit`。商贩底价、脚本、未公开的演员和私有存档字段不会放进响应。

所有列表使用同一份已提交存档。HTTP `ETag` 仅表示玩家版本，装置到期和报价可用性仍随时间变化。接口不会执行脚本或结算战斗。实时遭遇期间返回 `FIELD_IN_PROGRESS`，此时从场景二进制接口读取敌人与战斗位置。

## 恢复和退出

`GET /api/v1/connect` 查询并续期。同一会话以相同分区和地区重发连接请求会恢复上次状态。强制切换时在连接请求中加入 `"restart":true`，重新执行进场流程。这将更换进场编号。所有步骤独立于存档版本校验。

游戏节点在处理 `GetPlayerTokenReq`、`POST /api/v1/connect` 和 `POST /api/v1/connect/web` 时，按 UID 排序建连和关闭操作。建连时会再次通过共享数据库核对令牌、UID 和账号编号。即使请求在第一次鉴权后被延迟，若另一次登录已建立新连接，旧请求也不能覆盖它。失效的会话返回 `401 UNAUTHORIZED`。普通心跳和状态查询不增加第二次鉴权。每个游戏进程管理自己的连接，数据库不会保存进场进度。

游戏节点仅在内存中保留连接状态和会话摘要。每个账号最多一个连接，节点最多 4096 个。空闲 300 秒后连接失效。进场前通过连接查询、初始化和进场操作续期。就绪后，同一会话发给本节点的心跳、已认证的玩家请求和在线查询也会续期。别人查看列表不会延长你的连接，过期后心跳不能自动重连。重启节点后需要重建连接。令牌仍有效时不需要重新输入密码。调用 `DELETE /api/v1/connect` 仅结束连接，`DELETE /api/v1/session` 则撤销整个账号会话。重新登录、禁用账号或重置密码后，旧会话不能接管新会话的连接。

完整项目可运行 `ctest --test-dir build/native -R '^(connection|connect)$' --output-on-failure`。测试使用本地模拟账号，覆盖分服、分区筛选、进场重试、心跳续期、连接过期、会话撤销、主动公开、双向屏蔽及二进制列表。需要用命令行快速验证完整进场流程时可运行[本机诊断](probe.md)。
