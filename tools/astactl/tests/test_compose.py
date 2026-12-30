"""Optional Compose model checks. No images, running daemon or containers needed."""

import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

REPO = Path(__file__).resolve().parents[3]


@unittest.skipUnless(shutil.which("docker"), "Docker CLI is unavailable")
class ComposeTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        version = subprocess.run(["docker", "compose", "version"], capture_output=True, timeout=15)
        if version.returncode:
            raise unittest.SkipTest("Docker Compose v2 is unavailable")

    def render(self, *, dev=False, **overrides):
        # Ignore local .env files, profile selections and compose.override.yaml.
        env = {k: v for k, v in os.environ.items()
               if not k.startswith(("COMPOSE_", "ASTAPS_", "MONGO_"))
               and k not in ("GRADLE_IMAGE", "JRE_IMAGE", "NODE_IMAGE")}
        with tempfile.TemporaryDirectory() as tmp:
            dotenv = Path(tmp) / "test.env"
            dotenv.write_text("".join(f"{k}={v}\n" for k, v in overrides.items()), encoding="utf-8")
            args = ["docker", "compose", "-f", str(REPO / "docker-compose.yaml"),
                    "--env-file", str(dotenv), "--project-name", "astaps-check"]
            if dev:
                args.extend(["--profile", "dev"])
            result = subprocess.run(args + ["config", "--format", "json"], env=env,
                                    capture_output=True, text=True, timeout=20)
        self.assertEqual(0, result.returncode, result.stderr)
        return json.loads(result.stdout)["services"]

    @staticmethod
    def ports(service):
        return {(p.get("host_ip"), int(p["published"]), p["target"], p["protocol"])
                for p in service["ports"]}

    def test_default_publication_preserves_host_defaults(self):
        services = self.render()
        self.assertEqual({"astaps-run", "mongodb-run"}, set(services))
        self.assertIn(services["astaps-run"]["stop_grace_period"], ("60s", "1m0s", "1m"))
        self.assertEqual({(None, 8088, 8088, "tcp"), (None, 22101, 22101, "tcp"),
                          (None, 22101, 22101, "udp")}, self.ports(services["astaps-run"]))
        self.assertEqual({("127.0.0.1", 27017, 27017, "tcp")}, self.ports(services["mongodb-run"]))

    def test_dev_separate_networks_and_loopback_overrides(self):
        ip = "127.0.0.1"
        services = self.render(dev=True, ASTAPS_BIND_ADDRESS=ip, ASTAPS_HTTP_PORT=18088,
                               ASTAPS_GAME_PORT=32101, MONGO_RUN_PORT=37017, MONGO_DEV_PORT=37018)
        self.assertEqual({"astaps-run", "mongodb-run", "astaps-dev", "mongodb-dev"}, set(services))
        for name, network, port in (("run", "default", 37017), ("dev", "dev", 37018)):
            server, database = services["astaps-" + name], services["mongodb-" + name]
            self.assertEqual({network}, set(server["networks"]))
            self.assertEqual({network}, set(database["networks"]))
            self.assertEqual({(ip, 18088, 8088, "tcp"), (ip, 32101, 22101, "tcp"),
                              (ip, 32101, 22101, "udp")}, self.ports(server))
            self.assertEqual({(ip, port, 27017, "tcp")}, self.ports(database))
            self.assertEqual("service_healthy", server["depends_on"]["mongodb-" + name]["condition"])
            check = database["healthcheck"]["test"]
            self.assertIn("--norc", check)
            self.assertIn("quit(db.adminCommand('ping').ok === 1 ? 0 : 1)", check)
