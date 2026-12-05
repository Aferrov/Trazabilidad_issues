#!/usr/bin/env python3
"""Resume out/<repo>/eval.json en una tabla comparativa.

Genera:
    out/eval_summary.json
    out/eval_summary.csv
    out/eval_summary.md

Uso:
    python tools/eval_summary.py
"""
import argparse
import csv
import json
from pathlib import Path

METHODS = ("tfidf", "lsa", "hybrid")
SETS = ("fuerte", "explicito", "referencias", "pr", "explicito+pr")


def _scores(result):
    return (result or {}).get("texto_en_ventana", {}) or {}


def collect(out):
    rows = []
    for path in sorted(out.glob("*/eval.json")):
        data = json.loads(path.read_text(encoding="utf-8"))
        repo = path.parent.name
        trr = data.get("TRR", {})
        comparison = data.get("comparison", {})
        reference = data.get("holdout_reference", "")
        holdout = data.get("holdout", {}) or {}
        per_method = {}
        for method in METHODS:
            scores = _scores(comparison.get(method))
            per_method[method] = {
                "n": (comparison.get(method) or {}).get("n_issues", 0),
                "Hit@3": scores.get("hit@3"),
                "MRR": scores.get("MRR"),
                "MAP": scores.get("MAP"),
                "nDCG@k": scores.get("nDCG@k"),
                "Recall@K": scores.get("recall@k"),
            }
        valid = [m for m in METHODS if per_method[m]["MRR"] is not None]
        best = max(valid, key=lambda m: per_method[m]["MRR"]) if valid else ""
        best_scores = per_method[best] if best else {}
        row = {
            "repo": repo,
            "closed_issues": trr.get("explicit", {}).get("closed_issues"),
            "TRR_explicit": trr.get("explicit", {}).get("TRR"),
            "TRR_explicit_pr": trr.get("explicit+pr", {}).get("TRR"),
            "TRR_all": trr.get("explicit+pr+heuristic", {}).get("TRR"),
            "holdout_reference": reference,
            "holdout_n": holdout.get("n_issues", 0),
            "holdout_truth_links": holdout.get("n_truth_links", 0),
            "best_method": best,
            "best_Hit@3": best_scores.get("Hit@3"),
            "best_MRR": best_scores.get("MRR"),
            "best_MAP": best_scores.get("MAP"),
            "best_nDCG@k": best_scores.get("nDCG@k"),
            "best_Recall@K": best_scores.get("Recall@K"),
            "sets": {
                name: {
                    "n_issues": (data.get("holdout_sets", {}).get(name, {}).get("tfidf", {}) or {}).get("n_issues", 0),
                    "tfidf_MRR": _scores(data.get("holdout_sets", {}).get(name, {}).get("tfidf")).get("MRR"),
                    "lsa_MRR": _scores(data.get("holdout_sets", {}).get(name, {}).get("lsa")).get("MRR"),
                    "hybrid_MRR": _scores(data.get("holdout_sets", {}).get(name, {}).get("hybrid")).get("MRR"),
                }
                for name in SETS
            },
            "methods": per_method,
        }
        rows.append(row)
    return rows


def write_csv(rows, path):
    fields = ["repo", "closed_issues", "TRR_explicit", "TRR_explicit_pr", "TRR_all",
              "holdout_reference", "holdout_n", "holdout_truth_links", "best_method",
              "best_Hit@3", "best_MRR", "best_MAP", "best_nDCG@k", "best_Recall@K"]
    fields += [f"{m}_{key}" for m in METHODS for key in ("Hit@3", "MRR", "MAP", "Recall@K")]
    with path.open("w", newline="", encoding="utf-8-sig") as f:
        writer = csv.DictWriter(f, fieldnames=fields)
        writer.writeheader()
        for row in rows:
            flat = {key: row[key] for key in fields if key in row}
            for method in METHODS:
                for key in ("Hit@3", "MRR", "MAP", "Recall@K"):
                    flat[f"{method}_{key}"] = row["methods"][method][key]
            writer.writerow(flat)


def _fmt(value, digits=3):
    if value is None:
        return "—"
    if isinstance(value, float):
        return f"{value:.{digits}f}"
    return str(value)


def write_md(rows, path):
    lines = [
        "# Resumen de evaluación",
        "",
        "`Mejor` = método con mayor MRR en el conjunto principal. `Verdad` = enlaces de referencia del holdout.",
        "",
        "| Repo | Cerrados | TRR expl. | TRR +PR | TRR +heur. | Holdout | n | Verdad | Mejor | MRR | MAP | Hit@3 | R@K |",
        "|---|---:|---:|---:|---:|---|---:|---:|---|---:|---:|---:|---:|",
    ]
    for row in rows:
        lines.append(
            f"| {row['repo']} | {row['closed_issues']} | {_fmt(row['TRR_explicit'], 2)}% | "
            f"{_fmt(row['TRR_explicit_pr'], 2)}% | {_fmt(row['TRR_all'], 2)}% | "
            f"{row['holdout_reference']} | {row['holdout_n']} | {row['holdout_truth_links']} | "
            f"{row['best_method']} | {_fmt(row['best_MRR'])} | {_fmt(row['best_MAP'])} | "
            f"{_fmt(row['best_Hit@3'])} | {_fmt(row['best_Recall@K'])} |"
        )
    lines += [
        "",
        "## Cobertura del holdout por conjunto (n issues)",
        "",
        "| Repo | fuerte | explicito | referencias | pr | explicito+pr |",
        "|---|---:|---:|---:|---:|---:|",
    ]
    for row in rows:
        cells = " | ".join(str(row["sets"][name]["n_issues"]) for name in SETS)
        lines.append(f"| {row['repo']} | {cells} |")
    lines += [
        "",
        "## Comparación de métodos sobre el conjunto principal",
        "",
        "| Repo | Conjunto | tfidf MRR | lsa MRR | hybrid MRR | tfidf R@K | lsa R@K | hybrid R@K |",
        "|---|---|---:|---:|---:|---:|---:|---:|",
    ]
    for row in rows:
        methods = row["methods"]
        lines.append(
            f"| {row['repo']} | {row['holdout_reference']} | "
            f"{_fmt(methods['tfidf']['MRR'])} | {_fmt(methods['lsa']['MRR'])} | "
            f"{_fmt(methods['hybrid']['MRR'])} | {_fmt(methods['tfidf']['Recall@K'])} | "
            f"{_fmt(methods['lsa']['Recall@K'])} | {_fmt(methods['hybrid']['Recall@K'])} |"
        )
    path.write_text("\n".join(lines) + "\n", encoding="utf-8")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out", type=Path, default=Path("out"),
                        help="carpeta con los subdirectorios de cada repo (default: out)")
    args = parser.parse_args()
    rows = collect(args.out)
    if not rows:
        raise SystemExit(f"No se encontraron eval.json en {args.out}")
    (args.out / "eval_summary.json").write_text(
        json.dumps(rows, ensure_ascii=False, indent=2), encoding="utf-8")
    write_csv(rows, args.out / "eval_summary.csv")
    write_md(rows, args.out / "eval_summary.md")
    print(f"[summary] {len(rows)} repositorios -> {args.out / 'eval_summary.md'}")


if __name__ == "__main__":
    main()
