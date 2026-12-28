#!/usr/bin/env python3
"""Local HTTP server for Avocado OS Chrome Web Flasher.

Serves web-flasher/index.html on http://127.0.0.1:8765 (secure context for WebSerial + crypto.subtle)
and auto-exposes any built firmware binaries from build-fw/out/ via /api/builds and /builds/<file>.
"""
import argparse
import hashlib
import http.server
import json
import mimetypes
import socketserver
import urllib.parse
import webbrowser
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
OUT_DIR = ROOT / "build-fw" / "out"


def collect_builds() -> dict:
    manifest_path = OUT_DIR / "manifest.json"
    if manifest_path.is_file():
        try:
            return json.loads(manifest_path.read_text(encoding="utf-8"))
        except Exception:
            pass
    files = []
    if OUT_DIR.is_dir():
        for p in sorted(OUT_DIR.glob("*.bin")):
            data = p.read_bytes()
            files.append({
                "file": p.name,
                "size": len(data),
                "sha256": hashlib.sha256(data).hexdigest(),
            })
    ver = (ROOT / "VERSION").read_text(encoding="utf-8").strip() if (ROOT / "VERSION").exists() else "0.7.0"
    return {"os": "Avocado OS", "version": ver, "files": files}


class FlasherHandler(http.server.BaseHTTPRequestHandler):
    def log_message(self, fmt: str, *args) -> None:
        print(f"[avocado-flasher] {self.address_string()} - {fmt % args}")

    def _send_bytes(self, code: int, ctype: str, payload: bytes) -> None:
        self.send_response(code)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(payload)))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(payload)

    def do_GET(self) -> None:
        parsed = urllib.parse.urlsplit(self.path)
        path = parsed.path

        if path in ("/", "/index.html"):
            idx = HERE / "index.html"
            if not idx.is_file():
                self._send_bytes(500, "text/plain", b"index.html missing; run python3 web-flasher/build.py")
                return
            self._send_bytes(200, "text/html; charset=utf-8", idx.read_bytes())
            return

        if path == "/api/builds":
            body = json.dumps(collect_builds()).encode("utf-8")
            self._send_bytes(200, "application/json; charset=utf-8", body)
            return

        if path.startswith("/builds/"):
            fname = Path(urllib.parse.unquote(path[len("/builds/"):])).name
            target = (OUT_DIR / fname).resolve()
            if not target.is_file() or target.parent != OUT_DIR.resolve():
                self._send_bytes(404, "text/plain", b"Build file not found")
                return
            ctype = mimetypes.guess_type(target.name)[0] or "application/octet-stream"
            self._send_bytes(200, ctype, target.read_bytes())
            return

        self._send_bytes(404, "text/plain", b"Not found")


def main() -> None:
    ap = argparse.ArgumentParser(description="Avocado OS local Chrome Web Flasher server")
    ap.add_argument("--port", type=int, default=8765)
    ap.add_argument("--no-open", action="store_true")
    args = ap.parse_args()

    url = f"http://127.0.0.1:{args.port}/"
    socketserver.TCPServer.allow_reuse_address = True
    with socketserver.TCPServer(("127.0.0.1", args.port), FlasherHandler) as httpd:
        print(f"Avocado OS Web Flasher live at: {url}")
        print(f"Auto-watching firmware builds in: {OUT_DIR}")
        print("Open in Chrome/Edge (Press Ctrl+C to stop).")
        if not args.no_open:
            try:
                webbrowser.open(url)
            except Exception:
                pass
        try:
            httpd.serve_forever()
        except KeyboardInterrupt:
            print("\nStopped.")


if __name__ == "__main__":
    main()
