import bisect
import csv
import re
from collections import Counter, defaultdict
from datetime import datetime, timezone

from common import clean, iso_to_ts, ts_to_month

# FEATURE es el nombre normalizado; FEAT se conserva para datos antiguos.
COLORS = {"BUG": "E74C3C", "FEATURE": "3498DB", "FEAT": "3498DB", "ISSUE": "95A5A6"}
ACTION = {"A": "A", "M": "M", "D": "D", "T": "M"}

# Colores por método de enlace. Los primeros son para Gource estándar; los
# segundos coinciden con la paleta/leyenda del Gource parcheado (GourceTrace).
METHOD_COLORS = {"explicit": "22C55E", "pr": "3B82F6", "heuristic": "F59E0B",
                 "lsa": "F59E0B", "none": "9CA3AF"}
PALETTE_COLORS = {"explicit": "4CC995", "pr": "69A6F5", "heuristic": "E9AC54",
                  "lsa": "E9AC54", "none": "E66B70"}
FILE_COLOR = "ABB4C5"
TIER_RANK = {"explicit": 0, "pr": 1, "heuristic": 2, "lsa": 2}
ISSUE_FILE = re.compile(r"(?:BUG|FEATURE|FEAT|ISSUE)_(\d+)\.issue$")



def kind_of(issue, cfg):
    labels = " ".join(issue["labels"]).lower()
    if any(k in labels for k in cfg["bug_labels"]):
        return "BUG"
    if any(k in labels for k in cfg["feature_labels"]):
        return "FEATURE"
    return "ISSUE"


def files_of(commit, by_sha):
    """Archivos de un commit; en un merge de PR, los de los commits que trajo."""
    if commit.get("merged"):
        return [f for s in commit["merged"] if s in by_sha for f in by_sha[s]["files"]]
    return commit["files"]


def pick_dir(paths, depth):
    """Directorio (truncado a `depth` niveles) que concentra más archivos modificados."""
    cnt = Counter()
    for p in paths:
        parts = p.split("/")[:-1][:depth]
        cnt["/".join(parts)] += 1
    if not cnt:
        return ""
    best = max(cnt.values())
    return sorted((d for d, n in cnt.items() if n == best), key=lambda d: (d.count("/"), d))[0]


def commits_log(commits):
    lines = []
    for c in commits:
        if len(c["parents"]) > 1:
            continue
        for st, path in c["files"]:
            lines.append((c["ts"], f"{c['ts']}|{clean(c['author'])}|{ACTION.get(st, 'M')}|{clean(path)}"))
    return lines


def issues_log(cfg, issues, commits, links):
    by_sha = {c["sha"]: c for c in commits}
    by_issue = defaultdict(list)
    for l in links:
        if l["sha"] in by_sha:
            by_issue[l["issue"]].append(l["sha"])
    user, lines, info = clean(cfg["issue_user"]), [], {}
    for i in issues:
        if i["is_pr"]:
            continue
        n, kind = i["number"], kind_of(i, cfg)
        shas = by_issue.get(n, [])
        paths = [p for s in shas for _, p in files_of(by_sha[s], by_sha)]
        d = pick_dir(paths, cfg["depth"])
        path = f"{d}/.issues/{kind}_{n}.issue" if d else f".issues/{kind}_{n}.issue"
        t0 = iso_to_ts(i["created_at"])
        lines.append((t0, f"{t0}|{user}|A|{clean(path)}|{COLORS[kind]}"))
        t1 = None
        if i["closed_at"]:
            t1 = iso_to_ts(i["closed_at"])
            for ev in i["events"]:                         # fecha del commit que lo cerró
                if ev["event"] == "closed" and ev["commit_id"] in by_sha:
                    t1 = max(t0, by_sha[ev["commit_id"]]["ts"])
            lines.append((t1, f"{t1}|{user}|D|{clean(path)}|{COLORS[kind]}"))
        if cfg.get("touch_events"):
            for s in shas:
                ts = by_sha[s]["ts"]
                if ts >= t0 and (t1 is None or ts <= t1):
                    lines.append((ts, f"{ts}|{user}|M|{clean(path)}|{COLORS[kind]}"))
        info[n] = {"t0": t0, "t1": t1, "n_commits": len(shas), "title": i["title"],
                   "kind": kind, "path": path}
    return lines, info


def best_tiers(links):
    """Método más fuerte por issue: explícito > PR > heurístico."""
    tiers = {}
    for link in links:
        tier = link["tier"]
        if tier not in TIER_RANK:
            continue
        issue = link["issue"]
        if issue not in tiers or TIER_RANK[tier] < TIER_RANK[tiers[issue]]:
            tiers[issue] = tier
    return tiers


def method_logs(c_lines, i_lines, links):
    """Genera los logs combinados con color por método.

    combined_metodos.log         colorea solo los eventos .issue (Gource estándar)
    combined_metodos_paleta.log  colorea todos los eventos (Gource parcheado)
    """
    tiers = best_tiers(links)
    methods, palette = [], []
    for _, line in sorted(c_lines + i_lines, key=lambda x: x[0]):
        base = line.split("|", 4)[:4]          # ignora el color de tipo de issue
        match = ISSUE_FILE.search(base[3])
        if match:
            tier = tiers.get(int(match.group(1)), "none")
            methods.append("|".join(base + [METHOD_COLORS[tier]]))
            palette.append("|".join(base + [PALETTE_COLORS[tier]]))
        else:
            methods.append("|".join(base))      # sin color: Gource usa el suyo
            palette.append("|".join(base + [FILE_COLOR]))
    return methods, palette


def captions_log(info, links):
    """Subtítulos: resumen mensual y los 10 issues con más commits enlazados."""
    if not info:
        return []
    t0s = sorted(v["t0"] for v in info.values())
    t1s = sorted(v["t1"] for v in info.values() if v["t1"])
    linked = {l["issue"] for l in links}
    caps = []
    first = datetime.fromtimestamp(t0s[0], tz=timezone.utc).replace(day=1, hour=0, minute=0, second=0)
    last = datetime.fromtimestamp(max(t0s + t1s), tz=timezone.utc)
    y, m = first.year, first.month
    while (y, m) <= (last.year, last.month):
        start = int(datetime(y, m, 1, tzinfo=timezone.utc).timestamp())
        end = int(datetime(y + (m == 12), m % 12 + 1, 1, tzinfo=timezone.utc).timestamp())
        opened = bisect.bisect_left(t0s, end) - bisect.bisect_left(t0s, start)
        closed = bisect.bisect_left(t1s, end) - bisect.bisect_left(t1s, start)
        active = bisect.bisect_left(t0s, end) - bisect.bisect_left(t1s, end)
        if active or opened or closed:                      # se omiten los meses sin actividad
            caps.append((start, f"{y}-{m:02d} | issues activos: {active} (abiertos {opened}, cerrados {closed})"))
        y, m = (y + (m == 12), m % 12 + 1)
    top = sorted(info.items(), key=lambda kv: -kv[1]["n_commits"])[:10]
    for n, v in top:
        if v["n_commits"] and n in linked:
            caps.append(((v["t1"] or v["t0"]), f"#{n} {clean(v['title'])[:60]} | {v['n_commits']} commits"))
    return [(t, f"{t}|{txt}") for t, txt in sorted(caps)]


def transform(cfg, issues, commits, links):
    out = cfg["out"]
    c_lines = commits_log(commits)
    i_lines, info = issues_log(cfg, issues, commits, links)
    cap_lines = captions_log(info, links)
    m_lines, p_lines = method_logs(c_lines, i_lines, links)
    for name, lines in (("commits.log", c_lines), ("issues.log", i_lines), ("captions.log", cap_lines)):
        with open(out / name, "w", encoding="utf-8") as f:
            f.write("\n".join(l for _, l in sorted(lines, key=lambda x: x[0])) + "\n")
    for name, lines in (("combined_metodos.log", m_lines),
                        ("combined_metodos_paleta.log", p_lines)):
        (out / name).write_text("\n".join(lines) + "\n", encoding="utf-8")

    # Indice derivado y de solo lectura para la busqueda por ID en GourceTrace.
    # No modifica los logs ni los CSV existentes.
    with open(out / "issue_titles.csv", "w", encoding="utf-8", newline="") as f:
        writer = csv.writer(f)
        writer.writerow(["issue", "title", "created_ts", "path", "kind"])
        for number, data in sorted(info.items()):
            writer.writerow([number, data["title"], data["t0"], data["path"], data["kind"]])

    # CSV que lee el Gource parcheado (GourceTrace) desde el directorio de salida:
    # ciclo de vida para el panel/Gantt y enlaces issue-commit para el detalle.
    with open(out / "issue_lifecycle.csv", "w", encoding="utf-8", newline="") as f:
        writer = csv.writer(f)
        writer.writerow(["path", "opened", "closed", "kind"])
        for number, data in sorted(info.items()):
            writer.writerow([data["path"], data["t0"], data["t1"] or "", data["kind"]])

    with open(out / "trace_metadata.csv", "w", encoding="utf-8", newline="") as f:
        writer = csv.writer(f)
        writer.writerow(["path", "issue", "sha", "tier", "reason", "score"])
        for link in links:
            data = info.get(link["issue"])
            if not data:
                continue
            writer.writerow([data["path"], link["issue"], link["sha"], link["tier"],
                             clean(link.get("reason", "")).replace(",", ";"),
                             link.get("score", "")])

    print(f"[transform] commits.log={len(c_lines)} issues.log={len(i_lines)} "
          f"captions.log={len(cap_lines)}")
    print(f"[transform] combined_metodos.log={len(m_lines)} "
          f"combined_metodos_paleta.log={len(p_lines)} -> {out}")
