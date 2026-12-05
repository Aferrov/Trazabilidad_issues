"""Paso 5: evaluación formal de la recuperación de trazabilidad (I-RT) -> out/<repo>/eval.json

1) Cobertura (TRR): % de issues cerrados con al menos un commit enlazado, por nivel acumulado.
2) Holdout con verdad de referencia explícita. Se evalúan varios conjuntos:
   - fuerte:        event:closed + msg:closing (máxima confianza)
   - explicito:     todos los enlaces explícitos (incluye event:referenced y msg:mention)
   - referencias:   solo las referencias débiles (event:referenced / msg:mention)
   - pr:            enlaces derivados de Pull Requests
   - explicito+pr:  unión de explícitos y PR (estándar "plateado" para repos grandes)
   El conjunto principal se elige con `holdout_reference` (auto | fuerte | explicito |
   referencias | pr | explicito+pr). En `auto` se usa el más limpio con al menos
   `min_holdout_issues` issues; si no, se cae a explicito+pr.

3) El texto se sanea (se quitan "#N" y palabras de cierre) para no evaluar de forma
   circular. Se compara contra un baseline de solo ventana temporal (Kondo et al.).
Limitación: un commit propuesto que no está en la verdad puede ser correcto pero sin
etiquetar, así que la precisión es una cota inferior.
"""
import csv
import math
from collections import Counter, defaultdict

from common import write_json
from link import STRONG, explicit_links, make_corpus, pr_links


def trr(issues, links, tiers):
    closed = [i for i in issues if not i["is_pr"] and i["state"] == "closed"]
    linked = {l["issue"] for l in links if l["tier"] in tiers}
    n = sum(1 for i in closed if i["number"] in linked)
    return {"closed_issues": len(closed), "linked": n,
            "TRR": round(100 * n / len(closed), 2) if closed else None}


def ground_truth(links, commits):
    """Agrupa los commits de verdad por issue. No filtra por tipo de enlace."""
    by_sha = {c["sha"]: c for c in commits}
    truth = defaultdict(set)
    for link in links:
        commit = by_sha.get(link["sha"])
        if commit:
            truth[link["issue"]] |= set(commit["merged"]) if commit.get("merged") else {commit["sha"]}
    return truth


def reference_sets(issues, commits):
    """Conjuntos de referencia explícita, de más estricto a más amplio."""
    explicit = list(explicit_links(issues, commits).values())
    pr = list(pr_links(issues, commits).values())
    strong = [link for link in explicit if link["reason"] in STRONG]
    weak = [link for link in explicit if link["reason"] not in STRONG]
    return {
        "fuerte": strong,
        "explicito": explicit,
        "referencias": weak,
        "pr": pr,
        "explicito+pr": explicit + pr,
    }


def reference_counts(sets, issues):
    closed = {i["number"] for i in issues if not i["is_pr"] and i["state"] == "closed"}
    return {
        name: {"links": len(links),
               "issues": len({l["issue"] for l in links if l["issue"] in closed})}
        for name, links in sets.items()
    }


def _ap_at_k(ranked, truth, k):
    hits, total = 0, 0.0
    for rank, (_, sha) in enumerate(ranked[:k], 1):
        if sha in truth:
            hits += 1
            total += hits / rank
    return total / min(len(truth), k) if truth else 0.0


def _ndcg_at_k(ranked, truth, k):
    dcg = sum(1.0 / math.log2(rank + 1)
              for rank, (_, sha) in enumerate(ranked[:k], 1) if sha in truth)
    idcg = sum(1.0 / math.log2(rank + 1)
               for rank in range(1, min(len(truth), k) + 1))
    return dcg / idcg if idcg else 0.0


def _row(ranked, truth, k, tau):
    window = {sha for _, sha in ranked}
    top = [sha for _, sha in ranked[:k]]
    pred = {sha for score, sha in ranked[:k] if score >= tau}
    first = next((rank for rank, (_, sha) in enumerate(ranked, 1) if sha in truth), None)
    hits = len(set(top) & truth)
    return {
        "n_truth": len(truth),
        "win_recall": len(truth & window) / len(truth),
        "win_prec": len(truth & window) / len(window) if window else 0.0,
        "hit1": float(first == 1),
        "hit3": float(first is not None and first <= 3),
        "mrr": 1 / first if first else 0.0,
        "ap": _ap_at_k(ranked, truth, k),
        "ndcg": _ndcg_at_k(ranked, truth, k),
        "has_pred": bool(pred),
        "prec": len(pred & truth) / len(pred) if pred else 0.0,
        "rec": len(pred & truth) / len(truth),
        "precision_at_k": hits / max(1, k),
        "recall_at_k": hits / len(truth),
    }


def _aggregate(rows, name):
    if not rows:
        return {"reference_set": name, "n_issues": 0}
    def avg(key):
        return round(sum(row[key] for row in rows) / len(rows), 4)

    with_pred = [row for row in rows if row["has_pred"]]
    precision, recall = avg("prec"), avg("rec")
    return {
        "reference_set": name,
        "n_issues": len(rows),
        "n_truth_links": sum(row["n_truth"] for row in rows),
        "ventana_sola": {"recall": avg("win_recall"), "precision": avg("win_prec")},
        "texto_en_ventana": {
            "hit@1": avg("hit1"),
            "hit@3": avg("hit3"),
            "MRR": avg("mrr"),
            "MAP": avg("ap"),
            "nDCG@k": avg("ndcg"),
            "precision": precision,
            "recall": recall,
            "precision@k": avg("precision_at_k"),
            "recall@k": avg("recall_at_k"),
            "F1": round(2 * precision * recall / (precision + recall), 4)
                  if precision + recall else 0.0,
            "issues_con_propuesta": round(len(with_pred) / len(rows), 4),
        },
    }


def evaluate_method(cfg, issues, commits, corpus, sets):
    """Ranking una vez por issue y evaluación contra todos los conjuntos."""
    in_corpus = {c["sha"] for c in corpus.commits}
    truths = {
        name: {issue: shas & in_corpus for issue, shas in ground_truth(links, commits).items()}
        for name, links in sets.items()
    }
    rows = {name: [] for name in sets}
    for issue in issues:
        if issue["is_pr"] or not issue["closed_at"]:
            continue
        number = issue["number"]
        if not any(number in truth and truth[number] for truth in truths.values()):
            continue
        ranked = corpus.rank(issue, cfg["grace_days"])
        for name, truth in truths.items():
            relevant = truth.get(number)
            if relevant:
                rows[name].append(_row(ranked, relevant, cfg["top_k"], cfg["tau"]))
    return {name: _aggregate(values, name) for name, values in rows.items()}


def choose_reference(cfg, counts):
    requested = cfg.get("holdout_reference", "auto")
    if requested != "auto":
        if requested not in counts:
            raise ValueError(f"holdout_reference desconocido: {requested}")
        return requested
    minimum = int(cfg.get("min_holdout_issues", 30))
    if counts.get("fuerte", 0) >= minimum:
        return "fuerte"
    if counts.get("explicito", 0) >= minimum:
        return "explicito"
    return "explicito+pr"


def explicit_report(cfg, issues, commits):
    """Inventario independiente de enlaces explícitos, incluidos los débiles."""
    explicit = list(explicit_links(issues, commits).values())
    by_issue = {i["number"]: i for i in issues if not i["is_pr"]}
    by_sha = {c["sha"]: c for c in commits}
    rows = []
    for link in sorted(explicit, key=lambda x: (x["issue"], x["sha"])):
        issue = by_issue.get(link["issue"])
        commit = by_sha.get(link["sha"])
        if not issue or not commit:
            continue
        rows.append({
            "issue": link["issue"],
            "title": issue["title"],
            "state": issue["state"],
            "created_at": issue["created_at"],
            "closed_at": issue["closed_at"] or "",
            "sha": link["sha"],
            "commit_message": commit["msg"].splitlines()[0] if commit["msg"] else "",
            "reason": link["reason"],
            "strong_reference": link["reason"] in STRONG,
        })
    path = cfg["out"] / "explicit_links.csv"
    with path.open("w", newline="", encoding="utf-8-sig") as f:
        writer = csv.DictWriter(f, fieldnames=["issue", "title", "state", "created_at",
                                                "closed_at", "sha", "commit_message",
                                                "reason", "strong_reference"])
        writer.writeheader()
        writer.writerows(rows)
    unique_issues = {r["issue"] for r in rows}
    closed = {n for n, i in by_issue.items() if i["state"] == "closed"}
    strong_issues = {r["issue"] for r in rows if r["strong_reference"]}
    return {
        "total_explicit_links": len(rows),
        "issues_with_explicit_links": len(unique_issues),
        "closed_issues_with_explicit_links": len(unique_issues & closed),
        "issues_with_strong_explicit_links": len(strong_issues),
        "by_reason": dict(sorted(Counter(r["reason"] for r in rows).items())),
        "csv": path.name,
        "issues": [{"number": n, "title": by_issue[n]["title"],
                    "state": by_issue[n]["state"],
                    "links": [{"sha": r["sha"], "reason": r["reason"],
                               "strong_reference": r["strong_reference"]}
                              for r in rows if r["issue"] == n]}
                   for n in sorted(unique_issues)],
    }


def evaluate(cfg, issues, commits, links):
    explicit_details = explicit_report(cfg, issues, commits)
    sets = reference_sets(issues, commits)
    counts = reference_counts(sets, issues)
    methods = ("tfidf", "lsa", "hybrid")

    by_method = {}
    for method in methods:
        try:
            corpus = make_corpus(commits, cfg, method=method)
            by_method[method] = evaluate_method(cfg, issues, commits, corpus, sets)
        except ValueError as exc:
            by_method[method] = {"error": str(exc)}

    holdout_sets = {}
    for name in sets:
        holdout_sets[name] = {}
        for method in methods:
            result = by_method[method]
            if "error" in result:
                holdout_sets[name][method] = {"error": result["error"]}
            else:
                holdout_sets[name][method] = result.get(name, {"reference_set": name, "n_issues": 0})

    primary = cfg.get("method", "hybrid")
    if primary not in methods or "error" in by_method[primary]:
        primary = next((m for m in methods if "error" not in by_method[m]), "tfidf")
    chosen = choose_reference(cfg, {
        name: holdout_sets[name].get(primary, {}).get("n_issues", 0) for name in sets
    })
    comparison = holdout_sets[chosen]
    holdout = comparison.get(cfg.get("method", "hybrid")) or comparison.get(primary)

    res = {
        "repo": cfg["full_name"],
        "explicit_details": explicit_details,
        "tau": cfg["tau"],
        "top_k": cfg["top_k"],
        "grace_days": cfg["grace_days"],
        "TRR": {
            "explicit": trr(issues, links, {"explicit"}),
            "explicit+pr": trr(issues, links, {"explicit", "pr"}),
            "explicit+pr+heuristic": trr(issues, links, {"explicit", "pr", "heuristic"}),
        },
        "holdout_reference": chosen,
        "reference_counts": counts,
        "holdout": holdout,
        "comparison": comparison,
        "holdout_sets": holdout_sets,
        "method": cfg.get("method", "hybrid"),
        "alpha": cfg.get("alpha", 0.5),
        "lsa_components": cfg.get("lsa_components", 100),
    }
    write_json(cfg["out"] / "eval.json", res)

    print(f"[eval] {cfg['full_name']}")
    print(f"   Explícitos: {explicit_details['issues_with_explicit_links']} issues, "
          f"{explicit_details['total_explicit_links']} enlaces "
          f"({explicit_details['issues_with_strong_explicit_links']} issues con referencia fuerte)")
    print(f"   Detalle: {cfg['out'] / explicit_details['csv']}")
    for key, value in res["TRR"].items():
        print(f"   TRR {key:<22} {value['TRR']}%  ({value['linked']}/{value['closed_issues']} issues cerrados)")
    print(f"   Holdout principal: {chosen} ({counts[chosen]['issues']} issues con referencia)")
    for name, result in holdout_sets.items():
        values = result.get(primary, {})
        scores = values.get("texto_en_ventana", {})
        print(f"     {name:<14} n={values.get('n_issues', 0):>5}  "
              f"Hit@3={scores.get('hit@3')}  MRR={scores.get('MRR')}  "
              f"MAP={scores.get('MAP')}  R@K={scores.get('recall@k')}")
    print(f"   Comparación ({chosen}):")
    for method, result in comparison.items():
        scores = result.get("texto_en_ventana", {})
        print(f"     {method}: n={result.get('n_issues', 0)}, "
              f"Hit@3={scores.get('hit@3')}, MRR={scores.get('MRR')}, "
              f"MAP={scores.get('MAP')}, Recall@K={scores.get('recall@k')}")
    return res
