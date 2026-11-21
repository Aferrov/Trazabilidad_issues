import os
import sys
import time
from datetime import datetime, timezone

from github import Auth, Github, RateLimitExceededException

from common import read_json, write_json


def _iter(paginated):
    """Itera una PaginatedList; si se agota el límite de la API espera y continúa."""
    seen = 0
    while True:
        try:
            for i, el in enumerate(paginated):
                if i < seen:          # al reintentar, PyGitHub ya tiene en caché lo leído
                    continue
                seen = i + 1
                yield el
            return
        except RateLimitExceededException as e:
            reset = int((e.headers or {}).get("x-ratelimit-reset", time.time() + 60))
            wait = max(5, reset - int(time.time()) + 2)
            print(f"[límite de la API] esperando {wait} s...", file=sys.stderr)
            time.sleep(wait)


# Se usa `_rawData` (el JSON original) y no `.raw_data`, porque este último puede disparar
# una petición extra por cada objeto y agotar el límite de la API.
def _slim_issue(raw):
    return {
        "number": raw["number"], "title": raw["title"], "body": (raw.get("body") or "")[:4000],
        "state": raw["state"], "created_at": raw["created_at"], "closed_at": raw.get("closed_at"),
        "updated_at": raw["updated_at"], "author": (raw.get("user") or {}).get("login"),
        "labels": [l["name"] for l in raw.get("labels", [])],
        "is_pr": "pull_request" in raw, "events": [], "timeline": [],
    }


def _slim_event(e):
    return {"event": e.get("event"), "created_at": e.get("created_at"),
            "commit_id": e.get("commit_id"), "actor": (e.get("actor") or {}).get("login")}


def _slim_timeline(e):
    src = (e.get("source") or {}).get("issue") or {}
    return {"event": e.get("event"), "created_at": e.get("created_at"),
            "commit_id": e.get("commit_id"), "source_number": src.get("number"),
            "source_is_pr": "pull_request" in src}


def fetch(cfg, token=None, refresh=False):
    base = os.environ.get("GITHUB_API_URL", "https://api.github.com")   # configurable (GitHub Enterprise / pruebas)
    gh = Github(auth=Auth.Token(token), per_page=100, base_url=base) if token else Github(per_page=100, base_url=base)
    repo = gh.get_repo(cfg["full_name"])
    snap = cfg["data"] / "issues.json"
    old = {}
    if snap.exists() and not refresh:                       # caché incremental
        old = {i["number"]: i for i in read_json(snap)["issues"]}

    kw = {"state": "all", "sort": "created", "direction": "asc"}
    if cfg.get("since"):
        kw["since"] = datetime.fromisoformat(cfg["since"]).replace(tzinfo=timezone.utc)

    issues, n_issues, n_api = [], 0, 0
    for it in _iter(repo.get_issues(**kw)):
        d = _slim_issue(it._rawData)
        if cfg.get("since") and d["created_at"] < cfg["since"]:
            continue
        if cfg.get("until") and d["created_at"] > cfg["until"]:
            break
        if not d["is_pr"]:
            if cfg.get("max_issues") and n_issues >= cfg["max_issues"]:
                break
            n_issues += 1
            prev = old.get(d["number"])
            if prev and prev["updated_at"] == d["updated_at"]:   # sin cambios: reutiliza
                d["events"], d["timeline"] = prev["events"], prev["timeline"]
            else:
                d["events"] = [_slim_event(e._rawData) for e in _iter(it.get_events())]
                d["timeline"] = [_slim_timeline(e._rawData) for e in _iter(it.get_timeline())]
                n_api += 1
        issues.append(d)

    meta = {"repo": cfg["full_name"], "fetched_at": datetime.now(timezone.utc).isoformat(),
            "since": cfg.get("since"), "until": cfg.get("until"),
            "max_issues": cfg.get("max_issues"), "n_issues": n_issues}
    write_json(snap, {"meta": meta, "issues": issues})
    print(f"[fetch] {n_issues} issues (+ {len(issues) - n_issues} PRs); "
          f"{n_api} consultados a la API, resto desde caché -> {snap}")
    return issues
