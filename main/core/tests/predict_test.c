// Host test for core/predict.c (predictive text) and its dictionary. Run:
//   sh firmware/main/core/tests/predict_test.sh
// Checks the dictionary's encoding, that the indexed lookup finds exactly
// what a scan of every word finds, the keyboard's edits (case, punctuation,
// unknown words, buffer limits) and prints lookup times.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "../predict.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

// The whole dictionary, decoded.
typedef struct {
    char w[PREDICT_WORD_MAX + 1];
    int len, freq;
} word_t;
static word_t *s_words;
static int s_n;

static int lower(int c)
{
    return c >= 'A' && c <= 'Z' ? c | 0x20 : c;
}

static int icmp(const char *a, const char *b)
{
    for (;; a++, b++) {
        int x = lower(*a), y = lower(*b);
        if (x != y || !x) {
            return x - y;
        }
    }
}

static void decode_all(void)
{
    const predict_dict_t *d = &predict_dict;
    s_words = calloc(d->word_count, sizeof(*s_words));
    const uint8_t *e = d->entries;
    char prev[PREDICT_WORD_MAX + 1] = "";
    for (uint32_t i = 0; i < d->word_count; i++) {
        word_t *w = &s_words[i];
        if (i % d->block_size == 0) {
            CHECK(d->blocks[i / d->block_size] == (uint32_t)(e - d->entries), "block %u offset", i / d->block_size);
            CHECK(*e == 0, "block %u starts with a shared prefix", i / d->block_size);
        }
        int n = *e++;
        CHECK(n <= (int)strlen(prev), "entry %u shares %d of '%s'", i, n, prev);
        memcpy(w->w, prev, n);
        uint8_t c;
        do {
            c = *e++;
            CHECK(n < PREDICT_WORD_MAX, "entry %u too long", i);
            w->w[n++] = c & 0x7F;
        } while (!(c & 0x80) && n < PREDICT_WORD_MAX);
        w->w[n] = 0;
        w->len = n;
        w->freq = *e++;
        for (int k = 0; k < n; k++) {
            char ch = w->w[k];
            CHECK((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z'), "'%s' has a non-letter", w->w);
        }
        CHECK(w->freq >= 1, "'%s' frequency 0", w->w);
        CHECK(i == 0 || icmp(s_words[i - 1].w, w->w) < 0, "'%s' then '%s': not in order or a duplicate",
              s_words[i - 1].w, w->w);
        strcpy(prev, w->w);
    }
    s_n = d->word_count;
    CHECK(d->block_count == (d->word_count + d->block_size - 1) / d->block_size, "block count");
}

// The same answer as predict_complete, by looking at every word.
static int reference(const char *prefix, size_t max_len, predict_t *p)
{
    size_t len = strlen(prefix);
    int best[PREDICT_MAX], n = 0;
    for (int i = 0; i < s_n; i++) {
        const word_t *w = &s_words[i];
        if ((size_t)w->len < len || (size_t)w->len > max_len) {
            continue;
        }
        int match = 1;
        for (size_t k = 0; k < len && match; k++) {
            match = lower(w->w[k]) == lower(prefix[k]);
        }
        if (!match) {
            continue;
        }
        int at = n;
        while (at > 0 && (w->freq > s_words[best[at - 1]].freq
                          || (w->freq == s_words[best[at - 1]].freq && w->len < s_words[best[at - 1]].len))) {
            at--;
        }
        if (at == PREDICT_MAX) {
            continue;
        }
        // The retyped word is left out before ranking, as predict_complete does.
        if ((size_t)w->len == len) {
            int all_caps = len >= 2, same = 1;
            for (size_t k = 0; k < len; k++) {
                all_caps &= prefix[k] >= 'A' && prefix[k] <= 'Z';
            }
            for (size_t k = 0; k < len && same; k++) {
                char c = w->w[k];
                if (all_caps && c >= 'a' && c <= 'z') {
                    c &= ~0x20;
                }
                if (k == 0 && prefix[0] >= 'A' && prefix[0] <= 'Z' && c >= 'a' && c <= 'z') {
                    c &= ~0x20;
                }
                same = c == prefix[k];
            }
            if (same) {
                continue;
            }
        }
        for (int k = (n < PREDICT_MAX ? n : PREDICT_MAX - 1); k > at; k--) {
            best[k] = best[k - 1];
        }
        best[at] = i;
        n += n < PREDICT_MAX;
    }
    p->count = n;
    for (int i = 0; i < n; i++) {
        strcpy(p->word[i], s_words[best[i]].w);
    }
    return n;
}

static void same_as_reference(const char *prefix, size_t max_len)
{
    predict_t got, want;
    predict_complete(prefix, strlen(prefix), max_len, &got);
    reference(prefix, max_len, &want);
    int ok = got.count == want.count;
    for (int i = 0; ok && i < got.count; i++) {
        ok = !icmp(got.word[i], want.word[i]);
    }
    CHECK(ok, "'%s' (max %zu): got %d [%s %s %s], scan finds %d [%s %s %s]", prefix, max_len,
          got.count, got.count > 0 ? got.word[0] : "", got.count > 1 ? got.word[1] : "", got.count > 2 ? got.word[2] : "",
          want.count, want.count > 0 ? want.word[0] : "", want.count > 1 ? want.word[1] : "", want.count > 2 ? want.word[2] : "");
}

static void indexed_lookup(void)
{
    char p[4] = {0};
    for (char a = 'a'; a <= 'z'; a++) {
        p[0] = a;
        p[1] = 0;
        same_as_reference(p, PREDICT_WORD_MAX);
        for (char b = 'a'; b <= 'z'; b++) {
            p[1] = b;
            same_as_reference(p, PREDICT_WORD_MAX);
            same_as_reference(p, 5);
        }
    }
    // Every word's first 3 and 4 letters, and the whole word (a prefix
    // that is itself a word, or the last entry of its block).
    for (int i = 0; i < s_n; i++) {
        char q[PREDICT_WORD_MAX + 1];
        for (int k = 3; k <= 4 && k <= s_words[i].len; k++) {
            memcpy(q, s_words[i].w, k);
            q[k] = 0;
            if (i % 3 == 0 || k == s_words[i].len) {
                same_as_reference(q, PREDICT_WORD_MAX);
            }
        }
        same_as_reference(s_words[i].w, PREDICT_WORD_MAX);
    }
    // Before the first word and after the last.
    same_as_reference("aaaa", PREDICT_WORD_MAX);
    same_as_reference("zzzzz", PREDICT_WORD_MAX);
}

static int has(const predict_t *p, const char *w)
{
    for (int i = 0; i < p->count; i++) {
        if (!strcmp(p->word[i], w)) {
            return 1;
        }
    }
    return 0;
}

static void complete(const char *prefix, size_t max_len, predict_t *p)
{
    predict_complete(prefix, strlen(prefix), max_len, p);
}

static void words(void)
{
    predict_t p;
    complete("th", PREDICT_WORD_MAX, &p);
    CHECK(p.count == 3 && !strcmp(p.word[0], "the"), "'th' starts with 'the', got '%s'", p.count ? p.word[0] : "");
    complete("the", PREDICT_WORD_MAX, &p);
    CHECK(p.count == 3 && !has(&p, "the"), "'the' doesn't offer 'the' again");
    for (int i = 0; i < p.count; i++) {
        CHECK(!strncmp(p.word[i], "the", 3) && strlen(p.word[i]) > 3, "'the' -> '%s'", p.word[i]);
    }
    // Case follows the prefix.
    complete("Th", PREDICT_WORD_MAX, &p);
    CHECK(p.count && !strcmp(p.word[0], "The"), "'Th' -> '%s'", p.count ? p.word[0] : "");
    complete("TH", PREDICT_WORD_MAX, &p);
    CHECK(p.count && !strcmp(p.word[0], "THE"), "'TH' -> '%s'", p.count ? p.word[0] : "");
    complete("tH", PREDICT_WORD_MAX, &p);
    CHECK(p.count && !strcmp(p.word[0], "the"), "'tH' -> '%s'", p.count ? p.word[0] : "");
    // Solana words, in their own case unless the prefix says otherwise.
    complete("sol", PREDICT_WORD_MAX, &p);
    CHECK(p.count && !strcmp(p.word[0], "Solana"), "'sol' -> '%s'", p.count ? p.word[0] : "");
    complete("SOL", PREDICT_WORD_MAX, &p);
    CHECK(has(&p, "SOLANA"), "'SOL' -> SOLANA");
    complete("g", PREDICT_WORD_MAX, &p);
    CHECK(has(&p, "gm"), "'g' offers gm");
    complete("solana", PREDICT_WORD_MAX, &p);
    CHECK(has(&p, "Solana"), "'solana' offers the capital");
    complete("Solana", PREDICT_WORD_MAX, &p);
    CHECK(!has(&p, "Solana"), "'Solana' doesn't offer itself");
    static const char *const sol[] = {
        "Solana", "Meteora", "Jupiter", "wallet", "liquidity", "blockchain", "staking", "transaction",
        "token", "Breakpoint", "gm", "gn", "validator", "DeFi", "NFT",
    };
    // Each is in the dictionary in its own case; from three letters up, typing
    // it in small letters offers it at some point (at the full word, as the
    // case fix: "defi" -> "DeFi"). Two-letter words come from one letter only
    // when they outrank every other: gm does, gn needn't.
    for (size_t i = 0; i < sizeof(sol) / sizeof(sol[0]); i++) {
        int in_dict = 0;
        for (int j = 0; j < s_n && !in_dict; j++) {
            in_dict = !strcmp(s_words[j].w, sol[i]);
        }
        CHECK(in_dict, "'%s' is not in the dictionary", sol[i]);
        if (strlen(sol[i]) < 3) {
            continue;
        }
        int found = 0;
        char q[PREDICT_WORD_MAX + 1];
        for (size_t k = 1; k <= strlen(sol[i]) && !found; k++) {
            memcpy(q, sol[i], k);
            q[k] = 0;
            q[0] = q[0] | 0x20;     // typed in small letters
            for (size_t j = 1; j < k; j++) {
                q[j] = q[j] >= 'A' && q[j] <= 'Z' ? q[j] | 0x20 : q[j];
            }
            complete(q, PREDICT_WORD_MAX, &p);
            found = has(&p, sol[i]);
        }
        CHECK(found, "'%s' is never offered", sol[i]);
    }
    // Unknown words and what isn't a word.
    complete("xqzv", PREDICT_WORD_MAX, &p);
    CHECK(p.count == 0, "'xqzv' -> %d", p.count);
    CHECK(predict_complete("", 0, PREDICT_WORD_MAX, &p) == 0, "empty prefix");
    CHECK(predict_complete("ab1", 3, PREDICT_WORD_MAX, &p) == 0, "digit in the prefix");
    CHECK(predict_complete("abcdefghijklmnopqrstu", 21, 64, &p) == 0, "prefix longer than any word");
    // Room: nothing longer than max_len.
    complete("inter", 6, &p);
    for (int i = 0; i < p.count; i++) {
        CHECK(strlen(p.word[i]) <= 6, "'inter' max 6 -> '%s'", p.word[i]);
    }
    complete("inter", 4, &p);
    CHECK(p.count == 0, "'inter' max 4 -> %d", p.count);
}

static void word_start(void)
{
    static const struct {
        const char *text;
        int want;
    } t[] = {
        {"", -1}, {"h", 0}, {"hello", 0}, {"hello wor", 6}, {"hello ", -1}, {"(wor", 1}, {"\"wor", 1},
        {"well-kno", 5}, {"-kno", -1}, {"'tis", 1}, {"don't", -1}, {"a 'quo", 3},
        {"abc1", -1}, {"0x1f", -1}, {"12ab", -1}, {"me@sol", -1}, {"sol.com", -1}, {"a/b", -1},
        {"x_y", -1}, {"#tag", -1}, {"$sol", -1}, {"hi,there", -1}, {"hello.", -1},
        {"abcdefghijklmnopqrst", 0}, {"abcdefghijklmnopqrstu", -1}, {"x abcdefghijklmnopqrstu", -1},
    };
    for (size_t i = 0; i < sizeof(t) / sizeof(t[0]); i++) {
        int got = predict_word_start(t[i].text, strlen(t[i].text));
        CHECK(got == t[i].want, "word_start('%s') = %d, want %d", t[i].text, got, t[i].want);
    }
}

static void edits(void)
{
    char buf[65];
    bool sp = false;
    // Accept: the word replaces what was typed, plus a space.
    strcpy(buf, "gm wor");
    CHECK(predict_accept(buf, 64, "world", &sp) && !strcmp(buf, "gm world ") && sp, "accept -> '%s'", buf);
    predict_type(buf, 64, '!', &sp);
    CHECK(!strcmp(buf, "gm world!") && !sp, "punctuation joins -> '%s'", buf);
    strcpy(buf, "gm wor");
    predict_accept(buf, 64, "world", &sp);
    predict_type(buf, 64, 'x', &sp);
    CHECK(!strcmp(buf, "gm world x") && !sp, "a letter keeps the space -> '%s'", buf);
    strcpy(buf, "Sol");
    predict_accept(buf, 64, "Solana", &sp);
    predict_finish(buf, &sp);
    CHECK(!strcmp(buf, "Solana") && !sp, "finish drops the space -> '%s'", buf);
    strcpy(buf, "a b ");
    sp = false;
    predict_finish(buf, &sp);
    CHECK(!strcmp(buf, "a b "), "finish keeps a typed space -> '%s'", buf);
    // Unknown words stay as typed: accept needs a word being typed.
    strcpy(buf, "xqzv ");
    CHECK(!predict_accept(buf, 64, "the", &sp) && !strcmp(buf, "xqzv "), "accept after a space");
    // Limits: the word fits but the space doesn't; the word doesn't fit.
    strcpy(buf, "hi wor");
    CHECK(predict_accept(buf, 8, "world", &sp) && !strcmp(buf, "hi world") && !sp, "max 8 -> '%s'", buf);
    strcpy(buf, "hi wor");
    CHECK(!predict_accept(buf, 7, "world", &sp) && !strcmp(buf, "hi wor"), "max 7 -> '%s'", buf);
    // A full field (review of #31): a key that doesn't fit changes nothing, so
    // the accepted word's space is still dropped by finish, or replaced by
    // punctuation.
    strcpy(buf, "Sol");
    sp = false;
    CHECK(predict_accept(buf, 7, "Solana", &sp) && !strcmp(buf, "Solana ") && sp, "max 7 accept -> '%s'", buf);
    predict_type(buf, 7, 'x', &sp);
    CHECK(!strcmp(buf, "Solana ") && sp, "max 7: a rejected letter keeps the auto space -> '%s' (%d)", buf, sp);
    predict_finish(buf, &sp);
    CHECK(!strcmp(buf, "Solana") && !sp, "max 7: finish after a rejected letter drops the space -> '%s'", buf);
    strcpy(buf, "Sol");
    sp = false;
    predict_accept(buf, 7, "Solana", &sp);
    predict_type(buf, 7, 'x', &sp);
    predict_type(buf, 7, '!', &sp);
    CHECK(!strcmp(buf, "Solana!") && !sp, "max 7: punctuation after a rejected letter replaces the space -> '%s'", buf);
    predict_type(buf, 7, '?', &sp);
    CHECK(!strcmp(buf, "Solana!") && !sp, "max 7: full, no auto space: nothing typed -> '%s'", buf);
    strcpy(buf, "abc");
    sp = false;
    predict_type(buf, 3, 'd', &sp);
    CHECK(!strcmp(buf, "abc"), "type at max -> '%s'", buf);
    predict_type(buf, 4, 'd', &sp);
    CHECK(!strcmp(buf, "abcd"), "type -> '%s'", buf);
    // Without an accepted word, typing is the old keyboard's: append.
    strcpy(buf, "hi ");
    sp = false;
    predict_type(buf, 64, '.', &sp);
    CHECK(!strcmp(buf, "hi ."), "no auto space -> '%s'", buf);
}

static double now_us(void)
{
    struct timespec ts;
    timespec_get(&ts, TIME_UTC);
    return ts.tv_sec * 1e6 + ts.tv_nsec / 1e3;
}

static void timing(void)
{
    static const char *const prefixes[] = {"s", "c", "t", "a", "p", "co", "re", "th", "in", "con", "pro", "tra", "sol", "wal"};
    // Batches: one lookup is below some hosts' clock resolution.
    enum { RUNS = 500 };
    predict_t p;
    double worst = 0, total = 0;
    const char *slowest = "";
    size_t n = sizeof(prefixes) / sizeof(prefixes[0]);
    for (size_t i = 0; i < n; i++) {
        double t0 = now_us();
        for (int r = 0; r < RUNS; r++) {
            complete(prefixes[i], PREDICT_WORD_MAX, &p);
        }
        double dt = (now_us() - t0) / RUNS;
        total += dt;
        if (dt > worst) {
            worst = dt;
            slowest = prefixes[i];
        }
    }
    printf("predict: %u words, %u blocks; host lookup avg %.2f us, slowest '%s' %.2f us\n",
           (unsigned)predict_dict.word_count, (unsigned)predict_dict.block_count, total / n, slowest, worst);
}

int main(void)
{
    decode_all();
    word_start();
    words();
    edits();
    indexed_lookup();
    timing();
    printf(fails ? "predict_test: %d FAILED\n" : "predict_test: ok\n", fails);
    return fails != 0;
}
