#!/usr/bin/env python3
"""Web explorer for CodeyDB: runs the engine as a child process and serves one page.

It listens on 127.0.0.1 only and has no password, so do not expose it.
"""
import argparse
import json
import os
import pathlib
import subprocess
import threading
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

HERE = pathlib.Path(__file__).resolve().parent


class Engine:
    def __init__(self, args):
        self.args = args
        self.lock = threading.Lock()
        self.process = None
        self.start()

    def start(self):
        self.process = subprocess.Popen(
            [self.args.binary, "--data", self.args.data, "--pool", str(self.args.pool),
             "--max-keys", str(self.args.max_keys), "--json"],
            stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True, encoding="utf-8",
            errors="replace")

    def stop(self):
        self.process.kill()  # SIGKILL: no shutdown code runs, like a real crash
        self.process.wait()

    def send(self, command):
        with self.lock:
            line = " ".join(command.splitlines())
            try:
                self.process.stdin.write(line + "\n")
                self.process.stdin.flush()
                reply = self.process.stdout.readline()
            except BrokenPipeError:
                reply = ""
            if not reply:
                return {"ok": False, "error": "The engine stopped. Press 'Crash and recover' or 'Reset'."}
            return json.loads(reply)

    def crash(self):
        with self.lock:
            self.stop()
            self.start()

    def reset(self):
        with self.lock:
            self.stop()
            for name in ("codey.db", "codey.wal", "codey.wal.tmp"):
                pathlib.Path(self.args.data, name).unlink(missing_ok=True)
            self.start()


def make_handler(engine, port):
    allowed_hosts = {f"127.0.0.1:{port}", f"localhost:{port}"}

    class Handler(BaseHTTPRequestHandler):
        def reply(self, status, body, kind="application/json"):
            data = body if isinstance(body, bytes) else json.dumps(body).encode()
            self.send_response(status)
            self.send_header("Content-Type", kind)
            self.send_header("Content-Length", str(len(data)))
            self.end_headers()
            self.wfile.write(data)

        def trusted(self):
            # Stops other websites from reaching the database through the browser
            return self.headers.get("Host") in allowed_hosts

        def do_GET(self):
            if self.trusted() and self.path == "/":
                self.reply(200, (HERE / "index.html").read_bytes(), "text/html; charset=utf-8")
            else:
                self.reply(404, {"ok": False})

        def do_POST(self):
            if not self.trusted() or self.headers.get("Content-Type") != "application/json":
                return self.reply(403, {"ok": False})
            length = int(self.headers.get("Content-Length", 0))
            if length > 100_000:
                return self.reply(413, {"ok": False})
            body = json.loads(self.rfile.read(length) or b"{}")
            if self.path == "/api/run":
                self.reply(200, engine.send(str(body.get("command", ""))))
            elif self.path == "/api/crash":
                engine.crash()
                self.reply(200, {"ok": True})
            elif self.path == "/api/reset":
                engine.reset()
                self.reply(200, {"ok": True})
            else:
                self.reply(404, {"ok": False})

        def log_message(self, *args):
            pass

    return Handler


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--binary", default=str(HERE.parent / "build" / "codeydb"))
    parser.add_argument("--data", default=str(HERE.parent / "explorer-data"))
    parser.add_argument("--port", type=int, default=8321)
    parser.add_argument("--pool", type=int, default=8, help="buffer pool pages")
    parser.add_argument("--max-keys", type=int, default=4, help="keys per B+Tree node")
    args = parser.parse_args()
    if not os.path.exists(args.binary):
        parser.error(f"{args.binary} not found. Build CodeyDB first.")

    engine = Engine(args)
    server = ThreadingHTTPServer(("127.0.0.1", args.port), make_handler(engine, args.port))
    print(f"CodeyDB explorer: http://127.0.0.1:{args.port}")
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        engine.stop()


if __name__ == "__main__":
    main()
