#!/usr/bin/env python3
"""Loopback-only HTTP fixture for tools/qa_installer_fallback.ps1.

Not a product dependency. Configuration is a JSON file mapping URL paths to
responses. {BASE} in a response body expands to this server's loopback URL.
"""
import argparse
import base64
import json
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from urllib.parse import urlsplit


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--config", required=True)
    parser.add_argument("--port-file", required=True)
    args = parser.parse_args()

    config = json.loads(Path(args.config).read_text(encoding="utf-8-sig"))
    routes = config.get("routes", {})
    logs = []
    lock = threading.Lock()
    base_url = ""

    class Handler(BaseHTTPRequestHandler):
        def log_message(self, format, *values):
            pass

        def _send(self, status, headers, body):
            try:
                self.send_response(status)
                for key, value in (headers or {}).items():
                    self.send_header(key, value)
                self.send_header("Content-Length", str(len(body)))
                self.end_headers()
                if self.command != "HEAD":
                    self.wfile.write(body)
            except (BrokenPipeError, ConnectionResetError, ConnectionAbortedError):
                pass

        def do_GET(self):
            path = urlsplit(self.path).path
            if path == "/__log":
                with lock:
                    payload = json.dumps(logs).encode("utf-8")
                self._send(200, {"Content-Type": "application/json"}, payload)
                return
            if path == "/__health":
                self._send(200, {"Content-Type": "text/plain"}, b"ok")
                return
            with lock:
                logs.append({
                    "method": self.command,
                    "path": path,
                    "headers": {key: value for key, value in self.headers.items()},
                })
            spec = routes.get(path)
            if spec is None:
                self._send(404, {"Content-Type": "text/plain"}, b"fixture: unconfigured path")
                return
            delay = float(spec.get("delay", 0))
            if delay > 0:
                time.sleep(delay)
            status = int(spec.get("status", 200))
            headers = dict(spec.get("headers", {}))
            if "file" in spec:
                data = Path(spec["file"]).read_bytes()
            elif "github_contents" in spec:
                raw_script = str(spec["github_contents"]).replace("{BASE}", base_url).encode("utf-8")
                payload = {
                    "encoding": "base64",
                    "content": base64.b64encode(raw_script).decode("ascii"),
                }
                data = json.dumps(payload).encode("utf-8")
                headers["Content-Type"] = "application/json; charset=utf-8"
            else:
                data = str(spec.get("body", "")).replace("{BASE}", base_url).encode("utf-8")
            if "Content-Type" not in headers and "content-type" not in {k.lower() for k in headers}:
                headers["Content-Type"] = "text/plain; charset=utf-8"
            self._send(status, headers, data)

    server = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    base_url = "http://127.0.0.1:%d" % server.server_port
    port_path = Path(args.port_file)
    pending_port = port_path.with_name(port_path.name + ".tmp")
    pending_port.write_text(str(server.server_port), encoding="ascii")
    pending_port.replace(port_path)
    try:
        server.serve_forever(poll_interval=0.1)
    finally:
        server.server_close()


if __name__ == "__main__":
    main()
