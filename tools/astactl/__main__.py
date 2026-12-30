"""AstaPS local operator commands, using only the Python standard library."""

import argparse
import json
import math
import os
import sys
import zipfile
import zlib
from pathlib import Path

sys.dont_write_bytecode = True
if __package__:
    from . import probes, snapshots
else:
    import probes
    import snapshots


def seconds(value):
    parsed = float(value)
    if not math.isfinite(parsed) or not 0 < parsed <= 86400:
        raise argparse.ArgumentTypeError("Choose a positive number of seconds, at most 86400.")
    return parsed


def server(value):
    try:
        return probes.origin(value)
    except ValueError:
        raise argparse.ArgumentTypeError(
            "Specify only an HTTP(S) origin without credentials, path, query or fragment."
        ) from None


def arguments():
    parser = argparse.ArgumentParser(
        prog="astactl", description="AstaPS operator file snapshots and deployment probes.")
    commands = parser.add_subparsers(dest="command", required=True)
    save = commands.add_parser(
        "backup", allow_abbrev=False, help="Back up operator files to a new ZIP archive."
    )
    save.add_argument("--root", type=Path, default=Path.cwd(), help="Server directory or checkout.")
    save.add_argument("--compose", action="store_true",
                      help="Use docker_volumes/astaps-run and the checkout's data directory.")
    save.add_argument("--include-config", action="store_true",
                      help="Include config.json, which may contain passwords. ZIP is unencrypted.")
    check = commands.add_parser("verify", help="Check every file against the manifest.")
    check.add_argument("--list", action="store_true", help="List verified relative file names.")
    stage = commands.add_parser("restore", help="Restore only to a new staging directory.")
    for action in (save, check, stage):
        action.add_argument("archive", type=Path)
    stage.add_argument("destination", type=Path, help="New directory under an existing parent.")
    for action in (check, stage):
        action.add_argument("--sha256", help="Trusted SHA-256 of the entire ZIP.")
    status = commands.add_parser("status", help="Read liveness, readiness and server counters.")
    wait = commands.add_parser("wait-ready", help="Wait for HTTP 200 and UP at /health/ready.")
    wait.add_argument("--interval", type=seconds, default=1.0, help="Retry delay in seconds.")
    for action, timeout in ((status, 5.0), (wait, 60.0)):
        action.add_argument("--url", type=server, default="http://127.0.0.1:8088",
                            help="Server origin. Default is http://127.0.0.1:8088.")
        action.add_argument("--timeout", type=seconds, default=timeout,
                            help=f"Total deadline in seconds. Default is {timeout:g}.")
    for action in (save, check, stage, status, wait):
        action.add_argument("--json", action="store_true", help="Print a JSON summary.")
    return parser.parse_args()


def execute(args):
    if args.command == "backup":
        return 0, snapshots.backup(args.root, args.archive, compose=args.compose,
                                   include_config=args.include_config)
    if args.command == "verify":
        return 0, snapshots.verify(args.archive, args.sha256, list_files=args.list)
    if args.command == "restore":
        return 0, snapshots.restore(args.archive, args.destination, args.sha256)
    if args.command == "wait-ready":
        result = probes.wait_ready(args.url, args.timeout, args.interval)
        return (0 if result["ready"]["status"] == "UP" else 3), result
    result = probes.status(args.url, args.timeout)
    return (0 if all(item["status"] == "UP" for item in result.values()) else 3), result


def main():
    args = arguments()
    try:
        code, summary = execute(args)
    except snapshots.SnapshotError as exc:
        code, summary = 1, {"error": str(exc)}
    except OSError as exc:
        code, summary = 1, {"error": os.strerror(exc.errno) if exc.errno else "File I/O failed."}
    except (zipfile.BadZipFile, zipfile.LargeZipFile, zlib.error, EOFError, ValueError,
            NotImplementedError, RecursionError, OverflowError):
        code, summary = 1, {"error": "Invalid or unsupported snapshot."}

    if args.json:
        print(json.dumps({"command": args.command, "ok": code == 0, **summary}))
    else:
        for field, value in summary.items():
            if isinstance(value, dict):
                value = " ".join(f"{k}={v}" for k, v in value.items())
            elif isinstance(value, list):
                value = "\n" + "\n".join(value)
            print(f"{field}: {value}", file=sys.stderr if code == 1 else sys.stdout)
    return code


if __name__ == "__main__":
    try:
        sys.exit(main())
    except KeyboardInterrupt:
        sys.exit(130)
