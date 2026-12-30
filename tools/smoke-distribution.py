#!/usr/bin/env python3
"""Check a locally built server ZIP from outside the checkout, including paths with spaces."""

import argparse
from hashlib import sha256
import os
from pathlib import Path
import subprocess
import sys
import tempfile
from zipfile import ZipFile


def digest(path: Path) -> bytes:
    result = sha256()
    with path.open("rb") as source:
        for chunk in iter(lambda: source.read(1024 * 1024), b""):
            result.update(chunk)
    return result.digest()


def check(archive: Path, jar: Path, directory: Path) -> None:
    home = directory / archive.stem
    script = home / "bin" / "Grasscutter"
    batch = script.with_suffix(".bat")
    packed = home / "lib" / jar.name
    files = [
        packed, script, batch, home / "LICENSE", home / "README.md",
        *(home / "docs" / name for name in ("astactl.md", "operations-monitoring.md", "docker.md")),
        *(home / "tools" / "astactl" / name for name in ("__main__.py", "snapshots.py", "probes.py")),
    ]
    with ZipFile(archive) as distribution:
        expected = {file.relative_to(directory).as_posix() for file in files}
        actual = [entry.filename for entry in distribution.infolist() if not entry.is_dir()]
        if sorted(actual) != sorted(expected):
            raise RuntimeError("Unexpected distribution layout or duplicate dependency")
        mode = distribution.getinfo(script.relative_to(directory).as_posix()).external_attr >> 16
        if os.name != "nt" and not mode & 0o100:
            raise RuntimeError("UNIX launch script is not executable")
        for name in expected:
            distribution.extract(name, directory)

    if digest(packed) != digest(jar):
        raise RuntimeError("Distribution does not contain the verified JAR")
    if jar.name not in batch.read_text(encoding="utf-8"):
        raise RuntimeError("Windows script does not reference the server JAR")
    script.chmod(0o755)
    launcher = batch if os.name == "nt" else script
    work = directory / "empty deployment"
    work.mkdir()
    version = subprocess.check_output([str(launcher), "--version"], cwd=work, text=True, timeout=30)
    if not version.strip().startswith("Grasscutter version: ") or any(work.iterdir()):
        raise RuntimeError("Packaged launcher failed its offline check")
    help_text = subprocess.check_output(
        [sys.executable, "-B", str(home / "tools" / "astactl"), "--help"],
        cwd=work, text=True, timeout=15)
    if not all(name in help_text for name in ("backup", "verify", "restore", "status", "wait-ready")):
        raise RuntimeError("Incomplete astactl package")
    print("Server ZIP, single JAR, launcher and operations CLI verified")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--archive", type=Path, default=Path("build/distributions/Grasscutter-7.3.0.zip"))
    parser.add_argument("--jar", type=Path, default=Path("grasscutter-7.3.0.jar"))
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="AstaPS distribution ") as temporary:
        check(args.archive, args.jar, Path(temporary))
