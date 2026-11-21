
import bisect
import csv
import math
import re
from collections import Counter

from common import iso_to_ts

import numpy as np
from sklearn.decomposition import TruncatedSVD
from sklearn.feature_extraction.text import TfidfVectorizer
from sklearn.preprocessing import normalize

KW = r"(?:close[sd]?|fix(?:e[sd])?|resolve[sd]?)"
REF = re.compile(r"(?<![\w/])#(\d+)")                  # "#123" (no "owner/repo#123")
TOK = re.compile(r"[A-Za-z][A-Za-z0-9]+")
STOP = set("""the and for with this that from not are was were has have had but you your can
will would should could into when then than there their them its our out all any via use used
using fix fixes fixed close closes closed resolve resolves resolved issue issues pull request
merge branch commit add adds added update updates updated""".split())
STRONG = ("event:closed", "msg:closing")               


def tokens(text):
    text = re.sub(r"https?://\S+|#\d+", " ", text)
    text = re.sub(r"([a-z])([A-Z])", r"\1 \2", text)  
    return [t for t in (w.lower() for w in TOK.findall(text)) if t not in STOP and len(t) > 2]


def refs(msg):
    for m in REF.finditer(msg):
        yield int(m.group(1)), bool(re.search(KW + r"[:\s]+$", msg[:m.start()], re.I))


class Corpus:
    """TF-IDF, LSA o mezcla ponderada, con la misma interfaz rank().

    La SVD se ajusta sobre los commits (sin merges), no sobre los issues evaluados.
    Los vectores de consulta se proyectan al mismo espacio.
    """
    def __init__(self, commits, method="hybrid", n_components=100, alpha=0.5):
        if method not in ("tfidf", "lsa", "hybrid"):
            raise ValueError("method debe ser tfidf, lsa o hybrid")
        if not 0 <= alpha <= 1:
            raise ValueError("alpha debe estar entre 0 y 1")
        self.method, self.alpha = method, alpha
        self.commits = sorted((c for c in commits if len(c["parents"]) < 2), key=lambda c: c["ts"])
        self.ts = [c["ts"] for c in self.commits]
        docs = [c["msg"] + " " + " ".join(p for _, p in c["files"]) for c in self.commits]
        if not docs:
            raise ValueError("No hay commits válidos para crear el corpus")
        self.vectorizer = TfidfVectorizer(tokenizer=tokens, token_pattern=None,
                                          lowercase=False, sublinear_tf=True,
                                          norm="l2", smooth_idf=True)
        self.tfidf = self.vectorizer.fit_transform(docs)
        self.svd = self.latent = None
        if method in ("lsa", "hybrid") and (method == "lsa" or alpha < 1):
            max_k = min(self.tfidf.shape[0], self.tfidf.shape[1]) - 1
            if max_k < 1:
                raise ValueError("LSA requiere al menos 2 commits y 2 términos distintos")
            k = min(int(n_components), max_k)
            if k < 1:
                raise ValueError("n_components debe ser positivo")
            self.svd = TruncatedSVD(n_components=k, random_state=42)
            self.latent = normalize(self.svd.fit_transform(self.tfidf))
            self.n_components = k

    def rank(self, issue, grace_days):
        if not issue.get("closed_at"):
            return []
        lo = iso_to_ts(issue["created_at"])
        hi = iso_to_ts(issue["closed_at"]) + grace_days * 86400
        i0, i1 = bisect.bisect_left(self.ts, lo), bisect.bisect_right(self.ts, hi)
        if i0 == i1:
            return []
        q = self.vectorizer.transform([issue["title"] + " " + (issue.get("body") or "")])
        lexical = (self.tfidf[i0:i1] @ q.T).toarray().ravel()
        if self.svd is not None:
            q_lsa = normalize(self.svd.transform(q))
            semantic = self.latent[i0:i1] @ q_lsa[0]
            if self.method == "lsa":
                scores = semantic
            else:
                scores = self.alpha * lexical + (1 - self.alpha) * semantic
        else:
            scores = lexical
        # El coseno LSA puede ser negativo. No se trunca antes de ordenar.
        return sorted(((float(score), self.commits[i]["sha"])
                       for i, score in enumerate(scores, start=i0)),
                      key=lambda x: (-x[0], x[1]))


def make_corpus(commits, cfg, method=None):
    return Corpus(commits, method=method or cfg.get("method", "hybrid"),
                  n_components=cfg.get("lsa_components", 100),
                  alpha=cfg.get("alpha", 0.5))


def _add(links, issue, sha, tier, reason, score):
    links.setdefault((issue, sha), {"issue": issue, "sha": sha, "tier": tier,
                                    "reason": reason, "score": score})


def explicit_links(issues, commits):
    shas = {c["sha"] for c in commits}
    nums = {i["number"] for i in issues if not i["is_pr"]}
    links = {}
    for i in issues:
        if i["is_pr"]:
            continue
        for ev in i["events"]:
            if ev["event"] in ("closed", "referenced") and ev["commit_id"] in shas:
                _add(links, i["number"], ev["commit_id"], "explicit", "event:" + ev["event"], 1.0)
    for c in commits:
        for n, closing in refs(c["msg"]):
            if n in nums:
                _add(links, n, c["sha"], "explicit", "msg:closing" if closing else "msg:mention", 1.0)
    return links


def pr_links(issues, commits):
    by_pr = {}
    for c in commits:
        if c["pr"]:
            by_pr.setdefault(c["pr"], []).append(c["sha"])
            by_pr[c["pr"]].extend(c.get("merged", []))
    links = {}
    for i in issues:
        if i["is_pr"]:
            continue
        prs = {t["source_number"] for t in i["timeline"]
               if t["event"] == "cross-referenced" and t["source_is_pr"]}
        for n in prs:
            for sha in by_pr.get(n, []):
                _add(links, i["number"], sha, "pr", f"pr#{n}", 0.9)
    return links


def heuristic_links(issues, corpus, cfg):
    links = {}
    for i in issues:
        if i["is_pr"] or not i["closed_at"]:
            continue
        for score, sha in corpus.rank(i, cfg["grace_days"])[:cfg["top_k"]]:
            if score >= cfg["tau"]:
                _add(links, i["number"], sha, "heuristic", f"{corpus.method}+ventana", round(score, 4))
    return links


def build_links(cfg, issues, commits, tiers=("explicit", "pr", "heuristic")):
    links = {}
    if "explicit" in tiers:
        links.update(explicit_links(issues, commits))
    if "pr" in tiers:
        for k, v in pr_links(issues, commits).items():
            links.setdefault(k, v)
    if "heuristic" in tiers:
        for k, v in heuristic_links(issues, make_corpus(commits, cfg), cfg).items():
            if k[0] not in links:                        # solo issues aún sin enlaces
                links.setdefault(k, v)
    return list(links.values())


def save_links(path, links):
    with open(path, "w", newline="", encoding="utf-8") as f:
        w = csv.DictWriter(f, fieldnames=["issue", "sha", "tier", "reason", "score"])
        w.writeheader()
        w.writerows(sorted(links, key=lambda l: (l["issue"], l["tier"], l["sha"])))


def load_links(path):
    with open(path, newline="", encoding="utf-8") as f:
        return [{**r, "issue": int(r["issue"]), "score": float(r["score"])} for r in csv.DictReader(f)]
