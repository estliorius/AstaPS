# 航标反应训练

将 `examples/beacons.json` 合入本服规则。在 `catalog.beacons.courses` 浏览静态课目，在 `state.beacons.private` 读取自己的私人训练。画面以方向灯标表示北、东、南、西，全程无声。

## 近岸识向

1. 提交 `beacons.start` 和 `{"courseId":971,"version":1,"practice":false}`。取回 `state.beacons.active` 的 `runId`、`startedAt` 和点位列表。
2. 以服务器开始时间为准，在第 2 至 4 秒点北，第 7 至 9 秒点西，第 13 至 15 秒点东。第一步可向 `beacons.tap` 提交 `{"runId":1,"index":1,"sequence":1,"direction":"north"}`。实际场次号取自存档。
3. 全部点完或经过 16 秒后向 `beacons.settle` 提交 `{"runId":1}`。命中至少两次即可达标。可用 `beacons.cancel` 和相同场次号放弃，本次正式机会不退还。
4. 首次正式通过解锁 972 并触发一次 `beacons.pass`，编号 971。用 `beacons.claim` 和 `{"courseId":971}` 领取材料 109 一份。背包满时保留原始凭据，后续可重试。

### 判定和重连

- 服务器判定窗口为 `[startedAt + offset, startedAt + offset + window)`。每点只能提交一次。命中得 100 分，窗口内每多剩一个完整秒加 10 分。方向错误会消耗当前机会，错按和错过都记 0 分并结束连中。
- `index` 表示点位序号，`sequence` 表示输入序号，均从 1 开始。重连后从存档 `active.index` 起按服务器时间跳过已过期目标，使用第一个未过期点的序号和存档 `active.sequence`。跳过的点不增加输入序号。过早、错序和重复输入均不写入。
- `state.beacons.last` 保存上次逐点结果，`records[courseId]` 保存个人最佳成绩。静态课目正式开始时扣一次当日机会，每日北京时间 04:00 刷新。跨日不改变已开始场次的时限。战斗期间不能开始或点按。断线不会暂停计时。
- `practice=true` 不扣机会、不记最佳成绩、不发放奖励。静态课目更改后请提升版本，旧场次可取消。修改版本或再次通过都不能重领首通物品。

## 私人训练

通过 `beacons.save` 提交 `slot`、`version`、`name`、`window`、`passHits` 和 `points`。私人槽位 1 到 4 对应课目编号 900001 至 900004。保存和删除时传 `state.beacons.versions[slot]`，从未使用的槽位传 0。用 `beacons.delete` 提交槽位与当前版本。编辑和删除会使旧引用失效，重置该槽的旧成绩，进行中的槽位不能改动。

每个课目包含 3 到 12 个方向标记，每点只有 `offset` 和 `direction` 两项。首点至少在一秒后，最后窗口在 120 秒内结束。窗口为 2 到 5 秒，两个窗口之间至少留一整秒，点位间距要有变化。方向只接受 `north`、`east`、`south`、`west`。私人训练可以记录最佳成绩，不能解锁静态课目、触发剧情或获得物品。

## 本地协议

| 请求 | 本服含义 |
| --- | --- |
| `CheckUgcUpdateReq` | 列出本服课目和本账号私人课目的带版本引用。客户端可对比前次列表 |
| `GetUgcBriefInfoReq` | 查询指定课目的版本、点数、作者、个人练习情况与最高成绩 |
| `GetUgcReq` | 仅接受当前排期、正确来源、PLAY 或 TRIAL 及 `is_require_brief=true`，回传编号引用和个人摘要 |
| `MusicGameStartReq` | 以 `music_basic_id` 或引用开始，默认练习，`is_save_score=true` 才记分 |
| `_MusicGameBookStartReq` | 用 `_beatmap_id` 或引用开始记分训练 |
| `_MusicGameBookSettleReq` | 提交课目标识及 `is_finished=true`，由服务器复核本场命中与成绩。拒绝自报分数、连击和判定数据 |

这组本地描述符以 `UgcType_MUSIC_GAME` 为适配标识。两条开始请求都使用具备有效编号的 `_MusicGameBookStartRsp`。私人课目在协议中必须提供绑定账号和版本的引用。完整方向数据来自本服目录与个人存档，逐点操作走 `beacons.tap`。不提供媒体轨道、上传、导入、跨账号分享或多人对战。
