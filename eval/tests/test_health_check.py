"""tools/health/check.sh (docs/RELEASE.md section 8) against fake deployments: it must fail each way
the public site can break, and pass a healthy one."""

import json
import os
import socket
import subprocess
import threading
from http.server import BaseHTTPRequestHandler, HTTPServer
from pathlib import Path

import pytest

SCRIPT = Path(__file__).resolve().parents[2] / "tools" / "health" / "check.sh"


def serve(mode: str):
    class H(BaseHTTPRequestHandler):
        def log_message(self, *a):
            pass

        def send(self, code, body, ctype="application/json"):
            b = body.encode()
            self.send_response(code)
            self.send_header("Content-Type", ctype)
            self.send_header("Content-Length", str(len(b)))
            self.end_headers()
            self.wfile.write(b)

        def do_GET(self):
            if self.path == "/":
                return self.send(200, "<!doctype html><html><body>dashboard</body></html>", "text/html")
            if mode == "no_api":  # the proxy can't reach the API
                return self.send(502, "bad gateway", "text/plain")
            if mode == "spa_fallback":  # a page where the API should be
                return self.send(200, "<!doctype html><html></html>", "text/html")
            if self.path == "/healthz":
                return self.send(200, json.dumps({"status": "ok"}))
            if self.path == "/v1/clips":
                return self.send(200, json.dumps({"clips": [] if mode == "empty_db" else [{"id": "a"}]}))
            return self.send(404, "")

    srv = HTTPServer(("127.0.0.1", 0), H)
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    return srv


def check(base: str) -> tuple[int, str]:
    env = {**os.environ, "HEALTH_ATTEMPTS": "1", "HEALTH_WAIT_S": "0"}
    p = subprocess.run(["bash", str(SCRIPT), base], capture_output=True, text=True, env=env, timeout=60)
    return p.returncode, p.stdout


@pytest.mark.parametrize("mode, failing", [
    ("healthy", set()),
    ("no_api", {"api", "database"}),
    ("spa_fallback", {"api", "database"}),
    ("empty_db", {"database"}),
])
def test_check_fails_exactly_the_broken_parts(mode, failing):
    srv = serve(mode)
    try:
        code, out = check(f"http://127.0.0.1:{srv.server_port}")
    finally:
        srv.shutdown()
    failed = {line.split()[1] for line in out.splitlines() if line.startswith("FAIL")}
    assert failed == failing, out
    assert code == (1 if failing else 0)


def test_check_fails_everything_when_nothing_answers():
    s = socket.socket()
    s.bind(("127.0.0.1", 0))
    port = s.getsockname()[1]
    s.close()  # nothing listens on it now
    code, out = check(f"http://127.0.0.1:{port}")
    assert code == 1
    assert {line.split()[1] for line in out.splitlines() if line.startswith("FAIL")} == {"dashboard", "api", "database"}
