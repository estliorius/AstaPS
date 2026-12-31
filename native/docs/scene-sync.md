# 场景与战斗快照

自有客户端完成[进场](connections.md)后，可以向所选游戏节点发送 `GET /api/v1/connect/scene`。使用本服会话的 Bearer 令牌。先执行 `scene.enter` 进入一个已有场景。未建立连接、未走完进场步骤、尚未选择场景时分别返回 `CONNECTION_REQUIRED`、`SCENE_NOT_READY`、`NO_ACTIVE_SCENE`。

## 恢复显示

响应包含按下表排序的[二进制帧](packets.md)。同一响应里的所有帧使用同一发送时间，HTTP `ETag` 对应同一份已提交的玩家存档。普通场景返回前三帧，进行中的[场内战斗](field.md)返回六帧。

| 命令 | 内容 |
| --- | --- |
| `SceneTimeNotify` | 场景编号、最近一次场景或战斗操作的服务器时间（毫秒）和界面暂停标记 |
| `ScenePlayerLocationNotify` | 自己的 UID 和当前位置。战斗时是战斗网格内的局部坐标 |
| `SceneEntityAppearNotify` | 当前实体全集。场景里有 NPC 和机关，战斗时只列存活敌人 |
| `EntityAiSyncNotify` | 每个敌人是否有路径到达玩家，以及当前已警戒的敌人编号 |
| `EvtAiSyncCombatThreatInfoNotify` | 敌人对当前玩家的状态，1 追击，2 有视线且在攻击距离内，3 正在蓄力 |
| `EvtAiSyncSkillCdNotify` | 每个敌人的冷却秒数。技能 1 对应攻击，2 对应移动。技能组 1 表示正在蓄力的攻击距命中还剩几秒 |

收到完整响应后，客户端应一次性更新显示并清除这次没有出现的旧实体。普通机关的状态编号从 1 开始，顺序与场景配置中的 `states` 一致。交互标记综合距离、碰撞、冷却与前置条件。剧情临时角色只在已生成且仍处于对应剧情阶段时出现。自己放置且仍在有效期内的[装置](devices.md)使用实例号作为实体号，模板编号放在 `config_id`。装置状态 1 为关闭，2 为启用。装置到期后会从下一次快照里消失，读取时无需保存。敌人的战斗属性 1 和 2 分别给出生命值和上限，`windup` 标签表示蓄力。以上均为本项目的字段约定。

读取快照不会推进时间、触发脚本、改变血量或写入存档。更新模拟时先提交带版本的 `scene.tick` 或 `field.tick`，再读取快照。两次读取之间角色可能已经行动，操作仍需由服务器按最新版本检查。界面暂停不会暂停副本时限。

## 单独查询敌人

战斗中可经二进制接口单独发送表中最后三条同名消息，空消息查询全部存活敌人。只查询演练木偶 111 时，分别使用如下正文。

```json
{"info_list":[{"entity_id":111}]}
```

```json
{"combat_threat_info_map":{"111":{}}}
```

```json
{"ai_cd_map":{"111":{}}}
```

一次最多选择 8 个存活敌人。请求不能填入攻击结果、仇恨、冷却或其他玩家的 UID。服务端对未知和已倒下实体返回 `NO_FIELD_TARGET`，非战斗状态返回 `NO_ACTIVE_FIELD`。

运行 `ctest --test-dir build/native -R '^(connect|perception_packets)$' --output-on-failure` 可检查登录顺序、可见性、战斗预警、越权参数和重复读取。
