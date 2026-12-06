"""Paso 6: ingesta en Gource y renderizado -> out/<repo>/video.mp4

Gource lee un solo log, por lo que se fusionan commits.log + issues.log ordenados por tiempo.
captions.log se pasa aparte (--caption-file).

El log `paleta` necesita el Gource parcheado (GourceTrace) que dibuja la leyenda de
colores, el panel de issues y las formas BUG/FEATURE/ISSUE. Ese build se busca primero
en Gource/src/release/gource.exe; también se puede forzar con GOURCE_BIN.
Gource se ejecuta con cwd=out/<repo> para que encuentre issue_lifecycle.csv,
trace_metadata.csv, issue_titles.csv e issue_files.csv.

Windows: usa Gource directamente (no requiere xvfb).
Linux:  si existe `xvfb-run` se usa para renderizar sin pantalla.
"""
import os
import shutil
import subprocess
from pathlib import Path


def merge_logs(cfg):
    lines = []
    for name in ("commits.log", "issues.log"):
        path = cfg["out"] / name
        if not path.exists():
            raise SystemExit(
                f"Falta {path}.\n"
                f"Ejecuta primero: python run.py transform {cfg['key']}"
            )
        with open(path, encoding="utf-8") as f:
            lines += [l for l in f.read().splitlines() if l]
    caption_file = cfg["out"] / "captions.log"
    if not caption_file.exists():
        raise SystemExit(
            f"Falta {caption_file}.\n"
            f"Ejecuta primero: python run.py transform {cfg['key']}"
        )

    lines.sort(key=lambda l: int(l.split("|", 1)[0]))        # orden estable por marca de tiempo
    combined = cfg["out"] / "combined.log"
    combined.write_text("\n".join(lines) + "\n", encoding="utf-8")
    return combined


def gource_bin():
    """Localiza Gource: GOURCE_BIN > build parcheado del repo > instalación típica > PATH."""
    env = os.environ.get("GOURCE_BIN")
    if env:
        return env
    if os.name == "nt":
        local = Path(__file__).resolve().parent / "Gource" / "src" / "release" / "gource.exe"
        if local.exists():
            return str(local)
        default = Path(r"C:\Program Files\Gource\gource.exe")
        if default.exists():
            return str(default)
    found = shutil.which("gource")
    if found:
        return found
    raise SystemExit(
        "No se encontró Gource. Instálalo o define la variable GOURCE_BIN "
        "con la ruta al ejecutable."
    )


def ffmpeg_bin():
    """Localiza FFmpeg: FFMPEG_BIN > PATH > rutas típicas > binario de imageio-ffmpeg."""
    env = os.environ.get("FFMPEG_BIN")
    if env:
        return env
    found = shutil.which("ffmpeg")
    if found:
        return found
    local = os.environ.get("LOCALAPPDATA")
    candidates = []
    if local:
        candidates.append(Path(local) / "Programs" / "ffmpeg" / "bin" / "ffmpeg.exe")
    candidates.append(Path(r"C:\ffmpeg\bin\ffmpeg.exe"))
    for path in candidates:
        if path.exists():
            return str(path)
    try:                                  # fallback: FFmpeg incluido en el wheel de pip
        import imageio_ffmpeg
        return imageio_ffmpeg.get_ffmpeg_exe()
    except Exception:
        pass
    raise SystemExit(
        "No se encontró ffmpeg. Instálalo, define FFMPEG_BIN o ejecuta "
        "'pip install -r requirements.txt' (incluye imageio-ffmpeg)."
    )


def gource_cmd(cfg, log_path):
    return [
        gource_bin(),
        str(log_path),
        f"-{cfg['resolution']}",
        "--log-format", "custom",
        "--seconds-per-day", str(cfg["seconds_per_day"]),
        "--file-idle-time", "0",
        "--caption-file", str(cfg["out"] / "captions.log"),
        "--caption-duration", str(cfg["caption_duration"]),
        "--stop-at-end",
        "--title", cfg.get("title", cfg["full_name"]),
        *cfg.get("gource_args", [])
    ]


def _pipe_ppm(src, dst):
    """Copia el stream PPM descartando los avisos de texto que el Gource
    parcheado escribe en stdout antes del primer frame (corromperían el vídeo).

    El Gource parcheado imprime avisos como
    ``[GTR] ... cargadas`` en stdout y después el stream binario ``P6``.
    Se descarta todo lo anterior al marcador ``P6`` y se reenvía el resto.
    """
    prefix = b""
    while True:
        ch = src.read(1)
        if not ch:
            return
        prefix += ch
        if prefix.endswith(b"P6\n"):
            break
        if len(prefix) > 65536:
            raise SystemExit("Gource no emitió un stream PPM válido")
    dst.write(b"P6\n")           # solo la cabecera PPM, sin los avisos previos
    while True:
        chunk = src.read(65536)
        if not chunk:
            return
        dst.write(chunk)


def render(cfg, preview=False, fps=60, log="combined"):
    """log: combined | metodos | paleta."""
    if log == "combined":
        target = merge_logs(cfg)
    else:
        name = {"metodos": "combined_metodos.log",
                "paleta": "combined_metodos_paleta.log"}[log]
        target = cfg["out"] / name
        if not target.exists():
            raise SystemExit(
                f"Falta {target}.\n"
                f"Ejecuta primero: python run.py transform {cfg['key']}"
            )
        if not (cfg["out"] / "captions.log").exists():
            raise SystemExit(
                f"Falta {cfg['out'] / 'captions.log'}.\n"
                f"Ejecuta primero: python run.py transform {cfg['key']}"
            )
    cmd = gource_cmd(cfg, target)
    print(f"[render] Gource: {cmd[0]}")
    if preview:                                              # ventana interactiva
        print(f"[render] log:    {target}")
        subprocess.run(cmd, check=True, cwd=str(cfg["out"]))
        return

    ffmpeg = ffmpeg_bin()

    video = cfg["out"] / "video.mp4"
    ff = [ffmpeg, "-y", "-loglevel", "error", "-r", str(fps), "-f", "image2pipe",
          "-vcodec", "ppm", "-i", "-", "-vcodec", "libx264", "-preset", "medium",
          "-pix_fmt", "yuv420p", "-crf", "18", str(video)]
    headless = []
    if os.name != "nt" and shutil.which("xvfb-run"):
        headless = ["xvfb-run", "-a", "-s", f"-screen 0 {cfg['resolution']}x24"]
    g = subprocess.Popen(headless + cmd + ["--output-framerate", str(fps), "-o", "-"],
                         stdout=subprocess.PIPE, cwd=str(cfg["out"]))
    f = subprocess.Popen(ff, stdin=subprocess.PIPE)
    try:
        _pipe_ppm(g.stdout, f.stdin)
    except BrokenPipeError:
        pass
    finally:
        g.stdout.close()
        f.stdin.close()
    f.wait()
    g.wait()
    if g.returncode or f.returncode:
        raise SystemExit("Gource o ffmpeg terminaron con error; revisa la salida anterior.")
    print(f"[render] {video}")
