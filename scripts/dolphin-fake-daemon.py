#!/usr/bin/env python3
"""A stand-in for the Proton Drive daemon's file manager routes, serving made-up states (#593).

  dolphin-fake-daemon.py [--i-am-in-a-container] DRIVE_DIR

Listens on $XDG_RUNTIME_DIR/protondrive/control.sock (the folder is made 0700) and answers what the Dolphin overlay
plugin asks: GET /fm/root (plain mode), GET /fm/states?path=, and GET /fm/events (chunked NDJSON: a hello, then a
ping every 30 s). It replaces any socket already at that path, which on a real machine is the real daemon's, so it
refuses to run outside a container (no /.dockerenv) unless given --i-am-in-a-container. Every item has one state, so one screenshot shows every emblem. Nothing here is real data.
"""
import json
import os
import socketserver
import sys
import threading
import time
from http.server import BaseHTTPRequestHandler
from urllib.parse import parse_qs, urlparse

ARGS = [a for a in sys.argv[1:] if a != "--i-am-in-a-container"]
IN_CONTAINER = os.path.exists("/.dockerenv") or "--i-am-in-a-container" in sys.argv[1:]
DRIVE = os.path.abspath(ARGS[0]) if ARGS else ""

# name -> state; a folder named here is listed at the top of the drive. None: no emblem
ITEMS = {
    "Holiday photos": {"availability": "partial", "transfer": None},
    "Taxes 2025.pdf": {"availability": "pinned", "transfer": None},
    "Meeting notes.txt": {"availability": "downloaded", "transfer": None},
    "Family video.mp4": {"availability": "online-only", "transfer": None},
    "Budget.xlsx": {"availability": "downloaded", "transfer": "syncing"},
    "Recipe draft.txt": {"availability": "downloaded", "transfer": "conflict"},
    "Plain local note.txt": None,
}


class Handler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, fmt, *args):
        sys.stderr.write("fake-daemon: " + fmt % args + "\n")

    def _json(self, status, obj):
        body = json.dumps(obj).encode()
        self.send_response(status)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        url = urlparse(self.path)
        if url.path == "/fm/root":
            return self._json(200, {"syncDir": DRIVE, "mode": "plain", "mounted": False})
        if url.path == "/fm/states":
            path = os.path.abspath(parse_qs(url.query).get("path", [""])[0])
            if path != DRIVE:
                return self._json(404, {"error": "Not a folder in Proton Drive: " + path, "code": "ENOENT"})
            return self._json(200, {"path": path, "self": None, "children": ITEMS})
        if url.path == "/fm/events":
            return self._events()
        return self._json(404, {"error": "Not found"})

    def _chunk(self, obj):
        data = (json.dumps(obj) + "\n").encode()
        self.wfile.write(b"%x\r\n" % len(data) + data + b"\r\n")
        self.wfile.flush()

    def _events(self):
        self.send_response(200)
        self.send_header("Content-Type", "application/x-ndjson")
        self.send_header("Transfer-Encoding", "chunked")
        self.end_headers()
        try:
            self._chunk({"type": "hello", "syncDir": DRIVE, "mode": "plain"})
            while True:
                time.sleep(30)
                self._chunk({"type": "ping"})
        except OSError:
            pass


class Server(socketserver.ThreadingMixIn, socketserver.UnixStreamServer):
    daemon_threads = True

    def get_request(self):
        request, _ = super().get_request()
        return request, ("local", 0)


def main():
    if not ARGS or not IN_CONTAINER:
        sys.exit("usage: dolphin-fake-daemon.py [--i-am-in-a-container] DRIVE_DIR (container only: it would replace the real daemon's socket)")
    runtime = os.environ["XDG_RUNTIME_DIR"]
    folder = os.path.join(runtime, "protondrive")
    os.makedirs(folder, mode=0o700, exist_ok=True)
    os.chmod(folder, 0o700)
    sock = os.path.join(folder, "control.sock")
    if os.path.exists(sock):
        os.unlink(sock)
    server = Server(sock, Handler)
    os.chmod(sock, 0o600)
    print("fake daemon listening on", sock, flush=True)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    while True:
        time.sleep(3600)


if __name__ == "__main__":
    main()
