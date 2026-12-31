# 分阶段组合任务

在 [工坊演示](../examples/workshop.json) 中，任务 3「出航检查」包含两个阶段。第一阶段要买齐两份商品 12，再按配方 22 制作一份物资。第二阶段需要通过岸边演练和晨雾练习场。每一阶段的目标可以按任意顺序完成，最后一项提交后才能开始积累下一阶段的进度。

## 从接取到交付

在玩家中心的任务页接取任务。购买之前可以先领取每日补给。成功的购买和合成会增加对应目标里的可提交数量。玩家可以分批提交，或等全部准备好再提交。

使用 JSON 接口时，以下各行对应一次 `POST /api/v1/actions`。每次写入都使用上次存档的 `ETag` 作为 `If-Match`。示例假定账号已拥有角色 7、当天尚未签到，并且当前没有进行中的战斗。如果已在场景 1，可略过进入操作。

```jsonl
{"action":"quest.accept","args":{"questId":3}}
{"action":"daily.claim","args":{}}
{"action":"shop.buy","args":{"id":12,"count":2}}
{"action":"craft","args":{"id":22,"count":1}}
{"action":"objective.submit","args":{"watcherId":301,"count":2}}
{"action":"objective.submit","args":{"watcherId":302,"count":1}}
{"action":"scene.enter","args":{"sceneId":1}}
{"action":"field.start","args":{"fieldId":1,"avatarId":7}}
{"action":"field.skill","args":{"skill":"burst","target":111}}
{"action":"combat.start","args":{"encounterId":1,"avatarId":7}}
{"action":"combat.turn","args":{"skill":"basic"}}
{"action":"combat.turn","args":{"skill":"basic"}}
{"action":"objective.submit","args":{"watcherId":303,"count":1}}
{"action":"objective.submit","args":{"watcherId":304,"count":1}}
{"action":"quest.claim","args":{"questId":3}}
```

初始装备下两次普通攻击可通过晨雾练习场。若角色在一次攻击后已经获胜，跳过第二次。任务奖励为两件物品 110，与关卡的物品奖励分别结算。

## 保存和恢复

`state.objectives["3"]` 包含接取时冻结的 `stages` 数组、从 1 开始的当前阶段 `stage`、本阶段提交记录 `progress` 和最后更新时间 `updatedAt`。例如 `progress["301"]` 的 `pending` 表示已核实、尚未提交的数量，`submitted` 表示已提交数量。两者之和最多为当前目标数量。重复接取保留记录。整个阶段结算一次才会使 `state.world.quests["3"].progress` 增加 1。所有阶段结束后，临时记录会移除，玩家可按[世界任务](world.md)的规则领取一次奖励。

玩家可用 `objective.cancel` 和 `{"questId":3}` 放弃尚未完成的任务。重新接取将从第一阶段开始，已消耗的物品不退还，已完成的购买和战斗不能再次作为证明。重连时先核对存档。重复提交、大于已验证数量的提交，以及过期的阶段编号都会被拒绝。

## 编写目标

[示例](../examples/objectives.json)的顶层键是 `objectives`。每个任务号必须出现在 `world.quests` 中，阶段总数必须与该任务的 `target` 相同。每阶段配置一个 `title` 和一组 `goals`，目标编号全局唯一。每个目标提供说明 `text`、协议类型 `type`、可信事件的 `signal` 和 `id`、数量 `target`。同一阶段不能重复绑定相同来源。同一次动作通过多条脚本路径生成同一事件时，仅记入其中的最大数量。

每份规则最多定义 128 个组合任务和 1024 个目标。每个任务 1 至 16 个阶段，每阶段 1 至 8 个目标，单项目标数量 1 至 10000。玩家可同时进行 12 个组合任务。为保证可以放弃后重接，拒绝绑定一次性的剧情领奖和场景标记等事件。同一个任务不能同时使用 `events` 自动推进，管理员也不能直接用 `quest.progress` 跳过阶段。运营期间应保留在途任务的世界规则、目标编号与事件来源。

## 二进制提交

这些[协议请求](packets.md)使用同一份服务器记录，不能指定奖励或直接生成进度。

| 消息 | 字段 |
| --- | --- |
| `AddQuestContentProgressReq` | `param` 为目标编号，`content_type` 为目标的 `type`，`add_progress` 为本次提交量 |
| `_AddQuestContentProgressBatchReq` | `progress_info_list` 中包含 1 至 32 个不同目标，单项字段同上。任一项不满足要求则整批回滚 |
| `WatcherEventNotify` | `watcher_id` 和 `add_progress` |
| `WatcherEventStageNotify` | 在上一行基础上增加当前 `stage` |
| `WatcherEventTypeNotify` | `watcher_trigger_type` 对应目标的 `type`，`param_list` 依次填目标编号、阶段号，`add_progress` 为提交量 |
| `CancelCoopTaskReq` | `chapter_id` 填组合任务号，只取消本人当前任务 |
