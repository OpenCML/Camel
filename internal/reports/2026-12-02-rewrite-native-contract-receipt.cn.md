# 契约页 `rewrite-native` 一行：填表回执（占位不是记录）

- 页别：**回执**。契约页本体（`internal/plans/2026-12-01-paper-data-contract.cn.md`）与 `docs/` 未动。
- 尖：`0e3220272705`（构建机树 `0e32202727`；计数都在那棵树上量的）
- 一张表交一行：`rewrite-native`（图 rewrite-quality，20 个占位）

---

## 一、契约页那一行（原文，供对照）

`internal/plans/2026-12-01-paper-data-contract.cn.md:25`

```
| `rewrite-native` | stage, lines_lang, lines_cxx, same_graph_pct, time_ratio, run_ratio | 图 rewrite-quality | 20 | |
```

同页 `:38`

```
- `rewrite-native` 的 lines 两列与 same_graph_pct 一列有记录（47/57/26 对 423/102/81；87.7、95.2、99.8），冻结尖上重读后核对。
```

拆成列：`lines_lang` = **47/57/26**，`lines_cxx` = **423/102/81**，`same_graph_pct` = **87.7/95.2/99.8**。

## 二、判词（本回执的核心一句）

> **契约页这一行的三个数是占位（mock），不是记录；`benchmarks/cc/paper-data/paper-data.mjs:354-359` 也自认读不出 per-stage 行数。**

契约页 `:38` 把三列写在同一句里、**没有标 "mock"**，读的人会以为它们是量测记录。实际出处：

```
internal/plans/paper-data-mock/rewrite-native.csv:1
# mock data: invented to show the layout; not a measurement (eval/DESIGN.md)
```

该表三行（与契约页六个字一字不差，另带没人引的两个比值）：

```
fold,47,423,87.7,7.4,1.02
cse,57,102,95.2,6.5,1.01
dce,26,81,99.8,4.1,1.0
```

生成脚本 `internal/plans/paper-data-mock/make_mock.py:167-172` 里这组数的变量名就是 `nat`（假数）。

⇒ **`47/57/26`、`423/102/81`、`87.7/95.2/99.8` 出自 `internal/plans/paper-data-mock/rewrite-native.csv:1`，该文件首行自述 `# mock data: invented to show the layout; not a measurement`，任何一处不得引用。**

生成器自认（`benchmarks/cc/paper-data/paper-data.mjs:354-359`）：

```
lines_lang: 'no page carries a line count per rewrite stage: the sizes in the tree are per file group (552 against 8768 and 5504)'
lines_cxx: 'as lines_lang'
same_graph_pct: 'the agreement page reports two units, per function and per document; neither is per stage, and the paper must pick one'
time_ratio: 'no page carries a per-stage time ratio'
run_ratio: 'as time_ratio'
```

## 三、五列各自怎么填

| 列 | 回执 | 依据 |
|---|---|---|
| `stage` | 有（fold / cse / dce） | 对子表与 E3 页的 stage 名 |
| `lines_lang` | **本稿不填** | 无 per-stage 配方：Lang 六个遍共 **1 个文件**（`src/stdlib/opt.cml`，729 行），切不出三行 |
| `lines_cxx` | **本稿不填** | 同上：C++ 27 文件、无逐遍划分 |
| `same_graph_pct` | **可填，但必须选单位**（见四） | E3 页，树 `16983cd4dc` |
| `time_ratio` / `run_ratio` | **本稿不填**（占位，需窗口） | `paper-data.mjs:358-359` |

## 四、`same_graph_pct` 的口径（收成两句）

- **函数级**：合计 **4635/5110 = 90.70%**；或按 stage 三格：fold/plain **87.74%**、cse/plain **96.01%**、dce/plain **100.00%**。
- **文档级 74.44%（1089/1463）** 只能作为"另一种单位"**并列**，不许与函数级混算。
- 图注必须写明**单位**（函数级 / 文档级）与**哪一列**（plain / after_inline）。
- 树标 **`16983cd4dc`**——那是 `internal/reports/2026-11-30-e3-the-opt-corpus-two-units.cn.md` 自己那一页的尖，**不是今天的尖**。
- 出处：`internal/reports/2026-11-30-e3-the-opt-corpus-two-units.cn.md:29-49`。

## 五、行数两列不填；"规模"事实留给决策者

当尖实测（`awk 'END{print NR}'` 物理行，构建机树 `0e32202727`）：

- **Lang：`src/stdlib/opt.cml` 1 个文件 / 729 行**（覆盖 fold、cse、dce、inline、algebra、saturate 六个遍）
- **C++：`src/stdlib/std/cxx/opt/**` 27 个文件 / 8,999 行**；其中四遍实现面（`generic/*` + `inline/engine.cpp` + `constant_bytes.cpp`）**9 个文件 / 6,023 行**

**这是"规模"事实，不是契约的 per-stage 列。**

> **若改画可用这一对**：`opt.cml` 1 文件 729 行 对 C++ 27 文件 8,999 行（实现面 9 文件 6,023 行）——当尖实测，要改图由决策者定。

## 六、同一族的数还有第三个版本，同样过期

那句 `552 against 8768 and 5504` 的出处是 **2026-11-28** 的读数：

`internal/reports/cc-eval-prelim/2026-11-28/summary-B-rewrite-quality.md:65-71`

```
| side | what | files | lines |
| Camel | `src/stdlib/opt.cml` (`fold`, `cse`, `inline`, `dce`) | 1 | 552 |
| C++ | `src/stdlib/std/cxx/opt/**` | 27 | 8768 (wc -l 是应使用的数) |
| C++ | of which the four rewrites' implementation surface (`generic/*`, `inline/engine.cpp`, `constant_bytes.cpp`) | 7 | 5504 |
```

当尖已长到 **729 / 8,999 / 6,023** ⇒ **同一族的数有第三个版本（552 / 8,768 / 5,504，树 11-28），同样过期，不得再引。**

三个版本并列（只为说明"别引错"，三版都不进论文）：

| 版本 | 树 / 日期 | Lang | C++ 全组 | 实现面 | 性质 |
|---|---|---|---|---|---|
| 契约页引的 | 未署 | 47/57/26 | 423/102/81 | — | **mock（不得引用）** |
| 11-28 记录 | `cc-eval-prelim/2026-11-28` | 552 | 8,768 | 5,504 | 真实读数，**已过期** |
| 当尖判词用 | `0e32202727`（2026-12-02） | 729 | 8,999 | 6,023 | 真实读数，**文件组粒度** |

## 七、给决策者的一句话

`rewrite-native` 的行数两列**本稿不填**（无 per-stage 配方；只有文件组 `729 / 8,999 / 6,023` 的当尖数），份额列**可填**（函数级 90.70%，或 plain 列三格，带树 `16983cd4dc`，并写明单位与配置列）；`time_ratio`/`run_ratio` 本稿不填。契约页那九个数与 11-28 那三个数**都不得进论文**。
