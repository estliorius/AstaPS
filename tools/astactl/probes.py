"""Small, bounded HTTP probes. Send no credentials, use no proxy, follow no redirects."""

import http.client
import json
import queue
import threading
import time
from urllib.parse import urlsplit

REASONS = {
    "LIVE", "READY", "NEW", "STARTING", "STOPPING", "STOPPED", "FAILED",
    "DATABASE_DOWN", "JVM_DEADLOCK", "GAME_UNAVAILABLE", "WAITING_FOR_TICK",
    "GAME_TICK_STALLED", "UNAVAILABLE",
}
MAX_RESPONSE = 1024 * 1024


def origin(value):
    if any(ch.isspace() or ord(ch) < 32 for ch in value) or "\\" in value:
        raise ValueError
    parsed = urlsplit(value)
    if (parsed.scheme not in ("http", "https") or not parsed.hostname
            or parsed.port == 0 or parsed.username is not None
            or parsed.path not in ("", "/") or parsed.query or parsed.fragment):
        raise ValueError
    return parsed


def _fetch(server, path, timeout):
    connection = (http.client.HTTPSConnection if server.scheme == "https"
                  else http.client.HTTPConnection)
    conn = connection(server.hostname, server.port, timeout=timeout)
    try:
        conn.request("GET", path, headers={"Accept": "application/json", "Connection": "close"})
        with conn.getresponse() as response:
            if response.status not in (200, 503):
                return None, "HTTP_" + str(response.status)
            body = response.read(MAX_RESPONSE + 1)
            if len(body) > MAX_RESPONSE:
                return None, "RESPONSE_TOO_LARGE"
            data = json.loads(body.decode("utf-8"))
            if not isinstance(data, dict):
                return None, "INVALID_RESPONSE"
            return response.status, data
    finally:
        conn.close()


def _request(server, path, deadline):
    # Socket timeouts cover individual reads only. The caller also bounds DNS and slow streams.
    remaining = deadline - time.monotonic()
    if remaining <= 0:
        return None, "TIMEOUT"
    result = queue.Queue(maxsize=1)

    def send():
        try:
            result.put(_fetch(server, path, min(remaining, 5.0)))
        except TimeoutError:
            result.put((None, "TIMEOUT"))
        except (ValueError, RecursionError, OverflowError):
            result.put((None, "INVALID_RESPONSE"))
        except (OSError, http.client.HTTPException):
            result.put((None, "UNAVAILABLE"))

    threading.Thread(target=send, daemon=True).start()
    try:
        return result.get(timeout=max(0.0, deadline - time.monotonic()))
    except queue.Empty:
        return None, "TIMEOUT"


def _probe(server, path, deadline):
    code, data = _request(server, path, deadline)
    if code is None:
        return {"status": "UNKNOWN", "reason": data}
    expected = "UP" if code == 200 else "DOWN"
    if data.get("status") != expected:
        return {"status": "UNKNOWN", "reason": "INVALID_RESPONSE"}
    reason = data.get("reason")
    expected_reason = "READY" if path == "/health/ready" else "LIVE"
    if (code == 200 and reason != expected_reason) or (code == 503 and reason in ("LIVE", "READY")):
        return {"status": "UNKNOWN", "reason": "INVALID_RESPONSE"}
    if not isinstance(reason, str) or reason not in REASONS:
        reason = "UNKNOWN"
    return {"status": expected, "reason": reason}


def _summary(server, deadline):
    code, data = _request(server, "/api/status", deadline)
    if code is None:
        return {"status": "UNKNOWN", "reason": data}
    if code != 200 or type(data.get("retcode")) is not int or data["retcode"] != 0:
        return {"status": "UNKNOWN", "reason": "INVALID_RESPONSE"}
    # Only expose known enums and counters. Never forward HTML, logs, identifiers or raw errors.
    if data.get("health") not in ("NORMAL", "BUSY", "WARNING", "DANGER"):
        # The HTTP compatibility fallback also returns 200 with retcode 0.
        return {"status": "UNKNOWN", "reason": "INVALID_RESPONSE"}
    result = {"status": "UP", "health": data["health"]}
    startup = data.get("lifecycle")
    if isinstance(startup, dict):
        if startup.get("phase") in ("NEW", "STARTING", "READY", "STOPPING", "STOPPED", "FAILED"):
            result["phase"] = startup["phase"]
        if type(startup.get("startupMillis")) is int and startup["startupMillis"] >= 0:
            result["startupMillis"] = startup["startupMillis"]
    for section, keys in (("game", ("players", "maxPlayers")),
                          ("jvm", ("usedMemoryBytes", "maxMemoryBytes"))):
        values = data.get(section)
        if isinstance(values, dict):
            result.update({key: values[key] for key in keys if type(values.get(key)) is int})
    return result


def status(server, timeout):
    deadline = time.monotonic() + timeout
    return {
        "live": _probe(server, "/health/live", deadline),
        "ready": _probe(server, "/health/ready", deadline),
        "server": _summary(server, deadline),
    }


def wait_ready(server, timeout, interval):
    deadline = time.monotonic() + timeout
    attempts = 0
    while True:
        attempts += 1
        ready = _probe(server, "/health/ready", deadline)
        if ready["status"] == "UP":
            break
        time.sleep(min(interval, max(0.0, deadline - time.monotonic())))
        if time.monotonic() >= deadline:
            break
    return {"ready": ready, "attempts": attempts}
