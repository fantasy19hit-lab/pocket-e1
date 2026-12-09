#!/usr/bin/env python3
"""Zero-dependency browser simulator server for Pocket-E1.

Loads the exact same C UI/DSP/Storage engine compiled into `build/libe1_sim.{dylib,so}`
and serves an interactive 320x320 hardware pocket console in your browser.

Usage:
  make sim
  python3 web_sim/server.py
  # Open http://127.0.0.1:8099
"""

from __future__ import annotations

import argparse
import ctypes
import json
import platform
import struct
import sys
import threading
import time
import urllib.parse
import zlib
from http import HTTPStatus
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
WEB_DIR = Path(__file__).resolve().parent
BUILD_DIR = ROOT / "build"
ASSETS_DIR = ROOT / "assets"
SIM_DATA = ROOT / ".sim_data"

FB_W = 320
FB_H = 320


def find_sim_lib() -> Path:
    names = ["libe1_sim.dylib", "libe1_sim.so"] if platform.system() == "Darwin" else ["libe1_sim.so", "libe1_sim.dylib"]
    for name in names:
        p = BUILD_DIR / name
        if p.exists():
            return p
    raise FileNotFoundError(
        f"Simulator shared library not found in {BUILD_DIR}. Please build it first with: make sim"
    )


def encode_rgba_png(rgba: bytes, w: int = FB_W, h: int = FB_H) -> bytes:
    """Fast pure-stdlib PNG encoder for a 320x320 RGBA framebuffer."""
    stride = w * 4
    rows = bytearray()
    for y in range(h):
        rows.append(0)  # filter type 0 (None)
        start = y * stride
        rows.extend(rgba[start : start + stride])
    compressed = zlib.compress(bytes(rows), level=1)

    def chunk(tag: bytes, data: bytes) -> bytes:
        crc = zlib.crc32(tag + data) & 0xFFFFFFFF
        return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", crc)

    ihdr = struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0)
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", ihdr) + chunk(b"IDAT", compressed) + chunk(b"IEND", b"")


class SimEngine:
    def __init__(self, lib_path: Path, data_dir: Path) -> None:
        self.lock = threading.Lock()
        self.lib = ctypes.CDLL(str(lib_path))

        self.lib.sim_init.argtypes = [ctypes.c_char_p]
        self.lib.sim_event.argtypes = [ctypes.c_int, ctypes.c_int, ctypes.c_int]
        self.lib.sim_radar_pulse.argtypes = [ctypes.c_float, ctypes.c_float]
        self.lib.sim_set_ai_state.argtypes = [ctypes.c_int, ctypes.c_char_p]
        self.lib.sim_finish_capture.argtypes = [
            ctypes.POINTER(ctypes.c_int16), ctypes.c_int,
            ctypes.c_char_p, ctypes.c_float, ctypes.c_char_p, ctypes.c_float,
        ]
        self.lib.sim_finish_capture.restype = ctypes.c_int
        self.lib.sim_tick_and_render.argtypes = [ctypes.POINTER(ctypes.c_uint8)]
        self.lib.sim_take_sfx.restype = ctypes.c_char_p
        self.lib.sim_take_wav.restype = ctypes.c_char_p
        self.lib.sim_take_capture.restype = ctypes.c_int
        self.lib.sim_take_ai_cmd.restype = ctypes.c_int
        self.lib.sim_get_led_color.restype = ctypes.c_int
        self.lib.sim_get_led_pwm.restype = ctypes.c_int
        self.lib.sim_get_chat_mob.restype = ctypes.c_int
        self.lib.sim_get_chat_mob_name.restype = ctypes.c_char_p

        data_dir.mkdir(parents=True, exist_ok=True)
        (data_dir / "captures").mkdir(parents=True, exist_ok=True)
        self.data_dir = data_dir
        self.fb_buf = (ctypes.c_uint8 * (FB_W * FB_H * 4))()
        self.lib.sim_init(str(data_dir).encode("utf-8"))

    def render_frame(self) -> tuple[bytes, dict[str, str]]:
        with self.lock:
            self.lib.sim_tick_and_render(self.fb_buf)
            raw = bytes(self.fb_buf)
            sfx = (self.lib.sim_take_sfx() or b"").decode("utf-8", errors="ignore")
            wav = (self.lib.sim_take_wav() or b"").decode("utf-8", errors="ignore")
            cap = self.lib.sim_take_capture()
            ai_cmd = self.lib.sim_take_ai_cmd()
            led_c = self.lib.sim_get_led_color()
            led_p = self.lib.sim_get_led_pwm()
            mob_name = (self.lib.sim_get_chat_mob_name() or b"").decode("utf-8", errors="ignore")

        if ai_cmd == 2:
            # Offline browser demo: simulate quick thinking -> speaking -> ready transition
            threading.Thread(target=self._demo_ai_reply, daemon=True).start()

        png = encode_rgba_png(raw, FB_W, FB_H)
        wav_name = Path(wav).name if wav else ""
        headers = {
            "X-MC-SFX": sfx,
            "X-MC-WAV": wav_name,
            "X-MC-CAPTURE": str(cap),
            "X-MC-AI-CMD": str(ai_cmd),
            "X-MC-LED-COLOR": str(led_c),
            "X-MC-LED-PWM": str(led_p),
            "X-MC-CHAT-MOB": urllib.parse.quote(mob_name),
        }
        return png, headers

    def _demo_ai_reply(self) -> None:
        time.sleep(0.75)
        with self.lock:
            self.lib.sim_set_ai_state(3, "离线演示模式".encode("utf-8"))
        time.sleep(1.5)
        with self.lock:
            self.lib.sim_set_ai_state(1, "点我说话".encode("utf-8"))

    def post_event(self, ev_type: int, x: int, y: int) -> None:
        with self.lock:
            self.lib.sim_event(ev_type, x, y)

    def post_radar(self, angle: float, level: float) -> None:
        with self.lock:
            self.lib.sim_radar_pulse(ctypes.c_float(angle), ctypes.c_float(level))

    def finish_capture(self, pcm_bytes: bytes, tag0: str = "", prob0: float = 0.0,
                       tag1: str = "", prob1: float = 0.0) -> int:
        nsamples = len(pcm_bytes) // 2
        if nsamples <= 0:
            # Generate 0.5s gentle synthetic chime if browser mic sent empty buffer
            nsamples = 8000
            arr = (ctypes.c_int16 * nsamples)(*[int(6000 * ((i % 40) / 20.0 - 1.0)) for i in range(nsamples)])
        else:
            arr = (ctypes.c_int16 * nsamples).from_buffer_copy(pcm_bytes[: nsamples * 2])
        with self.lock:
            return int(self.lib.sim_finish_capture(
                arr, nsamples,
                tag0.encode("utf-8"), ctypes.c_float(prob0),
                tag1.encode("utf-8"), ctypes.c_float(prob1),
            ))


def make_handler(engine: SimEngine):
    class Handler(BaseHTTPRequestHandler):
        def log_message(self, fmt: str, *args) -> None:
            # Suppress noisy 15 FPS /frame logs; keep startup & errors readable
            if args and isinstance(args[0], str) and args[0].startswith("GET /frame"):
                return
            super().log_message(fmt, *args)

        def _send_bytes(self, body: bytes, content_type: str,
                        extra_headers: dict[str, str] | None = None,
                        status: int = HTTPStatus.OK) -> None:
            self.send_response(status)
            self.send_header("Content-Type", content_type)
            self.send_header("Content-Length", str(len(body)))
            self.send_header("Cache-Control", "no-store")
            if extra_headers:
                for k, v in extra_headers.items():
                    self.send_header(k, v)
            self.end_headers()
            self.wfile.write(body)

        def _serve_safe_file(self, base: Path, rel: str, content_type: str) -> None:
            rel_clean = urllib.parse.unquote(rel).lstrip("/")
            target = (base / rel_clean).resolve()
            try:
                target.relative_to(base.resolve())
            except ValueError:
                self.send_error(HTTPStatus.FORBIDDEN)
                return
            if not target.is_file():
                self.send_error(HTTPStatus.NOT_FOUND)
                return
            self._send_bytes(target.read_bytes(), content_type)

        def do_GET(self) -> None:
            parsed = urllib.parse.urlsplit(self.path)
            path = parsed.path

            if path in ("/", "/index.html"):
                html = (WEB_DIR / "index.html").read_bytes()
                self._send_bytes(html, "text/html; charset=utf-8")
                return

            if path == "/frame":
                png, hdrs = engine.render_frame()
                self._send_bytes(png, "image/png", extra_headers=hdrs)
                return

            if path.startswith("/sfx/"):
                rel = path[len("/sfx/"):]
                # Try assets/voice or assets/sfx seamlessly
                if rel.startswith("voice/"):
                    self._serve_safe_file(ASSETS_DIR, rel, "audio/wav")
                else:
                    self._serve_safe_file(ASSETS_DIR / "sfx", rel, "audio/wav")
                return

            if path.startswith("/capture/"):
                rel = path[len("/capture/"):]
                self._serve_safe_file(engine.data_dir / "captures", rel, "audio/wav")
                return

            self.send_error(HTTPStatus.NOT_FOUND)

        def do_POST(self) -> None:
            parsed = urllib.parse.urlsplit(self.path)
            path = parsed.path
            qs = urllib.parse.parse_qs(parsed.query)
            length = int(self.headers.get("Content-Length", "0") or "0")
            body = self.rfile.read(min(length, 4 * 1024 * 1024)) if length > 0 else b""

            if path == "/event":
                try:
                    data = json.loads(body.decode("utf-8") or "{}")
                    engine.post_event(int(data.get("type", 0)), int(data.get("x", 0)), int(data.get("y", 0)))
                    self._send_bytes(b'{"ok":true}', "application/json")
                except Exception as exc:
                    self._send_bytes(json.dumps({"error": str(exc)}).encode(), "application/json", status=400)
                return

            if path == "/radar":
                try:
                    data = json.loads(body.decode("utf-8") or "{}")
                    engine.post_radar(float(data.get("angle", 0.0)), float(data.get("level", 0.0)))
                    self._send_bytes(b'{"ok":true}', "application/json")
                except Exception as exc:
                    self._send_bytes(json.dumps({"error": str(exc)}).encode(), "application/json", status=400)
                return

            if path == "/capture":
                tag0 = qs.get("tag0", [""])[0]
                prob0 = float(qs.get("prob0", ["0"])[0] or "0")
                tag1 = qs.get("tag1", [""])[0]
                prob1 = float(qs.get("prob1", ["0"])[0] or "0")
                mob_idx = engine.finish_capture(body, tag0, prob0, tag1, prob1)
                self._send_bytes(json.dumps({"mob_index": mob_idx}).encode(), "application/json")
                return

            self.send_error(HTTPStatus.NOT_FOUND)

    return Handler


def main() -> None:
    ap = argparse.ArgumentParser(description="Pocket-E1 browser simulator (zero pip dependencies)")
    ap.add_argument("--host", default="127.0.0.1", help="Bind host (default: 127.0.0.1)")
    ap.add_argument("--port", type=int, default=8099, help="Bind port (default: 8099)")
    ap.add_argument("--data-dir", type=Path, default=SIM_DATA, help="Simulator save directory")
    args = ap.parse_args()

    try:
        lib_path = find_sim_lib()
    except FileNotFoundError as exc:
        print(f"[!] {exc}", file=sys.stderr)
        sys.exit(1)

    engine = SimEngine(lib_path, args.data_dir)
    server = ThreadingHTTPServer((args.host, args.port), make_handler(engine))
    print(f"[+] Pocket-E1 Browser Simulator running at http://{args.host}:{args.port}")
    print(f"    Loaded C engine : {lib_path}")
    print(f"    Save data dir   : {args.data_dir}")
    print("    Press Ctrl+C to stop.")
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        print("\n[*] Simulator stopped.")


if __name__ == "__main__":
    main()
