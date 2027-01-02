"""Serve a private, local MT-07 telemetry playback cockpit."""

import argparse
import csv
from functools import lru_cache
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
import math
import os
from pathlib import Path
import subprocess
import sys
import tempfile
from urllib.parse import parse_qs, urlsplit
import webbrowser

if not getattr(sys, "frozen", False):
    sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

from host.runtime import configure_console, data_path, engine_available
from replay_dashboard.replay_dashboard_data import load_ride, sample_capture

WEB = data_path(__file__, "web")
SAMPLE_NAME = "Sample ride · Rhine loop"
MAX_BYTES = 64 * 1024 * 1024
ASSETS = {"/": ("index.html", "text/html"), "/dashboard.css": ("dashboard.css", "text/css"),
          "/route.js": ("route.js", "text/javascript"), "/traces.js": ("traces.js", "text/javascript"),
          "/dashboard.js": ("dashboard.js", "text/javascript")}
EXTENSIONS = {".mlog", ".csv", ".txt", ".log"}


@lru_cache(maxsize=1)
def sample_bytes():
    sample = data_path(__file__, "sample.mlog")
    return sample.read_bytes() if sample.is_file() else sample_capture()


def make_handler(compiler, initial):
    native_available = engine_available("replay_engine", compiler)

    class Dashboard(BaseHTTPRequestHandler):
        def local_host(self):
            port = self.server.server_port
            return self.headers.get("Host") in (f"127.0.0.1:{port}", f"localhost:{port}")

        def reply(self, body, content_type, status=200, **headers):
            self.send_response(status)
            self.send_header("Content-Type", content_type)
            self.send_header("Content-Length", str(len(body)))
            self.send_header("Cache-Control", "no-store")
            self.send_header("X-Content-Type-Options", "nosniff")
            self.send_header("Content-Security-Policy",
                             "default-src 'self'; style-src 'self' 'unsafe-inline'; img-src 'self' https://tile.openstreetmap.org; media-src blob:; object-src 'none'; frame-ancestors 'none'")
            for name, value in headers.items():
                self.send_header(name.replace("_", "-"), value)
            self.end_headers()
            self.wfile.write(body)

        def json(self, data, status=200):
            self.reply(json.dumps(data, ensure_ascii=False, allow_nan=False).encode("utf-8"),
                       "application/json; charset=utf-8", status)

        def display(self, path, name, cc=None, mount=(0, 0, 0), accel_range=8, *, startup=False):
            data = load_ride(path, name, cc, mount, accel_range)
            self.json(dict(data, native=native_available, startup=startup))

        def do_GET(self):
            if not self.local_host():
                self.send_error(403)
                return
            path = urlsplit(self.path).path
            try:
                if path in ASSETS:
                    file, mime = ASSETS[path]
                    self.reply((WEB / file).read_bytes(), mime + "; charset=utf-8")
                elif path == "/sample.mlog":
                    self.reply(sample_bytes(), "application/octet-stream",
                               Content_Disposition='attachment; filename="motolog-sample.mlog"')
                elif path == "/api/initial" and initial:
                    self.display(initial, initial.name, startup=True)
                elif path in ("/api/sample", "/api/initial"):
                    self.load(sample_bytes(), ".mlog", SAMPLE_NAME)
                else:
                    self.send_error(404)
            except (OSError, ValueError, KeyError, TypeError, csv.Error) as error:
                self.json({"error": str(error)}, 400)

        def load(self, body, suffix, name, cc=None, mount=(0, 0, 0), accel_range=8):
            with tempfile.TemporaryDirectory(prefix="trace-replay-") as directory:
                path = Path(directory) / ("capture" + suffix)
                path.write_bytes(body)
                self.display(path, name, cc, mount, accel_range)

        def do_POST(self):
            url = urlsplit(self.path)
            if url.path != "/api/load":
                self.send_error(404)
                return
            expected = "http://" + self.headers.get("Host", "")
            if not self.local_host() or self.headers.get("Origin", expected) != expected:
                self.json({"error": "Use the dashboard's localhost address"}, 403)
                return
            params = parse_qs(url.query)
            try:
                size = int(self.headers.get("Content-Length", ""))
                if not 0 <= size <= MAX_BYTES:
                    raise ValueError("Capture must be at most 64 MiB")
                sample = params.get("sample") == ["1"]
                startup = params.get("startup") == ["1"] and initial is not None
                name = SAMPLE_NAME if sample else params.get("name", ["ride.mlog"])[0][:200]
                suffix = ".mlog" if sample else Path(name).suffix.lower()
                if suffix not in EXTENSIONS:
                    raise ValueError("Choose a MotoLog, telemetry CSV or nRF Connect log")
                mount = tuple(map(float, params.get("mount", ["0,0,0"])[0].split(",")))
                if len(mount) != 3 or not all(math.isfinite(x) and abs(x) <= 360 for x in mount):
                    raise ValueError("Enter three mounting angles between −360° and +360°")
                accel_range = float(params.get("range", ["8"])[0])
                if accel_range not in (2, 4, 8, 16):
                    raise ValueError("Choose a supported accelerometer range")
                cc = compiler if params.get("ekf") == ["1"] else None
                if cc and not native_available:
                    raise ValueError("The native EKF executable or source compiler is unavailable")
                if startup:
                    self.display(initial, initial.name, cc, mount, accel_range, startup=True)
                else:
                    self.load(sample_bytes() if sample else self.rfile.read(size), suffix,
                              name, cc, mount, accel_range)
            except (OSError, ValueError, KeyError, TypeError, csv.Error, subprocess.SubprocessError) as error:
                stderr = getattr(error, "stderr", None)
                self.json({"error": (stderr.decode(errors="replace").strip() if stderr else str(error))[-3000:]}, 400)

    return Dashboard


def main():
    configure_console()
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log", nargs="?", type=Path, help="Optional capture to open at startup")
    parser.add_argument("--cc", default=os.environ.get("CC", "gcc"), help="Native GCC-compatible compiler")
    parser.add_argument("--port", type=int, default=0, help="Local port (default: choose an available port)")
    parser.add_argument("--no-browser", action="store_true")
    args = parser.parse_args()
    initial = args.log.resolve() if args.log else None
    if initial and (not initial.is_file() or initial.suffix.lower() not in EXTENSIONS):
        parser.error("log must be an existing .mlog, .csv, .txt or .log capture")
    with ThreadingHTTPServer(("127.0.0.1", args.port), make_handler(args.cc, initial)) as server:
        url = f"http://127.0.0.1:{server.server_port}/"
        print(f"TRACE Replay · {url}", flush=True)
        if not args.no_browser:
            webbrowser.open(url)
        try:
            server.serve_forever()
        except KeyboardInterrupt:
            pass


if __name__ == "__main__":
    main()
