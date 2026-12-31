"""Exercise cleanup of a synthetic login on a disposable loopback node."""
from contextlib import closing
from http.client import HTTPConnection
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
import sqlite3
import subprocess
import threading
import unittest

import system


class Cleanup(unittest.TestCase):
    def exercise(self, *, reject):
        app = system.Native()
        self.addCleanup(app.doCleanups)
        app.setUp()
        app.create_user()
        closes = []
        sessions = []
        # Each server has one fixed local upstream. Do not log URLs, headers,
        # request bodies or response data. Drop only the selected response.
        class Relay(BaseHTTPRequestHandler):
            def log_message(self, *_):
                pass

            def forward(self):
                target = self.server.target
                closing_game = (target == app.game and self.command == "DELETE" and
                                self.path == "/api/v1/connect")
                closing_session = (target == app.web and self.command == "DELETE" and
                                   self.path == "/api/v1/session")
                if closing_game and reject:
                    closes.append(422)
                    self.reply(422, "application/json", b'{"error":"CONNECTION_REQUIRED"}')
                    return
                length = int(self.headers.get("Content-Length", "0"))
                if not self.path.startswith("/api/v1/") or not 0 <= length <= 4 << 20:
                    self.send_error(400)
                    return
                headers = {key: self.headers[key] for key in ("Content-Type", "Authorization", "Accept", "If-Match")
                           if key in self.headers}
                with closing(HTTPConnection(system.HOST, target, timeout=8)) as client:
                    client.request(self.command, self.path, body=self.rfile.read(length), headers=headers)
                    response = client.getresponse()
                    data = response.read()
                    if closing_game:
                        closes.append(response.status)
                        if len(closes) == 1:
                            # The game server has already acknowledged closure.
                            # EOF on a fresh socket simulates a lost response.
                            self.close_connection = True
                            return
                    if closing_session:
                        sessions.append(response.status)
                    self.reply(response.status, response.getheader("Content-Type"), data, response.getheader("ETag"))

            def reply(self, status, media, data, tag=None):
                self.send_response(status)
                self.send_header("Content-Type", media)
                self.send_header("Content-Length", str(len(data)))
                self.send_header("Connection", "close")
                if tag:
                    self.send_header("ETag", tag)
                self.end_headers()
                self.wfile.write(data)

            do_GET = do_POST = do_DELETE = forward

        def launch(target):
            listener = ThreadingHTTPServer((system.HOST, 0), Relay)
            self.addCleanup(listener.server_close)
            listener.target = target
            worker = threading.Thread(target=listener.serve_forever, args=(0.05,), daemon=True)
            worker.start()
            self.addCleanup(worker.join, 5)
            self.addCleanup(listener.shutdown)
            return str(listener.server_port)

        dispatch = launch(app.web)
        game = launch(app.game)
        app.config["server"]["game"]["accessPort"] = int(game)
        app.save()
        with app.running():
            result = subprocess.run([system.BINARY, "probe", "CN", "local", system.HOST, dispatch, game,
                                     app.account["username"], "--json"], input=(app.password + "\n").encode(),
                                    capture_output=True, timeout=45)
        for output in (result.stdout, result.stderr):
            self.assertFalse(any(value.encode() in output for value in app.account.values()))
            self.assertNotRegex(output, rb"[a-fA-F0-9]{64}|Authorization|token|accountId")
        report = json.loads(result.stdout)
        self.assertEqual(sessions, [200], report)
        self.assertTrue(report["sessionRevoked"])
        self.assertEqual(closes, [422] if reject else [200, 200], report)
        self.assertEqual(report["connectionClosed"], not reject)
        self.assertEqual(report["ok"], not reject)
        self.assertEqual(result.returncode, int(reject))
        if reject:
            self.assertEqual((report["stage"], report["error"]), ("cleanup", "CLEANUP_FAILED"))
        with closing(sqlite3.connect(app.root / "astaps.sqlite3")) as db:
            self.assertEqual(db.execute("SELECT count(*) FROM sessions").fetchone()[0], 0)

    def test_lost_confirmation(self):
        self.exercise(reject=False)

    def test_http_rejection_is_not_retried(self):
        self.exercise(reject=True)


if __name__ == "__main__":
    unittest.main(verbosity=2)
