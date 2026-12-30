#!/usr/bin/env python3
"""Exercise the packaged offline entry point in a fresh working directory."""

from __future__ import annotations

import argparse
from concurrent.futures import ThreadPoolExecutor
import json
import os
from pathlib import Path
import subprocess
import tempfile
from zipfile import ZipFile


def verify(jar: Path, root: Path) -> None:
    java = str(Path(os.environ["JAVA_HOME"]) / "bin" / "java") if "JAVA_HOME" in os.environ else "java"
    sentinel = "never-echo-this-setting"

    def run(*args: str, code: int = 0) -> str:
        before = {p: (p.stat().st_mtime_ns, p.read_bytes() if p.is_file() else None)
                  for p in root.rglob("*")}
        result = subprocess.run([java, "-jar", str(jar), *args], cwd=root, text=True,
                                capture_output=True, timeout=20)
        if sentinel in result.stdout or sentinel in result.stderr:
            raise RuntimeError("Offline inspection printed an operator setting")
        if result.returncode != code:
            raise RuntimeError(f"Unexpected exit code {result.returncode} on {args[0]}")
        after = {p: (p.stat().st_mtime_ns, p.read_bytes() if p.is_file() else None)
                 for p in root.rglob("*")}
        if before != after:
            raise RuntimeError(f"{args[0]} changed its working directory")
        return result.stdout

    run("--doctr", code=2)
    run("-game", "--init-confgi", code=2)
    if "--doctor" not in run("--help"):
        raise RuntimeError("Missing offline help")
    for version in ("-v", "-version", "--version"):
        if not run(version).startswith("Grasscutter version: "):
            raise RuntimeError("Missing version")
    if json.loads(run("--plan", "--json"))["mode"] != "HYBRID":
        raise RuntimeError("Preview mode differs from default mode")
    if json.loads(run("--doctor", "--json", code=1))["ok"]:
        raise RuntimeError("Missing deployment file accepted")
    if json.loads(run("--doctor", "--plan", "--json", code=2))["error"] != "USAGE":
        raise RuntimeError("Conflicting options accepted")

    # Separate JVMs race the exclusive-create path. Neither may replace a winner's settings.
    def initialize(_: int) -> tuple[int, str]:
        result = subprocess.run(
            [java, "-jar", str(jar), "--init-config", "--mode=GAME_ONLY", "--json"],
            cwd=root, text=True, capture_output=True, timeout=20)
        if result.stderr and sentinel in result.stderr:
            raise RuntimeError("Configuration initialization printed an operator setting")
        return result.returncode, result.stdout

    with ThreadPoolExecutor(max_workers=2) as executor:
        attempts = sorted(executor.map(initialize, (0, 1)))
    if ([code for code, _ in attempts] != [0, 1]
            or json.loads(attempts[0][1]) != {"ok": True, "action": "CONFIG_CREATED"}
            or json.loads(attempts[1][1]) != {"ok": False, "error": "CONFIG_EXISTS"}):
        raise RuntimeError("Concurrent initialization did not produce exactly one configuration")
    target = root / "config.json"
    if list(root.iterdir()) != [target]:
        raise RuntimeError("Configuration creation started application services")
    if os.name == "posix" and target.stat().st_mode & 0o077:
        raise RuntimeError("Initial configuration is readable by other users")
    if json.loads(run("--plan", "--json"))["mode"] != "GAME_ONLY":
        raise RuntimeError("New configuration did not persist the requested mode")
    run("--init-config", "--json", code=1)
    run("--init-config", "--doctor", "--json", code=2)
    deployment = root / "deployment"
    deployment.mkdir()
    config = deployment / "custom.json"
    args = ("--root=deployment", "--config=custom.json", "--json")
    config.write_text('{"version":18,"invalid":"' + sentinel, encoding="utf-8")
    run("--doctor", *args, code=1)
    data = {"version": 17, "custom": sentinel, "server": {
        "runMode": "DISPATCH_ONLY",
        "http": {"bindAddress": "127.0.0.1", "bindPort": 19001},
        "dispatch": {"regions": [{"Name": "demo", "Ip": "127.0.0.1", "Port": 22101}]}}}
    config.write_text(json.dumps(data), encoding="utf-8")
    result = json.loads(run("--doctor", *args))
    if not result["ok"] or "GAME_DATA" in result["stages"]:
        raise RuntimeError("Dispatch-only mode required game resources")
    if not any(x["code"] == "CONFIG_MIGRATION" for x in result["findings"]):
        raise RuntimeError("Expected a legacy configuration warning")

    data["folderStructure"] = {"resources": "fixtures.zip"}
    config.write_text(json.dumps(data), encoding="utf-8")
    with ZipFile(deployment / "fixtures.zip", "w") as archive:
        for name in ("BinOutput", "ExcelBinOutput", "Server", "ScriptSceneData"):
            archive.writestr(f"nested/{name}/fixture.json", "{}")
    for mode in ("GAME_ONLY", "HYBRID"):
        result = json.loads(run("--doctor", f"--mode={mode}", *args))
        if result["mode"] != mode or "GAME_DATA" not in result["stages"]:
            raise RuntimeError("Plan ignored the mode override")
    for uri in (sentinel, f"mongodb://user:{sentinel}@localhost:70000"):
        data["databaseInfo"] = {"game": {"connectionUri": uri}}
        config.write_text(json.dumps(data), encoding="utf-8")
        if "MONGO_URI" not in run("--doctor", *args, code=1):
            raise RuntimeError("Missing redacted URI diagnostic")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("jar", type=Path, nargs="?", default=Path("grasscutter-7.3.0.jar"))
    options = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="astaps-offline-") as temporary:
        verify(options.jar.resolve(strict=True), Path(temporary))
    print("Version, exclusive initialization, help, mode selection, ZIP, redaction and read-only checks passed")
