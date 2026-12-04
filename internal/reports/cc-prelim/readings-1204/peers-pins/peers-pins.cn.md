# 对端的钉点：Energy-Languages 只覆盖 CLBG 那一半

**结论**：`perf-peers` 的 external 对端来自**两个**收藏；`greensoftwarelab/Energy-Languages` 的钉点
`1356528173d6bb07fb2512037c0ed8e2279ce440` **只与我们用到的 CLBG 那一半可比**，AWFY 的那 12 个对端
在它里面**一个都没有**。所以这个钉点既不能"确认"，也不是"钉错"——是**覆盖范围不同**。

## 钉点本身（可达性已核）

| 项 | 值 |
|---|---|
| 仓库 | `github.com/greensoftwarelab/Energy-Languages` |
| 钉点 | `1356528173d6bb07fb2512037c0ed8e2279ce440` |
| 提交时间 | `2022-02-27T21:04:35Z` |
| 提交说明 | `Update README.md (#29)` |
| 与"默认分支 2022-02-27 的头"一致 | 是 |
| 取值方式 | 工作站上已有该克隆（`D:\Temp\refs\energy-languages`，`HEAD` 即此 sha），**离线逐字节比**，不走网络 |

**路径口径（为什么不是"同名文件"）**：`perf-peers.meta.json` 里每条 external 的 `file` 是
`<收藏>/<语言>/<文件>` 形状——`benchmarks/…` 属 **AWFY** 收藏（钉 `23a67e76d396e0e28e877dbe3cff766f61b1b523`），
`clbg/…` 属 **CLBG** 收藏。Energy-Languages 的目录是 `<语言>/<benchmark>/<变体>`
（如 `Python/binary-trees/binarytrees.py`、`C++/n-body/nbody.gpp-8.c++`），**整棵树 895 个文件里没有
`benchmarks/` 前缀、也没有 `clbg/` 前缀**；`queens`/`sieve`/`permute` 在它里面各 0 个（`git ls-tree -r <pin>` 实测）。

## 三栏表：19 条 external 一条不漏

"行数"是**归一化行尾后**的 unified diff（本地 CRLF、钉点 LF）。"最接近可核"一列给的是 AWFY 钉点上的同名文件，供下一步出补丁用。

| prog | 语言 | meta 里的文件 | Energy-Languages 钉点 | diff 行数 | 对照的 EL 钉点文件 | 最接近可核（AWFY 钉点） |
|---|---|---|---|---|---|---|
| a2 | cpp | `clbg/C++/binarytrees.cpp` | **不同** | 57+/127− | `C++/binary-trees/binarytrees.gpp-9.c++` | — |
| a2 | cpython | `clbg/Python/binarytrees.py` | **不同** | 3+/5− | `Python/binary-trees/binarytrees.py` | — |
| a3 | cpp | `benchmarks/C++/src/queens.h` | **该提交里没有** | — | — | 不同 22+/26− |
| a3 | cpython | `benchmarks/Python/queens.py` | **该提交里没有** | — | — | 不同 29+/25− |
| a3 | node | `benchmarks/JavaScript/queens.js` | **该提交里没有** | — | — | 不同 16+/19− |
| a4 | cpp | `benchmarks/C++/src/permute.h` | **该提交里没有** | — | — | 不同 3+/3− |
| a4 | cpython | `benchmarks/Python/permute.py` | **该提交里没有** | — | — | 不同 3+/3− |
| a4 | node | `benchmarks/JavaScript/permute.js` | **该提交里没有** | — | — | 不同 3+/3− |
| b1 | cpp | `benchmarks/C++/src/mandelbrot.h` | **该提交里没有** | — | — | 不同 5+/1− |
| b1 | cpython | `benchmarks/Python/mandelbrot.py` | **该提交里没有** | — | — | 不同 2+/0− |
| b1 | node | `benchmarks/JavaScript/mandelbrot.js` | **该提交里没有** | — | — | 不同 1+/0− |
| b2 | cpp | `clbg/C++/nbody.c++` | **相同（仅行尾）** | 0 | `C++/n-body/nbody.gpp-8.c++` | — |
| b2 | cpython | `clbg/Python/nbody.py` | **相同（仅行尾）** | 0 | `Python/n-body/nbody.py` | — |
| b3 | cpp | `clbg/C++/spectralnorm.c` | **不同** | 42+/126− | `C++/spectral-norm/spectralnorm.gpp-6.c++` | — |
| b3 | cpython | `clbg/Python/spectralnorm.py` | **不同** | 5+/7− | `Python/spectral-norm/spectralnorm.python3-5.py` | — |
| b3 | node | `clbg/JavaScript/spectralnorm.js` | **相同（仅行尾）** | 0 | `JavaScript/spectral-norm/spectralnorm.node-2.node` | — |
| b4 | cpp | `benchmarks/C++/src/sieve.h` | **该提交里没有** | — | — | 不同 3+/3− |
| b4 | cpython | `benchmarks/Python/sieve.py` | **该提交里没有** | — | — | 不同 3+/3− |
| b4 | node | `benchmarks/JavaScript/sieve.js` | **该提交里没有** | — | — | 不同 3+/3− |

**计数**：相同 3 · 不同 4 · 该提交里没有 12 = 19。

## 那 4 个"不同"不是行尾，是改写版（材料包必须披露）

| 被跑的文件 | 与钉点差 | 改写性质 |
|---|---|---|
| `clbg/Python/binarytrees.py` | +3/−5 | 上游用 `multiprocessing`；这份是**单进程单线程**的同负载版（`check_tree` 递归与 `make_tree` 同构） |
| `clbg/C++/binarytrees.cpp` | +57/−127 | 上游走 Apache Portable Runtime（`apr_pools.h`），本机没有；这份是**只用标准库**的同负载版 |
| `clbg/Python/spectralnorm.py` | +5/−7 | 同负载，去掉上游的 harness |
| `clbg/C++/spectralnorm.c` | +42/−126 | 同负载，去掉上游依赖 |

⇒ **对端是改写版、不是上游原样**。另 3 个 CLBG 对端（`nbody.py`、`nbody.c++`、`spectralnorm.js`）
与钉点**只差行尾**，不作改写声明。这 4 个改写版**不属于** AWFY 那四支程序（a3/a4/b1/b4）的补丁对象。

## 给材料包的处置建议

1. Energy-Languages 钉点**只用于** `clbg/` 那 7 条：3 条仅行尾相同、4 条为改写版并附上表 diff 行数；
2. AWFY 那 12 条改用 **AWFY 钉点 `23a67e76…`** 作对照（补丁见 `benchmarks/rq1/crosslang/patches/`）；
3. 4 条改写版在材料里**披露"对端非上游原样"+ 改写理由 + diff 行数**。

## 读数来自哪

- 逐条清单直接取 `perf-peers.meta.json` 的 `kind=external`（19 条）；
- 比对明细：`D:\Temp\r1repro\energy\pin-compare-final.csv`，逐文件 diff 在同目录 `*.el.diff` / `*.awfy.diff`；
- 两个钉点的展开目录：`D:\Temp\refs\energy-languages`（HEAD = EL 钉点）、`D:\Temp\refs\awfy-23a67e76`（HEAD = AWFY 钉点）。