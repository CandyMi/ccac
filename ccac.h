/*
**  LICENSE: BSD
**  Author: CandyMi[https://github.com/candymi]
**
**  Aho-Corasick multi-pattern matching automaton.
**
**  ── Features ──
**
**    - UTF-8 input with internal UCS-4 (UTF-32) encoding via ccunicode.h (from ccalg)
**    - Custom word delimiter in ccac_build()
**    - O(n + z) search time (n = text length, z = matches), independent of
**      dictionary size and word depth via output links
**    - Optional horizontal-whitespace-insensitive matching (ignore-space mode)
**    - Header-only, no external dependencies beyond ccalg (cchashmap + ccunicode.h)
**
**  ── Usage ──
**
**    ccac_t ac; ccac_init(&ac);
**
**    // bulk build from a newline-separated word list
**    const char *dict = "hello\nworld\n测试\n";
**    ccac_build(&ac, dict, strlen(dict), '\n');
**
**    // add a single word later (links rebuilt lazily before next search)
**    ccac_add(&ac, "extra", 5, NULL);
**
**    // search
**    ccac_match_t matches[64]; int n = 64;
**    ccac_match(&ac, text, text_len, matches, &n);
**    for (int i = 0; i < n; i++)
**      printf("match [%zu, %zu): %.*s\n", matches[i].s, matches[i].e,
**             (int)(matches[i].e - matches[i].s), text + matches[i].s);
**
**    ccac_destroy(&ac);
*/

#ifndef CCAC_H
#define CCAC_H

#ifdef CCAC1_H
#error "Include either ccac.h (cchashmap) or ccac1.h (ccmap), not both."
#endif

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

/* ── inline dispatch ─────────────────────────────────────────────────── */

#if defined(_MSC_VER) && !defined(__cplusplus)
  #define CCAC_INLINE static __inline
#elif defined(__cplusplus) || (defined(__STDC_VERSION__) && __STDC_VERSION__ >= 199901L)
  #define CCAC_INLINE static inline
#else
  #define CCAC_INLINE static
#endif

/* Match ccalg's container callbacks, which are noexcept under C++17. */
#if defined(__cplusplus) && __cplusplus >= 201703L
  #define CCAC_NOEXCEPT noexcept
#else
  #define CCAC_NOEXCEPT
#endif

/* ── invalid-UTF-8 policy ─────────────────────────────────────────────── */

/*
 * By default a malformed UTF-8 byte makes ccac_build()/ccac_add()/
 * ccac_match() fail (returning false) instead of silently producing
 * wrong results.  Define CCAC_SKIP_INVALID_UTF8 before including this
 * header to skip invalid bytes and continue instead:
 *
 *   - ccac_build(): invalid words are skipped, valid words are inserted.
 *   - ccac_add():   the call returns false and nothing is inserted.
 *   - ccac_match(): invalid bytes are skipped (state resets to root).
 */
/* #define CCAC_SKIP_INVALID_UTF8 */

/* ── configure cchashmap for this translation unit ────────────────────── */

#define CCHASHMAP_DEFAULT_SLOT 8
#include "cchashmap.h"
#include "ccunicode.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ════════════════════════════════════════════════════════════════════════
**  Types
** ════════════════════════════════════════════════════════════════════════ */

/**
 * Trie node in the Aho-Corasick automaton.
 *
 * Each node represents one UCS-4 codepoint.  Terminal nodes (`len > 0`)
 * mark the end of a dictionary word; `len` records the original UTF-8
 * byte length so the match start offset can be computed during search.
 *
 * @note All fields are internal — users only interact via the public API.
 */
typedef struct ccac_word_node {
  uint32_t                len; /**< 0 = internal, >0 = terminal (UTF-8 byte length) */
  uint32_t               word; /**< UCS-4 codepoint at this node */
  cchashmap_t             map; /**< children keyed by codepoint */
  cchashmap_node_t       node; /**< intrusive link in parent's cchashmap */
  struct ccac_word_node *fail; /**< failure link (reference only, not owned) */
  struct ccac_word_node *out;  /**< nearest terminal suffix (output link) */
  struct ccac_word_node *next; /**< linked-list link for cleanup tracking */
} ccac_word_node_t;

/**
 * Aho-Corasick automaton instance.
 *
 * Holds the root trie node, a cleanup list of all allocated nodes,
 * and the unique word count.  All memory is managed internally —
 * call @ref ccac_init before use and @ref ccac_destroy to release.
 */
typedef struct ccac {
  ccac_word_node_t   *root;    /**< root node (word=0, len=0, fail=root) */
  ccac_word_node_t   *nlist;   /**< head of allocated-node linked list */
  size_t              size;    /**< unique word count */
  uint32_t            max_word_len; /**< longest normalized word (UTF-8 bytes) */
  bool                ignore_space; /**< build/scan skip horizontal white space */
  bool                dirty;   /**< links need rebuilding before search */
} ccac_t;

/**
 * Match result produced by @ref ccac_match.
 *
 * Uses the standard `[start, end)` half-open interval:
 * `s` is the first byte of the matched word; `e` is one past the last
 * byte, so `e - s` equals the word's UTF-8 byte length.  This allows
 * direct use with `printf("%.*s", e-s, text+s)` without copying.
 */
typedef struct ccac_match {
  size_t s; /**< start byte offset (inclusive) */
  size_t e; /**< end byte offset (exclusive, one past the last byte) */
} ccac_match_t;

/* ════════════════════════════════════════════════════════════════════════
**  Internal: hash / equal for cchashmap (probe by codepoint)
** ════════════════════════════════════════════════════════════════════════ */

static uint64_t ccac_hash_fn(const cchashmap_node_t *n, size_t seed) CCAC_NOEXCEPT {
  (void)seed;
  return CCHASHMAP_CONTAINER(n, ccac_word_node_t, node)->word;
}

static bool ccac_equal_fn(const cchashmap_node_t *a, const cchashmap_node_t *b) CCAC_NOEXCEPT {
  return CCHASHMAP_CONTAINER(a, ccac_word_node_t, node)->word ==
         CCHASHMAP_CONTAINER(b, ccac_word_node_t, node)->word;
}

/* ════════════════════════════════════════════════════════════════════════
**  Internal: node allocation & helpers
** ════════════════════════════════════════════════════════════════════════ */

CCAC_INLINE ccac_word_node_t *ccac_alloc_node(ccac_t *ac, uint32_t word) {
  ccac_word_node_t *n = (ccac_word_node_t *)calloc(1, sizeof(*n));
  if (!n) return NULL;
  n->word = word;
  cchashmap_init(&n->map, ccac_hash_fn, ccac_equal_fn);
  /* link into ac->nlist for cleanup */
  n->next = ac->nlist;
  ac->nlist = n;
  return n;
}

CCAC_INLINE cchashmap_node_t *ccac_map_get(cchashmap_t *m, uint32_t word) {
  ccac_word_node_t probe;
  memset(&probe, 0, sizeof(probe));
  probe.word = word;
  return cchashmap_get(m, &probe.node);
}

/**
 * Initialise an empty automaton.
 *
 * Allocates the root node.  The instance must be released with
 * @ref ccac_destroy when no longer needed.
 *
 * @param ac  pointer to an uninitialised @ref ccac_t
 * @return    true on success, false if `ac` is NULL or allocation fails
 */
CCAC_INLINE bool ccac_init(ccac_t *ac) {
  if (!ac) return false;
  memset(ac, 0, sizeof(*ac));
  ac->root = ccac_alloc_node(ac, 0);
  if (!ac->root) return false;
  ac->root->fail = ac->root; /* self-loop for root */
  ac->nlist = ac->root;
  ac->size = 0;
  return true;
}

/**
 * Release all resources held by the automaton.
 *
 * Frees every trie node and its internal hash-map.  Safe to call with
 * NULL (no-op).  After return the instance is zeroed and may be reused
 * via @ref ccac_init.
 *
 * @param ac  automaton to destroy, or NULL
 */
CCAC_INLINE void ccac_destroy(ccac_t *ac) {
  if (!ac) return;
  ccac_word_node_t *n = ac->nlist;
  while (n) {
    ccac_word_node_t *nx = n->next;
    cchashmap_destroy(&n->map);
    free(n);
    n = nx;
  }
  memset(ac, 0, sizeof(*ac));
}

/* ════════════════════════════════════════════════════════════════════════
**  Internal: whole-word UTF-8 validation (no partial trie mutation)
** ════════════════════════════════════════════════════════════════════════ */

CCAC_INLINE bool ccac_valid_utf8(const char *s, size_t len) {
  const char *p = s;
  const char *end = s + len;
  while (p < end) {
    uint32_t cp;
    size_t rem = (size_t)(end - p);
    int n = ccunicode_to_codepoint(p, rem > 4 ? 4 : rem, &cp);
    if (n <= 0) return false;
    p += n;
  }
  return true;
}

/* ════════════════════════════════════════════════════════════════════════
**  Internal: insert one UTF-8 word into the trie (no link update)
**
**  Returns 1 if a new word was added, 0 if it was already present,
**  -1 on invalid UTF-8, and -2 on allocation failure.  Fail/output
**  links are rebuilt lazily by the caller (ccac_build/ccac_match).
** ════════════════════════════════════════════════════════════════════════ */

CCAC_INLINE int ccac_insert_one(ccac_t *ac, const char *word,
                                size_t word_len, bool *dup) {
  if (dup) *dup = false;
  if (!ac || !ac->root || !word || word_len == 0) return -1;

  /* Validate the whole word before mutating the trie, so a malformed
     word never leaves a partial path behind. */
  if (!ccac_valid_utf8(word, word_len)) return -1;

  ccac_word_node_t *cur = ac->root;
  const char *cp = word;
  const char *end = word + word_len;
  size_t eff_len = 0;

  while (cp < end) {
    uint32_t codepoint;
    size_t rem = (size_t)(end - cp);
    int n = ccunicode_to_codepoint(cp, rem > 4 ? 4 : rem, &codepoint);
    if (n <= 0) return -1;  /* unreachable after validation */
    cp += n;

    /* In ignore-space mode, horizontal white space is not part of the
       word: it neither adds a trie edge nor contributes to `len`. */
    if (ac->ignore_space && ccunicode_is_blank(codepoint)) continue;
    eff_len += (size_t)n;

    cchashmap_node_t *found = ccac_map_get(&cur->map, (uint32_t)codepoint);
    if (found) {
      cur = CCHASHMAP_CONTAINER(found, ccac_word_node_t, node);
    } else {
      ccac_word_node_t *child = ccac_alloc_node(ac, (uint32_t)codepoint);
      if (!child) return -2;
      cchashmap_set(&cur->map, &child->node, NULL);
      cur = child;
    }
  }

  if (eff_len == 0) return 0;  /* empty after ignoring white space */
  if (cur == ac->root || cur->len > 0) {
    if (dup) *dup = true;
    return 0;  /* already present */
  }

  cur->len = (uint32_t)eff_len;
  if (cur->len > ac->max_word_len) ac->max_word_len = cur->len;
  ac->size++;
  return 1;
}

/* ════════════════════════════════════════════════════════════════════════
**  Internal: rebuild all failure/output links via BFS
** ════════════════════════════════════════════════════════════════════════ */

CCAC_INLINE bool ccac_rebuild_fail(ccac_t *ac) {
  if (!ac || !ac->root) return false;
  if (ac->size == 0) return true;

  /* Count nodes first, so a queue allocation failure leaves the
     automaton untouched (its previous links stay valid). */
  size_t node_count = 0;
  for (ccac_word_node_t *n = ac->nlist; n; n = n->next) node_count++;

  size_t qcap = node_count < 4 ? 4 : node_count;
  ccac_word_node_t **queue = (ccac_word_node_t **)malloc(
      qcap * sizeof(ccac_word_node_t *));
  if (!queue) return false;
  size_t qhead = 0, qtail = 0;

  /* reset all links (root is self-referencing, others → NULL) */
  for (ccac_word_node_t *n = ac->nlist; n; n = n->next) {
    n->fail = NULL;
    n->out = NULL;
  }
  ac->root->fail = ac->root;

#define QPUSH(n)  queue[qtail++] = (n)

  /* Enqueue root's children, fail = root, no terminal suffix */
  {
    cchashmap_t *m = &ac->root->map;
    for (size_t i = 0; i < m->cap; i++) {
      cchashmap_node_t *cur = m->buckets[i];
      while (cur) {
        ccac_word_node_t *c = CCHASHMAP_CONTAINER(cur, ccac_word_node_t, node);
        c->fail = ac->root;
        c->out = NULL;
        QPUSH(c);
        cur = cur->next;
      }
    }
  }

  while (qhead < qtail) {
    ccac_word_node_t *v = queue[qhead++];
    cchashmap_t *m = &v->map;
    for (size_t i = 0; i < m->cap; i++) {
      cchashmap_node_t *cur = m->buckets[i];
      while (cur) {
        ccac_word_node_t *c =
            CCHASHMAP_CONTAINER(cur, ccac_word_node_t, node);
        ccac_word_node_t *f = v->fail;
        while (f != ac->root &&
               ccac_map_get(&f->map, c->word) == NULL)
          f = f->fail;
        cchashmap_node_t *fn = ccac_map_get(&f->map, c->word);
        c->fail = (fn && fn != &c->node)
                    ? CCHASHMAP_CONTAINER(fn, ccac_word_node_t, node)
                    : ac->root;
        c->out = (c->fail->len > 0) ? c->fail : c->fail->out;
        QPUSH(c);
        cur = cur->next;
      }
    }
  }

  free(queue);
  return true;
#undef QPUSH
}

/**
 * Build the automaton from a delimited UTF-8 word list.
 *
 * Parses `words` into segments separated by `delimiter`, inserts each
 * unique word into the trie, then constructs failure/output links via
 * one BFS pass.  Duplicate words are silently ignored.
 *
 * This function **adds to** the current automaton; it does not clear
 * words inserted by earlier calls.  Call @ref ccac_destroy followed by
 * @ref ccac_init to start from an empty dictionary.
 *
 * @param ac         initialised automaton (from @ref ccac_init)
 * @param words      UTF-8 encoded word list
 * @param len        byte length of `words`
 * @param delimiter  single-byte separator (e.g. `'\\n'`, `','`, `'|'`)
 * @return           true on success.  On invalid UTF-8 the default
 *                   build is aborted without modifying the automaton;
 *                   define `CCAC_SKIP_INVALID_UTF8` to skip bad words
 *                   instead.  Also false on invalid arguments or
 *                   allocation failure.
 */
CCAC_INLINE bool ccac_build_impl(ccac_t *ac, const char *words, size_t len,
                                 int delimiter) {
  if (!ac || !ac->root || !words) return false;
  if (len == 0) return true;

  const char *p   = words;
  const char *end = words + len;

#ifndef CCAC_SKIP_INVALID_UTF8
  /* Strict mode: validate the whole list first, so a malformed word
     aborts the build without touching the existing automaton. */
  {
    const char *v = words;
    while (v < end) {
      const char *seg = v;
      while (v < end && (unsigned char)*v != (unsigned char)delimiter) v++;
      size_t seg_len = (size_t)(v - seg);
      if (v < end) v++;
      if (seg_len > 0 && !ccac_valid_utf8(seg, seg_len)) return false;
    }
  }
#endif

  while (p < end) {
    const char *seg = p;
    while (p < end && (unsigned char)*p != (unsigned char)delimiter) p++;
    size_t seg_len = (size_t)(p - seg);
    if (p < end) p++;
    if (seg_len == 0) continue;

    int r = ccac_insert_one(ac, seg, seg_len, NULL);
    if (r == -1) {
#ifdef CCAC_SKIP_INVALID_UTF8
      continue;  /* skip malformed word */
#else
      /* Validation pass above should have caught this. */
      ac->dirty = true;
      ccac_rebuild_fail(ac);
      return false;
#endif
    }
    if (r == -2) {
      /* Allocation failure: restore consistent links and fail. */
      ac->dirty = true;
      ccac_rebuild_fail(ac);
      return false;
    }
  }

  bool ok = ccac_rebuild_fail(ac);
  if (ok) ac->dirty = false;
  return ok;
}

/**
 * Build the automaton from a delimited UTF-8 word list.
 *
 * This is the normal (space-sensitive) entry point.  It is rejected for
 * automata switched to ignore-space mode; use @ref ccac_build_ignore_space
 * for those instead.
 */
CCAC_INLINE bool ccac_build(ccac_t *ac, const char *words, size_t len,
                            int delimiter) {
  if (!ac) return false;
  if (ac->ignore_space) return false;
  return ccac_build_impl(ac, words, len, delimiter);
}

/**
 * Build from a delimited UTF-8 word list, ignoring horizontal white space.
 *
 * Each word is normalized before insertion: horizontal white space
 * (Unicode White_Space minus line terminators, including TAB and U+3000)
 * is removed, so `"hello world"` is stored as `"helloworld"`.  Line
 * terminators are *not* ignored and remain ordinary characters.
 *
 * This switches the automaton into ignore-space mode.  It may only be
 * called while the automaton is empty; an automaton already populated by
 * the normal @ref ccac_build/@ref ccac_add path is rejected, because the
 * stored word lengths would no longer match the normalized byte stream.
 *
 * Search such an automaton with @ref ccac_match_ignore_space (or plain
 * @ref ccac_match, which forwards automatically).  Match offsets refer to
 * the original text and may span interior blanks.
 *
 * @param ac         initialised, empty automaton
 * @param words      UTF-8 encoded word list
 * @param len        byte length of `words`
 * @param delimiter  single-byte separator (e.g. `'\\n'`, `','`, `'|'`)
 * @return           true on success; false on invalid arguments, mixing
 *                   with a non-ignore-space automaton, malformed UTF-8
 *                   (unless `CCAC_SKIP_INVALID_UTF8`), or allocation error
 */
CCAC_INLINE bool ccac_build_ignore_space(ccac_t *ac, const char *words,
                                         size_t len, int delimiter) {
  if (!ac) return false;
  if (ac->size > 0 && !ac->ignore_space) return false;
  ac->ignore_space = true;
  return ccac_build_impl(ac, words, len, delimiter);
}

/**
 * Add a single word to an already-built automaton.
 *
 * Inserts the word into the trie; fail/output links are rebuilt lazily
 * before the next @ref ccac_match, so consecutive adds only pay for
 * trie insertion.  This is safe to call between @ref ccac_match
 * invocations (but not concurrently with them).
 *
 * @param ac    built automaton
 * @param word  UTF-8 encoded word
 * @param len   byte length of `word`
 * @param dup   optional out-parameter: set to `true` if the word already
 *              existed, `false` otherwise (may be NULL)
 * @return      `true` if the word was added (new), `false` on duplicate
 *              (`*dup` set to true), invalid UTF-8, or allocation error
 *              (`*dup` set to false)
 */
CCAC_INLINE bool ccac_add_impl(ccac_t *ac, const char *word, size_t len,
                               bool *dup) {
  if (dup) *dup = false;
  if (!ac || !ac->root || !word || len == 0) return false;

  int r = ccac_insert_one(ac, word, len, dup);
  if (r <= 0) return false;  /* duplicate or error */

  /* Defer link construction: consecutive adds only pay for trie
     insertion, and one rebuild happens before the next search. */
  ac->dirty = true;
  return true;
}

/**
 * Add a single word to a normal (space-sensitive) automaton.
 *
 * Rejected for automata switched to ignore-space mode; use
 * @ref ccac_add_ignore_space instead.
 */
CCAC_INLINE bool ccac_add(ccac_t *ac, const char *word, size_t len,
                          bool *dup) {
  if (!ac) return false;
  if (ac->ignore_space) return false;
  return ccac_add_impl(ac, word, len, dup);
}

/**
 * Add one word, ignoring horizontal white space.
 *
 * The word is normalized like @ref ccac_build_ignore_space: blanks are
 * removed, and the terminal node records the normalized byte length.
 * A word consisting only of blanks is a no-op and returns false.
 *
 * May only be used on an empty automaton or one already in ignore-space
 * mode; mixing with the normal @ref ccac_add path is rejected.
 */
CCAC_INLINE bool ccac_add_ignore_space(ccac_t *ac, const char *word,
                                       size_t len, bool *dup) {
  if (dup) *dup = false;
  if (!ac) return false;
  if (ac->size > 0 && !ac->ignore_space) return false;
  ac->ignore_space = true;
  return ccac_add_impl(ac, word, len, dup);
}

CCAC_INLINE bool ccac_match_ignore_space(ccac_t *ac, const char *text,
                                         size_t len, ccac_match_t *matches,
                                         int *nmatch);

/**
 * Search `text` for dictionary words.
 *
 * Runs the Aho-Corasick automaton over the UTF-8 input.  Scanning and
 * failure transitions are O(n); matches are reported through output
 * links in O(z), so total time is O(n + z), independent of the deepest
 * dictionary word.
 *
 * Two modes:
 *
 * **Record mode** (`matches != NULL`): writes up to `*nmatch` hits into
 * `matches`, then stops.  `*nmatch` receives the actual count written
 * (may be less than input capacity if fewer matches exist).
 *
 * **Test mode** (`matches == NULL`): scans only until the first match,
 * then returns.  `*nmatch` receives 1 if any word was found, 0 if none.
 * Use this for a cheap "does the text contain any blocked word?" check.
 *
 * Malformed UTF-8 makes the call return false with `*nmatch = 0`
 * (discarding any partial results).  Define `CCAC_SKIP_INVALID_UTF8`
 * to skip bad bytes and keep scanning instead.
 *
 * @param ac       built automaton
 * @param text     UTF-8 encoded text to scan
 * @param len      byte length of `text`
 * @param matches  output buffer, or NULL for existence-only check
 * @param nmatch   [in] capacity of `matches`  [out] matches written
 * @return         true on success, false on invalid arguments or
 *                 malformed UTF-8
 */
CCAC_INLINE bool ccac_match(ccac_t *ac, const char *text, size_t len,
                           ccac_match_t *matches, int *nmatch) {
  if (ac && ac->ignore_space)
    return ccac_match_ignore_space(ac, text, len, matches, nmatch);
  if (!ac || !ac->root || !text || !nmatch || *nmatch < 0) return false;
  if (len == 0) { *nmatch = 0; return true; }

  if (ac->dirty) {
    if (!ccac_rebuild_fail(ac)) { *nmatch = 0; return false; }
    ac->dirty = false;
  }

  int max_match = *nmatch;
  int count = 0;

  ccac_word_node_t *cur = ac->root;
  size_t byte_pos = 0;

  while (byte_pos < len) {
    uint32_t codepoint;
    size_t rem = len - byte_pos;
    int n = ccunicode_to_codepoint(text + byte_pos,
                                   rem > 4 ? 4 : rem, &codepoint);
    if (n <= 0) {
#ifdef CCAC_SKIP_INVALID_UTF8
      /* Break the character stream: reset state and skip one byte. */
      cur = ac->root;
      byte_pos++;
      continue;
#else
      *nmatch = 0;
      return false;
#endif
    }

    /* follow fail links until we find a child or reach root */
    while (cur != ac->root &&
           ccac_map_get(&cur->map, (uint32_t)codepoint) == NULL) {
      cur = cur->fail;
    }

    cchashmap_node_t *fn = ccac_map_get(&cur->map, (uint32_t)codepoint);
    if (fn) {
      cur = CCHASHMAP_CONTAINER(fn, ccac_word_node_t, node);
    } else {
      cur = ac->root;
    }

    /* collect matches ending at this position (output links) */
    {
      ccac_word_node_t *tmp = cur;
      while (tmp) {
        if (tmp->len > 0) {
          if (matches) {
            if (count >= max_match) goto done;
            matches[count].s = byte_pos + (size_t)n - tmp->len;
            matches[count].e = byte_pos + (size_t)n;
          } else {
            /* test mode: first match → done */
            *nmatch = 1;
            return true;
          }
          count++;
        }
        tmp = tmp->out;
      }
    }

    byte_pos += (size_t)n;
  }

done:
  *nmatch = matches ? count : 0;
  return true;
}

/**
 * Search `text`, ignoring horizontal white space.
 *
 * Requires an automaton built with @ref ccac_build_ignore_space or
 * @ref ccac_add_ignore_space; plain @ref ccac_match forwards here
 * automatically for such automata.  Horizontal white space (Unicode
 * White_Space minus line terminators, including TAB and U+3000) is
 * skipped without advancing the automaton, so `"he llo"` matches the
 * normalized dictionary word `"hello"`.  Line terminators are not
 * skipped and still break a match.
 *
 * Offsets refer to the original `text`: `s` is the first byte of the
 * first non-blank character, `e` is one past the last byte of the last
 * non-blank character, so `e - s` may include interior blanks.  Memory
 * use is O(longest word): a ring buffer maps each normalized byte back
 * to its original offset, giving O(1) start lookups.
 *
 * Malformed UTF-8 follows the same policy as @ref ccac_match.
 *
 * @param ac       automaton in ignore-space mode
 * @param text     UTF-8 encoded text to scan
 * @param len      byte length of `text`
 * @param matches  output buffer, or NULL for existence-only check
 * @param nmatch   [in] capacity of `matches`  [out] matches written
 * @return         true on success, false on invalid arguments, malformed
 *                 UTF-8, allocation failure, or a non-ignore-space automaton
 */
CCAC_INLINE bool ccac_match_ignore_space(ccac_t *ac, const char *text,
                                         size_t len, ccac_match_t *matches,
                                         int *nmatch) {
  if (!ac || !ac->root || !text || !nmatch || *nmatch < 0) return false;
  if (!ac->ignore_space) return false;
  if (len == 0) { *nmatch = 0; return true; }

  if (ac->dirty) {
    if (!ccac_rebuild_fail(ac)) { *nmatch = 0; return false; }
    ac->dirty = false;
  }

  int max_match = *nmatch;
  if (ac->size == 0 || ac->max_word_len == 0) {
    *nmatch = 0;
    return true;
  }
  if (matches && max_match == 0) { *nmatch = 0; return true; }

  int count = 0;
  size_t cap = ac->max_word_len;

  /* Record mode needs original offsets; test mode does not. */
  size_t *ring = matches ? (size_t *)malloc(cap * sizeof(size_t)) : NULL;
  if (matches && !ring) { *nmatch = 0; return false; }

  ccac_word_node_t *cur = ac->root;
  size_t byte_pos = 0;
  size_t logical = 0;  /* normalized (non-blank) bytes consumed */

  while (byte_pos < len) {
    uint32_t codepoint;
    size_t rem = len - byte_pos;
    int n = ccunicode_to_codepoint(text + byte_pos,
                                   rem > 4 ? 4 : rem, &codepoint);
    if (n <= 0) {
#ifdef CCAC_SKIP_INVALID_UTF8
      /* Break the character stream: reset state and skip one byte. */
      cur = ac->root;
      byte_pos++;
      continue;
#else
      free(ring);
      *nmatch = 0;
      return false;
#endif
    }

    if (ccunicode_is_blank(codepoint)) {
      byte_pos += (size_t)n;
      continue;  /* blanks are invisible: keep the automaton state */
    }

    /* Map every normalized byte back to its original text offset. */
    if (ring) {
      for (int k = 0; k < n; k++)
        ring[(logical + (size_t)k) % cap] = byte_pos + (size_t)k;
    }
    logical += (size_t)n;

    /* follow fail links until we find a child or reach root */
    while (cur != ac->root &&
           ccac_map_get(&cur->map, (uint32_t)codepoint) == NULL) {
      cur = cur->fail;
    }

    cchashmap_node_t *fn = ccac_map_get(&cur->map, (uint32_t)codepoint);
    if (fn) {
      cur = CCHASHMAP_CONTAINER(fn, ccac_word_node_t, node);
    } else {
      cur = ac->root;
    }

    /* collect matches ending at this position (output links) */
    {
      ccac_word_node_t *tmp = cur;
      while (tmp) {
        if (tmp->len > 0 && (size_t)tmp->len <= logical) {
          if (matches) {
            if (count >= max_match) goto done;
            matches[count].s = ring[(logical - tmp->len) % cap];
            matches[count].e = byte_pos + (size_t)n;
          } else {
            /* test mode: first match → done */
            *nmatch = 1;
            free(ring);
            return true;
          }
          count++;
        }
        tmp = tmp->out;
      }
    }

    byte_pos += (size_t)n;
  }

done:
  free(ring);
  *nmatch = matches ? count : 0;
  return true;
}

CCAC_INLINE bool ccac_exists(ccac_t *ac, const char *s, size_t len) {
  int nmatchs = 2; ccac_match_t matchs[2];
  return ccac_match(ac, s, len, matchs, &nmatchs) && nmatchs > 0;
}

#ifdef __cplusplus
}
#endif

#endif /* CCAC_H */
