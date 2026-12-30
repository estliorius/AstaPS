import hashlib
import json
import os
import stat
import subprocess
import sys
import tempfile
import unittest
import warnings
from pathlib import Path
from unittest.mock import patch
from zipfile import ZIP_STORED, ZipFile, ZipInfo

TOOL = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(TOOL))
import snapshots


def cli(*args):
    return subprocess.run(
        [sys.executable, "-B", str(TOOL), *args], capture_output=True, text=True, timeout=10
    )


class SnapshotTest(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.base = Path(tmp.name).resolve()
        self.root = self.base / "server"
        self.root.mkdir()
        self.archive = self.base / "snapshot.zip"
        self.target = self.base / "staging"

    def write(self, name, content=b"test"):
        file = self.root / name
        file.parent.mkdir(parents=True, exist_ok=True)
        file.write_bytes(content)
        return file

    def assert_clean(self):
        self.assertFalse(self.target.exists())
        self.assertEqual([], list(self.base.glob(".astactl-*")))

    def test_round_trip_with_unicode_and_exclusions(self):
        included = {
            "config-born.json": b"{}",
            "rewards/policy.lcss": b"",
            "rewards/loot.yaml": b"test: []\r\n",
            "config/本地/示例.tsv": "记录\t9\n".encode(),
            "data/user_state.json": b"a" * (snapshots.CHUNK + 1),
        }
        for name, data in included.items():
            self.write(name, data)
        for name in ("config.json", "data/.env", "data/.private/state.json", "data/db/info.json",
                     "data/db/mongod.lock", "data/journal/x.wt", "data/dump.bin", "logs/event.json",
                     "data/cache/temp.json", "plugins/plugin.jar", "resources/Map.json"):
            self.write(name, b"must stay outside")
        saved = snapshots.backup(self.root, self.archive)
        self.assertFalse(saved["includesConfig"])
        self.assertEqual(len(included), saved["fileCount"])
        self.assertEqual(sum(map(len, included.values())), saved["bytes"])
        self.assertEqual(hashlib.sha256(self.archive.read_bytes()).hexdigest(), saved["sha256"])
        checked = snapshots.verify(self.archive, saved["sha256"].upper(), list_files=True)
        self.assertEqual(sorted(included), checked["files"])
        self.assertEqual(saved, snapshots.restore(self.archive, self.target, saved["sha256"]))
        files = {f.relative_to(self.target).as_posix(): f.read_bytes()
                 for f in self.target.rglob("*") if f.is_file()}
        self.assertEqual(included, files)
        if os.name == "posix":
            for file in [self.archive, self.target, *(self.target / name for name in files)]:
                self.assertEqual(0, file.stat().st_mode & 0o077)

    def test_sensitive_config_requires_full_flag(self):
        self.write("config.json", b"private-server-config")
        result = cli("backup", self.archive, "--root", self.root, "--inc")
        self.assertEqual(2, result.returncode)
        self.assertFalse(self.archive.exists())

    def test_compose_uses_bind_mount_and_explicit_config(self):
        self.write("data/state.json", b"mounted")
        self.write("config.json", b"wrong root")
        self.write("docker_volumes/astaps-run/config.json", b"private-server-config")
        self.write("docker_volumes/astaps-run/data/state.json", b"wrong data")
        self.write("docker_volumes/astaps-run/rewards/registry.tsv")
        self.write("docker_volumes/mongodb-run/collection.json")
        self.write("docker_volumes/astaps-dev/config.json")
        response = cli("backup", self.archive, "--root", self.root, "--compose", "--include-config", "--json")
        self.assertEqual(0, response.returncode, response.stderr)
        self.assertNotIn("private-server-config", response.stdout + response.stderr)
        saved = json.loads(response.stdout)
        self.assertTrue(saved["includesConfig"])
        self.assertEqual(3, saved["fileCount"])
        self.assertEqual(0, cli("verify", self.archive, "--list").returncode)
        self.assertEqual(0, cli("restore", self.archive, self.target, "--sha256", saved["sha256"]).returncode)
        self.assertEqual(b"mounted", (self.target / "data/state.json").read_bytes())
        self.assertEqual(b"private-server-config", (self.target / "config.json").read_bytes())

    def test_empty_or_missing_requested_config_fails(self):
        self.write("config.json", b"sensitive")
        with self.assertRaises(snapshots.SnapshotError):
            snapshots.backup(self.root, self.archive)
        (self.root / "config.json").unlink()
        self.write("data/a.json")
        with self.assertRaises(snapshots.SnapshotError):
            snapshots.backup(self.root, self.archive, include_config=True)
        self.assertFalse(self.archive.exists())
        self.assert_clean()

    def test_existing_destinations_untouched(self):
        self.write("data/safe.json")
        snapshots.backup(self.root, self.archive)
        original = self.archive.read_bytes()
        self.write("data/another.json")
        with self.assertRaises(snapshots.SnapshotError):
            snapshots.backup(self.root, self.archive)
        self.assertEqual(original, self.archive.read_bytes())
        self.target.mkdir()
        with self.assertRaises(snapshots.SnapshotError):
            snapshots.restore(self.archive, self.target)
        marker = self.target / "important"
        marker.write_bytes(b"kept")
        with self.assertRaises(snapshots.SnapshotError):
            snapshots.restore(self.archive, self.target)
        self.assertEqual(b"kept", marker.read_bytes())
        with self.assertRaises(snapshots.SnapshotError):
            snapshots.backup(self.root, self.root / "data/nested.zip")

    def test_wrong_external_digest_is_rejected_before_restore(self):
        self.write("data/x.json")
        snapshots.backup(self.root, self.archive)
        with self.assertRaises(snapshots.SnapshotError):
            snapshots.restore(self.archive, self.target, "0" * 64)
        self.assert_clean()

    def test_changed_file_set_prevents_publication(self):
        self.write("data/sample.json")
        original = snapshots._digest

        def changing(*args):
            self.write("data/appeared.json")
            return original(*args)

        with patch.object(snapshots, "_digest", side_effect=changing):
            with self.assertRaises(snapshots.SnapshotError):
                snapshots.backup(self.root, self.archive)
        self.assertFalse(self.archive.exists())
        self.assert_clean()

    def test_partial_write_leaves_no_published_backup_or_restoration(self):
        self.write("data/sample.json")
        with patch.object(snapshots, "_digest", side_effect=OSError("disk full")):
            with self.assertRaises(OSError):
                snapshots.backup(self.root, self.archive)
        self.assertFalse(self.archive.exists())
        self.assert_clean()
        snapshots.backup(self.root, self.archive)
        with patch.object(snapshots, "_write_new", side_effect=OSError("disk full")):
            with self.assertRaises(OSError):
                snapshots.restore(self.archive, self.target)
        self.assert_clean()

    def test_rejects_source_links_and_destination_links(self):
        source = self.write("config.json")
        self.write("data/real.json")
        link = self.root / "data/link.json"
        try:
            link.symlink_to(source)
        except (OSError, NotImplementedError):
            self.skipTest("No symlink privileges")
        with self.assertRaises(snapshots.SnapshotError):
            snapshots.backup(self.root, self.archive)
        link.unlink()
        snapshots.backup(self.root, self.archive)
        self.target.symlink_to(self.base / "absent", target_is_directory=True)
        with self.assertRaises(snapshots.SnapshotError):
            snapshots.restore(self.archive, self.target)
        self.assertTrue(self.target.is_symlink())

    def test_hard_link_cannot_expose_excluded_config(self):
        source = self.write("config.json")
        self.write("data/real.json")
        try:
            os.link(source, self.root / "data/copy.json")
        except OSError:
            self.skipTest("No hard-link support")
        with self.assertRaises(snapshots.SnapshotError):
            snapshots.backup(self.root, self.archive)
        self.assertFalse(self.archive.exists())

    def make_snapshot(self, names, *, modify=lambda doc: None, attrs=0):
        doc = {"format": snapshots.FORMAT, "createdUtc": "2026-01-01T00:00:00Z", "files": []}
        with ZipFile(self.archive, "w", ZIP_STORED) as output:
            for path in names:
                member = ZipInfo(path)
                member.external_attr = attrs
                output.writestr(member, b"row")
                doc["files"].append({"path": path, "size": 3, "sha256": hashlib.sha256(b"row").hexdigest()})
            modify(doc)
            output.writestr(snapshots.MANIFEST, json.dumps(doc))

    def test_unsafe_and_ambiguous_paths_never_reach_extraction(self):
        for names in (
            ["../escape.json"], ["data/../escape.json"], ["data/ab/../../other.json"],
            ["data//a.json"], ["data/./a.json"], ["data/a\\b.json"], ["data/x:alternate.json"],
            ["C:/data/test.json"], ["/data/outside.json"], ["data/CON.json"], ["data/end./test.json"],
            ["data/.hidden.json"], ["data/script.sh"], ["data/db/sample.json"], ["plugins/abc.json"],
            ["data/x.json", "data/X.json"], ["data/É.json", "data/E\u0301.json"],
            ["data/x.json", "data/x.json/other.json"], ["data/cfg/one.json", "data/CFG/two.json"],
        ):
            with self.subTest(names=names):
                self.make_snapshot(names)
                with patch.object(snapshots, "_write_new") as write:
                    with self.assertRaises(snapshots.SnapshotError):
                        snapshots.restore(self.archive, self.target)
                    write.assert_not_called()
                self.assert_clean()

    def test_duplicate_and_special_members_are_refused(self):
        with warnings.catch_warnings():
            warnings.simplefilter("ignore", UserWarning)
            self.make_snapshot(["data/x.json", "data/x.json"])
        with self.assertRaises(snapshots.SnapshotError):
            snapshots.verify(self.archive)
        for attrs in (stat.S_IFLNK << 16, stat.S_IFIFO << 16, stat.FILE_ATTRIBUTE_REPARSE_POINT):
            with self.subTest(attrs=attrs):
                self.make_snapshot(["data/x.json"], attrs=attrs)
                with self.assertRaises(snapshots.SnapshotError):
                    snapshots.verify(self.archive)

    def test_manifest_and_size_limits(self):
        for change in (lambda doc: doc.update(format="other"),
                       lambda doc: doc["files"].pop(),
                       lambda doc: doc["files"][0].update(size=False),
                       lambda doc: doc["files"][0].update(path="data/z.json"),
                       lambda doc: doc["files"][0].update(path="data/b.json"),
                       lambda doc: doc["files"][1].update(sha256="0" * 64)):
            self.make_snapshot(["data/a.json", "data/b.json"], modify=change)
            with self.assertRaises(snapshots.SnapshotError):
                snapshots.restore(self.archive, self.target)
            self.assert_clean()
        self.make_snapshot(["data/a.json", "data/b.json"])
        with patch.object(snapshots, "MAX_BYTES", 5):
            with self.assertRaises(snapshots.SnapshotError):
                snapshots.restore(self.archive, self.target)
        self.assert_clean()

    def test_bad_zip_and_modified_payload_have_clean_cli_errors(self):
        self.archive.write_bytes(b"bad archive: hidden-secret")
        response = cli("verify", self.archive, "--json")
        self.assertEqual(1, response.returncode)
        self.assertNotIn("hidden-secret", response.stdout + response.stderr)
        self.assertFalse(json.loads(response.stdout)["ok"])
        self.make_snapshot(["data/test.json"])
        self.archive.write_bytes(self.archive.read_bytes().replace(b"row", b"bad", 1))
        response = cli("restore", self.archive, self.target, "--json")
        self.assertEqual(1, response.returncode)
        self.assertNotIn("Traceback", response.stderr)
        self.assert_clean()
