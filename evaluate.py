from collections import defaultdict, Counter
import csv

from common import write_json
from link import STRONG, explicit_links, make_corpus


def trr(issues, links, tiers):
    closed = [i for i in issues if not i["is_pr"] and i["state"] == "closed"]
    linked = {l["issue"] for l in links if l["tier"] in tiers}
    n = sum(1 for i in closed if i["number"] in linked)
    return {"closed_issues": len(closed), "linked": n,
            "TRR": round(100 * n / len(closed), 2) if closed else None}


def ground_truth(links, commits):
    by_sha = {c["sha"]: c for c in commits}
    truth = defaultdict(set)
    for l in links:
        c = by_sha.get(l["sha"])
        if l["reason"] in STRONG and c:
            truth[l["issue"]] |= set(c["merged"]) if c.get("merged") else {c["sha"]}
    return truth


def holdout(cfg, issues, commits, links, method=None):
    corpus = make_corpus(commits, cfg, method=method)
    in_corpus = {c["sha"] for c in corpus.commits}
    truth = {k: v & in_corpus for k, v in ground_truth(links, commits).items()}
    rows = []
    for i in issues:
        gt = truth.get(i["number"])
        if i["is_pr"] or not i["closed_at"] or not gt:
            continue
        ranked = corpus.rank(i, cfg["grace_days"])
        window = {s for _, s in ranked}
        pred = {s for sc, s in ranked[:cfg["top_k"]] if sc >= cfg["tau"]}
        first = next((r for r, (_, s) in enumerate(ranked, 1) if s in gt), None)
        rows.append({
            "win_recall": len(gt & window) / len(gt),
            "win_prec": len(gt & window) / len(window) if window else 0.0,
            "hit1": float(first == 1), "hit3": float(first is not None and first <= 3),
            "mrr": 1 / first if first else 0.0,
            "has_pred": bool(pred),
            "prec": len(pred & gt) / len(pred) if pred else 0.0,
            "rec": len(pred & gt) / len(gt),
            "precision_at_k": len({s for _, s in ranked[:cfg["top_k"]]} & gt) / max(1, cfg["top_k"]),
            "recall_at_k": len({s for _, s in ranked[:cfg["top_k"]]} & gt) / len(gt)})
    if not rows:
        return {"n_issues": 0}
    avg = lambda k, rs=rows: round(sum(r[k] for r in rs) / len(rs), 4) if rs else 0.0
    with_pred = [r for r in rows if r["has_pred"]]
    p, r = avg("prec", with_pred), avg("rec")
    return {"n_issues": len(rows),
            "ventana_sola": {"recall": avg("win_recall"), "precision": avg("win_prec")},
            "texto_en_ventana": {"hit@1": avg("hit1"), "hit@3": avg("hit3"), "MRR": avg("mrr"),
                                 "precision": p, "recall": r,
            "precision@k": avg("precision_at_k"),
            "recall@k": avg("recall_at_k"),
                                 "F1": round(2 * p * r / (p + r), 4) if p + r else 0.0,
                                 "issues_con_propuesta": round(len(with_pred) / len(rows), 4)}}


def explicit_report(cfg, issues, commits):
    """Inventario independiente de enlaces explícitos, incluidos los débiles."""
    explicit = list(explicit_links(issues, commits).values())
    by_issue = {i["number"]: i for i in issues if not i["is_pr"]}
    by_sha = {c["sha"]: c for c in commits}
    rows = []
    for l in sorted(explicit, key=lambda x: (x["issue"], x["sha"])):
        issue = by_issue.get(l["issue"])
        commit = by_sha.get(l["sha"])
        if not issue or not commit:
            continue
        rows.append({
            "issue": l["issue"],
            "title": issue["title"],
            "state": issue["state"],
            "created_at": issue["created_at"],
            "closed_at": issue["closed_at"] or "",
            "sha": l["sha"],
            "commit_message": commit["msg"].splitlines()[0] if commit["msg"] else "",
            "reason": l["reason"],
            "strong_reference": l["reason"] in STRONG,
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
    # La referencia se extrae SIEMPRE de las señales explícitas fuertes,
    # independientemente del método con que se generó links.csv.
    reference_links = list(explicit_links(issues, commits).values())
    explicit_details = explicit_report(cfg, issues, commits)
    methods = ("tfidf", "lsa", "hybrid")
    comparison = {}
    for method in methods:
        try:
            comparison[method] = holdout(cfg, issues, commits, reference_links, method=method)
        except ValueError as exc:
            comparison[method] = {"error": str(exc)}
    res = {"repo": cfg["full_name"], "explicit_details": explicit_details, "tau": cfg["tau"], "top_k": cfg["top_k"],
           "grace_days": cfg["grace_days"],
           "TRR": {"explicit": trr(issues, links, {"explicit"}),
                   "explicit+pr": trr(issues, links, {"explicit", "pr"}),
                   "explicit+pr+heuristic": trr(issues, links, {"explicit", "pr", "heuristic"})},
           "holdout": comparison.get(cfg.get("method", "hybrid")),
            "comparison": comparison,
            "method": cfg.get("method", "hybrid"),
            "alpha": cfg.get("alpha", 0.5),
            "lsa_components": cfg.get("lsa_components", 100)}
    write_json(cfg["out"] / "eval.json", res)
    print(f"[eval] {cfg['full_name']}")
    print(f"   Explícitos: {explicit_details['issues_with_explicit_links']} issues, "
          f"{explicit_details['total_explicit_links']} enlaces "
          f"({explicit_details['issues_with_strong_explicit_links']} issues con referencia fuerte)")
    print(f"   Detalle: {cfg['out'] / explicit_details['csv']}")
    for k, v in res["TRR"].items():
        print(f"   TRR {k:<22} {v['TRR']}%  ({v['linked']}/{v['closed_issues']} issues cerrados)")
    h = res["holdout"]
    if h and h.get("n_issues", 0):
        print(f"   Holdout sobre {h['n_issues']} issues con verdad de referencia:")
        print(f"     ventana sola   : {h['ventana_sola']}")
        print(f"     texto+ventana  : {h['texto_en_ventana']}")
    else:
        print("   (sin issues con verdad de referencia fuerte: no se puede evaluar el holdout)")
    print("   Comparación:")
    for method, result in comparison.items():
        scores = result.get("texto_en_ventana", {})
        print(f"     {method}: n={result.get('n_issues', 0)}, "
              f"Hit@3={scores.get('hit@3')}, MRR={scores.get('MRR')}, "
              f"Recall@K={scores.get('recall@k')}")
    return res
