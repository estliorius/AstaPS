# 限时角色试炼

[试炼示例](../examples/trials.json) 引用 [战斗规则](../examples/combat.json) 中的敌人波次。领取奖励前无需获得试炼角色。服务端只把固定等级的临时角色放入 `state.trials.active.fight`，不向永久角色、队伍或装备写入数据。玩家即使已经拥有同编号角色，其等级和装备也不影响试炼。

## 试一局

向 `POST /api/v1/actions` 发送以下请求，附登录令牌和当前的 `If-Match`。也可以先用 `POST /api/v1/actions/preview` 预览整套操作。

```json
{
  "actions": [
    {"action":"trials.enter","args":{"trialId":301}},
    {"action":"trials.turn","args":{"skill":"guard"}},
    {"action":"trials.turn","args":{"skill":"basic"}},
    {"action":"trials.turn","args":{"skill":"basic"}},
    {"action":"trials.claim","args":{"trialId":301}}
  ]
}
```

| 编号 | 角色和要求 | 可行打法 |
| --- | --- | --- |
| 301 守桥练习 | 2 级桥头守卫，180 秒内、3 回合内胜利，至少防守一次 | 防守，再连续两次普攻 |
| 302 风轮接战 | 301 胜利后开放。4 级巡灯人，240 秒内、6 回合内击破两波敌人，至少施放一次火焰攻击 | `basic`、`flare`、`basic`、`basic`、`flare` |

也可逐步提交动作。攻击可以加 `target` 选择当前波次的敌人，编号从 1 开始。省略时攻击首个存活目标。技能冷却、灼烧、反击和换波均由战斗引擎处理。玩家不能传入借用角色的属性、伤害或胜负。

## 断线、结束与领奖

- 进入后可从 `state.trials.active` 读取 `expiresAt`、`skills`、`requiredSkill`、`usedSkills` 和 `fight`。断线期间服务器计时继续。时限内重新进入同一试炼可续战，保留生命、回合、冷却和原截止时间，不再扣次数。
- `trials.exit` 使用空参数。提前退出记为 `retreat`，到期后退出或提交下一回合记为 `timeout`，到期直接重新入场也可开启新一局。旧配置被移除后仍可结束原来的试炼。
- `state.trials.last.result` 中的 `win` 表示成功，`objective` 表示击倒了敌人但未完成指定技能要求，`defeat` 表示角色倒下或用完回合。仅成功会解锁后续关卡和奖励。试炼不会产生普通战斗掉落或普通关卡通关记录。
- 每关按入场日统计次数和首胜。每天 UTC+8 的 04:00 刷新。跨日续战仍按入场日结算。示例每天每关最多入场 5 次，首胜后将物品放入 `state.trials.records[关卡编号].pending`。领取后可继续挑战最佳回合数，重复获胜不再发放当日奖励。
- 奖励、借用角色和敌人均使用入场快照。背包满时保留待领取物品，跨天仍可补领。再次挑战同一关前需先领完上次奖励。

## 配置和协议

每个试炼编号对应一个入口。配置 `activityId`、`pointId` 标识活动和菜单入口，`avatarId`、`avatarName`、`level` 定义临时角色。通过 `encounterId` 引用战斗配置，保留冒险等级要求。`turnLimit` 介于波次数和原关回合上限之间，`skills` 必须含 `basic`，可选的 `requiredSkill` 需在列表内。`requiresTrial` 可串联试炼，禁止循环依赖。

`seconds` 为单局时限，`dailyLimit` 为每天入场次数。可选 `startAt` 和 `endAt` 是 Unix 秒，开放区间包含开始时刻、不含结束时刻。单局截止时间以单局时限和活动结束时间中较早的一个为准。

| 请求 | 本服行为 |
| --- | --- |
| `EnterTrialAvatarActivityDungeonReq` | 写入。核对 `activity_id`、`trial_avatar_index_id` 和可选的 `enter_point_id`，入场或恢复当前战斗 |
| `GetAllSceneGalleryInfoReq` | 只读。进行中的[实时遭遇](resonance.md)共享这条查询。试炼期间返回当前账号仍在时限内的试炼，包含起止时间、回合数、已过波次与指定技能进度 |
| `ReceivedTrialAvatarActivityRewardReq` | 写入。按 `trial_avatar_index_id` 领取已结算奖励，活动编号取自奖励快照 |

写入请求均须当前版本。回合指令与主动退出通过 JSON 动作提交。独立训练步骤和快速开启副本不在本服试炼规则内。
