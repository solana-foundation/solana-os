# Predictive text dictionary

The keyboard's word suggestions (`main/core/predict.c`, `UI_KB_PREDICT` in
`main/core/ui.h`) come from `main/core/predict_dict.c`, which these scripts generate.
Nothing here runs on the badge or at build time; the generated file is checked in.

| File | What | Licence |
|---|---|---|
| `fetch_counts.py` | Stage 1: downloads the sources, writes `words.tsv` | MIT (this repo) |
| `words.tsv` | The 25 000 most frequent words, with their counts | Words: SCOWL; counts: Google Books Ngram, CC BY 3.0 |
| `gen_dict.py` | Stage 2: `words.tsv` + `solana_words.txt` -> `main/core/predict_dict.c` | MIT |
| `solana_words.txt` | Solana words, with the rank each is boosted to | MIT |
| `blocklist.txt` | Words never suggested, on top of LDNOOBW | MIT |
| `LICENSE-SCOWL` | SCOWL's copyright and permission notice, verbatim | SCOWL |

## Sources

- **Words: [SCOWL](http://wordlist.aspell.net/) 2020.12.07** (Spell Checker Oriented Word
  Lists, Kevin Atkinson), `scowl-2020.12.07.tar.gz`, SHA-256
  `5587667caa20c4891390c2d42dbb4d5c4c3f41bee77af1457ece3ba23fb859cc`. The `english`,
  `american` and `british` lists of words, capitalised words and proper names at sizes
  10, 20, 35 and 40 (the words most dictionaries agree on), letters only, 2 to 20 of them.
  Permission to use, copy, modify, distribute and sell, with the notice kept:
  `LICENSE-SCOWL`, which also carries the notices of the lists SCOWL is built from.
  **Modified**: the dictionary is a subset of these lists (the sizes and varieties above,
  letters only, ranked, filtered, plus Solana words), not SCOWL as distributed.
- **Ranking: [Google Books Ngram Viewer](https://books.google.com/ngrams) English
  1-grams, version 20200217** (`storage.googleapis.com/books/ngrams/books/20200217/eng/`),
  licensed under [Creative Commons Attribution 3.0](https://creativecommons.org/licenses/by/3.0/).
  A word's count is how often it was printed in 1990-2019; a lower-case word also counts
  its Capitalised and UPPER forms. Only the counts of SCOWL's words are kept.
- **Left out: [LDNOOBW](https://github.com/LDNOOBW/List-of-Dirty-Naughty-Obscene-and-Otherwise-Bad-Words)**
  (English list at commit `5faf2ba4`, SHA-256
  `af851ecef1d5f212caba17339b12ac39cc2fef7d78c74876f67237644fcee8bd`, CC BY 4.0) and
  `blocklist.txt`: words the badge never offers. Only used to filter; none of their
  words are in the output. Anyone can still type them.
- **Solana words**: `solana_words.txt`, written for this repo.

No source is fetched by the firmware build, and nothing typed on a badge ever reaches
any of them: the dictionary is const data in flash and lookups run on the badge.

## Regenerate

```sh
# Stage 2 only (seconds, offline): after editing solana_words.txt or the size.
python3 tools/predict/gen_dict.py                 # --size 20000 (default)
sh main/core/tests/predict_test.sh                # check it

# Stage 1 (about 15 minutes on a fast line; streams ~10 GB, stores ~3 MB in .cache/):
python3 tools/predict/fetch_counts.py             # --jobs 6 --keep 25000
python3 tools/predict/gen_dict.py
```

Both stages are deterministic: the same inputs give byte-identical `words.tsv` and
`predict_dict.c`. Stage 1 checks the downloads against the SHA-256 above; the Ngram
files are versioned and never change.

## Format

`predict.h` describes the entries: words in case-insensitive order, front-coded (a byte
for the letters shared with the word before, the rest with the top bit set on the last,
a log-scale frequency byte, 255 the most frequent). Every 32nd word starts afresh and
`blocks[]` holds its offset, so a lookup binary-searches the blocks and decodes only
the words that start with what was typed. 20 000 words take about 120 KB of flash and
no RAM.

## Tuning

- **More or fewer words**: `--size` in stage 2 (up to `--keep` of stage 1). Each 1 000
  words is about 6 KB of flash.
- **A Solana word ranked higher**: lower its number in `solana_words.txt` (the rank of
  the general word it should sort with: `Solana 150`).
- **A word never to offer**: add it to `blocklist.txt`, then run both stages.
