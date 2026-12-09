# Security Policy

## Scope

Pocket-E1 runs locally on an embedded Linux device (Sogou E1) and optionally communicates with user-configured endpoints:
- Optional AI voice gateway (`ai_voice.conf`) over WSS/TLS with CA + hostname verification.
- Optional self-hosted snapshot sync server (`server/sync_server.py` + `sync.conf`) over HTTPS with Bearer token authentication.
- Local desktop browser simulator (`web_sim/server.py`), which binds to `127.0.0.1` by default and **must not be exposed directly to untrusted networks (`0.0.0.0`)**.

## Reporting a Vulnerability

If you discover a security vulnerability (for example: command injection in device shell calls, path traversal in `web_sim` or `sync_server.py`, TLS verification bypass, or credential handling flaws):

1. **Please do NOT open a public GitHub issue** with exploit details.
2. Use GitHub's **Private Vulnerability Reporting** ("Security" → "Report a vulnerability") on this repository.
3. Include reproduction steps, affected file(s), and potential impact. We aim to acknowledge reports promptly and release a fix before public disclosure.

## Hardening Reminders for Users

- Never commit real `.conf` or `.env` files (`.gitignore` excludes them by default).
- Set device-side secret files (`ai_voice.conf`, `sync.conf`) to `chmod 600`.
- If hosting `server/sync_server.py` on a public server, always keep it bound to `127.0.0.1` behind an HTTPS reverse proxy (Nginx / Caddy) and generate a random `E1_SYNC_TOKEN` of at least 32 characters.
- Do not bind `web_sim/server.py` to `0.0.0.0` on public or shared Wi-Fi networks.
