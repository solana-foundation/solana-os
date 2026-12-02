// Predictive text: completions of the word being typed, see predict.h.
// A lookup is a binary search over the dictionary's blocks, then one pass
// over the entries that start with the prefix (about 2 000 at most, for a
// single common letter), keeping the best three. Nothing is allocated.

#include <stdbool.h>
#include <string.h>
#include "predict.h"

static bool is_letter(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

static bool is_upper(char c)
{
    return c >= 'A' && c <= 'Z';
}

static char lower(char c)
{
    return is_upper(c) ? c | 0x20 : c;
}

static char upper(char c)
{
    return c >= 'a' && c <= 'z' ? c & ~0x20 : c;
}

int predict_word_start(const char *text, size_t len)
{
    size_t i = len;
    while (i > 0 && is_letter(text[i - 1])) {
        i--;
    }
    if (i == len || len - i > PREDICT_WORD_MAX) {
        return -1;
    }
    if (i == 0) {
        return 0;
    }
    // What may come right before a word: a space or an opening bracket or
    // quote, or a hyphen inside a compound ("well-known").
    char before = text[i - 1];
    bool word_before = i >= 2 && is_letter(text[i - 2]);
    bool space_before = i < 2 || text[i - 2] == ' ';
    switch (before) {
    case ' ': case '(': case '[': case '{': case '"':
        return (int)i;
    case '-':
        return word_before ? (int)i : -1;
    case '\'':
        return space_before ? (int)i : -1;
    default:
        return -1;
    }
}

// Decodes the entry at e into word (which holds the entry before it) and
// returns the next entry.
static const uint8_t *decode(const uint8_t *e, char *word, size_t *len, uint8_t *freq)
{
    size_t n = *e++;
    uint8_t c;
    do {
        c = *e++;
        if (n < PREDICT_WORD_MAX) {
            word[n++] = c & 0x7F;
        }
    } while (!(c & 0x80));
    word[n] = 0;
    *len = n;
    *freq = *e++;
    return e;
}

// <0: word sorts before every word starting with the lower-case prefix;
// 0: word starts with it; >0: word sorts after them.
static int compare(const char *word, size_t len, const char *prefix, size_t plen)
{
    for (size_t i = 0; i < plen; i++) {
        if (i == len) {
            return -1;
        }
        char c = lower(word[i]);
        if (c != prefix[i]) {
            return c < prefix[i] ? -1 : 1;
        }
    }
    return 0;
}

// The dictionary word in the prefix's case: an upper-case first letter
// capitalises it, two or more capitals and no small letters shout it.
static void apply_case(const char *prefix, size_t plen, const char *word, char *out)
{
    size_t caps = 0;
    for (size_t i = 0; i < plen; i++) {
        caps += is_upper(prefix[i]);
    }
    bool shout = plen >= 2 && caps == plen;
    size_t i = 0;
    for (; word[i]; i++) {
        out[i] = shout ? upper(word[i]) : word[i];
    }
    out[i] = 0;
    if (plen && is_upper(prefix[0])) {
        out[0] = upper(out[0]);
    }
}

int predict_complete(const char *prefix, size_t len, size_t max_len, predict_t *p)
{
    p->count = 0;
    if (len == 0 || len > PREDICT_WORD_MAX) {
        return 0;
    }
    char key[PREDICT_WORD_MAX + 1];
    for (size_t i = 0; i < len; i++) {
        if (!is_letter(prefix[i])) {
            return 0;
        }
        key[i] = lower(prefix[i]);
    }
    key[len] = 0;

    // The first block whose first word isn't before the prefix: matches can
    // start in the block before it.
    const predict_dict_t *d = &predict_dict;
    char word[PREDICT_WORD_MAX + 1];
    size_t wlen;
    uint8_t freq;
    int lo = 0, hi = d->block_count;
    while (lo < hi) {
        int mid = (lo + hi) / 2;
        decode(d->entries + d->blocks[mid], word, &wlen, &freq);
        if (compare(word, wlen, key, len) < 0) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    int block = lo > 0 ? lo - 1 : 0;
    uint32_t left = d->word_count - (uint32_t)block * d->block_size;
    const uint8_t *e = d->entries + d->blocks[block];

    // Best first: more frequent, then shorter, then the earlier word.
    uint8_t best_freq[PREDICT_MAX];
    size_t best_len[PREDICT_MAX];
    char best[PREDICT_MAX][PREDICT_WORD_MAX + 1];
    int n = 0;
    for (; left; left--) {
        e = decode(e, word, &wlen, &freq);
        int c = compare(word, wlen, key, len);
        if (c < 0) {
            continue;
        }
        if (c > 0) {
            break;
        }
        if (wlen > max_len) {
            continue;
        }
        if (wlen == len) {
            char cased[PREDICT_WORD_MAX + 1];
            apply_case(prefix, len, word, cased);
            if (!memcmp(cased, prefix, len)) {
                continue;       // the word as typed: nothing to complete
            }
        }
        int at = n;
        while (at > 0 && (freq > best_freq[at - 1] || (freq == best_freq[at - 1] && wlen < best_len[at - 1]))) {
            at--;
        }
        if (at == PREDICT_MAX) {
            continue;
        }
        int last = n < PREDICT_MAX ? n : PREDICT_MAX - 1;
        for (int i = last; i > at; i--) {
            best_freq[i] = best_freq[i - 1];
            best_len[i] = best_len[i - 1];
            memcpy(best[i], best[i - 1], sizeof(best[i]));
        }
        best_freq[at] = freq;
        best_len[at] = wlen;
        memcpy(best[at], word, wlen + 1);
        if (n < PREDICT_MAX) {
            n++;
        }
    }
    for (int i = 0; i < n; i++) {
        apply_case(prefix, len, best[i], p->word[i]);
    }
    p->count = n;
    return n;
}

void predict_type(char *buf, size_t max_len, char c, bool *auto_space)
{
    size_t n = strlen(buf);
    if (*auto_space && n && strchr(".,!?;:", c)) {
        n--;                // takes the place of the accepted word's space
    } else if (n >= max_len) {
        return;             // full: nothing typed, and that space can still be dropped
    }
    buf[n] = c;
    buf[n + 1] = 0;
    *auto_space = false;
}

bool predict_accept(char *buf, size_t max_len, const char *word, bool *auto_space)
{
    size_t n = strlen(buf);
    int start = predict_word_start(buf, n);
    size_t len = strlen(word);
    if (start < 0 || start + len > max_len) {
        return false;
    }
    memcpy(buf + start, word, len + 1);
    *auto_space = start + len < max_len;
    if (*auto_space) {
        buf[start + len] = ' ';
        buf[start + len + 1] = 0;
    }
    return true;
}

void predict_finish(char *buf, bool *auto_space)
{
    size_t n = strlen(buf);
    if (*auto_space && n && buf[n - 1] == ' ') {
        buf[n - 1] = 0;
    }
    *auto_space = false;
}
