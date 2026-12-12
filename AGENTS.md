# AGENTS.md

> Canonical reference for AI coding agents working on this project.
> Auto-generated from the source headers by Reasonix Code.

---

## Project identity

**ccac** — a header-only Aho-Corasick multi-pattern matching library in C, compatible with C99 / C11 / C++ / MSVC.

- **License:** BSD 3-Clause
- **Author:** CandyMi
- **Repository:** [github.com/CandyMi/ccac](https://github.com/CandyMi/ccac)
- **Header-only.** No build system required to use — `#include` and go. CMake provided for tests + benchmarks.
- **Core traits:** O(n + z) search time (n = text bytes, z = matches) independent of dictionary size and word depth via output links, UTF-8 natively supported via ccalg's `ccunicode.h`, two container backends (hashmap vs red-black tree).

---

## Repository layout

```
ccac/
├── ccac.h           # Variant A: cchashmap-backed automaton
├── ccac1.h          # Variant B: ccmap-backed automaton (source-compatible)
├── 3rd/ccalg/       # Git submodule — containers + unicode codec
│   ├── include/
│   │   ├── cchashmap.h
│   │   ├── ccmap.h
│   │   ├── ccunicode.h
│   │   └── ccvector.h
│   └── ...
├── 3rd/utf8proc/    # Git submodule — codec benchmark baseline only
├── AGENTS.md        # This file — canonical design spec & API reference
├── README.md        # English README (GitHub default)
├── README.zh.md     # Chinese README
├── LICENSE
├── CMakeLists.txt
├── docs/
│   └── ac-diagrams.md
├── tests/           # Unit tests (C)
│   ├── test_ccac.c
│   ├── test_ccac_robust.c
│   ├── test_ccac_stress.c
│   └── test_unicode.c
├── bench/           # Benchmarks
│   ├── bench_ccac.c
│   └── bench_codec.c
└── scripts/         # Data-generation helpers
    ├── gen_words.py
    └── gen_stress_text.py
```

### File map

| File | Description |
| --- | --- |
| [ccac.h](ccac.h) | Aho-Corasick automaton backed by `cchashmap` (chained hash map) |
| [ccac1.h](ccac1.h) | Aho-Corasick automaton backed by `ccmap` (red-black tree) |
| [3rd/ccalg](https://github.com/CandyMi/ccalg) | Git submodule — provides `cchashmap.h`, `ccmap.h`, `ccunicode.h`, `ccvector.h` |

---

## Architecture

### Two variants, one API

`ccac.h` and `ccac1.h` expose the **same public API** (types and function signatures). Their internal layouts differ because the child-node container differs, so they are **source-compatible but not ABI-compatible** — include exactly one variant per translation unit:

| Variant | Container | Lookup | Memory |
| --- | --- | --- | --- |
| `ccac.h` | `cchashmap` (hash) | O(1) average | Buckets (allocated) |
| `ccac1.h` | `ccmap` (red-black tree) | O(log σ) | Intrusive (zero alloc) |

The choice is a compile-time decision — pick one header and `#include` it.

### Data flow

```
UTF-8 text ──► ccunicode.h ──► UCS-4 codepoints ──► AC automaton ──► matches
                      │                                            │
                      │  ccunicode_to_codepoint()                  │  trie node = codepoint
                      │  ccunicode_from_codepoint()                │  child lookup via cchashmap/ccmap
                      │                                            │  fail links via BFS
```

### Public types

```c
typedef struct ccac_match {
  size_t s;  // start byte offset (inclusive)
  size_t e;  // end byte offset (exclusive, e-s = word length)
} ccac_match_t;

// Half-open [s, e) — safe for printf("%.*s", e-s, text+s), no copy needed.

typedef bool (*ccac_skip_fn)(uint32_t cp, void *user);

typedef struct ccac {
  ccac_word_node_t *root;   // root trie node (word=0, len=0)
  ccac_word_node_t *nlist;  // linked list of all allocated nodes
  size_t            size;   // unique word count
  uint32_t          max_word_len; // longest normalized word (UTF-8 bytes)
  uint32_t          filter;    // CCAC_SKIP_* mask; 0 = strict matching
  size_t            max_skip;  // max consecutive skipped code points per word
  ccac_skip_fn      skip_fn;   // optional user predicate, or NULL
  void             *skip_user; // opaque pointer for skip_fn
  bool              dirty;  // links need rebuilding before search
} ccac_t;
```

### Public API

```c
bool ccac_init   (ccac_t *ac);
void ccac_destroy(ccac_t *ac);

bool ccac_build  (ccac_t *ac, const char *words, size_t len, int delimiter);
bool ccac_add    (ccac_t *ac, const char *word, size_t len, bool *dup);

bool ccac_match (ccac_t *ac, const char *text, size_t len,
                  ccac_match_t *matches, int *nmatch);

/* optional skip-filter mode */
#define CCAC_SKIP_SPACE        (1u << 0)
#define CCAC_SKIP_ZERO_WIDTH   (1u << 1)
#define CCAC_SKIP_COMBINING    (1u << 2)
#define CCAC_SKIP_VARIATION    (1u << 3)
#define CCAC_SKIP_SYMBOL       (1u << 4)
#define CCAC_SKIP_PUNCT_SOFT   (1u << 5)
#define CCAC_SKIP_SENTENCE_END (1u << 6)

#define CCAC_FILTER_NONE       0u
#define CCAC_FILTER_SPACE      CCAC_SKIP_SPACE
#define CCAC_FILTER_COMMON     (CCAC_SKIP_SPACE | CCAC_SKIP_ZERO_WIDTH | \
                                CCAC_SKIP_COMBINING | CCAC_SKIP_VARIATION | \
                                CCAC_SKIP_SYMBOL | CCAC_SKIP_PUNCT_SOFT)
#define CCAC_FILTER_AGGRESSIVE (CCAC_FILTER_COMMON | CCAC_SKIP_SENTENCE_END)

bool ccac_build_filter(ccac_t *ac, const char *words, size_t len,
                       int delimiter, uint32_t filter, size_t max_skip);
bool ccac_add_filter  (ccac_t *ac, const char *word, size_t len,
                       bool *dup, uint32_t filter, size_t max_skip);
bool ccac_match_filter(ccac_t *ac, const char *text, size_t len,
                       ccac_match_t *matches, int *nmatch);
bool ccac_set_skip_filter(ccac_t *ac, ccac_skip_fn fn, void *user);

/* backwards-compatible shorthands for CCAC_FILTER_SPACE, no skip limit */
bool ccac_build_ignore_space(ccac_t *ac, const char *words, size_t len,
                             int delimiter);
bool ccac_add_ignore_space  (ccac_t *ac, const char *word, size_t len,
                             bool *dup);
bool ccac_match_ignore_space(ccac_t *ac, const char *text, size_t len,
                             ccac_match_t *matches, int *nmatch);
```

#### ccac_match modes

| `matches` | Behavior |
| --- | --- |
| `!= NULL` | Record mode: writes up to `*nmatch` hits, stops at capacity |
| `== NULL` | Test mode: returns on first match, `*nmatch` = 1 if found, 0 if not |

#### Skip-filter mode

A filter is a bitmask of `CCAC_SKIP_*` classes.  `ccac_build_filter` /
`ccac_add_filter` remove filtered code points from each word before
insertion; `ccac_match_filter` skips the same classes without advancing the
automaton.  `ccac_build_ignore_space` / `ccac_add_ignore_space` /
`ccac_match_ignore_space` are shorthands for `CCAC_FILTER_SPACE` with
`max_skip = (size_t)-1`.

Class coverage:

| Flag | Coverage |
| --- | --- |
| `CCAC_SKIP_SPACE` | `ccunicode_is_blank` (TAB, space, NBSP, U+1680, U+2000–U+200A, U+202F, U+205F, U+3000) |
| `CCAC_SKIP_ZERO_WIDTH` | `ccunicode_is_zero_width` plus `U+00AD`, `U+034F`, `U+061C`, `U+115F/1160`, `U+17B4/17B5`, `U+180B–180F`, `U+200E/200F`, `U+202A–202E`, `U+2061–2064`, `U+2066–206F`, `U+3164`, `U+FFA0`, `U+FFF0–FFF8`, tag characters |
| `CCAC_SKIP_COMBINING` | Main Mn/Mc/Me blocks (`U+0300–036F`, `U+0483–0489`, `U+0591–05C7`, `U+0610–06ED`, Thai, Tibetan, Indic, `U+1AB0–1AFF`, `U+1DC0–1DFF`, `U+20D0–20F0`, `U+302A–302D`, `U+3099–309A`, `U+FE20–FE2F`, musical marks, …) |
| `CCAC_SKIP_VARIATION` | `U+FE00–FE0F`, `U+E0100–E01EF` |
| `CCAC_SKIP_SYMBOL` | Unicode `S*` blocks used as noise: currency, letterlike, arrows, math, box drawing, geometric shapes, dingbats, emoji (`U+1F000–1FAFF`) |
| `CCAC_SKIP_PUNCT_SOFT` | `. * - _ ~ / \ + , : @` plus `·`, dashes, quotes, bullets, `、`, full-width forms |
| `CCAC_SKIP_SENTENCE_END` | `! ? ;` and `。！？；` — opt-in, higher false positives |

Hard boundaries (never crossed):

- Line terminators (`ccunicode_is_newline`) always reset the automaton.
- Sentence-ending punctuation resets the automaton unless
  `CCAC_SKIP_SENTENCE_END` is set.

`max_skip` bounds consecutive skipped code points inside one word; a longer
run resets the automaton, so `草.....你妈` does not match `草你妈` with
`max_skip = 4`.  Pass `(size_t)-1` for unlimited.

The filter belongs to the automaton configuration: it must be chosen while
the automaton is empty, and `ccac_build` / `ccac_add` are rejected
afterwards.  `ccac_set_skip_filter` installs a predicate for code points
outside the built-in classes and must also be called before the first word,
so build-time and scan-time normalization stay identical.

A ring buffer of `max_word_len` entries maps each normalized byte back to
its original offset, giving O(longest word) memory and O(1) start lookup.
Match `s` / `e` refer to the original text: `s` is the first non-skipped
character, `e` is one past the last, so `e - s` may span interior noise.
Plain `ccac_match` forwards automatically for an automaton in filter mode.

The build-time predicate is `ccac_skip_cp`, shared by `ccac_insert_one` and
`ccac_match_filter`; both must always use it so terminal `len` values match
the scanned byte stream.

### UTF-8 error policy

By default malformed UTF-8 makes `ccac_build`, `ccac_add`, and `ccac_match`
return `false` (with `*nmatch = 0` for match).  `ccac_build` validates the
whole list before inserting, so a bad word does not partially modify the
automaton.  Define `CCAC_SKIP_INVALID_UTF8` before including the header to
skip invalid bytes/words and continue.  Input lengths are capped per decode
call (at most 4 bytes), so inputs larger than `INT_MAX` are handled safely.

`ccac_build` appends to the current automaton; it does not clear existing
words.  Reset with `ccac_destroy` + `ccac_init`.

### ccunicode.h codec (from ccalg)

UTF-8 ↔ UCS-4 implementation from the ccalg submodule
(`3rd/ccalg/include/ccunicode.h`, compliant with Unicode 18.0 / RFC 3629):

| Function | Direction | Return |
| --- | --- | --- |
| `ccunicode_to_codepoint(str, len, &val)` | UTF-8 → UCS-4 | Bytes consumed (1–4), or 0 on error (`len` is `size_t`) |
| `ccunicode_from_codepoint(val, str, &len)` | UCS-4 → UTF-8 | `true` on success |

Locale-independent character predicates for UCS-4 code points:
`ccunicode_isspace` (Unicode White_Space), `ccunicode_is_blank` (horizontal
space, line terminators excluded), `ccunicode_is_newline`,
`ccunicode_is_control`, `ccunicode_is_ascii`, `ccunicode_is_surrogate`,
`ccunicode_is_scalar`, `ccunicode_is_zero_width`, `ccunicode_is_bom`.
Buffer helpers: `ccunicode_isspace_utf8`, `ccunicode_is_ascii_utf8`,
`ccunicode_is_all_space`, `ccunicode_count`, `ccunicode_seq_len`,
`ccunicode_verify`.

Design:
- ASCII fast path returns immediately without touching the lookup table
- 256-byte first-byte classification table (eliminates if-else chain)
- Table-driven multi-byte assembly with branchless validation
- Portable fallthrough macro (`CCUNICODE_FALLTHROUGH`) for GCC/Clang/MSVC

### Internal: trie node

```c
typedef struct ccac_word_node {
  uint32_t len;    // 0 = internal node, >0 = terminal (UTF-8 byte length)
  uint32_t word;   // UCS-4 codepoint at this node
  <container> map; // child nodes keyed by codepoint
  <container_node_t> node; // intrusive link
  struct ccac_word_node *fail; // failure link (BFS-built)
  struct ccac_word_node *out;  // nearest terminal suffix (output link)
  struct ccac_word_node *next; // cleanup linked-list link
} ccac_word_node_t;
```

### Failure link construction

BFS from root — for each node `v` with child `c` on codepoint `x`:
1. Follow `v->fail` until a node with child `x` is found (or root)
2. `c->fail` = that child, or root if none
3. `c->out` = `c->fail` if it is terminal, else `c->fail->out`

Time: O(total nodes).  During search, matches are emitted by walking `out`
links only, so the total cost is O(n + z) instead of O(n × max word depth).

`ccac_add` inserts into the trie and sets `ac->dirty`; the next
`ccac_match` rebuilds fail/output links once (lazy rebuild).  This keeps
consecutive adds cheap without exposing a partially-linked automaton.

---

## Portability

### Compiler support

| Compiler | C Standard | Notes |
| --- | --- | --- |
| GCC | C99+ | `-Wall -Wextra` clean |
| Clang | C99+ | `-Wall -Wextra` clean, `-Wimplicit-fallthrough` suppressed |
| MSVC | C11+ | Fallthrough via `__fallthrough`, inline via `__inline` |

### Headers included

Each variant header includes:
- `<stdint.h>`, `<stddef.h>`, `<stdbool.h>`, `<stdlib.h>`, `<string.h>`
- `ccunicode.h` (via `3rd/ccalg/include/`), `<container>.h` (cchashmap or ccmap)

---

## Dependency graph

```
ccac.h ──────► 3rd/ccalg/include/ccunicode.h
  │
  └──► 3rd/ccalg/include/cchashmap.h       (standalone, bucket array inline)

ccac1.h ─────► 3rd/ccalg/include/ccunicode.h
  │
  └──► 3rd/ccalg/include/ccmap.h        (standalone, no allocation)
```

### Initial checkout

```bash
git clone --recurse-submodules https://github.com/CandyMi/ccac.git
# or, after a normal clone:
git submodule update --init --recursive
```

---

## Build, Test, and Benchmark

### CI

`.github/workflows/ci.yml` runs on every push and pull request:

- **build-test** matrix: Linux (GCC + Clang), macOS (AppleClang), Windows
  (MSVC) — CMake build + full `ctest`.
- **sanitizers**: Linux GCC with ASan + UBSan + LeakSanitizer over the full
  suite.
- **cpp-headers**: compiles and runs `tests/test_ccac.c` as C++17 against
  both `ccac.h` and `ccac1.h`.

The benchmark executable is built only when PCRE2 is found, so CI runners
without PCRE2 still build and test the library.

### CMake (recommended)

```bash
# Ensure submodule is initialised
git submodule update --init --recursive

# Configure + build
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j4

# Run all tests
ctest --test-dir build --output-on-failure

# Build + run everything (one-shot; the check target runs ctest itself)
cmake --build build --target check -j4

# Benchmark (needs PCRE2)
cmake --build build --target bench

# Install headers
cmake --install build --prefix /usr/local
```

All intermediate artifacts (objects, test binaries, generated data) stay inside `build/`.

### Manual compilation

```bash
INC="-I. -I3rd/ccalg/include"   # ccalg headers from submodule

# Codec tests (286 assertions)
cc -std=c99 -Wall -Wextra $INC -o test_unicode tests/test_unicode.c && ./test_unicode

# Basic (126 assertions)
cc -std=c99 -Wall -Wextra $INC -o test_ccac tests/test_ccac.c && ./test_ccac

# Robustness (~40k assertions)
cc -std=c99 -Wall -Wextra $INC -o test_ccac_robust tests/test_ccac_robust.c && ./test_ccac_robust

# Stress (50k words, 3 MB text, 100% recall validated)
python3 scripts/gen_words.py
python3 scripts/gen_stress_text.py words.zh.txt stress_text.txt 3
cc -std=c99 -O2 -Wall -Wextra $INC -o test_ccac_stress tests/test_ccac_stress.c
./test_ccac_stress words.zh.txt stress_text.txt stress_text.txt.pos

# Benchmark
cc -std=c99 -O2 $INC -o bench_ccac bench/bench_ccac.c -lpcre2-8
./bench_ccac words.zh.txt stress_text.txt
```

### Test coverage

| Test File | Assertions |
| --- | --- |
| `tests/test_unicode.c` | 286 |
| `tests/test_ccac.c` | 126 |
| `tests/test_ccac_filter.c` | 93 |
| `tests/test_ccac_robust.c` | ~40,482 |
| `tests/test_ccac_stress.c` | Recall validation (39,429 embedded words) |

---

## Editing conventions

### Language rules (mandatory)

- **README.md** — always English (GitHub default).
- **README.zh.md** — always Chinese (中文).
- **AGENTS.md** — always English.

### Other conventions

- **AGENTS.md** is the canonical reference — keep it in sync with header changes.
- **Macro prefixes are per-header.** `CCAC_` for ccac internals, `CCMAP_` for ccmap, etc.
- **unicode codec** is provided by ccalg's `ccunicode.h` (via `3rd/ccalg/include/`).
- **ccac.h and ccac1.h must remain source-compatible.** Same public types and
  signatures, but their internal layouts differ (cchashmap vs ccmap).  They
  have distinct include guards (`CCAC_H` / `CCAC1_H`) and refuse to be
  included together.
- **All public functions are NULL-safe.**
- **Malformed UTF-8 is an error by default.**  Keep the strict behavior and
  the `CCAC_SKIP_INVALID_UTF8` opt-out in sync across both headers.
- **Link construction is lazy only for `ccac_add`.**  `ccac_build` rebuilds
  once at the end; `ccac_match` rebuilds if `ac->dirty` is set.
- **Skip-filter mode is opt-in and exclusive.**  `ccac_build_filter` /
  `ccac_add_filter` normalize words with `ccac_skip_cp`; strict `ccac_build` /
  `ccac_add` are rejected on such automata (and vice versa).  The filter and
  `max_skip` are fixed once the automaton holds a word, and
  `ccac_set_skip_filter` must be installed before the first word.
  `ccac_match_filter` (and plain `ccac_match`, which forwards automatically)
  uses an O(`max_word_len`) ring buffer.  Line terminators are always hard
  boundaries; sentence-ending punctuation is hard unless
  `CCAC_SKIP_SENTENCE_END` is set.
- **Build-time and scan-time filtering share `ccac_skip_cp`.**  Any new
  character class must be added there so terminal `len` values keep matching
  the scanned normalized byte stream, and both headers must stay in sync.
- **New tests** go in `tests/` with the `test_ccac_*.c` naming pattern.

---

*This document is generated by Reasonix Code from the source headers.*
