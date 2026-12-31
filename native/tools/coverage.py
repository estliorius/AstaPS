#!/usr/bin/env python3
"""Compare declared Java packet handlers to the runnable native dispatcher."""
import argparse
import json
from pathlib import Path
import re
import subprocess
import tempfile


NATIVE = Path(__file__).resolve().parents[1]
LEGACY = NATIVE.parent / "src/main/java/emu/grasscutter"


def code(path):
    return re.sub(r"/\*.*?\*/|//[^\n]*", "", path.read_text(encoding="utf-8"), flags=re.DOTALL)


def legacy(commands):
    # Most declarations are direct annotations. Do not silently ignore a new form.
    result = {}
    special = code(LEGACY / "game/ability/EscoffierSkillCookOpcodes.java")
    cook = re.search(r"\bCOOK_REQ\s*=\s*PacketOpcodes\.(\w+)", special)[1]
    for source in sorted((LEGACY / "server/packet/recv").rglob("*.java")):
        text = code(source)
        for declaration in re.findall(r"^\s*@Opcodes\(([^)]*)\)", text, re.MULTILINE):
            value = declaration.replace("EscoffierSkillCookOpcodes.COOK_REQ", f"PacketOpcodes.{cook}")
            match = re.fullmatch(
                r"\s*(?:value\s*=\s*)?PacketOpcodes\.(\w+)"
                r"(?:\s*,\s*disabled\s*=\s*PacketOpcodes\.(\w+)\s*<=\s*0)?\s*", value)
            if not match:
                raise ValueError(f"Unknown annotation in {source.name}: {declaration}")
            name, depends_on = match.groups()
            if name in result:
                raise ValueError(f"Duplicate annotated command {name}")
            result[name] = (source.stem, depends_on and depends_on not in commands)
    # This class is registered in a loop by GameServerPacketHandler, without @Opcodes.
    registration = code(LEGACY / "server/game/GameServerPacketHandler.java")
    if "ReliquarySystem.REQUESTS" not in registration or "HandlerReliquaryRequests(opcode)" not in registration:
        raise ValueError("Review the dynamic handler registration")
    source = code(LEGACY / "game/systems/ReliquarySystem.java")
    request_array = re.search(r"\bREQUESTS\s*=\s*\{([^}]*)\}", source)[1]
    for name in re.findall(r"PacketOpcodes\.(\w+)", request_array):
        result[name] = ("HandlerReliquaryRequests", False)
    declared = set(re.findall(r"public static final int (\w+) =", code(LEGACY / "net/packet/PacketOpcodes.java")))
    if not result or result.keys() - declared or "CombineReqUnionCmd" in commands:
        raise ValueError("Review the legacy registration and alias mappings")
    return result


def render(binary):
    commands = {name: int(number) for number, name in
                (line.split("\t") for line in (NATIVE / "schema/commands.tsv").read_text(encoding="utf-8").splitlines())}
    with tempfile.TemporaryDirectory() as work:
        output = subprocess.check_output([binary, "protocol", "handlers", "--json"], cwd=work, timeout=30)
    routes = {row["request"]: row["response"] for row in json.loads(output)}
    java = legacy(commands)
    inactive = {name for name, (_, disabled) in java.items() if disabled}
    groups = [
        ("原生版已注册同名处理器", routes.keys() & java.keys()),
        ("原生版扩展请求", routes.keys() - java.keys()),
        ("原生版仅有编解码", (java.keys() & commands.keys()) - routes.keys() - inactive),
        ("旧版因缺少应答号而禁用", inactive - routes.keys()),
        ("旧版请求号为零", java.keys() - commands.keys()),
    ]
    if sum(len(names) for _, names in groups) != len(java.keys() | routes.keys()):
        raise ValueError("The coverage categories must partition the request names")
    lines = [
        "# 旧服请求移植对照", "",
        f"原生版实际注册 **{len(routes)}** 个请求处理器，其中 {len(groups[0][1])} 个与旧版同名，"
        f"{len(groups[1][1])} 个来自协议表的其他请求。旧版有 {len(java)} 个不同的请求或通知声明，含禁用项。",
        "同名表示可以路由到原生处理器。字段限制、授权和返回值以[原生协议说明](packets.md)为准。"
        "本表不验证客户端登录、完整行为或推送兼容性。", "",
        "对照范围包括旧版接收目录中的有效源码注解、做饭请求的间接常量和装备系统动态注册表。"
        "忽略注释、重复注册和命令号为零的别名。没有命令号的请求无法按名称从命令表分发。", "",
        "完整仓库中可运行 `python3 -B native/tools/coverage.py build/native/astaps --update` 重新生成。"
        "省略 `--update` 只作检查。独立源码包保留生成结果，无需旧版 Java 文件。", "",
    ]
    for title, names in groups:
        lines.extend([f"## {title}（{len(names)}）", "",
                      "| 请求或通知 | 命令号 | Java 接收类 | 原生应答或通知 |",
                      "| --- | ---: | --- | --- |"])
        for name in sorted(names, key=str.casefold):
            handler = f"`{java[name][0]}`" if name in java else "—"
            response = f"`{routes[name]}`" if name in routes else "—"
            lines.append(f"| `{name}` | {commands.get(name, 0)} | {handler} | {response} |")
        lines.append("")
    return "\n".join(lines)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=Path)
    parser.add_argument("--update", action="store_true")
    args = parser.parse_args()
    expected = render(args.binary.resolve())
    target = NATIVE / "docs/coverage.md"
    if args.update:
        target.write_text(expected, encoding="utf-8", newline="\n")
    if target.read_text(encoding="utf-8") != expected:
        raise SystemExit("Handler coverage changed. Review it and run native/tools/coverage.py BINARY --update")
    print("Verified the native handler coverage report")


if __name__ == "__main__":
    main()
