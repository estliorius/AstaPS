# 初始角色、操作偏好和新手提示

将 [onboarding.json](../examples/onboarding.json) 中的 `onboarding` 加入服务端规则。重启后通过 `GET /api/v1/catalog` 查看可选角色和提示。示例里，测潮员（7）携带 4 件材料 101，修缮师（8）携带 2 件材料 102。每个存档只能选一次。

## 选择第一名角色

通过 `GET /api/v1/player` 读取自己的存档，将响应的 `ETag` 原样填入 `If-Match`。向 `POST /api/v1/actions` 发送以下内容。想先确认结果时，可将同一请求发到 `POST /api/v1/actions/preview`，预览不会占用选择机会。

```json
{"action":"onboarding.start","args":{"avatarId":7,"nickname":"潮生"}}
```

- 只接受规则内的 `avatarId` 和可选的 `nickname`。昵称最多 16 个 Unicode 码点，省略时保留原名。角色加入一队并立即出战。已有头像保持原样。
- 角色、队伍、材料和 `state.onboarding` 中的 `avatarId`、`startedAt` 一次写入。背包已满、堆叠超限或写入版本冲突时，本次操作不生效。发生冲突请重读存档，确认其他请求是否已完成选择。
- 已有角色、队伍、出战记录或开局记录的存档会收到 `ALREADY_STARTED`。这也保护迁入的队伍。调整规则不会重置选择，也不会补发材料。玩家不能在请求中指定奖励或解锁内容。

## 保存偏好和已读进度

每次写入都使用最新版本。输入偏好可在选择角色前设置。已有角色的老玩家也可直接标记提示已读。

| 动作 | 参数示例 | 效果 |
| --- | --- | --- |
| `onboarding.input` | `{"inputType":"controller"}` | 将 `keyboard`、`controller` 或 `touchscreen` 保存在 `state.onboarding.inputType` |
| `onboarding.tutorial` | `{"tutorialId":1}` | 在 `state.onboarding.tutorials["1"]` 记录首次阅读的 Unix 秒数。重复阅读保留原时间，不发奖励 |

## 配置与协议

`starters` 和 `tutorials` 均可省略。编号用无前导零的正整数键。最多 16 个初始角色，每项有 `name` 和可选的非空材料表 `items`，数量和容量沿用经济规则。未配置可选角色时，开局返回 `ONBOARDING_DISABLED`。最多配置 128 条提示，每项有 `title` 和 `text`。名称和标题最多 64 个 Unicode 码点，正文最多 512 个。每个存档最多保留 1024 条已读记录，更新提示时请避免重复使用已停用的编号。

[本地二进制接口](packets.md) 的以下操作均要求写入版本。它们与 JSON 动作共用同一份存档。

| 请求 | 返回 | 字段映射 |
| --- | --- | --- |
| `SetPlayerBornDataReq` | `SetPlayerBornDataRsp` | `avatar_id` 和可选 `nick_name` 对应开局选择 |
| `_UiSettingInputTypeNotify` | `_UiSettingInputTypeNotify` | 本地约定回显已保存的 `_input_type` 枚举，拒绝未知值 |
| `PushTipsReadFinishReq` | `PushTipsReadFinishRsp` | `push_tips_id` 对应配置中的提示编号 |
