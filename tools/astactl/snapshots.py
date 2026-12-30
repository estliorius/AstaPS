"""Offline snapshots of AstaPS operator files. No MongoDB files or executable plugins."""

import hashlib
import json
import os
import re
import stat
import tempfile
import unicodedata
from datetime import datetime, timezone
from pathlib import Path
from zipfile import ZIP_DEFLATED, ZIP_STORED, ZipFile

FORMAT = "astaps-operator-files/v1"
MANIFEST = "manifest.json"
SUFFIXES = {".json", ".yaml", ".yml", ".lcss", ".tsv", ".tsj", ".csv", ".toml", ".properties"}
TREES = {"config", "rewards", "data"}
EXCLUDED = {"db", "mongodb", "mongodb-run", "mongodb-dev", "docker_volumes",
            "plugins", "logs", "resources", "cache", "node_modules"}
MAX_ENTRIES = 10_000
MAX_MANIFEST = 8 * 1024 * 1024
MAX_BYTES = 512 * 1024 * 1024
CHUNK = 1024 * 1024
RESERVED = re.compile(r"^(CON|PRN|AUX|NUL|CONIN\$|CONOUT\$|COM[1-9¹²³]|LPT[1-9¹²³])$", re.I)


class SnapshotError(Exception):
    """Safe to display without including file contents or untrusted archive paths."""


def _component(name):
    # Also reject Windows aliases, alternate data streams and ambiguous names on POSIX.
    if (not name or name.startswith(".") or name.endswith((".", " "))
            or RESERVED.fullmatch(name.split(".")[0].rstrip())
            or any(ch in '<>:"/\\|?*' or unicodedata.category(ch).startswith("C") for ch in name)
            or len(name.encode("utf-8")) > 255):
        raise SnapshotError("Unsupported or unsafe file name in snapshot.")


def _validate_paths(paths):
    if not 0 < len(paths) <= MAX_ENTRIES:
        raise SnapshotError("Expected 1 to 10,000 operator files. Check the root and backup options.")
    names = {}
    for path in paths:
        if not isinstance(path, str) or len(path.encode("utf-8")) > 1024:
            raise SnapshotError("Invalid snapshot path.")
        parts = path.split("/")
        if path not in ("config.json", "config-born.json") and (
            not 2 <= len(parts) <= 32 or parts[0] not in TREES
            or any(p.casefold() in EXCLUDED for p in parts[1:-1])
            or Path(parts[-1]).suffix.lower() not in SUFFIXES
        ):
            raise SnapshotError("Snapshot contains a file outside the operator-file policy.")
        for i, part in enumerate(parts):
            _component(part)
            prefix = "/".join(parts[:i + 1])
            key = unicodedata.normalize("NFC", prefix.casefold())
            is_file = i == len(parts) - 1
            if key in names and (is_file or names[key] != (prefix, False)):
                raise SnapshotError("Duplicate or conflicting snapshot paths.")
            names[key] = (prefix, is_file)


def _check_kind(info, directory=False):
    valid = stat.S_ISDIR(info.st_mode) if directory else stat.S_ISREG(info.st_mode)
    if not valid or getattr(info, "st_file_attributes", 0) & stat.FILE_ATTRIBUTE_REPARSE_POINT:
        raise SnapshotError("Expected ordinary files and directories. Links are not supported.")


def _directory(path):
    _check_kind(path.lstat(), directory=True)
    return path.resolve(strict=True)


def _new_destination(path):
    target = _directory(path.parent) / path.name
    if not path.name or path.name in (".", "..") or os.path.lexists(target):
        raise SnapshotError("Destination already exists. Choose a new path with an existing parent.")
    return target


def _identity(info):
    return (info.st_dev, info.st_ino, info.st_size, info.st_mtime_ns, info.st_ctime_ns)


def _collect(runtime, data, include_config):
    files = {}
    total = 0

    def visit(path, name, *, directory=False, optional=False):
        nonlocal total
        try:
            info = path.lstat()
        except FileNotFoundError:
            if optional:
                return
            raise SnapshotError("Requested file missing or changed during backup.") from None
        _check_kind(info, directory)
        if directory:
            if name.count("/") >= 31:
                raise SnapshotError("Operator directory is too deep.")
            for child in sorted(path.iterdir()):
                if child.name.startswith(".") or child.name.casefold() in EXCLUDED:
                    continue
                child_info = child.lstat()
                is_dir = stat.S_ISDIR(child_info.st_mode)
                _check_kind(child_info, is_dir)
                if is_dir or child.suffix.lower() in SUFFIXES:
                    visit(child, name + "/" + child.name, directory=is_dir)
        else:
            if info.st_nlink != 1:
                raise SnapshotError("Hard-linked operator files are not supported.")
            total += info.st_size
            if total > MAX_BYTES or len(files) >= MAX_ENTRIES:
                raise SnapshotError("Snapshot exceeds the size or file count limit.")
            files[name] = (path, _identity(info))

    if include_config:
        visit(runtime / "config.json", "config.json")
    visit(runtime / "config-born.json", "config-born.json", optional=True)
    for name in ("config", "rewards", "data"):
        source = data if name == "data" else runtime / name
        visit(source, name, directory=True, optional=True)
    _validate_paths(files)
    return files


def _open_regular(path):
    info = path.lstat()
    _check_kind(info)
    flags = os.O_RDONLY | getattr(os, "O_BINARY", 0) | getattr(os, "O_NOFOLLOW", 0)
    # Don't block on a FIFO if somebody replaces a file between lstat and open.
    fd = os.open(path, flags | getattr(os, "O_NONBLOCK", 0))
    try:
        _check_kind(os.fstat(fd))
        return os.fdopen(fd, "rb")
    except BaseException:
        os.close(fd)
        raise


def _digest(reader, expected_size, writer=None):
    digest = hashlib.sha256()
    size = 0
    while block := reader.read(CHUNK):
        size += len(block)
        if size > expected_size:
            raise SnapshotError("File exceeds its declared size.")
        digest.update(block)
        if writer is not None:
            writer.write(block)
    if size != expected_size:
        raise SnapshotError("File size changed or does not match the manifest.")
    return digest.hexdigest()


def backup(root: Path, archive: Path, *, compose=False, include_config=False):
    root = _directory(root)
    runtime = root
    if compose:
        volumes = _directory(root / "docker_volumes")
        runtime = _directory(volumes / "astaps-run")
    data = root / "data"
    target = _new_destination(archive)
    if (any(target.is_relative_to(p) for p in (data, runtime / "config", runtime / "rewards"))
            or target in (runtime / "config.json", runtime / "config-born.json")):
        raise SnapshotError("Place the backup outside the operator files.")

    files = _collect(runtime, data, include_config)
    manifest = {"format": FORMAT, "createdUtc": datetime.now(timezone.utc).strftime(
        "%Y-%m-%dT%H:%M:%SZ"), "files": []}
    temp = tempfile.NamedTemporaryFile(dir=target.parent, prefix=".astactl-", delete=False)
    try:
        with temp:
            with ZipFile(temp, "w", compression=ZIP_DEFLATED) as output:
                for name, (path, signature) in files.items():
                    with _open_regular(path) as reader, output.open(name, "w") as writer:
                        if _identity(os.fstat(reader.fileno())) != signature:
                            raise SnapshotError("Source changed. Stop the server and retry.")
                        size = signature[2]
                        checksum = _digest(reader, size, writer)
                    manifest["files"].append({"path": name, "size": size, "sha256": checksum})
                output.writestr(MANIFEST, json.dumps(manifest, ensure_ascii=False).encode("utf-8"))
            temp.flush()
            os.fsync(temp.fileno())
        if _collect(runtime, data, include_config) != files:
            raise SnapshotError("Source changed. Stop the server and retry.")
        result = verify(Path(temp.name))
        # Publish in one step, failing if the destination appeared during compression.
        if os.name == "nt":
            os.rename(temp.name, target)
        else:
            os.link(temp.name, target)
        return result
    finally:
        Path(temp.name).unlink(missing_ok=True)


def _unique_object(pairs):
    result = dict(pairs)
    if len(result) != len(pairs):
        raise SnapshotError("Ambiguous JSON manifest.")
    return result


def _manifest(source):
    members = source.infolist()
    if not 2 <= len(members) <= MAX_ENTRIES + 1:
        raise SnapshotError("Invalid number of archive members.")
    entries = {}
    for entry in members:
        name = entry.filename
        if (name != entry.orig_filename or name in entries or entry.is_dir()
                or entry.flag_bits & 1 or entry.compress_type not in (ZIP_STORED, ZIP_DEFLATED)
                or entry.external_attr & (stat.FILE_ATTRIBUTE_DIRECTORY | stat.FILE_ATTRIBUTE_REPARSE_POINT)
                or stat.S_IFMT(entry.external_attr >> 16) not in (0, stat.S_IFREG)):
            raise SnapshotError("Unsafe, duplicate or unsupported ZIP member.")
        entries[name] = entry

    metadata = entries.pop(MANIFEST, None)
    if metadata is None or metadata.file_size > MAX_MANIFEST:
        raise SnapshotError("Manifest missing or too large.")
    doc = json.loads(source.read(metadata).decode("utf-8"), object_pairs_hook=_unique_object)
    if (not isinstance(doc, dict) or doc.get("format") != FORMAT
            or not isinstance(doc.get("createdUtc"), str)
            or not isinstance(doc.get("files"), list)
            or len(doc["files"]) != len(entries)):
        raise SnapshotError("Unsupported or incomplete snapshot manifest.")
    datetime.strptime(doc["createdUtc"], "%Y-%m-%dT%H:%M:%SZ")
    total = 0
    paths = []
    for row in doc["files"]:
        if not isinstance(row, dict):
            raise SnapshotError("Invalid manifest entry.")
        name, size, checksum = row.get("path"), row.get("size"), row.get("sha256")
        if (not isinstance(name, str) or name not in entries or type(size) is not int
                or size < 0 or size != entries[name].file_size
                or not isinstance(checksum, str) or not re.fullmatch("[a-f0-9]{64}", checksum)):
            raise SnapshotError("Manifest does not match the archive.")
        total += size
        if total > MAX_BYTES:
            raise SnapshotError("Snapshot exceeds the uncompressed size limit.")
        paths.append(name)
    _validate_paths(paths)
    return doc, total


def _write_new(path, reader, size):
    path.parent.mkdir(parents=True, exist_ok=True, mode=0o700)
    fd = os.open(path, os.O_CREAT | os.O_EXCL | os.O_WRONLY | getattr(os, "O_BINARY", 0), 0o600)
    with os.fdopen(fd, "wb") as target:
        checksum = _digest(reader, size, target)
        target.flush()
        os.fsync(target.fileno())
    return checksum


def _process(archive, expected, *, staging=None, list_files=False):
    with _open_regular(archive) as reader:
        identity = _identity(os.fstat(reader.fileno()))
        if identity[2] > MAX_BYTES + 32 * 1024 * 1024:
            raise SnapshotError("Archive exceeds the size limit.")
        digest = _digest(reader, identity[2])
        if expected is not None and expected.lower() != digest:
            raise SnapshotError("Archive SHA-256 does not match the trusted digest.")
        reader.seek(0)
        with ZipFile(reader) as source:
            doc, total = _manifest(source)
            for row in doc["files"]:
                with source.open(row["path"]) as stream:
                    if staging is None:
                        actual = _digest(stream, row["size"])
                    else:
                        actual = _write_new(staging / row["path"], stream, row["size"])
                if actual != row["sha256"]:
                    raise SnapshotError("File SHA-256 does not match the manifest.")
        if identity != _identity(os.fstat(reader.fileno())):
            raise SnapshotError("Archive changed during verification.")

    paths = [row["path"] for row in doc["files"]]
    result = {"createdUtc": doc["createdUtc"], "fileCount": len(paths), "bytes": total,
              "includesConfig": "config.json" in paths, "sha256": digest}
    if list_files:
        result["files"] = sorted(paths)
    return result


def verify(archive: Path, expected=None, *, list_files=False):
    return _process(archive, expected, list_files=list_files)


def restore(archive: Path, destination: Path, expected=None):
    target = _new_destination(destination)
    # Nothing is visible at the requested path until every member has been checked.
    with tempfile.TemporaryDirectory(dir=target.parent, prefix=".astactl-") as staging:
        result = _process(archive, expected, staging=Path(staging))
        _new_destination(target)
        os.rename(staging, target)
    return result
