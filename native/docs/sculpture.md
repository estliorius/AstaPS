# 冰灯工坊

冰灯属于玩家自己的场景存档。选择模型、图标与朝向后可在指定灯座展示作品。每件作品最多标记一次个人心选，标记数只可能是 0 或 1，没有跨账号访问、公共排行或心选奖励。

将 `examples/sculpture.json` 与 `scenes.json`、`facilities.json`、`transit.json` 合入本服规则。启用场景机关后还会检查临时障碍。演示使用场景 1 的巡堤主线，图层 91。互动引水轮 11 取得旗标 101 后即可在出生点操作两个灯座。

## 制作与展示

| 动作 | 示例参数 |
| --- | --- |
| `sculpture.select` | `{"type":96,"modelId":961,"autoReplace":false,"version":1}` |
| `sculpture.build` | `{"modelId":961,"layerId":91,"position":[2,0,-1],"iconId":1,"direction":90,"version":1}` |
| `sculpture.like` | `{"entityId":1500000001}` |
| `sculpture.remove` | `{"sceneId":1,"entityId":1500000001}` |

实体号请从 `state.sculpture.works[9611].entityId` 读取。图标 1、2、3 分别表示雪花、星星、弯月。朝向只能为 0、90、180、270 度。作品为非阻挡装饰，不能改变地形、传送玩家或赋予属性。选择模板时校验场景和解锁条件，放置、替换、拆除及心选还会校验图层、距离和视线。场景快照只展示当前图层的作品。

首次完成棱镜小舟 961 后解锁回湾月台 962。选中 962 并启用 `autoReplace`，在原灯座提交图标 3 和原作品实体号 `replaceId`，即可原子替换。替换会消耗新模型所需材料并得到新的实体号，旧心选不会继承。旧编号、材料不足或配置不符时原作保持不变。拆除不返还材料。

每个账号每日最多建造或替换 6 次，每次冷却 3 秒。每日北京时间 04:00 刷新次数，冷却跨日有效。重复操作、并发冲突和脚本失败不会留下部分记录。个人心选和拆除不占建造次数。

## 剧情与版本

每种模型首次建成会登记 `state.sculpture.built[modelId]` 并产生一次 `sculpture.build`。在场景 1 中可配置 `"onSculpture":{"961":[{"op":"flag","flagId":971}]}`。拆除和重建不能重复触发。

修改规则需提升展期 `version`。旧版布局停止展示，玩家首次成功选择新版模型时会清空旧版作品和已选模板。首次成就、实体序号、日限和冷却继续保留。模型编号应长期稳定。

## 本地协议

| 请求 | 支持范围 |
| --- | --- |
| `IceCreatureSetTypeGadgetReq` | 选择类别对应模型与替换模式。没有同名应答，使用 `IceCreatureDataNotify` 返回已保存的选项 |
| `IceCreatureBuildReq` | 固定灯座、当前图层、水平旋转与 `build_detail.beacon.icon_id`。替换只接受一个属于本人的精确 GUID |
| `IceCreatureLikeReq` | 通过账号与作品共同确定的 GUID 标记个人心选 |
| `IceCreatureGadgetRemoveReq` | 按当前场景号和单件实体号移除 |

客户端传入的任意属性、文本、装饰增益、跨账号 GUID 和批量移除均不受支持。
