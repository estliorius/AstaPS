# TSV 与 TSJ 资源表

应用和插件仍可调用 `emu.grasscutter.utils.TsvUtils`。独立模块 `:data-io` 提供 `TableReader`，应用以 `new TableReader(JsonUtils::decode)` 注入原有 JSON 适配器。每份表只解析一次表头，随后并行解码各行，按原顺序返回。自定义解码器需要支持并发调用和泛型 `Type`。

两种格式均使用 UTF-8，接受文件开头的 BOM。空文件返回空列表，文件读取失败返回 `null`。连续制表符保留空单元格，字符串中的空格原样保留。

* TSV 用点号描述嵌套字段。比如 `items.2.id` 指向列表第三个对象，`scores.12` 对映射类型表示键 `12`。列表和数组的 `01`、`1` 合并为同一个下标，字符串映射的这两个键则各自保留。重复列取最后一个非空单元格。普通标量字段缺失或解析失败时保留对象原值。静态字段不参与赋值。
* TSV 表头路径最多 128 层。为防止异常稀疏下标耗尽内存，每行所有数组和列表合计最多使用 65,536 个位置或表头列数的 8 倍，取两者中的较大值。忽略负下标和超限下标。字段没有有效下标时保留原值。超过路径深度限制会导致整份表读取失败。
* TSJ 允许单元格包含 JSON。`byte`、`short` 和 `char` 及相应包装类型沿用注入的 JSON 解码器。字段模式需要无参构造器，构造器模式使用 `@ConstructorProperties` 绑定参数。解析抛出异常时，该行在列表中保留为 `null`。若注入的解码器自行返回 `null`，则按返回值赋值。

## 可复测的小型基准

[测试程序](../tools/benchmarks/TsvBenchmark.java)生成 20,000 行数据，每次解析后都校验嵌套对象、数组、列表、数值、布尔值和映射。下面记录一次 Linux 容器内的对照。使用 Temurin 21.0.13.1、两个可用处理器、固定 256 MiB 堆。每个新 JVM 先预热 3 次，再取 7 次的中位数，两个版本依次按旧、新、新、旧、旧、新运行。旧版为提交 `10eb4a64`，新版使用模块化解析器。

| 版本 | 三轮耗时中位数（毫秒） | 三轮全 JVM 分配量中位数（MiB） |
| --- | --- | --- |
| 原解析器 | 149.9、301.6、128.1 | 43.2、49.3、41.2 |
| 模块化解析器 | 27.8、69.3、85.6 | 35.4、35.4、35.4 |

共享主机的调度和 JIT 编译使耗时波动明显。所有测量样本的时间范围分别为 42.8 到 969.5 毫秒、15.0 到 301.0 毫秒。分配量包含工作线程，不能用来推算峰值内存、在线人数或整服吞吐量。

```sh
# 在本仓库根目录执行。分别指定两个已构建的 JAR。
classes=$(mktemp -d)
javac -proc:none -d "$classes" -cp "$OLD_JAR" tools/benchmarks/TsvBenchmark.java
for jar in "$OLD_JAR" "$NEW_JAR" "$NEW_JAR" "$OLD_JAR" "$OLD_JAR" "$NEW_JAR"
do
    java -XX:ActiveProcessorCount=2 -Xms256m -Xmx256m -cp "$classes:$jar" TsvBenchmark
done
```
