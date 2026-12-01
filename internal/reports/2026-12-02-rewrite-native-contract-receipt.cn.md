# 契约页 `rewrite-native` 一行：填表回执（**这些数是归档里的真记录**，不是 mock）

- 页别：**回执**。契约页本体（`internal/plans/2026-12-01-paper-data-contract.cn.md`）与 `docs/` 未动。
- 尖：`0e3220272705`（构建机树 `0e32202727`；本页的当尖计数都在那棵树上量的）
- 一张表交一行：`rewrite-native`（图 rewrite-quality，20 个占位）
- **2026-12-02 03:2x 更正**：本页第一版把这组数判成"mock、不得引用"，**错**。决策者指出它们是归档里 E3 的真记录（见 §二），Camel 树里只看得到 `make_mock.py` 抄进去的副本，我按"本树所见"下了判词。**本页已改**；D-1202-001 三④ 里"47/57/26 那组作废"一句由决策者撤回。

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

## 二、这组数的真出处（归档，不在本树）

**树/记录标识：`29ea0a011`**（`Camel-Archive` 下的 CC 论文归档）：

```
CC2027/eval/results/29ea0a011/summary.md
  :11-13  逐遍的 Lang / C++ 行数（fold / cse / dce 三行）
  :23-27  函数级同构份额 iso：514/586、558/586、585/586
CC2027/eval/results/29ea0a011/DELTA.md
  :30     注明 fold 的 423 含 foldFromTypes
```

**与契约页的对应关系（逐位吻合）**：`514/586 = 87.7%`、`558/586 = 95.2%`、`585/586 = 99.8%` ⇒ `same_graph_pct` 的三格就是这三条函数级比值（**函数级、`iso` 口径**，不是文档级）。

**为什么在 Camel 树里看起来像 mock**：`internal/plans/paper-data-mock/make_mock.py:167-172` 把这些**归档记录抄进了 mock 表**（变量名 `nat`），于是 `paper-data-mock/rewrite-native.csv:1` 同时带着"`# mock data: invented to show the layout; not a measurement`"这行头注释与真实的九个数。**树里能看到的只有副本，看不到归档原件**——这正是"归档记录不在本树"的典型形状。

⇒ **本页结论：`47/57/26`、`423/102/81`、`87.7/95.2/99.8` 可引，但必须带树 `29ea0a011`。**

## 三、冻结尖上重读的口径（决策者裁定）

1. **先照 E3 的方法逐遍数**：E3 怎么切"一个遍的行从哪算到哪"，**以 `summary.md:11-13` 与 `DELTA.md:30` 为准**（`fold` 那条含 `foldFromTypes`）；
2. **做不到再退到文件组粒度**，并把"退到了"报给决策者——**不许两种粒度混着写**；
3. 冻结尖上重读出来的数**带当尖的树 sha**，与 `29ea0a011` 那组并列时两棵树都要写。

## 四、当尖的文件组粒度事实（当尖实测，可作退路的那个粒度）

树 `0e3220272705`，构建机、只量计数：

| 项 | 值 | 命令 |
|---|---|---|
| `lines_lang`（Lang 六遍，**同 1 个文件**） | **729 行 / 1 文件**（`src/stdlib/opt.cml`） | `awk 'END{print NR}' src/stdlib/opt.cml` |
| `lines_cxx`（C++ 实现，`std/cxx/opt/**`） | **8,999 行 / 27 文件** | 逐文件 `awk 'END{print NR}'` 求和 |
| 其中四遍实现面 | **6,023 行 / 9 文件**（`generic/*` + `inline/engine.cpp` + `constant_bytes.cpp`） | 同上 |

**这是"规模"事实，不是契约的 per-stage 列**：Lang 六遍共用一个文件、C++ 27 个文件没有逐遍划分，所以文件组粒度**不可能**按 stage 切开。要改画成文件组图，由图的口径决定（决策者：**改成文件组粒度，同意**，图注写"文件组粒度、非逐遍"）。

## 五、第三个数版本（11-28），同样过期

`552 / 8,768 / 5,504`（`internal/reports/cc-eval-prelim/2026-11-28/summary-B-rewrite-quality.md:65-71`）：Camel `opt.cml` 1 文件 552 行；C++ 27 文件 8,768 行（`wc -l`）；四遍实现面 7 文件 5,504 行。当尖已长到 **729 / 8,999 / 6,023** ⇒ **11-28 那组不得再引**（三版并列时各带自己的树）。

| 版本 | Lang | C++ | 实现面 | 树 |
|---|---|---|---|---|
| E3 归档记录 | 47 / 57 / 26 | 423 / 102 / 81 | — | **`29ea0a011`（可引）** |
| 11-28 早读 | 552（1 文件） | 8,768（27 文件） | 5,504（7 文件） | 11-28（过期） |
| 当尖 | **729（1 文件）** | **8,999（27 文件）** | **6,023（9 文件）** | `0e3220272705` |

**注意三版的粒度不同**：E3 是**逐遍**（三个 stage 各一行），另两版是**文件组**。并列时不许把粒度混在一起说。

## 六、生成器自认的那段（是"生成器过期"，不是"数不存在"）

`benchmarks/cc/paper-data/paper-data.mjs:354-359` 写着：

```
lines_lang: 'no page carries a line count per rewrite stage: the sizes in the tree are per file group (552 against 8768 and 5504)'
same_graph_pct: 'the agreement page reports two units, per function and per document; neither is per stage, and the paper must pick one'
```

**读法更正**：这是**生成器只认识本树**时的自述（它只找到 11-28 那份文件组读数），**不等于归档里没有逐遍记录**——`29ea0a011` 里有。它同时也把 `same_graph_pct` 的"两个单位"问题写清了：**本稿取函数级**（决策者裁定）。

## 七、给填表人的四句

1. `lines_lang`/`lines_cxx` **可填**，写成"逐遍（E3 方法）"并带 **`29ea0a011`**；冻结尖重读不通再退文件组并报决策者。
2. `same_graph_pct` **可填**，**函数级**，三格 87.7 / 95.2 / 99.8（= `29ea0a011` 的 514/586、558/586、585/586）；文档级不填。
3. `time_ratio` / `run_ratio` 本稿不填（无记录，需窗口）。
4. 任何引用必须写清**哪棵树、哪种粒度**；**绝不允许**把 `29ea0a011` 的逐遍数与当尖的文件组数放进同一行。