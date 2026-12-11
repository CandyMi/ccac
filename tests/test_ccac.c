/*
**  Test suite for ccac (Aho-Corasick automaton)
**  Build:  cc -std=c99 -Wall -Wextra -I.. -o test_ccac test_ccac.c && ./test_ccac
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

/* ── helper ───────────────────────────────────────────────────────────── */
static bool has_match(ccac_t *ac, const char *text, size_t len) {
  int n = 0;
  ccac_match(ac, text, len, NULL, &n);
  return n > 0;
}

/* ════════════════════════════════════════════════════════════════════════
**  Tests
** ════════════════════════════════════════════════════════════════════════ */

/* ── lifecycle ────────────────────────────────────────────────────────── */

TEST(init_destroy) {
  ccac_t ac;
  ASSERT(ccac_init(&ac));
  ASSERT(ac.size == 0);
  ASSERT(ac.root != NULL);
  ccac_destroy(&ac);
}

TEST(init_null) {
  ASSERT(!ccac_init(NULL));
}

TEST(destroy_null) {
  ccac_destroy(NULL); /* must not crash */
}

/* ── build ────────────────────────────────────────────────────────────── */

TEST(build_empty) {
  ccac_t ac; ccac_init(&ac);
  ASSERT(ccac_build(&ac, "", 0, '\n'));
  ASSERT(ac.size == 0);
  ccac_destroy(&ac);
}

TEST(build_empty_segments) {
  ccac_t ac; ccac_init(&ac);
  ASSERT(ccac_build(&ac, "\n\n\n", 3, '\n'));
  ASSERT(ac.size == 0);
  ccac_destroy(&ac);
}

TEST(build_single_word) {
  ccac_t ac; ccac_init(&ac);
  ASSERT(ccac_build(&ac, "hello", 5, '\n'));
  ASSERT(ac.size == 1);
  ccac_destroy(&ac);
}

TEST(build_duplicate_words) {
  ccac_t ac; ccac_init(&ac);
  ASSERT(ccac_build(&ac, "abc\nabc\nabc\n", 11, '\n'));
  ASSERT(ac.size == 1);  /* duplicates not counted */
  ccac_destroy(&ac);
}

TEST(build_comma_delim) {
  ccac_t ac; ccac_init(&ac);
  ASSERT(ccac_build(&ac, "a,b,c", 5, ','));
  ASSERT(ac.size == 3);
  ccac_destroy(&ac);
}

TEST(build_pipe_delim) {
  ccac_t ac; ccac_init(&ac);
  ASSERT(ccac_build(&ac, "foo|bar|baz", 11, '|'));
  ASSERT(ac.size == 3);
  ccac_destroy(&ac);
}

/* ── find: basic ──────────────────────────────────────────────────────── */

TEST(find_empty_text) {
  ccac_t ac; ccac_init(&ac);
  ccac_build(&ac, "hello\nworld\n", 12, '\n');
  ASSERT(!has_match(&ac, "", 0));
  ccac_destroy(&ac);
}

TEST(find_no_match) {
  ccac_t ac; ccac_init(&ac);
  ccac_build(&ac, "hello\nworld\n", 12, '\n');
  ASSERT(!has_match(&ac, "xyz", 3));
  ccac_destroy(&ac);
}

TEST(find_exact_single) {
  ccac_t ac; ccac_init(&ac);
  ccac_build(&ac, "hello\n", 6, '\n');
  const char *t = "hello";
  ccac_match_t m[4]; int n = 4;
  ccac_match(&ac, t, strlen(t), m, &n);
  ASSERT(n == 1);
  ASSERT(m[0].s == 0 && m[0].e == 5);
  ASSERT(memcmp(t + m[0].s, "hello", 5) == 0);
  ccac_destroy(&ac);
}

TEST(find_multiple_non_overlapping) {
  ccac_t ac; ccac_init(&ac);
  ccac_build(&ac, "ab\ncd\n", 6, '\n');
  const char *t = "abXcd";
  ccac_match_t m[4]; int n = 4;
  ccac_match(&ac, t, strlen(t), m, &n);
  ASSERT(n == 2);
  ccac_destroy(&ac);
}

/* ── find: overlapping / fail-chain ───────────────────────────────────── */

TEST(find_overlapping) {
  ccac_t ac; ccac_init(&ac);
  ccac_build(&ac, "ab\nbc\n", 6, '\n');
  const char *t = "abc";
  ccac_match_t m[4]; int n = 4;
  ccac_match(&ac, t, strlen(t), m, &n);
  ASSERT(n == 2);  /* "ab" at [0,2), "bc" at [1,3) */
  int found_ab = 0, found_bc = 0;
  for (int i = 0; i < n; i++) {
    if (m[i].s == 0 && m[i].e == 2) found_ab = 1;
    if (m[i].s == 1 && m[i].e == 3) found_bc = 1;
  }
  ASSERT(found_ab);
  ASSERT(found_bc);
  ccac_destroy(&ac);
}

TEST(find_fail_chain) {
  /* classic: "ushers" with {"he","she","his","hers"} */
  ccac_t ac; ccac_init(&ac);
  ccac_build(&ac, "he\nshe\nhis\nhers\n", 16, '\n');
  const char *t = "ushers";
  ccac_match_t m[8]; int n = 8;
  ccac_match(&ac, t, strlen(t), m, &n);
  /* expect: she[1,4), he[2,4), hers[2,6) */
  ASSERT(n == 3);
  int found_she = 0, found_he = 0, found_hers = 0;
  for (int i = 0; i < n; i++) {
    if (m[i].s == 1 && m[i].e == 4) found_she = 1;
    if (m[i].s == 2 && m[i].e == 4) found_he = 1;
    if (m[i].s == 2 && m[i].e == 6) found_hers = 1;
  }
  ASSERT(found_she && found_he && found_hers);
  ccac_destroy(&ac);
}

/* ── find: nmatch truncation ──────────────────────────────────────────── */

TEST(find_truncation) {
  ccac_t ac; ccac_init(&ac);
  ccac_build(&ac, "a\nb\nc\nd\ne\n", 10, '\n');
  const char *t = "abcde";
  ccac_match_t m[3]; int n = 3;  /* only room for 3 */
  ccac_match(&ac, t, strlen(t), m, &n);
  ASSERT(n == 3);  /* truncated */
  ccac_destroy(&ac);
}

TEST(find_test_mode) {
  ccac_t ac; ccac_init(&ac);
  ccac_build(&ac, "hello\nworld\n", 12, '\n');
  /* test mode: NULL matches → existence check */
  int n = 0;
  ccac_match(&ac, "hello world", 11, NULL, &n);
  ASSERT(n == 1);  /* found at least one */
  n = 0;
  ccac_match(&ac, "xyz", 3, NULL, &n);
  ASSERT(n == 0);  /* nothing found */
  ccac_destroy(&ac);
}

/* ── UTF-8 / Chinese ──────────────────────────────────────────────────── */

TEST(utf8_chinese_single) {
  ccac_t ac; ccac_init(&ac);
  const char *d = "测试\n";
  ccac_build(&ac, d, strlen(d), '\n');
  const char *t = "这是一个测试文本";
  ccac_match_t m[4]; int n = 4;
  ccac_match(&ac, t, strlen(t), m, &n);
  ASSERT(n == 1);
  ASSERT(memcmp(t + m[0].s, "测试", (size_t)(m[0].e - m[0].s)) == 0);
  ccac_destroy(&ac);
}

TEST(utf8_chinese_multiple) {
  ccac_t ac; ccac_init(&ac);
  const char *d = "敏感\n词汇\n过滤\n";
  ccac_build(&ac, d, strlen(d), '\n');
  const char *t = "这是敏感词汇需要过滤处理";
  ccac_match_t m[8]; int n = 8;
  ccac_match(&ac, t, strlen(t), m, &n);
  ASSERT(n == 3);
  ccac_destroy(&ac);
}

TEST(utf8_chinese_overlap) {
  /* "中国人" and "中国" overlapping */
  ccac_t ac; ccac_init(&ac);
  const char *d = "中国\n中国人\n";
  ccac_build(&ac, d, strlen(d), '\n');
  const char *t = "我是中国人";
  ccac_match_t m[8]; int n = 8;
  ccac_match(&ac, t, strlen(t), m, &n);
  ASSERT(n == 2);  /* 中国 + 中国人 both found */
  ccac_destroy(&ac);
}

/* ── null / edge ──────────────────────────────────────────────────────── */

TEST(build_null) {
  ccac_t ac; ccac_init(&ac);
  ASSERT(!ccac_build(&ac, NULL, 10, '\n'));
  ASSERT(!ccac_build(NULL, "x", 1, '\n'));
  /* ac still valid after failed build */
  ccac_destroy(&ac);
}

TEST(find_null) {
  ccac_t ac; ccac_init(&ac);
  ccac_build(&ac, "hello\n", 6, '\n');
  int n = 10;
  ASSERT(!ccac_match(NULL, "hello", 5, NULL, &n));
  ASSERT(!ccac_match(&ac, NULL, 5, NULL, &n));
  ASSERT(!ccac_match(&ac, "hello", 5, NULL, NULL));
  ccac_destroy(&ac);
}

/* ── single-character words ───────────────────────────────────────────── */

TEST(single_char) {
  ccac_t ac; ccac_init(&ac);
  ccac_build(&ac, "a\nb\nc\n", 6, '\n');
  ASSERT(has_match(&ac, "abc", 3));
  ASSERT(has_match(&ac, "a b c", 5));
  ccac_destroy(&ac);
}

/* ── repeated pattern ─────────────────────────────────────────────────── */

TEST(repeated_pattern) {
  ccac_t ac; ccac_init(&ac);
  ccac_build(&ac, "ab\n", 3, '\n');
  const char *t = "abababab";
  ccac_match_t m[8]; int n = 8;
  ccac_match(&ac, t, strlen(t), m, &n);
  ASSERT(n == 4);
  for (int i = 0; i < n; i++)
    ASSERT(m[i].e - m[i].s == 2);
  ccac_destroy(&ac);
}

/* ── output links & incremental add ───────────────────────────────────── */

TEST(output_link_order) {
  ccac_t ac; ccac_init(&ac);
  ccac_build(&ac, "he\nshe\ne\n", 9, '\n');
  const char *t = "she";
  ccac_match_t m[8]; int n = 8;
  ASSERT(ccac_match(&ac, t, 3, m, &n));
  ASSERT(n == 3);
  ASSERT(m[0].s == 0 && m[0].e == 3);  /* she */
  ASSERT(m[1].s == 1 && m[1].e == 3);  /* he  */
  ASSERT(m[2].s == 2 && m[2].e == 3);  /* e   */
  ccac_destroy(&ac);
}

TEST(add_suffix_after_longer) {
  ccac_t ac; ccac_init(&ac);
  ASSERT(ccac_add(&ac, "he", 2, NULL));
  ASSERT(ccac_add(&ac, "e", 1, NULL));
  ccac_match_t m[8]; int n = 8;
  ASSERT(ccac_match(&ac, "he", 2, m, &n));
  ASSERT(n == 2);  /* "he" and its newly added suffix "e" */
  ASSERT(m[0].s == 0 && m[0].e == 2);
  ASSERT(m[1].s == 1 && m[1].e == 2);
  ccac_destroy(&ac);
}

TEST(add_new_path) {
  ccac_t ac; ccac_init(&ac);
  ASSERT(ccac_add(&ac, "he", 2, NULL));
  ASSERT(ccac_add(&ac, "she", 3, NULL));
  ccac_match_t m[8]; int n = 8;
  ASSERT(ccac_match(&ac, "she", 3, m, &n));
  ASSERT(n == 2);
  ASSERT(m[0].s == 0 && m[0].e == 3);
  ASSERT(m[1].s == 1 && m[1].e == 3);
  ccac_destroy(&ac);
}

TEST(build_appends) {
  ccac_t ac; ccac_init(&ac);
  ASSERT(ccac_build(&ac, "aaa\nbbb\n", 8, '\n'));
  ASSERT(ac.size == 2);
  ASSERT(ccac_build(&ac, "ccc\n", 4, '\n'));
  ASSERT(ac.size == 3);  /* build appends, it does not reset */
  ASSERT(has_match(&ac, "aaa", 3));
  ASSERT(has_match(&ac, "ccc", 3));
  ccac_destroy(&ac);
}

TEST(deep_chain_single_match) {
  enum { N = 4096 };
  static char word[N + 1];
  memset(word, 'a', N);
  word[N] = '\0';

  ccac_t ac; ccac_init(&ac);
  ASSERT(ccac_add(&ac, word, N, NULL));
  ccac_match_t m[4]; int n = 4;
  ASSERT(ccac_match(&ac, word, N, m, &n));
  ASSERT(n == 1);
  ASSERT(m[0].s == 0 && m[0].e == N);
  ccac_destroy(&ac);
}

/* ── invalid UTF-8 ────────────────────────────────────────────────────── */

TEST(invalid_utf8_text) {
  ccac_t ac; ccac_init(&ac);
  ccac_build(&ac, "hello\n", 6, '\n');
  ccac_match_t m[4]; int n = 4;
  ASSERT(!ccac_match(&ac, "xx\xFFhello", 8, m, &n));
  ASSERT(n == 0);
  ccac_destroy(&ac);
}

TEST(invalid_utf8_dict) {
  ccac_t ac; ccac_init(&ac);
  ASSERT(ccac_build(&ac, "hello\n", 6, '\n'));
  ASSERT(ac.size == 1);

  const char bad[] = "\xFFzz\nabc\n";
  ASSERT(!ccac_build(&ac, bad, sizeof(bad) - 1, '\n'));
  ASSERT(ac.size == 1);              /* atomic: nothing inserted */
  ASSERT(has_match(&ac, "hello", 5)); /* old dictionary intact */
  ASSERT(!has_match(&ac, "abc", 3));
  ccac_destroy(&ac);
}

TEST(invalid_utf8_add) {
  ccac_t ac; ccac_init(&ac);
  ccac_build(&ac, "hello\n", 6, '\n');
  bool dup = true;
  ASSERT(!ccac_add(&ac, "\xFF", 1, &dup));
  ASSERT(!dup);
  ASSERT(ac.size == 1);
  ccac_destroy(&ac);
}

/* ── ignore-space mode ────────────────────────────────────────────────── */

TEST(ignore_space_basic) {
  ccac_t ac; ccac_init(&ac);
  ASSERT(ccac_build_ignore_space(&ac, "hello world\n", 12, '\n'));
  const char *t = "he llo   world";
  ccac_match_t m[4]; int n = 4;
  ASSERT(ccac_match_ignore_space(&ac, t, strlen(t), m, &n));
  ASSERT(n == 1);
  ASSERT(m[0].s == 0 && m[0].e == strlen(t));
  ccac_destroy(&ac);
}

TEST(ignore_space_unicode_blank) {
  ccac_t ac; ccac_init(&ac);
  ASSERT(ccac_build_ignore_space(&ac, "你好\n", 7, '\n'));
  const char *t = "你　好";  /* U+3000 IDEOGRAPHIC SPACE */
  ccac_match_t m[4]; int n = 4;
  ASSERT(ccac_match_ignore_space(&ac, t, strlen(t), m, &n));
  ASSERT(n == 1 && m[0].s == 0 && m[0].e == strlen(t));
  ccac_destroy(&ac);
}

TEST(ignore_space_newline_is_boundary) {
  ccac_t ac; ccac_init(&ac);
  ASSERT(ccac_build_ignore_space(&ac, "hello\n", 6, '\n'));
  ccac_match_t m[4]; int n = 4;
  ASSERT(ccac_match_ignore_space(&ac, "he\nllo", 6, m, &n));
  ASSERT(n == 0);
  ccac_destroy(&ac);
}

TEST(ignore_space_output_chain) {
  ccac_t ac; ccac_init(&ac);
  ASSERT(ccac_build_ignore_space(&ac, "he\ne\n", 5, '\n'));
  ccac_match_t m[8]; int n = 8;
  ASSERT(ccac_match_ignore_space(&ac, "h e", 3, m, &n));
  ASSERT(n == 2);
  ASSERT(m[0].s == 0 && m[0].e == 3);
  ASSERT(m[1].s == 2 && m[1].e == 3);
  ccac_destroy(&ac);
}

TEST(ignore_space_test_mode_and_forward) {
  ccac_t ac; ccac_init(&ac);
  ASSERT(ccac_build_ignore_space(&ac, "hello\n", 6, '\n'));

  int n = 0;
  ASSERT(ccac_match_ignore_space(&ac, "h e l l o", 9, NULL, &n));
  ASSERT(n == 1);

  ccac_match_t m[4]; n = 4;
  ASSERT(ccac_match(&ac, "h e l l o", 9, m, &n));  /* forwards */
  ASSERT(n == 1 && m[0].s == 0 && m[0].e == 9);
  ccac_destroy(&ac);
}

TEST(ignore_space_mixing_rejected) {
  ccac_t ac; ccac_init(&ac);
  ASSERT(ccac_build(&ac, "abc\n", 4, '\n'));
  ASSERT(!ccac_build_ignore_space(&ac, "x y\n", 5, '\n'));
  ASSERT(ac.size == 1);
  ccac_destroy(&ac);
}

TEST(ignore_space_add) {
  ccac_t ac; ccac_init(&ac);
  ASSERT(ccac_build_ignore_space(&ac, "abc\n", 4, '\n'));
  ASSERT(!ccac_add(&ac, "d", 1, NULL));
  ASSERT(ccac_add_ignore_space(&ac, "x y", 3, NULL));
  ASSERT(ac.size == 2);

  ccac_match_t m[4]; int n = 4;
  ASSERT(ccac_match_ignore_space(&ac, "a b c x y", 9, m, &n));
  ASSERT(n == 2);
  ASSERT(m[0].s == 0 && m[0].e == 5);
  ASSERT(m[1].s == 6 && m[1].e == 9);
  ccac_destroy(&ac);
}

TEST(ignore_space_all_blank_word) {
  ccac_t ac; ccac_init(&ac);
  bool dup = true;
  ASSERT(!ccac_add_ignore_space(&ac, "   ", 3, &dup));
  ASSERT(!dup && ac.size == 0);
  ccac_destroy(&ac);
}

TEST(ignore_space_capacity_limit) {
  ccac_t ac; ccac_init(&ac);
  ASSERT(ccac_build_ignore_space(&ac, "a\nb\n", 4, '\n'));
  ccac_match_t m[1]; int n = 1;
  ASSERT(ccac_match_ignore_space(&ac, "a b", 3, m, &n));
  ASSERT(n == 1);
  ccac_destroy(&ac);
}

TEST(ignore_space_deep_word) {
  enum { N = 1024 };
  static char word[N + 1];
  static char text[2 * N + 1];
  memset(word, 'a', N);
  word[N] = '\0';

  size_t pos = 0;
  for (int i = 0; i < N; i++) {
    if (i > 0) text[pos++] = ' ';
    text[pos++] = 'a';
  }
  text[pos] = '\0';

  ccac_t ac; ccac_init(&ac);
  ASSERT(ccac_add_ignore_space(&ac, word, N, NULL));
  ccac_match_t m[2]; int n = 2;
  ASSERT(ccac_match_ignore_space(&ac, text, pos, m, &n));
  ASSERT(n == 1 && m[0].s == 0 && m[0].e == pos);
  ccac_destroy(&ac);
}

TEST(ignore_space_invalid_utf8) {
  ccac_t ac; ccac_init(&ac);
  ASSERT(ccac_build_ignore_space(&ac, "hello\n", 6, '\n'));
  const char bad[] = "h\xFF" "ello";
  ccac_match_t m[4]; int n = 4;
  ASSERT(!ccac_match_ignore_space(&ac, bad, sizeof(bad) - 1, m, &n));
  ASSERT(n == 0);
  ccac_destroy(&ac);
}

/* ── main ─────────────────────────────────────────────────────────────── */

int main(void) {
  printf("ccac unit tests\n");

  RUN(init_destroy);
  RUN(init_null);
  RUN(destroy_null);

  RUN(build_empty);
  RUN(build_empty_segments);
  RUN(build_single_word);
  RUN(build_duplicate_words);
  RUN(build_comma_delim);
  RUN(build_pipe_delim);

  RUN(find_empty_text);
  RUN(find_no_match);
  RUN(find_exact_single);
  RUN(find_multiple_non_overlapping);
  RUN(find_overlapping);
  RUN(find_fail_chain);
  RUN(find_truncation);
  RUN(find_test_mode);
  RUN(find_null);

  RUN(utf8_chinese_single);
  RUN(utf8_chinese_multiple);
  RUN(utf8_chinese_overlap);

  RUN(single_char);
  RUN(repeated_pattern);

  RUN(output_link_order);
  RUN(add_suffix_after_longer);
  RUN(add_new_path);
  RUN(build_appends);
  RUN(deep_chain_single_match);

  RUN(invalid_utf8_text);
  RUN(invalid_utf8_dict);
  RUN(invalid_utf8_add);

  RUN(ignore_space_basic);
  RUN(ignore_space_unicode_blank);
  RUN(ignore_space_newline_is_boundary);
  RUN(ignore_space_output_chain);
  RUN(ignore_space_test_mode_and_forward);
  RUN(ignore_space_mixing_rejected);
  RUN(ignore_space_add);
  RUN(ignore_space_all_blank_word);
  RUN(ignore_space_capacity_limit);
  RUN(ignore_space_deep_word);
  RUN(ignore_space_invalid_utf8);

  RUN(build_null);

  printf("\n%d passed, %d failed\n", passed, failed);
  return failed > 0 ? 1 : 0;
}
