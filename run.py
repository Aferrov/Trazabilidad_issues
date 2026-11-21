"""issue2gource — pipeline de trazabilidad issue–commit a visualización Gource.

Pasos:
    fetch    issues + eventos desde la API de GitHub  -> data/<repo>/issues.json
    gitlog   historial de commits (clon bare)          -> data/<repo>/commits.json
    link     enlaces explícitos, PR y heurísticos      -> out/<repo>/links.csv
    transform eventos virtuales de issues              -> out/<repo>/*.log
             (incluye combined_metodos.log y combined_metodos_paleta.log)
    eval     TRR + holdout                             -> out/<repo>/eval.json
    render   vídeo o vista previa                      -> out/<repo>/video.mp4

Ejemplos:
    python run.py all flask
    python run.py fetch mi_repo --refresh
    python run.py link mi_repo --set method='"tfidf"'
    python run.py render mi_repo --preview --log paleta
"""
import argparse
import ast
import os
from pathlib import Path


def _load_token() -> str | None:
    token_file = Path(__file__).parent / "token.txt"
    if token_file.exists():
        token = token_file.read_text(encoding="utf-8").strip()
        if token and not token.startswith("ghp_TuToken"):
            return token
    return os.environ.get("GITHUB_TOKEN")


from common import load_cfg, read_json
from evaluate import evaluate
from fetch_issues import fetch
from git_log import mine
from link import build_links, load_links, save_links
from render import render
from transformer import transform


def _snapshot(path, step, repo):
    """Lee una instantánea previa y explica qué paso falta si no existe."""
    if not path.exists():
        raise SystemExit(
            f"Falta {path}.\n"
            f"Ejecuta primero: python run.py {step} {repo}"
        )
    return read_json(path)


def main():
    ap = argparse.ArgumentParser(
        description=__doc__,
        formatter_class=argparse.RawTextHelpFormatter,
    )
    ap.add_argument("step", choices=["all", "fetch", "gitlog", "link", "transform", "eval", "render"])
    ap.add_argument("repo", help="clave del bloque [repos.<clave>] en repos.toml")
    ap.add_argument("--refresh", action="store_true", help="ignora la caché y vuelve a descargar")
    ap.add_argument("--tiers", default="explicit,pr,heuristic", help="niveles de enlace a usar")
    ap.add_argument("--preview", action="store_true", help="abre Gource en ventana en vez de generar vídeo")
    ap.add_argument("--log", choices=["combined", "metodos", "paleta"], default="combined",
                    help="log a visualizar: combined (normal), metodos (color por método) o paleta (GourceTrace)")
    ap.add_argument("--set", action="append", default=[], metavar="CLAVE=VALOR",
                    help="sobrescribe un parámetro de repos.toml (p. ej. --set tau=0.3 --set depth=3)")
    a = ap.parse_args()

    cfg = load_cfg(a.repo)
    for kv in a.set:
        k, v = kv.split("=", 1)
        try:
            cfg[k] = ast.literal_eval(v)
        except (ValueError, SyntaxError):
            cfg[k] = v
    d = cfg["data"]
    steps = ["fetch", "gitlog", "link", "transform", "eval", "render"] if a.step == "all" else [a.step]

    for s in steps:
        if s == "fetch":
            fetch(cfg, _load_token(), a.refresh)
        elif s == "gitlog":
            mine(cfg, a.refresh)
        elif s == "link":
            issues = _snapshot(d / "issues.json", "fetch", a.repo)["issues"]
            commits = _snapshot(d / "commits.json", "gitlog", a.repo)["commits"]
            links = build_links(cfg, issues, commits, tuple(a.tiers.split(",")))
            save_links(cfg["out"] / "links.csv", links)
            n = {t: sum(1 for l in links if l["tier"] == t) for t in ("explicit", "pr", "heuristic")}
            print(f"[link] {len(links)} enlaces {n} -> {cfg['out'] / 'links.csv'}")
        else:
            if s == "render":
                render(cfg, a.preview, log=a.log)
                continue
            issues = _snapshot(d / "issues.json", "fetch", a.repo)["issues"]
            commits = _snapshot(d / "commits.json", "gitlog", a.repo)["commits"]
            links_path = cfg["out"] / "links.csv"
            if not links_path.exists():
                raise SystemExit(
                    f"Falta {links_path}.\n"
                    f"Ejecuta primero: python run.py link {a.repo}"
                )
            links = load_links(links_path)
            (transform if s == "transform" else evaluate)(cfg, issues, commits, links)


if __name__ == "__main__":
    main()
