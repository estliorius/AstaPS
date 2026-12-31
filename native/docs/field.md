# 实时遭遇

在[演示规则](../examples/workshop.json)中取得角色 7，进入潮汐观测站（场景 1），在「冒险 → 实时遭遇」开始「岸边演练」。木偶在右侧两格，生命 32。初始角色可以先普通攻击一次，等一秒后再攻击。也可以直接使用爆发。胜利时常规奖励为 1 件物品 101，首次通关另有 2 件物品 102。演练胜利后冷却 10 秒，另一场「堤坝抢修」有两名敌人和多段障碍。

也可以在自有客户端按顺序提交下列请求体。每行代表一次 `POST /api/v1/actions`，用上一次存档响应的 `ETag` 作为本次 `If-Match`。已经身处场景 1 时跳过第一行。

```jsonl
{"action":"scene.enter","args":{"sceneId":1}}
{"action":"field.start","args":{"fieldId":1,"avatarId":7}}
{"action":"field.skill","args":{"skill":"burst","target":111}}
```

## 坐标与时间

进入时核对当前场景、角色所有权、等级、到入口 `anchor` 的直线距离和障碍。进入后使用独立的局部网格，角色从 `[0,0,0]` 开始。坐标为 `[x,0,z]`，两个水平分量各在 `[-radius,radius]`。每秒最多走一格，不能斜走、穿墙、穿过活着的敌人或跳到远处。战斗期间原场景位置不变，结算后仍在原处。

时间来自服务器。每个有效的场内指令会先逐秒结算从上次操作到现在的追击、预警和伤害，再尝试本次操作。断线期间时间仍流逝，重连后通过 `field.tick` 结算。仅读取存档会看到上次写入时的快照。单次追赶最多计算一场战斗的时长。输入校验失败会回滚本次写入，以后仍按实际经过的时间结算。已在补算时战败或超时，则保留结算结果并结束遭遇。

每名敌人按自身的 `moveEvery` 和网格最短距离追击。进入射程且视线畅通时会预告 `aim` 和 `strikeAt`。在命中时刻前离开预告的格子即可躲开，敌人挥击途中不能改换目标。技能与敌人攻击的距离均按横向与纵向的格数之和计算，墙角也会阻挡视线。多个敌人不能叠在同一格。

## 小队与脉冲

`field.start` 可以附带 `"party":true`。战斗中使用 `field.switch` 换人。角色在场景的灯台选择属性后，战斗中还能用 `field.pulse` 施放范围技能。见[雾桥增援的双人轮换示例](resonance.md)。

## 操作

| 动作 | 参数例子 | 规则 |
| --- | --- | --- |
| `field.start` | `{"fieldId":1,"avatarId":7}` | 复制本场规则、角色和已装备属性。回合战、周期挑战和连战进行中不能进入 |
| `field.tick` | `{}` | 同步至服务器时间，不消耗移动或技能机会 |
| `field.move` | `{"position":[1,0,0]}` | 走向相邻的目标格 |
| `field.observe` | `{"entityId":111}` | 在 `active.observed` 保存可见敌人的坐标、生命、是否进入攻击范围或正在预警和观察时间。可带布尔值 `alert` 校对 |
| `field.focus` | `{"mode":"enter","forward":[1,0,0]}` | 开启 90 度水平瞄准。用 `update` 改方向，用 `{"mode":"exit"}` 退出 |
| `field.lock` | `{"target":111}` | 锁定一名可见的活敌人。编号 0 取消。锁定的敌人出界时不会误伤别的敌人 |
| `field.skill` | `{"skill":"strike","target":111}` | 指定目标优先，其次是锁定目标。无指定时选射程和瞄准范围内最近的可见敌人 |
| `field.retreat` | `{}` | 撤退不发奖励，不计胜负，已到期或已战败时按实际结果结算 |
| `field.claim` | `{"fieldId":1}` | 腾出空间后补领该场全部待领物品 |

每秒至多一次技能操作，独立于移动计时。防御与治疗不接受 `target`。

| 技能号 | 动作 | 效果 | 冷却 |
| ---: | --- | --- | ---: |
| 1 | `strike` | 两格内造成一次攻击伤害 | 1 秒 |
| 2 | `burst` | 四格内造成双倍攻击伤害 | 5 秒 |
| 3 | `guard` | 接下来三秒内承受的伤害降至四分之一，向下取整 | 6 秒 |
| 4 | `mend` | 恢复最大生命的三分之一，满血时拒绝使用 | 8 秒 |

## 结算与脚本

`state.field.active` 包含本场快照、`deadline`、`member`、`enemies` 和各项冷却。胜利、战败、超时或撤退后，`last` 保留结果与用时，`records` 按场次编号保存胜负次数和下次可进入时间。若物品栏已满或堆叠溢出，整笔奖励保存在 `pendingRewards`。补领成功前不能重复进入同一场。补领不重复触发通关事件。

配置时将[遭遇片段](../examples/field.json)与[场景定义](../examples/scenes.json)合并。每场有 1 至 8 名敌人、2 至 12 格半径、5 至 180 秒时限。加载时检查墙体边界、出生点、寻路可达性、奖励合计和编号。胜利产生 `field.clear` 信号，可以作为[剧情目标](stories.md)或触发当前场景的 [`onFieldClear`](scenes.md) 脚本。

## 二进制接口

[协议处理器](packets.md)沿用本服登录会话和存档版本。玩家控制的实体编号等于当前账号的 UID，敌人编号来自场内快照。只接受命令输入，伤害、命中、仇恨、坐标合法性和奖励都由服务器计算。

- `EntityForceSyncReq` 仅接收 `entity_id`、`motion_info.pos`。场外走场景规则，场内走网格规则。各分量必须是整数。
- `EvtAvatarEnterFocusNotify` 和 `EvtAvatarUpdateFocusNotify` 使用 `entity_id` 与 `focus_forward`，水平分量在 -1 到 1 之间，方向不能为零。退出只传 `entity_id`。
- `EvtSetAttackTargetNotify` 内的 `evt_set_attack_target_info` 接收 `entity_id` 与可选的 `attack_target_id`。`EvtDoSkillSuccNotify` 使用 `caster_id` 和上表中的 `skill_id`，仍需通过射程和冷却检查。
- `SeeMonsterReq.monster_id` 对应敌人编号。`MonsterAlertChangeNotify` 使用 `avatar_entity_id`、不重复的 `monster_entity_list` 和 0 或 1 的 `is_alert`，要求报告与服务器记录相符。
- `CombatInvocationsNotify.invoke_list` 在一个存档版本内顺序执行场内移动和选敌，每种最多一次。类型 7 为 `EntityMoveInfo`，类型 4 为 `EvtSetAttackTargetInfo`。将子消息以本服描述符序列化到 `combat_data`，最大 384 字节。不接受额外字段、重复标签、非规范编码或客户端结算。任一步失败则整批回滚，成功时仅返回 `client_sequence_id`。

## 投射物与突进

技能 5 `bolt` 沿 X 轴或 Z 轴发射，每秒前进一格。可以指定六格内直线上可见的敌人，省略目标时优先使用锁定目标。既未指定也未锁定时，沿当前水平瞄准方向射击。没有瞄准时自动选敌。目标离开射线不会让弹体转弯。冷却四秒，同时最多一发在空中。

技能 6 `dash` 沿单轴瞄准方向移动两格，冷却五秒。请先用 `field.focus` 瞄准。两格都必须在边界内且没有墙或活敌人，第一格也会检查。突进同时消耗当秒移动和技能机会。已经移动时无法再突进。

下面的例子接在 `field.start` 之后。第一行可省略。第二行发射，两秒后执行第三行，检查 `field.last.lastProjectile`。如果发现时间回退，服务器拒绝本次操作。

```jsonl
{"action":"field.prepare","args":{"abilities":[1,3,5,6]}}
{"action":"field.invoke","args":{"abilityId":5,"sequence":1,"target":111}}
{"action":"field.tick","args":{}}
```

每秒先推进投射物，再处理敌人的预警、攻击和追击。弹体接触敌人或敌人走入弹体所在格均造成一次伤害，最大为三倍攻击力。命中即消失，撞墙或出界停在最后一个合法位置，走满六格会过期。`active.projectile` 保存当前弹体，`lastProjectile` 保存最近一次已结束的弹体，包含编号、坐标、时间和 `hit`、`blocked` 或 `expired` 结果。命中还包含实际扣除的生命和目标编号。断线补算按实际击杀时刻结算，晚于截止时间恢复也不会把已胜利的一局误判为超时。

## 装配与确认

不装配时可直接执行 `field.skill`。用 `field.prepare` 初次装配一至四个不同的技能编号后，所有施法接口均受此列表限制。之后用 `field.change` 替换整组，间隔至少三秒，不会重置冷却、在途弹体或施法序号。`field.invoke` 仅在装配后可用。`sequence` 从 1 开始，每次成功调用增加 1，失败可沿用原序号，下一序号见 `active.nextCast`。存档的 `If-Match` 仍然必需。

- `ClientAbilityInitFinishNotify` 和 `ClientAbilityChangeNotify` 的 `entity_id` 为本服 UID。`invokes` 每项的 `argument_type` 为 13，`head.instanced_ability_id` 是技能编号。`ClientAbilitiesInitFinishCombineNotify.entity_invoke_list` 只允许一项本人实体，内容同上。
- `AbilityInvocationsNotify.invokes` 每次只接受一项。`argument_type` 为 50，`entity_id` 为本人 UID，`event_id` 为施法序号。`head` 含 `instanced_ability_id` 和可选的 `target_id`。不接受免授权、转发或自定义效果。
- `EvtBulletMoveNotify`、`EvtBulletHitNotify`、`EvtBulletDeactiveNotify` 对应 `field.report` 的 `move`、`hit`、`stop`，均用弹体编号作为 `entity_id`。分别提交 `cur_pos`、`hit_point` 或 `disappear_pos`。命中还须提交 `hit_entity_id`，可选的 `single_bullet_id` 必须与弹体编号相同。只有服务器已经模拟到的位置和命中结果才能确认。相同位置的重复确认会被拒绝。这三条通知均不能改变弹道或指定伤害。
