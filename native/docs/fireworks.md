# 潮堤信号焰火

这是本服场景中的定时灯光信号。只保存数字效果和时序，使用本服背包与场景脚本。将 `examples/fireworks.json` 和 `examples/scenes.json` 的规则合入服务器。

## 演示

进入场景 1，在出生点互动引水轮 11，取得旗标 101。停在信号台 `[-2,0,0]` 周围四格以内，并准备至少一份材料 101。依次提交以下领域动作。

| 动作 | 参数 |
| --- | --- |
| `fireworks.reform` | `{"effectId":9511,"color":1,"height":1,"size":1,"version":1}` |
| `fireworks.reform` | `{"effectId":9512,"color":3,"height":3,"size":2,"version":1}` |
| `fireworks.launch` | `{"schemeId":951,"effectIds":[9511,9512],"repeat":1,"interval":2,"version":1}` |

示例按顺序亮起琥珀和紫罗兰两帧，每帧持续两秒。每次发射扣 `cost × repeat`，日限按成功发射次数计算。重复两轮会消耗两份材料，仍只算一次。发射过程中不能改编或另开一场，结束后进入 15 秒冷却。冷却期允许编辑。每日北京时间 04:00 刷新次数，冷却不受换日影响。

## 规则与存档

- 每个方案有 2 至 6 个槽位，`effectId` 在全部方案中唯一。颜色编号 1 至 6 依次为琥珀、青碧、紫罗兰、朱红、月白、天蓝。高度分 6 档，尺寸分 3 档。管理员可为每槽指定更小的允许集合。相邻槽位颜色须不同，高度须逐步升高。规则加载时检查是否有解。
- 改编和发射都校验场景、距离、旗标、视线、动态路障和角色状态。客户端无法传入发射地点、奖励或额外轮次。用 `version` 可拒绝过期编辑。规则更改时须递增版本，首次改编会清空旧槽位，保留原日限、冷却和首次发射记录。
- 记录位于 `state.fireworks.records[schemeId]`。第一次成功发射写入 `firstAt` 并产生一次 `fireworks.launch` 信号，编号为方案号。后续发射只产生显示效果。场景 1 可配置 `"onFireworks":{"951":[{"op":"flag","flagId":961}]}`，后续剧情据此开放。不允许客户端直接提交任务完成。脚本失败将连同消耗和首次记录一起回滚。
- 服务端通过 `visible` 读取当前帧。帧序列保存在 `state.fireworks.show.frames`，仅保留一轮内容。按 `floor((now-startedAt)/interval) % frames.length` 循环。其他场景、过期或规则变更后不显示。重连或返回原场景时仅显示剩余时段，查看不会补发信号。

## 本地协议

本地表没有可用的两条常规应答编号，成功时使用已有的数据通知。

| 请求 | 返回 | 支持参数 |
| --- | --- | --- |
| `ReformFireworksReq` | `FireworksReformDataNotify` | 效果编号与完整的 COLOR、HEIGHT、SIZE |
| `LaunchFireworksReq` | `FireworksLaunchDataNotify` | 方案号、固定槽位顺序、REPEAT 和 INTEVAL |

`INTEVAL` 沿用本地枚举拼写。重复参数、缺漏参数和未实现的延时等模式都会被拒绝。
