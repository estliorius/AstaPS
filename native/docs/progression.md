# 玩家等级、角色升级与突破

将 [progression.json](../examples/progression.json) 的 `progression` 对象放在规则文件顶层。玩家和角色各有一条独立的经验曲线，可分别省略 `player` 或 `avatar` 来关闭对应功能。示例只使用测试编号。

## 从 1 级开始试用

以下各步针对同一名玩家。初始背包为空。管理员操作使用 `Players::administer`，玩家可将动作和参数提交至 `POST /api/v1/actions`。

| 执行方 | 动作 | 参数 | 结果 |
| --- | --- | --- | --- |
| 管理员 | `avatar.grant` | `{"avatarId":1}` | 获得角色 1 |
| 管理员 | `inventory.give` | `{"items":{"101":3,"102":3,"105":6}}` | 准备升级材料和费用 |
| 玩家 | `avatar.upgrade` | `{"avatarId":1,"items":{"101":3,"105":1}}` | 扣除所选材料和 3 件物品 102，角色获得 35 经验，升至 3 级，余 5 经验 |
| 管理员 | `player.exp` | `{"id":1}` | 玩家获得 30 经验，升至 3 级，可分别领取 2 级和 3 级奖励 |
| 玩家 | `player.level.claim` | `{"level":3}` | 获得 1 件物品 103，2 级奖励保留 |
| 玩家 | `avatar.promote` | `{"avatarId":1}` | 扣除 1 件物品 103，角色突破，等级上限提高到 4 级 |
| 玩家 | `avatar.upgrade` | `{"avatarId":1,"items":{"105":5}}` | 角色再获得 25 经验，升至 4 级 |

查看 `GET /api/v1/catalog` 中的 `progression` 了解当前规则。通过 `GET /api/v1/player` 核对玩家存档，写入时将最近的 `ETag` 原样用作 `If-Match`。若响应丢失，使用原版本重试。版本发生冲突时先核对存档。使用新版本再次升级会再次消耗材料。

## 经验与奖励

`player.exp` 和 `avatar.exp` 均为含 1 至 254 个正整数的数组，按级列出每次升级需要的经验。示例的 `[10,20,30]` 表示从 1 级升至 4 级共需 60 经验。一次可以升多级。到达上限后保留余额，继续增加经验会返回 `LEVEL_LIMIT`。一次结算后若剩余经验超过 2147483647，整笔操作返回 `EXP_OVERFLOW`。

- `player.sources` 按编号配置每次发放的玩家经验，包含 1 至 4096 项。管理员通过 `player.exp` 指定来源编号，例如 `printf '%s' '{"id":1}' | astaps player apply 99 player.exp`。每次成功调用都发放一次。玩家调用会收到 `ADMIN_REQUIRED`。
- `player.rewards` 可按达到的等级配置 `rewardId` 和非空物品表 `items`。等级从 2 到玩家曲线的最高等级。每次升级会为跨过的各级分别保存奖励快照，写入 `profile.levelRewards`。直接设置资料等级或迁入旧等级不会补发历史奖励。
- `player.level.claim` 只使用已保存的快照。后续修改或删除规则仍可领取。背包容量不足时保留快照，腾出空间后可重试。成功后移除 `pendingRewards`，保留 `rewardId` 和领取时间 `claimedAt`。重复领取返回 `REWARD_ALREADY_CLAIMED`。没有该等级的记录时返回 `REWARD_NOT_READY`。

### 从游玩获得经验

`player.experienceEvents` 把经验来源绑定到游戏内的成功事件。每项键必须在 `sources` 中定义。例如 [workshop.json](../examples/workshop.json) 的 `"3": {"signal":"combat.win","id":1,"dailyLimit":2}` 让玩家在战斗 1 获胜后获得来源 3 的 10 点经验。每日最多计入两次，使用与签到相同的北京时间 04:00 分界。背包购买多份商品、同一动作多次产出同一信号，单个来源也只计一次。每个信号和编号组合至多绑定一个来源。上限为 128 个来源，每个来源每天 1 至 1000 次。

`profile.experienceEvents` 保存当天编号和已计次数。达到等级或次数上限后可以继续游玩。时钟回退至已记录日期之前会拒绝写入。任何失败都会撤销同一笔操作内的消耗、计数与奖励。管理员发放和读取进度不会生成额外经验。

## 角色与背包

- `avatar.materials` 包含 1 至 4096 种经验材料。每种材料必须配置单件经验 `exp`，可另设每件消耗的物品表 `cost`。玩家每次选择 1 至 32 种材料。服务器将材料本身和费用按编号累加，一次性扣除。数量不足时返回 `INSUFFICIENT_ITEMS`，背包、等级和经验均不变。
- 配置 `avatar.targetMaterial` 后，可直接调用 `avatar.advance`，例如 `{"avatarId":7,"targetLevel":3}`。目标必须高于当前等级且不超过本阶段上限。服务端优先用经验余额，再按所选材料的经验向上取整，扣除相应材料及费用，超出目标的经验保留至下次升级。同样的动作可用二进制请求 `AvatarPromotionLevelReq` 提交。
- 可选的 `avatar.promotions` 按突破等级从低到高排列。每项的 `level` 为本阶段等级上限，从 2 开始，必须严格递增并低于曲线最高等级。突破必须达到当前上限，满足可选的玩家等级 `minPlayerLevel`（1 至 255）并支付非空的 `cost`。等级不够返回 `PROMOTION_LOCKED`。每次只突破一阶，随后用已有的经验余额继续升级到下一阶段允许的等级。
- 所有编号、物品数量和单次经验值均须为 1 至 2147483647 的整数。对象键使用无前导零的十进制编号。合计消耗和单份奖励各最多 128 种物品。启动时按[背包规则](economy.md)检查单件材料及其费用、一次突破费用和单份奖励是否分别能放入空背包。

玩家等级和经验保存在 `profile.level` 和 `profile.exp`。角色操作只更新[已拥有角色](world.md)的 `world.avatars[编号]` 中的 `level`、`exp` 和 `promoteLevel`，缺失时分别按 1、0、0 读取。[迁移](migration.md)的角色保留获得时间及好感度数据。若旧存档的角色等级和突破阶段不符合新曲线，返回 `INCOMPATIBLE_PROGRESSION` 并保留原存档。切换规则前请核对旧服各阶等级范围。

## 角色技能、天赋和好感

把 [training.json](../examples/training.json) 的 `training` 对象与其他规则合并。键是角色编号，每个角色可分别配置 `skills`、`talents` 和 `friendship`。没有配置的角色仍保留存档记录，但不能通过这些动作继续培养。所有变更和材料扣除在同一存档版本提交。服务端保存等级与解锁进度，不计算战斗伤害或天赋效果。

以示例中的角色 7 为例，先由管理员通过 `avatar.grant` 发放角色，再发放物品 501 至少 2 件和 503 至少 1 件。按顺序执行下列动作。

| 身份 | 动作 | 参数 | 结果 |
| --- | --- | --- | --- |
| 玩家 | `avatar.skill` | `{"avatarId":7,"skillId":701,"oldLevel":1}` | 扣除 2 件物品 501，技能升到 2 级 |
| 玩家 | `avatar.talent` | `{"avatarId":7,"talentId":7101}` | 扣除 1 件物品 503，解锁第一项天赋 |
| 管理员 | `avatar.friendship` | `{"avatarId":7,"exp":10}` | 增加 10 点好感经验，升到 2 级 |
| 玩家 | `avatar.friendship.claim` | `{"avatarId":7,"level":2}` | 领取奖励 7202，获得 1 件物品 504 |

- `skills` 最多 128 项。每个技能从 1 级开始，数组依次列出每次升一级所需的 `cost`。每个技能最多升到 255 级。客户端提交的 `oldLevel` 必须等于存档等级。
- `talents` 是最多 64 项的有序列表。每项的 `id` 必须唯一，解锁时只能选择下一项。已解锁的编号在数据库中按集合处理，必须与现有规则的前若干项相符。修改已用天赋顺序可能使旧存档无法继续解锁。
- 技能和天赋都支持可选的角色最低等级 `minLevel` 和突破阶段 `minPromoteLevel`。单次费用必须非空，遵循[物品表的容量限制](economy.md#规则与容量)。请求不能自行提供费用。
- `friendship.exp` 的每一项是从当前等级升到下一级的增量。好感等级从 1 开始，最高为 255。`rewards` 按等级配置 `rewardId` 和 `items`，从 2 级开始领取，每级限领一次。结算使用领取时的规则。旧服未提供领奖记录时按[迁移限制](migration.md)处理。
