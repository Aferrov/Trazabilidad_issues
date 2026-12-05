#!/usr/bin/env python3
"""Gestor de sesiones independientes de GourceTrace (1 Xvfb + 1 Gource + 1 VNC por usuario)."""
import html
import os
import signal
import socket
import subprocess
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from urllib.parse import parse_qs, urlparse

REPOS_DIR = Path("/app/repos")
RESOLUTION = os.environ.get("RESOLUTION", "1280x720")
MAX_SESSIONS = int(os.environ.get("MAX_SESSIONS", "10"))
SESSION_TTL = int(os.environ.get("SESSION_TTL", "1800"))  # 30 min por defecto
BASE_DISPLAY = 100
BASE_VNC_PORT = 5900
BASE_WS_PORT = 6100

LOCK = threading.Lock()
SESSIONS: dict[int, dict] = {}


def available_repos() -> list[str]:
    if not REPOS_DIR.is_dir():
        return []
    allowed = {r.strip() for r in os.environ.get("REPOS", "").split(",") if r.strip()}
    return sorted(
        d.name for d in REPOS_DIR.iterdir()
        if d.is_dir()
        and (not allowed or d.name in allowed)
        and (d / "combined_metodos_paleta.log").is_file()
    )


def kill_session(slot: int) -> None:
    info = SESSIONS.pop(slot, None)
    if not info:
        return
    for p in reversed(info["procs"]):
        try:
            os.killpg(os.getpgid(p.pid), signal.SIGTERM)
        except Exception:
            try:
                p.terminate()
            except Exception:
                pass


def cleanup_loop() -> None:
    while True:
        time.sleep(15)
        now = time.time()
        with LOCK:
            expired = [
                s for s, info in SESSIONS.items()
                if (now - info["created_at"]) > SESSION_TTL
            ]
            for s in expired:
                kill_session(s)


def _wait_port(port: int, timeout: float = 5.0) -> None:
    deadline = time.time() + timeout
    while time.time() < deadline:
        try:
            with socket.create_connection(("127.0.0.1", port), timeout=0.2):
                return
        except OSError:
            time.sleep(0.1)


def start_session(repo: str) -> int:
    repo_dir = REPOS_DIR / repo
    if not (repo_dir / "combined_metodos_paleta.log").is_file():
        raise ValueError(f"Repositorio inválido: {repo}")

    w, h = RESOLUTION.split("x", 1)
    with LOCK:
        slot = next((i for i in range(MAX_SESSIONS) if i not in SESSIONS), None)
        if slot is None:
            # Recicla la sesión más antigua si se alcanzó el límite
            oldest = min(SESSIONS, key=lambda s: SESSIONS[s]["created_at"])
            kill_session(oldest)
            slot = oldest

        display_num = BASE_DISPLAY + slot
        display = f":{display_num}"
        vnc_port = BASE_VNC_PORT + slot
        ws_port = BASE_WS_PORT + slot
        env = {**os.environ, "DISPLAY": display, "LIBGL_ALWAYS_SOFTWARE": "1"}

        procs = []
        procs.append(subprocess.Popen(
            ["Xvfb", display, "-screen", "0", f"{w}x{h}x24", "-ac", "+extension", "GLX", "+render", "-noreset"],
            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, start_new_session=True,
        ))
        time.sleep(0.8)
        procs.append(subprocess.Popen(
            ["fluxbox"], env=env,
            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, start_new_session=True,
        ))
        procs.append(subprocess.Popen(
            ["x11vnc", "-display", display, "-forever", "-nopw", "-rfbport", str(vnc_port),
             "-listen", "127.0.0.1", "-quiet"],
            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, start_new_session=True,
        ))
        _wait_port(vnc_port)
        procs.append(subprocess.Popen(
            ["websockify", f"127.0.0.1:{ws_port}", f"127.0.0.1:{vnc_port}"],
            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, start_new_session=True,
        ))
        _wait_port(ws_port)
        title = f"Gource-Trace: {repo}"
        cmd = (
            f'while true; do gource combined_metodos_paleta.log --log-format custom -{RESOLUTION} '
            f'--title "{title}" --seconds-per-day 2 --file-idle-time 0 '
            f'--hide users,filenames --dir-name-depth 2 --disable-bloom '
            f'--disable-auto-rotate --camera-mode overview --stop-at-end || true; sleep 2; done'
        )
        procs.append(subprocess.Popen(
            ["bash", "-c", cmd], cwd=str(repo_dir), env=env,
            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, start_new_session=True,
        ))

        SESSIONS[slot] = {"ws_port": ws_port, "procs": procs, "created_at": time.time(), "repo": repo}
        return ws_port


class Handler(BaseHTTPRequestHandler):
    def log_message(self, fmt, *args):
        pass

    def do_GET(self):
        parsed = urlparse(self.path)
        if parsed.path == "/start":
            qs = parse_qs(parsed.query)
            repo = (qs.get("repo") or [""])[0]
            if repo not in available_repos():
                self.send_error(404, "Repositorio no encontrado")
                return
            ws_port = start_session(repo)
            target = f"/vnc.html?autoconnect=1&resize=scale&path=ws/{ws_port}"
            self.send_response(302)
            self.send_header("Location", target)
            self.end_headers()
            return

        repos = available_repos()
        buttons = "\n".join(
            f'<a class="btn" href="/start?repo={html.escape(r)}">Abrir {html.escape(r)}</a>'
            for r in repos
        ) or "<p>No hay repositorios disponibles en /app/repos.</p>"
        body = f"""<!doctype html>
<html lang="es"><head><meta charset="utf-8">
<title>GourceTrace Web</title>
<style>
  body {{ font-family: system-ui, sans-serif; background: #0f172a; color: #e2e8f0;
         display: grid; place-items: center; min-height: 100vh; margin: 0; }}
  .card {{ background: #1e293b; padding: 2rem; border-radius: 12px; max-width: 480px; width: 90%;
           box-shadow: 0 10px 30px rgba(0,0,0,.4); text-align: center; }}
  h1 {{ margin-top: 0; font-size: 1.4rem; }}
  p {{ color: #94a3b8; font-size: .95rem; }}
  .list {{ display: flex; flex-direction: column; gap: .75rem; margin-top: 1.25rem; }}
  .btn {{ display: block; padding: .8rem 1rem; border-radius: 8px; background: #3b82f6; color: #fff;
          text-decoration: none; font-weight: 600; }}
  .btn:hover {{ background: #2563eb; }}
</style></head>
<body><div class="card">
  <h1>GourceTrace</h1>
  <div class="list">{buttons}</div>
</div></body></html>"""
        data = body.encode("utf-8")
        self.send_response(200)
        self.send_header("Content-Type", "text/html; charset=utf-8")
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        self.wfile.write(data)


if __name__ == "__main__":
    threading.Thread(target=cleanup_loop, daemon=True).start()
    print(f"[GourceTrace] Gestor de sesiones iniciado (max={MAX_SESSIONS}, repos={available_repos()})")
    ThreadingHTTPServer(("127.0.0.1", 8000), Handler).serve_forever()
