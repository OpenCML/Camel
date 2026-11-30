# `prl` 的分叉账：提交的、被池取走的、由等待者自己跑的

来源：`std::prl` 的现有参数 `stats=true`，它在本跑结束时往 stderr 写一行
`[prl] offered={} taken={} inlined={}`（`src/stdlib/std/prl/taskflow.cpp:1399-1403`；
`offered = forks.calls`、`taken = forks.taken`、`inlined = offered - taken`；
计数点 `src/stdlib/std/prl/handoff.cpp:240`（`taken`）与 `:382`（`calls`），结构 `handoff.h:101-108`）。
`diag=true` 的 `[taskflow] fork:` 行（`taskflow.cpp:1347-1355`）打同一组数，本页不重复贴。

**本页没有加任何计数探针**：三条数都是现成的，树未改（`git status` 只有仓库根 16 个未跟踪残留，
`git log origin/integration..HEAD` 空）。构建机只计数、不计时，本页没有任何时间读数。

**结论先说**：那条"分叉大多没被池里的线程取走、最后由等待的调用者自己跑"的线索**否掉**——
`P ≥ 2` 时 `taken = offered`、`inlined = 0`。否掉它的时候露出的是另一件事：
**提交的分叉数本身塌成常数，且不随 `P` 增长**。

## 一、全表（三程序 × P；除注明外均 `block` 默认）

程序与规模：`merge_sort_pure --arg n=200000 --arg block=16`、`binary_trees`（`benchmarks/classic/binary_trees/main.cml`，无参）、`fib`（无参）。

| 程序 | `-t` | `offered`（提交） | `taken`（池取走） | `inlined`（等待者自己跑） |
|---|---|---|---|---|
| `merge_sort_pure` | 1 | 0 | 0 | 0 |
| `merge_sort_pure` | 2 | 0 | 0 | 0 |
| `merge_sort_pure` | 4 | 0 | 0 | 0 |
| `merge_sort_pure` | 8 | 0 | 0 | 0 |
| `merge_sort_pure` | 16 | 0 | 0 | 0 |
| `binary_trees` | 1 | 393 210 | 0 | 393 210 |
| `binary_trees` | 2 | 6 | 6 | 0 |
| `binary_trees` | 4 | 6 | 6 | 0 |
| `binary_trees` | 8 | 6 | 6 | 0 |
| `binary_trees` | 16 | 6 | 6 | 0 |
| `fib` | 1 | 2 692 537 | 0 | 2 692 537 |
| `fib` | 2 | 1 | 1 | 0 |
| `fib` | 4 | 1 | 1 | 0 |
| `fib` | 8 | 1 | 1 | 0 |
| `fib` | 16 | 1 | 1 | 0 |

读数来源全是同一条命令改 `-t` 与程序：`camel <case> <args> std::prl -t <N> stats=true`。

- **`merge_sort_pure` 五行全 0**：该程序在 P=1 与 P=16 上都**没有任何托管分叉**（它不走字节码交接那条路，
  其 `main` 因带循环被逐节点求值），故本页对它只能记"无分叉"，不能记"分叉没被取走"；
- **`binary_trees`、`fib` 在 P=1 上 `offered` 是百万级**，`taken = 0`、全部 `inlined`——
  池里只有一个线程时，提交的调用当然都由当前线程跑完；
- **`P ≥ 2` 后 `offered` 掉到 6 与 1**，而 `taken = offered`、`inlined = 0`。

## 二、否掉线索：`P=1` 与 `P ≥ 2` 的对照

| 程序 | 量 | `-t 1` | `-t 2/4/8/16` | 变化 |
|---|---|---|---|---|
| `binary_trees` | `offered` | 393 210 | 6 | **→ 6** |
| `binary_trees` | `taken` | 0 | 6 | 0 → 6 |
| `binary_trees` | `inlined` | 393 210 | 0 | **→ 0** |
| `fib` | `offered` | 2 692 537 | 1 | **→ 1** |
| `fib` | `taken` | 0 | 1 | 0 → 1 |
| `fib` | `inlined` | 2 692 537 | 0 | **→ 0** |

⇒ 线索的两半都不成立：**没有"没被取走"的分叉**（`P ≥ 2` 时 `inlined = 0`），
也**没有"等待者替池跑"的量**（同左）。

**工作没变的三条凭证**（同规模、同程序，`-t 1` 与 `-t 4` 逐条相同）：
1. **输出逐字相同**：`binary_trees` 三轮都是 `393213` / `786423`；`fib` 是 `832040`；
2. **分配次数相同**：`binary_trees` 两侧 `allocations 1 572 877 calls`
   （`std::profile opstats=true` 打在调度 pass **之前**取到的行）；
3. **算子调用次数相同**：同两侧 `operator calls 5 111 826`
   （同一份 `opstats` 输出；差异只在时间，而本页不报时间）。

## 三、"并行上限 ≈ `offered + 1`" 的推导

1. 池线程能并行执行的工作，只能是 `taken` 那一部分：`taken = 6`（`binary_trees`）、`= 1`（`fib`）；
2. 其余工作在提交它的线程上顺序跑完：`inlined`（`P ≥ 2` 为 0）与提交线程自己的骨架；
3. 每次 `taken` 占用一个线程，另加调用线程 1 个 ⇒ **同时有用的线程 ≤ `offered + 1`**：
   `binary_trees` ≤ 7、`fib` ≤ 2——**这个上界与 `-t` 无关**（`-t` 16 时 `offered` 仍为 6 与 1）。

代码原文（`src/stdlib/std/prl/handoff.cpp:273-277`）：
```
// A taken call runs its activation whole, on this thread: no fork is offered from here. A
// worker that waits for a child of its own would hold a thread the pool needs for that very
// child, and with every worker waiting on a call that is still queued the run stops -- a
// waiting join has to be able to run the work it waits for before a split can go deeper
// than one level (the next step of the granularity work, not this one).
```
即：被取走的调用在它所在的线程上**整段跑完**，**不再从那里提交分叉**；`handoff.cpp:281-286`
再补一句"whichever thread runs it"，并用 `FastVmForkScope noNestedForks` 把这个不变量做成钩子的事实
（`handoff.cpp:286`）。所以并行度只有**一层**：`offered` 就是这一层的宽度。

## 四、与窗口的台阶对上（用读数，不推）

窗口读数在 `internal/reports/2026-12-01-w4-prl-window-readings.cn.md`：

| 程序 | `T_S` | `T_1` | `T_P(16)` | 台阶 |
|---|---|---|---|---|
| `binary_trees` | 0.5020 | 0.7247 | 0.8637 | P ≥ 2 后停在 0.86 s 附近（`0.8673 / 0.8578 / 0.8731 / 0.8637`） |
| `fib` | 0.1259 | 0.2303 | 0.1324 | P ≥ 2 后回到 `T_S` 附近（`T_S/T_P(16) = 0.95`） |

与本页的对应：
- `binary_trees` 能并的只有 **6 个任务**，`P` 从 2 加到 16 时 `offered` **一直是 6**（第一节表），
  所以 `T_P` 在 P ≥ 2 之后**没有可变的量**，窗口里读到的就是同一个台阶 `0.86 s`；
- `fib` 能并的只有 **1 个任务** ⇒ 最多 2 个线程有用，`P ≥ 2` 之后的差只剩调度与分配的开销，
  于是 `T_P(16)` 回到 `T_S` 附近（0.1324 对 0.1259）。
- 换句话用读数说：**加线程没有可加的活**——不是线程不来，是提交的分叉数是常数
  （`offered` 6 / 1，`P` 从 2 到 16 不变）。

## 五、论文能引什么

1. 本页的 `offered / taken / inlined` 是**计数**，可以引；
2. 但由第一节表可知：`prl` 在本组程序上的**并行度受设计限制**——并行宽度 = 第一层提交的分叉数
   （`binary_trees` 6、`fib` 1），**与 `P` 无关**；
3. 因此 RQ1 的 `prl` 一列若要写"加速"，**必须同时写有效线程上限**
   （`binary_trees` ≤ 7 线程、`fib` ≤ 2 线程，且 `merge_sort_pure` 无分叉、并行度 1），
   否则"用了 16 个线程"会被读成"16 个线程都在干活"，是误导；
4. `merge_sort_pure` 那一行要单独写：它在 `prl` 上**没有托管分叉**（`offered` 恒 0），
   它的时间差来自逐节点求值与分配，不是并行。

## 附：本页没做的事

- **没有改实现**，也没有加探针；`handoff.cpp:273-277` 自己写明"更深一层的分裂是 granularity work 的下一步"，
  那是设计决定，不属本页；本页不写"应该改成递归分叉"这类话；
- 没有锁等待计数（`std::prl` 没有该计数），也没有任何时间读数（构建机只计数）。