"""Lightweight private cloud snapshot backup service for Sogou E1.

Listens on 127.0.0.1:8769 behind Nginx/Caddy TLS reverse proxy (/e1/).
Authenticates via E1_SYNC_TOKEN and writes strictly inside E1_SYNC_DATA_DIR (/var/lib/pocket-e1/sync).
"""
import asyncio
import datetime as dt
import hmac
import json
import logging
import math
import os
from pathlib import Path
import re
import secrets
import time

from aiohttp import web

APP_TOKEN = web.AppKey("token", str)
APP_DATA_DIR = web.AppKey("data_dir", Path)
APP_MAX_BODY_BYTES = web.AppKey("max_body_bytes", int)
APP_MAX_HISTORY = web.AppKey("max_history", int)
APP_CLOCK = web.AppKey("clock", object)
APP_DEVICE_LOCKS = web.AppKey("device_locks", dict)

DEFAULT_HOST = "127.0.0.1"
DEFAULT_PORT = 8769
DEFAULT_DATA_DIR = "/var/lib/pocket-e1/sync"
MAX_BODY_BYTES = 256 * 1024
MAX_HISTORY = 20
MAX_FILES = 32
MIN_TOKEN_LEN = 16

TZ_CN = dt.timezone(dt.timedelta(hours=8))
DEVICE_RE = re.compile(r"^[a-zA-Z0-9_-]{4,48}$")
FILENAME_RE = re.compile(r"^[a-zA-Z0-9][a-zA-Z0-9._-]{0,63}$")

LOG = logging.getLogger("e1_sync")


class PayloadTooLargeError(Exception):
    pass


class ValidationError(Exception):
    pass


def _json_error(status: int, code: str) -> web.Response:
    return web.json_response({"ok": False, "error": code}, status=status)


def _is_authorized(request: web.Request, expected_token: str) -> bool:
    auth = request.headers.get("Authorization", "")
    if not auth.startswith("Bearer "):
        return False
    provided = auth[7:]
    if not provided:
        return False
    return hmac.compare_digest(provided, expected_token)


def _validate_device(request: web.Request) -> str:
    device = request.query.get("device", "")
    if not DEVICE_RE.fullmatch(device):
        raise ValidationError("invalid_device")
    return device


def _device_dir(data_dir: Path, device: str) -> Path:
    base = data_dir.resolve()
    target = (base / device).resolve()
    if target.parent != base:
        raise ValidationError("invalid_device")
    return target


async def _read_bounded_body(request: web.Request, max_bytes: int) -> bytes:
    content_length = request.content_length
    if content_length is not None and content_length > max_bytes:
        raise PayloadTooLargeError("payload_too_large")
    buf = bytearray()
    async for chunk in request.content.iter_chunked(16384):
        buf.extend(chunk)
        if len(buf) > max_bytes:
            raise PayloadTooLargeError("payload_too_large")
    return bytes(buf)


def _reject_non_finite(_token: str) -> None:
    raise ValidationError("invalid_json")


def _validate_snapshot(raw_body: bytes, device: str, now_ts: int) -> dict:
    if not raw_body:
        raise ValidationError("empty_body")
    try:
        text = raw_body.decode("utf-8")
    except UnicodeDecodeError as exc:
        raise ValidationError("invalid_utf8") from exc
    try:
        data = json.loads(text, parse_constant=_reject_non_finite)
    except (json.JSONDecodeError, ValueError) as exc:
        raise ValidationError("invalid_json") from exc
    if not isinstance(data, dict):
        raise ValidationError("invalid_json_root")

    version = data.get("version")
    if isinstance(version, bool) or not isinstance(version, int) or not (1 <= version <= 100):
        raise ValidationError("invalid_version")

    updated_at = data.get("updated_at")
    if isinstance(updated_at, bool) or not isinstance(updated_at, (int, float)):
        raise ValidationError("invalid_updated_at")
    if not math.isfinite(updated_at) or updated_at < 0:
        raise ValidationError("invalid_updated_at")

    files = data.get("files")
    if not isinstance(files, dict) or len(files) > MAX_FILES:
        raise ValidationError("invalid_files")

    clean_files = {}
    for fname, content in files.items():
        if (
            not isinstance(fname, str)
            or not FILENAME_RE.fullmatch(fname)
            or ".." in fname
            or not isinstance(content, str)
        ):
            raise ValidationError("invalid_file_entry")
        clean_files[fname] = content

    return {
        "version": version,
        "device": device,
        "updated_at": int(updated_at),
        "saved_at": now_ts,
        "files": clean_files,
    }


def _ensure_dir_0700(path: Path) -> None:
    path.mkdir(parents=True, exist_ok=True)
    os.chmod(path, 0o700)


def _atomic_write_0600(target: Path, payload: bytes) -> None:
    tmp_name = f".{target.name}.{os.getpid()}.{secrets.token_hex(6)}.tmp"
    tmp_path = target.parent / tmp_name
    fd = os.open(tmp_path, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600)
    try:
        with os.fdopen(fd, "wb") as fh:
            fh.write(payload)
            fh.flush()
            os.fsync(fh.fileno())
        os.chmod(tmp_path, 0o600)
        os.replace(tmp_path, target)
    except BaseException:
        try:
            tmp_path.unlink(missing_ok=True)
        except OSError:
            pass
        raise


def _next_history_path(history_dir: Path, saved_at: int) -> Path:
    stamp = dt.datetime.fromtimestamp(saved_at, tz=TZ_CN).strftime("%Y%m%d-%H%M%S")
    cand = history_dir / f"{stamp}.json"
    if not cand.exists():
        return cand
    for idx in range(1, 100):
        cand = history_dir / f"{stamp}-{idx:02d}.json"
        if not cand.exists():
            return cand
    return history_dir / f"{stamp}-{secrets.token_hex(3)}.json"


def _prune_history(history_dir: Path, max_history: int) -> None:
    if max_history <= 0:
        return
    entries = sorted(
        p
        for p in history_dir.iterdir()
        if p.is_file() and p.suffix == ".json" and not p.name.startswith(".")
    )
    excess = len(entries) - max_history
    if excess > 0:
        for old in entries[:excess]:
            try:
                old.unlink(missing_ok=True)
            except OSError:
                pass


def _save_snapshot_sync(
    data_dir: Path,
    device: str,
    encoded: bytes,
    saved_at: int,
    max_history: int,
) -> Path:
    _ensure_dir_0700(data_dir)
    dev_dir = _device_dir(data_dir, device)
    _ensure_dir_0700(dev_dir)
    history_dir = dev_dir / "history"
    _ensure_dir_0700(history_dir)

    hist_path = _next_history_path(history_dir, saved_at)
    _atomic_write_0600(hist_path, encoded)
    _prune_history(history_dir, max_history)

    latest_path = dev_dir / "latest.json"
    _atomic_write_0600(latest_path, encoded)
    return latest_path


async def handle_healthz(_request: web.Request) -> web.Response:
    return web.json_response({"ok": True, "service": "e1-sync"})


async def handle_put_snapshot(request: web.Request) -> web.Response:
    app = request.app
    if not _is_authorized(request, app[APP_TOKEN]):
        return _json_error(401, "unauthorized")

    try:
        device = _validate_device(request)
    except ValidationError as exc:
        return _json_error(400, str(exc))

    try:
        raw_body = await _read_bounded_body(request, app[APP_MAX_BODY_BYTES])
    except PayloadTooLargeError:
        return _json_error(413, "payload_too_large")

    saved_at = int(app[APP_CLOCK]())
    try:
        snapshot = _validate_snapshot(raw_body, device, saved_at)
    except ValidationError as exc:
        return _json_error(400, str(exc))

    encoded = json.dumps(snapshot, ensure_ascii=False, separators=(",", ":")).encode("utf-8")
    if len(encoded) > app[APP_MAX_BODY_BYTES]:
        return _json_error(413, "payload_too_large")

    locks = app[APP_DEVICE_LOCKS]
    lock = locks.setdefault(device, asyncio.Lock())
    async with lock:
        _save_snapshot_sync(
            app[APP_DATA_DIR],
            device,
            encoded,
            saved_at,
            app[APP_MAX_HISTORY],
        )

    LOG.info(
        "snapshot saved device=%s files=%d bytes=%d",
        device,
        len(snapshot["files"]),
        len(encoded),
    )
    return web.json_response(
        {
            "ok": True,
            "saved_at": saved_at,
            "bytes": len(encoded),
            "files": len(snapshot["files"]),
        }
    )


async def handle_get_snapshot(request: web.Request) -> web.Response:
    app = request.app
    if not _is_authorized(request, app[APP_TOKEN]):
        return _json_error(401, "unauthorized")

    try:
        device = _validate_device(request)
    except ValidationError as exc:
        return _json_error(400, str(exc))

    dev_dir = _device_dir(app[APP_DATA_DIR], device)
    latest_path = dev_dir / "latest.json"
    if not latest_path.is_file():
        return _json_error(404, "not_found")

    try:
        raw = latest_path.read_bytes()
    except OSError:
        return _json_error(500, "read_failed")

    return web.Response(
        body=raw,
        status=200,
        content_type="application/json",
        charset="utf-8",
    )


def make_app(
    token: str,
    data_dir: str | Path = DEFAULT_DATA_DIR,
    *,
    max_body_bytes: int = MAX_BODY_BYTES,
    max_history: int = MAX_HISTORY,
    clock=time.time,
) -> web.Application:
    if not token or len(token) < MIN_TOKEN_LEN:
        raise ValueError("E1_SYNC_TOKEN must be at least 16 characters")
    # Disable aiohttp's default HTML 413 page so _read_bounded_body returns JSON 413.
    app = web.Application(client_max_size=0)
    app[APP_TOKEN] = token
    app[APP_DATA_DIR] = Path(data_dir)
    app[APP_MAX_BODY_BYTES] = max_body_bytes
    app[APP_MAX_HISTORY] = max_history
    app[APP_CLOCK] = clock
    app[APP_DEVICE_LOCKS] = {}
    app.router.add_get("/e1/healthz", handle_healthz)
    app.router.add_put("/e1/snapshot", handle_put_snapshot)
    app.router.add_get("/e1/snapshot", handle_get_snapshot)
    return app


def main() -> None:
    logging.basicConfig(
        level=logging.INFO,
        format="%(asctime)s %(levelname)s %(name)s: %(message)s",
    )
    token = os.environ.get("E1_SYNC_TOKEN", "").strip()
    if len(token) < MIN_TOKEN_LEN:
        raise RuntimeError("Missing or too-short E1_SYNC_TOKEN environment variable")

    host = os.environ.get("E1_SYNC_HOST", DEFAULT_HOST).strip() or DEFAULT_HOST
    port = int(os.environ.get("E1_SYNC_PORT", str(DEFAULT_PORT)))
    data_dir = os.environ.get("E1_SYNC_DATA_DIR", DEFAULT_DATA_DIR).strip() or DEFAULT_DATA_DIR
    max_history = int(os.environ.get("E1_SYNC_MAX_HISTORY", str(MAX_HISTORY)))

    app = make_app(token=token, data_dir=data_dir, max_history=max_history)
    LOG.info("starting e1-sync on %s:%d data_dir=%s", host, port, data_dir)
    web.run_app(app, host=host, port=port, access_log=None)


if __name__ == "__main__":
    main()
