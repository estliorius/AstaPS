# 读取 TSV、TSJ 和 JSON 资源表

`io::xiaohua::tables` 直接读取本地文件或 ZIP 内的一份表。命令行输出 JSON，方便检查运营数据。以下示例只用自建数据。

```sh
printf 'id\titems.1.id\titems.1.count\tlabel\n7\t21\t3\t测试\n' > items.tsv
astaps table items.tsv --json
# [{"id":7,"items":[null,{"count":3,"id":21}],"label":"测试"}]

printf 'id\tscores\n7\t{"01":3,"1":5}\n' > scores.tsj
astaps table scores.tsj --json
# [{"id":7,"scores":{"01":3,"1":5}}]

astaps table native/examples/world.json --json
```

如果 `resources.zip` 内有 `release/data/ExcelBinOutput/items.tsv`，可运行以下命令。

```sh
astaps table resources.zip ExcelBinOutput/items.tsv --json
```

ZIP 必须指定成员路径。用 `/` 分隔各层，路径区分大小写，允许外面再套最多两层目录。完整路径和省略外层目录的写法合计只能匹配一个文件。读取过程中不会解压到磁盘。重复路径、不安全路径（绝对路径、空段、`.`、`..` 等）、链接、加密成员或多个匹配项都会导致读取失败。

## 解析规则

- 扩展名忽略大小写。按实际文件名或 ZIP 成员名选择 `.tsv`、`.tsj`，其他文件按标准 JSON 解析，只接受顶层对象或数组。JSON 保留原有结构，拒绝重复键和注释。
- 使用 UTF-8，可在文件开头带 BOM。TSV 和 TSJ 支持 LF、CRLF、CR 以及末尾没有换行符的文件。跳过空行和以 `#`、`//` 开始的整行注释，注释标记前可以有空格。首个有效行是表头，空表返回 `[]`。
- 制表符分隔列，连续制表符保留空位。跳过空列名、空单元格和表头之外的列，同一字段取最后一个非空值。行顺序与文件相同。
- 原生接口没有 Java 字段类型信息。两种表都会把未加引号的 `true`、`false`、`null` 和十进制数转换成对应的 JSON 值。字符串保留空格。形如 `9.007199254740993E15` 的整数先按十进制移位，避免大编号经浮点数舍入。超出 64 位有符号及无符号整数表示范围的整数保留为字符串。
- TSV 用点号表示嵌套。首段是对象字段名，后续数字段表示从 0 开始的数组下标。`items.01.id` 和 `items.1.name` 写入同一个对象，数组空位填 `null`。忽略负下标和超出单行预算的下标。若路径要求同一位置既是数组又是对象，整表读取失败。
- TSJ 表头按字面处理，单元格还支持 JSON 对象、数组和带双引号的字符串。要保留前导零可写 `"007"`。要区分数字键可写 `{"01":3,"1":5}`。单元格中 JSON 语法错误时，整行在结果中保留为 `null`。重复 JSON 键、超限和非法 UTF-8 会导致整表失败。

## C++ 接口和限制

```cpp
#include <io/xiaohua/tables/tables.hpp>

namespace tables = io::xiaohua::tables;

auto rules = tables::read("rules.json");
auto rows = tables::read("resources.zip", "ExcelBinOutput/items.tsv");
tables::for_each_row("scores.tsj", [](std::size_t line, nlohmann::json row) {
    // line 从 1 开始，包含表头、注释和空行的物理行数。
    // 可在此处理或转移 row 的所有权。
});
```

`read(file, entry, limit)` 返回完整的 JSON 值。需要逐行处理 TSV 或 TSJ 时使用 `for_each_row(file, handler, entry, limit)`。两者的 `entry` 默认留空，`limit` 默认 16 MiB，限制普通文件或目标成员的解压后字节数。输入错误抛出 `std::invalid_argument`。逐行回调可能先收到部分结果，再遇到坏数据或 ZIP 路径冲突。需要整体生效时，请等到读取成功再提交变更。

| 检查项 | 上限 |
| --- | --- |
| ZIP 文件、成员数 | 256 MiB、65,536 项 |
| 单个 ZIP 路径、路径总长度 | 4,096 字节、8 MiB |
| TSV / TSJ 单行、列数 | 1 MiB、16,384 列 |
| TSV 路径层数、表头路径段总数 | 128 层、65,536 段 |
| TSV 每行各数组总容量 | 65,536 个位置或列数的 8 倍，取较大值 |
| JSON 解析深度 | 48，根节点深度为 0 |
| 单次读取累计开销 | 1,000,000 个节点或槽位，表头生成的字段名累计最多 32 MiB |

最后一项也适用于逐行处理。数组空位、行对象和嵌入的 JSON 都计入预算，以限制稀疏下标和长表头在多行中反复展开产生的开销。
