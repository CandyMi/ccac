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
**  Skip-filter categories
**
**  A filter is a bitmask of character classes that are treated as noise
**  inside a word: they neither add a trie edge at build time nor advance
**  the automaton at search time.  Line terminators are always hard
**  boundaries and are never skipped; sentence-ending punctuation becomes
**  skippable only with CCAC_SKIP_SENTENCE_END (opt-in, higher false
**  positives).
** ════════════════════════════════════════════════════════════════════════ */

#define CCAC_SKIP_SPACE        (1u << 0) /**< horizontal white space (TAB, space, NBSP, U+3000 ...) */
#define CCAC_SKIP_ZERO_WIDTH   (1u << 1) /**< zero-width / format chars, BOM, bidi controls, C0/C1 */
#define CCAC_SKIP_COMBINING    (1u << 2) /**< combining marks (main Mn/Mc/Me blocks) */
#define CCAC_SKIP_VARIATION    (1u << 3) /**< variation selectors (U+FE00..FE0F, U+E0100..E01EF) */
#define CCAC_SKIP_SYMBOL       (1u << 4) /**< symbols, dingbats and emoji (Unicode S*) */
#define CCAC_SKIP_PUNCT_SOFT   (1u << 5) /**< soft separators: . * - _ ~ | / , : @ brackets ... */
#define CCAC_SKIP_SENTENCE_END (1u << 6) /**< sentence-ending punctuation: ! ? ; 。 ！ ？ ； */

#define CCAC_FILTER_NONE       0u
#define CCAC_FILTER_SPACE      CCAC_SKIP_SPACE
#define CCAC_FILTER_COMMON     (CCAC_SKIP_SPACE | CCAC_SKIP_ZERO_WIDTH | \
                                CCAC_SKIP_COMBINING | CCAC_SKIP_VARIATION | \
                                CCAC_SKIP_SYMBOL | CCAC_SKIP_PUNCT_SOFT)
#define CCAC_FILTER_AGGRESSIVE (CCAC_FILTER_COMMON | CCAC_SKIP_SENTENCE_END)

/**
 * Optional user-supplied skip predicate.
 *
 * Called for code points that no built-in category matched, so a caller
 * can extend the noise set without patching the library.  Must be
 * side-effect free and must not modify the automaton.
 *
 * @param cp    UCS-4 code point
 * @param user  opaque pointer from @ref ccac_set_skip_filter
 * @return      true to skip the code point
 */
typedef bool (*ccac_skip_fn)(uint32_t cp, void *user);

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
  uint32_t            filter;  /**< CCAC_SKIP_* mask; 0 = strict matching */
  size_t              max_skip; /**< max consecutive skipped code points inside a word */
  ccac_skip_fn        skip_fn; /**< optional user predicate, or NULL */
  void               *skip_user; /**< opaque pointer passed to skip_fn */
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
**  Internal: skip-filter character classes
** ════════════════════════════════════════════════════════════════════════ */

/** Sentence-ending punctuation: hard boundary unless CCAC_SKIP_SENTENCE_END. */
CCAC_INLINE bool ccac_is_sentence_end(uint32_t cp) CCAC_NOEXCEPT {
  return cp == 0x21 || cp == 0x3F || cp == 0x3B ||          /* ! ? ; */
         cp == 0x3002 || cp == 0xFF01 || cp == 0xFF1F ||
         cp == 0xFF1B;                                     /* 。！？； */
}

/** Line terminators are always hard; sentence ends are hard by default. */
CCAC_INLINE bool ccac_is_hard_break(uint32_t filter, uint32_t cp) CCAC_NOEXCEPT {
  if (ccunicode_is_newline(cp)) return true;
  return ccac_is_sentence_end(cp) && !(filter & CCAC_SKIP_SENTENCE_END);
}

/** Zero-width formatting characters beyond ccunicode_is_zero_width(). */
CCAC_INLINE bool ccac_is_zero_width_cp(uint32_t cp) CCAC_NOEXCEPT {
  return ccunicode_is_zero_width(cp) ||
         cp == 0x00AD || cp == 0x034F || cp == 0x061C ||
         cp == 0x115F || cp == 0x1160 || cp == 0x17B4 || cp == 0x17B5 ||
         (cp >= 0x180B && cp <= 0x180F) ||
         (cp >= 0x200E && cp <= 0x200F) ||
         (cp >= 0x202A && cp <= 0x202E) ||
         (cp >= 0x2061 && cp <= 0x2064) ||
         (cp >= 0x2066 && cp <= 0x206F) ||
         cp == 0x3164 || cp == 0xFFA0 ||
         (cp >= 0xFFF0 && cp <= 0xFFF8) ||
         cp == 0xE0001 || (cp >= 0xE0020 && cp <= 0xE007F);
}

/** Variation selectors and tag characters used to hide code points. */
CCAC_INLINE bool ccac_is_variation_cp(uint32_t cp) CCAC_NOEXCEPT {
  return (cp >= 0xFE00 && cp <= 0xFE0F) ||
         (cp >= 0xE0100 && cp <= 0xE01EF);
}

/**
 * Combining marks.
 *
 * Covers the common diacritical and vowel-sign blocks (Latin, Cyrillic,
 * Hebrew, Arabic, Thai, Tibetan, Indic, Hangul, Japanese and the
 * musical-symbol marks).  Rarer scripts can be added with
 * @ref ccac_set_skip_filter.
 */
CCAC_INLINE bool ccac_is_combining_cp(uint32_t cp) CCAC_NOEXCEPT {
  return (cp >= 0x0300 && cp <= 0x036F) ||
         (cp >= 0x0483 && cp <= 0x0489) ||
         (cp >= 0x0591 && cp <= 0x05BD) || cp == 0x05BF ||
         (cp >= 0x05C1 && cp <= 0x05C2) ||
         (cp >= 0x05C4 && cp <= 0x05C5) || cp == 0x05C7 ||
         (cp >= 0x0610 && cp <= 0x061A) ||
         (cp >= 0x064B && cp <= 0x065F) || cp == 0x0670 ||
         (cp >= 0x06D6 && cp <= 0x06DC) ||
         (cp >= 0x06DF && cp <= 0x06E4) ||
         (cp >= 0x06E7 && cp <= 0x06E8) ||
         (cp >= 0x06EA && cp <= 0x06ED) ||
         cp == 0x0711 || (cp >= 0x0730 && cp <= 0x074A) ||
         (cp >= 0x07A6 && cp <= 0x07B0) ||
         (cp >= 0x07EB && cp <= 0x07F3) ||
         cp == 0x0E31 || (cp >= 0x0E34 && cp <= 0x0E3A) ||
         (cp >= 0x0E47 && cp <= 0x0E4E) ||
         (cp >= 0x0F18 && cp <= 0x0F19) || cp == 0x0F35 ||
         cp == 0x0F37 || cp == 0x0F39 ||
         (cp >= 0x0F71 && cp <= 0x0F7E) ||
         (cp >= 0x0F80 && cp <= 0x0F84) ||
         (cp >= 0x135D && cp <= 0x135F) ||
         (cp >= 0x1712 && cp <= 0x1714) ||
         (cp >= 0x1732 && cp <= 0x1734) ||
         (cp >= 0x1752 && cp <= 0x1753) ||
         (cp >= 0x1772 && cp <= 0x1773) ||
         (cp >= 0x17B4 && cp <= 0x17B5) ||
         (cp >= 0x17B7 && cp <= 0x17BD) || cp == 0x17C6 ||
         (cp >= 0x17C9 && cp <= 0x17D3) || cp == 0x17DD ||
         cp == 0x18A9 ||
         (cp >= 0x1920 && cp <= 0x1922) ||
         (cp >= 0x1927 && cp <= 0x1928) || cp == 0x1932 ||
         (cp >= 0x1939 && cp <= 0x193B) ||
         (cp >= 0x1A17 && cp <= 0x1A18) || cp == 0x1A1B ||
         (cp >= 0x1AB0 && cp <= 0x1AFF) ||
         (cp >= 0x1B00 && cp <= 0x1B03) || cp == 0x1B34 ||
         (cp >= 0x1B36 && cp <= 0x1B3A) || cp == 0x1B3C ||
         cp == 0x1B42 || (cp >= 0x1B6B && cp <= 0x1B73) ||
         (cp >= 0x1DC0 && cp <= 0x1DFF) ||
         (cp >= 0x20D0 && cp <= 0x20F0) ||
         (cp >= 0x2CEF && cp <= 0x2CF1) || cp == 0x2D7F ||
         (cp >= 0x2DE0 && cp <= 0x2DFF) ||
         (cp >= 0x302A && cp <= 0x302D) ||
         (cp >= 0x3099 && cp <= 0x309A) ||
         (cp >= 0xA66F && cp <= 0xA672) ||
         (cp >= 0xA674 && cp <= 0xA67D) || cp == 0xA69E || cp == 0xA69F ||
         (cp >= 0xA6F0 && cp <= 0xA6F1) ||
         (cp >= 0xA8E0 && cp <= 0xA8F1) ||
         (cp >= 0xFE20 && cp <= 0xFE2F) ||
         cp == 0x101FD || cp == 0x102E0 ||
         (cp >= 0x10376 && cp <= 0x1037A) ||
         (cp >= 0x10A01 && cp <= 0x10A03) ||
         (cp >= 0x10A05 && cp <= 0x10A06) ||
         (cp >= 0x10A0C && cp <= 0x10A0F) ||
         (cp >= 0x10A38 && cp <= 0x10A3A) || cp == 0x10A3F ||
         (cp >= 0x10AE5 && cp <= 0x10AE6) ||
         (cp >= 0x1D165 && cp <= 0x1D169) ||
         (cp >= 0x1D16D && cp <= 0x1D172) ||
         (cp >= 0x1D17B && cp <= 0x1D182) ||
         (cp >= 0x1D185 && cp <= 0x1D18B) ||
         (cp >= 0x1D1AA && cp <= 0x1D1AD) ||
         (cp >= 0x1E8D0 && cp <= 0x1E8D6);
}

/** Symbols, dingbats and emoji (Unicode S* categories). */
CCAC_INLINE bool ccac_is_symbol_cp(uint32_t cp) CCAC_NOEXCEPT {
  return (cp >= 0x20A0 && cp <= 0x20BF) ||   /* currency symbols */
         (cp >= 0x2100 && cp <= 0x214F) ||   /* letterlike symbols */
         (cp >= 0x2190 && cp <= 0x21FF) ||   /* arrows */
         (cp >= 0x2200 && cp <= 0x22FF) ||   /* mathematical operators */
         (cp >= 0x2300 && cp <= 0x23FF) ||   /* misc technical */
         (cp >= 0x2500 && cp <= 0x257F) ||   /* box drawing */
         (cp >= 0x25A0 && cp <= 0x25FF) ||   /* geometric shapes */
         (cp >= 0x2600 && cp <= 0x27BF) ||   /* misc symbols + dingbats */
         (cp >= 0x27F0 && cp <= 0x27FF) ||
         (cp >= 0x2900 && cp <= 0x297F) ||
         (cp >= 0x2B00 && cp <= 0x2BFF) ||
         (cp >= 0x1F000 && cp <= 0x1FAFF) || /* emoji and pictographs */
         (cp >= 0x1FB00 && cp <= 0x1FBFF);   /* legacy computing */
}

/** Soft separators: punctuation commonly typed between characters. */
CCAC_INLINE bool ccac_is_soft_punct_cp(uint32_t cp) CCAC_NOEXCEPT {
  return cp == 0x00B7 ||                       /* middle dot */
         (cp >= 0x2010 && cp <= 0x2015) ||     /* dashes */
         (cp >= 0x2018 && cp <= 0x201F) ||     /* quotes */
         (cp >= 0x2022 && cp <= 0x2027) ||     /* bullets, ellipsis */
         (cp >= 0x2032 && cp <= 0x2037) ||
         (cp >= 0x2039 && cp <= 0x203B) ||
         cp == 0x2044 ||
         (cp >= 0x3001 && cp <= 0x3003) ||     /* 、。〃 (3002 = sentence end) */
         (cp >= 0x3008 && cp <= 0x3011) ||
         (cp >= 0x3014 && cp <= 0x301F) ||
         cp == 0x3030 || cp == 0x30FB ||
         (cp >= 0xFE10 && cp <= 0xFE19) ||
         (cp >= 0xFE30 && cp <= 0xFE4F) ||
         (cp >= 0xFE50 && cp <= 0xFE6B) ||
         (cp >= 0xFF01 && cp <= 0xFF0F) ||     /* ！＂＃... (FF01 = sentence end) */
         (cp >= 0xFF1A && cp <= 0xFF20) ||
         (cp >= 0xFF3B && cp <= 0xFF40) ||
         (cp >= 0xFF5B && cp <= 0xFF65);
}

/**
 * Test whether `cp` is skip-filter noise for this automaton.
 *
 * Hard boundaries (line terminators, and sentence ends unless
 * `CCAC_SKIP_SENTENCE_END` is set) always return false.  ASCII goes
 * through a 128-entry class table; other code points are tested against
 * the enabled built-in ranges, then against `ac->skip_fn`.
 */
CCAC_INLINE bool ccac_skip_cp(const ccac_t *ac, uint32_t cp) {
  /* Per-ASCII skip class.  Function-local so the table is only emitted
     when this header is actually used.  LF (0x0A), VT, FF and CR carry
     no bit: they are hard boundaries. */
  static const uint8_t ascii_skip[128] = {
    /* 0x00 */ CCAC_SKIP_ZERO_WIDTH, CCAC_SKIP_ZERO_WIDTH,
    /* 0x02 */ CCAC_SKIP_ZERO_WIDTH, CCAC_SKIP_ZERO_WIDTH,
    /* 0x04 */ CCAC_SKIP_ZERO_WIDTH, CCAC_SKIP_ZERO_WIDTH,
    /* 0x06 */ CCAC_SKIP_ZERO_WIDTH, CCAC_SKIP_ZERO_WIDTH,
    /* 0x08 */ CCAC_SKIP_ZERO_WIDTH, CCAC_SKIP_SPACE,
    /* 0x0A */ 0, 0, 0, 0,
    /* 0x0E */ CCAC_SKIP_ZERO_WIDTH, CCAC_SKIP_ZERO_WIDTH,
    /* 0x10 */ CCAC_SKIP_ZERO_WIDTH, CCAC_SKIP_ZERO_WIDTH,
    /* 0x12 */ CCAC_SKIP_ZERO_WIDTH, CCAC_SKIP_ZERO_WIDTH,
    /* 0x14 */ CCAC_SKIP_ZERO_WIDTH, CCAC_SKIP_ZERO_WIDTH,
    /* 0x16 */ CCAC_SKIP_ZERO_WIDTH, CCAC_SKIP_ZERO_WIDTH,
    /* 0x18 */ CCAC_SKIP_ZERO_WIDTH, CCAC_SKIP_ZERO_WIDTH,
    /* 0x1A */ CCAC_SKIP_ZERO_WIDTH, CCAC_SKIP_ZERO_WIDTH,
    /* 0x1C */ CCAC_SKIP_ZERO_WIDTH, CCAC_SKIP_ZERO_WIDTH,
    /* 0x1E */ CCAC_SKIP_ZERO_WIDTH, CCAC_SKIP_ZERO_WIDTH,
    /* 0x20 */ CCAC_SKIP_SPACE, CCAC_SKIP_SENTENCE_END,
    /* 0x22 */ CCAC_SKIP_PUNCT_SOFT, CCAC_SKIP_PUNCT_SOFT,
    /* 0x24 */ CCAC_SKIP_SYMBOL, CCAC_SKIP_PUNCT_SOFT,
    /* 0x26 */ CCAC_SKIP_PUNCT_SOFT, CCAC_SKIP_PUNCT_SOFT,
    /* 0x28 */ CCAC_SKIP_PUNCT_SOFT, CCAC_SKIP_PUNCT_SOFT,
    /* 0x2A */ CCAC_SKIP_PUNCT_SOFT, CCAC_SKIP_SYMBOL,
    /* 0x2C */ CCAC_SKIP_PUNCT_SOFT, CCAC_SKIP_PUNCT_SOFT,
    /* 0x2E */ CCAC_SKIP_PUNCT_SOFT, CCAC_SKIP_PUNCT_SOFT,
    /* 0x30 */ 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    /* 0x3A */ CCAC_SKIP_PUNCT_SOFT, CCAC_SKIP_SENTENCE_END,
    /* 0x3C */ CCAC_SKIP_SYMBOL, CCAC_SKIP_SYMBOL,
    /* 0x3E */ CCAC_SKIP_SYMBOL, CCAC_SKIP_SENTENCE_END,
    /* 0x40 */ CCAC_SKIP_PUNCT_SOFT,
    /* 0x41 */ 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    /* 0x51 */ 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    /* 0x5B */ CCAC_SKIP_PUNCT_SOFT, CCAC_SKIP_PUNCT_SOFT,
    /* 0x5D */ CCAC_SKIP_PUNCT_SOFT, CCAC_SKIP_SYMBOL,
    /* 0x5F */ CCAC_SKIP_PUNCT_SOFT, CCAC_SKIP_PUNCT_SOFT,
    /* 0x61 */ 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    /* 0x71 */ 0, 0, 0, 0, 0, 0, 0,
    /* 0x78 */ 0, 0, 0, CCAC_SKIP_PUNCT_SOFT,
    /* 0x7C */ CCAC_SKIP_SYMBOL, CCAC_SKIP_PUNCT_SOFT,
    /* 0x7E */ CCAC_SKIP_PUNCT_SOFT, CCAC_SKIP_ZERO_WIDTH
  };

  if (!ac) return false;
  if (ac->filter == 0 && !ac->skip_fn) return false;
  if (ccac_is_hard_break(ac->filter, cp)) return false;

  if (cp < 128) {
    if (ascii_skip[cp] & ac->filter) return true;
  } else {
    if ((ac->filter & CCAC_SKIP_SPACE) && ccunicode_is_blank(cp))
      return true;
    if ((ac->filter & CCAC_SKIP_ZERO_WIDTH) && ccac_is_zero_width_cp(cp))
      return true;
    if ((ac->filter & CCAC_SKIP_VARIATION) && ccac_is_variation_cp(cp))
      return true;
    if ((ac->filter & CCAC_SKIP_COMBINING) && ccac_is_combining_cp(cp))
      return true;
    if ((ac->filter & CCAC_SKIP_SYMBOL) && ccac_is_symbol_cp(cp))
      return true;
    if ((ac->filter & CCAC_SKIP_PUNCT_SOFT) && ccac_is_soft_punct_cp(cp))
      return true;
  }

  return ac->skip_fn ? ac->skip_fn(cp, ac->skip_user) : false;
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

    /* Filter mode: noise characters are not part of the word — they
       neither add a trie edge nor contribute to `len`. */
    if (ccac_skip_cp(ac, codepoint)) continue;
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
 * This is the normal (strict) entry point.  It is rejected for automata
 * in skip-filter mode; use @ref ccac_build_filter for those instead.
 */
CCAC_INLINE bool ccac_build(ccac_t *ac, const char *words, size_t len,
                            int delimiter) {
  if (!ac || !ac->root) return false;
  if (ac->filter || ac->skip_fn) return false;
  return ccac_build_impl(ac, words, len, delimiter);
}

/**
 * Build from a delimited UTF-8 word list with a skip filter.
 *
 * `filter` is a bitmask of @ref CCAC_SKIP_* classes.  Code points in
 * those classes are removed from each word before insertion, so they
 * neither add a trie edge nor count toward the terminal node's length.
 * Line terminators are always hard boundaries and are never removed;
 * sentence-ending punctuation is hard unless `CCAC_SKIP_SENTENCE_END`
 * is set.  With `CCAC_FILTER_COMMON`, `"草.你.妈"` and `"草你妈"` both
 * normalize to the same dictionary entry.
 *
 * `max_skip` bounds how many *consecutive* skipped code points may be
 * absorbed inside one word during search; a longer run resets the
 * automaton.  Pass `(size_t)-1` for no limit (the classic ignore-space
 * behavior).
 *
 * The filter is part of the automaton configuration: it may only be
 * chosen while the automaton is empty, and a later call with a
 * different `filter`/`max_skip` pair is rejected once words exist.
 *
 * @param ac         initialised, empty automaton
 * @param words      UTF-8 encoded word list
 * @param len        byte length of `words`
 * @param delimiter  single-byte separator (e.g. `'\\n'`, `','`, `'|'`)
 * @param filter     bitmask of @ref CCAC_SKIP_* classes
 * @param max_skip   max consecutive skipped code points, or `(size_t)-1`
 * @return           true on success; false on invalid arguments, mixing
 *                   with a different filter, malformed UTF-8 (unless
 *                   `CCAC_SKIP_INVALID_UTF8`), or allocation error
 */
CCAC_INLINE bool ccac_build_filter(ccac_t *ac, const char *words, size_t len,
                                   int delimiter, uint32_t filter,
                                   size_t max_skip) {
  if (!ac || !ac->root) return false;
  if (ac->filter != filter || ac->max_skip != max_skip) {
    if (ac->size > 0) return false;  /* filter is fixed once words exist */
    ac->filter = filter;
    ac->max_skip = max_skip;
  }
  return ccac_build_impl(ac, words, len, delimiter);
}

/**
 * Build from a delimited UTF-8 word list, ignoring horizontal white space.
 *
 * Convenience wrapper for `ccac_build_filter(..., CCAC_FILTER_SPACE,
 * (size_t)-1)`: horizontal white space (Unicode White_Space minus line
 * terminators, including TAB and U+3000) is removed, so `"hello world"`
 * is stored as `"helloworld"`.  Line terminators are not ignored.
 *
 * Search such an automaton with @ref ccac_match_filter (or plain
 * @ref ccac_match, which forwards automatically).
 */
CCAC_INLINE bool ccac_build_ignore_space(ccac_t *ac, const char *words,
                                         size_t len, int delimiter) {
  return ccac_build_filter(ac, words, len, delimiter,
                           CCAC_FILTER_SPACE, (size_t)-1);
}

/**
 * Add a single word to an already-built automaton.
 *
 * Inserts the word into the trie; fail/output links are rebuilt lazily
 * before the next @ref ccac_match, so consecutive adds only pay for
 * trie insertion.  This is safe to call between @ref ccac_match
 * invocations (but not concurrently with them).
 *
 * Rejected for automata in skip-filter mode; use
 * @ref ccac_add_filter instead.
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
 * Add a single word to a strict (unfiltered) automaton.
 *
 * Rejected for automata in skip-filter mode; use
 * @ref ccac_add_filter instead.
 */
CCAC_INLINE bool ccac_add(ccac_t *ac, const char *word, size_t len,
                          bool *dup) {
  if (!ac || !ac->root) return false;
  if (ac->filter || ac->skip_fn) return false;
  return ccac_add_impl(ac, word, len, dup);
}

/**
 * Add one word using a skip filter.
 *
 * The word is normalized like @ref ccac_build_filter: filtered code
 * points are removed and the terminal node records the normalized byte
 * length.  A word consisting only of filtered characters is a no-op.
 *
 * May only be used on an empty automaton or one already configured with
 * the same `filter`/`max_skip`; mixing with strict @ref ccac_add is
 * rejected.
 */
CCAC_INLINE bool ccac_add_filter(ccac_t *ac, const char *word, size_t len,
                                 bool *dup, uint32_t filter, size_t max_skip) {
  if (!ac || !ac->root) return false;
  if (ac->filter != filter || ac->max_skip != max_skip) {
    if (ac->size > 0) return false;  /* filter is fixed once words exist */
    ac->filter = filter;
    ac->max_skip = max_skip;
  }
  return ccac_add_impl(ac, word, len, dup);
}

/**
 * Add one word, ignoring horizontal white space.
 *
 * Convenience wrapper for `ccac_add_filter(..., CCAC_FILTER_SPACE,
 * (size_t)-1)`.
 */
CCAC_INLINE bool ccac_add_ignore_space(ccac_t *ac, const char *word,
                                       size_t len, bool *dup) {
  return ccac_add_filter(ac, word, len, dup,
                         CCAC_FILTER_SPACE, (size_t)-1);
}

/**
 * Install a custom skip predicate.
 *
 * The predicate is consulted for code points that no `CCAC_SKIP_*`
 * class matched, so callers can extend the noise set.  It must be
 * installed before any word is inserted (the build-time normalization
 * must use the same rule as the scan), i.e. while the automaton is
 * still empty; populate the dictionary with @ref ccac_build_filter /
 * @ref ccac_add_filter afterwards.  Passing `fn == NULL` removes a
 * previous predicate.
 *
 * @param ac    automaton, empty
 * @param fn    predicate, or NULL to clear
 * @param user  opaque pointer forwarded to `fn`
 * @return      true on success, false on NULL/invalid arguments or a
 *              non-empty automaton
 */
CCAC_INLINE bool ccac_set_skip_filter(ccac_t *ac, ccac_skip_fn fn,
                                      void *user) {
  if (!ac || !ac->root) return false;
  if (ac->size > 0) return false;
  ac->skip_fn = fn;
  ac->skip_user = user;
  return true;
}

CCAC_INLINE bool ccac_match_filter(ccac_t *ac, const char *text,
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
  if (ac && (ac->filter || ac->skip_fn))
    return ccac_match_filter(ac, text, len, matches, nmatch);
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
 * Search `text` with the automaton's skip filter.
 *
 * Requires an automaton configured by @ref ccac_build_filter /
 * @ref ccac_add_filter (or one of the ignore-space wrappers).  Code
 * points in the enabled @ref CCAC_SKIP_* classes are skipped without
 * advancing the automaton, so `"草.你.妈"` matches the normalized
 * dictionary word `"草你妈"` under `CCAC_FILTER_COMMON`.
 *
 * Line terminators are always hard boundaries: they reset the automaton
 * and can never be crossed.  Sentence-ending punctuation behaves the
 * same unless `CCAC_SKIP_SENTENCE_END` is set.  After more than
 * `max_skip` consecutive skipped code points the automaton is reset, so
 * `"草......你妈"` does not match with a small `max_skip`.
 *
 * Offsets refer to the original `text`: `s` is the first byte of the
 * first non-skipped character, `e` is one past the last byte of the
 * last non-skipped character, so `e - s` may include interior noise.
 * Memory use is O(longest word): a ring buffer maps each normalized
 * byte back to its original offset, giving O(1) start lookups.
 *
 * Malformed UTF-8 follows the same policy as @ref ccac_match.
 *
 * @param ac       automaton in skip-filter mode
 * @param text     UTF-8 encoded text to scan
 * @param len      byte length of `text`
 * @param matches  output buffer, or NULL for existence-only check
 * @param nmatch   [in] capacity of `matches`  [out] matches written
 * @return         true on success, false on invalid arguments, malformed
 *                 UTF-8, allocation failure, or a strict (unfiltered)
 *                 automaton
 */
CCAC_INLINE bool ccac_match_filter(ccac_t *ac, const char *text,
                                   size_t len, ccac_match_t *matches,
                                   int *nmatch) {
  if (!ac || !ac->root || !text || !nmatch || *nmatch < 0) return false;
  if (ac->filter == 0 && !ac->skip_fn) return false;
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
  size_t logical = 0;  /* normalized (non-skipped) bytes consumed */
  size_t run = 0;      /* consecutive skipped code points */

  while (byte_pos < len) {
    uint32_t codepoint;
    size_t rem = len - byte_pos;
    int n = ccunicode_to_codepoint(text + byte_pos,
                                   rem > 4 ? 4 : rem, &codepoint);
    if (n <= 0) {
#ifdef CCAC_SKIP_INVALID_UTF8
      /* Break the character stream: reset state and skip one byte. */
      cur = ac->root;
      run = 0;
      byte_pos++;
      continue;
#else
      free(ring);
      *nmatch = 0;
      return false;
#endif
    }

    if (ccac_is_hard_break(ac->filter, codepoint)) {
      cur = ac->root;   /* a hard boundary can never be crossed */
      run = 0;
      byte_pos += (size_t)n;
      continue;
    }

    if (ccac_skip_cp(ac, codepoint)) {
      /* Too much noise in a row: the dictionary word cannot span it. */
      if (ac->max_skip != (size_t)-1 && ++run > ac->max_skip)
        cur = ac->root;
      byte_pos += (size_t)n;
      continue;
    }
    run = 0;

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

/**
 * Search `text`, ignoring horizontal white space.
 *
 * Backwards-compatible alias for an automaton built with
 * @ref ccac_build_ignore_space / @ref ccac_add_ignore_space.  Plain
 * @ref ccac_match forwards automatically for such automata.
 *
 * @param ac       automaton in ignore-space mode
 * @param text     UTF-8 encoded text to scan
 * @param len      byte length of `text`
 * @param matches  output buffer, or NULL for existence-only check
 * @param nmatch   [in] capacity of `matches`  [out] matches written
 * @return         true on success, false on invalid arguments, malformed
 *                 UTF-8, allocation failure, or an automaton whose
 *                 filter is not exactly `CCAC_FILTER_SPACE`
 */
CCAC_INLINE bool ccac_match_ignore_space(ccac_t *ac, const char *text,
                                         size_t len, ccac_match_t *matches,
                                         int *nmatch) {
  if (!ac || ac->filter != CCAC_FILTER_SPACE) return false;
  return ccac_match_filter(ac, text, len, matches, nmatch);
}

CCAC_INLINE bool ccac_exists(ccac_t *ac, const char *s, size_t len) {
  int nmatchs = 2; ccac_match_t matchs[2];
  return ccac_match(ac, s, len, matchs, &nmatchs) && nmatchs > 0;
}

#ifdef __cplusplus
}
#endif

#endif /* CCAC_H */
