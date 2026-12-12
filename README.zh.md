# ccac

基于 Aho-Corasick 自动机的多模式关键词匹配库，纯 C 头文件实现。

**语言:** 中文 | [English](README.md)

[![CI](https://github.com/CandyMi/ccac/actions/workflows/ci.yml/badge.svg)](https://github.com/CandyMi/ccac/actions/workflows/ci.yml)
[![License](https://img.shields.io/badge/license-BSD%203--Clause-blue.svg)](LICENSE)
[![C99](https://img.shields.io/badge/C-99%2B-green.svg)](ccac.h)

## 特性

- **O(n + z) 搜索时间** — `n` 为文本字节数，`z` 为匹配数；与字典大小和最长的词深度均无关（通过 output link 输出匹配）
- **原生 UTF-8 支持** — UCS-4 编解码器（来自 ccalg 子模块），正确处理中文、emoji 等多字节字符
- **双后端容器** — 哈希表 (`ccac.h`) 或红黑树 (`ccac1.h`)，源码级 API 兼容（**非 ABI 兼容**，不要在多个编译单元混用）
- **两种搜索模式** — 记录模式（收集所有匹配）和检测模式（仅判断是否存在）
- **可选的过滤匹配** — `ccac_match_filter` 跳过标点、零宽字符、组合记号、变体选择符和 emoji 而不推进自动机；换行和句末标点等硬边界仍会打断匹配，O(最长词) 环形缓冲还原原文偏移
- **低成本增量添加** — `ccac_add` 为 O(词长)，fail/output 链接在下次搜索前惰性重建一次
- **自定义分隔符** — 词表支持任意单字节分隔符（换行、逗号、竖线等）
- **无系统依赖** — 仅依赖 C 标准库，所需容器通过 git submodule 内置在 `3rd/ccalg`
- **跨平台** — C99+ / C11 / C++ / MSVC，`-Wall -Wextra` 零警告
- **默认严格** — 非法 UTF-8 返回 `false`，不再静默截断结果；可定义 `CCAC_SKIP_INVALID_UTF8` 选择跳过

## 快速开始

```bash
git clone --recurse-submodules https://github.com/CandyMi/ccac.git
```

```c
#include "ccac.h"

int main() {
    ccac_t ac;
    ccac_init(&ac);

    // 批量构建词表
    const char *dict = "hello\nworld\n测试\n敏感词\n";
    ccac_build(&ac, dict, strlen(dict), '\n');

    // 搜索文本
    const char *text = "这是一个包含敏感词的测试文本";
    ccac_match_t matches[16];
    int n = 16;
    ccac_match(&ac, text, strlen(text), matches, &n);

    for (int i = 0; i < n; i++) {
        printf("匹配 [%zu, %zu): %.*s\n",
               matches[i].s, matches[i].e,
               (int)(matches[i].e - matches[i].s),
               text + matches[i].s);
    }

    ccac_destroy(&ac);
    return 0;
}
```

## 构建与测试

### CMake（推荐）

```bash
# 配置 + 构建
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j4

# 运行全部测试
ctest --test-dir build --output-on-failure

# 一键构建 + 运行全部测试（check 目标内部会调用 ctest）
cmake --build build --target check -j4

# Benchmark（需要 PCRE2）
cmake --build build --target bench

# 安装头文件
cmake --install build --prefix /usr/local
```

所有中间文件严格在 `build/` 内生成。

### 手动编译

```bash
INC="-I. -I3rd/ccalg/include"

# 编解码器测试
cc -std=c99 -Wall -Wextra $INC -o test_unicode tests/test_unicode.c && ./test_unicode

# 单元测试
cc -std=c99 -Wall -Wextra $INC -o test_ccac tests/test_ccac.c && ./test_ccac

# 鲁棒性测试
cc -std=c99 -Wall -Wextra $INC -o test_ccac_robust tests/test_ccac_robust.c && ./test_ccac_robust

# 压力测试（需要生成数据）
python3 scripts/gen_words.py
python3 scripts/gen_stress_text.py words.zh.txt stress_text.txt 3
cc -std=c99 -O2 -Wall -Wextra $INC -o test_ccac_stress tests/test_ccac_stress.c
./test_ccac_stress words.zh.txt stress_text.txt stress_text.txt.pos
```

## API

| 函数 | 说明 |
|------|------|
| `ccac_init(ac)` | 初始化自动机 |
| `ccac_destroy(ac)` | 释放所有资源 |
| `ccac_build(ac, words, len, delim)` | 追加分隔符词表（**不会**清空已有词） |
| `ccac_add(ac, word, len, &dup)` | 添加单个词；链接在下次搜索前惰性重建 |
| `ccac_match(ac, text, len, matches, &nmatch)` | 搜索文本 |
| `ccac_build_filter(ac, words, len, delim, filter, max_skip)` | 用 `CCAC_SKIP_*` 过滤器构建词表（仅限空自动机） |
| `ccac_add_filter(ac, word, len, &dup, filter, max_skip)` | 添加单词并应用过滤器 |
| `ccac_match_filter(ac, text, len, matches, &nmatch)` | 搜索时跳过被过滤字符 |
| `ccac_set_skip_filter(ac, fn, user)` | 安装自定义跳过谓词（首个词之前） |
| `ccac_build_ignore_space(ac, words, len, delim)` | `CCAC_FILTER_SPACE` 的简写（仅限空自动机） |
| `ccac_add_ignore_space(ac, word, len, &dup)` | `CCAC_FILTER_SPACE` 的简写 |
| `ccac_match_ignore_space(ac, text, len, matches, &nmatch)` | 以 `CCAC_FILTER_SPACE` 搜索的简写 |

`ccac_match` 两种模式：

| `matches` | 行为 |
|-----------|------|
| `!= NULL` | 记录模式 — 写入最多 `*nmatch` 条结果到缓冲区 |
| `== NULL` | 检测模式 — 命中即返回，`*nmatch` = 1 找到 / 0 未找到 |

### 过滤匹配模式

真实文本会在敏感词字符之间插入噪声：标点（`草.你.妈`）、零宽字符、
变体选择符、组合记号或 emoji（`草😊你妈`）。过滤器在构建词典时移除这些
字符，**同时**在扫描时跳过它们，因此所有变体都能命中规范化后的词。

```c
ccac_t ac; ccac_init(&ac);
ccac_build_filter(&ac, "草你妈\n", 10, '\n', CCAC_FILTER_COMMON, 5);

ccac_match_t m[4]; int n = 4;
ccac_match(&ac, "草.你.妈", 11, m, &n);
/* n == 1，m[0] = {0, 11}，偏移区间包含内部噪声 */

ccac_destroy(&ac);
```

过滤位（`filter` 是位掩码）：

| 标志 | 跳过的字符 |
|------|-----------|
| `CCAC_SKIP_SPACE` | 横向空白（TAB、空格、NBSP、U+2000–U+200A、U+202F、U+205F、U+3000） |
| `CCAC_SKIP_ZERO_WIDTH` | 零宽与格式字符、BOM、双向控制符、C0/C1 |
| `CCAC_SKIP_COMBINING` | 组合记号（主要 Mn/Mc/Me 区块） |
| `CCAC_SKIP_VARIATION` | 变体选择符（U+FE00–FE0F、U+E0100–E01EF） |
| `CCAC_SKIP_SYMBOL` | 符号、装饰符号与 emoji（Unicode S*） |
| `CCAC_SKIP_PUNCT_SOFT` | 软分隔标点：`. * - _ ~ / , : @ 括号` 及全角形式 |
| `CCAC_SKIP_SENTENCE_END` | 句末标点（`。！？；!?;`），默认不启用 |

预设：

| 预设 | 组成 |
|------|------|
| `CCAC_FILTER_NONE` | `0`，严格匹配 |
| `CCAC_FILTER_SPACE` | `CCAC_SKIP_SPACE`，即原有的忽略空白模式 |
| `CCAC_FILTER_COMMON` | 空白 + 零宽 + 组合记号 + 变体选择符 + 符号 + 软标点 |
| `CCAC_FILTER_AGGRESSIVE` | `CCAC_FILTER_COMMON` + 句末标点 |

边界与限制：

- **换行永远是硬边界**，不会被跳过：`草\n你妈` 永远不会命中 `草你妈`。
- 句末标点默认也是硬边界。启用 `CCAC_SKIP_SENTENCE_END` 可以跨越它，
  代价是误报率上升。
- `max_skip` 限制一个词内**连续**跳过的字符数。`max_skip = 4` 时，
  `草.....你妈` **不会**命中 `草你妈`；传 `(size_t)-1` 表示不限（旧行为）。
- 硬边界只重置自动机状态，不重置字节流，因此 `草。你妈` 仍能命中
  `你妈` 这一词条。

匹配偏移指向原文：`s` 是第一个未被跳过的字符，`e` 是最后一个未被跳过
字符的下一位置，所以 `e - s` 可能包含内部噪声。用
`printf("%.*s", (int)(e - s), text + s)` 打印的是带噪声的原始命中片段。

过滤器属于自动机配置而非单次调用参数：必须在自动机为空时选定，之后
`ccac_build` / `ccac_add` 会被拒绝。如果需要同时保留严格词典和过滤词典，
请构建两个自动机（常见做法：严格命中高置信，过滤命中转人工复核）。

`ccac_set_skip_filter` 用于扩展内置类别之外的字符，也必须在插入首个词
之前调用，以保证建库与扫描使用同一套归一化规则。

`ccac_build_ignore_space` / `ccac_add_ignore_space` /
`ccac_match_ignore_space` 保留为 `CCAC_FILTER_SPACE` 且不限跳过的简写。

### 错误处理

默认拒绝非法 UTF-8：`ccac_build`、`ccac_add`、`ccac_match` 返回 `false`，
`ccac_match` 同时将 `*nmatch` 置 0。`ccac_build` 会先校验整个词表，因此
非法词不会造成部分写入。定义 `CCAC_SKIP_INVALID_UTF8` 可在包含头文件前
选择跳过非法字节/词并继续。

要重置词典，调用 `ccac_destroy` 后再调用 `ccac_init`。

### 匹配结果

采用标准 `[start, end)` 半开区间：
- `s` = 匹配词的第一个字节偏移
- `e` = 匹配词最后一个字节的下一位置（`e - s` = 词长）

```c
typedef struct ccac_match {
    size_t s;  // 原文中的起始字节偏移
    size_t e;  // 结束字节偏移 (e - s = 字节长度)
} ccac_match_t;
```

```
// 示例：在 "ushers" 中匹配 "he"
//   u s h e r s
//   0 1 2 3 4 5 6
//       [2   4)     s=2, e=4 → text[2..3] = "he" ✓

printf("%.*s\n", (int)(match.e - match.s), text + match.s);
```

## ccac vs ccac1

| | `ccac.h` | `ccac1.h` |
|---|---|---|
| 子节点容器 | `cchashmap`（哈希表） | `ccmap`（红黑树） |
| 查找复杂度 | O(1) 平均 | O(log σ)，σ = 每个节点的子节点数 |
| 内存分配 | 桶数组（自动扩容） | 零内部分配 |
| 适用场景 | 字符集大、追求速度 | 内存受限、节点数少 |

两个头文件暴露**相同的公开 API**，切换只需改一行 `#include`。但内部布局
不同（哈希表 vs 红黑树），因此它们是**源码级兼容，而非 ABI 兼容**：
每个编译单元只能包含其中一个变体，也不要把不同变体编译出的目标文件链接
在一起。

## 文件结构

```
ccac/
├── ccac.h           # 哈希表变体
├── ccac1.h          # 红黑树变体（源码兼容）
├── 3rd/ccalg/       # [git submodule] 容器 + unicode 编解码器
├── 3rd/utf8proc/    # [git submodule] 仅用于编解码器基准对比
├── CMakeLists.txt   # 构建系统
├── AGENTS.md        # AI Agent 规范参考
├── docs/
│   └── ac-diagrams.md
├── tests/           # 测试套件
│   ├── test_ccac.c
│   ├── test_ccac_robust.c
│   ├── test_ccac_stress.c
│   └── test_unicode.c
├── bench/           # 性能对比
│   ├── bench_ccac.c
│   └── bench_codec.c
└── scripts/         # 数据生成
    ├── gen_words.py
    └── gen_stress_text.py
```

## 性能

参考测试（Apple x86_64，Clang `-O2`），50,000 中文词 / 3 MB 文本：

| 指标 | 数值 |
|------|------|
| 构建速度 | 约 555,000 词/秒（50k 词约 90 ms） |
| 搜索吞吐量 | 约 48 MB/s（102,750 个匹配约 62 ms） |
| 召回率 | 100% |
| 搜索复杂度 | O(n + z)，与字典大小和词深度无关 |

具体数值随硬件变化。可在本机运行 `cmake --build build --target bench`
与 naive `strstr`、PCRE2 做对比。

## 工作原理

### 架构

```mermaid
flowchart LR
    A["UTF-8 文本"] --> B["ccunicode.h<br/>编解码器"]
    B -->|"UCS-4"| C["AC 自动机"]
    D["词表"] --> E["构建 Trie"]
    E --> F["失败链接<br/>(BFS)"]
    F --> C
    C --> G["匹配<br/>(偏移量)"]
```

### Trie 与失败链接

以字典 `{he, she, his, hers}` 为例：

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

**●** = 终端节点（字典词的结束）。虚线 = 失败链接。

### 搜索示例

在文本 `"ushers"` 中搜索上述字典：

```mermaid
sequenceDiagram
    participant T as 文本
    participant AC as AC 自动机
    participant M as 匹配结果
    
    T->>AC: pos=0 'u'
    AC-->>AC: root → 无 'u' → 停在 root
    
    T->>AC: pos=1 's' → root 子节点 's'
    T->>AC: pos=2 'h' → s→h (sh 节点)
    
    T->>AC: pos=3 'e'
    AC-->>AC: sh→'e' ✦ she (终端!)
    M-->>M: ✅ [1,4) = "she"
    AC-->>AC: she→fail→he (终端!)
    M-->>M: ✅ [2,4) = "he"
    
    T->>AC: pos=4 'r' → he→r (her 节点)
    
    T->>AC: pos=5 's'
    AC-->>AC: her→'s' ✦ hers (终端!)
    M-->>M: ✅ [2,6) = "hers"
    AC-->>AC: hers→fail→s (非终端，停止)
```

### Trie 结构

每个节点存储一个 UCS-4 码点。终端节点记录字典词的原始 UTF-8 字节长度，用于 O(1) 计算匹配起始偏移。子节点查找通过哈希表或红黑树实现。

### 失败链接

从根节点一次 BFS 构建：对每个节点 `v` 及其在码点 `x` 上的子节点 `c`，沿 `v->fail` 上溯直到找到含 `x` 子节点的节点（或根），然后设置 `c->fail`。总耗时 O(节点数)。

### 输出链接

每个节点还保存 `out`，指向失败链上最近的终端节点。搜索时只沿 `out` 链
输出匹配，因此即使词典包含很长的词，扫描仍为 O(n + z)。`out` 在同一次
BFS 中填充，每个节点只多一个指针。

### ccunicode.h 编解码器（来自 ccalg）

来自 ccalg 子模块的 UTF-8 ↔ UCS-4 实现（`3rd/ccalg/include/ccunicode.h`）：

| 函数 | 方向 |
|------|------|
| `ccunicode_to_codepoint(str, len, &val)` | UTF-8 → UCS-4 |
| `ccunicode_from_codepoint(val, str, &len)` | UCS-4 → UTF-8 |

性能设计：ASCII 快速路径、256 字节首字分类查表、fall-through switch 展开续字节处理。遵循 Unicode 18.0 / RFC 3629 规范。

## 许可证

BSD 3-Clause © CandyMi
