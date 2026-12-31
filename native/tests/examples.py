"""Validate every shipped example with the same offline loader as production."""
import json
from pathlib import Path
import subprocess
import sys
import tempfile


def unique(pairs):
    obj = {}
    for key, value in pairs:
        if key in obj:
            raise ValueError(f"duplicate JSON key {key!r}")
        obj[key] = value
    return obj


def merge(parts):
    data = {}
    for section in parts:
        for k, v in section.items():
            if k in data and data[k] != v:
                raise ValueError(f"conflicting example section {k}")
            data[k] = v
    return data


native = Path(__file__).resolve().parents[1]
binary = Path(sys.argv[1]).resolve()
all_files = {p.stem: json.loads(p.read_bytes(), object_pairs_hook=unique)
             for p in (native / "examples").glob("*.json") if p.stem != "container"}
workshop = all_files["workshop"]

# The small standalone economy and equipment examples use other item IDs
# or quotas. The campaign fragments below share a single content catalogue.
for name in ("combat", "scenes", "dungeons", "stories", "field", "resonance", "objectives", "trials", "tower", "challenge", "navigation",
             "onboarding", "supplies", "scenarios", "civic", "facilities", "hazards", "devices", "bargains", "journal", "estates", "transit", "reclamation", "residents", "housing", "gear", "seasons", "exchange", "draws", "gallery", "beacons", "fireworks", "sculpture", "investigation"):
    if all_files[name][name] != workshop[name]:
        raise SystemExit(f"workshop.json diverges from {name}.json")

needs = {
    "civic": ("scenes", "world"),
    "facilities": ("scenes", "housing"),
    "hazards": ("scenes", "world"),
    "devices": ("scenes",),
    "bargains": ("scenes",),
    "estates": ("housing",),
    "transit": ("scenes", "facilities", "housing"),
    "gallery": ("draws",),
    "fireworks": ("scenes", "devices"),
    "sculpture": ("scenes", "devices", "transit", "facilities", "housing"),
    "reclamation": ("gear", "equipment"),
    "journal": ("onboarding", "scenes", "trials", "combat", "stories", "dungeons", "devices", "bargains", "field", "resonance", "transit", "facilities", "housing", "sculpture", "fireworks", "beacons"),
    "residents": ("housing", "training"),
    "scenarios": ("scenes",),
    "field": ("scenes",),
    "resonance": ("scenes",),
    "trials": ("combat",),
    "objectives": ("world", "economy", "combat", "field", "scenes"),
    "dungeons": ("combat",),
    "tower": ("combat",),
    "challenge": ("combat",),
    "stories": ("scenes", "combat", "dungeons", "devices", "bargains", "field", "resonance", "transit", "facilities", "housing", "sculpture", "fireworks", "beacons"),
    "seasons": ("economy", "combat", "dungeons", "exchange"),
    "investigation": ("economy", "scenes", "stories", "combat", "dungeons", "tower", "devices", "bargains", "field", "resonance", "transit", "facilities", "housing", "sculpture", "fireworks", "beacons"),
}

with tempfile.TemporaryDirectory() as home:
    root = Path(home)

    def cli(command):
        p = subprocess.run([binary, command, "--json", "--root", root], cwd=home, timeout=20, capture_output=True)
        if p.returncode or not json.loads(p.stdout)["ok"]:
            sys.stderr.buffer.write(p.stdout + p.stderr)
            raise SystemExit(f"offline check failed for {source}")

    source = "initial configuration"
    cli("--init-config")
    config_file = root / "config.json"
    config = json.loads(config_file.read_bytes())
    config["native"]["rules"] = "rules.json"
    config_file.write_text(json.dumps(config), encoding="utf8")
    for source, doc in sorted(all_files.items()):
        adjacent = {key: workshop[key] for key in needs.get(source, ())}
        rules = merge([adjacent, doc])
        (root / "rules.json").write_text(json.dumps(rules, ensure_ascii=False), encoding="utf8")
        cli("--doctor")
    if {f.name for f in root.iterdir()} != {"config.json", "rules.json"}:
        raise SystemExit("offline validation must not write a database or runtime files")

print(f"Validated {len(all_files)} example files with their declared dependencies")
