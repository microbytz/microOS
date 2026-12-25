#!/usr/bin/env python3
"""Serve signed Gemini packages for the local App Store."""
from argparse import ArgumentParser
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
import re

ROOT = Path(__file__).resolve().parent.parent
APPS = {
    "hello.gpk": ("Hello", "[Demos] A small native Gemini OS demo."),
    "keys.gpk": ("Keys", "[Demos] A native keyboard input demo."),
    "notes.gpk": ("Notes", "[Utilities] A lightweight native notes app."),
}


class Repository(BaseHTTPRequestHandler):
    directory = ROOT / "store_packages"

    def do_GET(self):
        if self.path == "/INDEX":
            body = "".join(f"{name} {file} {description}\n"
                           for file, (name, description) in APPS.items()
                           if (self.directory / file).is_file()).encode("ascii")
            content_type = "text/plain"
        elif self.path.startswith("/") and self.path[1:] in APPS:
            try:
                body = (self.directory / self.path[1:]).read_bytes()
            except FileNotFoundError:
                self.send_error(404)
                return
            content_type = "application/octet-stream"
        else:
            self.send_error(404)
            return
        self.send_response(200)
        self.send_header("Content-Type", content_type)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)


if __name__ == "__main__":
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("--port", type=int, default=8000)
    parser.add_argument("--directory", type=Path, default=Repository.directory)
    args = parser.parse_args()
    Repository.directory = args.directory
    with ThreadingHTTPServer(("127.0.0.1", args.port), Repository) as server:
        print(f"Gemini OS repository listening on 127.0.0.1:{args.port}", flush=True)
        server.serve_forever()
