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

设置了 `clientRegions` 后只发布列出的分区。未知名称、空列表和重复地区会令启动检查失败。地区信息只用于地址选择，同一个数据库中的访问范围由账号和会话决定。仅向验证过的本服地址发送登录凭据。外部网络部署需要有效的 TLS 证书。

## 首次进入

1. 在登录节点调用 `POST /api/v1/login`，使用本地账号密码。后续每个请求都需要这个账号的 Bearer 会话，游戏节点每次都检查会话是否有效。
2. 在选定游戏节点执行 `POST /api/v1/connect`。默认实例的 JSON 参数为 `{"version":"7.3.0","edition":"CN","region":"local"}`。返回的 `data` 包含阶段、下一步消息名、进场编号 `enterSceneToken` 和空闲秒数。进场编号仅用于防止过期的进场操作，不能用来登录。
3. 向 [二进制接口](packets.md) 发送 `PlayerLoginReq`。必填字段为 `client_version`。可选字段为 `account_uid`、`target_uid`、`language_type`、`platform_type` 和 `platform`。用户名与账户编号不同。传入的编号必须与当前会话相符。
4. 读取 `GET /api/v1/connect/snapshot`。响应为七个顺序拼接的二进制帧，按每帧的头长度和正文长度读取。它们依次为 `PlayerDataNotify`、`PlayerTimeNotify`、`PlayerStoreNotify`、`AvatarDataNotify`、`QuestListNotify`、`AchievementAllDataNotify`、`PlayerEnterSceneNotify`。所有帧来自同一个玩家版本，HTTP 的 `ETag` 表示这个版本。内容是个人资料、材料、队伍、基础任务与成就的投影，全部存档仍通过 `GET /api/v1/player` 获取。
5. 按照 `next` 顺序发送 `EnterSceneReadyReq`、`SceneInitFinishReq`、`EnterSceneDoneReq` 和 `PostEnterSceneReq`。字段 `enter_scene_token` 填入步骤 2 的编号。上一步响应遗失时允许重复该步。跳步、回退和过期编号均会被拒绝。就绪后的 `PlayerSetPauseReq` 只改变界面暂停标记。

## 恢复和退出

`GET /api/v1/connect` 查询并续期。同一会话以相同分区和地区重发连接请求会恢复上次状态。强制切换时在连接请求中加入 `"restart":true`，重新执行进场流程。这将更换进场编号。所有步骤独立于存档版本校验。

游戏节点仅在内存中保留连接状态和会话摘要。每个账号最多一个连接，节点最多 4096 个。连续 300 秒没有连接查询、初始化或进场操作时状态失效。重启节点后需要重建连接。令牌仍有效时不需要重新输入密码。调用 `DELETE /api/v1/connect` 仅结束连接，`DELETE /api/v1/session` 则撤销整个账号会话。重新登录、禁用账号或重置密码后，旧会话不能接管新会话的连接。

完整项目可运行 `ctest --test-dir build/native -R '^(connection|connect)$' --output-on-failure`。测试覆盖分服、分区筛选、拒绝旧编号、进场重试、过期、重启、重新登录和初始数据解码，使用本地模拟账号。
