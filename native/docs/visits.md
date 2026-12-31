# 好友来访

家园默认关闭。房主在[私人家园](housing.md)里执行 `home.enter` 后，可选择逐人批准或允许好友直接查看当前庭院。参观者只能读到主人 UID、访问编号、有效期、当前庭院编号、舒适度和摆放的家具编号、位置及朝向。不会发送房主的存档、库存、制作队列、聊天内容、个人资料或未启用的布局。访客不能编辑、领取或操纵房主的角色。

## 申请和批准

两人须有有效的本服登录会话，且已[互为好友](social.md)。每人使用自己的授权令牌向 `POST /api/v1/social` 发送 JSON。表中 101 为主人，202 为访客，17 代表服务端生成的 `visitId`，请使用实际值。

| 操作者 | 请求体 | 结果 |
| --- | --- | --- |
| 主人 | `{"action":"visit.list","args":{}}` | 查看 `access`、策略版本 `version`、待处理的 `incoming`、在访的 `visitors` 和可选的本人外出记录 `outgoing` |
| 主人 | `{"action":"visit.options","args":{"access":"approval","version":0}}` | 改为逐人批准，返回新策略版本 |
| 访客 | `{"action":"visit.request","args":{"targetUid":101}}` | 返回 `visitId`、主人 `uid`、`status` 与以 Unix 秒表示的 `expiresAt` |
| 主人 | `{"action":"visit.respond","args":{"targetUid":202,"visitId":17,"accept":true}}` | 同意后状态改为 `visiting`，拒绝时填 `false` |
| 访客 | `{"action":"visit.layout","args":{"targetUid":101,"visitId":17}}` | 读取当前布局。每次读取都会重新检查授权及有效期 |
| 访客 | `{"action":"visit.leave","args":{"targetUid":101,"visitId":17}}` | 取消申请或结束访问 |

主人可用 `visit.kick` 配合 `{"targetUid":202,"visitId":17}` 请离一人，或配合 `{"all":true}` 一次取消全部申请和访问。除 `visit.layout` 外，针对当前关系的 `visitId` 可省略。建议发送编号，避免旧界面误操作新申请。策略支持 `closed`、`approval`、`friends`，实际变更会清空申请和在访者。传入过期的策略版本或访问编号将返回 `VISIT_CHANGED`。

## 并发与退出

每位访客同时只能向一人发出申请或访问一座家园。重复申请同一座家园不会延长计时。每位主人最多保留 16 个待批申请和 4 名访客。申请有效期为 90 秒，获准后可参观 15 分钟，均受双方登录会话有效期约束。房主编辑期间暂停读取布局，结束编辑后可再次读取。移除好友、屏蔽、任意一方退出或重新登录均令原访问失效。备份还原保留房主策略，同时撤销访问。

相关检查和写入在 SQLite 的同一事务中完成。访问独立于玩家存档版本，不能放入个人批量事务。协议入口见[请求说明](packets.md)。`TryEnterHomeReq` 指向好友时，响应 `param_list` 的首项为 1 表示待批准，2 表示已获准。访问编号与实时状态通过 `visit.list` 读取。

## 展卡和居所权限

房主在[手作展厅](gallery.md)中主动展出后，获准访客再次请求 `visit.layout` 时会多收到 `exhibit`。该对象只含选中的本服角色、模板、公开装扮和选配的头像及藏品编号。草稿、背包、其他展位和收藏数量始终保密。展卡没有单独的访客授权，适用相同的会话期限、关系和房主审批。撤展或修改陈列后，从下一次读取起不再返回旧展卡。
