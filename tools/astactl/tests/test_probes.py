import json
import subprocess
import sys
import threading
import time
import unittest
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from unittest.mock import patch

TOOL = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(TOOL))
import probes


class Handler(BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def do_GET(self):
        self.server.calls.append(self.path)
        answers = self.server.routes[self.path]
        code, payload = answers[0] if len(answers) == 1 else answers.pop(0)
        data = payload if isinstance(payload, bytes) else json.dumps(payload).encode()
        self.send_response(code)
        if code == 302:
            self.send_header("Location", "/redirected")
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        try:
            self.wfile.write(data)
        except OSError:
            pass  # A deadline or a size check can close the connection early.


class ProbeTest(unittest.TestCase):
    def setUp(self):
        server = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
        self.calls = server.calls = []
        self.routes = server.routes = {
            "/health/live": [(200, {"status": "UP", "reason": "LIVE"})],
            "/health/ready": [(200, {"status": "UP", "reason": "READY"})],
            "/api/status": [(200, {
                "retcode": 0, "health": "NORMAL", "diagnosis": "private-value",
                "lifecycle": {"phase": "READY", "startupMillis": 15, "details": "private-value"},
                "game": {"players": 3, "maxPlayers": 30, "names": ["private-value"]},
                "jvm": {"usedMemoryBytes": 1024, "maxMemoryBytes": 4096},
            })],
            "/redirected": [(200, {"status": "UP"})],
        }
        self.url = f"http://127.0.0.1:{server.server_port}"
        self.origin = probes.origin(self.url)
        thread = threading.Thread(target=server.serve_forever, args=(0.02,), daemon=True)
        thread.start()
        self.addCleanup(server.server_close)
        self.addCleanup(server.shutdown)

    def cli(self, command, *args, url=None):
        return subprocess.run(
            [sys.executable, "-B", str(TOOL), command, "--url", url or self.url, "--json", *args],
            text=True, capture_output=True, timeout=10,
        )

    def test_status_has_only_summary_fields(self):
        result = self.cli("status")
        self.assertEqual(0, result.returncode, result.stderr)
        self.assertNotIn("private-value", result.stdout + result.stderr)
        self.assertEqual(["/health/live", "/health/ready", "/api/status"], self.calls)
        doc = json.loads(result.stdout)
        self.assertTrue(doc["ok"])
        self.assertEqual("UP", doc["live"]["status"])
        self.assertEqual("READY", doc["ready"]["reason"])
        self.assertEqual(3, doc["server"]["players"])
        self.assertEqual(4096, doc["server"]["maxMemoryBytes"])
        self.assertEqual("READY", doc["server"]["phase"])
        self.assertEqual(15, doc["server"]["startupMillis"])

    def test_legacy_missing_route_does_not_count_as_status(self):
        self.routes["/api/status"] = [(200, {"code": 0, "retcode": 0, "message": "OK", "data": {}})]
        result = self.cli("status")
        self.assertEqual(3, result.returncode)
        self.assertEqual("INVALID_RESPONSE", json.loads(result.stdout)["server"]["reason"])

    def test_wait_retries_with_no_extra_routes(self):
        self.routes["/health/ready"].insert(0, (503, {"status": "DOWN", "reason": "STARTING"}))
        result = self.cli("wait-ready", "--timeout", "3", "--interval", "0.01")
        self.assertEqual(0, result.returncode, result.stderr)
        self.assertEqual(2, json.loads(result.stdout)["attempts"])
        self.assertEqual(["/health/ready"] * 2, self.calls)

    def test_valid_negative_status_survives_a_wait_timeout(self):
        self.routes["/health/ready"] = [(503, {"status": "DOWN", "reason": "DATABASE_DOWN"})]
        for command in ("status", "wait-ready"):
            with self.subTest(command=command):
                result = self.cli(command, "--timeout", "0.5")
                self.assertEqual(3, result.returncode, result.stderr)
                self.assertEqual("DATABASE_DOWN", json.loads(result.stdout)["ready"]["reason"])

    def test_malformed_responses_and_redirects_are_never_ready(self):
        for answer in ((302, b""), (200, b"<html>private-value</html>"), (200, []),
                       (200, {"status": "DOWN"}), (503, {"status": "UP"}), (200, {"retcode": 0}),
                       (200, {"status": "UP"}), (200, {"status": "UP", "reason": "STARTING"}),
                       (200, {"status": "UP", "reason": "LIVE"}),
                       (503, {"status": "DOWN", "reason": "READY"})):
            with self.subTest(answer=answer):
                self.routes["/health/ready"] = [answer]
                result = probes.status(self.origin, 2)
                self.assertEqual("UNKNOWN", result["ready"]["status"])
                self.assertNotIn("private-value", str(result))
                self.assertNotIn("/redirected", self.calls)

    def test_oversized_body_is_rejected(self):
        self.routes["/health/ready"] = [(200, {"status": "UP", "additional": "a" * 1000})]
        with patch.object(probes, "MAX_RESPONSE", 256):
            result = probes.status(self.origin, 2)
        self.assertEqual("RESPONSE_TOO_LARGE", result["ready"]["reason"])

    def test_arbitrary_reasons_and_error_messages_not_returned(self):
        self.routes["/health/ready"] = [(503, {"status": "DOWN", "reason": "private-value"})]
        self.routes["/api/status"] = [(200, {"retcode": -1, "message": "private-value"})]
        result = self.cli("status")
        self.assertEqual(3, result.returncode)
        self.assertNotIn("private-value", result.stdout + result.stderr)
        self.assertEqual("UNKNOWN", json.loads(result.stdout)["ready"]["reason"])

    def test_total_deadline_bounds_stuck_resolver_or_stream(self):
        unblock = threading.Event()

        def stalled(*args):
            unblock.wait(5)
            return 200, {"status": "UP"}

        try:
            with patch.object(probes, "_fetch", side_effect=stalled):
                start = time.monotonic()
                status = probes.status(self.origin, 0.1)
                self.assertLess(time.monotonic() - start, 2)
                self.assertTrue(all(item["reason"] == "TIMEOUT" for item in status.values()))
        finally:
            unblock.set()

    def test_invalid_urls_and_durations_make_no_requests(self):
        for value in ("file:///tmp/a", "https://user:private-value@example.org", self.url + "/path",
                      self.url + "?q=private-value", "http://localhost:0", "http://localhost:65536"):
            with self.assertRaises(ValueError):
                probes.origin(value)
        response = self.cli("status", url="https://user:private-value@example.org")
        self.assertEqual(2, response.returncode)
        self.assertNotIn("private-value", response.stdout + response.stderr)
        for arg in ("nan", "0", "inf", "-1"):
            self.assertEqual(2, self.cli("wait-ready", "--interval", arg).returncode)
        self.assertFalse(self.calls)
