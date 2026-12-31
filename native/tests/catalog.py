"""Check published protocol IDs, implemented handlers and the native manual together."""
from collections import Counter
import json
from pathlib import Path
import re
import subprocess
import sys
import tempfile


def check(value, description):
    if not value:
        raise SystemExit(description)


binary = Path(sys.argv[1]).resolve()
native = Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory() as temporary:
    def inspect(name):
        return json.loads(subprocess.check_output([binary, "protocol", name, "--json"], cwd=temporary, timeout=30))

    routes = inspect("handlers")
    summary = inspect("verify")
    check(not list(Path(temporary).iterdir()), "offline protocol tools must not create server files")

check(len(routes) == summary["handlers"] and summary["ok"], "incorrect handler count")
commands = {name: int(number) for number, name in
            (line.split("\t") for line in (native / "schema/commands.tsv").read_text(encoding="utf8").splitlines())}
check(len(commands) == summary["commands"], "incorrect opcode count")
for row in routes:
    check(commands[row["request"]] == row["opcode"], "incorrect request opcode")
    check(commands[row["response"]] == row["responseOpcode"], "incorrect response opcode")
    check(row["ifMatch"] in {"none", "required", "conditional"}, "missing revision policy")
    check(row["scope"] in {"player", "heartbeat", "social", "connection", "room"}, "missing scope")

manual = (native / "docs/packets.md").read_text(encoding="utf8")
listed = re.findall(r"^\| `(\w+(?:Req|Notify))` \|", manual[manual.index("## 心跳与玩家存档"):], re.MULTILINE)
documented = Counter(listed)
registered = Counter(row["request"] for row in routes)
check(documented == registered,
      f"missing from manual: {registered - documented}, extras: {documented - registered}")
for source in [native / "README.md", *(native / "docs").glob("*.md")]:
    for target in re.findall(r"\[[^\]]+\]\(([^()]+)\)", source.read_text(encoding="utf8")):
        if "://" not in target and not target.startswith("#"):
            check((source.parent / target.split("#", 1)[0]).is_file(), f"broken manual link in {source.name}: {target}")

print(f"Verified {len(routes)} request and response mappings and the corresponding native manual")
