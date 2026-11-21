"""Paso 6: ingesta en Gource y renderizado -> out/<repo>/video.mp4

Gource lee un solo log, por lo que se fusionan commits.log + issues.log ordenados por tiempo.
captions.log se pasa aparte (--caption-file). Sin modificar el código C++ de Gource.

Windows: usa Gource directamente (no requiere xvfb).
Linux:  si existe `xvfb-run` se usa para renderizar sin pantalla.
La ruta del ejecutable se puede forzar con la variable de entorno GOURCE_BIN.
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
    """Localiza Gource: GOURCE_BIN > instalación típica de Windows > PATH."""
    env = os.environ.get("GOURCE_BIN")
    if env:
        return env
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
        "--title", cfg["full_name"],
        *cfg.get("gource_args", [])
    ]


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
    if preview:                                              # ventana interactiva
        subprocess.run(cmd, check=True)
        return

    ffmpeg = shutil.which("ffmpeg")
    if not ffmpeg:
        raise SystemExit("No se encontró ffmpeg en el PATH. Instálalo para generar el vídeo.")

    video = cfg["out"] / "video.mp4"
    ff = [ffmpeg, "-y", "-loglevel", "error", "-r", str(fps), "-f", "image2pipe",
          "-vcodec", "ppm", "-i", "-", "-vcodec", "libx264", "-preset", "medium",
          "-pix_fmt", "yuv420p", "-crf", "18", str(video)]
    headless = []
    if os.name != "nt" and shutil.which("xvfb-run"):
        headless = ["xvfb-run", "-a", "-s", f"-screen 0 {cfg['resolution']}x24"]
    g = subprocess.Popen(headless + cmd + ["--output-framerate", str(fps), "-o", "-"],
                         stdout=subprocess.PIPE)
    f = subprocess.Popen(ff, stdin=g.stdout)
    g.stdout.close()
    f.wait()
    g.wait()
    if g.returncode or f.returncode:
        raise SystemExit("Gource o ffmpeg terminaron con error; revisa la salida anterior.")
    print(f"[render] {video}")
