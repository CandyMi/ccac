/*
**  Test suite for ccac skip-filter matching
**  Build:  cc -std=c99 -Wall -Wextra -I.. -o test_ccac_filter test_ccac_filter.c
*/
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <stdbool.h>

#include "../ccac.h"

/* ── test harness ─────────────────────────────────────────────────────── */
static int passed, failed;
#define TEST(name) static void test_##name(void)
#define ASSERT(cond) do { \
  if (!(cond)) { printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); failed++; } \
  else passed++; \
} while(0)
#define RUN(name) do { printf("  %s\n", #name); test_##name(); } while(0)

/* ── helpers ──────────────────────────────────────────────────────────── */

/* Test mode (matches == NULL): true if the text contains any word. */
static bool has_match(ccac_t *ac, const char *text) {
  int n = 1;
  ccac_match(ac, text, strlen(text), NULL, &n);
  return n > 0;
}

/* Record mode: returns the number of hits. */
static int count_matches(ccac_t *ac, const char *text, ccac_match_t *m,
                         int cap) {
  int n = cap;
  ccac_match(ac, text, strlen(text), m, &n);
  return n;
}

static bool skip_letter_x(uint32_t cp, void *user) {
  (void)user;
  return cp == 'x';
}

/* ════════════════════════════════════════════════════════════════════════
**  Tests
** ════════════════════════════════════════════════════════════════════════ */

/* ── backwards compatibility ──────────────────────────────────────────── */

TEST(space_filter_matches_ignore_space) {
  ccac_t ac; ccac_init(&ac);
  ASSERT(ccac_build_filter(&ac, "hello world\n", 12, '\n',
                           CCAC_FILTER_SPACE, (size_t)-1));
  ASSERT(has_match(&ac, "he llo   world"));

  /* the legacy wrapper is exactly CCAC_FILTER_SPACE */
  ccac_match_t m[4]; int n = 4;
  ASSERT(ccac_match_ignore_space(&ac, "hello world", 11, m, &n));
  ASSERT(n == 1);
  ccac_destroy(&ac);
}

TEST(space_filter_rejects_other_filters) {
  ccac_t ac; ccac_init(&ac);
  ASSERT(ccac_build_filter(&ac, "a\n", 2, '\n', CCAC_FILTER_COMMON, 5));
  ccac_match_t m[1]; int n = 1;
  ASSERT(!ccac_match_ignore_space(&ac, "a", 1, m, &n));
  ASSERT(!ccac_build(&ac, "b\n", 2, '\n'));
  ASSERT(!ccac_add(&ac, "b", 1, NULL));
  ccac_destroy(&ac);
}

TEST(space_filter_keeps_line_terminator_boundary) {
  ccac_t ac; ccac_init(&ac);
  ASSERT(ccac_build_filter(&ac, "ab\n", 3, '\n',
                           CCAC_FILTER_SPACE, (size_t)-1));
  ASSERT(!has_match(&ac, "a\nb"));
  ccac_destroy(&ac);
}

/* ── soft punctuation ─────────────────────────────────────────────────── */

TEST(soft_punct_dot) {
  ccac_t ac; ccac_init(&ac);
  ASSERT(ccac_build_filter(&ac, "草你妈\n", 10, '\n',
                           CCAC_FILTER_COMMON, 5));
  ASSERT(has_match(&ac, "草.你.妈"));
  ASSERT(has_match(&ac, "草你妈"));
  ASSERT(has_match(&ac, "草*你*妈"));
  ASSERT(has_match(&ac, "草_你_妈"));
  ASSERT(has_match(&ac, "草-你-妈"));
  ASSERT(has_match(&ac, "草|你|妈"));
  ASSERT(has_match(&ac, "草 你 妈"));
  ccac_destroy(&ac);
}

TEST(soft_punct_fullwidth) {
  ccac_t ac; ccac_init(&ac);
  ASSERT(ccac_build_filter(&ac, "草你妈\n", 10, '\n',
                           CCAC_FILTER_COMMON, 5));
  ASSERT(has_match(&ac, "草，你，妈"));
  ASSERT(has_match(&ac, "草、你、妈"));
  ASSERT(has_match(&ac, "草～你～妈"));
  ccac_destroy(&ac);
}

/* ── invisible characters ─────────────────────────────────────────────── */

TEST(zero_width_chars) {
  ccac_t ac; ccac_init(&ac);
  ASSERT(ccac_build_filter(&ac, "草你妈\n", 10, '\n',
                           CCAC_FILTER_COMMON, 5));
  ASSERT(has_match(&ac, "草\xE2\x80\x8B你\xE2\x80\x8B妈")); /* ZWSP */
  ASSERT(has_match(&ac, "草\xE2\x80\x8C你\xE2\x80\x8D妈")); /* ZWNJ ZWJ */
  ASSERT(has_match(&ac, "草\xEF\xBB\xBF你\xEF\xBB\xBF妈")); /* BOM */
  ccac_destroy(&ac);
}

TEST(variation_selectors) {
  ccac_t ac; ccac_init(&ac);
  ASSERT(ccac_build_filter(&ac, "草你妈\n", 10, '\n',
                           CCAC_FILTER_COMMON, 5));
  ASSERT(has_match(&ac, "草\xEF\xB8\x8F你\xEF\xB8\x8F妈")); /* U+FE0F */
  ccac_destroy(&ac);
}

TEST(combining_marks) {
  ccac_t ac; ccac_init(&ac);
  ASSERT(ccac_build_filter(&ac, "草你妈\n", 10, '\n',
                           CCAC_FILTER_COMMON, 5));
  ASSERT(has_match(&ac, "草\xCC\x81你\xCC\x81妈")); /* U+0301 */
  ccac_destroy(&ac);
}

TEST(emoji_symbols) {
  ccac_t ac; ccac_init(&ac);
  ASSERT(ccac_build_filter(&ac, "草你妈\n", 10, '\n',
                           CCAC_FILTER_COMMON, 5));
  ASSERT(has_match(&ac, "草\xF0\x9F\x98\x8A你\xF0\x9F\x98\x8A妈")); /* 😊 */
  ASSERT(has_match(&ac, "草\xE2\x98\x85你\xE2\x98\x85妈"));         /* ★ */
  ccac_destroy(&ac);
}

/* ── hard boundaries ──────────────────────────────────────────────────── */

TEST(sentence_end_is_hard_by_default) {
  ccac_t ac; ccac_init(&ac);
  ASSERT(ccac_build_filter(&ac, "草你妈\n", 10, '\n',
                           CCAC_FILTER_COMMON, 5));
  ASSERT(!has_match(&ac, "草。你妈"));
  ASSERT(!has_match(&ac, "草！你妈"));
  ASSERT(!has_match(&ac, "草?你妈"));
  ASSERT(!has_match(&ac, "草;你妈"));
  ccac_destroy(&ac);
}

TEST(sentence_end_aggressive_mode) {
  ccac_t ac; ccac_init(&ac);
  ASSERT(ccac_build_filter(&ac, "草你妈\n", 10, '\n',
                           CCAC_FILTER_AGGRESSIVE, 5));
  ASSERT(has_match(&ac, "草。你妈"));
  ASSERT(has_match(&ac, "草！你妈"));
  ASSERT(has_match(&ac, "草?你妈"));
  ccac_destroy(&ac);
}

TEST(newline_is_always_hard) {
  ccac_t ac; ccac_init(&ac);
  ASSERT(ccac_build_filter(&ac, "草你妈\n", 10, '\n',
                           CCAC_FILTER_AGGRESSIVE, (size_t)-1));
  ASSERT(!has_match(&ac, "草\n你妈"));
  ASSERT(!has_match(&ac, "草\r你妈"));
  ccac_destroy(&ac);
}

TEST(hard_break_restarts_matching) {
  ccac_t ac; ccac_init(&ac);
  /* both "草你妈" and "你妈" are in the dictionary */
  ASSERT(ccac_build_filter(&ac, "草你妈\n你妈\n", 17, '\n',
                           CCAC_FILTER_COMMON, 5));
  ccac_match_t m[4];
  ASSERT(count_matches(&ac, "草。你妈", m, 4) == 1);
  ASSERT(m[0].s == 6 && m[0].e == 12);  /* 你妈, not 草你妈 */
  ccac_destroy(&ac);
}

/* ── max_skip ─────────────────────────────────────────────────────────── */

TEST(max_skip_limit) {
  ccac_t ac; ccac_init(&ac);
  ASSERT(ccac_build_filter(&ac, "草你妈\n", 10, '\n',
                           CCAC_FILTER_COMMON, 4));
  ASSERT(!has_match(&ac, "草.....你妈"));  /* 5 > 4 */
  ASSERT(has_match(&ac, "草....你妈"));    /* 4 == 4 */
  ccac_destroy(&ac);

  ccac_t ac2; ccac_init(&ac2);
  ASSERT(ccac_build_filter(&ac2, "草你妈\n", 10, '\n',
                           CCAC_FILTER_COMMON, 5));
  ASSERT(has_match(&ac2, "草.....你妈"));
  ASSERT(!has_match(&ac2, "草......你妈"));
  ccac_destroy(&ac2);
}

TEST(max_skip_zero) {
  ccac_t ac; ccac_init(&ac);
  ASSERT(ccac_build_filter(&ac, "草你妈\n", 10, '\n',
                           CCAC_FILTER_COMMON, 0));
  ASSERT(!has_match(&ac, "草.你妈"));
  ASSERT(has_match(&ac, "草你妈"));
  ccac_destroy(&ac);
}

/* ── offsets ──────────────────────────────────────────────────────────── */

TEST(offsets_cover_noise) {
  ccac_t ac; ccac_init(&ac);
  ASSERT(ccac_build_filter(&ac, "草你妈\n", 10, '\n',
                           CCAC_FILTER_COMMON, 5));
  ccac_match_t m[2];
  ASSERT(count_matches(&ac, "xx草.你.妈yy", m, 2) == 1);
  ASSERT(m[0].s == 2 && m[0].e == 13);  /* 草 covers 3 + 1 + 3 + 1 + 3 */
  ccac_destroy(&ac);
}

TEST(dict_is_normalized) {
  ccac_t ac; ccac_init(&ac);
  ASSERT(ccac_build_filter(&ac, "草.你.妈\n", 12, '\n',
                           CCAC_FILTER_COMMON, 5));
  ASSERT(has_match(&ac, "草你妈"));
  ASSERT(has_match(&ac, "草 你 妈"));
  ccac_destroy(&ac);
}

/* ── add / configuration ──────────────────────────────────────────────── */

TEST(add_filter_word) {
  ccac_t ac; ccac_init(&ac);
  ASSERT(ccac_add_filter(&ac, "草.你.妈", 11, NULL,
                         CCAC_FILTER_COMMON, 5));
  ASSERT(ac.size == 1);
  ASSERT(has_match(&ac, "草你妈"));
  ccac_destroy(&ac);
}

TEST(mixing_filters_rejected) {
  ccac_t ac; ccac_init(&ac);
  ASSERT(ccac_build_filter(&ac, "a\n", 2, '\n', CCAC_FILTER_COMMON, 5));
  ASSERT(!ccac_build_filter(&ac, "b\n", 2, '\n', CCAC_FILTER_SPACE, 5));
  ASSERT(!ccac_build_filter(&ac, "b\n", 2, '\n', CCAC_FILTER_COMMON, 4));
  ASSERT(!ccac_add_filter(&ac, "b", 1, NULL, CCAC_FILTER_SPACE, 5));
  ccac_destroy(&ac);
}

TEST(custom_skip_predicate) {
  ccac_t ac; ccac_init(&ac);
  ASSERT(ccac_set_skip_filter(&ac, skip_letter_x, NULL));
  ASSERT(ccac_build_filter(&ac, "ab\n", 3, '\n', 0, 5));
  ASSERT(has_match(&ac, "axb"));
  ASSERT(!has_match(&ac, "a.b"));  /* filter is 0: dot is not noise */
  ccac_destroy(&ac);
}

TEST(custom_skip_predicate_requires_empty) {
  ccac_t ac; ccac_init(&ac);
  ASSERT(ccac_build_filter(&ac, "a\n", 2, '\n', CCAC_FILTER_COMMON, 5));
  ASSERT(!ccac_set_skip_filter(&ac, skip_letter_x, NULL));
  ccac_destroy(&ac);
}

/* ── modes & safety ───────────────────────────────────────────────────── */

TEST(test_mode_reports_presence) {
  ccac_t ac; ccac_init(&ac);
  ASSERT(ccac_build_filter(&ac, "草你妈\n", 10, '\n',
                           CCAC_FILTER_COMMON, 5));
  int n = 0;
  ASSERT(ccac_match(&ac, "草.你.妈", strlen("草.你.妈"), NULL, &n));
  ASSERT(n == 1);
  ASSERT(ccac_match(&ac, "没关系", strlen("没关系"), NULL, &n));
  ASSERT(n == 0);
  ccac_destroy(&ac);
}

TEST(strict_mode_unaffected) {
  ccac_t ac; ccac_init(&ac);
  ASSERT(ccac_build(&ac, "草你妈\n", 10, '\n'));
  ASSERT(!has_match(&ac, "草.你.妈"));
  ASSERT(has_match(&ac, "草你妈"));
  ccac_destroy(&ac);
}

TEST(null_safety) {
  ccac_match_t m[1]; int n = 1;
  ASSERT(!ccac_match_filter(NULL, "x", 1, m, &n));
  ASSERT(!ccac_build_filter(NULL, "x", 1, '\n', 0, 0));
  ASSERT(!ccac_add_filter(NULL, "x", 1, NULL, 0, 0));
  ASSERT(!ccac_set_skip_filter(NULL, skip_letter_x, NULL));

  ccac_t ac; ccac_init(&ac);
  ASSERT(!ccac_match_filter(&ac, NULL, 0, m, &n));
  ASSERT(!ccac_match_filter(&ac, "x", 1, m, NULL));
  ccac_destroy(&ac);
}

TEST(invalid_utf8_rejected) {
  ccac_t ac; ccac_init(&ac);
  ASSERT(ccac_build_filter(&ac, "hello\n", 6, '\n',
                           CCAC_FILTER_COMMON, 5));
  const char bad[] = "h\xFF" "ello";
  ccac_match_t m[2]; int n = 2;
  ASSERT(!ccac_match_filter(&ac, bad, sizeof(bad) - 1, m, &n));
  ASSERT(n == 0);
  ccac_destroy(&ac);
}

/* ── main ─────────────────────────────────────────────────────────────── */

int main(void) {
  printf("ccac skip-filter tests\n");

  RUN(space_filter_matches_ignore_space);
  RUN(space_filter_rejects_other_filters);
  RUN(space_filter_keeps_line_terminator_boundary);

  RUN(soft_punct_dot);
  RUN(soft_punct_fullwidth);

  RUN(zero_width_chars);
  RUN(variation_selectors);
  RUN(combining_marks);
  RUN(emoji_symbols);

  RUN(sentence_end_is_hard_by_default);
  RUN(sentence_end_aggressive_mode);
  RUN(newline_is_always_hard);
  RUN(hard_break_restarts_matching);

  RUN(max_skip_limit);
  RUN(max_skip_zero);

  RUN(offsets_cover_noise);
  RUN(dict_is_normalized);

  RUN(add_filter_word);
  RUN(mixing_filters_rejected);
  RUN(custom_skip_predicate);
  RUN(custom_skip_predicate_requires_empty);

  RUN(test_mode_reports_presence);
  RUN(strict_mode_unaffected);
  RUN(null_safety);
  RUN(invalid_utf8_rejected);

  printf("\n%d passed, %d failed\n", passed, failed);
  return failed ? 1 : 0;
}
