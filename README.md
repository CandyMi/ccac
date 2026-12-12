# ccac

Aho-Corasick multi-pattern keyword matching library — header-only C implementation.

[![CI](https://github.com/CandyMi/ccac/actions/workflows/ci.yml/badge.svg)](https://github.com/CandyMi/ccac/actions/workflows/ci.yml)
[![License](https://img.shields.io/badge/license-BSD%203--Clause-blue.svg)](LICENSE)
[![C99](https://img.shields.io/badge/C-99%2B-green.svg)](ccac.h)

**Language:** [中文](README.zh.md) | English

## Features

- **O(n + z) search time** — `n` = text bytes, `z` = matches; independent of dictionary size *and* deepest word length (matches are emitted via output links)
- **Native UTF-8** — UCS-4 codec (via ccalg submodule), correct handling of CJK, emoji, and all Unicode planes
- **Two backends** — hash-map (`ccac.h`) or red-black tree (`ccac1.h`), source-compatible drop-ins (not ABI-compatible — do not mix them across translation units)
- **Two search modes** — record mode (collect all matches) and test mode (existence-only check)
- **Optional skip-filter matching** — `ccac_match_filter` skips punctuation, zero-width and combining characters, variation selectors and emoji without advancing the automaton; hard boundaries (newlines, sentence ends) still break a match, and an O(longest word) ring buffer restores original-text offsets
- **Cheap incremental add** — `ccac_add` costs O(word length); fail/output links are rebuilt lazily once before the next search
- **Custom delimiters** — word lists accept any single-byte delimiter (newline, comma, pipe, etc.)
- **No system dependencies** — only the C standard library; required containers are vendored in `3rd/ccalg`
- **Cross-platform** — C99+ / C11 / C++ / MSVC, `-Wall -Wextra` clean
- **Strict by default** — malformed UTF-8 returns `false` instead of silently truncating results; opt into skipping with `CCAC_SKIP_INVALID_UTF8`

## Quick Start

```bash
git clone --recurse-submodules https://github.com/CandyMi/ccac.git
```

```c
#include "ccac.h"

int main() {
    ccac_t ac;
    ccac_init(&ac);

    // Build from a delimited word list
    const char *dict = "hello\nworld\ntest\nsensitive\n";
    ccac_build(&ac, dict, strlen(dict), '\n');

    // Search text
    const char *text = "This text contains a sensitive word.";
    ccac_match_t matches[16];
    int n = 16;
    ccac_match(&ac, text, strlen(text), matches, &n);

    for (int i = 0; i < n; i++) {
        printf("match [%zu, %zu): %.*s\n",
               matches[i].s, matches[i].e,
               (int)(matches[i].e - matches[i].s),
               text + matches[i].s);
    }

    ccac_destroy(&ac);
    return 0;
}
```

## Build & Test

### CMake (recommended)

```bash
# Configure + build
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j4

# Run all tests
ctest --test-dir build --output-on-failure

# One-shot: build + run all tests (check invokes ctest itself)
cmake --build build --target check -j4

# Benchmark (needs PCRE2)
cmake --build build --target bench

# Install headers
cmake --install build --prefix /usr/local
```

All intermediate artifacts stay inside `build/`.

### Manual

```bash
INC="-I. -I3rd/ccalg/include"

# Codec tests
cc -std=c99 -Wall -Wextra $INC -o test_unicode tests/test_unicode.c && ./test_unicode

# Unit tests
cc -std=c99 -Wall -Wextra $INC -o test_ccac tests/test_ccac.c && ./test_ccac

# Robustness tests
cc -std=c99 -Wall -Wextra $INC -o test_ccac_robust tests/test_ccac_robust.c && ./test_ccac_robust

# Stress test (needs generated data)
python3 scripts/gen_words.py
python3 scripts/gen_stress_text.py words.zh.txt stress_text.txt 3
cc -std=c99 -O2 -Wall -Wextra $INC -o test_ccac_stress tests/test_ccac_stress.c
./test_ccac_stress words.zh.txt stress_text.txt stress_text.txt.pos
```

## API

| Function | Description |
|----------|-------------|
| `ccac_init(ac)` | Initialize the automaton |
| `ccac_destroy(ac)` | Release all resources |
| `ccac_build(ac, words, len, delim)` | Append a delimited word list (does **not** clear existing words) |
| `ccac_add(ac, word, len, &dup)` | Add one word; links are rebuilt lazily before the next search |
| `ccac_match(ac, text, len, matches, &nmatch)` | Search text for dictionary words |
| `ccac_build_filter(ac, words, len, delim, filter, max_skip)` | Build from a word list with a `CCAC_SKIP_*` filter (empty automaton only) |
| `ccac_add_filter(ac, word, len, &dup, filter, max_skip)` | Add one word with a skip filter |
| `ccac_match_filter(ac, text, len, matches, &nmatch)` | Search while skipping filtered characters |
| `ccac_set_skip_filter(ac, fn, user)` | Install a custom skip predicate (before the first word) |
| `ccac_build_ignore_space(ac, words, len, delim)` | Shorthand for `CCAC_FILTER_SPACE` (empty automaton only) |
| `ccac_add_ignore_space(ac, word, len, &dup)` | Shorthand for `CCAC_FILTER_SPACE` |
| `ccac_match_ignore_space(ac, text, len, matches, &nmatch)` | Shorthand for searching with `CCAC_FILTER_SPACE` |

**`ccac_match` modes:**

| `matches` | Behavior |
|-----------|----------|
| `!= NULL` | Record mode — writes up to `*nmatch` results into the buffer |
| `== NULL` | Test mode — returns on first match; `*nmatch` = 1 if found, 0 if not |

### Skip-filter mode

Real-world text inserts noise between the characters of a blocked word —
punctuation (`草.你.妈`), zero-width characters, variation selectors,
combining marks, or emoji (`草😊你妈`).  A skip filter removes those
characters when the dictionary is built **and** skips them while
scanning, so every variant matches the normalized word.

```c
ccac_t ac; ccac_init(&ac);
ccac_build_filter(&ac, "草你妈\n", 10, '\n', CCAC_FILTER_COMMON, 5);

ccac_match_t m[4]; int n = 4;
ccac_match(&ac, "草.你.妈", 11, m, &n);
/* n == 1, m[0] = {0, 11} — offsets include the interior noise */

ccac_destroy(&ac);
```

Filter bits (`filter` is a bitmask):

| Flag | Skips |
|------|-------|
| `CCAC_SKIP_SPACE` | Horizontal White_Space (TAB, space, NBSP, U+2000–U+200A, U+202F, U+205F, U+3000) |
| `CCAC_SKIP_ZERO_WIDTH` | Zero-width and format characters, BOM, bidi controls, C0/C1 |
| `CCAC_SKIP_COMBINING` | Combining marks (main Mn/Mc/Me blocks) |
| `CCAC_SKIP_VARIATION` | Variation selectors (U+FE00–FE0F, U+E0100–E01EF) |
| `CCAC_SKIP_SYMBOL` | Symbols, dingbats and emoji (Unicode S*) |
| `CCAC_SKIP_PUNCT_SOFT` | Soft separators: `. * - _ ~ / , : @ brackets`, full-width forms |
| `CCAC_SKIP_SENTENCE_END` | Sentence-ending punctuation (`。！？；!?;`) — opt-in |

Presets:

| Preset | Bits |
|--------|------|
| `CCAC_FILTER_NONE` | `0` — strict matching |
| `CCAC_FILTER_SPACE` | `CCAC_SKIP_SPACE` — the classic ignore-space mode |
| `CCAC_FILTER_COMMON` | space + zero-width + combining + variation + symbol + soft punctuation |
| `CCAC_FILTER_AGGRESSIVE` | `CCAC_FILTER_COMMON` + sentence-ending punctuation |

Boundaries and limits:

- **Line terminators are always hard boundaries** and are never skipped:
  `草\n你妈` never matches `草你妈`.
- Sentence-ending punctuation is hard by default.  Set
  `CCAC_SKIP_SENTENCE_END` to cross it, trading false positives for
  recall.
- `max_skip` bounds how many *consecutive* characters may be skipped
  inside one word.  With `max_skip = 4`, `草.....你妈` does **not** match
  `草你妈`; pass `(size_t)-1` for unlimited (the old behavior).
- A hard boundary resets the automaton but not the byte stream, so
  `草。你妈` still matches a `你妈` entry.

Match offsets refer to the original text: `s` is the first non-skipped
character, `e` is one past the last non-skipped character, so `e - s`
may include interior noise.  `printf("%.*s", (int)(e - s), text + s)`
therefore prints the raw hit with its noise.

The filter is part of the automaton configuration, not a per-call
argument: it must be chosen while the automaton is empty, and
`ccac_build` / `ccac_add` are rejected afterwards.  Build a second
automaton if you need both a strict and a filtered dictionary (a common
pattern: strict hits are high-confidence, filtered hits go to review).

`ccac_set_skip_filter` installs a predicate for code points outside the
built-in classes; it must also be called before the first word so that
build-time and scan-time normalization stay identical.

`ccac_build_ignore_space` / `ccac_add_ignore_space` /
`ccac_match_ignore_space` remain as shorthands for `CCAC_FILTER_SPACE`
with no skip limit.

### Error handling

Malformed UTF-8 is rejected by default: `ccac_build`, `ccac_add`, and
`ccac_match` return `false`, and `ccac_match` sets `*nmatch = 0`.  `ccac_build`
validates the whole list first, so a bad word does not partially modify the
automaton.  Define `CCAC_SKIP_INVALID_UTF8` before including the header to
skip invalid bytes/words and continue instead.

To reset a dictionary, call `ccac_destroy` followed by `ccac_init`.

### Match result

Uses the standard `[start, end)` half-open interval:
- `s` = first byte of the matched word
- `e` = one past the last byte (so `e - s` = word length)

```c
typedef struct ccac_match {
    size_t s;  // start byte offset in the original UTF-8 text
    size_t e;  // one-past-the-end byte offset (e - s = byte length)
} ccac_match_t;
```

```
// Example: matching "he" in "ushers"
//   u s h e r s
//   0 1 2 3 4 5 6
//       [2   4)     s=2, e=4 → text[2..3] = "he" ✓

printf("%.*s\n", (int)(match.e - match.s), text + match.s);
```

## ccac vs ccac1

| | `ccac.h` | `ccac1.h` |
|---|---|---|
| Child container | `cchashmap` (hash map) | `ccmap` (red-black tree) |
| Lookup complexity | O(1) average | O(log σ), σ = children per node |
| Memory | Bucket array (auto-resize) | Zero internal allocation |
| Best for | Large alphabets, raw speed | Memory-constrained, small node counts |

Both headers expose the **same public API**, so switching is a one-line
`#include` change.  Their internal layouts differ (hash-map vs red-black
tree), so they are **source-compatible, not ABI-compatible**: include exactly
one variant per translation unit and never link objects built against
different variants.

## File Layout

```
ccac/
├── ccac.h           # Variant A: hash-map backend
├── ccac1.h          # Variant B: red-black tree backend (source-compatible)
├── 3rd/ccalg/       # [git submodule] containers + unicode codec
├── 3rd/utf8proc/    # [git submodule] codec benchmark baseline only
├── CMakeLists.txt   # Build system
├── AGENTS.md        # Canonical reference for AI coding agents
├── docs/
│   └── ac-diagrams.md
├── tests/           # Test suite
│   ├── test_ccac.c
│   ├── test_ccac_robust.c
│   ├── test_ccac_stress.c
│   └── test_unicode.c
├── bench/           # Benchmarks
│   ├── bench_ccac.c
│   └── bench_codec.c
└── scripts/         # Data generation
    ├── gen_words.py
    └── gen_stress_text.py
```

## Performance

Reference run (Apple x86_64, Clang `-O2`), 50,000 Chinese words / 3 MB text:

| Metric | Value |
|--------|-------|
| Build speed | ~555,000 words/sec (50k words in ~90 ms) |
| Search throughput | ~48 MB/s (102,750 matches in ~62 ms) |
| Recall | 100% |
| Search complexity | O(n + z), independent of dictionary size and word depth |

Numbers vary by hardware.  Run `cmake --build build --target bench` for a
comparison against naive `strstr` and PCRE2 on your machine.

## How It Works

### Architecture

```mermaid
flowchart LR
    A["UTF-8 Text"] --> B["ccunicode.h<br/>codec"]
    B -->|"UCS-4"| C["AC Automaton"]
    D["Dictionary"] --> E["Build Trie"]
    E --> F["Failure Links<br/>(BFS)"]
    F --> C
    C --> G["Matches<br/>(offsets)"]
```

### Trie & Failure Links

Example: dictionary `{he, she, his, hers}`

```mermaid
flowchart TD
    R(("root"))
    R -->|"h"| H(("h"))
    R -->|"s"| S(("s"))
    H -->|"e ●"| HE(("he"))
    H -->|"i"| HI(("hi"))
    HI -->|"s ●"| HIS(("his"))
    S -->|"h"| SH(("sh"))
    SH -->|"e ●"| SHE(("she"))
    HE -->|"r"| HER(("her"))
    HER -->|"s ●"| HERS(("hers"))

    H -.->|"fail"| R
    S -.->|"fail"| R
    HE -.->|"fail"| R
    SH -.->|"fail"| H
    SHE -.->|"fail"| HE
    HIS -.->|"fail"| S
    HI -.->|"fail"| R
    HER -.->|"fail"| R
    HERS -.->|"fail"| S

    style HE fill:#e44,stroke:#333,color:#fff
    style SHE fill:#e44,stroke:#333,color:#fff
    style HIS fill:#e44,stroke:#333,color:#fff
    style HERS fill:#e44,stroke:#333,color:#fff
```

**●** = terminal node (end of a dictionary word). Dashed lines = failure links.

### Search Example

Scanning `"ushers"` against the trie above:

```mermaid
sequenceDiagram
    participant T as Text
    participant AC as AC Automaton
    participant M as Matches
    
    T->>AC: pos=0 'u'
    AC-->>AC: root → no 'u' → stay at root
    
    T->>AC: pos=1 's' → root child 's'
    T->>AC: pos=2 'h' → s→h (node sh)
    
    T->>AC: pos=3 'e'
    AC-->>AC: sh→'e' ✦ she (terminal!)
    M-->>M: ✅ [1,4) = "she"
    AC-->>AC: she→fail→he (terminal!)
    M-->>M: ✅ [2,4) = "he"
    
    T->>AC: pos=4 'r' → he→r (node her)
    
    T->>AC: pos=5 's'
    AC-->>AC: her→'s' ✦ hers (terminal!)
    M-->>M: ✅ [2,6) = "hers"
    AC-->>AC: hers→fail→s (non-terminal, stop)
```

### Trie structure

Each node stores a single UCS-4 codepoint. Terminal nodes record the original UTF-8 byte length of the dictionary word, enabling O(1) match-start computation. Child lookup uses either a chained hash map or a red-black tree.

### Failure links

Built in one BFS pass from the root: for each node `v` with child `c` on codepoint `x`, follow `v->fail` until a node with child `x` is found (or root), then set `c->fail` accordingly. Total time: O(number of nodes).

### Output links

Each node also stores `out`, the nearest terminal node on its failure chain.
During search, matches are emitted by walking `out` links only, so the scan is
O(n + z) even when the dictionary contains very long words.  `out` is filled
in during the same BFS pass at the cost of one pointer per node.

### ccunicode.h codec (from ccalg)

UTF-8 ↔ UCS-4 implementation from the ccalg submodule (`3rd/ccalg/include/ccunicode.h`):

| Function | Direction |
|----------|-----------|
| `ccunicode_to_codepoint(str, len, &val)` | UTF-8 → UCS-4 |
| `ccunicode_from_codepoint(val, str, &len)` | UCS-4 → UTF-8 |

Performance design: ASCII fast path, 256-byte first-byte classification table, unrolled continuation-byte processing via fall-through switch.

## License

BSD 3-Clause © CandyMi
