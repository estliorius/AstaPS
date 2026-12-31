"""Catch drift against the repository's protocol sources without building Java."""
from pathlib import Path
import re
import sys

root = Path(__file__).resolve().parents[2]
source = root / "src/main/java/emu/grasscutter/net/packet/PacketOpcodes.java"
table = root / "native/schema/commands.tsv"
ids = re.findall(r"public static final int (\w+) = (\d+);", source.read_text(encoding="utf-8"))
commands = sorted((int(number), name) for name, number in ids if int(number))
if not commands or len(commands) != len({name for _, name in commands}) or len(commands) != len({n for n, _ in commands}):
    raise SystemExit("Missing or duplicate command in PacketOpcodes.java")
if any(not 0 < number <= 65535 for number, _ in commands):
    raise SystemExit("Command outside the unsigned 16-bit range")
expected = "".join(f"{number}\t{name}\n" for number, name in commands)
if sys.argv[1:] == ["--update"]:
    table.write_text(expected, encoding="utf-8", newline="\n")
elif sys.argv[1:]:
    raise SystemExit("Usage: schema_index.py [--update]")
if table.read_text(encoding="utf-8") != expected:
    raise SystemExit("The schema index changed. Review the sources and run native/tests/schema_index.py --update")
print(f"Matched all {len(commands)} active commands to the reference index.")
