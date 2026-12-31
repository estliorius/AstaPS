# 场景剧情与临时实体

[雨声校准](../examples/scenarios.json) 是一个可以移除的剧情包。它依赖[场景 1](../examples/scenes.json)。[完整演示](../examples/workshop.json)已包含两者。启动时 `scenes::expand_scenarios` 先合并剧情和临时实体，再由场景引擎与任务引擎检查引用。玩家目录中，剧情可从 `stories` 查询，临时实体位于 `scenes[sceneId].entities`，并带有 `storyRole`。原始脚本步骤不向玩家公开。

## 从接取到领奖

在潮汐观测站的出生点即可完成。以下是顺序提交给 `POST /api/v1/actions` 的各次请求体。使用本服登录会话和当前的存档版本。当前场景已是 1 时跳过第一项。

```jsonl
{"action":"scene.enter","args":{"sceneId":1}}
{"action":"story.start","args":{"storyId":4}}
{"action":"scene.spawn","args":{"entityId":31,"storyId":4,"stageId":1}}
{"action":"scene.interact","args":{"entityId":31}}
{"action":"scene.spawn","args":{"entityId":32,"storyId":4,"stageId":2}}
{"action":"scene.interact","args":{"entityId":32}}
{"action":"story.continue","args":{"storyId":4,"stageId":3}}
{"action":"story.claim","args":{"storyId":4}}
```

守塔员交出钥匙后，服务端设置标记 4101 并切换到第二阶段。检修台同时检查这个标记和当前任务阶段。交互后进入第三阶段的文字过场。确认后可领取两件物品 103。再次确认或再次领奖均会被拒绝。

## 编写剧情包

- `scenarios` 的每个键是新的剧情编号。每个包包含目标 `sceneId`、[剧情定义](stories.md) `story` 和 1 至 32 项 `actors`。每个临时实体条目包含 `stageId` 和[实体定义](scenes.md) `entity`。一份规则最多包含 128 个包。
- 实体只能是一次性 NPC 或开关。编号必须在所有场景中唯一。它关联的阶段指定 `signal: "scene.interact"`，`id` 为实体编号，`target` 为 1，不接受历史进度。加载时拒绝重复实体、重复剧情、跳错阶段或选用宝箱、传送门。服务端也会核对存档中的当前剧情快照。
- 场景中只展示正在执行的阶段对应的临时实体。`scene.spawn` 先核对当前位置、障碍、标记和前置条件。成功时存档增加 `state.scene.entities[id].spawnedAt`。用相同参数执行 `scene.despawn` 可以主动撤出实体，保留历史记录和标记。交互成功会移除出现时间，提交本次互动及任务进度。重新进入、重复召入和重放请求都不能重置使用次数。
- `interlude` 是带文字的过场阶段，包含标题 `text`、全局唯一的正整数 `cutsceneId`、数组 `lines`、`minSeconds` 和下一阶段 `next`。每段有 1 至 32 行，每行包含 `speaker` 和 `text`。`minSeconds` 范围为 0 至 300，按服务器保存的 `stageStartedAt` 计算。过早确认返回 `INTERLUDE_NOT_READY`，客户端不传已观看时长。
- 操作人员修改规则时，请保留进行中剧情引用的实体编号、场景和触发条件。存档冻结剧情内容和结局，地图和交互范围按当前场景定义核对。移除某个仍在使用的实体会阻断对应交互。

## 二进制消息

本节为[自有客户端](connections.md)的字段约定。使用 `If-Match` 防止重放。所有请求与 JSON 接口共用同一套授权与事务。

| 消息 | 支持的输入 |
| --- | --- |
| `QuestCreateEntityReq` | `parent_quest_id` 为剧情编号，`quest_id` 为阶段编号。传入 `entity.scene_id` 与 `entity.npc_id` 或 `entity.gadget_id`，返回脚本指定的位置与实体编号 |
| `QuestDestroyEntityReq` | 用 `scene_id`、`entity_id` 和当前 `quest_id` 撤出有效实体 |
| `QuestDestroyNpcReq` | 仅允许撤出 `parent_quest_id` 对应剧情的 `npc_id` |
| `ClientScriptEventNotify` | `source_entity_id` 为本人 UID，`target_entity_id` 为剧情实体。事件 1 表示交互，事件 2 在 `param_list` 中传一个选项编号 |
| `ExecuteGadgetLuaReq` | `source_entity_id` 为当前剧情开关，`param1` 可选择已配置的选项。只执行内置的有界指令，无 Lua 解释器 |
| `CutSceneFinishNotify` | 用 `cutscene_id` 确认一段已开始的过场。如果旧剧情快照与新内容重用了同一编号并且两者都在等待确认，使用 JSON 的 `story.continue` 指定剧情和阶段 |
