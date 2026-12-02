# `prl` 在这组程序上的四项成本候选（冻结后要修什么：设计页，不含实现）

来源读数：`internal/reports/2026-12-01-prl-fixed-overhead.cn.md`（同一棵树 `235ec3b17a`，
可执行 `out/latest/bin/camel.exe` 由 `a160d8b60e` 构建，程序 `benchmarks/classic/binary_trees/main.cml`）。
本页只写"如果要修，要付什么"，不写"应该改成 X"。

## 候选 1：每次 `make` 都组一遍三任务图

**读数**
```
[taskflow] graph 'make': 2 scope(s), 1 run as task graphs (3 tasks)
[taskflow] segments 'make': 2 segment(s), 3 chain(s), 3 operator(s)
[taskflow] segments 'make' segment 1 chain 0: 2 item(s)   （chain 1、2 同为 2 item）
std::fvm stats= 的 executed 计数：make = 3 145 695，check = 9 830 304
```
调用 3 145 695 次，每次调用的任务图都是同一形（2 scope、1 段、3 链、每链 2 item）。

**猜的机制**：图与段的划分只由**图的形状**决定（`2 scope(s)`、3 条链的位置），而 `make` 的形状
在同一个程序里不随参数变——于是每次调用都在重算同一份划分，并在调度器上重建一次 3 任务的扇出/汇合。

**要验它需要什么读数**
1. 同一程序里 `make` 的划分**是否逐次相同**：需要在 `segments=true` 的输出上对**两次调用**做逐字比较
   （今天只打一次决策，没有"每次调用"的对照）；
2. 组图成本占 `make` 调用成本多少：需要"每组一次图"的计时探针（今天的分相只有 `exec:plan`，
   它按图统计，看不出每次调用）；
3. 驻留的键该是什么：需要**形状的指纹**（scope/段/链结构 + 算子种类），今天没有这个指纹的输出。

**修它要动哪一层**：调度器的**计划**那一层（`std::prl` 的计划生成：把"每次激活现建"改成"按形驻留"）。
前置：形状不依赖本次参数（上面第 1 条要验的就是它）；若形状随参数变，驻留就要按形状分桶，
内存与失效规则都要另立。
代价：`docs/design/parallel-scheduling/README.cn.md:84`（"粒度：静态下限加惰性二分拆分，不再每次激活现建任务图"）
已经把这一条列在施工顺序第 3 步——**今天没有做**，本页不改。

## 候选 2：每轮多付的算子调用到底是什么

**读数**（`std::profile opstats=true` 必须在调度 pass 之前写；两端逐项）

| `fvm -t 1` 算子 | 调用 | | `prl -t 1` 算子 | 调用 |
|---|---|---|---|---|
| `:op/access_key` | 3 145 715 | | `:op/access_key` | 3 145 715 |
| `:op/access` | 786 430 | | `:op/access` | 786 430 |
| `:struct/len_arr` | 393 213 | | `:struct/len_arr` | 393 213 |
| — | — | | **`:op/eq_l`** | **393 213** |
| — | — | | **`:op/sub_l`** | **393 210** |

合计：`fvm` 4 325 386、`prl` 5 111 826，差 **786 440**；上表两行 `393 213 + 393 210 = 786 423`，
即**多出来的不是"一个算子调和"，是两个算子**：`:op/eq_l`（循环的比较）与 `:op/sub_l`（循环的减一）。

**猜的机制**：`check` 与 `main` 在 `prl` 上是**逐节点求值**（`it has a loop`），所以每轮的比较与自减
各算"一次算子调用"；`fvm` 把这两个循环跑在字节码里（`fvm:bytecode` 那一相），不逐次计成算子调用。
⇒ 这条属于**每轮固定成本**，不是"工作重复"（分配次数两端逐字相等：1 572 877）。

**要验它需要什么读数**：逐轮的算子序列（今天只有汇总计数）；以及 `check`/`main` 在 `prl` 上的
"逐节点"与"字节码"两条路的对照（见候选 4）。

**修它要动哪一层**：两条路各有一条：
- 若认为该走字节码：动 `std::prl` 的**串行图判定**（今天 `check` 已经这样做了，`main` 没有）；
- 若认为该保留逐节点：把比较与自减**并进上一个算子**属优化管线的事（`std::opt` 一层），不是调度器；
- 无论哪条，**"少一次算子调用"本身不是判据**——判据是每轮成本下降且输出不变。

## 候选 3：`P ≥ 2` 时分配器内时间 71 → 523 ms

**读数**
```
std::fvm  -t 1   allocations 1 572 877   inside the allocators  63.14 ms
std::prl  -t 1   allocations 1 572 877   inside the allocators  71.02 ms
std::prl  -t 8   allocations 1 572 877   inside the allocators 522.91 ms
算子内时间：150.34 / 181.03 / 198.67 ms（三档基本持平）
```
**这不是锁计数的读数**：`std::prl` 没有锁等待/重试的计数参数（`docs/cli.md:302` 的 `std::prl` 一行
只有 `linear / fanout_all / diag / segments / bytecode / gc_stats / gc_stress / blocking_leaves`）。
这里读到的是**分配器内时间随 P 增长**，分配**次数**三档完全相同。

**猜的机制**（未验）：多为多线程共用一个分配路径时的串行化或缓存行争用；单凭时间不能定成锁。

**要验它需要什么读数**：锁等待/重试计数、每次分配的平均等待、以及"每 worker 一份分配路径"的前后对照。
前两项今天的运行时**没有**计数点，要加探针（**改实现**，本格不做）。

**修它要动哪一层**：分配器/线程本地缓存那一层（`src/kernel/.../mm`），不是调度器。
代价：`docs/design/parallel-scheduling/README.cn.md:85` 的施工顺序第 4 步"去锁：计划与轻重判断进事实层，
帧池每线程一份"已经把这一条列在后面；**在拿到锁计数之前，任何"改成 X"都是猜**——本页不写。

## 候选 4：`check` 在 `prl` 上跑字节码，是决策不是缺陷

**读数**
```
[taskflow] graph 'check' is evaluated node by node: it has a loop
[taskflow] graph 'check' is one sequential run: runs as bytecode (it has a loop and nothing to fork)
[taskflow] graph 'make'  : 2 scope(s), 1 run as task graphs (3 tasks)
std::fvm stats= 的 executed：check = 9 830 304
```
**这是不是正确行为**：从读数看**是决策，不是缺陷**——`check` 有一个循环、且没有可扇出的东西
（`nothing to fork`），调度器因此把它交给字节码；这是 `docs/cli.md:302` 里 `bytecode: bool = true`
的默认路径。它与候选 2 的关系：`check` 走字节码、`main` 没走，所以同一份循环比较在两者上计法不同。
**要验它需要什么读数**：`main` 为什么没有走字节码（`diag` 只给了 `stays on the scheduler: it calls a
function value`，没给"为什么不交给字节码"的判定理由）；这需要 `diag` 多打一条理由，属**加读数不改行为**。
**修它要动哪一层**：若要统一，动 `std::prl` 的串行图判定；但今天没有读数显示它错——
**这一条不改也能解释候选 2，所以它本身不是候选修法**。

## 小结（按"要付什么"排序）

| # | 成本 | 今天的读数 | 要动哪一层 | 前置读数 |
|---|---|---|---|---|
| 1 | 每次调用组图（3.1M 次） | `1 run as task graphs (3 tasks)` × 3 145 695 | 调度器计划层 | 形状指纹、逐次调用是否同形 |
| 2 | 每轮两个额外算子调用 | `:op/eq_l` 393 213 + `:op/sub_l` 393 210 | 串行图判定或优化管线 | 逐轮算子序列 |
| 3 | P≥2 分配器内时间 ×7.4 | 71.02 → 522.91 ms，次数不变 | 分配器/线程本地缓存 | **锁等待计数（今天没有）** |
| 4 | `check` 跑字节码 | `nothing to fork` ⇒ 字节码 | （不改；解释用） | `main` 不走字节码的理由 |

四项都**没有**给出"应该改成 X"：每一项都要先补一条今天没有的读数（形状指纹、逐轮序列、锁计数、
判定理由），否则改法是猜。