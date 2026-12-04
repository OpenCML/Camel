# `RQ2-7`（`115-7`）· N3：同一遍、两处读（初读，构建机）

**N3 是"同一遍、两处读"**：命令行对**整个程序**施加一遍，程序内对**它的一个函数**施加**同一个实现**，两处读出来的图**逐函数**比同构，另比程序的输出。这与"两套实现比一比"（`std::cxx::*` 对 `opt::*`）是**两个问题**，后者已改挂 `../rq3-o3/`；两页互指、不拼一张表。

**一句话**：`test/cases/opt` 下走到 **275** 个 `.cml`，其中 **237** 个产生了行（另 **38** 个没有可施加的顶层函数，只记在 notes 里），共 **1374** 格（函数 × 遍）。量到两侧都有图的 **1062** 格里 **1028** 格同构（**96.8%**）；**162/237** 个程序"量到的每一格都同构"；**312** 格**没量到**（原因见下，**不能拿 1374 当分母**）。

## 计数

| 遍（两侧同一个实现） | 量到的格 | 同构 | 不同构 |
|---|---|---|---|
| `opt::fold` | 356 | 344 | 12 |
| `opt::cse` | 327 | 317 | 10 |
| `opt::dce` | 379 | 367 | 12 |
| **合计** | **1062** | **1028** | 34 |

- 输出一致：**1320/1374** 格（`same_output`，与同构分列）。
- 逐格明细在 `n3-opt-cases.csv`（`program,function,pass,exit_plain,exit_cli,exit_wrap,same_graph,same_document,same_output,detail`），未量到的程序逐条在 `n3-opt-cases.notes.txt`。

## 没量到的 312 格，按原因分（照实列，不记成"不同构"）

| 原因 | 格数 |
|---|---|
| the wrapper programme did not compile or run | 192 |
| the function's block was not in one of the two dumps | 77 |
| the case itself does not exit 0 | 39 |
| the run was killed at the timeout | 4 |

**最大那一类要单独说**：包装程序把一遍施加到"函数值"上时，这一版构建里**类型对不上**——

```
cli exit 0, wrapper exit 1: camel: internal error: the value the graph 'opt::cse<(n: int) => int>' hands on has type '((n: int) => int)!', and the graph declares '((n: int) => int pure)!'; 
```

这是**程序内施加一遍**这条路自身的失败（`internal error`），不是"两处读出来不一样"。它影响 192 格、分布在若干程序上，**决策者若要 N3 全覆盖，这条得先修**；本页不修、不绕过（换写法就成了另一个实验）。

## 不同构的 34 格长什么样

样例：

```
test/cases/opt/adb67e081/rc00_seed27.cml :: r10 :: cse
graph: node count mismatch: actual=14, expected=20; 
```

两侧节点数不同，说明**命令行那一遍作用在整个程序上**（调用点、同一函数的其它读者会一起参与），而**程序内那一遍只作用在那一个函数自己的图上**——这是 N3 这一问在设计上就带着的不对称，本页只记数，不判哪一侧对。

## 怎么量的

驱动 `internal/reports/cc-prelim/tools/rq2-7-n3.mjs`（带 `--help`，在本仓）：

1. 每个用例程序先按原样跑一次（`std::fvm`），**只把 `exit 0` 的算进来**；
2. 解析顶层函数；对每个函数、每个遍，生成**包装程序**：用例源码原样保留，把 `main` 改名 `main_set_aside`，新写一个 `main` 用 `match f->opt::fold { … }` 施加同一遍，再用 `gir` / `jgir<canonical: true>` 打出来（写法照 `optimizer/probe_inprog.cml`）；
3. 命令行一侧：`camel <用例> opt::fold std::gir std::nop` 与 `… std::jgir canonical=true`；
4. **逐函数取图**：两侧都按 `subgraph cluster_*` 的**标签**认函数（按缩进配对，外层的簇不会被切在内层上），交给仓里自己的 `test/tools/gir-dot.mjs#compareGirDotIsomorphic`（节点签名 + 边签名）；
5. 另比输出：`camel <用例> opt::fold std::fvm` 对 `camel <用例> std::fvm`。

```
node internal/reports/cc-prelim/tools/rq2-7-n3.mjs --bin $CAMEL_HOME/bin/camel --out ~/camel-work/rq27-n3-full --jobs 14
```

## 两个标尺，为什么同构那个说了算

- **图（判据）**：`compareGirDotIsomorphic`，逐函数比结构。
- **规范文档（只记录）**：两侧 `std::jgir canonical=true` 的字节。**本表里 1062 格全是 `false`**——两侧是**两个不同的程序**（包装程序多了 `main`/`main_set_aside`、还 `import opt`），文档里的 `id`（`g2` 对 `g6`、`exit` `n0` 对 `n3`）与 `signature` 的类型表下标都是**文档内部的**，同一个四节点图在两个文档里必然长得不一样。**拿文档字节当判据会把每一格都判成不同构**，所以列里留着它、判据用图。这一点是本页最容易被误读的地方。

## 口径与限制

- 初读：构建机 `tangshan88`、**不计时**、每格一次；读数树 `camel-work/merge-seat-1` `23a9ca7c9c`（Release、`dirty=false`），取值时尖 `0a00617d73`、该树是祖先差 56 笔。
- 一个包装只处理**一个函数**；用例 `main` 无法改名、包装编译不过、或函数块在某一侧不存在，都记"未计"并给原因。
- 本页不说哪一侧对；`同构` 只回答"两处读出的是不是同一张图"。
- 与 `../rq3-o3/` 的关系：那页是**两套实现**（`std::cxx::*` 对 `opt::*`）在命令行上的计数，两页**不可相加**。
