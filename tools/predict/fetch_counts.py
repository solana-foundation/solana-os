#!/usr/bin/env python3
# Predictive text, stage 1 of 2 (README.md here): the vocabulary and its counts.
#
# Downloads SCOWL 2020.12.07 (the words: English, American and British
# spellings up to size 40, plus capitalised words and common proper names)
# and LDNOOBW (words that must never be suggested), checks both against the
# SHA-256 below, then streams Google Books Ngram's English 1-grams (20200217,
# 24 shards, ~10 GB, read once and never stored) and writes words.tsv: each
# word with how often it was printed in books from 1990 to 2019, most
# frequent first. Lower-case words also count their Capitalised form (the
# start of a sentence). Needs only Python 3.8+ and about 15 minutes on a fast
# connection; gen_dict.py (stage 2) then runs offline from words.tsv.
#
# usage: python3 tools/predict/fetch_counts.py [--jobs 6] [--cache DIR] [--keep 25000]

import argparse
import gzip
import hashlib
import io
import multiprocessing
import os
import re
import sys
import tarfile
import time
import urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))

SCOWL_URL = "https://downloads.sourceforge.net/project/wordlist/SCOWL/2020.12.07/scowl-2020.12.07.tar.gz"
SCOWL_SHA256 = "5587667caa20c4891390c2d42dbb4d5c4c3f41bee77af1457ece3ba23fb859cc"
LDNOOBW_URL = ("https://raw.githubusercontent.com/LDNOOBW/List-of-Dirty-Naughty-Obscene-and-Otherwise-Bad-Words/"
               "5faf2ba42d7b1c0977169ec3611df25a3c08eb13/en")
LDNOOBW_SHA256 = "af851ecef1d5f212caba17339b12ac39cc2fef7d78c74876f67237644fcee8bd"
NGRAM_URL = "https://storage.googleapis.com/books/ngrams/books/20200217/eng/1-{:05d}-of-00024.gz"
NGRAM_SHARDS = 24
YEARS = (1990, 2019)

# SCOWL lists: variety-kind.size. Size 40 and below are the words most
# dictionaries agree on; 50 and up add rare and technical words.
VARIETIES = ("english", "american", "british")
KINDS = ("words", "upper", "proper-names")
SIZES = (10, 20, 35, 40)
WORD = re.compile(r"^[A-Za-z]{2,20}$")


def fetch(url, cache, sha256=None):
    path = os.path.join(cache, url.rsplit("/", 1)[-1] if "LDNOOBW" not in url else "ldnoobw-en.txt")
    if not os.path.exists(path):
        print(f"downloading {url}", file=sys.stderr)
        with urllib.request.urlopen(url, timeout=120) as r, open(path + ".part", "wb") as f:
            f.write(r.read())
        os.replace(path + ".part", path)
    data = open(path, "rb").read()
    digest = hashlib.sha256(data).hexdigest()
    if sha256 and digest != sha256:
        sys.exit(f"{path}: SHA-256 {digest}, expected {sha256}")
    return data, digest


def scowl_words(tar_bytes):
    words = set()
    with tarfile.open(fileobj=io.BytesIO(tar_bytes)) as tar:
        for m in tar.getmembers():
            name = m.name.rsplit("/", 1)[-1]
            parts = re.match(r"^(\w+)-([\w-]+)\.(\d+)$", name)
            if not (m.isfile() and "/final/" in m.name and parts):
                continue
            variety, kind, size = parts.group(1), parts.group(2), int(parts.group(3))
            if variety in VARIETIES and kind in KINDS and size in SIZES:
                for w in tar.extractfile(m).read().decode("latin-1").split():
                    if WORD.match(w):
                        words.add(w)
    return words


def blocked_words(ldnoobw, extra_path):
    out = set()
    lines = ldnoobw.decode("utf-8").splitlines()
    if os.path.exists(extra_path):
        lines += open(extra_path, encoding="utf-8").read().splitlines()
    for line in lines:
        line = line.split("#", 1)[0].strip().lower()
        if line and " " not in line:
            out.add(line)
    return out


def count_shard(args):
    shard, wanted = args
    url = NGRAM_URL.format(shard)
    for attempt in range(4):
        counts = {}
        try:
            with urllib.request.urlopen(url, timeout=300) as r, gzip.GzipFile(fileobj=r) as g:
                for line in g:
                    tab = line.find(b"\t")
                    tok = line[:tab]
                    if tok not in wanted:
                        continue
                    n = 0
                    for rec in line[tab + 1:].split(b"\t"):
                        year, matches, _ = rec.split(b",")
                        if YEARS[0] <= int(year) <= YEARS[1]:
                            n += int(matches)
                    counts[tok.decode("ascii")] = n
            return shard, counts
        except (OSError, EOFError) as e:
            print(f"shard {shard}: {e}; retrying", file=sys.stderr)
            time.sleep(5 * (attempt + 1))
    raise RuntimeError(f"shard {shard} failed")


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--jobs", type=int, default=6)
    ap.add_argument("--cache", default=os.path.join(HERE, ".cache"))
    ap.add_argument("--keep", type=int, default=25000, help="most frequent words written to words.tsv")
    ap.add_argument("--out", default=os.path.join(HERE, "words.tsv"))
    a = ap.parse_args()
    os.makedirs(a.cache, exist_ok=True)

    scowl, _ = fetch(SCOWL_URL, a.cache, SCOWL_SHA256)
    ldnoobw, ldnoobw_sha = fetch(LDNOOBW_URL, a.cache, LDNOOBW_SHA256)
    print(f"LDNOOBW sha256 {ldnoobw_sha}", file=sys.stderr)
    blocked = blocked_words(ldnoobw, os.path.join(HERE, "blocklist.txt"))
    words = sorted(w for w in scowl_words(scowl) if w.lower() not in blocked)
    print(f"{len(words)} SCOWL words after the blocklist", file=sys.stderr)

    # Lower-case words also count their Capitalised and UPPER forms.
    forms = {}
    for w in words:
        forms[w] = [w, w.capitalize(), w.upper()] if w.islower() else [w]
    wanted = {f.encode("ascii") for fs in forms.values() for f in fs}

    totals = {}
    t0 = time.time()
    with multiprocessing.Pool(a.jobs) as pool:
        jobs = [(s, wanted) for s in range(NGRAM_SHARDS)]
        for done, (shard, counts) in enumerate(pool.imap_unordered(count_shard, jobs), 1):
            for k, v in counts.items():
                totals[k] = totals.get(k, 0) + v
            print(f"shard {shard} done ({done}/{NGRAM_SHARDS}, {time.time() - t0:.0f} s)", file=sys.stderr)

    # One entry per word ignoring case ("may"/"May"): the form printed most.
    best = {}
    for w in words:
        n = sum(totals.get(f, 0) for f in dict.fromkeys(forms[w]))
        key = w.lower()
        if n and (key not in best or n > best[key][1] or (n == best[key][1] and w < best[key][0])):
            best[key] = (w, n)
    rows = sorted(best.values(), key=lambda r: (-r[1], r[0]))[:a.keep]

    with open(a.out, "w", encoding="ascii", newline="\n") as f:
        f.write("# Predictive text vocabulary: tools/predict/fetch_counts.py; see README.md.\n")
        f.write("# Words: SCOWL 2020.12.07 (Copyright 2000-2018 Kevin Atkinson; see LICENSE-SCOWL).\n")
        f.write(f"# Counts: Google Books Ngram Viewer English 1-grams 20200217, {YEARS[0]}-{YEARS[1]} (CC BY 3.0).\n")
        for w, n in rows:
            f.write(f"{w}\t{n}\n")
    print(f"{a.out}: {len(rows)} words", file=sys.stderr)


if __name__ == "__main__":
    main()
