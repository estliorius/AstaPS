"use strict";

(() => {
  // No cookies or Web Storage. All credentials live only in this document.
  const $ = id => document.getElementById(id);
  const entries = obj => Object.entries(obj || {});
  const now = () => Math.floor(Date.now() / 1000);
  const when = seconds => new Date(seconds * 1000).toLocaleString("zh-CN", {hour12: false});
  const names = {overview: "概览", adventure: "冒险", dungeons: "副本", inventory: "仓库", goals: "任务",
    team: "队伍", seasons: "赛季", housing: "家园", mail: "邮件", friends: "好友"};
  const failures = {
    UNAUTHORIZED: "登录已失效，请重新登录。", INVALID_CREDENTIALS: "账号或密码不正确。",
    RATE_LIMITED: "尝试过于频繁，请稍后再试。", SERVER_FULL: "在线人数已达上限。",
    CONFLICT: "存档已在其他位置更新。请刷新核对，未自动重试。", UNAVAILABLE: "服务暂时不可用，请稍后刷新。",
    INVALID_TEXT: "请检查输入内容。", EMPTY_TEXT: "请填写有效文字。", TEXT_TOO_LONG: "输入内容太长。",
    DAILY_ALREADY_CLAIMED: "今天的奖励已经领取。", LIMIT_REACHED: "已达到本期上限。",
    INSUFFICIENT_ITEMS: "所需材料不足。", INVENTORY_FULL: "背包已满，请先整理背包。",
    STACK_LIMIT: "本次操作会超过物品堆叠上限。", PREREQUISITE_NOT_MET: "前置条件尚未完成。",
    REWARD_NOT_READY: "奖励尚未开放。", MAIL_EXPIRED: "这封邮件已过期。",
    EXPEDITION_LIMIT: "派遣名额已满。", EXPEDITION_OCCUPIED: "当前路线已有派遣。",
    AVATAR_ON_EXPEDITION: "该角色已在派遣中。", EXPEDITION_NOT_READY: "派遣尚未完成。",
    EXPEDITION_FINISHED: "派遣已完成，请刷新后领奖。", LEVEL_REQUIRED: "玩家等级不足。",
    COMPOUND_NOT_READY: "还没有完成的加工品。", COMPOUND_QUEUE_FULL: "队列已满，请先领取成品。",
    COMPOUND_RECIPE_CHANGED: "配方已经变更，请先领完旧订单。", INVALID_ITEM_OPTION: "请选择有效的物品包。",
    SKILL_LEVEL_CHANGED: "技能等级已变化，请刷新后再试。", TALENT_OUT_OF_ORDER: "请依次解锁天赋。",
    TRAINING_REQUIREMENTS: "角色等级或突破阶段不足。", REWARD_ALREADY_CLAIMED: "已领取过该奖励。",
    ACCOUNT_UNAVAILABLE: "账号不存在或当前不可用。", SELF_TARGET: "请选择其他玩家。",
    VISIT_OFFLINE: "对方暂时不在线。", VISIT_UNAVAILABLE: "暂时无法访问该庭院，请同步来访。",
    VISIT_CHANGED: "来访状态已变更，请同步来访后重试。", VISIT_IN_PROGRESS: "请先撤回申请或离开当前庭院。",
    VISIT_CAPACITY: "当前来访已满，请稍后再试。", HOME_CLOSED: "该庭院未开放来访。",
    NO_VISIT_REQUEST: "该来访申请已失效，请同步来访。",
    ALREADY_FRIENDS: "你们已经是好友。", NOT_FRIENDS: "请先确认双方仍是好友。",
    TOO_MANY_ACTIVE_STORIES: "进行中的故事已达上限，请先完成一段故事。", STALE_STORY_STAGE: "剧情已更新，请刷新查看。",
    SCENE_LOCKED: "还需要完成其他探索目标。", GATE_REQUIRED: "请从相邻场景的入口前往。",
    ENTITY_TOO_FAR: "请先靠近目标。", ENTITY_LOCKED: "目标尚未就绪，请检查场景状态。",
    ENTITY_ALREADY_USED: "这个目标已经探索过了。", ENTITY_COOLDOWN: "目标冷却中，请稍后再试。",
    OUTSIDE_SCENE: "移动位置超出场景边界。", SCENE_STEP_TOO_LARGE: "单次移动过远，请缩短距离。",
    COMBAT_ACTIVE: "请先结束当前战斗。", COMBAT_CLAIM_REQUIRED: "请先补领上次的战利品。",
    SKILL_COOLDOWN: "技能尚在冷却。", INVALID_COMBAT_ACTOR: "请重新选择存活队员。",
    INVALID_COMBAT_TARGET: "请重新选择存活目标。", EMPTY_TEAM: "请先选择有成员的队伍。",
    STORY_REQUIRED: "请先完成前置故事。", DUNGEON_CLAIM_REQUIRED: "请先补领本副本的通关奖励。",
    DUNGEON_COOLDOWN: "副本仍在冷却，请稍后再试。", DUNGEON_FULL: "房间人数已满。",
    TURN_REQUIRED: "尚未轮到你行动。", TURN_EXPIRED: "回合已超时，请同步后代为格挡。",
    TURN_NOT_EXPIRED: "当前回合尚未超时。", NOT_ALL_READY: "请等待队员全部准备好。",
    HOST_REQUIRED: "请由房主执行此操作。", AVATAR_NOT_OWNED: "请先获得该角色。",
    INVITATION_REQUIRED: "加入该房间需要邀请。", ROOM_EXPIRED: "房间已关闭，请重新同步。",
    DUNGEON_PARTY_SIZE: "当前队伍人数不符合副本要求。", INVALID_ROOM_PHASE: "房间阶段已改变，请重新同步。",
    INVITATION_LIMIT: "最多保留 16 个邀请，请先撤回部分邀请。", ALREADY_INVITED: "该玩家已在房间内或已收到邀请。",
    NOT_INVITED: "邀请已失效，请同步房间。", CLOCK_LOCKED: "进行中的任务限制了调时。",
    TIME_ADVANCE_LIMIT: "推进时间超出上限，请选择更近的时刻。", WAYPOINT_LOCKED: "传送点尚未开放。",
    SEASON_CLOSED: "赛季已结束，请刷新查看。", SEASON_PLAN_MISMATCH: "方案已改变，请刷新核对。",
    FURNITURE_COMPLETE: "制作已完成，请领取家具。", FURNITURE_NOT_READY: "家具尚在制作中。",
    HOME_INVENTORY_FULL: "家具库存已满。", HOME_WORKSTATIONS_FULL: "工位已满，请先领取成品。",
    NO_HOME_COINS: "暂无可领取的收益。", FURNITURE_NOT_OWNED: "可摆放的该类家具不足。",
    EQUIPMENT_FAVORITE: "请先取消收藏。", EQUIPMENT_LOCKED: "请先解锁装备。",
    TOWER_CLOSED: "本期试炼已结束。", TOWER_FLOOR_LOCKED: "请先通关上一层。",
    TOWER_CLAIM_REQUIRED: "请先领取本层奖励。", INVALID_TOWER_PHASE: "试炼状态有变化，请刷新查看。",
    NO_ACTIVE_TOWER: "当前没有进行中的试炼。", SCENE_OPTION_REQUIRED: "请选择操作方式。",
    COMMISSION_EXPIRED: "每日委托已到期，请更新调查册。",
    ALREADY_STARTED: "已有角色或队伍，请刷新后查看。", ONBOARDING_DISABLED: "本服暂未开放初始角色。",
    UNKNOWN_STARTER: "初始角色已调整，请刷新后重新选择。", UNKNOWN_TUTORIAL: "入门指南已调整，请刷新后查看。",
    TUTORIAL_HISTORY_FULL: "已读记录已满。", INVALID_INPUT_TYPE: "请选择常用操作方式。",
    EMPTY_ROSTER: "请先获得一名角色。",
    STORY_REGION_REQUIRED: "请先抵达交付地点。", STORY_COST_MISMATCH: "所需物品已变化，请刷新后核对。",
    NOT_STORY_DELIVERY: "当前故事阶段无需交付物品。",
    STORY_HISTORY_PENDING: "尚未查到符合目标的历史记录。请先完成当前目标。",
    TRANSIT_DISABLED: "本服暂未开通轨车换乘。", UNKNOWN_TRACK: "该线路已变更，请刷新。",
    STATION_REQUIRED: "请先站在对应站点。", INVALID_TRANSIT_PATH: "起点和终点不在当前线路上。",
    UNKNOWN_MAP_LAYER: "该线路图层已变更，请刷新。", MAP_LAYER_LOCKED: "请先乘车经过指定站点。",
    TRANSFER_REQUIRED: "请到共同站点换乘，或先收回原车。", UNKNOWN_STATION: "站点或灯台已变更，请刷新。", UNKNOWN_SCHOOL: "当前属性不可用。",
    RESONANCE_UNCHANGED: "当前角色已在此共鸣。", ATTUNEMENT_REQUIRED: "请先在灯台选择属性。",
    FIELD_PARTY_SIZE: "组队出战需 2 至 4 名队员。", NO_FIELD_PARTY: "单人出战不能换人。",
    ALREADY_ON_FIELD: "该角色正在出战。", NOT_IN_FIELD_PARTY: "该角色未加入本次遭遇。",
    MEMBER_DEFEATED: "该角色已倒地。", SWITCH_COOLDOWN: "请稍后再换人。",
    NOT_IN_ACTIVE_TEAM: "请选择当前队伍的成员。", INVALID_FIELD_PARTY: "本次出战配置异常，请刷新。",
    WRONG_FIELD_SCENE: "请先进入遭遇地点所在的场景。", FIELD_TOO_FAR: "距离过远或有障碍遮挡，请靠近遭遇地点。",
    FIELD_CLAIM_REQUIRED: "请先补领战利品。", FIELD_COOLDOWN: "本次遭遇仍在冷却。",
    BATTLE_IN_PROGRESS: "请先结束正在进行的战斗或试炼。", NO_ACTIVE_FIELD: "当前没有进行中的遭遇，请刷新。",
    FIELD_IN_PROGRESS: "请先前往冒险中的实时遭遇，结束当前战斗。",
    FIELD_MOVE_COOLDOWN: "请稍后再移动。", INVALID_FIELD_STEP: "无法移动到该格，请重新选择方向。",
    NO_FIELD_TARGET: "目标不在射程或瞄准范围内，或有障碍遮挡。", FIELD_SKILL_COOLDOWN: "技能仍在冷却。",
    FULL_HEALTH: "生命值已满。", CLOCK_ROLLBACK: "服务器时钟发生变化，请稍后再试。",
    SUPPLIES_DISABLED: "本服暂未开放烹饪。", UNKNOWN_MEAL: "该补给已停用。", UNKNOWN_COOK_RECIPE: "该食谱已停用。",
    COOK_RECIPE_LOCKED: "请先掌握前置食谱。", COOK_MASTERY_REQUIRED: "掌握食谱后才能批量烹饪。",
    COOK_HISTORY_FULL: "食谱记录已满。", INVALID_SUPPLY_SLOTS: "请连续选择最多四种不同的补给。",
    SUPPLY_SLOT_EMPTY: "请先设置快捷栏。", SUPPLY_COOLDOWN: "补给冷却中。", SUPPLY_DAILY_LIMIT: "已达今日补给上限。",
    APPLICATION_PENDING: "已有待处理的申请，请先撤回或等待处理。", APPLICATION_NOT_FOUND: "申请已失效，请同步房间。",
    APPLICATION_COOLDOWN: "申请被拒绝或撤回后，需等待 15 秒才能再次申请。",
    APPLICATION_LIMIT: "房间的申请列表已满。", APPROVAL_REQUIRED: "需要先申请并获得房主同意。",
    CHALLENGE_DISABLED: "本服暂未开放连战。", UNKNOWN_CHALLENGE_DIFFICULTY: "请刷新后重新选择连战难度。",
    CHALLENGE_ACTIVE: "请先完成当前连战。", NO_ACTIVE_CHALLENGE: "当前没有进行中的连战。",
    CHALLENGE_CLAIM_REQUIRED: "请先领取连战奖励。", INVALID_CHALLENGE_PHASE: "连战阶段已变化，请刷新后查看。",
    CHALLENGE_RETRY_LIMIT: "已用完重试次数。", CHALLENGE_TEAM_MISMATCH: "阵容与当前连战不匹配。",
    INVALID_CHALLENGE_TEAMS: "请为每轮选择出战成员。", INVALID_TEAM_SIZE: "每轮需要 1 至 4 名角色。",
    DUPLICATE_AVATAR: "每名角色只能出战一次，请检查各轮阵容。",
    CONNECTION_REQUIRED: "连接已失效，请重新连接。", SCENE_NOT_READY: "进场尚未完成，请重新连接。",
    CONNECTION_IN_USE: "已有其他分区的连接。", REGION_UNAVAILABLE: "该地区暂时不可用。",
    UNKNOWN_EDITION: "分区已调整，请重新选择。", CLIENT_VERSION_MISMATCH: "服务版本已变更，请重新加载。",
    WRONG_SCENE: "请先进入目标所在场景。", SCENE_NOT_VISITED: "请先到访该场景。",
    CIVIC_OVERPAY: "不能超出本阶段所需数量。", CIVIC_COMPLETE: "全部建设阶段已完成。",
    UNKNOWN_CIVIC_CITY: "当前场景未开放建设。", UNKNOWN_CIVIC_REWARD: "奖励配置已变化，请刷新后查看。",
    REVIVE_UNAVAILABLE: "本关暂时无法复活。", REVIVE_EXHAUSTED: "本次副本的复活次数已用完。",
    REVIVE_NOT_BOUND: "需要先绑定本关复活点。", REVIVE_ALREADY_BOUND: "已绑定本关复活点。",
    REVIVE_POINT_MISMATCH: "复活点已变化，请同步房间。", RELAY_REQUIRED: "请先激活团队中继。",
    RELAY_ALREADY_ACTIVE: "团队中继已激活。", RELAY_POINT_MISMATCH: "中继点已变化，请同步房间。",
    RAID_UNAVAILABLE: "本副本没有队伍解谜。", RAID_NOT_READY: "当前没有待解谜题。",
    RAID_STEP_CHANGED: "题目已变化，请同步房间。", RAID_NOT_EXPIRED: "答题时间尚未结束。",
    RAID_EXPIRED: "答题已超时，请结算。", RAID_ALREADY_ALIGNED: "本轮已提交位置。",
    RAID_PENDING: "请先完成本轮队伍解谜。",
    PUBLIC_MATCH_COOLDOWN: "公开组队仍在冷却，可通过私密邀请或单人进入。",
    RESCUE_ALREADY_REQUESTED: "已发出呼救。", RESCUE_UNAVAILABLE: "本次没有剩余救援机会。",
    PLAYER_NOT_DOWN: "角色仍在战斗中。", PLAYER_DOWN: "角色已倒下。", RESCUE_EXPIRED: "自救时间已过。",
    ACTOR_NOT_SPAWNED: "请先召入剧情目标。", ACTOR_ALREADY_SPAWNED: "剧情目标已在场景中。",
    ACTOR_STAGE_REQUIRED: "请先推进到对应的故事阶段。", ACTOR_MISMATCH: "剧情目标已变化，请刷新后查看。",
    INTERLUDE_NOT_READY: "请稍候再继续故事。", NOT_AN_INTERLUDE: "当前剧情已变化，请刷新后查看。",
    UNKNOWN_LOADOUT: "该方案不存在，请刷新后查看。", STALE_LOADOUT: "装备已变化，请重新保存方案。",
    NO_LOCK_POLICY: "请先启用锁定策略。", NO_LOCK_MATCH: "当前没有需要锁定的装备。",
    INVALID_LOCK_OPTION: "该锁定策略不可用。", INVALID_LOCK_FILTER: "请检查槽位筛选。",
    INVALID_LOCK_SCHEME: "请检查套装与主属性条件。", UNKNOWN_GEAR_SET: "套装已变化，请刷新后查看。",
    UNKNOWN_LOCK_SCHEME: "没有找到指定规则。", GEAR_PREFERENCES_FULL: "装备偏好记录已满。",
    INCOMPATIBLE_PROGRESSION: "存档与当前成长规则不一致，请联系管理员。", LEVEL_LIMIT: "已达到当前等级上限。",
    PROMOTION_LOCKED: "尚未满足突破条件。", PROMOTION_LIMIT: "已达到最高突破阶段。",
    UNKNOWN_EXP_MATERIAL: "经验材料已变更，请刷新后查看。", PROGRESSION_DISABLED: "本服暂未开放成长。",
    INVALID_TARGET_LEVEL: "目标等级应高于当前等级且在突破上限内。", TARGET_LEVEL_DISABLED: "本服暂未配置按目标等级升级。",
    EXP_OVERFLOW: "经验超出范围，请减少材料数量。",
    FACILITY_OCCUPIED: "请先到探索地图站起或离车。", UNKNOWN_FACILITY: "当前设施已变更，请刷新。",
    CHAIR_RESERVED: "已有预约，请先入座或取消。", CHAIR_EXPIRED: "座位预约已到期，请重新预约。",
    CHAIR_NOT_RESERVED: "请先预约座位。", TREE_COOLDOWN: "树木正在恢复，稍后可再次采集。",
    VEHICLE_EXISTS: "请先收回已有轨车。", UNKNOWN_VEHICLE: "轨车已变更，请刷新。",
    STALE_VEHICLE: "轨车线路已变更，请收回后重新召唤。", NOT_ABOARD: "请先登车。",
    SAME_STATION: "请选择其他站点。", VEHICLE_COOLDOWN: "请等待轨车再次发车。",
    DRAWS_DISABLED: "本服暂无每日藏品。", DRAW_CLOSED: "本期藏品册未开放。",
    DRAW_STALE: "收藏记录已更新，请刷新。", DRAW_ALREADY_OPEN: "心愿栏已开通。",
    DRAW_WISH_CLOSED: "请先开通心愿栏。", DRAW_WISH_UNCHANGED: "请选择不同的心愿。",
    UNKNOWN_CARD: "未找到此藏品。", UNKNOWN_SCHEDULE: "本期藏品册不存在。",
    DRAW_UNAVAILABLE: "暂时无法领取藏品。", DRAW_RULES_CHANGED: "本期藏品规则已变化，请联系管理者。",
    EXCHANGE_DISABLED: "本服暂未开放限时集市。", EXCHANGE_CLOSED: "摊位当前未开放。",
    EXCHANGE_STALE: "商品或购买记录已变化，请先刷新。", EXCHANGE_ENERGY: "集市体力不足。",
    EXCHANGE_FULL: "补充体力会超过上限。", EXCHANGE_SOLD_OUT: "商品库存不足。",
    EXCHANGE_MISSION: "回归任务已变更或过期。", EXCHANGE_NOT_READY: "购买数量未达到回归任务要求。",
    EXCHANGE_CLAIMED: "回归奖励已领取。", UNKNOWN_OFFER: "商品已变更，请刷新。",
    UNKNOWN_SHOP: "当前摊位不存在或暂不可用。",
    ADVISOR_STALE: "建议已过期，请刷新后重新查看。", ADVISOR_LIMIT: "推荐整套至多支持 32 个槽位。",
    ADVISOR_UNCHANGED: "当前穿戴已符合建议。", ADVISOR_CAP: "本次升级不会增加战斗属性。",
    RECLAMATION_DISABLED: "本服暂未开放饰品回收。", RECLAMATION_LIMIT: "本期回收操作次数不足。",
    RECLAMATION_SCHEDULE: "活动已更新，请刷新。", RECLAMATION_CREDIT_LIMIT: "可用积分将超出上限。",
    INSUFFICIENT_CREDIT: "积分不足，请先供货。", UNKNOWN_RECLAMATION_RECIPE: "定制配方已变更，请刷新。",
    INVALID_RECLAMATION_PROPS: "请选择不同的主属性和附加属性。", RECLAMATION_UNCHANGED: "请改为不同的附加属性。",
    RECLAMATION_PENDING: "请先确认待选属性。", RECLAMATION_NOT_PENDING: "待选属性已变更，请刷新。",
    EQUIPMENT_REFERENCED: "装备被换装方案引用，请先调整方案。", NO_RECOMMENDATION: "未找到可推荐的装备。",
    ESTATES_DISABLED: "本服暂未开放庭院方案。", UNKNOWN_HOME_MODULE: "该庭院方案已变更，请同步家园。",
    HOME_MODULE_LOCKED: "请先解锁庭院方案。", HOME_MODULE_UNLOCKED: "该方案已解锁。",
    HOME_MODULE_ACTIVE: "当前已使用该方案。", HOME_MODULE_LIMIT: "已达到庭院方案上限。",
    HOME_COMFORT_REQUIRED: "庭院最高舒适度不足。", HOME_VISIT_REQUIRED: "请先到访指定观景室。",
    HOME_ROOM_ACTIVE: "请先走出观景室。", HOME_ROOM_REQUIRED: "请先进入观景室。",
    HOME_DOOR_REQUIRED: "请先到屋门。", HOME_LOCATION_REQUIRED: "请先回到庭院入口。",
    HOME_POINT_BLOCKED: "目标位置受阻，请先调整家具。", UNKNOWN_HOME_POINT: "位置已变更，请同步家园。",
    HOME_LAYOUT_CHANGED: "庭院布局已有改动，请使用结束编辑。", HOME_EDIT_REQUIRED: "请先进入编辑模式。",
    HOME_REQUIRED: "请先进入家园。", HOME_EDIT_ACTIVE: "请先结束庭院编辑。",
    UNKNOWN_RESIDENT_EVENT: "当前邀约已变更，请刷新。", UNKNOWN_RESIDENT_TALK: "该对话已变更，请刷新。",
    RESIDENT_EVENT_ACTIVE: "请先完成或取消当前邀约。", RESIDENT_EVENT_EXPIRED: "邀约已到期，请重新邀请伙伴。",
    RESIDENT_EVENT_REQUIRED: "请先邀请伙伴。", RESIDENT_EVENT_LOCKED: "请先领取前置邀约奖励。",
    RESIDENT_REWARD_PENDING: "请先领取邀约奖励。", RESIDENT_REWARD_REQUIRED: "邀约尚未完成。",
    RESIDENT_TALK_REQUIRED: "请先选择对话。", RESIDENT_TALK_SELECTED: "已选择对话，请完成或取消邀约。",
    RESIDENT_ALREADY_TALKED: "今天已交谈。", RESIDENT_FURNITURE_REQUIRED: "家具位置已变，请取消邀约并重新邀请。",
    RESIDENT_AVATAR_MISMATCH: "伙伴与邀约不匹配，请刷新。", RESIDENT_STORE_FULL: "请先收取暂存的好感经验。",
    NO_RESIDENT_EXP: "尚未累积好感经验。", FRIENDSHIP_LEVEL_REQUIRED: "好感等级不足。",
    COOP_UNAVAILABLE: "当前副本没有协作点。", COOP_POINT_MISMATCH: "协作点不匹配，请同步房间。",
    COOP_ALREADY_STARTED: "协作点已经激活。", COOP_NOT_STARTED: "请先激活协作点。",
    HANDOFF_USED: "本次交接机会已使用。", HANDOFF_PENDING: "接手后不可再次交接。",
    TARGET_NOT_IN_ROOM: "对方已离开房间。", TARGET_DOWN: "倒地队员无法行动。",
    TARGET_NOT_DOWN: "队友尚未倒地。", RESCUE_EXHAUSTED: "队伍救援次数已用完。",
    ALREADY_FOCUSED: "已经瞄准，请调整方向。", NOT_FOCUSED: "请先瞄准。", INVALID_FOCUS: "请选择瞄准方向。",
    DIRECTION_REQUIRED: "请先选择瞄准方向。", CARDINAL_DIRECTION_REQUIRED: "请沿水平或竖直方向瞄准。",
    PROJECTILE_IN_FLIGHT: "上一发投射物仍在飞行。", ABILITY_NOT_EQUIPPED: "请先装配这个技能。",
    ABILITIES_ALREADY_BOUND: "已经装配，请更换技能。", ABILITIES_NOT_BOUND: "请先装配技能。",
    REBIND_COOLDOWN: "请稍后再更换技能。", UNCHANGED_ABILITIES: "当前技能未变化。",
    UNKNOWN_FIELD_SKILL: "该技能不可用。", INVALID_FIELD_TARGET: "请选择有效目标。", DUPLICATE_ABILITY: "不可重复装配。",
    WATER_ACTIVE: "请先在冒险页游出水域。", WATER_CROSSING: "路线穿过水域，请分步移动或绕行。",
    NOT_IN_WATER: "已离开水域，请刷新。", DROWN_REQUIRED: "涉水时间已到，请先结算落水。",
    DROWN_TOO_EARLY: "仍可游向安全点。", AVATAR_DOWN: "角色已倒地，请先到冒险页复活。",
    AVATAR_NOT_DOWN: "角色没有倒地。", ANIMATION_REQUIRED: "请先确认倒地。",
    ANIMATION_CONFIRMED: "已确认倒地。", REVIVE_NOT_READY: "还未到复活时间。",
    UNKNOWN_JUMP_POINT: "该入口已变更。", UNKNOWN_GROUP_TRIGGER: "快捷交互已变更。",
    WAYPOINT_REGION_REQUIRED: "未找到传送点区域记录。", WAYPOINT_REGION_INSIDE: "请先离开传送点区域。",
    UNKNOWN_TRIAL: "该试炼已变更，请刷新。", TRIAL_CLOSED: "当前不在开放时间内。",
    TRIAL_LOCKED: "请先完成前置试炼。", TRIAL_IN_PROGRESS: "请先在冒险页完成角色试炼。",
    TRIAL_LIMIT: "今日已达到试炼次数上限。", TRIAL_CLAIM_REQUIRED: "请先领取待领的试炼奖励。",
    TRIAL_SKILL_LOCKED: "当前角色不能使用此技能。", NO_ACTIVE_TRIAL: "试炼已结束，请刷新。",
    TRIAL_REWARD_NOT_READY: "尚未获得试炼奖励。", TRIAL_ENTRY_MISMATCH: "角色试炼已变更，请刷新。",
    OBJECTIVE_NOT_ACTIVE: "对应任务或阶段已结束，请刷新。", OBJECTIVE_TYPE_MISMATCH: "任务条件已变化，请刷新。",
    OBJECTIVE_STAGE_MISMATCH: "任务阶段已变化，请刷新。", OBJECTIVE_CREDIT_REQUIRED: "已记录进度不足，请减少提交数量。",
    TOO_MANY_ACTIVE_OBJECTIVES: "请先完成一个分阶段任务。", AMBIGUOUS_WATCHER: "当前目标对应多个任务，请联系管理员。",
    JOURNAL_DISABLED: "本服暂未开启探索图鉴。", UNKNOWN_CODEX: "图鉴条目已变更，请刷新。",
    CODEX_TYPE_MISMATCH: "图鉴类别已变更，请刷新。", TUTORIAL_UNREAD: "请先阅读对应的入门指南。",
    CODEX_LOCKED: "请先满足图鉴条目的解锁条件。", CODEX_READ_REQUIRED: "请先阅读指定图鉴。",
    UNKNOWN_TUTORIAL_REWARD: "教程奖励已变更，请刷新。", UNKNOWN_JOURNAL_OPTION: "该图鉴选项已变更，请刷新。",
    JOURNAL_LIMIT: "已达到图鉴记录上限。",
    FIREWORKS_DISABLED: "本服暂未开放信号烟花。", UNKNOWN_SCHEME: "信号方案不存在。",
    UNKNOWN_EFFECT: "此段信号不存在。", FIREWORKS_STALE: "方案版本已变化，请刷新后核对。",
    FIREWORKS_LOCKED: "请先激活发射台所需的场景标记。", FIREWORKS_ACTIVE: "请等待当前信号结束。",
    FIREWORKS_COOLDOWN: "发射台还在冷却中。", FIREWORKS_INCOMPLETE: "请先保存所有信号段。",
    FIREWORKS_PATTERN: "相邻信号颜色必须不同，高度必须逐段升高。", FIREWORKS_ORDER: "信号顺序已变化，请刷新。",
    FIREWORKS_UNCHANGED: "此段信号没有改动。", INVALID_EFFECT: "信号参数不可用，请刷新。",
    SCULPTURE_DISABLED: "本服暂无冰灯工坊。", SCULPTURE_STALE: "作品或规则已变化，请刷新。",
    SCULPTURE_LOCKED: "请先解锁该造型。", SCULPTURE_SITE: "当前灯座不可用。",
    SCULPTURE_LAYER: "请先切换至灯座所在图层。", SCULPTURE_UNCHANGED: "造型未变更。",
    SCULPTURE_NOT_SELECTED: "请先选定冰灯造型。", SCULPTURE_OCCUPIED: "此灯座已有作品。",
    SCULPTURE_COOLDOWN: "冰灯工坊尚在冷却。", SCULPTURE_LIKED: "已经点亮此作品。",
    UNKNOWN_MODEL: "未找到该造型。", UNKNOWN_SCULPTURE: "未找到该作品。", INVALID_SCULPTURE: "图案或方向不符合造型要求。",
    GALLERY_DISABLED: "本服暂无手作展厅。", GALLERY_UNKNOWN_TEMPLATE: "展厅模板已变化，请刷新。",
    GALLERY_INVALID_PIECES: "每套外观至多四件。", GALLERY_UNKNOWN_PIECE: "外观已变化，请刷新。",
    GALLERY_DUPLICATE_SLOT: "每个展示槽位只能选择一件外观。",
    GALLERY_CLOSED: "展厅未开启，请先进入。", GALLERY_SLOT_USED: "这个展厅位置已使用。",
    GALLERY_SLOT_EMPTY: "请先在此位置创建展厅。", GALLERY_NO_AVATAR: "请先选用展示角色。",
    GALLERY_PIECE_LOCKED: "这件外观尚未解锁。", GALLERY_CARD_LOCKED: "需要先拥有这件藏品。",
    GALLERY_STALE: "展卡内容已变化，请刷新。", GALLERY_UNCHANGED: "展卡设置没有变化。",
    BEACONS_DISABLED: "本服未开放航标训练。", BEACON_UNKNOWN: "此航标课目不可用。",
    BEACON_LOCKED: "请先通过前置课目。", BEACON_LIMIT: "今天的正式训练次数已用完。",
    BEACON_ACTIVE: "请先结束正在进行的训练。", BEACON_INACTIVE: "当前没有进行中的训练。",
    BEACON_STALE: "课目已更新，请刷新。", BEACON_SEQUENCE: "提交序号已变化，请刷新核对。",
    BEACON_INDEX: "信号已变化，请等待下一次提示。", BEACON_EARLY: "信号尚未开始。",
    BEACON_FINISHED: "本轮信号已结束，请结算。", BEACON_RUNNING: "本轮训练仍在进行。",
    BEACON_DIRECTION: "请选择有效方向。", BEACON_PATTERN: "请检查信号时间与间隔。",
    BEACON_NO_REWARD: "没有可领取的训练奖励。", BEACON_UNCHANGED: "私人课目没有变化。",
    BARGAIN_LIMIT: "已达到议价记录上限。", UNKNOWN_BARGAIN: "该交易已下架，请刷新。", BARGAIN_LOCKED: "请先满足商贩的交易条件。",
    BARGAIN_COMPLETED: "该交易已完成。", BARGAIN_COOLDOWN: "请等商贩休息完再出价。",
    BARGAIN_RAISE_REQUIRED: "本次出价必须高于上一次。", BARGAIN_TERMS_CHANGED: "商贩已变更交易条件，请刷新后重新确认。",
    UNKNOWN_DEVICE: "设备不存在，请刷新。", DEVICE_NOT_FOUND: "设备已被移除，请刷新。",
    DEVICE_EXPIRED: "设备已过期，可重新放置。", DEVICE_CHANGED: "设备配置已变化，请刷新。",
    DEVICE_ALREADY_PLACED: "该设备已放置。", DEVICE_LIMIT: "已达到临时设备上限。",
    DEVICE_COOLDOWN: "设备仍在冷却，请稍候。", DEVICE_UNCHANGED: "设备已处于所选状态。",
    DEVICE_OCCUPIED: "请先离开设备位置或拆除阻挡的设备。", DEVICE_LAMP_REQUIRED: "请先点亮对应提灯。",
    DEVICE_FLAG_REQUIRED: "请先完成场景中的前置交互。", DEVICE_POSITION_REQUIRED: "请先站在浮台所在端点。"
  };
  let token = "", etag = "", page = "overview", busy = false, toast;
  let player, catalog, contacts, chat, queueTimer, clockTimer, trainedAvatar = "", cookingAvatar = "";
  let journey = {};
  let interludeTimer;
  let finder = null;
  let fieldTimer, fieldPaused = false;
  let rooms, roomDraft = {};
  let roomTimer, polling, roomTag = "", roomCursor = 0, pollDelay = 0;
  let autoRooms = true, composing = false;
  const make = (tag, cls = "", ...children) => {
    const node = document.createElement(tag);
    if (cls) node.className = cls;
    node.append(...children);
    return node;
  };
  const div = (cls, ...children) => make("div", cls, ...children);
  const icon = id => {
    const svg = document.createElementNS("http://www.w3.org/2000/svg", "svg");
    const use = document.createElementNS(svg.namespaceURI, "use");
    use.setAttribute("href", "#" + id);
    svg.setAttribute("class", "icon");
    svg.setAttribute("aria-hidden", "true");
    svg.append(use);
    return svg;
  };
  const button = (label, fn, cls = "") => {
    const el = make("button", cls, label);
    el.type = "button";
    el.addEventListener("click", () => perform(fn));
    return el;
  };
  const input = (name, value = "", max = 64) => {
    const el = make("input");
    el.value = value;
    el.placeholder = name;
    el.setAttribute("aria-label", name);
    el.maxLength = max;
    el.autocomplete = "off";
    return el;
  };
  // HTML maxlength counts UTF-16 units. The server counts Unicode code points.
  function profileField(name, value, limit, required = false) {
    const field = input(name, value, limit * 2);
    field.required = required;
    const validate = () => {
      const invalid = /[\x00-\x1f\x7f]/.test(field.value);
      field.setCustomValidity(invalid ? "请移除控制字符。" :
        required && !field.value.trim() ? "请填写" + name + "。" :
        [...field.value].length > limit ? name + "最多 " + limit + " 个字符。" : "");
    };
    field.addEventListener("input", validate);
    validate();
    return field;
  }
  function select(name, options) {
    const el = make("select");
    el.setAttribute("aria-label", name);
    for (const [value, text] of options) el.add(new Option(text, value));
    return el;
  }
  const label = (name, field) => make("label", "", name, field);
  const text = value => make("p", "", String(value));
  const small = value => make("small", "", String(value));
  const tag = value => make("span", "tag", String(value));
  const hint = value => make("p", "empty", value);
  const panel = (title, ...children) => make("section", "panel", make("h2", "", title), ...children);
  const info = (heading, detail) => div("", make("h3", "", heading), text(detail));
  const row = (primary, ...controls) => div("row", primary, div("tools", ...controls));
  const items = obj => entries(obj).map(([id, count]) => "#" + id + " × " + count).join("、");
  const badge = (title, value, dest) => {
    const el = button(icon(dest), () => open(dest), "panel");
    el.append(small(title), make("strong", "", String(value)));
    return el;
  };
  function list(panel, data, render, empty) {
    if (!data.length) panel.append(hint(empty));
    // Large operator catalogs and imported inventories should remain responsive.
    let offset = 0;
    const more = button("显示更多", () => next(), "quiet");
    function next() {
      more.remove();
      for (const entry of data.slice(offset, offset + 40)) panel.append(render(entry));
      offset += 40;
      if (offset < data.length) panel.append(more);
    }
    next();
    return panel;
  }

  async function request(path, method = "GET", body, revision, options = {}) {
    const headers = {};
    if (token) headers.Authorization = "Bearer " + token;
    if (body) headers["Content-Type"] = "application/json";
    if (revision) headers["If-Match"] = revision;
    if (options.ifNoneMatch) headers["If-None-Match"] = options.ifNoneMatch;
    const controller = options.controller || new AbortController();
    const timer = setTimeout(() => controller.abort(), 15000);
    try {
      const response = await fetch(path, {method, headers, mode: "same-origin", credentials: "omit",
        cache: "no-store", redirect: "error", referrerPolicy: "no-referrer",
        body: body ? JSON.stringify(body) : undefined, signal: controller.signal});
      if (response.status === 304 && options.ifNoneMatch) return null;
      const parsed = await response.json();
      if (!response.ok) throw Object.assign(new Error(), {code: parsed.error, status: response.status});
      return {data: parsed.data ?? parsed, etag: response.headers.get("ETag")};
    } finally {
      clearTimeout(timer);
    }
  }

  function message(value, error = false) {
    clearTimeout(toast);
    const note = $("notice");
    note.textContent = value;
    note.className = error ? "error" : "";
    note.hidden = false;
    toast = setTimeout(() => { note.hidden = true; }, error ? 8500 : 3700);
  }

  function forget(feedback = "") {
    stopRoomPoll();
    clearTimeout(fieldTimer);
    fieldPaused = false;
    autoRooms = true;
    composing = false;
    roomTag = "";
    roomCursor = pollDelay = 0;
    $("username").value = "";
    token = etag = "";
    player = catalog = contacts = chat = null;
    finder = null;
    page = "overview";
    $("workspace").hidden = true;
    $("content").replaceChildren();
    clearInterval(queueTimer);
    clearInterval(clockTimer);
    clearInterval(interludeTimer);
    trainedAvatar = cookingAvatar = "";
    journey = {};
    rooms = null;
    roomDraft = {};
    $("who").textContent = $("revision").textContent = "";
    clearTimeout(toast);
    $("notice").hidden = true;
    $("notice").textContent = "";
    $("signin").hidden = false;
    $("password").value = "";
    $("feedback").textContent = feedback;
  }

  async function perform(action) {
    if (busy) return;
    stopRoomPoll();
    clearTimeout(fieldTimer);
    busy = true;
    const area = $("workspace").hidden ? $("login") : $("workspace");
    area.setAttribute("aria-busy", "true");
    try {
      await action();
    } catch (error) {
      const msg = failures[error.code] || (error.status ? "操作未完成，请检查数据和服务器规则。" :
        "未能确认操作结果，请刷新核对后再试。");
      if (error.status === 401 || $("workspace").hidden) {
        forget(error.status === 401 && !token ? failures.INVALID_CREDENTIALS : msg);
      } else {
        message(msg, true);
      }
    } finally {
      busy = false;
      area.removeAttribute("aria-busy");
      scheduleRoomPoll();
      scheduleField();
    }
  }

  function record(snapshot) {
    if (!snapshot.etag || !snapshot.data?.state) throw new Error("Missing versioned snapshot");
    player = snapshot.data;
    etag = snapshot.etag;
  }
  async function change(action, args = {}, feedback = "已保存") {
    // A failed or ambiguous response is never retried against a new version.
    const snapshot = await request("/api/v1/actions", "POST", {action, args}, etag);
    record(snapshot);
    render();
    message(feedback);
  }
  async function refresh() {
    if (page === "dungeons") {
      const rules = await request("/api/v1/catalog");
      await loadRooms();
      catalog = rules.data;
      return render();
    }
    const [snapshot, rules] = await Promise.all([request("/api/v1/player"), request("/api/v1/catalog")]);
    record(snapshot);
    catalog = rules.data;
    fieldPaused = false;
    if (page === "friends") await loadFriends();
    render();
  }
  async function open(dest) {
    if (dest === "friends") await loadFriends();
    if (dest === "dungeons") await loadRooms();
    clearTimeout(toast);
    $("notice").hidden = true;
    page = dest;
    render();
    $("heading").focus({preventScroll: true});
    window.scrollTo(0, 0);
  }
  function render() {
    clearInterval(queueTimer);
    clearInterval(clockTimer);
    clearInterval(interludeTimer);
    $("who").textContent = "UID " + player.uid;
    $("revision").textContent = "存档 v" + player.version;
    $("heading").textContent = names[page];
    for (const el of $("nav").children) {
      if (el.dataset.page === page) el.setAttribute("aria-current", "page");
      else el.removeAttribute("aria-current");
    }
    const result = {overview, adventure, dungeons, inventory, goals, team, seasons, housing, mail, friends}[page](player.state);
    $("content").replaceChildren(...result);
  }

  function starterSetup(state, starters) {
    const picker = make("fieldset", "starters", make("legend", "", "选择初始角色"));
    const nickname = profileField("初始昵称", "", 16);
    nickname.placeholder = "留空保留 " + state.profile.nickname;
    const start = button("确认选择", async () => {
      if (!nickname.reportValidity()) return;
      const choice = picker.querySelector("input:checked");
      if (!choice) return;
      const args = {avatarId: +choice.value};
      if (nickname.value.trim()) args.nickname = nickname.value.trim();
      if (!confirm("确定选择「" + starters[choice.value].name + "」吗？每个存档只能选择一次。")) return;
      await change("onboarding.start", args, "角色已加入队伍");
      const guide = $("guide");
      if (guide) guide.open = true;
      (guide?.querySelector("summary") || $("heading")).focus();
    }, "primary");
    start.disabled = true;
    const choices = div("starter-options");
    for (const [id, def] of entries(starters)) {
      const radio = make("input");
      radio.type = "radio";
      radio.name = "starter";
      radio.value = id;
      radio.addEventListener("change", () => { start.disabled = false; });
      const rewards = items(def.items);
      const caption = make("span", "", make("strong", "", def.name + " · #" + id));
      if (rewards) caption.append(small("初始物品　" + rewards));
      choices.append(make("label", "", radio, caption));
    }
    picker.append(choices);
    const setup = panel("组建第一支队伍", div("stack",
      text("确认后，角色将自动加入队伍。每个存档只能选择一次，也可以稍后再选。"),
      picker, div("starter-submit", label("初始昵称（可选，最多 16 个字符）", nickname), start)));
    setup.id = "starter-setup";
    return setup;
  }

  function playerGuide(state, tutorials) {
    const saved = state.onboarding || {};
    const receipts = saved.tutorials || {};
    const read = tutorials.filter(([id]) => id in receipts).length;
    const title = tutorials.length ? "入门指南　已读 " + read + " / " + tutorials.length : "操作偏好";
    const guide = make("details", "panel guide", make("summary", "", title));
    guide.id = "guide";
    guide.open = $("guide")?.open || false;
    const mode = select("常用操作方式", [["", "未设置"], ["keyboard", "键盘"],
      ["controller", "手柄"], ["touchscreen", "触屏"]]);
    mode.value = saved.inputType || "";
    const save = button("保存偏好", () => change("onboarding.input", {inputType: mode.value}, "操作偏好已保存"));
    save.disabled = true;
    mode.addEventListener("change", () => { save.disabled = !mode.value || mode.value === saved.inputType; });
    for (const [id, lesson] of tutorials) {
      const done = id in receipts;
      const mark = done ? tag("已读") : button("标为已读", async () => {
        await change("onboarding.tutorial", {tutorialId: +id}, "已记录阅读进度");
        $("guide").querySelector("summary").focus({preventScroll: true});
      });
      if (!done) mark.setAttribute("aria-label", "标为已读 · " + lesson.title);
      guide.append(row(info(lesson.title, lesson.text), mark));
    }
    guide.append(row(info("常用操作方式", "记录你的偏好，不改变本页的操作方式。"), mode, save));
    return guide;
  }

  function growthMeter(level, exp, curve, caption) {
    const required = curve[level - 1];
    if (!required) return text("等级 " + level + " · 已达最高等级");
    const bar = make("progress");
    bar.max = required;
    bar.value = Math.min(exp, required);
    bar.setAttribute("aria-label", caption);
    return div("", text("等级 " + level + " · 经验 " + exp + " / " + required), bar);
  }

  function playerGrowth(profile) {
    const config = catalog.progression?.player;
    const earned = entries(profile.levelRewards).filter(([, reward]) => reward.pendingRewards);
    if (!config && !earned.length) return null;
    const pane = panel("玩家成长");
    if (config) {
      pane.append(growthMeter(profile.level, profile.exp || 0, config.exp, "玩家经验"));
      if (entries(config.experienceEvents).length) {
        const signals = {"daily.claim": "领取每日奖励", "quest.claim": "领取任务奖励",
          "combat.win": "战胜关卡", "dungeon.clear": "通关副本", "field.clear": "完成实时遭遇"};
        const details = make("details", "route-planner", make("summary", "", "经验来源"));
        for (const [key, event] of entries(config.experienceEvents)) {
          const title = signals[event.signal] || "达成目标";
          const id = event.signal === "daily.claim" ? "" : " #" + event.id;
          const limit = event.dailyLimit ? " · 每天最多 " + event.dailyLimit + " 次" : "";
          details.append(text(title + id + " · 经验 +" + config.sources[key] + limit));
        }
        pane.append(details);
      }
    }
    if (earned.length) list(pane, earned, ([level, reward]) =>
      row(info("等级 " + level + " 奖励", items(reward.pendingRewards)), button("领取等级奖励 #" + level, () =>
        change("player.level.claim", {level: +level}, "等级奖励已领取"))));
    return pane;
  }

  function groupRewards(state) {
    const config = catalog.world?.achievementGroups || {};
    const saved = state.world?.achievementGroups || {};
    const ids = [...new Set([...Object.keys(config), ...Object.keys(saved)])];
    if (!ids.length) return null;
    return list(panel("成就组"), ids, id => {
      const record = saved[id], group = config[id];
      const needed = (group?.requires || []).filter(key => state.world?.achievements?.[key]?.completedAt == null);
      const detail = info(group?.name || "成就组 #" + id, items(record?.pendingRewards || group?.rewards));
      if (record?.claimedAt != null) return row(detail, tag("已领取"));
      if (record?.pendingRewards) return row(detail, button("领取成就组 #" + id, () =>
        change("achievement.group.claim", {groupId: +id}, "成就组奖励已领取")));
      if (needed.length) detail.append(small("待完成　" + needed.map(key => "#" + key).join("、")));
      return row(detail, tag("进行中"));
    });
  }

  function avatarGrowth(state) {
    const config = catalog.progression?.avatar, roster = entries(state.world?.avatars);
    if (!config || !roster.length) return null;
    const choices = roster.map(([id, avatar]) => [id, "角色 #" + id + " · 等级 " + (avatar.level || 1)]);
    const pick = adventurePicker("growthAvatar", "成长角色", choices);
    const avatarId = +pick.value, avatar = state.world.avatars[avatarId];
    const level = avatar.level || 1, rank = avatar.promoteLevel || 0;
    const step = config.promotions?.[rank], limit = step?.level || config.exp.length + 1;
    const body = div("stack", label("成长角色", pick),
      growthMeter(level, avatar.exp || 0, config.exp, "角色经验"),
      small("突破 " + rank + " 阶 · 当前等级上限 " + limit));
    const pane = panel("角色成长", body);
    const proposal = div("");
    const reset = () => proposal.replaceChildren();
    body.addEventListener("input", reset);
    const preview = (action, name, read) => button("预览" + name, async () => {
      const args = read(), version = etag;
      if (!args) return;
      const valid = () => proposal.isConnected && etag === version && JSON.stringify(args) === JSON.stringify(read());
      const reply = await request("/api/v1/actions/preview", "POST", {action, args}, version);
      if (!valid()) return;
      if (!reply.data.preview || reply.data.version !== player.version) throw new Error("Invalid preview");
      const after = reply.data.state, target = after.world.avatars[avatarId];
      const costs = entries(state.inventory).map(([key, n]) => [key, n - (after.inventory[key] || 0)])
        .filter(([, count]) => count > 0);
      const value = "等级 " + level + " → " + target.level + " · 突破 " + rank + " → " +
        (target.promoteLevel || 0) + " · 经验余额 " + (target.exp || 0);
      const confirm = button("确认" + name, () => {
        if (!valid()) return reset();
        return change(action, args, "角色成长已更新");
      }, "primary");
      proposal.replaceChildren(div("proposal", make("strong", "", "角色 #" + avatarId + " · " + name + "预览"),
        text(value), text("消耗 " + (items(Object.fromEntries(costs)) || "无")),
        div("tools", confirm, button("取消成长预览", reset, "quiet"))));
    });
    if (level > limit || rank > (config.promotions?.length || 0)) {
      body.append(hint(failures.INCOMPATIBLE_PROGRESSION));
    } else if (level === limit && step) {
      body.append(text("突破消耗 " + items(step.cost)));
      if (state.profile.level < step.minPlayerLevel) body.append(tag("玩家等级 " + step.minPlayerLevel + " 开放"));
      else body.append(preview("avatar.promote", "突破", () => ({avatarId})));
    } else if (level < limit) {
      if (config.targetMaterial) {
        const target = integerField("目标等级", level + 1, level + 1, limit);
        body.append(row(info("按目标等级升级", "自动使用材料 #" + config.targetMaterial + " · 持有 " +
          (state.inventory[config.targetMaterial] || 0)), label("目标等级", target),
          preview("avatar.advance", "升级", () =>
            target.reportValidity() ? {avatarId, targetLevel: target.valueAsNumber} : null)));
      }
      const choices = entries(config.materials).map(([id, mat]) =>
        [id, "#" + id + " · 每件经验 +" + mat.exp + " · 持有 " + (state.inventory[id] || 0)]);
      if (choices.length) {
        const material = select("经验材料", choices);
        const count = integerField("材料数量", 1, 1, 2147483647);
        const controls = div("stack", div("grid", label("经验材料", material), label("材料数量", count)),
          preview("avatar.upgrade", "材料升级", () => {
            if (!count.reportValidity()) return null;
            return {avatarId, items: {[material.value]: count.valueAsNumber}};
          }));
        const manual = make("details", "route-planner", make("summary", "", "手动选择升级材料"), controls);
        manual.open = !config.targetMaterial;
        body.append(manual);
      }
    }
    body.append(proposal);
    return pane;
  }

  function overview(state) {
    const p = state.profile;
    const profile = make("section", "panel hero", icon("team"), small("UID " + player.uid + "    /    Lv. " + p.level),
      make("h2", "", p.nickname), text(p.signature || "还没有设置签名"));
    const stats = div("stats", badge("物品种类", entries(state.inventory).length, "inventory"),
      badge("已获角色", entries(state.world?.avatars).length, "team"),
      badge("未读邮件", state.mail.filter(m => !m.read && m.expiresAt > now()).length, "mail"));
    const nick = profileField("昵称", p.nickname, 16, true);
    const bio = profileField("签名", p.signature, 140);
    const edit = panel("修改资料", div("stack", label("昵称", nick), label("签名", bio),
      button("保存资料", () => {
        if (!nick.reportValidity() || !bio.reportValidity()) return;
        return change("profile.update", {nickname: nick.value, signature: bio.value}, "个人资料已更新");
      }, "primary")));
    const todo = panel("今日安排");
    const daily = catalog.economy.daily;
    if (daily) {
      const claimed = state.dailyDay >= Math.floor((now() + 14400) / 86400);
      todo.append(row(info("每日奖励", items(daily)), claimed ? tag("已领取") :
        button("领取", () => change("daily.claim", {}, "每日奖励已放入背包"))));
    }
    const active = entries(state.world?.quests).filter(([, q]) => !q.claimedAt).length;
    todo.append(row(info("任务进度", active + " 个进行中或待领奖"), button("查看任务", () => open("goals"))));
    const jobs = entries(state.expeditions);
    todo.append(row(info("离线派遣", jobs.filter(([, j]) => j.finishAt <= now()).length + " 个可领取"),
      button("管理队伍", () => open("team"))));
    const content = [profile];
    const starters = catalog.onboarding?.starters;
    const tutorials = entries(catalog.onboarding?.tutorials);
    const world = state.world || {};
    const hasAvatars = entries(world.avatars).length > 0;
    const saved = state.onboarding || {};
    const fresh = !hasAvatars && !entries(world.teams).length && !("activeTeamId" in world) &&
      !("activeAvatarId" in world) && !("startedAt" in saved) && !("avatarId" in saved);
    if (fresh && entries(starters).length) content.push(starterSetup(state, starters));
    content.push(stats);
    const growth = playerGrowth(p);
    if (growth) content.push(growth);
    if (hasAvatars && (tutorials.length || entries(starters).length)) content.push(playerGuide(state, tutorials));
    content.push(div("grid", todo, edit));
    return content;
  }

  function collections(state, updates) {
    const config = catalog.draws, schedules = entries(config?.schedules);
    if (!schedules.length) return null;
    const saved = state.draws || {};
    const box = make("details", "panel guide", make("summary", "", "每日藏品"));
    box.id = "draws";
    box.open = !!$(box.id)?.open;
    const pick = adventurePicker("album", "选择藏品册", schedules.map(([id, def]) => [id, def.name]));
    const scheduleId = +pick.value, def = config.schedules[scheduleId];
    const album = saved.albums?.[scheduleId] || {}, cards = entries(def.cards);
    const stale = album.terms && JSON.stringify(album.terms) !== JSON.stringify(def);
    const submit = (type, data, note) => explore("draws." + type,
      {type: def.type, scheduleId, ...data}, note, box.id);
    const progress = info("已收藏 " + entries(album.owned).length + " / " + cards.length + " 种",
      when(def.startsAt) + " 至 " + when(def.endsAt));
    const quota = small("");
    progress.append(quota);
    box.append(label("选择藏品册", pick), progress, text("免费领取。每日 04:00（东八区）重置次数。首次获得每种藏品可得 " +
      items(def.discover) + "，重复获得可得 " + items(def.duplicate) + "。领取前请为每次可能获得的奖励预留背包空间。"));
    const weight = cards.reduce((sum, [, card]) => sum + card.weight, 0);
    const albumGrid = div("items");
    for (const [id, card] of cards) albumGrid.append(div("item", make("strong", "", card.name),
      small("已获 " + (album.owned?.[id] || 0) + " 次"),
      small("基础概率 " + card.weight + " / " + weight)));
    box.append(albumGrid);
    const wishId = album.wishId || 0, misses = album.progress || 0;
    const wishInfo = info(wishId ? "心愿 · " + (def.cards[wishId]?.name || "#" + wishId) : "尚未设置心愿",
      def.guarantee === 1 ? "设置心愿后每次领取都会获得该藏品。" :
        "设置心愿不会改变基础概率。连续 " + (def.guarantee - 1) + " 次未获得心愿藏品，下一次必定获得。更换或取消心愿会清零进度。");
    if (wishId) wishInfo.append(small("已连续 " + misses + " 次未获得 · 最多再领 " + (def.guarantee - misses) + " 次可获得。"));
    const wish = select("心愿藏品", [[0, "取消心愿"], ...cards.map(([id, card]) => [id, card.name])]);
    wish.value = String(wishId);
    const apply = button(album.opened ? "保存心愿" : "开通心愿栏", () => {
      if (!album.opened) return submit("open", {}, "心愿栏已开通");
      if (misses && !confirm("会清空当前 " + misses + " 次未获得记录，确定修改心愿吗？")) return;
      return submit("wish", {itemId: +wish.value}, +wish.value ? "心愿已保存" : "心愿已取消");
    });
    box.append(album.opened ? row(wishInfo, wish, apply) : row(wishInfo, apply));
    const count = integerField("领取藏品次数", 1, 1, 10);
    const pull = button("免费领取藏品", () => {
      if (!count.reportValidity()) return;
      const n = count.valueAsNumber;
      if (n > 1 && !confirm("使用今天的 " + n + " 次免费次数，领取 " + def.name + " 藏品吗？")) return;
      return submit("pull", {count: n, sequence: saved.sequence ?? 1}, "藏品与奖励已入账");
    });
    const remaining = small("");
    box.append(row(remaining, label("次数", count), pull));
    function update() {
      const daily = saved.daily?.period === Math.floor((now() + 14400) / 86400) ? saved.daily : {};
      const total = Math.max(0, config.dailyLimit - (daily.count || 0));
      const here = Math.max(0, def.dailyLimit - (daily.bySchedule?.[scheduleId] || 0));
      const allowed = Math.min(total, here, 10);
      const reason = stale ? "本期规则已变更，请联系管理者" : now() < def.startsAt ? "尚未开放" : now() >= def.endsAt ? "已结束" : "";
      quota.textContent = "今日剩余 " + total + " 次 · 本册剩余 " + here + " 次";
      remaining.textContent = reason || (allowed ? "本次最多领取 " + allowed + " 份" : "今日次数已用完");
      count.max = String(allowed);
      wish.disabled = !!reason;
      apply.disabled = !!reason || (!!album.opened && +wish.value === wishId);
      count.disabled = pull.disabled = !!reason || !allowed;
    }
    wish.addEventListener("change", update);
    updates.push(update);
    const history = (saved.history || []).filter(h => h.scheduleId === scheduleId).reverse();
    if (history.length) {
      const describe = h => info(h.name + (h.isNew ? " · 新藏品" : " · 重复") + (h.guaranteed ? " · 心愿保底" : ""),
        when(h.at) + " · " + items(h.items));
      box.append(make("h3", "", "最近领取"), describe(history[0]));
      if (history.length > 1) box.append(make("details", "", make("summary", "", "本册更早领取记录"),
        ...history.slice(1).map(describe)));
    }
    return box;
  }

  function marketplace(state, updates) {
    const cfg = catalog.exchange;
    if (!cfg?.energy) return null;
    const record = state.exchange || {}, energy = cfg.energy;
    const sheets = entries(cfg.shops).flatMap(([shopId, shop]) => entries(shop.sheets).map(([id, sheet]) =>
      [shopId + "/" + id, shop.name + " · " + sheet.name, sheet]));
    if (!sheets.length) return null;
    const box = make("details", "panel guide", make("summary", "", "限时集市"));
    box.id = "exchange";
    box.open = !!$(box.id)?.open;
    const active = sheet => now() >= sheet.startsAt && now() < sheet.endsAt;
    const stale = record.version > cfg.version;
    const goodsList = entries(cfg.goods);
    const daily = () => record.daily?.period === Math.floor((now() + 14400) / 86400) ? record.daily : {};
    const recovered = () => Math.max(0, now() - (record.recoveredAt ?? now()));
    const balance = () => Math.min(energy.capacity, (record.energy ?? energy.initial) + Math.floor(recovered() / energy.seconds));
    const cost = (bundle, count) => items(Object.fromEntries(entries(bundle).map(([id, n]) => [id, n * count])));
    const enough = (bundle, count) => entries(bundle).every(([id, n]) => (state.inventory[id] || 0) >= n * count);
    const act = (verb, args, note) => explore("exchange." + verb, args, note, box.id);
    const status = info("集市体力", "每 " + energy.seconds + " 秒恢复 1 点。每日 04:00（东八区）重置限购与补给。");
    const detail = small("");
    status.append(detail);
    const refill = button("补充集市体力", () => {
      if (confirm("消耗 " + items(energy.cost) + " 补充 " + energy.pack + " 点体力吗？每日限一次。"))
        return act("refill", {}, "已补充集市体力");
    });
    updates.push(() => {
      const current = balance();
      status.firstElementChild.textContent = "集市体力 " + current + " / " + energy.capacity +
        (current < energy.capacity && record.recoveredAt != null ? " · " + (energy.seconds - recovered() % energy.seconds) + " 秒后恢复 1 点" : "");
      const listed = goodsList.filter(([, goods]) => active(cfg.shops[goods.shopType].sheets[goods.sheetId]));
      const inStock = listed.some(([id, goods]) => (record.stock?.[id] || 0) < goods.stock);
      const blocked = stale ? "请先刷新交易记录" : daily().refilled ? "今天已补充" :
        !listed.length ? "集市未开放" : !inStock ? "商品均已售罄" :
        current + energy.pack > energy.capacity ? "补充后会超过上限" : !enough(energy.cost, 1) ? "材料不足" : "";
      detail.textContent = "补充 " + energy.pack + " 点需 " + items(energy.cost) + (blocked ? " · " + blocked : "");
      refill.disabled = !!blocked;
    });
    box.append(row(status, refill));
    const mission = record.returning;
    if (mission) {
      const {startAt, missionId, target, count, endsAt} = mission;
      const reward = info("回归任务 · 购买 " + count + " / " + target + " 件", items(mission.items));
      const note = small("");
      reward.append(note);
      const claim = button("领取回归奖励", () => act("claim", {missionId, startAt}, "回归奖励已领取"));
      updates.push(() => {
        const valid = !stale && mission.version === cfg.version && cfg.returning?.missionId === missionId &&
          cfg.returning.target === target && JSON.stringify(cfg.returning.items) === JSON.stringify(mission.items) &&
          startAt <= now() && now() < endsAt;
        note.textContent = mission.claimed ? "已领取" : valid ? "截止 " + when(endsAt) : "任务已失效";
        claim.disabled = !valid || mission.claimed || count < target;
      });
      box.append(row(reward, claim));
    }
    const selectSheet = adventurePicker("marketSheet", "集市摊位", sheets);
    const sheet = sheets.find(([id]) => id === selectSheet.value)[2];
    const [shopId, sheetId] = selectSheet.value.split("/").map(Number);
    box.append(label("集市摊位", selectSheet), small(when(sheet.startsAt) + " 至 " + when(sheet.endsAt)));
    const stock = goodsList.filter(([, g]) => g.shopType === shopId && g.sheetId === sheetId);
    list(box, stock, ([id, goods]) => {
      const purchased = record.stock?.[id] ?? 0;
      const remaining = Math.max(0, goods.stock - purchased);
      const count = integerField(goods.name + "购买数量", 1, 1, 10000);
      const title = info(goods.name, "");
      const totals = title.lastElementChild, limit = small("");
      title.append(limit);
      const purchase = button("购买" + goods.name, () => {
        update();
        if (purchase.disabled || !count.reportValidity()) return;
        const n = count.valueAsNumber;
        if (confirm("消耗 " + n * goods.energy + " 点体力、" + cost(goods.cost, n) + " 获得 " + cost(goods.items, n) + " 吗？"))
          return act("buy", {version: cfg.version, goodsId: +id, count: n, purchased}, "集市商品已入包");
      });
      function update() {
        const today = Math.max(0, goods.dailyLimit - (daily().bought?.[id] || 0));
        const available = Math.min(10000, remaining, today);
        count.max = String(available);
        const n = count.validity.valid ? count.valueAsNumber : 1;
        const problem = stale ? "请先刷新交易记录" : !active(sheet) ? "当前未开放" : !available ? "已售罄或达到今日限额" :
          goods.energy * n > balance() ? "体力不足" : !enough(goods.cost, n) ? "材料不足" : "";
        totals.textContent = "消耗 " + n * goods.energy + " 点体力、" + cost(goods.cost, n) +
          " · 获得 " + cost(goods.items, n);
        limit.textContent = "剩余 " + remaining + " 件 · 今日还可购买 " + today + " 件" + (problem ? " · " + problem : "");
        purchase.disabled = !!problem;
      }
      count.addEventListener("input", update);
      updates.push(update);
      update();
      return row(title, label("数量", count), purchase);
    }, "本摊位暂无商品。");
    return box;
  }

  function inventory(state) {
    const econ = catalog.economy;
    const grid = list(div("items"), entries(state.inventory), ([id, count]) =>
      div("item", small("物品 #" + id), make("strong", "", "× " + count)), "背包里暂无物品。");
    const bag = panel("背包    " + entries(state.inventory).length + " / " + econ.slots, grid);
    function offers(key, title, verb, action) {
      return list(panel(title), entries(econ[key]), ([id, definition]) => {
        const title = (key === "shop" ? "商品 " : "配方 ") + id;
        const old = state[key]?.[id];
        const shifted = new Date((now() + 14400) * 1000);
        const day = Math.floor(shifted.getTime() / 86400000);
        const period = {never: 0, daily: day, weekly: Math.floor((day + 3) / 7),
          monthly: (shifted.getUTCFullYear() - 1970) * 12 + shifted.getUTCMonth()};
        const used = old?.period === period[definition.refresh || "never"] ? old.count : 0;
        const limit = definition.limit ? Math.max(0, definition.limit - used) : 10000;
        const count = integerField(title + " 的份数", 1, 1, Math.min(10000, limit));
        const quantity = (bundle, n) => items(Object.fromEntries(entries(bundle).map(([id, units]) => [id, units * n])));
        const details = info("", "");
        const output = details.firstElementChild, cost = details.lastElementChild;
        details.prepend(small(title + (definition.limit ? " · 剩余 " + limit + " / " + definition.limit + " 份" : "")));
        const update = () => {
          const n = count.validity.valid ? count.valueAsNumber : 1;
          output.textContent = quantity(definition.items, n);
          cost.textContent = "消耗 " + quantity(definition.cost, n);
        };
        count.addEventListener("input", update);
        update();
        if (!limit) return row(details, tag("已达上限"));
        return row(details, label("份数", count), button(verb, () => {
          if (!count.reportValidity()) return;
          const n = count.valueAsNumber;
          if (n > 1 && !confirm("消耗 " + quantity(definition.cost, n) + " " + verb + " " + n + " 份，获得 " +
              quantity(definition.items, n) + " 吗？")) return;
          return change(action, {id: Number(id), count: n}, verb + "成功");
        }));
      }, "本服暂未配置" + title + "。");
    }
    const result = [bag, div("grid", offers("shop", "商店", "购买", "shop.buy"), offers("recipes", "合成", "合成", "craft"))];
    const packs = entries(state.inventory).filter(([id]) => econ.usable?.[id]);
    if (packs.length) result.push(list(panel("可使用物品"), packs, ([id, count]) => {
      const pack = econ.usable[id];
      const choices = entries(pack.choices).map(([key, value]) => [key, "选项 " + key + " · " + items(value)]);
      const pick = choices.length ? select("物品 #" + id + " 的奖励", choices) : null;
      const use = button("使用 #" + id, () => {
        const args = {id: +id, count: 1};
        if (pick) args.option = +pick.value;
        return change("item.use", args, "物品已兑换");
      });
      const desc = info("物品 #" + id + " · 剩余 " + count + " 件",
        pick ? "选择一份奖励，每次使用 1 件。" : "每件可兑换 " + items(pack.items));
      return pick ? row(desc, pick, use) : row(desc, use);
    }));
    const work = processing(state);
    if (work) result.push(work);
    const updates = [];
    const market = marketplace(state, updates);
    if (market) result.push(market);
    const album = collections(state, updates);
    if (album) result.push(album);
    if (catalog.supplies?.recipes) result.push(...supplies(state, updates));
    if (updates.length) {
      const tick = () => updates.forEach(update => update());
      tick();
      clockTimer = setInterval(tick, 1000);
    }
    return result;
  }

  function supplies(state, updates) {
    const {recipes, meals, dailyLimit} = catalog.supplies;
    const saved = state.supplies || {};
    const bag = state.inventory;
    const chefs = entries(state.world?.avatars).map(([id]) => [id, "角色 #" + id]);
    const chef = select("烹饪角色", chefs);
    if (state.world?.avatars?.[cookingAvatar]) chef.value = cookingAvatar;
    else if (state.world?.activeAvatarId) chef.value = String(state.world.activeAvatarId);
    chef.addEventListener("change", () => { cookingAvatar = chef.value; });
    const kitchen = panel("烹饪", chefs.length ? label("烹饪角色", chef) : hint("获得角色后即可烹饪。"));
    list(kitchen, entries(recipes), ([id, recipe]) => {
      const learned = saved.proficiency?.[id] || 0, mastered = learned >= recipe.mastery;
      const desc = info(recipe.name, "每份消耗 " + items(recipe.cost) + "，产出 " +
        meals[recipe.itemId].name + " × " + (mastered ? 2 : 1));
      desc.append(small(mastered ? "已掌握 · 产量翻倍" : "熟练度 " + learned + " / " + recipe.mastery));
      let prior = recipe.requiresRecipe;
      while (prior) {
        if ((saved.proficiency?.[prior] || 0) < recipes[prior].mastery) {
          desc.append(text("需先掌握「" + recipes[prior].name + "」"));
          return row(desc, tag("未解锁"));
        }
        prior = recipes[prior].requiresRecipe;
      }
      const count = input("食谱 #" + id + " 的份数", "1");
      count.type = "number";
      count.required = true;
      count.min = "1";
      count.max = String(mastered ? recipe.maxBatch : 1);
      const cook = button("烹饪 #" + id, () => {
        if (!count.reportValidity()) return;
        return change("supplies.cook", {recipeId: +id, avatarId: +chef.value, count: count.valueAsNumber}, "烹饪完成");
      });
      cook.disabled = !chefs.length;
      return mastered ? row(desc, count, cook) : row(desc, cook);
    });

    const progress = text("");
    const food = panel("随身补给", progress);
    const useButtons = [];
    function consume(name, id, args) {
      const control = button(name, () => change("supplies.use", args, "已使用补给"));
      useButtons.push([control, id]);
      control.disabled = true;
      return control;
    }
    list(food, entries(meals), ([id, meal]) => row(info(meal.name + " · 剩余 " + (bag[id] || 0) + " 份",
      "每份获得 " + items(meal.items) + " · 冷却 " + meal.cooldownSeconds + " 秒"),
      consume("食用 #" + id, id, {itemId: +id})));
    const active = saved.itemIds?.[saved.slot - 1];
    if (meals[active]) food.append(row(info("当前快捷补给", meals[active].name), consume("快捷使用", active, {})));
    const update = () => {
      const t = now(), left = (saved.nextUseAt || 0) - t;
      const used = saved.day === Math.floor((t + 14400) / 86400) ? saved.uses : 0;
      progress.textContent = "今日已用 " + used + " / " + dailyLimit + (left > 0 ? " · 冷却 " + left + " 秒" : "");
      for (const [control, id] of useButtons) control.disabled = !bag[id] || left > 0 || used >= dailyLimit;
    };
    updates.push(update);

    const available = entries(meals).filter(([id]) => bag[id]).map(([id, meal]) => [id, meal.name + " × " + bag[id]]);
    const slots = Array.from({length: 4}, (_, i) => {
      const pick = select("快捷栏 " + (i + 1), [["", "空"], ...available]);
      const id = saved.itemIds?.[i];
      if (id && meals[id] && bag[id]) pick.value = String(id);
      return pick;
    });
    const current = select("使用栏位", slots.map((_, i) => [String(i + 1), "栏位 " + (i + 1)]));
    current.value = String(saved.slot || 1);
    const save = button("保存快捷栏", () => {
      const ids = slots.map(pick => +pick.value);
      while (ids.length && !ids.at(-1)) ids.pop();
      if (!ids.length || ids.includes(0) || new Set(ids).size !== ids.length) return message(failures.INVALID_SUPPLY_SLOTS, true);
      if (!ids[+current.value - 1]) return message("请选择有补给的栏位。", true);
      return change("supplies.slots", {itemIds: ids, slot: +current.value}, "快捷栏已保存");
    });
    const clear = button("清空快捷栏", () => change("supplies.slots", {itemIds: []}, "快捷栏已清空"), "quiet");
    clear.disabled = !saved.itemIds?.length;
    const settings = panel("快捷栏", div("stack", text("从第一栏开始，依次选择背包中的不同补给。"),
      div("grid", ...slots.map((slot, i) => label("快捷栏 " + (i + 1), slot))),
      label("使用栏位", current), div("tools", save, clear)));
    return [div("grid", kitchen, food), settings];
  }

  function processing(state) {
    const recipes = catalog.production?.compounds || {};
    const jobs = state.compounds || {};
    const ids = [...new Set([...Object.keys(jobs), ...Object.keys(recipes)])];
    if (!ids.length) return null;
    const updates = [];
    const work = panel("离线加工");
    if (entries(jobs).length) {
      work.append(row(info("已下单的配方将按原条件结算", "同一种配方按顺序加工，完成一份即可领取。"),
        button("领取全部成品", () => change("compound.claim", {all: true}, "成品已放入背包"))));
    }
    list(work, ids, id => {
      const job = jobs[id], recipe = recipes[id];
      const controls = [];
      const desc = info("配方 #" + id, recipe ?
        "每份消耗 " + items(recipe.cost) + "，产出 " + items(recipe.items) + " · " + recipe.seconds + " 秒" :
        "配方已停用，仍可领取旧订单。");
      if (recipe && state.profile.level < (recipe.minLevel || 1)) {
        controls.push(tag("玩家等级 " + recipe.minLevel + " 开放"));
      } else if (recipe && (job?.count || 0) < recipe.maxCount) {
        const remaining = recipe.maxCount - (job?.count || 0);
        const count = input("加工 #" + id + " 的数量", "1");
        count.type = "number";
        count.min = "1";
        count.max = String(remaining);
        count.required = true;
        controls.push(count, button((job ? "追加 #" : "加工 #") + id, () => {
          if (!count.reportValidity()) return;
          return change("compound.start", {id: +id, count: count.valueAsNumber}, "已加入加工队列");
        }));
      }
      if (job) {
        const progress = small("");
        const claim = button("领取成品 #" + id, () => change("compound.claim", {id: +id}, "成品已放入背包"));
        const update = () => {
          const elapsed = Math.max(0, now() - job.startedAt);
          const ready = Math.min(job.count, Math.floor(elapsed / job.seconds));
          const next = ready < job.count ? " · 下一份还需 " + (job.seconds - elapsed % job.seconds) + " 秒" : "";
          progress.textContent = "已完成 " + ready + " / " + job.count + " · 每份 " + items(job.items) + next;
          claim.disabled = !ready;
        };
        updates.push(update);
        update();
        desc.append(progress);
        controls.push(claim);
      }
      return row(desc, ...controls);
    });
    if (updates.length) queueTimer = setInterval(() => updates.forEach(update => update()), 1000);
    return work;
  }

  function objectiveCard(state, id, record) {
    const definition = catalog.world?.quests?.[id];
    const stage = record.stages[record.stage - 1];
    const title = definition?.title || "任务 #" + id;
    const pane = panel(title + " · 第 " + record.stage + " / " + record.stages.length + " 阶段");
    pane.id = "objective-" + id;
    pane.tabIndex = -1;
    if (stage) {
      pane.append(make("h3", "", stage.title), text("按目标完成操作后，可分次提交已记录的进度。完成本阶段所有目标后自动推进。"));
      for (const [key, goal] of entries(stage.goals)) {
        const progress = record.progress?.[key] || {};
        const submitted = progress.submitted || 0;
        const pending = Math.max(0, Math.min(goal.target - submitted, progress.pending || 0));
        const detail = info("#" + key + " · " + goal.text,
          "已提交 " + submitted + " / " + goal.target + " · 可提交 " + pending);
        const meter = make("progress");
        meter.max = goal.target;
        meter.value = submitted;
        meter.setAttribute("aria-label", "目标 #" + key + " 已提交进度");
        detail.append(meter);
        const controls = [];
        if (pending) {
          const batch = Math.min(10000, pending);
          const count = integerField("目标 #" + key + " 提交数量", batch, 1, batch);
          controls.push(label("数量", count), button("提交目标 #" + key, () => {
            if (!count.reportValidity()) return;
            return explore("objective.submit", {watcherId: +key, count: count.valueAsNumber,
              stage: record.stage, type: goal.type}, "目标进度已提交", pane.id);
          }, "primary"));
        }
        if (submitted >= goal.target) controls.push(tag("已完成"));
        else if (submitted + pending < goal.target) controls.push(storyGuide(goal, state));
        pane.append(row(detail, ...controls));
      }
    } else pane.append(hint("当前阶段信息缺失，请刷新后查看。"));
    pane.append(button("放弃任务 #" + id, () => {
      if (confirm("确定放弃「" + title + "」吗？可重新接取，但进度会清空，也不会退回已消耗的物品。"))
        return change("objective.cancel", {questId: +id}, "任务已放弃，可重新接取");
    }, "danger"));
    return pane;
  }

  function journalOption(state, kind) {
    const match = entries(catalog.journal?.options).find(([, spec]) => spec.kind === kind);
    return match ? (state.journal?.options?.[match[0]] ?? match[1].default) : kind === "trialHints";
  }

  function journalGates(state, entry, skipTrial = false) {
    const blocked = [];
    const tutorial = catalog.onboarding?.tutorials?.[entry.tutorialId];
    if (!entries(state.world?.avatars).length) blocked.push("先获取角色");
    if (state.onboarding?.tutorials?.[entry.tutorialId] == null) blocked.push("阅读入门指南「" +
      (tutorial?.title || "#" + entry.tutorialId) + "」");
    if (entry.requiresEntry) {
      const previous = catalog.journal.entries[entry.requiresEntry];
      if (state.journal?.read?.[entry.requiresEntry] == null || !previous)
        blocked.push("阅读图鉴 #" + entry.requiresEntry);
      else blocked.push(...journalGates(state, previous));
    }
    const scene = catalog.scenes?.[entry.sceneId];
    if (entry.sceneId && !(state.scene?.visited?.[entry.sceneId] || state.scene?.sceneId === entry.sceneId))
      blocked.push("到访" + (scene?.name || "场景 #" + entry.sceneId));
    if (entry.entityId && state.scene?.entities?.[entry.entityId]?.usedAt == null)
      blocked.push("与" + (scene?.entities?.[entry.entityId]?.name || "地标 #" + entry.entityId) + "互动");
    if (entry.flagId && state.scene?.flags?.[entry.flagId] !== true) blocked.push("激活场景标记 #" + entry.flagId);
    if (entry.questId && state.world?.quests?.[entry.questId]?.completedAt == null) blocked.push("完成任务 #" + entry.questId);
    if (entry.avatarId && !state.world?.avatars?.[entry.avatarId]) blocked.push("获取角色 #" + entry.avatarId);
    if (entry.storyId && state.stories?.[entry.storyId]?.completedAt == null)
      blocked.push("完成「" + (catalog.stories?.[entry.storyId]?.title || "故事 #" + entry.storyId) + "」");
    if (entry.encounterId && !state.combat?.records?.[entry.encounterId]?.wins)
      blocked.push("战胜" + (catalog.combat?.encounters?.[entry.encounterId]?.name || "关卡 #" + entry.encounterId));
    if (!skipTrial && entry.trialId && !state.trials?.records?.[entry.trialId]?.wins)
      blocked.push("通过" + (catalog.trials?.[entry.trialId]?.name || "试炼 #" + entry.trialId));
    return blocked;
  }

  function journalPanel(state) {
    const cfg = catalog.journal, data = state.journal || {};
    const read = id => data.read?.[id] != null;
    const all = entries(cfg?.entries);
    if (!all.length) return null;
    const actions = div("tools");
    const pane = panel("探索图鉴 · 已读 " + all.filter(([id]) => read(id)).length + " / " + all.length, actions);
    pane.id = "journal";
    pane.tabIndex = -1;
    const act = (action, args, note) => explore("journal." + action, args, note, pane.id);
    const roster = entries(state.world?.avatars).length > 0;
    for (const [key, option] of entries(cfg.options)) {
      const enabled = data.options?.[key] ?? option.default;
      const toggle = button(option.kind === "trialHints" ? "试炼提示" : "隐藏已读", () =>
        act("set", {key: +key, value: enabled ? 0 : 1}, "图鉴偏好已保存"), enabled ? "primary" : "quiet");
      toggle.setAttribute("aria-pressed", String(enabled));
      toggle.disabled = !roster;
      actions.append(toggle);
    }
    if (roster) actions.append(button("前往入门指南", async () => {
      await open("overview");
      if ($("guide")) {
        $("guide").open = true;
        $("guide").querySelector("summary").focus();
      }
    }, "quiet"));
    const hide = journalOption(state, "hideRead");
    list(pane, all.filter(([id]) => !hide || !read(id)), ([id, entry]) => {
      const done = read(id);
      const gates = journalGates(state, entry);
      const detail = info("#" + id + " · " + entry.title, gates.length ? "解锁条件　" + gates.join("、") : entry.text);
      const mark = button("阅读图鉴 #" + id, () =>
        act("read", {typeId: entry.typeId, codexId: +id}, "已记入探索图鉴"));
      const card = row(detail, gates.length ? tag("待解锁") : done ? tag("已读") : mark);
      card.id = "journal-" + id;
      return card;
    }, "图鉴已全部读完，关闭隐藏已读可再次查看。");
    const available = [];
    for (const [id, reward] of entries(cfg.rewards)) {
      const claimed = data.claims?.[id] != null;
      const ready = read(reward.entryId) && !journalGates(state, cfg.entries[reward.entryId]).length;
      if (!claimed && ready) available.push(+id);
      pane.append(row(info("教程 #" + id + " · " + items(reward.items), "阅读图鉴 #" + reward.entryId + " 和对应教程"),
        claimed ? tag("已领取") : !ready ? tag("待解锁") : button("领取教程奖励 #" + id, () =>
          act("claim", {tutorialIds: [+id]}, "教程奖励已领取"))));
    }
    if (available.length > 1) pane.append(button(available.length > 32 ? "领取前 32 份教程奖励" : "领取全部教程奖励", () =>
      act("claim", {tutorialIds: available.slice(0, 32)}, "教程奖励已领取"), "primary"));
    return pane;
  }

  function goals(state) {
    function group(key, type, title) {
      const quests = key === "quests";
      return list(panel(title), entries(catalog.world[key]), ([id, def]) => {
        const progress = state.world?.[key]?.[id];
        const current = progress?.progress || 0;
        const target = progress?.target || def.target;
        const name = (quests ? "任务 #" : "成就 #") + id + (def.title ? " · " + def.title : "");
        const desc = info(name + " · " + current + " / " + target, items(progress?.pendingRewards || def.rewards) || "无物品奖励");
        if (def.text) desc.lastElementChild.before(text(def.text));
        const missing = (def.requires || []).filter(k => state.world?.[key]?.[k]?.completedAt == null)
          .map(k => (quests ? "任务 #" : "成就 #") + k);
        for (const k of def.requiresQuests || []) {
          if (state.world?.quests?.[k]?.completedAt == null) missing.push("任务 #" + k);
        }
        if (!progress?.completedAt && missing.length) desc.append(small("请先完成" + missing.join("、")));
        const meter = make("progress");
        meter.max = target;
        meter.value = current;
        meter.setAttribute("aria-label", "当前进度");
        desc.append(meter);
        const args = {[type + "Id"]: Number(id)};
        let control;
        if (progress?.claimedAt) control = tag("已领取");
        else if (progress?.completedAt) control = button("领取奖励", () => change(type + ".claim", args, "奖励已领取"));
        else if (quests && state.objectives?.[id]) control = button("查看阶段 #" + id, () => adventureFocus("objective-" + id));
        else if (missing.length) control = tag("未解锁");
        else if (!progress && quests) control = button("接取", () => change("quest.accept", args, "已接取任务"));
        else control = tag("进行中");
        const card = row(desc, control);
        card.id = type + "-card-" + id;
        return card;
      }, "暂无" + title + "。");
    }
    const result = [div("grid", group("quests", "quest", "任务列表"), group("achievements", "achievement", "成就"))];
    for (const [id, record] of entries(state.objectives)) result.push(objectiveCard(state, id, record));
    const groups = groupRewards(state);
    if (groups) result.push(groups);
    const journal = journalPanel(state);
    if (journal) result.push(journal);
    const board = investigation(state);
    const monsters = entries(catalog.investigation?.monsters);
    if (board) result.push(board);
    if (monsters.length) result.push(list(panel("敌人图鉴"), monsters, ([id, enemy]) => {
      const record = state.investigation?.codex?.[id];
      const count = record?.name === enemy.name && record?.encounterId === enemy.encounterId ? record.defeats : 0;
      const scene = catalog.scenes[enemy.sceneId];
      const level = catalog.combat.encounters[enemy.encounterId];
      const desc = info("#" + id + " · " + enemy.name, level.name + " · 第 " + enemy.wave + " 波 · 击败 " + count + " 次");
      desc.append(small(scene.name + " · " + scene.entities[enemy.entityId].name + "　" + enemy.position.join(" / ")));
      return row(desc, button("地图定位 #" + id, () => navigateAdventure({
        mode: "map", scene: String(enemy.sceneId), point: "e" + enemy.entityId
      }), "quiet"), button("挑战图鉴 #" + id, () => navigateAdventure({mode: "battle", encounter: String(enemy.encounterId)})));
    }));
    return result;
  }

  function investigation(state) {
    const definitions = catalog.investigation?.chapters || {};
    const records = state.investigation?.chapters || {};
    const ids = [...new Set([...Object.keys(definitions), ...Object.keys(records)])];
    if (!ids.length) return null;
    const config = id => records[id]?.definition || definitions[id];
    const picker = adventurePicker("chapter", "调查章节", ids.map(id => [id, config(id).title]));
    const id = picker.value, def = config(id), chapter = records[id];
    const daily = def.reset === "daily";
    const expired = daily && chapter && chapter.period !== Math.floor((now() + 14400) / 86400);
    const controls = div("tools", picker, tag(daily ? "每日 04:00 更新 · 东八区" : "长期调查"));
    if (entries(definitions).length) controls.append(button("更新调查册",
      () => change("investigation.refresh", {}, "调查册已更新"), "quiet"));
    const board = panel("调查手册", controls);
    if (expired) {
      board.append(hint(definitions[id] ? "本期委托已过期，请更新调查册查看今日目标。" : "本期委托已结束。"));
      return board;
    }
    const completed = chapter?.progress || 0, target = chapter?.target || entries(def.goals).length;
    const summary = info("已完成 " + completed + " / " + target, "章节奖励　" + items(def.rewards));
    const meter = make("progress");
    meter.max = target;
    meter.value = completed;
    meter.setAttribute("aria-label", "调查进度");
    summary.append(meter);
    board.append(row(summary, chapter?.claimedAt ? tag("章节奖励已领取") : chapter?.completedAt ?
      button("领取章节奖励", () => change("investigation.claim", {investigationId: +id}, "章节奖励已领取"), "primary") :
      small("完成全部调查目标后可领取")));
    for (const [key, goal] of entries(def.goals)) {
      const progress = chapter?.goals[key];
      const desc = info("#" + key + " · " + goal.title, (progress?.progress || 0) + " / " + goal.target + "　" + items(goal.rewards));
      const unmet = (goal.requires || []).filter(k => !chapter?.goals[k]?.completedAt);
      let control;
      if (progress?.claimedAt) control = tag("已领取");
      else if (progress?.completedAt) control = button("领取调查 #" + key,
        () => change("investigation.target", {goalId: +key}, "调查奖励已领取"));
      else if (unmet.length) control = small("先完成 #" + unmet.join("、#"));
      else {
        const branch = goal.branch;
        const source = branch ? branch.choices[state.stories?.[branch.storyId]?.choices?.[branch.stageId]] : goal;
        if (!source || source.signal === "story.claim") {
          control = button("查看故事", () => {
            journey.story = String(source?.id || branch.storyId);
            return open("adventure");
          });
        } else control = storyGuide(source, state, "完成目标后自动记录进度");
      }
      board.append(row(desc, control));
    }
    return board;
  }

  function adventureFocus(id) {
    const node = $(id);
    if (!node) return;
    node.focus({preventScroll: true});
    node.scrollIntoView({block: "nearest"});
  }

  function navigateAdventure(patch, focus = "journey-view") {
    Object.assign(journey, patch);
    if (page !== "adventure" && patch.mode) return open("adventure");
    render();
    adventureFocus(focus);
  }

  function adventurePicker(key, name, choices, onPick) {
    const picker = select(name, choices);
    picker.id = "pick-" + key;
    if (choices.some(([id]) => String(id) === journey[key])) picker.value = journey[key];
    journey[key] = picker.value;
    picker.addEventListener("change", () => {
      if (busy) {
        picker.value = journey[key];
        return;
      }
      journey[key] = picker.value;
      if (onPick) onPick();
      navigateAdventure({}, picker.id);
    });
    return picker;
  }

  async function explore(action, args, feedback, focus = "journey-view") {
    await change(action, args, feedback);
    adventureFocus(focus);
  }

  function storyGuide(stage, state, fallback = "完成目标后，故事将自动推进。") {
    const id = String(stage.id);
    const scenes = catalog.scenes || {};
    if (stage.signal === "story.claim") return button("查看故事", () => navigateAdventure({mode: "map", story: id}));
    if (stage.signal === "exchange.buy") {
      const goods = catalog.exchange?.goods?.[id];
      if (!goods) return small("当前商品暂不可用，请刷新。");
      return button("前往集市购买" + goods.name, async () => {
        journey.marketSheet = goods.shopType + "/" + goods.sheetId;
        await open("inventory");
        const market = $("exchange");
        if (market) {
          market.open = true;
          market.querySelector("summary").focus();
        }
      });
    }
    if (stage.signal === "beacons.pass" && catalog.beacons?.courses?.[id])
      return button("前往航标训练", () => navigateAdventure({mode: "beacons", beaconCourse: id}));
    if (stage.signal === "transit.arrive") {
      const routes = catalog.transit;
      const match = entries(routes?.tracks).find(([, track]) => track.stations.includes(+id));
      const layer = match && routes.layers[match[1].layerId];
      if (!layer) return small("当前站点暂不可用，请刷新。");
      const scene = String(layer.sceneId), layout = scenes[scene];
      const patch = {mode: "map", scene, showTransit: true};
      if (state.scene?.sceneId === layer.sceneId)
        return button("查看" + routes.stations[id].name + "线路", () => navigateAdventure(patch, "transit"));
      if (layout && !layout.gateOnly && unlocked(state, layout))
        return button("进入" + layout.name, () => enterScene(patch));
      return button("查看线路所在场景", () => navigateAdventure(patch));
    }
    if (stage.signal === "fireworks.launch") {
      const spec = catalog.fireworks?.schemes?.[id];
      if (!spec) return small("此信号方案暂不可用，请刷新。");
      const scene = String(spec.sceneId), patch = {mode: "map", scene, showSignal: true, signal: id};
      if (state.scene?.sceneId === spec.sceneId)
        return button("查看" + spec.name, () => navigateAdventure(patch, "signals"));
      const layout = scenes[scene];
      if (layout && !layout.gateOnly && unlocked(state, layout))
        return button("进入" + layout.name, () => enterScene(patch));
      return button("查看发射台所在场景", () => navigateAdventure(patch));
    }
    if (stage.signal === "sculpture.build") {
      const spec = catalog.sculpture?.models?.[id];
      if (!spec) return small("此冰灯造型暂不可用，请刷新。");
      const scene = String(spec.sceneId), patch = {mode: "map", scene, showIce: true, sculpture: id};
      if (state.scene?.sceneId === spec.sceneId)
        return button("查看" + spec.name, () => navigateAdventure(patch, "sculpture"));
      const layout = scenes[scene];
      if (layout && !layout.gateOnly && unlocked(state, layout))
        return button("进入" + layout.name, () => enterScene(patch));
      return button("查看冰灯所在场景", () => navigateAdventure(patch));
    }
    if (stage.signal === "device.activate" || stage.signal === "bargain.complete") {
      const trade = stage.signal === "bargain.complete";
      const spec = trade ? catalog.bargains?.[id] : catalog.devices?.[id];
      if (!spec) return small("此目标暂不可用，请刷新后查看。");
      const scene = String(spec.sceneId);
      const patch = {mode: "map", scene, [trade ? "showBargain" : "showDevice"]: id};
      if (state.scene?.sceneId === spec.sceneId)
        return button("查看" + spec.name, () => navigateAdventure(patch, (trade ? "bargain-" : "device-") + id));
      const layout = scenes[scene];
      if (layout && !layout.gateOnly && unlocked(state, layout))
        return button("进入" + layout.name, () => enterScene(patch));
      return button("查看目标所在场景", () => navigateAdventure(patch));
    }
    if (["field.clear", "field.react", "field.chain"].includes(stage.signal))
      return button("前往实时遭遇", () => navigateAdventure({mode: "field", field: id}));
    if (stage.signal === "waypoint.teleport") {
      const scene = entries(catalog.world?.scenes).find(([, def]) => def.points?.[id])?.[0];
      if (scene) return button("查看传送点", () => navigateAdventure({mode: "map", scene, waypoint: id, routing: true}));
    }
    if (stage.signal === "tower.clear") {
      return button("前往试炼塔", () => navigateAdventure({mode: "tower", floor: id}));
    }
    if (stage.signal === "combat.win") {
      const name = catalog.combat?.encounters?.[id]?.name;
      if (state.combat?.active) return button("继续战斗", () => navigateAdventure({mode: "battle"}));
      if (name) return button("前往" + name, () => navigateAdventure({mode: "battle", encounter: id}));
    }
    if (stage.signal.startsWith("scene.")) {
      const scene = stage.signal === "scene.enter" ? id : stage.signal === "scene.interact" ?
        Object.keys(scenes).find(k => scenes[k].entities[id]) : undefined;
      if (scene && scenes[scene]) {
        const layout = scenes[scene];
        const target = layout.entities[id];
        const patch = {mode: "map", scene, point: target ? "e" + id : ""};
        if (state.scene?.sceneId === +scene && target) {
          return button("定位" + target.name, () => navigateAdventure(patch));
        }
        if (state.scene?.sceneId !== +scene && !layout.gateOnly && unlocked(state, layout)) {
          return button("进入" + layout.name, () => enterScene(patch));
        }
      }
      return button("查看地图", () => navigateAdventure({mode: "map"}));
    }
    const dest = {"daily.claim": "overview", "achievement.claim": "goals", "quest.claim": "goals",
      "shop.buy": "inventory", "item.use": "inventory", craft: "inventory", "dungeon.clear": "dungeons", "dungeon.coop": "dungeons", "raid.perfect": "dungeons"}[stage.signal];
    return names[dest] ? button("前往" + names[dest], () => {
      if (dest === "dungeons") journey.dungeon = id;
      return open(dest);
    }) : small(fallback);
  }

  function delivery(book, stage, state, submit) {
    const enough = entries(stage.cost).every(([id, count]) => (state.inventory[id] || 0) >= count);
    const ready = !stage.regionId || state.scene?.regions?.[stage.regionId]?.inside;
    const stock = entries(stage.cost).map(([id, count]) =>
      "#" + id + "　" + (state.inventory[id] || 0) + " / " + count).join("　·　");
    book.append(small("持有 / 需要　" + stock));
    const controls = div("tools");
    if (stage.regionId) {
      const target = entries(catalog.scenes).find(([, scene]) =>
        scene.zones?.some(zone => zone.regionId === stage.regionId));
      if (ready) controls.append(small("已到达交付地点"));
      else if (target) {
        const [scene, layout] = target;
        const zone = layout.zones.find(z => z.regionId === stage.regionId);
        const entity = entries(layout.entities).find(([, e]) => !distance(e.position, zone.position));
        const index = layout.zones.findIndex(z => !distance(z.position, zone.position));
        const point = entity ? "e" + entity[0] : "z" + index;
        controls.append(button("定位交付地点", () => navigateAdventure({mode: "map", scene, point})),
          small(layout.name + " · 区域 #" + stage.regionId + "　" + zone.position.join(" / ")));
      } else controls.append(small("暂时找不到交付区域，请刷新后查看。"));
    }
    if (!enough) controls.append(button("补充物品", () => open("inventory")));
    const deliver = button("交付物品", () => {
      if (confirm("确定交付 " + items(stage.cost) + " 吗？将从背包扣除这些物品。")) return submit();
    });
    deliver.disabled = !ready || !enough;
    controls.append(deliver);
    book.append(controls);
  }

  function storyBook(state) {
    const scripts = catalog.stories || {};
    const records = state.stories || {};
    const ids = [...new Set([...Object.keys(records), ...Object.keys(scripts)])];
    if (!ids.length) return null;
    const title = id => records[id]?.title || records[id]?.script?.title || scripts[id]?.title || "故事 #" + id;
    if (!journey.story) journey.story = ids.find(id => records[id] && !records[id].claimedAt);
    const picker = adventurePicker("story", "选择故事", ids.map(id => [id, title(id)]));
    const id = picker.value, record = records[id], storyId = +id;
    const book = make("section", "panel story", icon("adventure-coast"));
    book.id = "story-book";
    book.tabIndex = -1;
    const stage = record?.script?.stages[record.stageId];
    const status = !record ? "未开始" : record.completedAt ? "已完成" :
      stage.type === "dialogue" ? stage.speaker : stage.type === "delivery" ? "物品交付" :
      stage.type === "interlude" ? "幕间故事" :
      "目标 " + record.progress + " / " + stage.target;
    book.append(div("tools", make("h2", "", "故事手册"), tag(status)), picker);
    const act = (action, args, feedback) => explore(action, {storyId, ...args}, feedback, book.id);
    if (!record) {
      const script = scripts[id];
      const unmet = (script.requires || []).filter(k => !records[k]?.completedAt);
      book.append(text(script.stages[script.start].text));
      book.append(unmet.length ? small("先完成「" + unmet.map(title).join("」「") + "」") :
        button("开始故事", () => act("story.start", {}, "故事已开始")));
    } else if (record.completedAt) {
      book.append(text(record.ending));
      if (record.pendingRewards) {
        book.append(div("tools", button("领取故事奖励", () => act("story.claim", {}, "故事奖励已领取")),
          small(items(record.pendingRewards))));
      } else {
        const next = ids.find(k => !records[k] && scripts[k]?.requires?.includes(storyId));
        book.append(div("tools", small("已领取奖励"), ...(next ?
          [button("下一章 · " + title(next), () => navigateAdventure({story: next}, book.id))] : [])));
      }
    } else {
      book.append(text(stage.text));
      if (stage.type === "dialogue") {
        book.append(div("tools", ...entries(stage.choices).map(([key, option]) => button(option.text, () =>
          act("story.choose", {stageId: record.stageId, choiceId: +key}, "选择已保存")))));
      } else if (stage.type === "delivery") {
        delivery(book, stage, state, () => act("story.deliver", {stageId: record.stageId, items: stage.cost}, "物品已交付"));
      } else if (stage.type === "interlude") {
        for (const line of stage.lines) book.append(make("p", "", make("strong", "", line.speaker + "　"), line.text));
        const next = button("继续故事", () => act("story.continue", {stageId: record.stageId}, "已推进故事"));
        const readyAt = (record.stageStartedAt ?? record.startedAt) + (stage.minSeconds || 0);
        const update = () => {
          const left = readyAt - now();
          next.disabled = left > 0;
          next.textContent = left > 0 ? "继续故事 · " + left + " 秒" : "继续故事";
          if (!next.disabled) clearInterval(interludeTimer);
        };
        update();
        if (next.disabled) interludeTimer = setInterval(update, 1000);
        book.append(next);
      } else {
        const tools = div("tools", storyGuide(stage, state));
        if (stage.type === "objective" && stage.retroactive)
          tools.append(button("核对已完成记录", () =>
            act("story.review", {stageId: record.stageId}, "已按历史记录更新目标")));
        book.append(tools);
      }
    }
    return book;
  }

  function trials(state) {
    const definitions = catalog.trials || {}, saved = state.trials || {};
    const trial = saved.active;
    const pane = div("stack");
    const skillName = name => skills[name]?.[0] || name;
    const outcome = {win: "试炼成功", objective: "未完成技能目标", defeat: "试炼失败", retreat: "已退出试炼", timeout: "试炼超时"};
    if (trial) {
      const progress = info(trial.avatarName + " · 试用角色 #" + trial.avatarId,
        trial.requiredSkill ? "至少使用一次" + skillName(trial.requiredSkill) + " · 已使用 " +
          (trial.usedSkills?.[trial.requiredSkill] || 0) + " 次" : "在限时内战胜全部敌人。");
      const timer = tag("");
      const summary = panel(trial.name, row(progress, timer));
      const fight = fightPanel(trial.fight, "角色试炼", "trials");
      const expire = button("结算超时", () => explore("trials.exit", {}, "本次试炼已结束"));
      summary.append(expire);
      const tick = () => {
        const left = trial.expiresAt - now();
        timer.textContent = left > 0 ? "剩余 " + left + " 秒" : "已超时";
        expire.hidden = left > 0;
        fight.hidden = left <= 0;
      };
      tick();
      queueTimer = setInterval(tick, 1000);
      pane.append(summary, fight);
      return pane;
    }
    if (saved.last) {
      const last = saved.last;
      const report = div("battle-result", make("h3", "", (outcome[last.result] || "本次试炼已结束") +
        " · " + (definitions[last.trialId]?.name || "#" + last.trialId)), text("共 " + last.turn + " 回合"));
      if (last.log?.length) report.append(battleLog(last));
      pane.append(report);
    }
    for (const [id, record] of entries(saved.records)) {
      if (record.pending) pane.append(row(info("试炼 #" + id + " · 待领取", items(record.pending.rewards)),
        button("领取试炼奖励 #" + id, () => explore("trials.claim", {trialId: +id}, "试炼奖励已入包"))));
    }
    if (!entries(definitions).length) return pane;
    const nowAt = now(), day = Math.floor((nowAt + 14400) / 86400);
    const pick = adventurePicker("trial", "选择角色试炼", entries(definitions).map(([id, entry]) => [id, entry.name]));
    const entry = definitions[pick.value], record = saved.records?.[pick.value];
    const count = record?.period === day ? record.attempts : 0;
    const infoBox = panel("角色试炼", div("stack", label("选择角色试炼", pick),
      info(entry.avatarName + " · 试用等级 " + entry.level, "可用技能 " + entry.skills.map(skillName).join("、")),
      text("在 " + entry.seconds + " 秒、" + entry.turnLimit + " 回合内获胜" +
        (entry.requiredSkill ? "，至少使用一次" + skillName(entry.requiredSkill) : "") + "。"),
      text("今日已挑战 " + count + " / " + entry.dailyLimit + " 次 · 每日奖励 " + items(entry.rewards)),
      small("本次使用试炼提供的角色。退出也会消耗入场次数。")));
    if (record?.bestTurns) infoBox.append(small("最佳成绩 " + record.bestTurns + " 回合"));
    if (record?.rewardPeriod === day && !record.pending) infoBox.append(tag("今日奖励已领取"));
    if (entry.startAt > nowAt || entry.endAt <= nowAt) infoBox.append(tag("当前未开放"));
    else if (state.profile.level < (catalog.combat?.encounters?.[entry.encounterId]?.minLevel || 1)) {
      infoBox.append(tag("玩家等级 " + catalog.combat.encounters[entry.encounterId].minLevel + " 开放"));
    }
    else if (record?.pending) infoBox.append(tag("请先领取试炼奖励"));
    else if (count >= entry.dailyLimit) infoBox.append(tag("今日已达上限"));
    else if (entry.requiresTrial && !saved.records?.[entry.requiresTrial]?.wins) {
      const previous = String(entry.requiresTrial);
      infoBox.append(button("先完成「" + (definitions[previous]?.name || "#" + previous) + "」", () =>
        navigateAdventure({trial: previous})));
    } else if (state.combat?.active || state.challenge?.active || state.tower?.active || state.field?.active) {
      infoBox.append(hint("请先结束当前战斗。"));
    } else {
      const clue = !seated(state) && !state.hazards?.active && !record?.wins && !(record?.period > day) &&
        journalOption(state, "trialHints") &&
        entries(catalog.journal?.entries).some(([id, spec]) => spec.trialId === +pick.value &&
          state.journal?.read?.[id] == null && !journalGates(state, spec, true).length);
      if (clue) infoBox.append(tag("图鉴线索 · " + entry.name));
      infoBox.append(button("进入角色试炼", () => {
        journey.actor = journey.target = 0;
        return explore("trials.enter", {trialId: +pick.value}, "角色试炼已开始");
      }, "primary"));
    }
    pane.append(infoBox);
    return pane;
  }

  const bearings = {north: "北", west: "西", south: "南", east: "东"};

  function signalTraining(run) {
    const {runId, points, sequence} = run;
    const box = make("section", "panel stack", info(run.name + (run.practice ? " · 练习" : " · 计分"),
      "命中 " + run.hits + " / " + run.passHits + " · 得分 " + run.score + " · 最长连中 " + run.bestStreak));
    const prompt = make("h2"), time = tag("");
    prompt.setAttribute("aria-live", "polite");
    const pad = div("field-moves");
    pad.id = "beacon-pad";
    pad.tabIndex = -1;
    pad.setAttribute("role", "group");
    pad.setAttribute("aria-label", "按方向键或点击方向提交");
    const finish = button("结算训练", () => explore("beacons.settle", {runId}, "训练已结算"), "primary");
    const cancel = button("放弃训练", () => {
      if (confirm("放弃后本次不记分，已用次数不退还。确定放弃吗？"))
        return explore("beacons.cancel", {runId}, "已结束训练");
    }, "danger");
    let index = 0, open = false, second;
    function tick() {
      const t = now();
      if (t === second) return;
      second = t;
      const elapsed = t - run.startedAt;
      index = run.index;
      while (index <= points.length && elapsed >= points[index - 1].offset + run.window) index++;
      const next = points[index - 1];
      open = !!next && elapsed >= next.offset;
      const title = !next ? "训练已结束，请结算" : "第 " + index + " / " + points.length + " 次 · " +
        (open ? "请按「" + bearings[next.direction] + "」" : "等待信号");
      if (prompt.textContent !== title) prompt.textContent = title;
      time.textContent = !next ? "结束" : open ? "还剩 " + (next.offset + run.window - elapsed) + " 秒" :
        (next.offset - elapsed) + " 秒后开始";
      finish.hidden = !!next;
      for (const button of pad.children) button.disabled = !open;
    }
    const tap = async direction => {
      const shown = index;
      tick();
      if (open && shown === index) {
        await change("beacons.tap", {runId, index, sequence, direction}, "已记录本次方向");
        adventureFocus("beacon-pad");
      }
    };
    for (const [direction, name] of entries(bearings)) {
      const key = button("向" + name, () => tap(direction));
      key.id = "beacon-" + direction;
      pad.append(key);
    }
    box.addEventListener("keydown", event => {
      if (event.altKey || event.metaKey || event.ctrlKey || event.repeat) return;
      const direction = {ArrowUp: "north", ArrowDown: "south", ArrowLeft: "west", ArrowRight: "east"}[event.key];
      if (!direction) return;
      event.preventDefault();
      perform(() => tap(direction));
    });
    box.append(div("split", prompt, time), pad, small("点击方向或使用方向键。每次只能提交一次。切换页面或退出登录不会暂停计时。"));
    const previous = run.log?.[run.log.length - 1];
    if (previous) box.append(small("上一次　" + (previous.status === "hit" ? "命中 +" + previous.gain : "方向错误")));
    box.append(div("tools", finish, cancel));
    tick();
    queueTimer = setInterval(tick, 125);
    return box;
  }

  function beaconEditor(old) {
    const box = make("details", "route-planner", make("summary", "", "编排私人课目"));
    box.id = "beacon-editor";
    box.open = !!$(box.id)?.open;
    const pick = adventurePicker("beaconSlot", "私人课目位置", [1, 2, 3, 4].map(i =>
      [String(i), "位置 " + i + " · " + (old.private?.[i]?.name || "未使用")]));
    const slot = +pick.value, version = old.versions?.[slot] || 0, prior = old.private?.[slot];
    const name = profileField("私人课目名称", prior?.name || "", 48, true);
    const span = integerField("反应时限", prior?.window ?? 3, 2, 5);
    const pass = integerField("通过命中数", prior?.passHits ?? 2, 1, 12);
    const fields = div("");
    const rows = [];
    const add = button("增加信号", () => {
      const at = rows[rows.length - 1].offset.valueAsNumber;
      makePoint({offset: (at || 0) + (span.valueAsNumber || 3) + 1, direction: "north"});
    }, "quiet");
    const remove = button("删除末尾信号", () => {
      if (rows.length <= 3) return;
      rows.pop().node.remove();
      update();
    }, "quiet");
    const feedback = small("");
    const save = button("保存私人课目", () => {
      if (!name.reportValidity() || !span.reportValidity() || !pass.reportValidity()) return;
      for (const entry of rows) if (!entry.offset.reportValidity()) return;
      if (prior && !confirm("覆盖课目将清除该课目的最佳成绩。确定保存吗？")) return;
      const points = rows.map(({offset, direction}) => ({offset: offset.valueAsNumber, direction: direction.value}));
      return explore("beacons.save", {slot, version, name: name.value, window: span.valueAsNumber,
        passHits: pass.valueAsNumber, points}, "私人课目已保存", box.id);
    });
    function update() {
      add.disabled = rows.length >= 12;
      remove.disabled = rows.length <= 3;
      pass.max = String(rows.length);
      const times = rows.map(({offset}) => offset.valueAsNumber);
      const gaps = times.slice(1).map((t, i) => t - times[i]);
      const width = span.valueAsNumber;
      const why = times.some(t => !Number.isInteger(t) || t < 1) ? "开始时间应为正整数。" :
        gaps.some(d => d <= width) ? "每个信号结束后应至少留出 1 秒间隔。" :
          new Set(gaps).size < 2 ? "至少需要两种不同的时间间隔。" :
            times[times.length - 1] + width > 120 ? "最后一个信号须在 120 秒内结束。" : "";
      feedback.textContent = why || rows.length + " 个信号 · 预计 " + (times[times.length - 1] + width) + " 秒";
      save.disabled = !!why;
    }
    function makePoint(point) {
      const n = rows.length + 1;
      const offset = integerField("第 " + n + " 次开始秒数", point.offset, 1, 118);
      const direction = select("第 " + n + " 次方向", entries(bearings));
      direction.value = point.direction;
      const node = row(make("strong", "", "信号 " + n), label("开始秒数", offset), label("方向", direction));
      fields.append(node);
      rows.push({offset, direction, node});
      offset.addEventListener("input", update);
      update();
    }
    span.addEventListener("input", update);
    box.append(div("stack", label("保存位置", pick), label("课目名称", name),
      div("tools", label("时限（秒）", span), label("通过命中数", pass)),
      small("填入 3 至 12 个信号相对于开局的时间。编辑前请先选好位置。私人课目只记录个人成绩，没有物品奖励。"),
      fields, feedback, div("tools", add, remove, save)));
    const defaults = [{offset: 2, direction: "south"}, {offset: 7, direction: "east"}, {offset: 14, direction: "north"}];
    for (const point of prior?.points || defaults) makePoint(point);
    if (prior) box.append(button("删除私人课目", () => {
      if (confirm("删除「" + prior.name + "」及该课目的成绩吗？"))
        return explore("beacons.delete", {slot, version}, "私人课目已删除", box.id);
    }, "danger"));
    return box;
  }

  function beacons(state) {
    const cfg = catalog.beacons, old = state.beacons || {};
    if (old.active) return signalTraining(old.active);
    const box = make("section", "panel stack", info("航标识向", "看到提示后按对应方向。命中得 100 分，窗口内每提前 1 秒加 10 分。练习不计成绩、次数或奖励。"));
    const last = old.last;
    if (last) {
      const status = last.reason === "cancelled" ? "已放弃" : last.passed ? "已通过" : "未通过";
      const report = info(last.name + " · " + status + (last.practice ? " · 练习" : ""),
        "命中 " + last.hits + " · 最长连中 " + last.bestStreak + " · 得分 " + last.score + (last.isNewRecord ? " · 新纪录" : ""));
      const log = make("details", "", make("summary", "", "上次训练记录"));
      for (const note of last.log) log.append(text("第 " + note.index + " 次 · " + bearings[note.expected] + " · " +
        (note.status === "hit" ? "命中 +" + note.gain : note.status === "wrong" ? "误按" + bearings[note.direction] : "错过")));
      box.append(report, log);
    }
    for (const [id, reward] of entries(old.pending)) box.append(row(info("课目 #" + id + " · 首次通过", items(reward.items)),
      button("领取训练奖励 #" + id, () => explore("beacons.claim", {courseId: +id}, "训练奖励已领取"))));
    if (!cfg?.courses) return box;
    const courses = [...entries(cfg.courses), ...Object.values(old.private || {}).map(course => [String(course.courseId), course])];
    const pick = adventurePicker("beaconCourse", "航标课目", courses.map(([id, course]) =>
      [id, (course.courseId ? "私人 · " : "") + course.name]));
    const courseId = +pick.value, course = courses.find(([id]) => id === pick.value)[1];
    const record = old.records?.[courseId], own = !!course.courseId;
    const note = info(course.name, course.points.length + " 次 · 每次 " + course.window + " 秒 · 命中 " + course.passHits + " 次通过");
    if (record && record.version === course.version) note.append(small("最高 " + record.bestScore + " 分 · 最多命中 " + record.bestHits +
      " 次 · 最长连中 " + record.bestStreak));
    if (!own) note.append(small(old.passed?.[courseId] != null ? "已通过" : "首次通过可领取 " + items(course.rewards)));
    const locked = course.requiresCourse && !old.passed?.[course.requiresCourse];
    const launch = practice => explore("beacons.start", {courseId, version: course.version, practice}, "训练已开始", "beacon-pad");
    const practice = button("开始练习", () => launch(true), "quiet");
    const start = button(own ? "开始私人计分" : "开始正式训练", () => launch(false), "primary");
    const status = small("");
    const update = () => {
      const used = old.daily?.period === Math.floor((now() + 14400) / 86400) ? old.daily.count : 0;
      const left = Math.max(0, cfg.dailyLimit - used);
      status.textContent = locked ? "请先通过「" + cfg.courses[course.requiresCourse].name + "」。" :
        own ? "仅记录个人成绩，不消耗正式次数。" : "今日正式训练剩余 " + left + " 次。开始后立即计次。";
      practice.disabled = !!locked;
      start.disabled = !!locked || (!own && !left);
    };
    update();
    queueTimer = setInterval(update, 1000);
    box.append(label("课目", pick), row(note, practice, start), status, beaconEditor(old));
    return box;
  }

  function adventure(state) {
    if (state.hazards?.active) return [waterEmergency(state, state.hazards.active)];
    const book = storyBook(state);
    const modes = [];
    if (entries(catalog.scenes).length) modes.push(["map", "探索地图", "adventure"]);
    if (entries(catalog.combat?.encounters).length || state.combat) {
      modes.push(["battle", state.combat?.active ? "战斗中" : "挑战关卡", "swords"]);
    }
    if (entries(catalog.field).length || state.field) modes.push(["field", "实时遭遇", "team"]);
    const content = book ? [book] : [];
    if (catalog.tower?.floors || state.tower) modes.push(["tower", "试炼塔", "star"]);
    if (catalog.challenge?.difficulties || state.challenge) modes.push(["challenge", "连战", "seasons"]);
    if (entries(catalog.trials).length || state.trials) modes.push(["trials", "角色试炼", "team"]);
    if (entries(catalog.beacons?.courses).length || state.beacons?.active || entries(state.beacons?.pending).length)
      modes.push(["beacons", state.beacons?.active ? "训练中" : "航标训练", "adventure"]);
    if (catalog.navigation?.secondsPerMinute) modes.push(["clock", "游戏时钟", "team"]);
    if (!modes.length) return book ? content : [hint("本服暂未开放冒险。")];
    if (!modes.some(([id]) => journey.mode === id)) {
      journey.mode = state.beacons?.active ? "beacons" : state.field?.active ? "field" : state.combat?.active ? "battle" :
        state.challenge?.active ? "challenge" : state.trials?.active ? "trials" : modes[0][0];
    }
    const selector = div("journey-switch");
    selector.setAttribute("role", "group");
    selector.setAttribute("aria-label", "冒险活动");
    for (const [mode, name, symbol] of modes) {
      const option = button(icon(symbol), () => navigateAdventure({mode}));
      option.append(name);
      option.setAttribute("aria-pressed", String(journey.mode === mode));
      selector.append(option);
    }
    const view = {map: sceneMap, battle, field, tower, challenge, trials, beacons, clock}[journey.mode](state);
    view.id = "journey-view";
    view.tabIndex = -1;
    view.classList.add("journey-view");
    return [...content, selector, view];
  }

  const distance = (from, to) => Math.hypot(...to.map((n, i) => n - from[i]));
  function unlocked(state, item) {
    if (!(item.requiresFlags || []).every(id => state.scene?.flags[id])) return false;
    if (!item.requiresQuest) return true;
    const {questId, status} = item.requiresQuest;
    const record = state.world?.quests?.[questId];
    if (!record) return status === "unstarted";
    if (status === "active") return record.completedAt == null;
    if (status === "claimed") return record.claimedAt != null;
    return status === "completed" && record.completedAt != null;
  }

  async function enterScene(patch) {
    Object.assign(journey, patch);
    await explore("scene.enter", {sceneId: +patch.scene}, "已进入场景");
    if (page !== "adventure") await open("adventure");
  }

  // Move once per click. Integer rounding near the edge of a spherical map can
  // take an interpolated point outside the boundary. Fall back to a safe axis.
  function nextPoint(layout, from, to) {
    const length = distance(from, to);
    if (length <= layout.maxStep) return to;
    const next = from.map((n, i) => n + Math.trunc((to[i] - n) * layout.maxStep / length));
    const valid = p => distance(from, p) > 0 && distance(from, p) <= layout.maxStep &&
      distance(layout.spawn, p) <= layout.radius;
    if (valid(next)) return next;
    return from.map((n, i) => {
      const candidate = [...from];
      candidate[i] = n + Math.sign(to[i] - n);
      return candidate;
    }).filter(valid).sort((a, b) => distance(a, to) - distance(b, to))[0];
  }

  function chart(points, position, selected, entered) {
    const svg = (tag, attrs) => {
      const node = document.createElementNS("http://www.w3.org/2000/svg", tag);
      for (const [name, value] of entries(attrs)) node.setAttribute(name, String(value));
      return node;
    };
    const map = svg("svg", {viewBox: "0 0 560 250", class: "chart", role: "group", "aria-label": "场景方位图"});
    // Oblique projection distinguishes waypoints on different floors.
    const project = ([x, y, z]) => [x + .28 * z, z - .23 * x - .46 * y];
    const all = [position, ...points.map(p => p.position)].map(project);
    const bounds = [0, 1].map(i => {
      const axis = all.map(p => p[i]);
      return [Math.min(...axis), Math.max(...axis)];
    });
    const scale = Math.min(...bounds.map(([min, max], i) => (i ? 132 : 390) / (max - min || 1)));
    const xy = point => project(point).map((n, i) =>
      (i ? 115 : 280) + (n - (bounds[i][0] + bounds[i][1]) / 2) * scale);
    const [x, y] = xy(position);
    const [tx, ty] = xy(selected.position);
    map.append(svg("path", {class: "shoal", d: "M0 0H174Q161 42 105 47T56 98T0 167ZM560 250H308Q338 215 401 213T484 196T560 146Z"}),
      svg("path", {class: "shore", d: "M-1 181Q78 148 70 103T118 60T190 -1M297 251Q315 208 390 203T474 184T561 131"}),
      svg("path", {class: "ripple", d: "M30 208q7-6 14 0t14 0t14 0m5 8q7-6 14 0t14 0M399 32q7-6 14 0t14 0M238 174q7-6 14 0t14 0"}),
      svg("line", {class: "route", x1: x, y1: y, x2: tx, y2: ty}));
    if (entered) {
      map.append(svg("circle", {class: "location", cx: x, cy: y, r: 12}));
    }
    // Keep the selected pin legible. Every point remains reachable in the
    // adjacent native selector, including stacked pins on dense maps.
    const placed = [];
    for (const point of [selected, ...points.filter(p => p !== selected)]) {
      const [px, py] = xy(point.position);
      if (placed.some(([a, b]) => Math.abs(a - px) < 122 && Math.abs(b - py) < 84)) continue;
      placed.push([px, py]);
      const chosen = point === selected;
      const pin = svg("g", {class: "pin", transform: "translate(" + px + " " + py + ")",
        tabindex: 0, role: "button", "aria-pressed": chosen, "aria-label": "选择地标 · " + point.name});
      const caption = svg("text", {y: 45, "text-anchor": "middle"});
      const chars = [...point.name];
      caption.textContent = chars.length > 6 ? chars.slice(0, 5).join("") + "…" : point.name;
      const symbol = svg("use", {href: "#" + point.symbol, x: -11, y: -11, width: 22, height: 22, class: "pin-icon"});
      pin.append(svg("circle", {r: 23}), symbol, caption);
      if (entered && distance(point.position, position) === 0) {
        pin.append(svg("circle", {class: "location", cx: 17, cy: -15, r: 9}));
      }
      const choose = () => perform(() => navigateAdventure({point: point.key}, "pick-point"));
      pin.addEventListener("click", choose);
      pin.addEventListener("keydown", event => {
        if (event.key !== "Enter" && event.key !== " ") return;
        event.preventDefault();
        choose();
      });
      map.append(pin);
    }
    return map;
  }

  function seated(state) {
    return state.facilities?.chair?.sitting || state.facilities?.vehicle?.aboard;
  }

  function transitAvailable(state, layer) {
    return !!layer && (!layer.requiresArrival || state.transit?.arrived?.[layer.requiresArrival] != null);
  }

  function transitPanel(state, layout, updates) {
    const cfg = catalog.transit, saved = state.transit || {};
    const {position, sceneId} = state.scene;
    const layers = entries(cfg?.layers).filter(([, layer]) => layer.sceneId === sceneId);
    if (!layers.length) return null;
    const box = make("details", "route-planner", make("summary", "", "轨车线路与换乘"));
    box.id = "transit";
    box.tabIndex = -1;
    box.open = !!$(box.id)?.open || !!journey.showTransit;
    delete journey.showTransit;
    const act = (action, args, note) => explore("transit." + action, args, note, box.id);
    const name = id => cfg.stations[id]?.name || "站点 #" + id;
    const open = layers.filter(([, layer]) => transitAvailable(state, layer));
    const selected = open.find(([id]) => +id === saved.selected?.[sceneId]) || open[0];
    for (const [id, layer] of layers) {
      if (transitAvailable(state, layer)) continue;
      box.append(small("乘车经过" + name(layer.requiresArrival) + "可解锁「" + layer.name + "」。"));
    }
    if (!selected) return box;
    const [key, layer] = selected;
    const picker = select("线路图层", open.map(([id, def]) => [id, def.name]));
    picker.value = key;
    const switchLayer = button("切换线路图层", () => act("layer", {layerId: +picker.value}, "已切换线路图层"));
    switchLayer.disabled = true;
    picker.addEventListener("change", () => { switchLayer.disabled = picker.value === key; });
    box.append(row(label("线路图层", picker), switchLayer),
      small("切换图层不会改变角色位置。到站后可直接换乘，下车和收车请使用「场景设施与轨车」。"));
    const vehicle = state.facilities?.vehicle;
    const from = cfg.tracks[vehicle?.vehicleId]?.stations[vehicle?.stationId - 1];
    for (const [id, track] of entries(cfg.tracks)) {
      if (track.layerId !== +key) continue;
      const spec = catalog.facilities?.vehicles?.[id];
      if (!spec) continue;
      const current = vehicle?.vehicleId === +id;
      const details = info(layer.name === spec.name ? layer.name : layer.name + " · " + spec.name, track.stations.map(name).join(" → "));
      const controls = [];
      const wait = small("");
      if (current && vehicle.aboard) {
        const options = track.stations.filter(stop => stop !== from).map(stop => [String(stop), name(stop)]);
        const dest = adventurePicker("ride" + id, "换乘线路目的站", options);
        const start = button("沿线路乘车", () =>
          act("ride", {sourceId: from, destId: +dest.value}, "已到达" + name(dest.value)));
        details.append(small("当前停靠" + name(from) + "，沿途各站都会经停。"));
        controls.push(label("沿线目的站", dest), start);
        updates.push(() => {
          const left = (state.facilities.rideReadyAt || 0) - now();
          start.disabled = left > 0;
          wait.textContent = left > 0 ? "还需 " + left + " 秒" : "";
        });
      } else if (current) details.append(small("车辆停靠" + name(from) + "，请在场景设施中登车。"));
      else {
        const nearby = spec.stations.findIndex(stop => !distance(stop.position, position));
        const stationId = track.stations[nearby];
        if (vehicle && stationId !== from) details.append(small("请先收回原车，或乘车到两条线路的共同站点。"));
        else if (nearby >= 0) {
          const call = button((vehicle ? "换乘" : "召车并登上") + layer.name, () =>
            act("call", {trackId: +id, stationId}, "已登车 · " + name(stationId)));
          call.disabled = !!state.facilities?.chair?.sitting || !state.world?.activeAvatarId;
          controls.push(call);
        } else {
          const stops = track.stations.map((stop, i) => [String(i), name(stop) + " · " + spec.stations[i].position.join(" / ")]);
          const pick = adventurePicker("walkStop" + id, spec.name + "步行目标", stops);
          const stop = spec.stations[+pick.value];
          const next = nextPoint(layout, position, stop.position);
          const walk = button("步行至" + stop.name, () =>
            explore("scene.move", {position: next}, "已向站点移动", box.id), "quiet");
          walk.disabled = !next || !!seated(state);
          controls.push(pick, walk);
        }
      }
      details.append(wait);
      box.append(row(details, ...controls));
    }
    const trip = saved.lastTrip;
    if (trip) box.append(small("上次行程　" + trip.stations.map(name).join(" → ") +
      " · 经停 " + Math.max(0, trip.stations.length - 2) + " 站"));
    return box;
  }

  function sceneFacilities(state, layout, updates) {
    const cfg = catalog.facilities, active = state.facilities || {};
    if (!cfg) return null;
    const {position, sceneId} = state.scene;
    const here = entries => Object.entries(entries || {}).filter(([, def]) => def.sceneId === sceneId);
    const chairs = here(cfg.chairs), trees = here(cfg.trees);
    const vehicles = here(cfg.vehicles).filter(([id]) => {
      const track = catalog.transit?.tracks?.[id];
      return !track || transitAvailable(state, catalog.transit.layers[track.layerId]);
    });
    const carried = active.vehicle;
    if (!chairs.length && !trees.length && !vehicles.length && !carried && !active.chair) return null;
    const box = make("details", "route-planner", make("summary", "", "场景设施与轨车"));
    box.id = "facilities";
    box.open = !!$(box.id)?.open || !!seated(state);
    const submit = (key, args, feedback) => explore("facilities." + key, args, feedback, "facilities");
    const walk = (name, destination) => {
      const goal = nextPoint(layout, position, destination);
      const step = button("靠近" + name, () => explore("scene.move", {position: goal}, "已向设施移动", "facilities"), "quiet");
      step.disabled = !goal || !!seated(state);
      return step;
    };
    const at = def => "坐标 " + def.position.join(" / ") + " · 交互范围 " + def.range;
    if (!state.world?.activeAvatarId) box.append(small("请先在队伍中选择出战角色，再预约或乘车。"));
    if (seated(state)) box.append(small("站起或离车后才可步行或战斗。"));
    const chair = active.chair;
    if (chair) {
      const args = {chairId: chair.chairId};
      const note = info(cfg.chairs?.[chair.chairId]?.name || "座位 #" + chair.chairId, "已入座 · 朝向 " + chair.direction + "°");
      const stand = button(chair.sitting ? "站起" : "取消预约", () =>
        submit("stand", args, chair.sitting ? "已站起" : "已取消预约"));
      const controls = row(note, stand);
      if (!chair.sitting) {
        const sit = button("入座", () => submit("sit", args, "已入座"), "primary");
        controls.lastElementChild.prepend(sit);
        updates.push(() => {
          const left = chair.expiresAt - now();
          controls.hidden = left <= 0;
          note.lastElementChild.textContent = "已预约 · 还剩 " + left + " 秒";
        });
      }
      box.append(controls);
    }
    for (const [id, def] of chairs) {
      const action = distance(position, def.position) > def.range ? walk(def.name, def.position) :
        button("预约" + def.name, () => submit("reserve", {chairId: +id}, "座位已预约"));
      const line = row(info(def.name, at(def)), action);
      if (chair) updates.push(() => { line.hidden = !!chair.sitting || chair.expiresAt > now(); });
      if (carried?.aboard || !state.world?.activeAvatarId) action.disabled = true;
      box.append(line);
    }
    for (const [id, def] of trees) {
      const action = button("采集" + def.name, () => submit("harvest", {treeId: +id}, "采集所得已放入背包"));
      const near = distance(position, def.position) <= def.range;
      if (near) updates.push(() => {
        const left = (active.trees?.[id]?.readyAt || 0) - now();
        action.disabled = left > 0 || !!seated(state);
        action.textContent = left > 0 ? "还需 " + left + " 秒" : "采集" + def.name;
      });
      box.append(row(info(def.name + " · " + items(def.rewards), at(def)), near ? action : walk(def.name, def.position)));
    }
    if (!carried) {
      for (const [id, def] of vehicles) {
        const stops = def.stations.map((stop, i) => [String(i + 1), stop.name + " · " + stop.position.join(" / ")]);
        const key = "station" + id;
        const nearby = def.stations.findIndex(stop => !distance(position, stop.position));
        if (nearby >= 0 && !journey[key]) journey[key] = String(nearby + 1);
        const picker = adventurePicker(key, def.name + "起始站", stops);
        const stationId = +picker.value, stop = def.stations[stationId - 1];
        const create = button("召唤" + def.name, () => submit("create", {vehicleId: +id, stationId}, "轨车已到站"));
        create.disabled = !!seated(state);
        box.append(row(info(def.name, "到站后可召唤轨车"), picker,
          distance(stop.position, position) ? walk(stop.name, stop.position) : create));
      }
    } else {
      const def = cfg.vehicles?.[carried.vehicleId], args = {entityId: carried.entityId};
      const stop = def?.stations[carried.stationId - 1];
      const entry = row(info(def?.name || "轨车 #" + carried.vehicleId,
        (carried.aboard ? "已登车" : "已停靠") + " · " + (stop?.name || "站点 #" + carried.stationId)),
        button("收回轨车", () => submit("dismiss", args, "已收回轨车"), "quiet"));
      const tools = entry.lastElementChild;
      if (carried.aboard) {
        tools.prepend(button("离车", () => submit("leave", args, "已离车")));
        if (def) {
          const targets = def.stations.map((s, i) => [i + 1, s.name]).filter(([i]) => i !== carried.stationId);
          const dest = select("轨车目的站", targets);
          const ride = button("乘车出发", () => submit("ride", {...args, stationId: +dest.value}, "轨车已到达目的站"), "primary");
          updates.push(() => {
            const left = (active.rideReadyAt || 0) - now();
            ride.disabled = left > 0;
            ride.textContent = left > 0 ? "候车 " + left + " 秒" : "乘车出发";
          });
          tools.prepend(dest, ride);
        }
      } else if (carried.sceneId === sceneId && stop) {
        const board = button("登车", () => submit("board", args, "已登车"));
        board.disabled = !state.world?.activeAvatarId || !!seated(state);
        tools.prepend(distance(carried.position, position) ? walk(stop.name, carried.position) : board);
      }
      box.append(entry);
    }
    return box;
  }

  function exchangeWood(state, updates) {
    const pane = panel("兑换木材");
    for (const [id, def] of entries(catalog.facilities.wood)) {
      const record = state.facilities?.wood?.[id];
      const amount = integerField("兑换" + def.name + "数量", 1, 1, def.dailyLimit);
      const status = info(def.name + " · 持有 " + (state.inventory[id] || 0), "");
      const exchange = button("兑换" + def.name, () => {
        if (!amount.reportValidity()) return;
        const count = amount.valueAsNumber;
        const total = Object.fromEntries(entries(def.cost).map(([item, n]) => [item, n * count]));
        if (confirm("消耗 " + items(total) + " 兑换 " + def.name + " × " + count + " 吗？"))
          return change("facilities.exchange", {itemId: +id, count}, "木材已放入背包");
      });
      updates.push(() => {
        const used = record?.period === Math.floor((now() + 14400) / 86400) ? record.used : 0;
        const left = Math.max(0, def.dailyLimit - used);
        amount.max = String(left);
        amount.disabled = exchange.disabled = !left || state.housing.mode !== "view";
        status.lastElementChild.textContent = "每件消耗 " + items(def.cost) + " · 今日剩余 " + left +
          (state.housing.mode !== "view" ? " · 结束编辑后可兑换" : "");
      });
      pane.append(row(status, label("数量", amount), exchange));
    }
    return pane;
  }

  function waterEmergency(state, active) {
    const area = catalog.hazards?.water?.[active.waterId];
    const layout = catalog.scenes?.[active.sceneId], pos = state.scene.position;
    const danger = active.phase === "water";
    const pane = panel((area?.name || "水域 #" + active.waterId) + " · " + (danger ? "正在涉水" : "角色已倒地"));
    pane.id = "journey-view";
    pane.tabIndex = -1;
    const countdown = text("");
    countdown.setAttribute("role", "timer");
    const meter = make("progress");
    meter.setAttribute("aria-label", danger ? "剩余涉水时间" : "距离复活");
    const deadline = danger ? active.deadline : active.reviveAt;
    meter.max = Math.max(1, deadline - (danger ? active.enteredAt : active.downAt));
    const tools = div("tools");
    const rescue = active.revive;
    const heading = info("角色 #" + active.avatarId + " · 当前位置 " + pos.join(" / "), "安全点 " + rescue.join(" / "));
    pane.append(div("stack", heading, countdown, meter, tools,
      small("涉水或倒地时请先返回安全点。切换页面或退出登录不会暂停计时。")));
    const move = layout ? nextPoint(layout, pos, rescue) : rescue;
    const swim = button("游向安全点", () => explore("scene.move", {position: move}, "已向安全点移动"), "primary");
    const drown = button("结算落水", () => explore("hazards.drown", {}, "已记录倒地状态"));
    const confirmDown = button("确认倒地", () => explore("hazards.animation", {avatarId: active.avatarId}, "已确认倒地"));
    const revive = button("在安全点复活", () => explore("hazards.revive", {}, "已回到安全点"), "primary");
    if (danger) {
      tools.append(swim, drown);
      if (!area || !pos.every((v, i) => v >= area.min[i] && v <= area.max[i])) {
        tools.prepend(button("重新检查水域", () => explore("scene.tick", {}, "已更新当前位置的水域状态"), "quiet"));
      }
    }
    else {
      if (active.animationAt == null) tools.append(confirmDown);
      tools.append(revive);
    }
    const tick = () => {
      const left = Math.max(0, deadline - now());
      meter.value = left;
      if (danger) {
        countdown.textContent = left ? "还剩 " + left + " 秒，尽快游向安全点。" : "涉水时间已到，请结算落水。";
        swim.hidden = !left || !move;
        drown.hidden = !!left;
      } else {
        countdown.textContent = (active.animationAt == null ? "先确认倒地。" : "") +
          (left ? "距离复活还需 " + left + " 秒。" : "已到复活时间。");
        revive.disabled = left > 0 || active.animationAt == null;
      }
    };
    tick();
    queueTimer = setInterval(tick, 500);
    return pane;
  }

  function hazardGuide(state, layout, updates) {
    const config = catalog.hazards || {}, region = state.hazards?.region;
    const scene = state.scene, id = scene.sceneId;
    const local = table => entries(table).filter(([, def]) => def.sceneId === id);
    const water = local(config.water), jumps = local(config.jumps), triggers = local(config.triggers);
    if (!water.length && !jumps.length && !triggers.length && region?.sceneId !== id) return null;
    const box = make("details", "route-planner", make("summary", "", "涉水提示与便捷交互"));
    box.id = "hazard-guide";
    box.open = !!$(box.id)?.open || region?.sceneId === id;
    if (region?.sceneId === id) {
      const args = {sceneId: id, pointId: region.pointId};
      const center = region.position || catalog.world?.scenes?.[id]?.points?.[region.pointId]?.position;
      const exit = button("结束区域记录", () => explore("hazards.exit", args, "已结束传送点区域记录", box.id));
      exit.disabled = !center || distance(scene.position, center) <= 2;
      box.append(row(info("传送点 #" + region.pointId, "离开传送点 2 格范围后，可结束区域记录。"), exit));
    }
    for (const [, def] of water) {
      const goal = def.min.map((v, i) => Math.round((v + def.max[i]) / 2));
      const step = nextPoint(layout, scene.position, goal);
      const danger = step && step.every((v, i) => v >= def.min[i] && v <= def.max[i]);
      const walk = button("靠近" + def.name, () => {
        if (danger && !confirm("进入「" + def.name + "」后需要在 " + def.seconds + " 秒内游出。确定涉水吗？")) return;
        return explore("scene.move", {position: step}, "已向水域移动", danger ? "journey-view" : box.id);
      }, "quiet");
      walk.disabled = !step || !!seated(state);
      const desc = info(def.name + " · 涉水上限 " + def.seconds + " 秒", def.min.join(" / ") + " 至 " + def.max.join(" / "));
      desc.append(small("安全点 " + def.revive.join(" / ") + " · 倒地后 " + def.reviveSeconds + " 秒可复活"));
      box.append(row(desc, walk));
    }
    const add = (def, verb, action, args) => {
      const entity = layout.entities[def.entityId];
      if (!entity || entity.storyRole) return;
      const current = scene.entities?.[def.entityId];
      const phase = current?.state || entity.initialState;
      const details = info(verb + " · " + entity.name, "位置 " + entity.position.join(" / "));
      if (current?.usedAt != null && entity.once) return box.append(row(details, tag("已探索")));
      const select = button("定位" + verb, () => navigateAdventure({point: "e" + def.entityId}, "pick-point"), "quiet");
      const launch = button(verb + entity.name, async () => {
        await explore(action, args, "交互成功");
        if (entity.destination) navigateAdventure({scene: String(player.state.scene.sceneId), point: ""});
      });
      const locked = !unlocked(state, entity) || (entity.requiresState && phase !== entity.requiresState);
      const far = distance(entity.position, scene.position) > entity.range;
      const status = small("");
      details.append(status);
      updates.push(() => {
        const wait = (current?.readyAt || 0) - now();
        launch.disabled = !!locked || far || wait > 0 || !!seated(state);
        status.textContent = locked ? "请先解锁对应地标。" : far ? "请先靠近。" : wait > 0 ? "还需 " + wait + " 秒" : "";
      });
      box.append(row(details, select, launch));
    };
    for (const [key, def] of jumps) add(def, "快捷通往", "hazards.jump", {pointId: +key});
    for (const [source, def] of triggers) add(def, "触发", "hazards.trigger", {source, entityId: def.entityId});
    return box;
  }

  const signalColors = {
    1: ["琥珀", "#ffca72"], 2: ["青碧", "#6de2c4"], 3: ["紫罗兰", "#d8b1ff"],
    4: ["朱红", "#ff9170"], 5: ["月白", "#e7f0ea"], 6: ["天蓝", "#8bd4ff"]
  };

  function signalView(show, updates) {
    const svg = (tag, attrs) => {
      const node = document.createElementNS("http://www.w3.org/2000/svg", tag);
      for (const [key, value] of entries(attrs)) node.setAttribute(key, value);
      return node;
    };
    const sky = svg("svg", {viewBox: "0 0 380 174", width: "100%", "aria-hidden": "true"});
    sky.append(svg("rect", {width: 380, height: 174, rx: 12, fill: "#103b39"}),
      svg("path", {d: "M0 135 Q42 111 68 129 T127 137 L168 148 H228 Q256 135 283 137 T380 116 V151 H0Z", fill: "#215452"}),
      svg("path", {d: "M0 149 H380 M19 158 H113 M142 154 H218 M205 164 H270 M290 158 H354",
        fill: "none", stroke: "#467676", "stroke-width": 1.5}));
    const trails = svg("g", {"stroke-linecap": "round", fill: "none"});
    sky.append(trails);
    const description = text("");
    const view = div("signal-view", sky, description);
    view.id = "signal-view";
    view.tabIndex = -1;
    view.hidden = true;
    let last = -1;
    updates.push(() => {
      const t = now();
      view.hidden = t < show.startedAt || t >= show.endsAt;
      if (view.hidden) return;
      const step = Math.floor((t - show.startedAt) / show.interval);
      if (step === last) return;
      last = step;
      const index = step % show.frames.length, frame = show.frames[index];
      const [color, ink] = signalColors[frame.color] || ["#" + frame.color, "#e7f0ea"];
      description.textContent = "第 " + (1 + Math.floor(step / show.frames.length)) + " / " + show.repeat +
        " 轮 · 信号 " + (index + 1) + " / " + show.frames.length + " · " + color +
        " · 高度 " + frame.height + " · 大小 " + frame.size;
      const x = 190 + (index % 2 ? 44 : -44), y = 113 - frame.height * 11;
      trails.replaceChildren(svg("path", {d: "M190 148 Q" + x + " 111 " + x + " " + y,
        stroke: ink, opacity: .35, "stroke-dasharray": "2 6"}));
      // Each quadratic arc traces a spark with constant downward acceleration.
      const motion = matchMedia("(prefers-reduced-motion: no-preference)").matches;
      const rays = 10 + Math.min(4, frame.size) * 4;
      for (let i = 0; i < rays; i++) {
        const angle = i / rays * 2 * Math.PI;
        const speed = Math.min(40, 13 + 9 * frame.size) * (i % 2 ? .64 : 1);
        const vx = Math.cos(angle) * speed, vy = Math.sin(angle) * speed - 6;
        const arc = svg("path", {d: "M" + x + " " + y + " q" + vx / 2 + " " + vy / 2 + " " + vx + " " + (vy + 12),
          stroke: ink, "stroke-width": i % 2 ? 1.5 : 2.25, pathLength: 1, opacity: i % 2 ? .65 : .9});
        trails.append(arc);
        if (motion)
          arc.animate([{strokeDasharray: "0 1"}, {strokeDasharray: "1 1"}], {duration: 850, easing: "ease-out"});
      }
    });
    return view;
  }

  function signals(state, layout, updates) {
    const {sceneId, position, flags} = state.scene;
    const {show, records} = state.fireworks || {};
    const links = entries(catalog.fireworks?.schemes).filter(([, spec]) => spec.sceneId === sceneId);
    const playing = show?.sceneId === sceneId && show.startedAt <= now() && now() < show.endsAt &&
      now() >= state.fireworks.lastAt && now() >= (state.scene.lastAt || 0) &&
      records?.[show.schemeId]?.definition && JSON.stringify(records[show.schemeId].definition) ===
        JSON.stringify(catalog.fireworks?.schemes?.[show.schemeId]);
    if (!links.length && !playing) return null;
    const box = make("details", "route-planner", make("summary", "", "信号烟花"));
    box.id = "signals";
    box.tabIndex = -1;
    box.open = !!$(box.id)?.open || !!journey.showSignal || (playing && !$(box.id));
    delete journey.showSignal;
    if (playing) box.append(signalView(show, updates));
    if (!links.length) return box;
    const pick = adventurePicker("signal", "信号方案", links.map(([id, def]) => [id, def.name]));
    const id = pick.value, def = catalog.fireworks.schemes[id];
    const old = records?.[id] || {}, slots = old.version === def.version ? old.slots : {};
    const stale = old.version > def.version || (old.version === def.version &&
      JSON.stringify(old.definition) !== JSON.stringify(def));
    const summary = info(def.name, "发射台 " + def.position.join(" / ") + " · 操作范围 " + def.range + " 格");
    if (old.firstAt != null) summary.append(small("首次发射 " + when(old.firstAt) + " · 累计 " + old.total + " 次"));
    if (old.version && old.version < def.version) summary.append(small("此方案已更新，请重新保存各段参数。"));
    const near = distance(position, def.position) <= def.range;
    const gate = stale ? "方案版本不符，请刷新。" : def.requiresFlag && !flags?.[def.requiresFlag] ?
      "请先激活场景标记 #" + def.requiresFlag + "。" : seated(state) ? "请先起身或离车。" : !near ? "请靠近发射台。" : "";
    if (gate) summary.append(small(gate));
    const controls = [pick];
    if (!near && !seated(state)) {
      const step = nextPoint(layout, position, def.position);
      if (step) controls.push(button("靠近发射台", () => explore("scene.move", {position: step}, "已向发射台移动", box.id)));
    }
    box.append(row(summary, ...controls), small("逐段保存后才能发射。相邻颜色必须不同，高度必须逐段升高。"));
    const edits = [];
    for (const [i, slot] of def.slots.entries()) {
      const {effectId, name} = slot, saved = slots[effectId];
      const choose = (kind, values, current, paint = v => v) => {
        const control = select(name + kind, values.map(n => [n, kind + " · " + paint(n)]));
        if (current) control.value = String(current);
        return control;
      };
      const color = choose("颜色", slot.colors, saved?.color, i => signalColors[i]?.[0] || "#" + i);
      const height = choose("高度", slot.heights, saved?.height);
      const size = choose("大小", slot.sizes, saved?.size);
      const save = button("保存" + name, () => explore("fireworks.reform",
        {effectId, color: +color.value, height: +height.value, size: +size.value, version: def.version}, "已保存" + name, box.id));
      const note = info((i + 1) + " · " + name, "");
      const dirty = () => saved?.color !== +color.value || saved.height !== +height.value || saved.size !== +size.value;
      edits.push({color, height, size, save, note, dirty});
      box.append(row(note, color, height, size, save));
    }
    const repeat = integerField("信号发射轮数", 1, 1, def.maxRepeat);
    const interval = select("信号发射间隔", def.intervals.map(n => [n, n + " 秒"]));
    if (playing && show.schemeId === +id) {
      repeat.value = String(show.repeat);
      interval.value = String(show.interval);
    }
    const bundle = () => entries(def.cost).map(([id, qty]) => [id, qty * repeat.valueAsNumber]);
    const price = () => items(Object.fromEntries(bundle()));
    const status = info("", "");
    const launch = button("发射信号", () => {
      update();
      if (launch.disabled || !repeat.reportValidity()) return;
      if (confirm("消耗 " + price() + " 发射「" + def.name + "」" + repeat.value + " 轮吗？"))
        return explore("fireworks.launch", {schemeId: +id, effectIds: def.slots.map(s => s.effectId),
          repeat: repeat.valueAsNumber, interval: +interval.value, version: def.version}, "信号已发射", "signal-view");
    }, "primary");
    function update() {
      const t = now(), running = show?.endsAt > t;
      const spent = old.daily?.period === Math.floor((t + 14400) / 86400) ? old.daily.count : 0;
      const left = Math.max(0, def.dailyLimit - spent);
      let trouble = "";
      for (const [i, edit] of edits.entries()) {
        const prior = edits[i - 1], dirty = edit.dirty();
        const warning = prior && prior.color.value === edit.color.value ? "颜色与上一段重复" :
          prior && +prior.height.value >= +edit.height.value ? "高度须高于上一段" : "";
        edit.note.lastElementChild.textContent = (dirty ? "待保存" : "已保存") + (warning ? " · " + warning : "");
        edit.save.disabled = !!gate || running || !dirty;
        if (!trouble && warning) trouble = "第 " + (i + 1) + " 段" + warning;
      }
      status.firstElementChild.textContent = "今日剩余 " + left + " 次" + (repeat.validity.valid ? " · 需 " + price() : "");
      const problem = running ? "信号发射中，剩余 " + (show.endsAt - t) + " 秒" : gate ||
        (old.readyAt > t ? "冷却剩余 " + (old.readyAt - t) + " 秒" : !left ? "今日次数已用完" : trouble ||
          (edits.some(e => e.dirty()) ? "请先保存各段参数" : !repeat.validity.valid ? "每次可发射 1 至 " + def.maxRepeat + " 轮" :
            bundle().some(([key, qty]) => (state.inventory[key] || 0) < qty) ? "材料不足" : ""));
      status.lastElementChild.textContent = problem ||
        "共 " + (+interval.value * def.slots.length * repeat.valueAsNumber) + " 秒 · 结束后冷却 " + def.cooldownSeconds + " 秒";
      launch.disabled = !!problem;
    }
    for (const {color, height, size} of edits)
      for (const field of [color, height, size]) field.addEventListener("change", update);
    repeat.addEventListener("input", update);
    interval.addEventListener("change", update);
    updates.push(update);
    box.append(row(status, label("轮数", repeat), label("间隔", interval), launch));
    return box;
  }

  function iceLanterns(state, layout, updates) {
    const cfg = catalog.sculpture;
    if (!cfg) return null;
    const {sceneId, position, flags} = state.scene;
    const here = specs => entries(specs).filter(([, def]) => def.sceneId === sceneId);
    const models = here(cfg.models), sites = here(cfg.sites);
    if (!models.length || !sites.length) return null;
    const box = make("details", "route-planner", make("summary", "", "冰灯工坊"));
    box.id = "sculpture";
    box.tabIndex = -1;
    box.open = !!$(box.id)?.open || !!journey.showIce;
    delete journey.showIce;
    const old = state.sculpture || {}, version = cfg.version;
    const archived = old.version && old.version < version;
    const unavailable = old.version > version || (old.version === version &&
      JSON.stringify(old.definition) !== JSON.stringify(cfg));
    const selectModel = adventurePicker("sculpture", "冰灯造型", models.map(([id, def]) => [id, def.name]));
    const modelId = +selectModel.value, model = cfg.models[modelId];
    const type = model.type, active = !archived && old.selected?.[type];
    const selectSite = adventurePicker("iceSite", "冰灯位置", sites.map(([id, def]) => [id, def.name]));
    const site = cfg.sites[selectSite.value];
    const near = distance(position, site.position) <= site.range;
    const defaultLayer = here(catalog.transit?.layers).find(([, def]) => transitAvailable(state, def));
    const selected = state.transit?.selected?.[sceneId];
    const layerId = transitAvailable(state, catalog.transit?.layers?.[selected]) ? selected : Number(defaultLayer?.[0]);
    const existing = !archived && !unavailable && layerId === site.layerId && old.works?.[selectSite.value];
    const getLayer = id => catalog.transit?.layers?.[id]?.name || "图层 #" + id;
    const act = (action, args, feedback) => explore("sculpture." + action, args, feedback, box.id);
    const locked = seated(state) ? "请先起身或离车。" : unavailable ? "冰灯方案版本不符，请刷新。" :
      model.requiresBuild && !old.built?.[model.requiresBuild] ? "请先制作" + cfg.models[model.requiresBuild].name + "。" :
      model.requiresFlag && !flags?.[model.requiresFlag] ? "请先激活场景标记 #" + model.requiresFlag + "。" : "";
    const summary = info(model.name, "每件消耗 " + items(model.cost));
    if (locked) summary.append(small(locked));
    if (archived) summary.append(small("造型已更新，选择新方案会清除旧作品和选择。"));
    const replace = select("同位置已有作品", [["keep", "保留原作品"], ["replace", "允许替换原作品"]]);
    if (active?.modelId === modelId && active.autoReplace) replace.value = "replace";
    const save = button("选定冰灯造型", () => {
      if (archived && !confirm("更新冰灯方案会移除旧作品和选择，确定继续吗？")) return;
      return act("select", {type, modelId, autoReplace: (replace.value === "replace"), version}, "已选定冰灯造型");
    });
    box.append(row(summary, selectModel, replace, save));
    const where = info(site.name, getLayer(site.layerId) + " · " + site.position.join(" / ") + " · 范围 " + site.range + " 格");
    const actions = [selectSite];
    if (site.layerId !== layerId) {
      where.append(small("请先在轨车线路与换乘中切换图层。"));
      actions.push(button("查看图层", () => navigateAdventure({showTransit: true}, "transit"), "quiet"));
    } else if (!near && !seated(state)) {
      const step = nextPoint(layout, position, site.position);
      if (step) actions.push(button("靠近灯座", () => explore("scene.move", {position: step}, "已向灯座移动", box.id), "quiet"));
    }
    box.append(row(where, ...actions));
    const motif = id => ({1: "雪花", 2: "星星", 3: "弯月"}[id] || "图案 #" + id);
    if (existing) {
      const {entityId, iconId, direction, liked} = existing;
      const title = cfg.models[existing.modelId]?.name || "冰灯 #" + existing.modelId;
      const work = info(title, motif(iconId) + " · 朝向 " + direction + "° · " + when(existing.createdAt));
      const like = button(liked ? "已点亮" : "点亮冰灯", () => act("like", {entityId}, "已为作品点亮标记"));
      const remove = button("移除冰灯", () => {
        if (confirm("移除「" + title + "」不会返还材料。确定移除吗？"))
          return act("remove", {entityId, sceneId}, "冰灯已移除");
      }, "danger");
      remove.disabled = !near || !!seated(state);
      like.disabled = !!liked || remove.disabled;
      box.append(row(work, like, remove));
    }
    const icon = select("冰灯图案", model.icons.map(id => [id, motif(id)]));
    const turn = select("冰灯朝向", [0, 90, 180, 270].map(id => [id, id + "°"]));
    const status = info("", "");
    const build = button(existing ? "替换冰灯" : "制作冰灯", () => {
      const message = existing ? "替换此处作品不会返还原材料。消耗 " : "消耗 ";
      if (!confirm(message + items(model.cost) + " 在" + site.name + "制作「" + model.name + "」吗？")) return;
      const args = {modelId, position: site.position, layerId: site.layerId, iconId: +icon.value, direction: +turn.value, version};
      if (existing) args.replaceId = existing.entityId;
      return act("build", args, "冰灯已完成");
    }, "primary");
    const enough = entries(model.cost).every(([id, qty]) => (state.inventory[id] || 0) >= qty);
    const update = () => {
      const t = now();
      const today = old.daily?.period === Math.floor((t + 14400) / 86400) ? old.daily.count : 0;
      const left = Math.max(0, cfg.dailyLimit - today);
      const current = active?.modelId === modelId && active.autoReplace === (replace.value === "replace");
      const same = existing && existing.modelId === modelId && existing.iconId === +icon.value &&
        existing.direction === +turn.value;
      const problem = locked || (!current ? "请先选定造型和替换设置" : layerId !== site.layerId ? "请先切换线路图层" :
        !near ? "请靠近灯座" : seated(state) ? "请先起身或离车" : existing && !active.autoReplace ? "此处已有冰灯，请先允许替换" :
          same ? "请换用不同造型、图案或朝向" : !left ? "今日次数已用完" : old.readyAt > t ? "冷却剩余 " + (old.readyAt - t) + " 秒" : !enough ? "材料不足" : "");
      status.firstElementChild.textContent = "今日剩余 " + left + " 次";
      status.lastElementChild.textContent = problem || "已选定" + model.name;
      save.disabled = !!locked || current;
      build.disabled = !!problem;
    };
    for (const field of [replace, icon, turn]) field.addEventListener("change", update);
    updates.push(update);
    box.append(row(status, icon, turn, build));
    return box;
  }

  function sceneDevices(state, layout, updates) {
    const {position, sceneId, flags} = state.scene;
    const records = state.devices?.instances || {};
    const specs = catalog.devices || {};
    const ids = [...new Set([...Object.keys(specs), ...Object.keys(records)])]
      .filter(id => (records[id] || specs[id]).sceneId === sceneId);
    if (!ids.length) return null;
    const box = make("details", "route-planner", make("summary", "", "临时设备"));
    box.id = "devices";
    box.open = !!$(box.id)?.open || ids.includes(journey.showDevice);
    if (box.open) delete journey.showDevice;
    box.append(small("放置后开始计时，过期可重新放置。拆除或过期都不会退还材料。"));
    const act = (cmd, args, note) => explore("devices." + cmd, args, note, box.id);
    for (const id of ids) {
      const spec = specs[id], unit = records[id];
      const name = spec?.name || "设备 #" + id;
      const remove = unit && button("拆除" + name, () => {
        if (confirm("确定拆除「" + name + "」吗？不会返还已消耗的材料。"))
          return act("remove", {entityId: unit.entityId}, "已拆除设备");
      }, "danger");
      if (!spec || spec.sceneId !== sceneId) {
        box.append(row(info(name, "设备配置已变化。"), remove));
        continue;
      }
      const platform = spec.kind === "platform", barrier = spec.kind === "barrier";
      const label = platform ? "浮台" : barrier ? "路障" : "提灯";
      const title = info(name + " · " + label, "设置点 " + spec.position.join(" / ") + " · 有效 " + spec.seconds + " 秒");
      const status = small(""), note = text("");
      title.append(status, note);
      const out = spec.route?.[spec.route.length - 1];
      if (platform) title.append(small("终点 " + out.join(" / ") + " · 乘坐时须站在浮台上"));
      if (state.devices?.activated?.[id] != null) title.append(small("已记录首次启用"));
      const install = button("放置" + name, () => {
        if (confirm("消耗 " + items(spec.cost) + " 放置「" + name + "」吗？"))
          return act("place", {deviceId: +id}, "已放置设备");
      });
      const action = unit && button((platform ? (unit.enabled ? "返程 · " : "乘坐") :
        unit.enabled ? "关闭" : "开启") + name, () => act("set", {entityId: unit.entityId, enabled: !unit.enabled},
          platform ? "浮台已到站" : "设备状态已更新"));
      let next;
      const walk = button("靠近" + name, () => explore("scene.move", {position: next}, "已向设备移动", box.id), "quiet");
      const controls = [install, walk];
      if (unit) controls.push(action, remove);
      const enough = entries(spec.cost).every(([item, n]) => (state.inventory[item] || 0) >= n);
      const occupied = position.every((v, i) => Math.abs(v - spec.position[i]) <= (spec.extents?.[i] || 0));
      const offsets = [[1, 0], [-1, 0], [0, 1], [0, -1]];
      const sides = offsets.map(([x,z]) => [spec.position[0] + x * ((spec.extents?.[0] || 0) + 1),
        spec.position[1], spec.position[2] + z * ((spec.extents?.[2] || 0) + 1)])
        .filter(p => distance(p, layout.spawn) <= layout.radius && distance(p, spec.position) <= spec.range)
        .sort((a, b) => distance(position, a) - distance(position, b));
      updates.push(() => {
        const time = now();
        const active = unit && unit.expiresAt > time;
        const destination = active && platform && unit.enabled ? out : spec.position;
        const missingFlag = spec.requiresFlag && !flags?.[spec.requiresFlag] && !(active && unit.enabled);
        const lamp = records[spec.requiresLamp];
        const unlit = active && !unit.enabled && spec.requiresLamp && !(lamp?.enabled && lamp.expiresAt > time);
        const remaining = active ? unit.readyAt - time : 0;
        const needStep = active && platform ? !!distance(position, destination) :
          occupied || distance(position, destination) > spec.range;
        const stop = active && platform ? destination : sides[0];
        next = needStep && stop && nextPoint(layout, position, stop);
        walk.hidden = !next;
        walk.disabled = !!seated(state);
        install.hidden = !!active;
        install.disabled = !enough || !!seated(state) || needStep || !!missingFlag;
        if (action) {
          remove.hidden = action.hidden = !active;
          action.disabled = remaining > 0 || needStep || !!unlit || !!missingFlag || !!seated(state);
        }
        const mode = platform ? (unit?.enabled ? "已到对岸" : "在起点") : unit?.enabled ? "已开启" : "已关闭";
        status.textContent = active ? mode + " · 位置 " + unit.position.join(" / ") + " · 剩余 " + (unit.expiresAt - time) + " 秒" :
          (unit ? "已过期 · " : "") + "放置消耗 " + items(spec.cost);
        note.textContent = seated(state) ? "请先站起或离车。" : missingFlag ? "请先激活场景标记 #" + spec.requiresFlag + "。" :
          !active && !enough ? "材料不足。" : unlit ? "请先点亮" + (specs[spec.requiresLamp]?.name || "提灯 #" + spec.requiresLamp) + "。" :
          needStep ? active && platform ? "请到 " + destination.join(" / ") + " 登台。" :
          occupied ? "请移出设备占用范围。" : "请靠近至 " + spec.range + " 格内。" :
          remaining > 0 ? "还需 " + remaining + " 秒" : "";
      });
      const card = row(title, ...controls);
      card.id = "device-" + id;
      card.tabIndex = -1;
      box.append(card);
    }
    return box;
  }

  function sceneBargains(state, layout, updates) {
    const {sceneId, position, flags} = state.scene;
    const offers = entries(catalog.bargains).filter(([, spec]) => spec.sceneId === sceneId);
    if (!offers.length) return null;
    const records = state.bargains?.records || {};
    const box = make("details", "route-planner", make("summary", "", "商贩议价"));
    box.id = "bargains";
    box.open = !!$(box.id)?.open || offers.some(([id]) => id === journey.showBargain);
    if (box.open) delete journey.showBargain;
    box.append(small("每次出价都要比上一次高。商贩接受后立即扣款并交货，每笔交易只能完成一次。"));
    for (const [id, spec] of offers) {
      const record = records[id], name = spec.name;
      const add = (...children) => {
        const card = row(...children);
        card.id = "bargain-" + id;
        card.tabIndex = -1;
        box.append(card);
      };
      const title = info(spec.merchant + " · " + name, "位置 " + spec.position.join(" / ") + " · 交易范围 " + spec.range + " 格");
      if (record?.status === "complete") {
        title.append(small("已支付 #" + record.currencyId + " × " + record.paid + " · 获得 " + items(record.items)));
        add(title, tag("已成交"));
        continue;
      }
      const balance = state.inventory[spec.currencyId] || 0;
      const missing = spec.requiresBargain && records[spec.requiresBargain]?.status !== "complete";
      const locked = missing ? "请先买下" + (catalog.bargains[spec.requiresBargain]?.name || "商品 #" + spec.requiresBargain) + "。" :
        spec.requiresFlag && !flags?.[spec.requiresFlag] ? "请先激活场景标记 #" + spec.requiresFlag + "。" : "";
      title.append(small("获得 " + items(spec.items) + " · 持有 #" + spec.currencyId + " × " + balance));
      const far = distance(position, spec.position) > spec.range;
      const next = far && nextPoint(layout, position, spec.position);
      const walk = button("靠近" + spec.merchant, () =>
        explore("scene.move", {position: next}, "已向商贩移动", box.id), "quiet");
      walk.hidden = !next || !!locked;
      walk.disabled = !!seated(state) || !!state.hazards?.active;
      const status = text(""), note = small("");
      title.append(status, note);
      const price = integerField(name + "出价", 1, 1, spec.ask);
      const submit = button("向" + spec.merchant + "出价", () => {
        update();
        if (submit.disabled || !price.reportValidity()) return;
        const bid = price.valueAsNumber;
        if (!confirm("向" + spec.merchant + "出价 #" + spec.currencyId + " × " + bid + " 吗？如果成交，会立即扣款并获得 " +
            items(spec.items) + "。")) return;
        return explore("bargains.offer", {bargainId: +id, price: bid, version: spec.version},
          "已提交出价", "bargain-" + id);
      });
      const stale = record?.version !== spec.version ||
        (record?.terms && JSON.stringify(record.terms) !== JSON.stringify(spec));
      if (record?.status === "counter" && record.expiresAt > now()) price.value = String(record.lastOffer + 1);
      function update() {
        const time = now();
        const counter = record?.status === "counter" && record.expiresAt > time;
        const rest = counter ? 0 : (record?.readyAt || 0) - time;
        const current = counter ? record.quote : spec.ask;
        const minimum = counter ? record.lastOffer + 1 : 1;
        price.min = String(minimum);
        price.max = String(Math.min(current, balance));
        status.textContent = rest > 0 ? "本轮已结束，" + rest + " 秒后可重新议价。" :
          "要价 #" + spec.currencyId + " × " + current +
          " · 剩余 " + (spec.attempts - (counter ? record.round : 0)) + " 次出价" +
          (counter ? " · 上次出价 " + record.lastOffer + " · 心情 " + record.mood + " / 100 · 剩余 " +
            (record.expiresAt - time) + " 秒" : " · 限时 " + spec.seconds + " 秒");
        const block = locked || (seated(state) ? "请先站起或离车。" : state.hazards?.active ? "请先离开水域或复活。" :
          rest > 0 ? "冷却后会重置报价和机会。" :
          counter && stale ? "商贩调整了交易条件，请在 " + when(record.readyAt) + " 后重新出价。" :
          far ? "请先靠近商贩。" :
          balance < minimum ? "持有的交易物品不足。" : "");
        note.textContent = block || "本次可出价 " + minimum + " 至 " + price.max + "。";
        price.disabled = submit.disabled = !!block;
      }
      updates.push(update);
      add(title, walk, label("出价 #" + spec.currencyId, price), submit);
    }
    return box;
  }

  function sceneMap(state) {
    const scenes = catalog.scenes;
    const live = state.scene;
    if (!journey.scene && live) journey.scene = String(live.sceneId);
    const scene = adventurePicker("scene", "选择场景", entries(scenes).map(([id, layout]) =>
      [id, layout.name + (live?.sceneId === +id ? " · 所在地" : layout.gateOnly ? " · 需通行" : "")]),
      () => { journey.point = ""; });
    const layout = scenes[scene.value];
    const entered = live?.sceneId === +scene.value;
    const pos = entered ? live.position : layout.spawn;
    const icons = {switch: "refresh", gate: "arrow", chest: "inventory", npc: "friends"};
    const entities = entries(layout.entities);
    const permanent = entities.filter(([, entity]) => !entity.storyRole);
    const points = entities.filter(([, {storyRole}]) => {
      if (!storyRole) return true;
      const record = state.stories?.[storyRole.storyId];
      return record?.stageId === storyRole.stageId && record.completedAt == null;
    }).map(([id, entity]) =>
      ({...entity, key: "e" + id, entityId: +id, symbol: icons[entity.kind]}));
    for (const [i, zone] of (layout.zones || []).entries()) {
      if (!points.some(p => !distance(p.position, zone.position))) {
        points.push({key: "z" + i, position: zone.position, name: "探索区域 " + (i + 1), symbol: "star"});
      }
    }
    points.push({key: "spawn", position: layout.spawn, name: "出发点", symbol: "team"});
    for (const [id, area] of entries(catalog.field)) {
      if (+scene.value === area.sceneId) {
        points.push({key: "f" + id, position: area.anchor, name: area.name, symbol: "swords", fieldId: id});
      }
    }
    const pick = adventurePicker("point", "选择地标", points.map(p => [p.key, p.name]));
    const target = points.find(point => point.key === pick.value);
    const saved = live?.entities[target.entityId];
    const phase = saved?.state || target.initialState;
    const phaseName = new Map([["idle", "未启动"], ["running", "运转中"], ["ready", "就绪"], ["open", "已打开"],
      ["submerged", "水下"], ["floating", "已浮起"], ["closed", "关闭"], ["waiting", "等待中"], ["greeted", "已问候"],
      ["east", "照向东堤"], ["west", "照向西堤"]]);
    const meters = distance(pos, target.position);
    const map = div("map-pane", chart(points, pos, target, entered),
      div("tools legend", small((entered ? "当前位置" : "出发点") + "  " + pos.join(" / ")),
        small("单步上限 " + layout.maxStep)));
    const side = div("map-actions", label("探索地标", pick));
    const details = ["距离 " + Number(meters.toFixed(1))];
    if (target.range) details.push("交互范围 " + target.range);
    if (phase) details.push(phaseName.get(phase) || phase);
    side.append(text(details.join(" · ")));
    const visited = Number(!!live?.visited?.[scene.value] || entered);
    const explored = permanent.filter(([id]) => live?.entities[id]?.usedAt != null).length;
    const container = make("section", "panel", div("scene-heading", make("h2", "", entered ? "当前场景" : "场景预览"), scene,
      tag("探索 " + (visited + explored) + " / " + (permanent.length + 1))));
    const updates = [];
    if (!entered) {
      if (layout.gateOnly) {
        const route = entries(scenes).find(([, def]) => Object.values(def.entities).some(e => e.destination === +scene.value));
        if (route) {
          const gate = entries(route[1].entities).find(([, e]) => e.destination === +scene.value);
          side.append(text("从「" + route[1].name + "」的" + gate[1].name + "进入。"),
            button("查看入口", () => navigateAdventure({scene: route[0], point: "e" + gate[0]})));
        }
      } else if (!unlocked(state, layout)) side.append(tag("需要先探索其他地点"));
      else side.append(button("进入场景", () => enterScene({mode: "map", scene: scene.value}), "primary"));
    } else {
      const used = target.once && saved?.usedAt != null;
      const locked = !unlocked(state, target) || (target.requiresState && target.requiresState !== phase);
      const canReach = meters <= (target.range || 0);
      const role = target.storyRole;
      const actor = role && {entityId: target.entityId, storyId: role.storyId, stageId: role.stageId};
      if (target.fieldId && meters <= catalog.field[target.fieldId].enterRange) {
        side.append(button("查看实时遭遇", () => navigateAdventure({mode: "field", field: target.fieldId})));
      } else if (role && saved?.spawnedAt == null && !used) {
        if (locked) side.append(small("请先完成剧情所需条件。"));
        else if (!canReach) side.append(small("请先靠近剧情目标。"));
        else side.append(button("召入" + target.name, () => explore("scene.spawn", actor, "剧情目标已出现"), "primary"));
      } else if (used) side.append(tag("已探索"));
      else if (target.entityId && canReach && !locked && target.options) {
        for (const [key, option] of entries(target.options)) {
          const choose = button(option.name, () => explore("scene.choose", {entityId: target.entityId, optionId: +key}, "场景选择已保存"));
          const available = unlocked(state, option) && (!option.requiresState || option.requiresState === phase);
          updates.push(() => {
            const wait = (saved?.readyAt || 0) - now();
            choose.disabled = !available || wait > 0;
            choose.textContent = option.name + (!available ? " · 未解锁" : wait > 0 ? " · " + wait + " 秒" : "");
          });
          side.append(choose);
        }
      } else if (target.entityId && canReach && !locked) {
        const verb = {switch: "启动", chest: "打开", gate: "乘坐", npc: "交谈 · "}[target.kind];
        const interact = button(verb + target.name, async () => {
          await explore("scene.interact", {entityId: target.entityId}, target.kind === "chest" ? "宝箱奖励已入包" : "交互完成");
          if (target.destination) navigateAdventure({scene: String(player.state.scene.sceneId), point: ""});
        }, "primary");
        if (target.destination) side.append(small("通往" + scenes[target.destination].name));
        if (saved?.readyAt) updates.push(() => {
          const left = saved.readyAt - now();
          interact.disabled = left > 0;
          interact.textContent = left > 0 ? "冷却 " + left + " 秒" : verb + target.name;
        });
        side.append(interact);
      } else if (locked) side.append(small("尚未解锁，请靠近目标或先探索其他地标。"));
      if (role && saved?.spawnedAt != null && !used) {
        side.append(button("移出" + target.name, () => explore("scene.despawn", actor, "剧情目标已移出，可重新召入"), "quiet"));
      }
      if (meters > 0 && seated(state)) {
        side.append(small("请在场景设施中站起或离车后再步行。"));
      } else if (meters > 0) {
        const position = nextPoint(layout, pos, target.position);
        if (position) side.append(button("靠近" + target.name, () =>
          explore("scene.move", {position}, "已移动至 " + position.join(" / ")), canReach && !locked ? "quiet" : "primary"));
      } else if (!target.entityId) side.append(tag("已到达"));
    }
    container.append(div("map-layout", map, side));
    const facilities = entered && sceneFacilities(state, layout, updates);
    if (facilities) container.append(facilities);
    const transit = entered && transitPanel(state, layout, updates);
    if (transit) container.append(transit);
    const hazards = entered && hazardGuide(state, layout, updates);
    if (hazards) container.append(hazards);
    const devices = entered && sceneDevices(state, layout, updates);
    if (devices) container.append(devices);
    const lanterns = entered && iceLanterns(state, layout, updates);
    if (lanterns) container.append(lanterns);
    const station = entered && signals(state, layout, updates);
    if (station) container.append(station);
    const bargains = entered && sceneBargains(state, layout, updates);
    if (bargains) container.append(bargains);
    const timers = entries(live?.timers);
    if (timers.length) {
      const countdown = text("");
      const tick = button("更新机关", () => explore("scene.tick", {}, "机关状态已更新"));
      updates.push(() => {
        const due = Math.min(...timers.map(([, timer]) => timer.dueAt)) - now();
        countdown.textContent = due > 0 ? "机关运转中 · " + due + " 秒后可更新" : "机关已到时，更新后查看变化。";
        tick.disabled = due > 0;
      });
      container.append(div("scene-clock", icon("refresh"), countdown, tick));
    }
    if (updates.length) {
      const update = () => updates.forEach(fn => fn());
      update();
      queueTimer = setInterval(update, 1000);
    }
    if (entered) {
      for (const zone of layout.zones || []) {
        if (!zone.regionId) continue;
        const record = live.regions?.[zone.regionId];
        const progress = "区域 #" + zone.regionId + " · 到访 " + (record?.visits || 0) + " / " + zone.target;
        const detail = record?.inside ? "离开后再返回，可增加到访次数。" : "中心 " + zone.position.join(" / ") + " · 半径 " + zone.range;
        const dest = points.find(p => !distance(p.position, zone.position));
        container.append(row(info(progress, record?.completedAt != null ? "已完成区域探索。" : detail),
          button("定位区域 #" + zone.regionId, () => navigateAdventure({point: dest.key}, "pick-point"), "quiet")));
      }
      container.append(routePlanner(state, layout));
    }
    const project = state.civic?.[scene.value]?.definition || catalog.civic?.[scene.value];
    if (project) container.append(civic(state, +scene.value, project, entered));
    return container;
  }

  function civic(state, cityId, project, entered) {
    const saved = state.civic?.[cityId] || {};
    const done = saved.stage || 0, paid = saved.paid || 0, level = saved.level || 0;
    const stage = project.stages[done + 1];
    const seen = entered || state.scene?.visited?.[cityId];
    const points = project.entityIds || [];
    const used = points.filter(id => state.scene?.entities?.[id]?.usedAt != null).length;
    const percent = Math.floor(100 * ((seen ? 1 : 0) + used) / (1 + points.length));
    const body = div("stack", text("区域探索 " + percent + "% · 声望 " + (saved.exp || 0) + " · 等级 " + level));
    const title = project.name + " · 建设 " + done + " / " + entries(project.stages).length;
    const pane = make("details", "route-planner", make("summary", "", title), body);
    pane.id = "civic-" + cityId;
    pane.open = $(pane.id)?.open || false;
    const act = async (action, args, message) => {
      await change("civic." + action, {cityId, ...args}, message);
      $(pane.id)?.querySelector("summary").focus({preventScroll: true});
    };
    if (!stage) body.append(tag("建设已全部完成"));
    else if (!entered) body.append(text("请进入本场景后提交建设材料。"));
    else if (stage.requiresQuest && state.world?.quests?.[stage.requiresQuest]?.completedAt == null) {
      body.append(text("请先完成任务 #" + stage.requiresQuest + "。"));
    } else {
      const owned = state.inventory[project.itemId] || 0;
      const limit = Math.min(owned, stage.amount - paid);
      const count = integerField("提交数量", 1, 1, Math.max(1, limit));
      const details = info("第 " + (done + 1) + " 阶段 · 物品 #" + project.itemId,
        "已提交 " + paid + " / " + stage.amount + " · 持有 " + owned + " · 完工后声望 +" + stage.exp);
      const submit = button("提交材料", () => {
        if (!count.reportValidity()) return;
        if (confirm("确定提交 " + count.value + " 件物品 #" + project.itemId + " 用于建设吗？")) {
          return act("offer", {count: count.valueAsNumber}, "已提交建设材料");
        }
      });
      body.append(limit ? row(details, label("提交数量", count), submit) : row(details, tag("材料不足")));
    }
    const grants = div("");
    const reward = (kind, id, label, definition, eligible, title) => {
      const taken = saved.claimed?.[kind]?.[id] != null;
      const exp = ["quest", "explore"].includes(kind) ? " · 声望 +" + definition.exp : "";
      const claim = button("领取" + label + " #" + id, () =>
        act("claim", {kind, id: +id}, "建设与声望奖励已领取"));
      grants.append(row(info(title, items(definition.rewards) + exp),
        taken ? tag("已领取") : !seen ? tag("需先到访") : eligible ? claim : tag("未达成")));
    };
    for (const [id, def] of entries(project.stages)) reward("stage", id, "建设", def, done >= +id, "完成第 " + id + " 阶段");
    for (const [id, def] of entries(project.levels)) reward("level", id, "声望", def, level >= +id, "声望达到 " + def.threshold);
    for (const [id, def] of entries(project.quests)) reward("quest", id, "地区任务", def,
      state.world?.quests?.[id]?.completedAt != null, "完成任务 #" + id);
    for (const [id, def] of entries(project.explore)) reward("explore", id, "探索", def, percent >= def.percent,
      "探索达到 " + def.percent + "%");
    body.append(grants);
    return pane;
  }

  const skills = {
    basic: ["普攻", "单体攻击"], flare: ["火花", "强化攻击 · 灼烧"],
    mend: ["疗愈", "恢复全队生命"], guard: ["格挡", "本回合减伤"]
  };

  const enemyMoves = {slam: "重砸", sweep: "横扫", siphon: "汲取", shell: "甲壳", strike: "普通攻击"};

  function telegraph(intent, target) {
    const {kind, turn, phase, answer} = intent;
    const head = make("strong", "", "阶段 " + phase + " · 第 " + turn + " 回合 · " + enemyMoves[kind]);
    const hint = {
      slam: "将造成双倍伤害。使用格挡可反伤并化解重砸。",
      sweep: "将攻击全队。对该目标使用火花可打断。",
      siphon: "将汲取生命比例最低的成员。使用疗愈可阻止。",
      shell: "甲壳会削弱强化攻击。对该目标使用普攻可破壳并阻止反击。",
      strike: "将进行普通攻击。"
    };
    const note = div("enemy-intent", head, small(hint[kind]));
    note.id = "intent-" + target;
    if (answer) note.dataset.answer = answer;
    return note;
  }

  function battleUnits(fight, side, selected, choose, party) {
    const allies = side === "members";
    const group = div("formation " + side, make("h3", "", allies ? "我方队员" : "敌方目标"));
    for (const [index, unit] of fight[side].entries()) {
      const key = allies ? unit.avatarId : index + 1;
      const name = !allies ? key + " · " + unit.name : party ? "UID " + key : "角色 #" + key;
      const bar = make("progress");
      bar.max = unit.maxHp;
      bar.value = unit.hp;
      bar.setAttribute("aria-label", name + " 生命");
      const stats = make("span", "unit-hp", unit.hp + " / " + unit.maxHp);
      const card = div("unit-info", div("split", make("strong", "", name), stats), bar);
      const notes = ["攻 " + unit.attack, "防 " + unit.defense];
      if (unit.burn) notes.push("灼烧 " + unit.burn + " 回合");
      if (unit.chargeEvery && !((fight.turn + 1) % unit.chargeEvery)) notes.push("本回合蓄力");
      card.append(small(unit.hp ? notes.join(" · ") : "已倒下"));
      const intent = !allies && unit.hp && unit.intent ? telegraph(unit.intent, key) : null;
      if (intent) card.append(intent);
      if (choose) {
        const pick = button(card, () => choose(key), "unit");
        pick.setAttribute("aria-label", (allies ? "选择队员 " : "选择目标 ") + name);
        if (intent) pick.setAttribute("aria-describedby", intent.id);
        pick.setAttribute("aria-pressed", String(key === selected));
        pick.disabled = !unit.hp;
        pick.id = side + "-" + key;
        group.append(pick);
      } else group.append(div(key === selected ? "unit current" : "unit", card));
    }
    return group;
  }

  function battleLog(fight) {
    const log = make("details", "battle-log", make("summary", "", "回合记录 · 最近 " + fight.log.length + " 条"));
    for (const event of [...fight.log].reverse()) {
      const {kind, enemy, avatarId, amount} = event;
      const actor = "#" + avatarId, foe = "敌 " + enemy;
      let line;
      if (kind === "mend") line = actor + " 恢复 " + amount;
      else if (kind === "guard") line = actor + " 格挡";
      else if (kind === "burn") line = foe + " 灼烧 −" + amount;
      else if (kind === "parry") line = actor + " 格挡反伤 → " + foe + " −" + amount;
      else if (kind === "stop") line = actor + " 打断 " + foe;
      else if (kind === "restore") line = foe + " 汲取恢复 " + amount;
      else if (enemyMoves[kind]) line = foe + " " + enemyMoves[kind] + " → " + actor + " −" + amount;
      else if (kind === "counter" || kind === "charge") line = foe + (kind === "charge" ? " 蓄力攻击 " : " 反击 ") + actor + " −" + amount;
      else line = actor + " " + skills[kind]?.[0] + " → " + foe + " −" + amount;
      log.append(text("第 " + event.turn + " 回合 · " + line));
    }
    return log;
  }

  function battleSkills(actor, choose, allowed) {
    const keys = entries(skills).filter(([key]) => !allowed || allowed.includes(key));
    return div("skill-bar", ...keys.map(([key, [name, detail]]) => {
      const left = actor.cooldowns[key];
      const control = button(make("strong", "", name), () => choose(key), key === "basic" ? "primary" : "");
      control.append(small(left ? "冷却 " + left + " 回合" : detail));
      control.disabled = !!left;
      control.id = "skill-" + key;
      return control;
    }));
  }

  function fightPanel(fight, title, domain = "combat") {
    const actor = fight.members.find(m => m.avatarId === journey.actor && m.hp) || fight.members.find(m => m.hp);
    const target = fight.enemies[journey.target - 1]?.hp ? journey.target : fight.enemies.findIndex(m => m.hp) + 1;
    const trial = domain === "trials" && player.state.trials.active;
    const retreat = button(domain === "challenge" ? "终止连战" : trial ? "退出角色试炼" : "撤退", () => {
      if (trial) {
        if (confirm("确定退出试炼吗？入场次数不会返还。")) return explore("trials.exit", {}, "已退出试炼");
        return;
      }
      if (domain === "challenge") {
        if (confirm("确定结束连战并放弃本次进度吗？")) return explore("challenge.terminate", {}, "已终止连战");
        return;
      }
      if (confirm("撤退会结束当前战斗，且无法获得奖励。确定撤退吗？")) {
        return explore(domain + ".retreat", {}, "已撤退");
      }
    }, "danger");
    const header = div("split", info(title, "第 " + fight.wave + " / " + fight.waves.length +
      " 波 · 第 " + (fight.turn + 1) + " / " + fight.turnLimit + " 回合"), retreat);
    const command = async skill => {
      const args = trial ? {skill} : {avatarId: actor.avatarId, skill};
      if (skill === "basic" || skill === "flare") args.target = target;
      await change(domain + ".turn", args, "已结算第 " + (fight.turn + 1) + " 回合");
      const saved = player.state[domain];
      const active = domain === "combat" ? saved.active : trial ? saved.active?.fight :
        saved.active?.phase === "fighting" ? saved.active.fight : null;
      if (!active) {
        if (trial) return adventureFocus("journey-view");
        if (domain === "challenge" && saved.active) {
          message(saved.active.phase === "defeat" ? "本轮失败" : "已通过本轮，请继续下一轮");
        } else message(saved.active ? "已完成本关，请继续下一关" : saved.last.result === "win" ? "战斗胜利" : "本次挑战失败");
        adventureFocus("journey-view");
      } else {
        if (active.wave !== fight.wave) {
          journey.target = 0;
          render();
          message("已进入第 " + active.wave + " 波");
        }
        adventureFocus($("skill-" + skill).disabled ? "skill-basic" : "skill-" + skill);
      }
    };
    const team = battleUnits(fight, "members", actor.avatarId, actor => navigateAdventure({actor}, "members-" + actor));
    const foes = battleUnits(fight, "enemies", target, target => navigateAdventure({target}, "enemies-" + target));
    const pane = make("section", "panel stack", header, div("formations", team, foes),
      div("battle-command", text("角色 #" + actor.avatarId + " 行动 · 攻击目标 " + target + " 号"),
        battleSkills(actor, command, trial?.skills)));
    if (fight.log.length) pane.append(battleLog(fight));
    return pane;
  }

  function battle(state) {
    const table = catalog.combat?.encounters || {};
    const {active, last, records = {}} = state.combat || {};
    const title = id => table[id]?.name || "关卡 #" + id;
    if (active) {
      journey.encounter = String(active.encounterId);
      return fightPanel(active, title(active.encounterId));
    }
    const pane = make("section", "panel stack");
    if (last) {
      const outcome = {win: "战斗胜利", defeat: "挑战失败", retreat: "已撤退"}[last.result];
      const summary = div("battle-result", make("h3", "", outcome + " · " + title(last.encounterId)),
        text("第 " + last.wave + " 波 · 共 " + last.turn + " 回合"));
      if (items(last.rewards) && !records[last.encounterId]?.pendingRewards) {
        summary.append(text("已获得 " + items(last.rewards)));
      }
      if (last.log.length) summary.append(battleLog(last));
      pane.append(summary);
    }
    for (const [key, record] of entries(records)) {
      if (!record.pendingRewards) continue;
      pane.append(row(info(title(key) + " · 战利品待领", items(record.pendingRewards)), button("补领 #" + key, () =>
        explore("combat.claim", {encounterId: +key}, "战利品已入包"))));
    }
    if (!entries(table).length) {
      pane.append(hint("本服暂未开放挑战。"));
      return pane;
    }
    const pick = adventurePicker("encounter", "选择关卡", entries(table).map(([id, def]) => [id, def.name]));
    const encounter = table[pick.value], record = records[pick.value];
    const world = state.world || {};
    const choices = entries(world.avatars).map(([id, avatar]) => [id, "角色 #" + id + " · 等级 " + (avatar.level || 1)]);
    const members = world.teams?.[world.activeTeamId]?.avatarIds || [];
    if (members.length) choices.unshift(["", "当前队伍 · " + members.map(id => "#" + id).join("、")]);
    const party = adventurePicker("party", "出战阵容", choices);
    const controls = div("battle-setup", label("选择关卡", pick), label("出战阵容", party));
    const preview = div("wave-list", make("h3", "", encounter.waves.length + " 波敌人 · 限 " + encounter.turnLimit + " 回合"));
    for (const [i, wave] of encounter.waves.entries()) {
      preview.append(div("wave", tag("第 " + (i + 1) + " 波"), text(wave.map(e => e.name + " (" + e.hp + ")").join("、"))));
    }
    if (record) preview.append(small("胜 " + record.wins + " · 败 " + record.defeats +
      (record.bestTurns ? " · 最快 " + record.bestTurns + " 回合" : "")));
    if (encounter.rewards) preview.append(text("通关奖励　" + items(encounter.rewards)));
    if (!record?.wins && encounter.firstRewards) preview.append(text("首胜额外　" + items(encounter.firstRewards)));
    pane.append(controls, preview);
    if (!choices.length) pane.append(hint("获得角色后即可出战。"));
    else if (state.profile.level < encounter.minLevel) pane.append(tag("玩家等级 " + encounter.minLevel + " 开放"));
    else if (record?.pendingRewards) pane.append(small("请先补领战利品。"));
    else pane.append(button("开始战斗", () => {
      const args = {encounterId: +pick.value};
      if (party.value) args.avatarId = +party.value;
      journey.actor = journey.target = 0;
      return explore("combat.start", args, "战斗开始");
    }, "primary"));
    return pane;
  }

  // Ticks are versioned writes. Keep them in the foreground action queue and
  // stop after a conflict or an ambiguous response until the player refreshes.
  function scheduleField() {
    clearTimeout(fieldTimer);
    if (!token || busy || fieldPaused || document.hidden || page !== "adventure" ||
        journey.mode !== "field" || !player.state.field?.active) return;
    fieldTimer = setTimeout(() => {
      if (!document.hidden) perform(() => fieldAction("tick"));
    }, 1400);
  }

  async function fieldAction(command, args = {}) {
    const focus = document.activeElement.id;
    try {
      record(await request("/api/v1/actions", "POST", {action: "field." + command, args}, etag));
    } catch (error) {
      if (command === "tick" || !error.status || error.status === 409 || error.status >= 500) {
        fieldPaused = true;
        if ($("field-status")) $("field-status").textContent = "自动同步已暂停，请刷新核对存档。";
      }
      throw error;
    }
    fieldPaused = false;
    render();
    if (!player.state.field.active || command === "start") adventureFocus("journey-view");
    else if (focus) $(focus)?.focus({preventScroll: true});
  }

  const schools = {ember: "灼热", frost: "霜冻", stone: "石盾"};
  const pulseSummary = pulse => text("角色 #" + pulse.avatarId + " · " + schools[pulse.school] +
    "脉冲命中 " + pulse.hits + " 个目标 · 伤害 " + pulse.damage + " · 连锁 " + pulse.reactions + " 次");

  function attunementPanel(state, roster) {
    const stations = entries(catalog.resonance);
    const leader = state.world?.activeAvatarId;
    if (!stations.length || !leader) return null;
    const box = make("details", "route-planner", make("summary", "", "灯台共鸣与队伍"));
    box.id = "field-resonance";
    box.open = !!$(box.id)?.open;
    box.append(small("在灯台范围内为当前角色选择一种属性。灼热与霜冻交替命中同一目标可触发连锁。霜冻延缓敌人行动，石盾能抵挡伤害。"));
    for (const id of roster) {
      const saved = state.resonance?.attuned?.[id];
      const school = catalog.resonance[saved?.areaId]?.school === saved?.school && schools[saved?.school];
      box.append(row(info("角色 #" + id, school || "未共鸣"), id === leader ? tag("当前角色") :
        button("切换当前角色 #" + id, () => explore("team.switch", {avatarId: id}, "已切换当前角色", box.id))));
    }
    const pick = adventurePicker("station", "共鸣灯台", stations.map(([id, def]) =>
      [id, def.name + " · " + schools[def.school]]));
    const spec = catalog.resonance[pick.value], scene = String(spec.sceneId);
    const current = state.resonance?.attuned?.[leader];
    const action = button("为角色 #" + leader + " 共鸣" + schools[spec.school], () =>
      explore("resonance.attune", {areaId: +pick.value, sceneId: spec.sceneId}, "已更换共鸣属性", box.id));
    const reason = seated(state) ? "请先站起或离车。" : state.hazards?.active ? "请先脱离危险。" :
      current?.areaId === +pick.value && current.school === spec.school ? "当前角色已在此共鸣。" :
      state.scene?.sceneId !== spec.sceneId ? "请先进入对应场景。" :
      distance(state.scene.position, spec.position) > spec.range ? "请先靠近灯台。" : "";
    action.disabled = !!reason;
    const place = info(spec.name + " · " + catalog.scenes[scene].name,
      "位置 " + spec.position.join(" / ") + " · 范围 " + spec.range + " 格");
    if (reason) place.append(small(reason));
    box.append(label("共鸣灯台", pick), row(place, action, button("查看灯台所在场景", () =>
      navigateAdventure({mode: "map", scene}), "quiet")));
    return box;
  }

  function fieldParty(fight, health, bar, updates, enemies) {
    const party = fight.party;
    const active = fight.attunements?.[fight.member.avatarId];
    if (active) {
      const action = button(make("strong", "", schools[active.school] + "脉冲"), () => fieldAction("pulse"));
      action.id = "field-pulse";
      const detail = small(""), shield = text("");
      action.append(detail);
      bar.append(action);
      health.append(shield);
      const close = active.school === "stone" || enemies.some(enemy => distance(fight.position, enemy.position) <= 3);
      updates.push(t => {
        const left = Math.max(fight.skillAt, active.readyAt) - t;
        action.disabled = left > 0 || !close;
        detail.textContent = left > 0 ? "冷却 " + left + " 秒" : close ? "半径 3 格" : "需靠近目标";
        shield.hidden = !active.shield || active.shieldUntil <= t;
        if (!shield.hidden) shield.textContent = "护盾 " + active.shield + " · 剩余 " + (active.shieldUntil - t) + " 秒";
      });
    }
    if (fight.lastPulse) health.append(pulseSummary(fight.lastPulse));
    if (!party) return;
    if (party.lastSwitch?.auto) health.append(tag("角色 #" + party.lastSwitch.from + " 倒地，已自动换人"));
    const bench = div("tools");
    for (const id of party.order) {
      const member = party.bench[id];
      if (!member) continue;
      const school = schools[fight.attunements?.[id]?.school];
      const title = "换上 #" + id + (school ? " · " + school : "");
      const swap = button(title, () => fieldAction("switch", {avatarId: id}));
      swap.id = "field-switch-" + id;
      swap.setAttribute("aria-label", title);
      const detail = small("");
      const wait = fight.attunements?.[id]?.readyAt;
      updates.push(t => {
        const left = party.nextSwitchAt - t;
        swap.disabled = !member.hp || left > 0;
        detail.textContent = !member.hp ? "已倒地" : "生命 " + member.hp + " / " + member.maxHp +
          (left > 0 ? " · " + left + " 秒后可换" : wait > t ? " · 脉冲冷却 " + (wait - t) + " 秒" : "");
      });
      const card = div("stack", swap, detail);
      bench.append(card);
    }
    health.append(bench);
  }

  function field(state) {
    const areas = catalog.field || {};
    const {active, last, records = {}} = state.field || {};
    if (active) {
      journey.field = String(active.id);
      return fieldFight(active);
    }
    const pane = make("section", "panel stack");
    if (last) {
      const outcome = {win: "遭遇胜利", defeat: "挑战失败", retreat: "已撤退", timeout: "时间已到"}[last.result];
      const summary = div("battle-result", make("h3", "", outcome + " · " + last.name), text("用时 " + last.seconds + " 秒"));
      if (last.lastProjectile) summary.append(projectileResult(last.lastProjectile));
      if (last.lastPulse) summary.append(pulseSummary(last.lastPulse));
      if (last.members) summary.append(small("出战成员 " + last.members.map(id => "#" + id).join("、") +
        " · 结算角色 #" + last.finisher + " · 累计连锁 " + (last.reactions || 0) + " 次"));
      if (items(last.rewards) && !records[last.id]?.pendingRewards) summary.append(text("已获得 " + items(last.rewards)));
      pane.append(summary);
    }
    for (const [id, record] of entries(records)) {
      if (record.pendingRewards) pane.append(row(info("遭遇 #" + id + " · 战利品待领", items(record.pendingRewards)),
        button("补领遭遇 #" + id, () => fieldAction("claim", {fieldId: +id}))));
    }
    if (!entries(areas).length) return pane;
    const pick = adventurePicker("field", "遭遇地点", entries(areas).map(([id, def]) => [id, def.name]));
    const area = areas[pick.value], record = records[pick.value];
    const scene = String(area.sceneId);
    const avatars = entries(state.world?.avatars).map(([id]) => [id, "角色 #" + id]);
    const member = adventurePicker("fieldMember", "出战角色", avatars);
    pane.append(div("battle-setup", label("遭遇地点", pick), label("出战角色", member)),
      info(area.name + " · 限时 " + area.durationSeconds + " 秒", catalog.scenes[scene].name +
        " · 中心 " + area.anchor.join(" / ") + " · 范围 " + area.enterRange),
      text("对手　" + area.enemies.map(e => e.name + " (" + e.hp + ")").join("、")));
    if (record) pane.append(small("胜 " + record.wins + " · 败 " + record.defeats));
    if (area.rewards) pane.append(text("胜利奖励　" + items(area.rewards)));
    if (!record?.wins && area.firstRewards) pane.append(text("首胜额外　" + items(area.firstRewards)));
    pane.append(small("开始后按服务器时间结算，离开页面也会计时。在本页自动同步进度，避开预警格或使用防御。"));
    const leader = state.world?.activeAvatarId;
    const roster = state.world?.teams?.[state.world?.activeTeamId]?.avatarIds || [];
    const resonance = attunementPanel(state, roster);
    if (resonance) pane.append(resonance);
    const near = state.scene?.sceneId === area.sceneId && distance(state.scene.position, area.anchor) <= area.enterRange;
    if (!avatars.length) pane.append(hint("请先获得一名角色。"));
    else if (state.combat?.active) pane.append(button("继续当前战斗", () => navigateAdventure({mode: "battle"})));
    else if (state.tower?.active) pane.append(button("继续当前试炼", () => navigateAdventure({mode: "tower"})));
    else if (state.challenge?.active) pane.append(button("继续当前连战", () => navigateAdventure({mode: "challenge"})));
    else if (state.trials?.active) pane.append(button("继续角色试炼", () => navigateAdventure({mode: "trials"})));
    else if (seated(state)) pane.append(hint("请先站起或离车。"));
    else if (state.profile.level < area.minLevel) pane.append(tag("玩家等级 " + area.minLevel + " 开放"));
    else if (record?.pendingRewards) pane.append(hint("请先补领战利品。"));
    else if (!near) pane.append(button("定位遭遇地点", () => navigateAdventure({mode: "map", scene, point: "f" + pick.value})));
    else {
      const start = button("开始遭遇", () => {
        journey.fieldTarget = null;
        return fieldAction("start", {fieldId: +pick.value, avatarId: +member.value});
      }, "primary");
      const group = button("组队出战", () => {
        journey.fieldTarget = null;
        return fieldAction("start", {fieldId: +pick.value, avatarId: leader, party: true});
      });
      const update = () => {
        const left = (record?.availableAt || 0) - now();
        group.disabled = start.disabled = left > 0;
        start.textContent = left > 0 ? "冷却 " + left + " 秒" : "开始遭遇";
      };
      update();
      if (start.disabled) queueTimer = setInterval(update, 1000);
      pane.append(start);
      if (roster.includes(leader) && roster.length >= 2 && roster.length <= 4) {
        pane.append(row(info("当前队伍 · " + roster.map(id => "#" + id).join("、"),
          "角色 #" + leader + " 先上场。可切换队员，倒地后由存活队友接替。"), group));
      }
    }
    return pane;
  }

  const sameCell = (point, x, z) => point?.[0] === x && point[2] === z;
  const fieldWall = (fight, x, z) => (fight.obstacles || []).some(box =>
    x >= box.min[0] && x <= box.max[0] && z >= box.min[2] && z <= box.max[2]);

  const fieldSkills = [
    ["strike","近击","射程 2 格"], ["burst","爆发","射程 4 格"],
    ["guard","防御","减免伤害"], ["mend","恢复","回复生命"],
    ["bolt","发射","直线 6 格"], ["dash","突进","前进 2 格"]
  ];
  const fieldDirections = [["上",0,-1,"↑"], ["左",-1,0,"←"], ["下",0,1,"↓"], ["右",1,0,"→"]];
  const fieldArrow = direction => fieldDirections.find(([,x,z]) =>
    Math.sign(direction[0]) === x && Math.sign(direction[2]) === z)?.[3] || "↗";
  function projectileResult(p) {
    const label = {hit: "命中", blocked: "被阻挡", expired: "射程已尽"};
    return small("投射物 #" + p.id + " · " + label[p.outcome] + (p.entityId ? " #" + p.entityId : "") +
      (p.damage != null ? " · 伤害 " + p.damage : ""));
  }

  function fieldControls(fight, selected, updates) {
    const aim = div("field-moves", ...fieldDirections.map(([name, dx, dz]) => {
      const action = button("瞄准" + name + "方", () =>
        fieldAction("focus", {mode: fight.focus ? "update" : "enter", forward: [dx, 0, dz]}), "quiet");
      action.id = "field-focus-" + name;
      action.setAttribute("aria-pressed", String(sameCell(fight.focus, dx, dz)));
      return action;
    }));
    const details = make("details", "route-planner", make("summary", "", "瞄准与锁定" +
      (fight.focus ? " " + fieldArrow(fight.focus) : "") + (fight.lock ? " · 已锁定 #" + fight.lock : "")));
    details.id = "field-aim";
    details.open = !!$(details.id)?.open;
    const tools = div("tools");
    const add = (id, label, cmd, args) => {
      const action = button(label, () => fieldAction(cmd, args));
      action.id = "field-" + id;
      tools.append(action);
    };
    if (fight.focus) add("stop", "退出瞄准", "focus", {mode: "exit"});
    if (selected) {
      if (selected.entityId !== fight.lock) add("lock", "锁定所选目标", "lock", {target: selected.entityId});
      add("observe", "观察所选目标", "observe", {entityId: selected.entityId});
    }
    if (fight.lock) add("unlock", "取消锁定", "lock", {target: 0});
    details.append(div("stack", small("瞄准后仅攻击正前方 90° 内的敌人。手选目标优先，其次使用锁定目标。"),
      aim, tools, small("发射沿直线前进，突进沿瞄准方向移动两格。当前方有阻挡时请调整方向。")));
    const report = fight.observed?.[selected?.entityId];
    if (report) details.append(small("上次观察 · 生命 " + report.hp + " · 位置 " + report.position.join(" / ") +
      (report.alert ? " · 警戒中" : " · 未警戒")));
    const skills = make("details", "route-planner", make("summary", "", "装配技能"));
    skills.id = "field-loadout";
    skills.open = !!$(skills.id)?.open;
    const stamp = [fight.id, fight.startedAt, fight.rebindAt, ...(fight.abilities || [])].join("/");
    if (journey.loadoutStamp !== stamp) {
      journey.loadoutStamp = stamp;
      journey.fieldSkills = [...(fight.abilities || [])];
    }
    const chosen = journey.fieldSkills;
    const actions = div("tools");
    const save = button(fight.abilities ? "更换技能" : "确认装配", () =>
      fieldAction(fight.abilities ? "change" : "prepare", {abilities: chosen}), "primary");
    save.id = "field-equip";
    const update = time => {
      const left = (fight.rebindAt || 0) - time;
      save.disabled = !chosen.length || left > 0 || JSON.stringify(chosen) === JSON.stringify(fight.abilities);
      save.textContent = left > 0 ? "等待 " + left + " 秒" : fight.abilities ? "更换技能" : "确认装配";
      for (const [i, el] of [...actions.children].entries()) {
        el.disabled = !chosen.includes(i + 1) && chosen.length >= 4;
        el.setAttribute("aria-pressed", String(chosen.includes(i + 1)));
        el.textContent = (chosen.includes(i + 1) ? "✓ " : "") + fieldSkills[i][1];
      }
    };
    for (const [i, [, name]] of fieldSkills.entries()) {
      const toggle = button(name, () => {
        if (chosen.includes(i + 1)) chosen.splice(chosen.indexOf(i + 1), 1);
        else if (chosen.length < 4) chosen.push(i + 1);
        update(now());
      }, "quiet");
      toggle.id = "field-toggle-" + (i + 1);
      toggle.setAttribute("aria-label", "装配" + name);
      actions.append(toggle);
    }
    updates.push(update);
    skills.append(div("stack", small("选择 1 至 4 个技能。首次装配前可用全部技能，装配后仅可使用已选技能。"), actions, save));
    return div("stack", details, skills);
  }

  function fieldMap(fight, enemies, selected) {
    const grid = make("table", fight.radius >= 8 ? "field-map dense" : "field-map");
    grid.setAttribute("aria-label", "遭遇地图，向右 X 增加，向下 Z 增加");
    for (let z = -fight.radius; z <= fight.radius; z++) {
      const line = grid.insertRow();
      for (let x = -fight.radius; x <= fight.radius; x++) {
        const cell = line.insertCell();
        const enemy = enemies.find(e => sameCell(e.position, x, z));
        const danger = enemies.some(e => sameCell(e.aim, x, z));
        const hero = sameCell(fight.position, x, z);
        const wall = fieldWall(fight, x, z);
        const projectile = sameCell(fight.projectile?.position, x, z);
        const caption = hero ? "我方" : enemy ? enemy.name : wall ? "障碍" : projectile ? "投射物" : "空地";
        cell.setAttribute("aria-label", x + ", " + z + " " + caption + (danger ? " 预警" : ""));
        cell.className = hero ? "hero-cell" : enemy ? "enemy-cell" : wall ? "wall" : "";
        if (enemy && selected === enemy.entityId) cell.classList.add("selected");
        if (danger) cell.classList.add("warning");
        if (enemy) {
          const key = "field-cell-" + enemy.entityId;
          const pick = button(make("span", "", String(enemies.indexOf(enemy) + 1)), () =>
            navigateAdventure({fieldTarget: enemy.entityId}, key));
          pick.id = key;
          pick.setAttribute("aria-label", "地图选敌 · " + enemy.name + " " + x + ", " + z);
          pick.setAttribute("aria-pressed", String(selected === enemy.entityId));
          cell.append(pick);
        } else cell.append(make("span", "", hero ? "我" : projectile ? fieldArrow(fight.projectile.direction) : danger ? "!" : ""));
      }
    }
    return div("field-chart", grid, small("我 · 当前位置　数字 · 敌人　深灰 · 障碍　橙框 · 预警"));
  }

  function fieldFight(fight) {
    const enemies = fight.enemies.filter(enemy => enemy.hp > 0);
    const selected = enemies.find(e => e.entityId === journey.fieldTarget);
    const [x, , z] = fight.position;
    const xy = pos => "(" + pos[0] + ", " + pos[2] + ")";
    const updates = [];
    const timer = tag("");
    const status = small(fieldPaused ? "自动同步已暂停，请刷新核对存档。" : "自动同步中");
    status.id = "field-status";
    const retreat = button("撤离遭遇", () => {
      if (confirm("确定结束本次遭遇并放弃奖励吗？")) return fieldAction("retreat");
    }, "danger");
    retreat.id = "field-retreat";
    const manual = button("同步战况", () => fieldAction("tick"), "quiet");
    manual.id = "field-tick";
    const title = div("tools", make("h2", "", fight.name), timer, status, manual, retreat);
    const member = fight.member;
    const health = info("角色 #" + member.avatarId + " · 生命 " + member.hp + " / " + member.maxHp,
      "坐标 " + xy(fight.position) + " · 攻 " + member.attack + " · 防 " + member.defense);
    if (fight.projectile) {
      const p = fight.projectile;
      health.append(small("投射物 #" + p.id + " " + fieldArrow(p.direction) + " · " + xy(p.position) + " · 剩余 " + p.remaining + " 格"));
    } else if (fight.lastProjectile) health.append(projectileResult(fight.lastProjectile));
    const incoming = enemies.filter(e => sameCell(e.aim, x, z) && e.strikeAt);
    if (incoming.length) {
      const warning = make("strong", "field-warning");
      const hitAt = Math.min(...incoming.map(e => e.strikeAt));
      updates.push(t => { warning.textContent = "当前位置将在 " + Math.max(0, hitAt - t) + " 秒后受到攻击"; });
      health.append(warning);
    }
    const move = div("tools field-moves");
    for (const [name, dx, dz] of [["上",0,-1], ["左",-1,0], ["下",0,1], ["右",1,0]]) {
      const nx = x + dx, nz = z + dz;
      const blocked = Math.max(Math.abs(nx), Math.abs(nz)) > fight.radius || fieldWall(fight, nx, nz) ||
        enemies.some(e => sameCell(e.position, nx, nz));
      const step = button("向" + name, () => fieldAction("move", {position: [nx, 0, nz]}));
      step.id = "field-move-" + name;
      updates.push(t => { step.disabled = blocked || fight.moveAt > t; });
      move.append(step);
    }
    const options = div("formation enemies", make("h3", "", "攻击目标"));
    function pick(name, id) {
      const key = "field-target-" + id;
      const control = button(name, () => navigateAdventure({fieldTarget: id}, key), "unit");
      control.id = key;
      control.setAttribute("aria-pressed", String((selected?.entityId || 0) === id));
      options.append(control);
    }
    pick(fight.lock ? "使用锁定目标 #" + fight.lock : "自动选择最近目标", 0);
    for (const [index, enemy] of enemies.entries()) {
      const gap = Math.abs(x - enemy.position[0]) + Math.abs(z - enemy.position[2]);
      const card = div("unit-info", make("strong", "", index + 1 + " · " + enemy.name + "　" + enemy.hp + " / " + enemy.maxHp),
        small("坐标 " + xy(enemy.position) + " · 距离 " + gap + " 格"));
      if (enemy.mark && enemy.markedUntil) {
        const mark = small("");
        updates.push(t => {
          const left = enemy.markedUntil - t;
          mark.hidden = left <= 0;
          mark.textContent = " · " + schools[enemy.mark] + "标记 " + Math.max(0, left) + " 秒";
        });
        card.append(mark);
      }
      if (enemy.aim && enemy.strikeAt) {
        const warn = make("strong", "unit-hp");
        updates.push(t => {
          warn.textContent = "预警 " + xy(enemy.aim) + " · " + Math.max(0, enemy.strikeAt - t) + " 秒后攻击";
        });
        card.append(warn);
      }
      pick(card, enemy.entityId);
    }
    const bar = div("skill-bar");
    const controls = fieldControls(fight, selected, updates);
    const equipped = fight.abilities || fieldSkills.map((_, i) => i + 1);
    for (const id of equipped) {
      const [skill, name, desc] = fieldSkills[id - 1] || [];
      if (!skill || !(skill in fight.cooldowns)) continue;
      const args = {skill};
      if (selected && ["strike", "burst", "bolt"].includes(skill)) args.target = selected.entityId;
      const action = button(make("strong", "", name), () => fieldAction("skill", args), skill === "strike" ? "primary" : "");
      const detail = small(desc);
      action.append(detail);
      action.id = "field-" + skill;
      updates.push(t => {
        const left = Math.max(fight.skillAt || 0, fight.cooldowns?.[skill] || 0, skill === "dash" ? fight.moveAt : 0) - t;
        const reason = skill === "dash" && !fight.focus ? "请先瞄准" : skill === "bolt" && fight.projectile ? "飞行中" : "";
        action.disabled = left > 0 || !!reason || (skill === "mend" && member.hp === member.maxHp);
        detail.textContent = left > 0 ? "冷却 " + left + " 秒" : reason || desc;
      });
      bar.append(action);
    }
    fieldParty(fight, health, bar, updates, enemies);
    const update = () => {
      const t = now();
      timer.textContent = "剩余 " + Math.max(0, fight.deadline - t) + " 秒" + (fight.guardUntil > t ? " · 防御中" : "");
      updates.forEach(fn => fn(t));
    };
    update();
    queueTimer = setInterval(update, 250);
    const layout = div("field-layout", fieldMap(fight, enemies, selected?.entityId),
      div("stack field-controls", health, move, controls), options, bar);
    return make("section", "panel stack", title, layout,
      small("移动和技能可分别使用。攻击距离按横纵格数相加，障碍会挡住攻击。"));
  }

  function stopRoomPoll() {
    clearTimeout(roomTimer);
    polling?.abort();
    polling = null;
  }

  function canPoll() {
    return token && autoRooms && page === "dungeons" && !document.hidden && !busy && !composing;
  }

  function scheduleRoomPoll(immediate = false) {
    clearTimeout(roomTimer);
    if (!canPoll() || polling) return;
    const interval = rooms.room?.phase === "active" ? 1250 : 2500;
    roomTimer = setTimeout(pollRooms, pollDelay || (immediate ? 0 : interval));
  }

  function redrawRooms() {
    const focused = document.activeElement;
    const input = focused instanceof HTMLInputElement;
    const caret = input ? [focused.selectionStart, focused.selectionEnd, focused.selectionDirection] : null;
    const logOpen = document.querySelector(".battle-log")?.open;
    render();
    const log = document.querySelector(".battle-log");
    if (logOpen && log) log.open = true;
    if (focused.isConnected) return;
    const replacement = focused.id ? $(focused.id) :
      [...$("content").querySelectorAll("button,summary")].find(node => node.textContent === focused.textContent);
    if (!replacement) return;
    replacement.focus({preventScroll: true});
    if (caret && replacement instanceof HTMLInputElement) replacement.setSelectionRange(...caret);
  }

  function pollStatus() {
    const note = $("room-poll-status");
    if (note) note.textContent = !autoRooms ? "自动同步已暂停" :
      pollDelay ? "同步暂时中断，稍后自动重试" : "自动同步中";
  }

  const roomPath = cursor => "/api/v1/dungeons" + (cursor ? "?after=" + cursor : "");

  // A foreground action cancels the pending read before taking its version.
  // Never issue a write from this loop or replace a newer foreground snapshot.
  async function pollRooms() {
    if (!canPoll() || polling) return;
    const controller = new AbortController();
    polling = controller;
    try {
      const reply = await request(roomPath(roomCursor), "GET", null, null, {controller, ifNoneMatch: roomTag});
      if (controller !== polling || !canPoll()) return;
      if (!reply) {
        pollDelay = 0;
        return;
      }
      const {data, etag} = reply;
      if (JSON.stringify(data) === JSON.stringify(rooms)) {
        roomTag = etag || "";
        pollDelay = 0;
        return;
      }
      const prior = rooms.room, next = data.room;
      // A room may clear and return to its lobby between consecutive reads.
      if (next?.phase === "cleared" || prior?.id !== next?.id ||
          prior?.attempt !== next?.attempt || (prior?.phase === "active" && next?.phase !== "active")) {
        const snapshot = await request("/api/v1/player", "GET", null, null, {controller});
        if (controller !== polling || !canPoll()) return;
        record(snapshot);
      }
      recordRooms(data, etag, roomCursor);
      redrawRooms();
    } catch (error) {
      if (controller !== polling) return;
      if (error.status === 401) return forget(failures.UNAUTHORIZED);
      pollDelay = Math.min(30000, (pollDelay || 2000) * 2);
    } finally {
      if (controller === polling) {
        polling = null;
        pollStatus();
        scheduleRoomPoll();
      }
    }
  }

  function liveControl() {
    const note = small("");
    note.id = "room-poll-status";
    note.textContent = autoRooms ? "自动同步中" : "自动同步已暂停";
    const toggle = button(autoRooms ? "暂停自动同步" : "恢复自动同步", async () => {
      autoRooms = !autoRooms;
      toggle.textContent = autoRooms ? "暂停自动同步" : "恢复自动同步";
      pollStatus();
      if (autoRooms) {
        await loadRooms(roomCursor);
        redrawRooms();
      }
    }, "plain");
    toggle.id = "room-auto";
    return div("room-auto tools", note, toggle);
  }

  // Room versions track participants and turns independently of player ETags.
  function recordRooms(data, tag = "", cursor = 0) {
    const room = data.room;
    if (room?.id !== rooms?.room?.id) {
      roomDraft = {};
      if (room) journey.roomAvatar = String(room.members.find(m => m.uid === player.uid).avatarId);
    }
    if (room?.fight?.wave !== rooms?.room?.fight?.wave || room?.attempt !== rooms?.room?.attempt ||
        room?.stageIndex !== rooms?.room?.stageIndex) {
      roomDraft.target = 0;
    }
    rooms = data;
    roomTag = tag || "";
    roomCursor = room ? 0 : cursor;
    pollDelay = 0;
  }

  async function loadRooms(cursor = 0) {
    const reply = await request(roomPath(cursor));
    // A teammate can settle this player's rewards between visits.
    record(await request("/api/v1/player"));
    recordRooms(reply.data, reply.etag, cursor);
  }

  async function syncRooms(feedback = "已同步房间", cursor = 0) {
    await loadRooms(cursor);
    redrawRooms();
    message(feedback);
    if (cursor) adventureFocus("room-list");
  }

  async function roomAction(action, args, feedback, room = rooms.room) {
    const body = {action, args};
    if (room) Object.assign(body, {roomId: room.id, version: room.version});
    let reply;
    try {
      reply = await request("/api/v1/dungeons", "POST", body);
    } catch (error) {
      if (error.status === 409 || ["ROOM_EXPIRED", "NOT_IN_ROOM", "ALREADY_IN_ROOM"].includes(error.code)) {
        return syncRooms("房间已变化，已重新同步。请核对后再操作。");
      }
      throw error;
    }
    if (action === "chat") roomDraft.message = "";
    if (action === "invite") roomDraft.invite = "";
    const {data, etag} = reply;
    if (data.room?.phase === "cleared" || action === "leave" || action === "restart") {
      record(await request("/api/v1/player"));
    }
    recordRooms(data, etag);
    render();
    message(feedback);
    if (action === "chat") adventureFocus("room-message");
    else if ($("room-fight")) adventureFocus("room-fight");
    else if ($("room-status")) adventureFocus("room-status");
  }

  function dungeonPicker(state, avatars) {
    const table = catalog.dungeons || {};
    const choices = entries(table).map(([key, def]) => [key, def.name]);
    if (!choices.length) return hint("本服暂未开放副本。");
    const pick = adventurePicker("dungeon", "选择副本", choices);
    const def = table[pick.value], history = state.dungeons?.[pick.value];
    const audience = adventurePicker("audience", "房间可见性",
      [["private", "仅限邀请"], ["public", "公开房间"], ["approval", "公开申请 · 房主审批"]]);
    const encounter = catalog.combat?.encounters?.[def.encounterId];
    const size = def.minPlayers === def.maxPlayers ? def.minPlayers : def.minPlayers + " 至 " + def.maxPlayers;
    const preview = div("dungeon-preview", div("tools", icon("dungeons"), make("h3", "", encounter?.name || def.name)),
      text(size + " 人 · 每回合 " + def.turnSeconds + " 秒"));
    if (def.nextStages?.length) {
      const levels = [def, ...def.nextStages].map(stage => catalog.combat.encounters[stage.encounterId].name);
      preview.append(small("共 " + levels.length + " 关 · " + levels.join(" → ")));
    } else if (encounter) preview.append(small("共 " + encounter.waves.length + " 波敌人 · 限 " + encounter.turnLimit + " 回合"));
    if (def.raid?.steps) preview.append(small("共 " + def.raid.steps.length + " 道队伍谜题。全员在场并全部答对可达成完美通关。"));
    if (def.coop) preview.append(small("协作点 #" + def.coop.pointId + " · 需要 " + def.coop.required +
      " 人行动 · 参与者额外奖励 " + items(def.coop.rewards)));
    if (def.revive) preview.append(small("每人可复活 " + def.revive.perPlayer + " 次，每关需要重新绑定。"));
    if (def.rewards) preview.append(text("通关奖励　" + items(def.rewards)));
    if (!history?.clears && def.firstRewards) preview.append(text("首胜额外　" + items(def.firstRewards)));
    if (history) preview.append(small("通关 " + history.clears + " 次 · 最快 " + history.bestTurns + " 回合"));
    const opts = div("stack", label("选择副本", pick), label("房间可见性", audience));
    const start = button("创建房间", () => {
      const args = {dungeonId: +pick.value, avatarId: +avatars.value, public: audience.value !== "private"};
      if (audience.value === "approval") args.approval = true;
      return roomAction("create", args, "房间已创建");
    }, "primary");
    if (!avatars.value) opts.append(small("获得角色后可以创建房间。"));
    else if (state.profile.level < Math.max(def.minLevel || 1, encounter?.minLevel || 1)) {
      opts.append(tag("玩家等级 " + Math.max(def.minLevel || 1, encounter?.minLevel || 1) + " 开放"));
    } else if (def.requiresStory && !state.stories?.[def.requiresStory]?.completedAt) {
      opts.append(button("前往前置故事", () => {
        journey.story = String(def.requiresStory);
        return open("adventure");
      }));
    } else if (history?.pendingRewards) opts.append(small("请先补领通关奖励。"));
    else {
      const match = button("快速匹配（公开）", () => roomAction("match",
        {dungeonId: +pick.value, avatarId: +avatars.value}, "已进入公开房间"), "quiet");
      const actions = div("tools", start, match);
      opts.append(actions, small("快速匹配只加入或创建无需审批的公开房间。"));
      if (def.abandonSeconds) preview.append(small("多人公开挑战中途退出，将暂停公开组队 " + def.abandonSeconds + " 秒。"));
      const solo = button("单人快速进入", () => roomAction("quickOpen", {dungeonId: +pick.value}, "已进入私密挑战"));
      if (def.minPlayers === 1 && state.world?.activeAvatarId) {
        actions.append(solo);
        opts.append(small("单人快速进入会使用队伍的当前角色 #" + state.world.activeAvatarId + "，立即开始私密挑战。"));
      }
      const tick = () => {
        const left = (history?.availableAt || 0) - now();
        const blocked = rooms.publicCooldown?.expiresAt > now();
        start.disabled = left > 0 || (blocked && audience.value !== "private");
        match.disabled = left > 0 || blocked;
        solo.disabled = left > 0;
        start.textContent = left > 0 ? "冷却 " + left + " 秒" : "创建房间";
      };
      tick();
      if (history?.availableAt > now() || rooms.publicCooldown?.expiresAt > now()) queueTimer = setInterval(tick, 1000);
    }
    return panel("发起挑战", div("battle-setup", opts, preview));
  }

  function roomBrowser(state, avatars) {
    const heading = make("section", "panel room-picker", label("出战角色", avatars),
      liveControl(), button("同步大厅", () => syncRooms("大厅已更新"), "quiet"));
    const deadline = rooms.publicCooldown?.expiresAt || 0;
    const publicActions = [];
    const countdown = small("");
    if (deadline > now()) heading.append(countdown);
    const invitations = [...rooms.lobbies].sort((a, b) => Number(b.invited) - Number(a.invited));
    const openRooms = list(panel("可加入的房间"), invitations, lobby => {
      const dungeon = catalog.dungeons?.[lobby.dungeonId];
      const detail = "房主 " + lobby.hostUid + " · " + lobby.count + " / " + (dungeon?.maxPlayers || 4) + " 人";
      const description = info(dungeon?.name || "副本 #" + lobby.dungeonId, detail);
      if (lobby.invited) description.prepend(tag("收到邀请"));
      else if (lobby.approval) {
        if (lobby.applied) {
          description.prepend(tag("等待房主审批"));
          return row(description, button("撤回申请 #" + lobby.id, () =>
            roomAction("withdraw", {}, "申请已撤回", lobby), "quiet"));
        }
        description.append(small("需房主审批 · 申请有效期 90 秒"));
        const apply = button("申请加入 #" + lobby.id, () =>
          roomAction("apply", {targetUid: lobby.hostUid}, "申请已发送，获批后可通过邀请加入。", lobby));
        apply.disabled = !avatars.value || lobby.count >= dungeon?.maxPlayers || rooms.lobbies.some(r => r.applied);
        if (!apply.disabled) publicActions.push(apply);
        return row(description, apply);
      }
      const join = button("加入 #" + lobby.id, () => roomAction("join", {avatarId: +avatars.value}, "已加入房间", lobby));
      join.disabled = !avatars.value || lobby.count >= dungeon?.maxPlayers;
      if (!join.disabled && (lobby.public || !lobby.invited)) publicActions.push(join);
      return row(description, join);
    }, rooms.next ? "本页暂无可加入的房间。" : "暂无开放房间。收到邀请后，房间会出现在这里。");
    openRooms.id = "room-list";
    openRooms.tabIndex = -1;
    if (rooms.next) openRooms.append(button("下一页房间", () => syncRooms("已切换房间列表", rooms.next), "quiet"));
    if (deadline > now()) {
      const tick = () => {
        const left = deadline - now();
        countdown.textContent = left > 0 ? "公开组队冷却 " + left + " 秒 · 仍可使用私密房间和单人快速进入。" : "";
        for (const action of publicActions) action.disabled = left > 0;
      };
      tick();
      clockTimer = setInterval(tick, 1000);
    }
    return [heading, dungeonPicker(state, avatars), openRooms];
  }

  function dungeons(state) {
    const choices = entries(state.world?.avatars).map(([id, avatar]) => [id, "角色 #" + id + " · 等级 " + (avatar.level || 1)]);
    const avatars = adventurePicker("roomAvatar", "出战角色", choices);
    const content = rooms.room ? roomPage(rooms.room, avatars) : roomBrowser(state, avatars);
    const pending = entries(state.dungeons).filter(([, r]) => r.pendingRewards);
    if (pending.length) content.unshift(list(panel("待领通关奖励"), pending, ([key, record]) =>
      row(info(catalog.dungeons?.[key]?.name || "副本 #" + key, items(record.pendingRewards)),
        button("补领 #" + key, () => change("dungeon.claim", {dungeonId: +key}, "通关奖励已入包"))), ""));
    return content;
  }

  function roomMembers(room, avatars) {
    const host = room.hostUid === player.uid;
    const lobby = room.phase === "lobby";
    const me = room.members.find(m => m.uid === player.uid);
    const def = catalog.dungeons?.[room.dungeonId];
    const pane = panel("队伍　" + room.members.length + " / " + (def?.maxPlayers || 4));
    for (const member of room.members) {
      const isHost = room.hostUid === member.uid;
      const name = (isHost ? "房主 " : "队员 ") + member.uid + (member === me ? " · 我" : "");
      const tools = [];
      if (lobby) tools.push(tag(member.ready ? "已准备" : "未准备"));
      if (member.rescueRequestedAt != null) tools.push(tag("等待救援"));
      if (host && !isHost && room.phase !== "active") {
        tools.push(button("移出 " + member.uid, () => {
          if (confirm("确定将 UID " + member.uid + " 移出房间吗？")) {
            return roomAction("kick", {uid: member.uid}, "已移出队员");
          }
        }, "quiet"));
      }
      pane.append(row(info(name, "角色 #" + member.avatarId), ...tools));
    }
    if (lobby) {
      const controls = div("stack lobby-controls");
      if (!me.ready) controls.append(label("出战角色", avatars));
      const ready = button(me.ready ? "取消准备" : "准备就绪", () =>
        roomAction("ready", me.ready ? {ready: false} : {ready: true, avatarId: +avatars.value},
          me.ready ? "已取消准备" : "已准备"), "primary");
      if (!me.ready && !avatars.value) ready.disabled = true;
      const actions = div("tools", ready);
      if (host) {
        const start = button("开始副本", () => roomAction("start", {}, "挑战开始"), "primary");
        start.disabled = room.members.length < def?.minPlayers || !room.members.every(m => m.ready);
        actions.append(start);
      }
      controls.append(actions, small("至少 " + (def?.minPlayers || 1) + " 人，全部准备后由房主开始。"));
      if (host && room.members.length < (def?.maxPlayers || 4)) {
        const uid = input("邀请玩家 UID", roomDraft.invite || "", 10);
        uid.id = "room-invite";
        uid.inputMode = "numeric";
        uid.addEventListener("input", () => { roomDraft.invite = uid.value; });
        controls.append(div("tools", uid, button("发出邀请", () => {
          if (!/^[1-9][0-9]{0,9}$/.test(uid.value) || +uid.value > 2147483647) return message("请输入正确的 UID。", true);
          return roomAction("invite", {uid: +uid.value}, "已发出邀请");
        })));
      }
      if (host && room.invites?.length) {
        controls.append(div("tools", ...room.invites.map(uid => button("撤回邀请 " + uid,
          () => roomAction("cancelInvite", {uid}, "已撤回邀请"), "quiet"))));
      }
      if (host && room.applications?.length) {
        controls.append(make("h3", "", "加入申请"), small("同意后将发出邀请，申请人确认加入前不占用队伍名额。"));
        for (const {uid, expiresAt} of room.applications) {
          const respond = accept => roomAction("respond", {uid, accept}, accept ? "已同意并发出邀请" : "已拒绝申请");
          controls.append(row(info("UID " + uid, "有效期至 " + when(expiresAt)),
            button("同意 " + uid, () => respond(true)), button("拒绝 " + uid, () => respond(false), "quiet")));
        }
      }
      pane.append(controls);
    }
    return pane;
  }

  function roomChat(room) {
    const messages = div("messages");
    if (!room.messages.length) messages.append(hint("约好行动顺序，一起出发。"));
    for (const msg of room.messages) {
      const self = msg.uid === player.uid;
      messages.append(div(self ? "chat-entry self" : "chat-entry", small((self ? "我" : "UID " + msg.uid) +
        " · " + new Date(msg.sentAt * 1000).toLocaleTimeString("zh-CN", {hour12: false})), text(msg.text)));
    }
    requestAnimationFrame(() => { messages.scrollTop = messages.scrollHeight; });
    const draft = input("输入队伍消息", roomDraft.message || "", 320);
    draft.id = "room-message";
    draft.addEventListener("input", () => { roomDraft.message = draft.value; });
    const send = () => {
      if (!draft.value.trim()) return;
      if ([...draft.value].length > 160) return message("每条消息最多 160 个字符。", true);
      return roomAction("chat", {text: draft.value}, "消息已发送");
    };
    draft.addEventListener("keydown", event => {
      if (event.key === "Enter" && !event.isComposing) perform(send);
    });
    const pane = panel("队伍消息", messages, div("tools", draft, button("发送消息", send, "primary")));
    if (room.phase === "lobby") pane.append(small("新队员加入时，房间会清空之前的消息。"));
    return pane;
  }

  function roomFight(room) {
    const fight = room.fight, mine = room.turnUid === player.uid;
    const actor = fight.members.find(m => m.avatarId === room.turnUid);
    const target = fight.enemies[roomDraft.target - 1]?.hp ? roomDraft.target : fight.enemies.findIndex(e => e.hp) + 1;
    const countdown = tag("");
    const waves = fight.waveCount || catalog.combat?.encounters?.[fight.encounterId]?.waves?.length;
    const next = info(mine ? "轮到你行动" : "等待 UID " + room.turnUid + " 行动",
      "第 " + fight.wave + (waves ? " / " + waves : "") + " 波 · 第 " + (fight.turn + 1) + " / " + fight.turnLimit + " 回合");
    const choose = id => {
      roomDraft.target = id;
      render();
      adventureFocus("enemies-" + id);
    };
    const members = battleUnits(fight, "members", room.turnUid, null, true);
    const enemies = battleUnits(fight, "enemies", target, mine ? choose : null);
    const pane = make("section", "panel stack journey-view", div("split", next, countdown), div("formations", members, enemies));
    pane.id = "room-fight";
    pane.tabIndex = -1;
    const controls = battleSkills(actor, skill => {
      const args = {skill};
      if (skill === "basic" || skill === "flare") args.target = target;
      return roomAction("turn", args, "回合已结算");
    });
    if (mine) pane.append(controls);
    const guard = button("代为格挡", () => roomAction("skip", {}, "已跳过超时回合"));
    const sync = button("同步回合", () => syncRooms("回合已更新"), "quiet");
    pane.append(div("tools", sync, guard));
    const tick = () => {
      const left = room.turnDeadline - now();
      countdown.textContent = left > 0 ? "剩余 " + left + " 秒" : "已超时";
      guard.hidden = left > 0;
      controls.hidden = left <= 0;
      for (const action of document.querySelectorAll("#cooperation [data-handoff]")) action.disabled = left <= 0;
    };
    tick();
    queueTimer = setInterval(tick, 1000);
    if (fight.log.length) pane.append(battleLog(fight));
    return pane;
  }

  function cooperation(room) {
    const goal = room.coop, mine = player.uid;
    const active = room.phase === "active";
    const progress = goal.contributors.length + " / " + goal.required + " 人";
    const pane = panel("协作点 #" + goal.pointId + " · " + (goal.qualified ? "已达标" : progress));
    pane.id = "cooperation";
    pane.append(text("激活后由 " + goal.required + " 名不同队员完成行动。达标通关后，仅参与行动的队员额外获得 " +
      items(goal.rewards) + "。自动格挡、交接和救援不计入人数。"));
    const fighters = room.fight?.members || [];
    const standing = fighters.find(m => m.avatarId === mine)?.hp > 0;
    if (!goal.startedBy) {
      if (active && standing) pane.append(button("激活协作点 #" + goal.pointId, () =>
        roomAction("startCoop", {pointId: goal.pointId}, "协作点已激活"), "primary"));
      else pane.append(tag("尚未激活"));
      return pane;
    }
    pane.append(small("已行动　" + (goal.contributors.join("、") || "暂无")));
    if (!active) return pane;
    pane.append(text("队伍救援剩余 " + goal.rescuesLeft + " 次 · 每次恢复 " + goal.hpPercent + "% 生命"));
    if (goal.handoffFrom) pane.append(small("UID " + goal.handoffFrom + " 已交接本轮行动，接手后不可继续转交。"));
    if (!standing) return pane;
    const canPass = mine === room.turnUid && !goal.handoffFrom && !goal.handedBy.includes(mine);
    const tools = div("tools");
    for (const member of fighters) {
      const uid = member.avatarId;
      if (uid === mine) continue;
      if (member.hp && canPass) {
        const pass = button("交给 " + uid + " 行动", () => {
          if (confirm("将当前行动交给 UID " + uid + " 吗？倒计时不重置，本次挑战只能交接一次。"))
            return roomAction("handoff", {uid}, "已交接本轮行动");
        }, "quiet");
        pass.dataset.handoff = "";
        tools.append(pass);
      } else if (!member.hp && goal.rescuesLeft) {
        tools.append(button("救援 " + uid, () => {
          if (confirm("使用一次队伍救援，恢复 UID " + uid + " 的生命吗？"))
            return roomAction("rescue", {uid}, "已救援队友");
        }));
      }
    }
    pane.append(tools);
    return pane;
  }

  function roomRevive(room) {
    const settings = room.revive;
    const member = room.members.find(m => m.uid === player.uid);
    const actor = room.fight?.members.find(m => m.avatarId === player.uid);
    if (!settings || !member || !actor) return null;
    const panel = make("section", "panel stack");
    const status = info("复活点 #" + settings.pointId + (member.reviveBound ? " · 已绑定" : " · 未绑定"),
      "剩余 " + member.revivesLeft + " / " + settings.perPlayer + " 次 · 每次恢复 " + settings.hpPercent + "% 生命");
    const controls = [];
    if (actor.hp && room.phase === "active") {
      if (settings.relayPointId && !settings.relayActive) {
        controls.push(button("激活团队中继 #" + settings.relayPointId, () =>
          roomAction("relay", {pointId: settings.relayPointId}, "团队中继已激活，请绑定复活点")));
      } else if (!member.reviveBound && member.revivesLeft > 0) {
        controls.push(button("绑定复活点 #" + settings.pointId, () =>
          roomAction("bindRevive", {pointId: settings.pointId}, "已绑定本关复活点")));
      }
    } else if (actor.hp === 0 && member.reviveBound && member.revivesLeft > 0) {
      const revive = button("立即复活", () => roomAction("revive", {}, "已复活"), "primary");
      if (room.phase === "defeat") {
        const timer = small("");
        const update = () => {
          const left = (room.rescueUntil || 0) - now();
          revive.disabled = left <= 0;
          timer.textContent = left > 0 ? "限时自救 · 剩余 " + left + " 秒" : "自救时间已过";
        };
        update();
        clockTimer = setInterval(update, 1000);
        controls.push(timer);
      }
      controls.push(revive);
    }
    panel.append(row(status, ...controls));
    return panel;
  }

  function raidPanel(room) {
    const {count, cleared, prompt, effect, last} = room.raid;
    const pane = panel("队伍解谜 · 已通过 " + cleared + " / " + count);
    pane.id = prompt ? "room-fight" : "raid-report";
    pane.tabIndex = -1;
    if (room.raid.fullTeam === false) pane.append(small("部分队员缺席答题，本次无法达成完美通关。"));
    if (last) pane.append(small("第 " + last.step + " 次解谜 · " + (last.won ? "成功" : last.timeout ? "超时" : "未通过")));
    if (effect?.turnsLeft) {
      const exposed = effect.kind === "exposed";
      pane.append(row(info(exposed ? "破绽" : "重压", exposed ?
        "造成伤害提高 50%，受到伤害降低 25%。" : "受到伤害提高 50%。"),
        tag("剩余 " + effect.turnsLeft + " 回合")));
    }
    if (!prompt || room.phase !== "active") return pane;
    const {step, required, choices, deadline} = prompt;
    const spread = prompt.kind === "spread";
    const timer = tag("");
    timer.setAttribute("role", "timer");
    const title = info("第 " + step + " 次 · " + (spread ? "分散" : "集中"), spread ?
      "每人选不同的位置。可以在队伍消息中先商量。" : "全员选择位置 " + prompt.target + "。");
    title.append(small("解谜期间暂停战斗操作，可继续发送队伍消息。"));
    pane.append(row(title, timer));
    const status = div("tools");
    for (const uid of required) {
      const selected = choices[uid];
      status.append(tag((uid === player.uid ? "我" : "UID " + uid) + (selected ? " · 位置 " + selected : " · 尚未选择")));
    }
    const controls = div("tools");
    if (required.includes(player.uid) && !choices[player.uid]) {
      for (let slot = 1; slot <= 4; slot++) {
        const conflict = spread ? Object.values(choices).includes(slot) : slot !== prompt.target;
        const select = button("选择位置 " + slot, () => {
          if (conflict && !confirm("这个位置不符合本轮要求，可能导致全队失败。确定继续吗？")) return;
          return roomAction("align", {step, slot}, "已提交位置");
        }, conflict ? "quiet" : "");
        select.id = "raid-slot-" + slot;
        controls.append(select);
      }
    } else controls.append(small("正在等待队友选择。"));
    const resolve = button("结算解谜超时", () => roomAction("resolve", {step}, "本轮解谜已结算"));
    const tick = () => {
      const left = deadline - now();
      timer.textContent = left > 0 ? "剩余 " + left + " 秒" : "时间已到";
      controls.hidden = left <= 0;
      resolve.hidden = left > 0;
    };
    tick();
    queueTimer = setInterval(tick, 1000);
    pane.append(div("stack", status, controls, resolve));
    return pane;
  }

  function roomPage(room, avatars) {
    const def = catalog.dungeons?.[room.dungeonId];
    const labels = {lobby: "集结中", active: "挑战中", cleared: "副本通关", defeat: "挑战失败", abandoned: "已中止"};
    const heading = info(def?.name || "副本 #" + room.dungeonId,
      "房间 #" + room.id + (room.approval ? " · 公开申请" : room.public ? " · 公开" : " · 仅限邀请") + " · " + labels[room.phase]);
    heading.append(liveControl());
    const leave = button("离开房间", () => {
      const penalty = room.public && room.members.length > 1 && def?.abandonSeconds ?
        "还将暂停公开组队 " + def.abandonSeconds + " 秒。" : "";
      if (room.phase === "active" && !confirm("现在离开会中止全队的挑战，所有人都无法获得奖励。" + penalty + "确定离开吗？")) return;
      return roomAction("leave", {}, "已离开房间");
    }, "danger");
    const top = make("section", "panel room-status", heading,
      div("tools", button("同步房间", () => syncRooms()), leave));
    top.id = "room-status";
    top.tabIndex = -1;
    const result = [top];
    const active = room.phase === "active";
    const self = room.members.find(member => member.uid === player.uid);
    const actor = room.fight?.members.find(member => member.avatarId === player.uid);
    const revive = self?.reviveBound && self.revivesLeft > 0;
    if (!room.raid?.prompt && actor?.hp === 0 && (active || (room.phase === "defeat" && room.rescueUntil > now())) &&
        (revive || (active && room.coop?.startedBy && room.coop.rescuesLeft))) {
      const help = button("发出呼救", () => roomAction("callRescue", {}, "已发出呼救，不改变当前回合"));
      if (self.rescueRequestedAt != null) top.append(tag("已发出呼救"));
      else top.append(help);
    }
    for (const member of room.members) {
      if (member.uid !== player.uid && member.rescueRequestedAt != null) heading.append(tag("UID " + member.uid + " 正在呼救"));
    }
    if (room.stageCount > 1 && room.phase !== "lobby") {
      heading.append(small("第 " + room.stageIndex + " / " + room.stageCount + " 关 · 累计 " + room.totalTurns + " 回合"));
    }
    if (room.raid && room.phase !== "lobby") {
      result.push(raidPanel(room));
      if (active && room.raid.prompt) {
        result.push(div("grid", roomMembers(room, avatars), roomChat(room)));
        return result;
      }
    }
    if (room.coop && room.phase !== "lobby") result.push(cooperation(room));
    if (room.revive && (room.phase === "active" || room.phase === "defeat")) {
      const revive = roomRevive(room);
      if (revive) result.push(revive);
    }
    if (room.phase === "active") result.push(roomFight(room));
    else if (room.phase !== "lobby") {
      const report = panel(labels[room.phase]);
      if (room.phase === "cleared") {
        const record = player.state.dungeons?.[room.dungeonId];
        if (record) report.append(text("累计通关 " + record.clears + " 次 · 最快 " + record.bestTurns + " 回合"),
          small(record.pendingRewards ? "背包空间不足，请补领奖励。" : "本次通关已结算。"));
      } else report.append(text(room.phase === "abandoned" ? "本次挑战已中止。" : "调整阵容后可以再次挑战。"));
      if (room.fight?.log.length) report.append(battleLog(room.fight));
      if (room.hostUid === player.uid) report.append(button("重新集结", () => roomAction("restart", {}, "已返回准备阶段")));
      result.push(report);
    }
    result.push(div("grid", roomMembers(room, avatars), roomChat(room)));
    return result;
  }

  function integerField(name, initial, min, max) {
    const field = input(name, String(initial));
    field.type = "number";
    field.min = String(min);
    field.max = String(max);
    field.required = true;
    return field;
  }

  function clock(state) {
    const cfg = catalog.navigation, saved = state.navigation;
    const paused = !!saved?.paused, current = saved?.minute ?? cfg.startMinute;
    const format = n => [Math.floor(n / 60), n % 60].map(v => String(v).padStart(2, "0")).join(":");
    const face = make("strong"), phase = small("");
    const summary = div("time-face", phase, face, text("每 " + cfg.secondsPerMinute + " 秒经过 1 个游戏分钟"));
    const update = () => {
      const elapsed = saved && !paused ? Math.max(0, now() - saved.updatedAt) + saved.remainderSeconds : 0;
      const total = current + Math.floor(elapsed / cfg.secondsPerMinute);
      const minute = total % 1440;
      const day = (saved?.day || 0) + Math.floor(total / 1440);
      const light = minute >= (cfg.sunrise ?? 360) && minute < (cfg.sunset ?? 1080);
      phase.textContent = "第 " + day + " 天 · " + (light ? "白昼" : "夜晚") +
        (!saved ? " · 初始时间" : paused ? " · 已暂停" : " · 本地估算");
      face.textContent = format(minute);
      summary.classList.toggle("night", !light);
    };
    update();
    if (saved && !paused) clockTimer = setInterval(update, 1000);
    const controls = div("tools", button("同步时钟", () => explore("clock.sync", {}, "时钟已同步")));
    if (paused || cfg.allowPause) controls.append(button(paused ? "恢复时钟" : "暂停时钟", () =>
      explore("clock.pause", {paused: !paused}, paused ? "时钟已恢复" : "时钟已暂停"), "quiet"));
    const options = div("stack", controls, small("游戏时钟不会影响制作、派遣或机关冷却。"));
    if (cfg.maxAdvanceMinutes && !paused) {
      const target = input("目标时刻", format(current));
      target.type = "time";
      target.required = true;
      const days = integerField("额外天数", 0, 0, Math.floor(cfg.maxAdvanceMinutes / 1440));
      options.append(div("battle-setup", label("目标时刻", target), label("额外天数", days)),
        small("前进至下一次目标时刻，再追加整天。单次最多前进 " + cfg.maxAdvanceMinutes + " 分钟。"),
        button("推进时间", () => {
          if (!target.reportValidity() || !days.reportValidity()) return;
          const [h, m] = target.value.split(":").map(Number);
          return explore("clock.set", {minute: h * 60 + m, extraDays: days.valueAsNumber}, "已推进时间");
        }, "primary"));
    }
    return panel("游戏时间", div("battle-setup", summary, options));
  }

  function routePlanner(state, layout) {
    const pos = state.scene.position, sceneId = state.scene.sceneId;
    const saved = journey.destination?.sceneId === sceneId ? journey.destination.position : pos;
    const axes = ["X", "Y", "Z"];
    const fields = axes.map((key, i) => integerField("目的地 " + key, saved[i], -1000000, 1000000));
    const hintLine = small("");
    const step = button("向目的地移动一步", () => {
      if (!fields.every(el => el.reportValidity())) return;
      const goal = fields.map(el => el.valueAsNumber);
      if (distance(goal, layout.spawn) > layout.radius) return message(failures.OUTSIDE_SCENE, true);
      const position = nextPoint(layout, pos, goal);
      if (position && distance(pos, position)) return explore("scene.move", {position}, "已移动至 " + position.join(" / "), "route-step");
    }, "primary");
    step.id = "route-step";
    function update() {
      const goal = fields.map(el => el.valueAsNumber);
      const valid = fields.every(el => el.validity.valid) && distance(goal, layout.spawn) <= layout.radius;
      if (valid) journey.destination = {sceneId, position: goal};
      const here = !distance(goal, pos);
      const next = valid && !here && nextPoint(layout, pos, goal);
      step.disabled = !next || !!seated(state);
      hintLine.textContent = seated(state) ? "请先站起或离车。" : !valid ? "请输入场景内的整数坐标。" : here ? "已到达。" :
        next ? "下一步 " + next.join(" / ") : "请重新选择目的地。";
    }
    for (const field of fields) field.addEventListener("input", update);
    update();
    const controls = div("stack", small("以 " + layout.spawn.join(" / ") + " 为中心，半径 " + layout.radius + "。每次只移动一步。"),
      div("axis-fields", ...fields.map((field, i) => label(axes[i], field))), div("tools", step, hintLine));
    const box = make("details", "route-planner", make("summary", "", "坐标移动与传送点"), controls);
    box.open = !!journey.routing;
    box.addEventListener("toggle", () => { if (box.isConnected) journey.routing = box.open; });
    const waypoints = entries(catalog.world?.scenes?.[sceneId]?.points);
    if (!waypoints.length) return box;
    const pick = select("选择传送点", waypoints.map(([id, p]) => [id, "传送点 #" + id + " · " + p.position.join(" / ")]));
    if (waypoints.some(([id]) => id === journey.waypoint)) pick.value = journey.waypoint;
    const actions = div("tools");
    function choose() {
      journey.waypoint = pick.value;
      const point = catalog.world.scenes[sceneId].points[pick.value];
      const record = state.world?.scenes?.[sceneId]?.points?.[pick.value];
      const args = {sceneId, pointId: +pick.value};
      actions.replaceChildren();
      if (record?.pendingRewards) actions.append(button("补领传送点奖励", () =>
        explore("waypoint.claim", args, "奖励已入包")));
      if (point.locked) actions.append(tag("暂未开放"));
      else if (record) actions.append(button("传送至世界坐标", () => explore("waypoint.teleport", args, "世界坐标已更新")),
        small("传送只更新世界坐标，场景位置保持不变。"));
      else if (distance(pos, point.position) <= 2) actions.append(button("发现传送点", () =>
        explore("waypoint.discover", args, "已发现传送点")));
      else actions.append(button("设为目的地", () => {
        point.position.forEach((v, i) => { fields[i].value = String(Math.round(v)); });
        update();
        fields[0].focus();
      }), small("靠近至 2 个单位内即可发现。"));
    }
    pick.addEventListener("change", choose);
    choose();
    controls.append(label("附近传送点", pick), actions);
    return box;
  }

  function seasons(state) {
    const all = entries(catalog.seasons);
    if (!all.length) return [hint("本服暂未开放赛季。")];
    const time = now();
    const active = def => time >= def.startsAt && time < (def.claimUntil ?? def.endsAt);
    if (!journey.season) journey.season = all.find(([, def]) => active(def))?.[0];
    const picker = adventurePicker("season", "选择赛季", all.map(([id, def]) => [id, def.title]));
    const seasonId = +picker.value, saved = state.seasons?.[seasonId];
    const def = saved?.definition || catalog.seasons[seasonId];
    const score = saved?.score || 0, plan = saved?.planId || 1;
    const openSeason = active(def) && active(catalog.seasons[seasonId]);
    const day = Math.floor((Math.min(time, def.endsAt - 1) + 14400) / 86400);
    const period = {daily: day, weekly: Math.floor((day + 3) / 7), never: 0};
    const daily = saved?.daily?.period === day ? saved.daily : {};
    const weekly = saved?.weekly?.period === period.weekly ? saved.weekly.score : 0;
    const phase = time < def.startsAt ? "未开始" : !openSeason ? "已结束" : time >= def.endsAt ? "补领期" : "进行中";
    const act = (type, data, note) => change("season." + type, {seasonId, ...data}, note);
    const header = div("tools", picker, tag(phase));
    if (openSeason && !saved?.viewedAt) header.append(button("标为已阅", () => act("view", {}, "已记录首次查看")));
    const meter = make("progress");
    meter.max = def.scoreLimit;
    meter.value = score;
    meter.setAttribute("aria-label", "赛季进度");
    const stats = div("season-stats", info("赛季积分 " + score + " / " + def.scoreLimit,
      "本周已计入 " + weekly + " / " + def.weeklyCap + " 分"), meter,
      small("任务截止 " + when(def.endsAt) + (def.claimUntil ? " · 补领截止 " + when(def.claimUntil) : "")));
    const summary = make("section", "panel stack", header, stats);
    const taskList = list(panel("赛季任务"), entries(def.tasks), ([key, task]) => {
      const tracked = saved?.tasks?.[key];
      const status = tracked?.period === period[task.reset] ? tracked : {};
      const label = {daily: "每日", weekly: "每周", never: "本季"}[task.reset];
      const progress = status.progress || 0;
      const desc = info(task.title || "任务 #" + key, label + " · " + progress + " / " + task.target + " · " + task.points + " 分");
      if (status.claimedAt != null) return row(desc, tag("已计 " + status.credited + " 分"));
      if (!openSeason) return row(desc, tag(phase));
      if (progress === task.target) {
        const credit = Math.min(task.points, def.weeklyCap - weekly, def.scoreLimit - score);
        if (credit < task.points) desc.append(small("受积分上限限制，本次可计入 " + credit + " 分。"));
        return row(desc, button("领取积分 #" + key, () => act("task", {taskId: +key}, "积分已结算")));
      }
      if (time >= def.endsAt) return row(desc, tag("未达成"));
      return row(desc, storyGuide(task, state));
    }, "暂无赛季任务。");
    const tiers = entries(def.tiers);
    const plans = select("奖励方案", entries(tiers[0][1].plans).map(([id]) => [id, "方案 " + id]));
    plans.value = String(plan);
    const submit = button("切换方案", () => act("plan", {planId: +plans.value, noRemind: !!saved?.noRemind}, "未领取档位已更换方案"));
    const displayed = div("");
    const track = panel("档位奖励", div("tools", plans, submit), displayed);
    const fill = () => {
      submit.disabled = !openSeason || +plans.value === plan;
      const rewards = div("");
      list(rewards, tiers, ([key, tier]) => {
        const taken = saved?.tiers?.[key], selected = taken?.planId || +plans.value;
        const desc = info("第 " + key + " 档 · " + tier.points + " 分", items(tier.plans[selected]));
        if (taken) return row(desc, tag("已领方案 " + selected));
        if (score < tier.points || !openSeason) return row(desc, tag(openSeason ? "未解锁" : phase));
        if (selected !== plan) return row(desc, tag("方案预览"));
        return row(desc, button("领取第 " + key + " 档", () =>
          act("tier", {tierId: +key, planId: selected}, "档位奖励已入包")));
      }, "");
      displayed.replaceChildren(rewards);
    };
    plans.addEventListener("change", fill);
    fill();
    const side = div("stack", track);
    if (entries(def.milestones).length) {
      const dailyScore = daily.score || 0;
      const bonus = panel("每日里程 · " + dailyScore + " 分");
      let ready = false;
      for (const [key, milestone] of entries(def.milestones)) {
        const taken = daily.milestones?.[key] != null;
        const reached = dailyScore >= milestone.points;
        ready ||= !taken && reached;
        bonus.append(row(info(milestone.points + " 分", items(milestone.rewards)), tag(taken ? "已领取" : reached ? "已达成" : "未达成")));
      }
      if (openSeason && ready) bonus.append(button("领取今日里程", () => act("milestones", {}, "里程奖励已入包")));
      side.append(bonus);
    }
    return [summary, div("grid", taskList, side)];
  }

  function residents(state, updates) {
    const config = catalog.residents || {}, saved = state.residents || {};
    const events = config.events || {}, people = state.world?.avatars || {};
    const live = saved.active;
    const balances = entries(saved.balances).filter(([, exp]) => exp > 0);
    if (!entries(config.daily).length && !entries(events).length && !live && !entries(saved.pending).length && !balances.length) return null;
    const editing = state.housing.mode !== "view";
    const indoor = state.estates?.location?.target === "room";
    const pane = panel("庭院伙伴");
    if (indoor) pane.append(small("走出观景室后可与伙伴互动。"));
    pane.id = "residents";
    pane.tabIndex = -1;
    if (editing) pane.append(small("结束庭院编辑后可与伙伴互动。编辑时邀约仍在计时，移动关联家具后须取消并重新邀请。"));
    const act = (verb, args, feedback) => explore("residents." + verb, args, feedback, "residents");
    const expLabel = n => "好感经验 " + n;
    if (balances.length) {
      const details = balances.map(([id, n]) => "角色 #" + id + " · " + expLabel(n));
      const collect = button("收取好感经验", () => act("collect", {}, "已为伙伴增加好感经验"), "primary");
      collect.disabled = editing;
      pane.append(row(info("暂存好感", details.join("、")), collect));
    }
    for (const [id, record] of entries(saved.pending)) {
      const claim = button("领取邀约奖励 #" + id, () =>
        act("claim", {avatarId: record.avatarId, eventId: +id}, "邀约奖励已领取，好感经验可在庭院收取"));
      claim.disabled = editing;
      pane.append(row(info((events[id]?.name || "邀约 #" + id) + " · 待领取",
        [items(record.rewards), expLabel(record.exp)].filter(Boolean).join(" · ")), claim));
    }
    for (const [id, def] of entries(config.daily)) {
      if (!people[def.avatarId]) continue;
      const entry = info("角色 #" + def.avatarId + " · 每日交谈", def.name);
      const reply = text(def.reply);
      const talk = button("交谈 #" + id, () =>
        act("talk", {avatarId: def.avatarId, talkId: +id}, "交谈已记录"));
      updates.push(() => {
        const done = saved.daily?.[id]?.period === Math.floor((now() + 14400) / 86400);
        reply.hidden = !done;
        talk.disabled = editing || indoor || done;
        talk.textContent = done ? "今日已交谈" : "交谈 #" + id;
      });
      entry.append(reply, small(expLabel(def.exp) + " · 每日一次"));
      pane.append(row(entry, talk));
    }
    if (live) {
      const {definition, eventId, avatarId} = live;
      const countdown = tag("");
      const cancel = button("取消邀约", () => {
        if (confirm("确定取消邀约吗？取消后不扣除材料。")) return act("cancel", {eventId}, "邀约已取消");
      }, "quiet");
      const prompt = div("stack", row(info(definition.name, "角色 #" + avatarId + " · 家具位置 #" + live.guid), countdown, cancel));
      const choices = div("stack");
      for (const [id, choice] of entries(definition.choices)) {
        if (live.talkId && +id !== live.talkId) continue;
        const cost = items(choice.cost);
        const details = info(choice.name, cost ? "完成时消耗 " + cost : "无需材料");
        const enough = entries(choice.cost).every(([id, n]) => (state.inventory[id] || 0) >= n);
        details.append(small([items(choice.rewards), expLabel(choice.exp)].filter(Boolean).join(" · ")));
        if (live.talkId) details.append(text(choice.reply));
        const action = live.talkId ? button("完成邀约", () => {
          if (!cost || confirm("消耗 " + cost + " 完成邀约吗？")) return act("finish", {eventId}, "邀约已完成，可领取奖励");
        }, "primary") : button("选择「" + choice.name + "」", () =>
          act("talk", {avatarId, talkId: +id}, "选择已保存，完成邀约后再扣除材料"));
        if (!enough) details.append(small("背包材料不足。"));
        action.disabled = editing || indoor || Boolean(live.talkId && !enough);
        choices.append(row(details, action));
      }
      prompt.append(choices);
      updates.push(() => {
        const left = live.expiresAt - now();
        countdown.textContent = left > 0 ? "剩余 " + left + " 秒" : "邀约已过期，可重新邀请";
        choices.hidden = left <= 0;
      });
      pane.append(prompt);
    }
    const offers = div("");
    for (const [id, event] of entries(events)) {
      if (saved.pending?.[id]) continue;
      const avatar = people[event.avatarId];
      const furniture = catalog.housing.furniture[event.furnitureId]?.name || "家具 #" + event.furnitureId;
      const infoLine = info(event.name + " · 角色 #" + event.avatarId, "需要摆放" + furniture + " · 邀约限时 " + event.seconds + " 秒");
      const stops = state.housing.placements.map((p, i) => [i + 1, p]).filter(([, p]) => p.furnitureId === event.furnitureId);
      if (saved.claimed?.[id] != null) offers.append(row(infoLine, tag("已领取")));
      else if (!avatar) offers.append(row(infoLine, tag("尚未获得角色")));
      else if (event.requiresEvent && !saved.claimed?.[event.requiresEvent])
        offers.append(row(infoLine, small("请先领取「" + (events[event.requiresEvent]?.name || "#" + event.requiresEvent) + "」的奖励。")));
      else if ((avatar.fetterLevel || 1) < (event.minFriendship || 1))
        offers.append(row(infoLine, tag("好感等级 " + event.minFriendship + " 开放")));
      else if (!stops.length) offers.append(row(infoLine, tag("尚未摆放")));
      else {
        const pick = select("邀约 #" + id + " 的家具", stops.map(([key, p]) => [key, furniture + " " + p.x + " / " + p.z]));
        const invite = button("邀请伙伴 #" + id, () =>
          act("summon", {eventId: +id, avatarId: event.avatarId, guid: +pick.value}, "伙伴已到庭院"));
        invite.disabled = editing || indoor;
        offers.append(row(infoLine, pick, invite));
      }
    }
    if (live) updates.push(() => { offers.hidden = live.expiresAt > now(); });
    pane.append(offers);
    return pane;
  }

  function estatePanel(state, updates) {
    const cfg = catalog.estates, data = state.estates || {};
    const home = state.housing, editing = home.mode !== "view";
    const options = entries(cfg?.modules);
    if (!options.length) return null;
    const current = cfg.modules[data.moduleId], where = data.location;
    const inside = where?.target === "room";
    const box = make("details", "panel guide", make("summary", "", "庭院方案 · " +
      (current?.name || "待同步") + (inside ? " · 观景室" : "")));
    box.id = "estates";
    box.open = !!$(box.id)?.open || inside;
    const act = (verb, args, note) => explore("estates." + verb, args, note, box.id);
    if (!current) {
      box.append(small("请同步家园以载入当前庭院。"));
      return box;
    }
    if (editing) {
      const same = JSON.stringify(data.baseline) === JSON.stringify(home.placements);
      box.append(small("编辑期间不能切换庭院或移动。"));
      if (home.mode === "edit" && same) box.append(button("无改动退出编辑", () =>
        act("noChange", {sceneId: catalog.housing.sceneId}, "已退出编辑，家具位置未变")));
      return box;
    }
    const location = {door: "屋门", safe: "安全点", furniture: "家具旁", room: "观景室"};
    const line = where ? location[where.target] + " · " + where.position.join(" / ") : "尚未定位";
    const reset = button("回到庭院入口", () => act("init", {}, "已回到庭院入口"), "quiet");
    if (inside) {
      box.append(row(info(line, current.note), button("走出观景室", () =>
        act("jump", {indoor: false}, "已回到屋门")), reset));
    } else {
      const move = (target, guid) => act("transfer", {target, guid}, "已移动到" + location[target]);
      const enter = button("进入观景室", () => act("jump", {indoor: true}, "已进入观景室"));
      enter.disabled = where?.target !== "door";
      box.append(row(info("当前位置 · " + line, "先去屋门，再进入观景室。"),
        button("前往安全点", () => move("safe"), "quiet"), button("前往屋门", () => move("door")), enter, reset));
      if (home.placements.length) {
        const pick = adventurePicker("estateFurniture", "庭院路标", home.placements.map((item, i) =>
          [String(i + 1), (catalog.housing.furniture[item.furnitureId]?.name || "家具 #" + item.furnitureId) +
            " · " + item.x + " / " + item.z]));
        box.append(row(label("庭院路标", pick), button("前往家具旁", () => move("furniture", +pick.value))));
      }
    }
    const unread = [];
    for (const [id, def] of options) {
      const unlocked = data.unlocked?.[id] != null;
      const active = data.moduleId === +id;
      const count = (active ? home.placements : data.layouts?.[id]?.placements)?.length || 0;
      const missing = [];
      if (home.bestComfort < def.requiresComfort) missing.push("最高舒适度达到 " + def.requiresComfort);
      if (def.requiresVisit && data.visited?.[def.requiresVisit] == null)
        missing.push("到访「" + cfg.modules[def.requiresVisit].name + "」观景室");
      const detail = info(def.name, unlocked ? "已摆放 " + count + " 件家具" + (data.visited?.[id] != null ?
        " · 已参观室内" : " · 尚未参观室内") : missing.length ? "需要" + missing.join("、") : "符合解锁条件");
      if (!unlocked) {
        const unlock = button("解锁庭院 #" + id, () => act("choose", {moduleId: +id}, "已解锁庭院方案"));
        unlock.disabled = !!missing.length;
        box.append(row(detail, unlock));
        continue;
      }
      if (data.seen?.[id] == null) {
        unread.push(+id);
        detail.append(tag("新方案"));
      }
      if (active) box.append(row(detail, tag("正在使用")));
      else {
        const change = button("切换庭院 #" + id, () => {
          if (confirm("保存当前布局并切换至「" + def.name + "」吗？庭院收益将随布局改变。"))
            return act("change", {moduleId: +id}, "庭院方案已切换");
        });
        const reason = small("");
        detail.append(reason);
        updates.push(() => {
          const pending = state.residents?.active?.expiresAt > now();
          change.disabled = inside || pending;
          reason.textContent = inside ? "请先走出观景室。" : pending ? "请先完成或取消当前邀约。" : "";
        });
        box.append(row(detail, change));
      }
    }
    if (unread.length) box.append(button("标记新方案已读", () =>
      act("seen", {moduleIds: unread}, "已标记庭院方案"), "quiet"));
    return box;
  }

  function exhibitCard(exhibit) {
    const config = catalog.gallery;
    const {slotId, templateId, avatarId, pictureId, pieces, card} = exhibit;
    const template = config?.templates?.[templateId];
    const scene = catalog.scenes?.[template?.sceneId];
    const title = "手作展卡 #" + slotId + " · " + (template?.name || "模板 #" + templateId);
    const caption = "角色 #" + avatarId + (pictureId ? " · 头像 #" + pictureId : "") +
      (scene ? " · " + scene.name : "");
    const item = div("proposal", info(title, caption));
    const names = pieces.map(id => config?.pieces?.[id]?.name || "外观 #" + id);
    item.append(text("展示外观　" + (names.join("、") || "未穿戴")));
    if (card) {
      const name = catalog.draws?.schedules?.[card.scheduleId]?.cards?.[card.itemId]?.name;
      item.append(text("展示藏品　" + (name || "#" + card.itemId)));
    }
    return item;
  }

  function galleryPanel(state) {
    const config = catalog.gallery, data = state.gallery || {};
    if (!config?.slotCount && !data.exhibit) return null;
    const box = make("details", "panel guide", make("summary", "", "手作展厅"));
    box.id = "gallery";
    box.tabIndex = -1;
    box.open = !!$(box.id)?.open;
    const act = (type, args, note) => explore("gallery." + type, args, note, box.id);
    box.append(text("展卡仅供展示，不改变装备或战斗属性。默认不展出。仅获准参观的好友能在读取庭院布局时看到已发布的展卡。"));
    if (data.exhibit) {
      box.append(exhibitCard(data.exhibit), row(info("已展出", "更改内容或切换展厅会自动撤展。离开展厅仍会保留展出。"),
        button("撤下展卡", () => act("publish", {visible: false}, "展卡已撤下"), "quiet")));
    } else box.append(small("当前未向访客展示展卡。"));
    if (!config?.slotCount) return box;
    const slots = Array.from({length: config.slotCount}, (_, i) => {
      const slot = data.slots?.[i + 1];
      const title = slot ? config.templates[slot.templateId]?.name || "旧模板" : "空位";
      return [String(i + 1), "展厅 " + (i + 1) + " · " + title + (data.activeSlot === i + 1 ? "（当前）" : "")];
    });
    if (!journey.gallerySlot && data.activeSlot) journey.gallerySlot = String(data.activeSlot);
    const selected = adventurePicker("gallerySlot", "选择展厅", slots);
    const slotId = +selected.value, room = data.slots?.[slotId];
    const templates = select("展厅模板", entries(config.templates).map(([id, spec]) => [id, spec.name]));
    const templateArgs = () => ({slotId, templateId: +templates.value});
    if (!room) {
      box.append(row(label("展厅", selected), label("模板", templates), button("创建展厅", () =>
        act("create", templateArgs(), "展厅已创建并进入"))));
      return box;
    }
    if (slotId !== data.activeSlot) {
      box.append(row(label("展厅", selected), button("进入展厅", () => act("enter", {slotId}, "已进入展厅"))));
      return box;
    }
    box.append(row(label("展厅", selected), button("离开展厅", () => act("leave", {}, "已离开展厅"), "quiet")));
    const setting = (title, pick, current, action, args) => {
      if ([...pick.options].some(o => +o.value === current)) pick.value = String(current);
      const apply = button(title, () => {
        if (action === "avatar" && room.pieces.length && !confirm("更换展示角色会清空该展厅的展示外观。确定更换吗？")) return;
        return act(action, args(+pick.value), "展卡已更新");
      });
      const update = () => { apply.disabled = !pick.value || +pick.value === current; };
      pick.addEventListener("change", update);
      update();
      box.append(row(label(pick.getAttribute("aria-label"), pick), apply));
    };
    setting("更换模板", templates, room.templateId, "template", templateId => ({slotId, templateId}));
    const actors = entries(state.world?.avatars).map(([id]) => [id, "角色 #" + id]);
    if (!actors.length) {
      box.append(small("拥有角色后可继续编辑展卡。"));
      return box;
    }
    setting("选用展示角色", select("展示角色", actors), room.avatarId, "avatar", avatarId => ({avatarId}));
    setting("保存展示头像", select("展示头像", [[0, "不展示头像"], ...actors]), data.pictureId || 0,
      "picture", pictureId => ({pictureId}));
    if (!room.avatarId) return box;
    const owned = card => state.draws?.albums?.[card.scheduleId]?.owned?.[card.itemId] > 0;
    const wardrobe = new Map();
    for (const [id, item] of entries(config.pieces)) {
      if (!wardrobe.has(item.slot)) wardrobe.set(item.slot, []);
      const locked = item.card && !owned(item.card);
      const req = item.card && catalog.draws?.schedules?.[item.card.scheduleId]?.cards?.[item.card.itemId];
      const title = item.name + (locked ? " · 需要" + (req?.name || "藏品 #" + item.card.itemId) : "");
      wardrobe.get(item.slot).push([id, title, locked]);
    }
    const outfit = div("tools");
    const parts = [];
    for (const [slot, choices] of wardrobe) {
      const pick = select("外观槽位 " + slot, [["0", "不穿戴"], ...choices]);
      const equipped = choices.find(([id]) => room.pieces.includes(+id));
      if (equipped) pick.value = equipped[0];
      for (const [id, , locked] of choices) pick.querySelector('[value="' + id + '"]').disabled = !!locked;
      parts.push(pick);
      outfit.append(label("槽位 " + slot, pick));
    }
    const pieces = () => parts.map(pick => +pick.value).filter(Boolean);
    const wear = button("保存展示外观", () => act("outfit", {
      avatarId: room.avatarId, sequence: data.sequence ?? 1, pieces: pieces()
    }, "展卡外观已保存"));
    const refreshOutfit = () => {
      const selected = pieces();
      wear.disabled = selected.length === room.pieces.length && selected.every(id => room.pieces.includes(id));
    };
    for (const part of parts) part.addEventListener("change", refreshOutfit);
    refreshOutfit();
    outfit.append(wear);
    box.append(row(info("外观搭配", "每个槽位最多选一件。全部选“不穿戴”即可脱下。"), outfit));
    const cards = [["", "不展示藏品"]];
    for (const [scheduleId, schedule] of entries(catalog.draws?.schedules)) {
      for (const [itemId, card] of entries(schedule.cards))
        if (owned({scheduleId, itemId})) cards.push([scheduleId + "/" + itemId, schedule.name + " · " + card.name]);
    }
    if (cards.length > 1 || room.card) {
      const pick = select("展卡藏品", cards);
      const current = room.card ? room.card.scheduleId + "/" + room.card.itemId : "";
      pick.value = current;
      const save = button("保存展示藏品", () => {
        const [scheduleId, itemId] = pick.value.split("/").map(Number);
        return act("card", scheduleId ? {scheduleId, itemId} : {}, "展卡藏品已更新");
      });
      save.disabled = pick.value === current;
      pick.addEventListener("change", () => { save.disabled = pick.value === current; });
      box.append(row(label("展卡藏品", pick), save));
    } else box.append(small("可在仓库的每日藏品中免费领取藏品，供展卡选用。"));
    if (!data.exhibit) {
      const publish = button("向获准访客展出", () => {
        if (confirm("确认展出下方已保存的展卡吗？获准参观的好友可见模板、角色、外观、头像和所选藏品。"))
          return act("publish", {visible: true}, "已向获准参观的好友展出");
      }, "primary");
      publish.disabled = state.housing?.mode !== "view";
      box.append(row(info("已保存的展卡", publish.disabled ? "请先进入家园并结束编辑。" :
        "展出不会开启庭院访问权限。修改后请先保存，再核对展卡。"), publish),
        exhibitCard({slotId, ...room, pictureId: data.pictureId}));
    }
    return box;
  }

  function housing(state) {
    const rooms = courtyard(state);
    const gallery = galleryPanel(state);
    if (gallery) rooms.push(gallery);
    return rooms;
  }

  function courtyard(state) {
    const config = catalog.housing, home = state.housing;
    if (!config?.gridSize) return [hint("本服暂未开放家园。")];
    const sync = () => change("home.enter", {}, "家园状态已更新");
    if (!home) return [make("section", "panel stack", make("h2", "", "私人庭院"),
      text(config.gridSize + " × " + config.gridSize + " 方格 · " + config.workstations +
        " 个制作工位。制作家具并摆放，提升舒适度并获得收益。"), button("进入家园", sync, "primary"))];
    const editing = home.mode === "edit", running = home.mode === "view";
    const updates = [];
    const collect = button("领取收益", () => change("home.collect", {}, "收益已入包"));
    const coins = info("庭院收益", "");
    updates.push(() => {
      const elapsed = Math.max(0, now() - home.intervalStartedAt);
      const periods = running ? Math.floor(elapsed / config.intervalSeconds) : 0;
      const amount = Math.max(home.coins, Math.min(config.coinLimit, home.coins + periods * home.income));
      const next = config.intervalSeconds - elapsed % config.intervalSeconds;
      const suffix = !running ? "编辑中，已暂停产出" : amount >= config.coinLimit ? "已达上限" :
        home.income ? "距下一次收益 " + next + " 秒" : "摆放家具后开始产出";
      coins.lastElementChild.textContent = "物品 #" + config.coinItemId + " 预计 " + amount + " / " + config.coinLimit + " · " + suffix;
      collect.disabled = !running || !amount;
    });
    const intro = make("section", "panel", row(info("私人庭院 · 舒适度 " + home.comfort,
      "最高 " + home.bestComfort + " · 每 " + config.intervalSeconds + " 秒产出 " + home.income + " 件物品"),
      button("同步家园", sync, "quiet")), row(coins, collect));
    const workshop = panel("家具制作　" + entries(home.jobs).length + " / " + config.workstations);
    for (const [slot, job] of entries(home.jobs)) {
      const args = {slotId: +slot, furnitureId: job.furnitureId};
      const name = config.furniture[job.furnitureId]?.name || "家具 #" + job.furnitureId;
      const jobInfo = info("工位 " + slot + " · " + name, "");
      const take = button("领取" + name, () => change("home.take", args, "家具已入库"));
      const cancel = button("取消制作 #" + slot, () => {
        if (confirm("取消制作并退回材料 " + items(job.cost) + " 吗？")) return change("home.cancel", args, "已退回材料");
      }, "quiet");
      updates.push(() => {
        const left = job.startedAt + job.seconds - now();
        jobInfo.lastElementChild.textContent = (job.avatarId ? "角色 #" + job.avatarId + " · " : "") +
          (left > 0 ? "还需 " + left + " 秒" : "已完成");
        take.hidden = left > 0;
        cancel.hidden = left <= 0;
      });
      workshop.append(row(jobInfo, take, cancel));
    }
    if (entries(home.jobs).length < config.workstations) {
      const recipes = entries(config.furniture).map(([id, def]) => [id, def.name + " · 已拥有 " + (home.furniture[id] || 0) + " 件"]);
      const recipe = adventurePicker("recipe", "家具配方", recipes);
      const def = config.furniture[recipe.value];
      const free = entries(state.world?.avatars).filter(([id]) => !Object.values(home.jobs).some(job => job.avatarId === +id));
      const crafter = select("制作角色", [["", "不指定角色"], ...free.map(([id]) => [id, "角色 #" + id])]);
      workshop.append(div("stack", label("家具配方", recipe), label("制作角色", crafter),
        info("耗时 " + def.seconds + " 秒 · 舒适度 +" + def.comfort + " · 产出 +" + def.coins,
          "消耗 " + entries(def.cost).map(([id, count]) => "#" + id + " × " + count + "（持有 " + (state.inventory[id] || 0) + "）").join("、")),
        button("制作" + def.name, () => {
          const args = {furnitureId: +recipe.value};
          if (crafter.value) args.avatarId = +crafter.value;
          return change("home.make", args, "制作已开始");
        }, "primary")));
    }
    const levels = list(panel("舒适度奖励"), entries(config.levels), ([id, level]) => {
      const status = home.claimed[id] != null ? tag("已领取") : home.bestComfort < level.comfort ? tag("未达成") :
        button("领取等级 " + id, () => change("home.reward", {level: +id}, "家园奖励已入包"));
      return row(info("等级 " + id + " · 需要 " + level.comfort + " 点", items(level.rewards)), status);
    }, "本服暂未配置舒适度奖励。");
    const result = [intro];
    const estates = estatePanel(state, updates);
    if (estates) result.push(estates);
    if (!estates || state.estates?.location?.target !== "room") result.push(gardenPanel(home, config, editing));
    result.push(div("grid", workshop, levels));
    const visitors = residents(state, updates);
    if (visitors) result.push(visitors);
    if (entries(catalog.facilities?.wood).length) result.push(exchangeWood(state, updates));
    const tick = () => updates.forEach(fn => fn());
    tick();
    queueTimer = setInterval(tick, 1000);
    return result;
  }

  function gardenPanel(home, config, editing) {
    const n = config.gridSize;
    const x = Math.min(journey.x || 0, n - 1), z = Math.min(journey.z || 0, n - 1);
    const selected = home.placements.find(item => item.x === x && item.z === z);
    const occupied = new Map(home.placements.map(item => [item.z * n + item.x, item]));
    const name = id => config.furniture[id]?.name || "家具 #" + id;
    const board = make("table", "garden");
    board.setAttribute("aria-label", "庭院方格，使用方向键移动光标");
    const choose = (x, z) => navigateAdventure({x, z}, "tile");
    // A moving window bounds the DOM even in a 128 × 128 courtyard.
    const left = Math.max(0, Math.min(n - 12, x - 5)), top = Math.max(0, Math.min(n - 12, z - 5));
    const body = make("tbody");
    for (let j = top; j < Math.min(top + 12, n); ++j) {
      const cells = make("tr");
      for (let i = left; i < Math.min(left + 12, n); ++i) {
        const item = occupied.get(j * n + i), current = i === x && j === z;
        const tile = button(item ? ["▲", "▶", "▼", "◀"][item.rotation / 90] : "", () => choose(i, j), item ? "occupied" : "");
        tile.title = "方格 " + i + " / " + j + (item ? " · " + name(item.furnitureId) : "");
        tile.setAttribute("aria-label", tile.title);
        tile.setAttribute("aria-pressed", String(current));
        tile.tabIndex = current ? 0 : -1;
        if (current) {
          tile.id = "tile";
          tile.addEventListener("keydown", event => {
            const offset = {ArrowUp: [0,-1], ArrowDown: [0,1], ArrowLeft: [-1,0], ArrowRight: [1,0]}[event.key];
            if (!offset || busy) return;
            event.preventDefault();
            const a = x + offset[0], b = z + offset[1];
            if (a >= 0 && b >= 0 && a < n && b < n) choose(a, b);
          });
        }
        cells.append(make("td", "", tile));
      }
      body.append(cells);
    }
    board.append(body);
    const detail = selected ? name(selected.furnitureId) + " · 朝向 " + selected.rotation + "°" : "空地";
    const editor = div("stack", info("方格 " + x + " / " + z + " · " + detail,
      "已摆放 " + home.placements.length + " 件。点选方格或使用方向键定位。"));
    if (n > 12) {
      const a = integerField("庭院 X", x, 0, n - 1), b = integerField("庭院 Z", z, 0, n - 1);
      editor.append(div("tools", a, b, button("定位方格", () => {
        if (a.reportValidity() && b.reportValidity()) choose(a.valueAsNumber, b.valueAsNumber);
      })));
    }
    const close = button("结束编辑", () => change("home.edit", {enabled: false}, "编辑结束，已恢复产出"), "primary");
    const ready = () => change("home.editReady", {}, "可以摆放家具了");
    if (home.mode === "view") {
      editor.append(small("开始编辑会暂停产出，未满一个周期的时间将重置。"),
        button("编辑庭院", async () => {
          await change("home.edit", {enabled: true}, "正在进入编辑模式");
          await ready();
        }, "primary"));
    } else if (!editing) editor.append(div("tools", button("继续编辑", ready), close));
    else {
      const arrange = placements => explore("home.arrange", {placements}, "布局已保存", "tile");
      if (selected) {
        editor.append(div("tools", button("旋转 90°", () => arrange(home.placements.map(item =>
          item === selected ? {...item, rotation: (item.rotation + 90) % 360} : item))),
        button("收回家具", () => arrange(home.placements.filter(item => item !== selected)), "quiet")));
      } else {
        const free = entries(home.furniture).map(([id, count]) =>
          [id, count - home.placements.filter(item => item.furnitureId === +id).length])
          .filter(([id, count]) => count && config.furniture[id]).map(([id, count]) => [id, name(id) + " × " + count]);
        if (free.length && home.placements.length < 128) {
          const pick = adventurePicker("furniture", "选择家具", free);
          editor.append(label("选择家具", pick), button("放置家具", () =>
            arrange([...home.placements, {x, z, furnitureId: +pick.value, rotation: 0}])));
        } else editor.append(small("没有可放置的家具，请先制作或收回家具。"));
      }
      const slots = Array.from({length: 8}, (_, i) => [i + 1, "模板 " + (i + 1) + (home.blueprints[i + 1] ? " · 已保存" : " · 空")]);
      const pick = adventurePicker("blueprint", "布局模板", slots);
      const plan = home.blueprints[pick.value], args = {slotId: +pick.value};
      editor.append(label("布局模板", pick));
      if (plan) {
        editor.append(small(plan.placements.length + " 件家具 · 舒适度 " + plan.comfort), div("tools",
          button("应用模板", () => {
            if (confirm("用该模板替换当前布局吗？")) return change("home.blueprint.apply", args, "已应用模板");
          }), button("删除模板", () => {
            if (confirm("确定删除这个模板吗？")) return change("home.blueprint.delete", args, "模板已删除");
          }, "danger")));
      } else editor.append(button("保存模板", () => change("home.blueprint.save", args, "模板已保存"), "quiet"));
      editor.append(close);
    }
    return panel("庭院布局 · " + n + " × " + n, div("garden-layout", board, editor));
  }

  function gearPreferences(state, type, spec) {
    const actors = entries(state.world?.avatars).map(([id]) => [id, "角色 #" + id]);
    const actor = adventurePicker("filterAvatar", "偏好角色", actors);
    const existing = state.gear?.filters?.[actor.value];
    const saved = state.gear?.presets?.[actor.value] || {};
    const slots = Array.from({length: 8}, (_, i) => [i + 1, "预设 " + (i + 1) + (saved[i + 1] ? " · 已保存" : " · 空")]);
    const index = adventurePicker("preset", "角色预设", slots);
    const specProps = spec.properties.map(id => [id, "属性 #" + id]);
    const primary = select("主属性", specProps);
    const extra = select("附加属性", [["", "无"], ...specProps]);
    const old = existing?.slots?.find(slot => slot.slot === type.slot);
    if (old && spec.properties.includes(old.main)) primary.value = String(old.main);
    if (old?.affixes?.length && spec.properties.includes(old.affixes[0])) extra.value = String(old.affixes[0]);
    const draft = () => ({avatarId: +actor.value, sets: [spec.setId]});
    const action = preset => {
      if (primary.value === extra.value) return message("主属性和附加属性不能相同。", true);
      const slot = {slot: type.slot, main: +primary.value}, props = extra.value ? [+extra.value] : [];
      if ((preset ? saved[index.value] : existing) && !confirm("替换这名角色的当前" + (preset ? "预设" : "筛选") + "吗？")) return;
      if (preset) return change("gear.preset.save", {...draft(), index: +index.value, slots: [slot],
        priority: [slot.main], secondary: props, all: false}, "预设已保存");
      return change("gear.filter", {...draft(), slots: [{...slot, affixes: props}]}, "筛选已保存");
    };
    const body = div("stack", small("使用当前饰品的套装和槽位保存个人偏好。实际穿戴请使用上方换装预览。"),
      div("battle-setup", label("偏好角色", actor), label("预设槽位", index), label("主属性", primary), label("附加属性", extra)));
    const tools = div("tools", button("保存筛选", () => action(false)), button("保存预设", () => action(true)));
    const plan = saved[index.value];
    if (plan) {
      body.append(small("已存套装 " + (plan.sets.join("、") || "不限") + " · 主属性 " + (plan.slots.map(s => s.main).join("、") || "不限")));
      tools.append(button("删除预设", () => {
        if (confirm("删除这个预设吗？")) return change("gear.preset.delete",
          {avatarId: +actor.value, index: +index.value}, "预设已删除");
      }, "danger"));
    }
    body.append(tools);
    const details = make("details", "route-planner", make("summary", "", "角色筛选与预设"), body);
    details.open = !!journey.filters;
    details.addEventListener("toggle", () => { if (details.isConnected) journey.filters = details.open; });
    return details;
  }

  function reclamation(state) {
    const config = catalog.reclamation;
    const recipes = entries(config?.recipes);
    const saved = state.reclamation || {};
    if (!recipes.length) return null;
    const data = state.equipment?.items || {};
    const day = Math.floor((now() + 14400) / 86400);
    const daily = saved.daily?.period === day ? saved.daily : {};
    const credit = saved.credit || 0, scheduleId = config.scheduleId;
    const box = make("details", "panel guide", make("summary", "", "饰品回收与定制 · 积分 " + credit + " / " + config.creditLimit));
    box.id = "reclamation";
    box.open = !!$(box.id)?.open;
    const remaining = key => Math.max(0, config.daily[key] - (daily[key] || 0));
    const describe = cost => entries(cost).map(([id, n]) =>
      "#" + id + " × " + n + "（持有 " + (state.inventory[id] || 0) + "）").join("、");
    const enough = cost => entries(cost).every(([id, n]) => (state.inventory[id] || 0) >= n);
    const act = (verb, args, note) => explore("reclamation." + verb, args, note, box.id);
    const offer = button("提交材料包", () => {
      if (confirm("消耗 " + items(config.offerItems) + " 换取 " + config.offerCredit + " 积分吗？"))
        return act("offer", {scheduleId, items: config.offerItems}, "已获得积分");
    });
    offer.disabled = !remaining("offer") || credit + config.offerCredit > config.creditLimit || !enough(config.offerItems);
    box.append(text("本期 #" + scheduleId + " · 今日剩余供货 " + remaining("offer") + " 件、定制 " +
      remaining("purchase") + " 件、改造 " + remaining("dust") + " 次、回收 " + remaining("transfer") + " 件。"),
      small("每日 04:00 更新次数（东八区）。材料包按一件供货计。"),
      row(info("材料包 · +" + config.offerCredit + " 积分", describe(config.offerItems)), offer));
    const pick = adventurePicker("reclaimRecipe", "定制配方", recipes.map(([id, def]) => [id, def.name + " #" + id]));
    const key = pick.value, recipe = config.recipes[key], slot = catalog.equipment.types[key].slot;
    const props = catalog.gear.types[key].properties.map(id => [id, "属性 #" + id]);
    const primary = select("定制主属性", props);
    const extra = select("定制附加属性", props);
    const setProps = () => {
      for (const option of extra.options) option.disabled = option.value === primary.value;
      if (extra.value === primary.value) extra.value = [...extra.options].find(option => !option.disabled).value;
    };
    setProps();
    primary.addEventListener("change", setProps);
    const buy = button("定制饰品", () => {
      if (confirm("消耗 " + recipe.credit + " 积分和 " + items(recipe.cost) + " 定制「" + recipe.name +
          "」吗？主属性 #" + primary.value + "，附加属性 #" + extra.value + "。"))
        return act("purchase", {scheduleId, configId: +key, slot, main: +primary.value, append: [+extra.value]}, "饰品已入库");
    });
    buy.disabled = !remaining("purchase") || credit < recipe.credit || !enough(recipe.cost);
    box.append(div("battle-setup", label("定制配方", pick), label("定制主属性", primary), label("定制附加属性", extra)),
      row(info("槽位 " + slot + " · 需要 " + recipe.credit + " 积分", describe(recipe.cost)), buy));
    const protectedIds = new Set();
    for (const plans of Object.values(state.presets?.loadouts || {}))
      for (const plan of Object.values(plans)) for (const id of Object.keys(plan.items || {})) protectedIds.add(+id);
    const available = entries(data).filter(([id, item]) => config.recipes[item.itemId] && !item.avatarId &&
      !item.locked && !state.gear?.items?.[id]?.favorite && !protectedIds.has(+id) && saved.pending?.id !== +id);
    const properties = id => saved.items?.[id] ||
      {main: catalog.gear.types[data[id].itemId].properties[0], append: []};
    const format = props => "主属性 #" + props.main + " · 附加 " + (props.append.map(p => "#" + p).join("、") || "无");
    const name = id => "#" + id + " · " + config.recipes[data[id].itemId].name + " · 等级 " + data[id].level;
    box.append(small("仅可使用闲置饰品。锁定、收藏、换装方案引用或待确认的饰品将自动排除。"));
    if (saved.pending) {
      const pending = saved.pending;
      const choose = useNew => act("select", {id: pending.id, useNew}, useNew ? "已应用新属性" : "已保留原属性");
      const item = data[pending.id];
      const current = item && catalog.gear.types[item.itemId]?.properties && item.itemId === pending.itemId;
      const canUse = current && !item.locked && !item.avatarId && !state.gear?.items?.[pending.id]?.favorite && !protectedIds.has(pending.id);
      const infoLine = info("装备 #" + pending.id + " · 属性待确认", current ? "原属性　" + format(properties(pending.id)) :
        "找不到对应饰品，可以放弃待选。");
      infoLine.append(text("新属性　" + format(pending)), small("两种选择均不返还改造材料。"));
      const use = button("采用新属性", () => choose(true));
      use.disabled = !canUse;
      if (current && !canUse) infoLine.append(small("请先解除装备保护并卸下饰品。"));
      box.append(row(infoLine, use, button("放弃新属性", () => choose(false), "quiet")));
    }
    if (available.length) {
      const choose = adventurePicker("reclaimItem", "待改造饰品", available.map(([id]) => [id, name(id)]));
      const id = choose.value, previous = properties(id);
      const alternatives = catalog.gear.types[data[id].itemId].properties.filter(p => p !== previous.main && !previous.append.includes(p));
      const replacement = select("新附加属性", alternatives.map(id => [id, "属性 #" + id]));
      const modify = button("准备改造", () => {
        if (confirm("立即扣除 " + items(config.dustCost) + " 生成待选属性吗？放弃新属性也不会退还材料。"))
          return act("dust", {id: +id, append: [+replacement.value]}, "请选择要保留的属性");
      });
      modify.disabled = !!saved.pending || !remaining("dust") || !enough(config.dustCost) || !alternatives.length;
      box.append(row(info("改造饰品 · " + format(previous), "消耗 " + describe(config.dustCost)),
        label("待改造饰品", choose), label("新附加属性", replacement), modify));
      const batch = select("待消耗饰品", available.map(([id]) => [id, name(id) + " · " + format(properties(id))]));
      batch.multiple = true;
      batch.size = Math.min(5, Math.max(2, available.length));
      const ids = () => Array.from(batch.selectedOptions, option => +option.value);
      const submit = async verb => {
        const chosen = ids();
        if (!chosen.length) return;
        const args = verb === "offer" ? {scheduleId, ids: chosen} : {ids: chosen};
        const version = etag;
        const result = await request("/api/v1/actions/preview", "POST", {action: "reclamation." + verb, args}, version);
        const proposed = result.data;
        if (!proposed.preview || proposed.version !== player.version) throw new Error("Invalid preview");
        if (version !== etag || !batch.isConnected || ids().join() !== chosen.join()) return;
        const after = proposed.state.reclamation;
        const outcome = verb === "offer" ? "获得 " + (after.credit - credit) + " 积分" :
          "获得 " + items(after.lastTransfer.items) + "，回收进度变为 " + after.lastTransfer.remainExp + " / " + config.threshold;
        if (confirm("永久消耗以下饰品并" + outcome + "吗？强化和升阶投入不返还。\n" + chosen.map(name).join("\n")))
          return act(verb, args, verb === "offer" ? "已提交饰品" : "已回收饰品");
      };
      const give = button("提交饰品换积分", () => submit("offer"), "danger");
      const transfer = button("回收饰品", () => submit("transfer"), "danger");
      const hintLine = small("");
      const update = () => {
        const selected = ids();
        const value = selected.reduce((n, id) => n + config.recipes[data[id].itemId].value, 0);
        give.disabled = !value || selected.length > Math.min(32, remaining("offer")) || credit + value > config.creditLimit;
        transfer.disabled = !value || selected.length > Math.min(32, remaining("transfer"));
        hintLine.textContent = "已选 " + selected.length + " 件 · 可换 " + value + " 积分或增加 " + value + " 点回收进度";
      };
      update();
      batch.addEventListener("change", update);
      box.append(div("stack", label("待消耗饰品（最多 32 件）", batch), hintLine,
        small("提交换积分或回收取材料都会永久移除所选饰品，确认前可查看实际所得。"), div("tools", give, transfer)));
    } else box.append(small("目前没有可改造、供货或回收的饰品。"));
    box.append(text("回收进度 " + (saved.exp || 0) + " / " + config.threshold + " · 满额额外获得 " + items(config.bonus)));
    if (saved.lastTransfer) box.append(small("上次回收所得 " + items(saved.lastTransfer.items)));
    const roster = entries(state.world?.avatars).map(([id]) => [id, "角色 #" + id]);
    if (roster.length) {
      const actor = select("推荐换装角色", roster), changes = div("");
      actor.addEventListener("change", () => changes.replaceChildren());
      const preview = button("预览推荐换装", () => {
        const avatarId = +actor.value;
        return previewGear("reclamation.equip", {avatarId}, changes, () => +actor.value === avatarId);
      });
      box.append(row(info("推荐换装", "按角色筛选条件、等级和升阶推荐，不取用其他角色穿戴的饰品。"), actor, preview), changes);
    }
    return box;
  }

  function equipmentBench(state) {
    const all = entries(state.equipment?.items);
    if (!all.length) return null;
    const names = all.map(([id, item]) => [id, "装备 #" + id + " · 型号 " + item.itemId + (item.locked ? " · 已锁定" : "")]);
    const pick = adventurePicker("equipment", "管理装备", names);
    const id = +pick.value, item = state.equipment.items[id];
    const base = catalog.equipment.types[item.itemId], type = base?.slot === item.slot && base;
    const spec = type && catalog.gear?.types?.[item.itemId], meta = state.gear?.items?.[id] || {};
    const part = spec?.kind === "artifact";
    const kind = part ? "饰品 · 套装 " + spec.setId : spec ? "武器" : "装备";
    const title = kind + " · 槽位 " + item.slot + " · 等级 " + item.level;
    const actions = [button(item.locked ? "解锁装备" : "锁定装备", () =>
      change("equipment.lock", {id, locked: !item.locked}, "装备锁定状态已更新"))];
    if (item.avatarId) actions.push(button("卸下装备", () => change("equipment.unequip", {id}, "装备已卸下"), "quiet"));
    if (part) actions.push(button(meta.favorite ? "取消收藏" : "收藏饰品", () =>
      change("gear.favorite", {id, favorite: !meta.favorite}, "收藏已更新")));
    const titleRow = row(info(title, item.avatarId ? "角色 #" + item.avatarId + " 穿戴中" : "存放在仓库"), ...actions);
    const pane = panel("装备工坊", label("管理装备", pick), titleRow);
    const props = state.reclamation?.items?.[id];
    if (part && props?.itemId === item.itemId) pane.append(small("主属性 #" + props.main +
      " · 附加属性 " + props.append.map(p => "#" + p).join("、")));
    const cost = type?.costs?.[item.level - 1];
    if (cost) pane.append(row(info("强化至 " + (item.level + 1) + " 级", "消耗 " + items(cost)),
      button("强化装备", () => part ? change("gear.upgrade", {id, items: cost}, "饰品已强化") :
        change("equipment.enhance", {id}, "装备已强化"))));
    if (spec?.promotions) {
      const rank = meta.promotion || 0, step = spec.promotions[rank];
      const current = info("升阶 " + rank + " / " + spec.promotions.length,
        step ? "需要等级 " + step.level + " · 消耗 " + items(step.cost) : "已达上限");
      const raise = button("装备升阶", () => change("gear.promote", {id, kind: spec.kind}, "升阶成功"));
      raise.disabled = !step || item.level < step.level;
      pane.append(row(current, raise));
    }
    if (spec?.refinements) {
      const rank = meta.refinement || 0, step = spec.refinements[rank];
      const eligible = all.filter(([key, other]) => +key !== id && other.itemId === item.itemId &&
        other.slot === item.slot && other.level === 1 && !other.locked && !other.avatarId &&
        !state.gear?.items?.[key]?.promotion && !state.gear?.items?.[key]?.refinement && !state.gear?.items?.[key]?.favorite);
      const desc = info("精炼 " + rank + " / " + spec.refinements.length, step ?
        "消耗 " + items(step.cost) + " 和 " + step.copies + " 件同型号初始武器" : "已达上限");
      if (step && eligible.length >= step.copies) {
        const copies = select("精炼材料装备", eligible.map(([key]) => [key, "装备 #" + key]));
        copies.multiple = step.copies > 1;
        const refine = button("精炼武器", () => {
          const ids = Array.from(copies.selectedOptions, entry => +entry.value);
          if (ids.length !== step.copies) return message("请选择 " + step.copies + " 件材料装备。", true);
          if (confirm("将永久消耗装备 #" + ids.join("、#") + " 和 " + items(step.cost) + "，确定精炼吗？")) {
            return change("gear.refine", {id, copies: ids}, "武器已精炼");
          }
        });
        pane.append(row(desc, copies, refine));
      } else pane.append(row(desc, tag(step ? "可用 " + eligible.length + " 件" : "已达上限")));
    }
    if (type?.salvage) {
      const salvage = button("分解装备", () => {
        if (!confirm("永久分解装备 #" + id + " 并获得 " + items(type.salvage) + " 吗？强化材料不会退回。")) return;
        return part ? change("gear.salvage", {ids: [id]}, "饰品已分解") : change("equipment.salvage", {id}, "装备已分解");
      }, "danger");
      salvage.disabled = !!(item.locked || item.avatarId || meta.favorite ||
        (catalog.reclamation?.scheduleId && state.reclamation?.pending?.id === id));
      pane.append(row(info("分解可得 " + items(type.salvage), "仅限未穿戴、未锁定且未收藏的装备。"), salvage));
    }
    if (part && entries(state.world?.avatars).length) pane.append(gearPreferences(state, type, spec));
    return pane;
  }

  function challenge(state) {
    const config = catalog.challenge || {};
    const {active, last, pending, draft, records} = state.challenge || {};
    const pane = make("section", "panel stack");
    const act = (action, args, feedback) => explore("challenge." + action, args, feedback);
    const roster = entries(state.world?.avatars).map(([id]) => [id, "角色 #" + id]);
    const names = ids => ids.map(id => "#" + id).join("、");
    const encounters = active?.definition.encounters || catalog.combat?.encounters || {};
    const encounter = round => encounters[round.encounterId]?.name || "关卡 #" + round.encounterId;
    const history = run => (run.results || []).map(result =>
      "第 " + result.roundId + " 轮 " + result.turns + " 回合").join(" · ");
    function teamFields(roundId, ids) {
      const controls = Array.from({length: 4}, (_, i) => {
        const input = select("第 " + roundId + " 轮队员 " + (i + 1), [["", "空位"], ...roster]);
        input.value = String(ids?.[i] || "");
        return input;
      });
      const view = div("battle-setup", ...controls);
      return {view, value: () => controls.filter(input => input.value).map(input => +input.value)};
    }
    function valid(teams) {
      if (teams.some(ids => !ids.length)) {
        message("每轮请至少选择一名角色。", true);
        return false;
      }
      const all = teams.flat();
      if (new Set(all).size !== all.length) {
        message(failures.DUPLICATE_AVATAR, true);
        return false;
      }
      return true;
    }

    if (active) {
      const {definition, roundId, teams, retries, phase} = active;
      const title = definition.title + " · 第 " + roundId + " / " + definition.rounds.length + " 轮";
      const stats = small("累计 " + active.turns + " 回合 · 已重试 " + retries + " / " + definition.maxRetries);
      const replay = button("重试本轮", () => {
        if (!confirm("确定重新开始本轮吗？已用回合仍计入总数。")) return;
        journey.actor = journey.target = 0;
        return act("retry", {}, "已重新开始本轮");
      });
      replay.disabled = retries >= definition.maxRetries;
      if (phase === "fighting") {
        const fight = fightPanel(active.fight, title, "challenge");
        fight.append(div("tools", stats, replay));
        return fight;
      }
      pane.append(info(title, history(active)), stats);
      for (const [i, round] of definition.rounds.entries()) {
        const line = info("第 " + (i + 1) + " 轮 · " + encounter(round), names(teams[i]));
        if (phase === "ready" && roundId === 1) {
          const fields = teamFields(i + 1, teams[i]);
          const save = button("更新第 " + (i + 1) + " 轮阵容", () => {
            const next = teams.slice();
            next[i] = fields.value();
            if (valid(next)) return act("round", {roundId: i + 1, avatarIds: next[i]}, "本轮阵容已更新");
          });
          line.append(make("details", "route-planner", make("summary", "", "调整第 " + (i + 1) + " 轮阵容"),
            div("stack", fields.view, save)));
        }
        pane.append(line);
      }
      const actions = div("tools");
      if (phase === "ready") {
        actions.append(button("开始第 " + roundId + " 轮", () => {
          journey.actor = journey.target = 0;
          return act("start", {}, "本轮战斗开始");
        }, "primary"));
      } else {
        pane.append(text(replay.disabled ? "本轮失败，已用完重试次数。" : "本轮失败，可以重试。"));
        actions.append(replay);
      }
      actions.append(button("终止连战", () => {
        if (confirm("确定结束连战并放弃本次进度吗？")) return act("terminate", {}, "已终止连战");
      }, "danger"));
      pane.append(actions);
      return pane;
    }

    if (last) pane.append(div("battle-result", make("h3", "", last.result === "win" ? "连战通关" : "连战已终止"),
      text("难度 #" + last.difficulty + " · 共 " + last.turns + " 回合"), small(history(last))));
    if (pending) pane.append(row(info("难度 #" + pending.difficulty + " · 首通奖励", items(pending.items)),
      button("领取连战奖励", () => act("claim", {}, "连战奖励已入包"))));
    if (!entries(config.difficulties).length) return pane;
    const current = draft?.scheduleId === config.scheduleId ? draft : null;
    if (!journey.difficulty && current) journey.difficulty = String(current.difficulty);
    const pick = adventurePicker("difficulty", "连战难度", entries(config.difficulties).map(([id, def]) => [id, def.title]));
    const difficulty = +pick.value, def = config.difficulties[difficulty];
    const record = records?.[config.scheduleId]?.[difficulty];
    const teams = current?.difficulty === difficulty ? current.teams : null;
    pane.append(info(config.title, "每轮选择 1 至 4 名角色，角色不能重复出战。整场可重试 " + def.maxRetries + " 次。"),
      label("连战难度", pick));
    if (record) pane.append(text("已通关 " + record.clears + " 次 · 最快 " + record.bestTurns + " 回合"));
    else if (def.firstRewards) pane.append(text("首通奖励　" + items(def.firstRewards)));
    if (pending) return pane;
    const level = Math.max(...def.rounds.map(round => encounters[round.encounterId]?.minLevel || 1));
    if (state.profile.level < level) {
      pane.append(hint("玩家等级达到 " + level + " 后可挑战该难度。"));
      return pane;
    }
    if (roster.length < def.rounds.length) {
      pane.append(hint("该难度至少需要 " + def.rounds.length + " 名不同角色。"));
      return pane;
    }
    const fields = def.rounds.map((round, i) => {
      const selections = teamFields(i + 1, teams?.[i] || [roster[i][0]]);
      pane.append(div("stack", make("h3", "", "第 " + (i + 1) + " 轮 · " + encounter(round)), selections.view));
      return selections;
    });
    const submit = action => {
      const teams = fields.map(group => group.value());
      if (valid(teams)) return act(action, {difficulty, teams}, action === "team" ? "连战阵容已保存" : "已进入连战");
    };
    pane.append(div("tools", button("保存连战阵容", () => submit("team")),
      button("进入连战", () => submit("enter"), "primary")));
    return pane;
  }

  function tower(state) {
    const time = now(), prior = state.tower;
    const saved = prior?.endsAt > time ? prior : null;
    const config = saved?.definition || catalog.tower;
    const open = config?.startsAt <= time && time < config.endsAt;
    const run = saved?.active, records = saved?.floors || {}, pending = prior?.pending || {};
    const pane = make("section", "panel stack");
    const act = (action, args, success) => explore("tower." + action, args, success);
    if (!open) pane.append(hint("当前没有开放的试炼。"));
    for (const [key, grant] of entries(pending)) {
      pane.append(row(info("第 " + key + " 层" + (grant.includesStars ? " · 含星级奖励" : ""), items(grant.items)),
        button("领取第 " + key + " 层奖励", () => act("claim", {floorId: +key}, "试炼奖励已入包"))));
    }
    if (!open) return pane;
    const end = saved?.endsAt || Math.min(config.endsAt,
      config.startsAt + (Math.floor((time - config.startsAt) / config.cycleSeconds) + 1) * config.cycleSeconds);
    const caption = info(config.title, "本期截止 " + when(end));
    const buffs = config.buffs;
    if (run) {
      const floor = config.floors[run.floorId], level = floor.levels[run.levelIndex - 1];
      const name = "第 " + run.floorId + " 层 · " + floor.title + " · 第 " + run.levelIndex + " / " + floor.levels.length + " 关";
      const goal = small("通关得一星，" + level.parTurns + " 回合内通关、全队剩余生命至少 " + level.minHpPercent + "% 各加一星。");
      if (run.phase === "fighting") {
        const fight = fightPanel(run.fight, name, "tower");
        fight.prepend(div("tools", tag(buffs[run.buffId].title), goal));
        return fight;
      }
      const encounter = config.encounters[level.encounterId];
      pane.append(caption, info(name, encounter.name + " · 出战 " + run.members.map(m => "#" + m.avatarId).join("、")), goal);
      if (run.levels.length) pane.append(text(run.levels.map((result, i) =>
        "第 " + (i + 1) + " 关 " + result.stars + " 星").join(" · ")));
      if (run.phase === "selected") {
        pane.append(button("进入第 " + run.levelIndex + " 关", () => act("enter", {}, "请选择本关增益"), "primary"));
      } else {
        const choices = div("tools");
        for (const id of run.buffIds) {
          const buff = buffs[id];
          const title = buff.title + " · 敌方" + (buff.effect === "reduceHp" ? "生命" : "攻击") + "降低 " + buff.percent + "%";
          choices.append(button(title, () => {
            journey.actor = journey.target = 0;
            return act("buff", {buffId: id}, "本关挑战开始");
          }));
        }
        pane.append(make("h3", "", "选择本关增益"), choices);
      }
      const actions = div("tools", button("退出本层", () => {
        if (confirm("退出会放弃本次进度，确定退出吗？")) return act("retreat", {}, "已退出本层");
      }, "danger"));
      if (run.levelIndex > 1 || run.phase === "choice") actions.append(button("从首关重试", () => {
        if (confirm("放弃本次星级，从首关重新开始吗？")) return act("enter", {restart: true}, "已返回首关");
      }, "quiet"));
      pane.append(actions);
      return pane;
    }
    pane.append(caption);
    if (saved?.last) {
      const {floorId, result, stars} = saved.last;
      pane.append(tag("第 " + floorId + " 层 · " + (result === "win" ? "通关 " + stars + " 星" :
        result === "retreat" ? "已退出" : "挑战失败")));
    }
    const floors = entries(config.floors).map(([id, def]) => [id, "第 " + id + " 层 · " + def.title]);
    const pick = adventurePicker("floor", "试炼楼层", floors);
    const floorId = +pick.value, floor = config.floors[floorId], stats = records[floorId];
    const teams = entries(state.world?.teams).filter(([, team]) => team.avatarIds.length);
    const members = entries(state.world?.avatars).map(([id]) => ["a" + id, "角色 #" + id]);
    const choices = teams.map(([id, t]) => ["t" + id, (t.name || "队伍 #" + id) + " · " + t.avatarIds.map(a => "#" + a).join("、")]);
    const picker = adventurePicker("towerTeam", "试炼阵容", [...choices, ...members]);
    pane.append(div("battle-setup", label("试炼楼层", pick), label("试炼阵容", picker)));
    const encounters = config.encounters || catalog.combat.encounters;
    pane.append(div("wave-list", ...floor.levels.map((level, i) =>
      div("wave", tag("第 " + (i + 1) + " 关"), text(encounters[level.encounterId].name +
        " · " + level.parTurns + " 回合 · 剩余生命 " + level.minHpPercent + "%")))));
    if (stats) pane.append(text("已通关 " + stats.clears + " 次 · 最佳 " + stats.bestStars + " 星 · " + stats.bestTurns + " 回合"));
    pane.append(text("本期单次达到 " + floor.requiredStars + " 星可领一次　" + items(floor.starRewards) +
      (stats?.starEarnedAt != null ? " · 已达成" : "")));
    if (floor.repeatRewards) pane.append(text("每次通关　" + items(floor.repeatRewards)));
    if (!picker.value) pane.append(hint("获得角色后即可挑战。"));
    else if (floorId > 1 && !records[floorId - 1]) pane.append(tag("请先通关上一层"));
    else if (pending[floorId]) pane.append(tag("请先领取本层奖励"));
    else pane.append(button("挑战本层", () => {
      const key = picker.value.slice(1);
      const avatarIds = picker.value.startsWith("t") ? state.world.teams[key].avatarIds : [+key];
      return act("select", {floorId, avatarIds}, "已确定试炼阵容");
    }, "primary"));
    return pane;
  }

  function equipmentAdvisor(state) {
    const members = entries(state.world?.avatars), gear = state.equipment?.items || {};
    if (!members.length) return null;
    const box = make("details", "panel guide", make("summary", "", "装备与培养建议"));
    box.id = "advisor";
    box.open = !!$(box.id)?.open;
    const options = members.map(([id, hero]) => [id, "角色 #" + id + " · 等级 " + (hero.level || 1)]);
    const pick = adventurePicker("advisorMember", "建议角色", options);
    const report = div("stack");
    const reason = value => failures[value] || ({
      LEVEL_REQUIRED: "角色等级不足", PROMOTION_REQUIRED: "突破阶数不足", INSUFFICIENT_ITEMS: "材料不足"
    }[value] || "当前暂不可用");
    const calculate = button("查看培养建议", async () => {
      const avatarId = +pick.value, version = etag, owner = player.uid;
      report.replaceChildren();
      const response = await request("/api/v1/advisor?avatarId=" + avatarId);
      const {data} = response, advice = data.advice;
      const current = () => report.isConnected && etag === version && player.uid === owner &&
        data.uid === owner && data.version === player.version && response.etag === version &&
        +pick.value === avatarId && advice?.avatarId === avatarId;
      const worn = new Map(entries(gear).filter(([, item]) => item.avatarId === avatarId)
        .map(([id, item]) => [item.slot, +id]));
      const valid = () => current() && Array.isArray(advice.ids) && Array.isArray(advice.changes) &&
        advice.ids.length === advice.changes.length && new Set(advice.ids).size === advice.ids.length &&
        advice.changes.every(part => {
          const item = gear[part.id];
          return advice.ids.includes(part.id) && item && (!item.avatarId || item.avatarId === avatarId) &&
            part.before === (worn.get(part.slot) || 0) && part.itemId === item.itemId &&
            part.slot === item.slot && part.level === item.level && part.locked === item.locked;
        });
      if (!valid()) return message("装备或角色已变化，请刷新后重新查看建议。", true);
      const stats = (field, label) => {
        const delta = advice.delta[field];
        return label + " " + advice.current[field] + " → " + advice.projected[field] + "（" +
          (delta > 0 ? "+" : "") + delta + "）";
      };
      const score = info("角色 #" + avatarId + " · 推荐整套装备", [
        stats("attack", "攻击"), stats("defense", "防御"), stats("maxHp", "生命")
      ].join(" · "));
      const proposal = div("proposal", score);
      for (const part of advice.changes) {
        const desc = info("槽位 " + part.slot + " · " + (part.before ? "#" + part.before : "空") + " → #" + part.id,
          "型号 " + part.itemId + " · 等级 " + part.level + " · 升阶 " + (part.promotion || 0) +
          " · 精炼 " + (part.refinement || 0) + (part.locked ? " · 锁定" : "") + (part.favorite ? " · 收藏" : ""));
        proposal.append(row(desc, tag(part.changed ? "更换" : "保持")));
      }
      if (advice.canWear && advice.ids.length) {
        const wear = button("确认穿戴推荐整套", () => {
          if (!valid()) return message("角色或装备已变化，请刷新后重新查看建议。", true);
          return change("advisor.wear", {avatarId, ids: advice.ids}, "已穿戴建议中的整套装备");
        }, "primary");
        proposal.append(div("tools", wear, button("取消整套建议", () => report.replaceChildren(), "quiet")));
      } else proposal.append(small(reason(advice.reason)));
      report.append(proposal);
      if (advice.weapons?.length) report.append(small("建议中的武器型号　" + advice.weapons.join("、")));
      if (advice.skills?.length || advice.talent) report.append(small("各项培养建议按当前穿戴和背包分别计算。"));
      const training = (title, step, effect) => {
        const details = info(title, (step.ready ? effect + " · " : "") + "消耗 " + items(step.cost));
        if (step.minLevel || step.minPromoteLevel) details.append(small("需等级 " + (step.minLevel || 1) +
          " · 突破 " + (step.minPromoteLevel || 0) + " 阶"));
        if (step.ready) {
          const go = button("前往角色培养", () => {
            trainedAvatar = String(avatarId);
            render();
            adventureFocus("training-actor");
          }, "quiet");
          report.append(row(details, go));
        } else report.append(row(details, small(reason(step.reason))));
      };
      for (const skill of advice.skills || []) training("技能 #" + skill.skillId + " · " + skill.oldLevel +
        " → " + skill.nextLevel, skill, "攻击 +" + skill.attackGain);
      if (advice.talent) training("天赋 #" + advice.talent.talentId, advice.talent,
        "生命 +" + advice.talent.hpGain + " · 防御 +" + advice.talent.defenseGain);
    });
    box.append(row(info("整套建议", "按攻击、防御、生命和替换件数推荐。保留锁定和收藏状态，不拆用其他角色的装备。培养需另行操作。"),
      pick, calculate), report);
    return box;
  }

  function team(state) {
    const world = state.world || {};
    const rosters = list(panel("队伍"), entries(world.teams), ([id, t]) => {
      const members = t.avatarIds.map(a => "#" + a).join("、") || "尚未编入成员";
      const current = world.activeTeamId === Number(id);
      const controls = [];
      if (current) {
        for (const a of t.avatarIds) {
          controls.push(world.activeAvatarId === a ? tag("当前 #" + a) :
            button("切换 #" + a, () => change("team.switch", {avatarId: a})));
        }
      } else if (t.avatarIds.length) {
        controls.push(button("使用队伍", () => change("team.select", {teamId: Number(id)})));
      }
      return row(info(t.name || "队伍 #" + id, members), ...controls);
    }, "暂无队伍。获得首个角色后会自动建队。");
    const jobs = state.expeditions || {};
    const routes = catalog.expeditions.routes || {};
    const max = catalog.expeditions.limit || 0;
    const log = panel("离线派遣    " + entries(jobs).length + " / " + max);
    for (const [key, job] of entries(jobs)) {
      const ready = now() >= job.finishAt;
      const caption = ready ? "领取奖励" : "召回";
      log.append(row(info("角色 #" + key + " · 路线 " + job.routeId, when(job.finishAt) + " 完成"),
        button(caption, () => {
          if (ready || confirm("提前召回不会获得奖励。确定召回吗？")) {
            return change(ready ? "expedition.claim" : "expedition.recall", {avatarId: Number(key)});
          }
        })));
    }
    const free = entries(world.avatars).filter(([a]) => !jobs[a]).map(([a]) => [a, "角色 #" + a]);
    const options = [];
    for (const [id, route] of entries(routes)) {
      if (state.profile.level < (route.minLevel || 1) || Object.values(jobs).some(j => j.routeId === +id)) continue;
      for (const [hours, rewards] of entries(route.hours)) {
        options.push([id + "/" + hours, "路线 " + id + " · " + hours + " 小时 · " + items(rewards)]);
      }
    }
    if (entries(jobs).length < max && free.length && options.length) {
      const member = select("选择角色", free);
      const itinerary = select("选择路线", options);
      log.append(div("stack", label("角色", member), label("路线与奖励", itinerary),
        button("开始派遣", () => {
          const [routeId, hours] = itinerary.value.split("/").map(Number);
          return change("expedition.start", {routeId, hours, avatarId: +member.value}, "派遣已开始");
        }, "primary")));
    } else if (!entries(jobs).length) {
      log.append(hint(max ? "暂无可派遣的角色或路线。" : "本服暂未开启派遣。"));
    }
    const result = [div("grid", rosters, log)];
    const eligible = entries(world.avatars).filter(([id]) => catalog.training?.[id]);
    const guide = equipmentAdvisor(state);
    if (guide) result.push(guide);
    const gear = fittingRoom(world.avatars, state.equipment?.items);
    if (gear) result.push(gear);
    const growth = avatarGrowth(state);
    if (growth) result.push(growth);
    if (eligible.length) result.push(training(eligible));
    const bench = equipmentBench(state);
    if (bench) result.push(bench);
    const recycle = reclamation(state);
    if (recycle) result.push(recycle);
    return result;
  }

  async function previewGear(action, args, target, stillValid) {
    const version = etag;
    const response = await request("/api/v1/actions/preview", "POST", {action, args}, version);
    const valid = () => target.isConnected && version === etag && stillValid();
    if (!valid()) return;
    const proposed = response.data;
    if (!proposed.preview || proposed.version !== player.version) throw new Error("Invalid preview");
    const owner = id => id ? "角色 #" + id : "仓库";
    const lock = action === "presets.protect";
    const changes = [];
    for (const [id, item] of entries(player.state.equipment.items)) {
      const next = proposed.state.equipment.items[id];
      if (lock && next.locked && !item.locked) changes.push("装备 #" + id + " · 型号 " + item.itemId + " · " + owner(item.avatarId));
      if (!lock && item.avatarId !== next.avatarId) {
        changes.push("装备 #" + id + "　" + owner(item.avatarId) + " → " + owner(next.avatarId));
      }
    }
    if (!changes.length) return target.replaceChildren(hint("当前装备无需变更。"));
    const summary = div("proposal", make("strong", "", (lock ? "锁定预览" : "换装预览") + " · " + changes.length + " 件 · 尚未保存"));
    list(summary, changes, text);
    const confirmName = lock ? "确认批量锁定" : action === "reclamation.equip" ? "确认推荐换装" :
      action === "presets.use" ? "确认应用方案" : "确认换装";
    const submit = button(confirmName, () => {
      if (!valid()) return target.replaceChildren();
      return change(action, args, lock ? "已锁定所选装备" : "已保存换装方案");
    }, "primary");
    summary.append(div("tools", submit, button("取消预览", () => target.replaceChildren(), "quiet")));
    target.replaceChildren(summary);
  }

  function loadoutManager(member, gear, requestArgs) {
    const box = make("details", "route-planner", make("summary", "", "保存与应用换装方案"));
    box.id = "loadouts";
    box.open = $(box.id)?.open || false;
    const body = div("stack");
    const changes = div("");
    box.append(body, changes);
    function fill() {
      const avatarId = +member.value;
      const saved = player.state.presets?.loadouts?.[avatarId] || {};
      const pick = select("方案编号", Array.from({length: 8}, (_, i) =>
        [i + 1, "方案 " + (i + 1) + " · " + (saved[i + 1]?.name || "空")]));
      pick.value = journey.loadout || "1";
      const editor = div("stack");
      function choose() {
        changes.replaceChildren();
        journey.loadout = pick.value;
        const args = {avatarId, index: +pick.value};
        const existing = saved[pick.value];
        const name = profileField("方案名称", existing?.name || "", 32, true);
        const save = button("保存换装方案", () => {
          if (!name.reportValidity()) return;
          const chosen = requestArgs().ids;
          const changed = new Set(chosen.map(id => gear[id].slot));
          const held = entries(gear).filter(([, item]) => item.avatarId === avatarId && !changed.has(item.slot));
          const ids = [...chosen, ...held.map(([id]) => +id)];
          if (!ids.length) return message("请先选择装备。", true);
          if (existing && !confirm("确定覆盖「" + existing.name + "」吗？")) return;
          return change("presets.save", {...args, name: name.value, ids}, "换装方案已保存");
        });
        const actions = div("tools", save);
        editor.replaceChildren(text("保存当前试穿的组合，未调整的槽位沿用现有装备。保存时不改变穿戴。"),
          label("方案名称", name), actions);
        if (!existing) return;
        editor.prepend(text("已保存　" + existing.ids.map(id => "装备 #" + id).join("、")));
        actions.append(button("预览方案", () => previewGear("presets.use", args, changes,
          () => avatarId === +member.value && args.index === +pick.value), "primary"),
          button("删除换装方案", () => {
            if (confirm("确定删除「" + existing.name + "」吗？")) return change("presets.delete", args, "方案已删除");
          }, "danger"));
      }
      pick.addEventListener("change", choose);
      choose();
      body.replaceChildren(label("方案编号", pick), editor);
    }
    member.addEventListener("change", fill);
    fill();
    return box;
  }

  function advancedLockRule(saved, properties) {
    const body = div("stack", text("每个槽位单独匹配。主属性任选其一，必需附加属性须全部具备，可选附加属性须达到所填数量。不限制的槽位不参与锁定。"));
    const details = make("details", "route-planner", make("summary", "", "高级条件"), body);
    const slots = new Map();
    for (const key of properties.keys()) {
      const [slot, prop] = key.split("/").map(Number);
      if (!slots.has(slot)) slots.set(slot, []);
      slots.get(slot).push(prop);
    }
    const controls = [];
    for (const [slot, tags] of slots) {
      const title = "槽位 " + slot;
      const main = saved.main.find(row => row.slot === slot)?.properties || [];
      const append = saved.append.find(row => row.slot === slot);
      const fields = div("grid");
      const rows = tags.map(prop => {
        const name = title + " · 属性 #" + prop;
        const field = select(name, [["", "不限制"], ["main", "主属性"], ["required", "必需附加"], ["optional", "可选附加"]]);
        field.value = main.includes(prop) ? "main" : append?.required.includes(prop) ? "required" :
          append?.optional.includes(prop) ? "optional" : "";
        fields.append(label(name, field));
        return {prop, field};
      });
      const caption = title + " · 可选至少匹配";
      const count = integerField(caption, append?.minimum || 0, 0, tags.length);
      const read = key => rows.filter(row => row.field.value === key).map(row => row.prop);
      const validate = () => {
        const n = read("optional").length;
        count.max = String(n);
        count.disabled = !n;
        if (!n) count.value = "0";
        count.min = n && !read("required").length ? "1" : "0";
        if (count.value === "0" && count.min === "1") count.value = "1";
      };
      fields.addEventListener("change", validate);
      validate();
      fields.append(label(caption, count));
      controls.push({slot, count, read});
      body.append(fields);
    }
    body.append(button("保存高级条件", () => {
      const main = [], append = [];
      for (const {slot, count, read} of controls) {
        if (!count.reportValidity()) return;
        const properties = read("main"), required = read("required"), optional = read("optional");
        if (properties.length) main.push({slot, properties});
        if (required.length || optional.length) append.push({slot, required, optional, minimum: count.valueAsNumber});
      }
      if (!main.length && !append.length) return message("请至少选择一个匹配条件。", true);
      if (main.length > 16 || append.length > 16 ||
          main.some(row => row.properties.length > 16) || append.some(row => row.required.length > 16 || row.optional.length > 16))
        return message("同一类条件最多设置 16 个槽位，每槽每类最多 16 个属性。", true);
      return change("presets.scheme", {setId: saved.setId, index: saved.index, main, append}, "高级条件已保存");
    }, "primary"));
    return details;
  }

  function lockManager() {
    const saved = player.state.presets || {};
    const pane = make("details", "route-planner", make("summary", "", "批量锁定装备"));
    pane.id = "lock-manager";
    pane.open = $(pane.id)?.open || false;
    const options = div("tools"), preview = div("");
    for (const [i, label] of ["正在穿戴", "已强化、升阶或精炼", "换装方案引用", "已收藏"].entries()) {
      const enabled = !!saved.options?.[i + 1];
      const toggle = button((enabled ? "停用" : "启用") + " · " + label, () =>
        change("presets.option", {optionId: i + 1, enabled: !enabled}, "锁定策略已更新"), enabled ? "" : "quiet");
      toggle.setAttribute("aria-pressed", String(enabled));
      options.append(toggle);
    }
    const selectors = div("grid");
    const slots = new Set([...Object.values(catalog.equipment.types).map(item => item.slot),
      ...Object.keys(saved.filters || {}).map(Number)]);
    const filters = [...slots].sort((a,b) => a-b).map(slot => {
      const title = "锁定槽位 " + slot;
      const pick = select(title, [["", "全部"], ["1", "仅闲置"], ["2", "仅穿戴"], ["3", "忽略此槽"]]);
      pick.value = String(saved.filters?.[slot] || "");
      selectors.append(label(title, pick));
      return [slot, pick];
    });
    const values = () => Object.fromEntries(filters.filter(([, field]) => field.value).map(([id, field]) => [id, +field.value]));
    const save = button("保存锁定筛选", () => change("presets.filter", {slots: values()}, "锁定筛选已保存"));
    const review = button("预览批量锁定", () => previewGear("presets.protect", {}, preview, () => !review.disabled), "primary");
    selectors.addEventListener("change", () => {
      preview.replaceChildren();
      review.disabled = JSON.stringify(values()) !== JSON.stringify(saved.filters || {});
    });
    const body = div("stack", text("启用策略后，先保存槽位筛选，再预览并确认。锁定操作不会解锁已有装备。"),
      options, selectors, div("tools", save, review), preview);
    const sets = new Map();
    for (const [id, type] of entries(catalog.gear?.types)) {
      if (!type.setId) continue;
      if (!sets.has(type.setId)) sets.set(type.setId, new Map());
      const slot = catalog.equipment.types[id].slot;
      for (const prop of type.properties || []) sets.get(type.setId).set(slot + "/" + prop, "槽位 " + slot + " · 主属性 #" + prop);
    }
    if (sets.size) {
      const set = select("锁定套装", [...sets.keys()].map(id => [id, "套装 #" + id]));
      if (sets.has(+journey.lockSet)) set.value = journey.lockSet;
      const controls = div("stack");
      const fill = () => {
        const setId = +set.value;
        journey.lockSet = set.value;
        const disabled = saved.disabledSets?.[setId] === true;
        const scheme = saved.schemes?.[setId] || {};
        const index = select("规则位置", Array.from({length: 8}, (_, i) =>
          [i + 1, "规则 " + (i + 1) + (scheme[i + 1] ? " · 已保存" : " · 空")]));
        index.value = journey.lockRule || "1";
        const main = select("主属性条件", [...sets.get(setId)]);
        const advanced = div("");
        const remove = button("删除套装规则", () => {
          if (confirm("确定删除所选套装规则吗？")) return change("presets.scheme.delete", {setId, index: +index.value}, "规则已删除");
        }, "danger");
        const pick = () => {
          journey.lockRule = index.value;
          const record = scheme[index.value];
          advanced.replaceChildren();
          if (record) advanced.append(advancedLockRule(record, sets.get(setId)));
          const current = record?.main?.[0];
          remove.disabled = !scheme[index.value];
          if (current) main.value = current.slot + "/" + current.properties[0];
        };
        index.addEventListener("change", pick);
        pick();
        controls.replaceChildren(button(disabled ? "允许套装使用通用策略" : "套装停用通用策略", () =>
          change("presets.default", {setId, enabled: !!disabled}, "套装通用策略已更新")),
          div("grid", label("规则位置", index), label("主属性条件", main)),
          div("tools", button("保存套装规则", () => {
            if (!main.value) return message("请选择主属性。", true);
            if (scheme[index.value] && !confirm("确定用所选主属性替换已有规则和附加条件吗？")) return;
            const [slot, property] = main.value.split("/").map(Number);
            return change("presets.scheme", {setId, index: +index.value, main: [{slot, properties: [property]}], append: []}, "套装规则已保存");
          }), remove), advanced);
      };
      set.addEventListener("change", fill);
      fill();
      body.append(label("锁定套装", set), controls);
    }
    pane.append(body);
    return pane;
  }

  function fittingRoom(avatars, gear) {
    const roster = entries(avatars).map(([id]) => [id, "角色 #" + id]);
    if (!roster.length || !entries(gear).length) return null;
    const owner = id => id ? "角色 #" + id : "仓库";
    const slots = new Map();
    for (const [id, item] of entries(gear)) {
      if (catalog.equipment.types[item.itemId]?.slot !== item.slot) continue;
      if (!slots.has(item.slot)) slots.set(item.slot, []);
      slots.get(item.slot).push([id, item]);
    }
    if (!slots.size) return null;
    const member = select("试穿角色", roster);
    if (avatars[journey.fittingMember]) member.value = journey.fittingMember;
    member.addEventListener("change", () => { journey.fittingMember = member.value; });
    const options = div(""), changes = div("");
    const picks = new Map();
    const requestArgs = () => ({
      avatarId: +member.value,
      ids: [...picks.values()].map(pick => +pick.value).filter(Boolean)
    });
    const preview = button("预览换装", () => {
      const args = requestArgs();
      return previewGear("equipment.loadout", args, changes, () => JSON.stringify(requestArgs()) === JSON.stringify(args));
    });
    function reset() {
      changes.replaceChildren();
      const count = requestArgs().ids.length;
      preview.disabled = !count || count > 32;
      if (count > 32) changes.append(hint("每次最多更换 32 件装备。"));
    }
    function choose() {
      picks.clear();
      options.replaceChildren();
      list(options, [...slots].sort(([a], [b]) => a - b), ([slot, items]) => {
        const current = items.find(([, item]) => item.avatarId === +member.value);
        const choices = [["", "保持原状"]];
        for (const [id, item] of items) {
          if (item.avatarId !== +member.value) {
            choices.push([id, "装备 #" + id + " · 型号 " + item.itemId + " · 等级 " + item.level + " · " + owner(item.avatarId)]);
          }
        }
        const pick = select("更换槽位 " + slot, choices);
        pick.disabled = choices.length === 1;
        picks.set(slot, pick);
        pick.addEventListener("change", reset);
        return row(info("槽位 " + slot, current ? "当前装备 #" + current[0] + " · 型号 " + current[1].itemId : "当前未穿戴"), pick);
      });
      reset();
    }
    member.addEventListener("change", choose);
    choose();
    return panel("批量换装", label("试穿角色", member), options, preview, changes,
      loadoutManager(member, gear, requestArgs), lockManager());
  }

  function training(eligible) {
    const pick = select("培养角色", eligible.map(([id, a]) => [id, "角色 #" + id + " · 等级 " + (a.level || 1)]));
    const details = div("");
    pick.id = "training-actor";
    if (eligible.some(([id]) => id === trainedAvatar)) pick.value = trainedAvatar;
    function fill() {
      trainedAvatar = pick.value;
      const avatarId = +pick.value;
      const avatar = player.state.world.avatars[avatarId];
      const config = catalog.training[avatarId];
      const level = avatar.level || 1;
      const stage = avatar.promoteLevel || 0;
      const rows = [];
      const control = (step, title, action, args) => {
        if (level < (step.minLevel || 1)) return tag("角色等级 " + step.minLevel + " 开放");
        if (stage < (step.minPromoteLevel || 0)) return tag("突破 " + step.minPromoteLevel + " 阶开放");
        return button(title, () => change(action, {avatarId, ...args}, "角色培养已更新"));
      };
      for (const [id, steps] of entries(config.skills)) {
        const oldLevel = avatar.skillLevelMap?.[id] || 1;
        const step = steps[oldLevel - 1];
        const desc = info("技能 #" + id + " · 等级 " + oldLevel, step ? "升级消耗 " + items(step.cost) : "已达当前等级上限");
        rows.push(step ? row(desc, control(step, "升级技能 #" + id, "avatar.skill", {skillId: +id, oldLevel})) : row(desc));
      }
      if (config.talents?.length) {
        const talents = avatar.talentIdList || [];
        const step = config.talents[talents.length];
        const desc = info("天赋 · 已解锁 " + talents.length + " / " + config.talents.length,
          step ? "下一项 #" + step.id + " · 消耗 " + items(step.cost) : "已解锁全部天赋");
        rows.push(step ? row(desc, control(step, "解锁天赋 #" + step.id, "avatar.talent", {talentId: step.id})) : row(desc));
      }
      if (config.friendship) {
        const current = avatar.fetterLevel || 1;
        rows.push(row(info("好感等级 " + current, "当前好感经验 " + (avatar.fetterExp || 0))));
        for (const [lv, reward] of entries(config.friendship.rewards)) {
          const got = +lv <= (avatar.fetterRewardFloor || 0) || avatar.rewardedFetterLevels?.includes(+lv);
          const action = got ? tag("已领取") : current < +lv ? tag("未达到") :
            button("领取好感奖励", () => change("avatar.friendship.claim", {avatarId, level: +lv}, "奖励已领取"));
          rows.push(row(info("好感 " + lv + " 级奖励", items(reward.items)), action));
        }
      }
      details.replaceChildren(...rows);
    }
    pick.addEventListener("change", fill);
    fill();
    return panel("角色培养", label("培养角色", pick), details);
  }

  function mail(state) {
    const letters = [...state.mail].sort((a, b) => Number(!!b.starred) - Number(!!a.starred) || b.id - a.id);
    return [list(panel("收件箱"), letters, m => {
      const desc = info(m.title, m.content);
      desc.prepend(small(m.sender + " · " + when(m.sentAt) + (m.read ? "" : " · 未读")));
      const attachment = items(m.items);
      if (attachment) desc.append(small(attachment + (m.claimed ? " · 已领取" : "")));
      const expired = m.expiresAt <= now();
      const controls = [];
      if (expired) controls.push(tag("已过期"));
      else {
        controls.push(button(m.starred ? "取消星标" : "星标", () =>
          change("mail.star", {id: m.id, starred: !m.starred}), "quiet"));
        if (!m.read) controls.push(button("标为已读", () => change("mail.read", {id: m.id}), "quiet"));
        if (attachment && !m.claimed) controls.push(button("领取附件", () => change("mail.claim", {id: m.id}, "附件已领取")));
      }
      if (expired || !attachment || m.claimed) {
        controls.push(button("删除", () => {
          if (confirm("确定删除这封邮件吗？")) return change("mail.delete", {id: m.id}, "已删除邮件");
        }, "danger"));
      }
      return row(desc, ...controls);
    }, "暂时没有邮件。")];
  }

  const social = (action, targetUid, extra = {}) => request("/api/v1/social", "POST", {action, args: {targetUid, ...extra}});
  async function loadFriends() {
    contacts = (await request("/api/v1/social")).data;
    if (chat && contacts.friends.some(f => f.uid === chat.uid)) await history(chat.uid);
    else chat = null;
  }
  async function history(uid) {
    const result = (await social("chat.history", uid, {limit: 50})).data;
    chat = {uid, ...result};
  }
  async function relation(action, uid) {
    await social("friend." + action, uid);
    await loadFriends();
    render();
    message("好友列表已更新");
  }
  // Discovery describes server partitions. Only use their names with the
  // local node. Never send a bearer token to a discovered address.
  function onlinePanel() {
    const pane = panel("在线队友");
    pane.id = "online";
    pane.tabIndex = -1;
    const update = () => {
      pane.replaceWith(onlinePanel());
      $("online").focus({preventScroll: true});
    };
    pane.append(text("新连接默认隐藏。查看列表无需公开自己。主动公开后，同一节点、分区和地区的玩家可看到你的 UID、昵称、等级和头像。"));
    if (!finder) {
      const browse = button("查找在线队友", async () => {
        const {editions, version} = (await request("/api/v1/discovery")).data;
        const routes = entries(editions).flatMap(([edition, list]) => list.map(({name}) => ({edition, region: name})));
        if (!routes.length) return message("暂无可用的分区。", true);
        finder = {routes, version, selected: 0};
        update();
      });
      pane.append(div("tools", browse));
      return pane;
    }

    const {routes, version, current} = finder;
    const selection = select("分区和地区", routes.map(({edition, region}, i) => [String(i), edition + " · " + region]));
    selection.value = String(finder.selected);
    selection.addEventListener("change", () => { finder.selected = +selection.value; });
    const path = "/api/v1/connect";
    const online = path + "/online";
    const refreshList = async after => {
      try {
        const data = (await request(online + (after ? "?after=" + after : ""))).data;
        finder.current = {edition: data.edition, region: data.region, visible: data.visible,
          peers: data.players, next: data.next, checkedAt: now()};
      } catch (error) {
        if (["CONNECTION_REQUIRED", "SCENE_NOT_READY"].includes(error.code)) finder.current = null;
        update();
        throw error;
      }
      update();
    };
    const connect = button(current ? "切换分区" : "连接并查看", async () => {
      const selected = routes[+selection.value];
      const args = {...selected, version};
      if (current && current.edition === args.edition && current.region === args.region) return refreshList();
      const begin = restart => request(path + "/web", "POST", restart ? {...args, restart: true} : args);
      let reply;
      try {
        reply = await begin(false);
      } catch (error) {
        if (error.code !== "CONNECTION_IN_USE") throw error;
        if (!confirm("已有其他分区的连接。确定断开旧连接并切换到所选地区吗？新连接将默认隐藏。")) return;
        reply = await begin(true);
      }
      finder.current = {...selected, visible: reply.data.visible};
      await refreshList();
    });
    pane.append(row(label("分区和地区", selection), connect));
    if (!current) {
      pane.append(small("恢复同一分区的现有连接时，会保留该连接的公开设置。"));
      return pane;
    }

    const visible = current.visible;
    const toggle = button(visible === false ? "公开我的资料" : "隐藏我的资料", async () => {
      const share = visible === false;
      if (share && !confirm("确定在「" + current.edition + " · " + current.region +
          "」公开 UID、昵称、等级和头像吗？可以随时隐藏，断开连接后也会隐藏。")) return;
      try {
        const reply = await request(online, "POST", {visible: share});
        current.visible = reply.data.visible;
      } catch (error) {
        current.visible = null;
        if (["CONNECTION_REQUIRED", "SCENE_NOT_READY"].includes(error.code)) finder.current = null;
        update();
        throw error;
      }
      update();
      message(current.visible ? "你的资料已公开" : "你的资料已隐藏");
    });
    const close = button("断开并隐藏", async () => {
      await request(path, "DELETE");
      finder = null;
      update();
      message("已断开连接");
    }, "quiet");
    const privacy = visible === false ? "我的资料已隐藏" : visible ? "我的资料已公开" : "公开状态待确认，请刷新列表";
    pane.append(row(info(current.edition + " · " + current.region, privacy), toggle, close));
    if (current.checkedAt) pane.append(small("列表更新于 " + when(current.checkedAt)));
    for (const peer of current.peers || []) {
      const detail = info(peer.nickname, "UID " + peer.uid + " · 等级 " + peer.level);
      if (contacts.friends.some(friend => friend.uid === peer.uid)) pane.append(row(detail, tag("已是好友")));
      else pane.append(row(detail, button("填入 UID " + peer.uid, () => {
        $("friend-uid").value = String(peer.uid);
        $("friend-uid").focus();
      }, "quiet")));
    }
    if (!current.peers?.length) pane.append(hint(current.peers ? "本页暂无公开的在线队友。" : "请刷新列表。"));
    const controls = div("tools", button("刷新在线列表", () => refreshList(), "quiet"));
    if (current.next) controls.append(button("下一页队友", () => refreshList(current.next)));
    pane.append(controls);
    return pane;
  }

  function visitChart(placements) {
    const svg = (name, attrs) => {
      const node = document.createElementNS("http://www.w3.org/2000/svg", name);
      for (const [key, value] of entries(attrs)) node.setAttribute(key, value);
      return node;
    };
    // Allow an older arrangement to extend beyond today's grid. Even a large
    // empty courtyard needs only the frame and a small set of guide lines.
    const n = placements.reduce((size, p) => Math.max(size, p.x + 1, p.z + 1), catalog.housing?.gridSize || 1);
    const step = Math.max(1, Math.ceil(n / 16));
    const size = n * 20;
    const map = svg("svg", {viewBox: "0 0 " + size + " " + size, class: "chart", role: "img",
      "aria-label": "庭院家具位置和朝向，详细坐标见下方清单"});
    map.append(svg("rect", {width: size, height: size, fill: "#edf7f1"}));
    for (let k = step; k < n; k += step) {
      const p = k * 20;
      map.append(svg("path", {d: "M" + p + " 0V" + size + " M0 " + p + "H" + size,
        fill: "none", stroke: "#c1dbce", "stroke-width": step}));
    }
    for (const p of placements) {
      const mark = svg("g", {transform: "translate(" + (20 * p.x + 10) + " " + (20 * p.z + 10) + ") rotate(" + p.rotation + ")"});
      mark.append(svg("rect", {x: -9, y: -9, width: 18, height: 18, rx: 3, fill: "#11675e"}));
      if (n <= 24) mark.append(svg("path", {d: "M0 -6 L6 5 L0 3 L-6 5 Z", fill: "white"}));
      map.append(mark);
    }
    return div("field-chart", map, small(n + " × " + n + " · " + (step > 1 ? "网格间隔 " + step + " 格 · " : "") +
      "深色为家具" + (n <= 24 ? "，箭头表示朝向" : "")));
  }

  // Visit state belongs only to this panel. Navigation, refresh and sign-out
  // discard it. Opening the friends page never fetches another user's layout.
  function visitPanel(data) {
    const pane = panel("好友庭院");
    pane.id = "visits";
    pane.tabIndex = -1;
    const call = (verb, args = {}) => request("/api/v1/social", "POST", {action: "visit." + verb, args});
    const replace = fresh => {
      const node = visitPanel(fresh);
      pane.replaceWith(node);
      node.focus({preventScroll: true});
    };
    const discard = () => {
      clearTimeout(queueTimer);
      $("guest-layout")?.remove();
    };
    const sync = async () => {
      discard();
      replace((await call("list")).data);
    };
    const act = async (verb, args, note) => {
      discard();
      await call(verb, args);
      try {
        await sync();
      } catch (error) {
        replace();
        throw error;
      }
      message(note);
    };
    const policies = [["closed", "关闭访问"], ["approval", "每次审批"], ["friends", "自动允许好友"]];
    const title = data ? "当前权限 · " + policies.find(([key]) => key === data.access)?.[1] : "参观权限默认关闭";
    pane.append(row(info(title, "只对已登录的好友开放。访客可查看庭院方案、舒适度、家具布局和你主动发布的手作展卡。"),
      button(data ? "同步来访" : "查看庭院来访", sync, "quiet")));
    if (!data) return pane;
    const access = select("我的庭院访问权限", policies);
    access.value = data.access;
    const save = button("保存访问权限", () => {
      const permission = access.value;
      const note = permission === "friends" ? "所有在线好友可直接查看你的庭院，无需逐次审批。" :
        permission === "approval" ? "好友需获得你的批准才能查看庭院。" : "关闭后将不再接受来访。";
      if (!confirm(note + "变更权限会取消现有申请并结束所有来访。确定继续吗？")) return;
      return act("options", {access: permission, version: data.version}, "庭院访问权限已保存");
    });
    save.disabled = true;
    access.addEventListener("change", () => { save.disabled = access.value === data.access; });
    pane.append(row(label("我的庭院访问权限", access), save));
    if (player.state.housing?.mode !== "view") {
      for (const option of access.options) option.disabled = option.value !== "closed";
      pane.append(small("接待来访前请先进入自己的家园并结束编辑。"));
    }
    const target = record => ({targetUid: record.uid, visitId: record.visitId});
    for (const record of data.incoming) {
      const respond = accept => act("respond", {...target(record), accept}, accept ? "已批准来访" : "已拒绝来访");
      pane.append(row(info("来访申请 · UID " + record.uid, "有效至 " + when(record.expiresAt)),
        button("允许来访 " + record.uid, () => respond(true)),
        button("拒绝来访 " + record.uid, () => respond(false), "quiet")));
    }
    for (const record of data.visitors) {
      pane.append(row(info("正在参观 · UID " + record.uid, "有效至 " + when(record.expiresAt)),
        button("请离访客 " + record.uid, () => act("kick", target(record), "已结束该访客的参观"), "danger")));
    }
    if (data.visitors.length + data.incoming.length > 1) pane.append(button("清空来访和申请", () => {
      if (confirm("确定请离全部访客并取消所有来访申请吗？")) return act("kick", {all: true}, "已清空来访和申请");
    }, "danger"));
    const trip = data.outgoing;
    if (!trip) {
      const choices = contacts.friends.map(friend => [friend.uid, "UID " + friend.uid]);
      if (!choices.length) pane.append(small("添加好友后，可申请参观对方的庭院。"));
      else {
        const friend = select("要参观的好友", choices);
        pane.append(row(label("要参观的好友", friend), button("申请参观", () =>
          act("request", {targetUid: +friend.value}, "已提交参观申请"))));
      }
      return pane;
    }
    const visiting = trip.status === "visiting";
    const controls = [button(visiting ? "离开好友庭院" : "撤回来访申请", () =>
      act("leave", target(trip), visiting ? "已离开好友庭院" : "已撤回申请"), "quiet")];
    if (visiting) controls.unshift(button("查看好友布局", async () => {
      discard();
      const view = (await call("layout", target(trip))).data;
      if (view.visitId !== trip.visitId || view.ownerUid !== trip.uid || view.expiresAt <= now()) return sync();
      const name = catalog.estates?.modules?.[view.moduleId]?.name || (view.moduleId ? "庭院 #" + view.moduleId : "私人庭院");
      const section = div("stack", make("h3", "", "UID " + view.ownerUid + " · " + name + " · 只读"),
        text("舒适度 " + view.comfort + " · 已摆放 " + view.placements.length + " 件家具"),
        small("这是本次读取的布局，最多显示 30 秒。需要更新时请再次查看。"));
      section.id = "guest-layout";
      section.tabIndex = -1;
      const layout = make("ul");
      for (const item of view.placements) {
        const furniture = catalog.housing?.furniture?.[item.furnitureId]?.name || "家具 #" + item.furnitureId;
        layout.append(make("li", "", furniture + " · 方格 " + item.x + " / " + item.z + " · 朝向 " + item.rotation + "°"));
      }
      if (layout.childElementCount) section.append(visitChart(view.placements), layout);
      if (view.exhibit) section.append(exhibitCard(view.exhibit));
      pane.append(section);
      adventureFocus(section.id);
      queueTimer = setTimeout(discard, Math.min(30000, view.expiresAt * 1000 - Date.now()));
    }));
    pane.append(row(info((visiting ? "获准参观" : "等待审批") + " · UID " + trip.uid,
      "有效至 " + when(trip.expiresAt) + "，点击同步来访查看最新状态。"), ...controls));
    return pane;
  }

  function friends() {
    const uid = input("输入玩家 UID", "", 10);
    uid.id = "friend-uid";
    uid.inputMode = "numeric";
    const add = panel("添加好友", div("tools", uid, button("发出申请", () => {
      if (!/^[1-9][0-9]{0,9}$/.test(uid.value) || +uid.value > 2147483647) return message("请输入正确的 UID。", true);
      return relation("request", +uid.value);
    }, "primary")));
    const inbox = list(panel("收到的申请"), contacts.incoming, c =>
      row(info("UID " + c.uid, "请求添加好友"), button("接受", () => relation("accept", c.uid)),
        button("拒绝", () => relation("decline", c.uid), "quiet")), "暂无好友申请。");
    for (const c of contacts.outgoing) {
      add.append(row(info("UID " + c.uid, "等待对方确认"), button("撤回", () => relation("cancel", c.uid))));
    }
    const saved = list(panel("我的好友"), contacts.friends, c =>
      row(info("UID " + c.uid, c.unread + " 条未读"), button("会话", async () => {
        await history(c.uid);
        render();
      })), "暂无好友。");
    const stack = div("stack", add, inbox, saved);
    if (!chat) return [stack, onlinePanel(), visitPanel()];
    const lines = div("messages");
    for (const m of chat.messages) {
      const line = make("p", m.senderUid === player.uid ? "self" : "", m.text);
      line.title = when(m.sentAt);
      lines.append(line);
    }
    if (!chat.messages.length) lines.append(hint("开始你们的对话。"));
    const draft = input("输入消息", "", 512);
    const send = async () => {
      if (!draft.value.trim()) return;
      await social("chat.send", chat.uid, {text: draft.value});
      await loadFriends();
      render();
    };
    draft.addEventListener("keydown", event => {
      if (event.key === "Enter" && !event.isComposing) perform(send);
    });
    const pane = panel("UID " + chat.uid + " · 最近 50 条", lines, div("tools", draft, button("发送", send, "primary")));
    if (chat.unread && chat.messages.length) pane.append(button("标为已读", async () => {
      await social("chat.read", chat.uid, {messageId: chat.messages.at(-1).id});
      await loadFriends();
      render();
    }, "plain"));
    requestAnimationFrame(() => { lines.scrollTop = lines.scrollHeight; });
    return [div("grid", stack, pane), onlinePanel(), visitPanel()];
  }

  async function connect() {
    if (!window.isSecureContext) {
      $("status").textContent = "连接未加密";
      $("feedback").textContent = "请使用 HTTPS 或本机回环地址访问。";
      return;
    }
    try {
      const response = await request("/health/ready");
      if (response.data.status !== "UP") throw new Error();
      $("status").textContent = "服务器在线";
      $("status").classList.add("ready");
      $("enter").disabled = false;
    } catch {
      $("status").textContent = "等待服务器就绪";
      setTimeout(connect, 5000);
    }
  }

  for (const [id, label] of entries(names)) {
    const item = button(icon(id), () => open(id));
    item.append(label);
    item.dataset.page = id;
    $("nav").append(item);
  }
  $("login").addEventListener("submit", event => {
    event.preventDefault();
    if (busy || $("enter").disabled || !window.isSecureContext) return;
    perform(async () => {
      $("feedback").textContent = "";
      const login = {username: $("username").value, password: $("password").value};
      $("username").value = $("password").value = "";
      const data = (await request("/api/v1/login", "POST", login)).data;
      token = data.token;
      try {
        await refresh();
      } catch (error) {
        await request("/api/v1/session", "DELETE").catch(() => {});
        throw error;
      }
      $("signin").hidden = true;
      $("workspace").hidden = false;
      $("heading").focus();
    });
  });
  $("sync").addEventListener("click", () => perform(async () => {
    await refresh();
    message("已读取最新存档");
  }));
  $("logout").addEventListener("click", () => perform(async () => {
    let msg = "";
    try { await request("/api/v1/session", "DELETE"); }
    catch (error) { if (error.status !== 401) msg = "已清除本页登录信息，未确认服务器是否注销。"; }
    forget(msg);
  }));
  window.addEventListener("pageshow", event => {
    if (event.persisted) forget("页面已恢复，请重新登录。");
  });
  window.addEventListener("pagehide", () => {
    stopRoomPoll();
    clearTimeout(fieldTimer);
  });
  document.addEventListener("visibilitychange", () => {
    if (document.hidden) stopRoomPoll();
    else scheduleRoomPoll(true);
    scheduleField();
  });
  $("content").addEventListener("compositionstart", () => {
    composing = true;
    stopRoomPoll();
  });
  $("content").addEventListener("compositionend", () => {
    composing = false;
    scheduleRoomPoll();
  });
  connect();
})();
