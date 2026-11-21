import json
import re
import tomllib
from datetime import datetime, timezone
from pathlib import Path

ROOT = Path(__file__).resolve().parent
DATA, OUT = ROOT / "data", ROOT / "out"


def load_cfg(name, path=None):
    """Devuelve la configuración del repositorio `name` (defaults + bloque propio)."""
    with open(path or ROOT / "repos.toml", "rb") as f:
        raw = tomllib.load(f)
    if name not in raw["repos"]:
        raise SystemExit(f"'{name}' no está en repos.toml. Opciones: {list(raw['repos'])}")
    cfg = {**raw.get("defaults", {}), **raw["repos"][name], "key": name}
    cfg["data"], cfg["out"] = DATA / name, OUT / name
    cfg["data"].mkdir(parents=True, exist_ok=True)
    cfg["out"].mkdir(parents=True, exist_ok=True)
    return cfg


def iso_to_ts(iso):
    """'2024-03-01T10:00:00Z' -> segundos Unix (UTC)."""
    return int(datetime.fromisoformat(iso.replace("Z", "+00:00")).timestamp())


def ts_to_month(ts):
    return datetime.fromtimestamp(ts, tz=timezone.utc).strftime("%Y-%m")


def read_json(path):
    with open(path, encoding="utf-8") as f:
        return json.load(f)


def write_json(path, obj):
    with open(path, "w", encoding="utf-8") as f:
        json.dump(obj, f, ensure_ascii=False, indent=2)


def clean(text):
    """Los logs de Gource usan '|' como separador: se eliminan '|' y saltos de línea."""
    return re.sub(r"[|\r\n]+", " ", str(text)).strip()
