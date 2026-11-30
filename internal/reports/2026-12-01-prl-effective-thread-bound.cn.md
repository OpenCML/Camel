# `prl` 的有效线程上限：`offered + 1`

## 一、一句话结论

`P ≥ 2` 时 `prl` **提交的分叉数塌成常数**（`binary_trees` **6**、`fib` **1**、`merge_sort_pure` **0**），
不随工作线程数增长；因此**有效线程上限 = `offered + 1`**：`binary_trees` **7**、`fib` **2**、
`merge_sort_pure` **1**。这不是缺陷线索，是分叉规则的直接后果——代码原话
（`src/stdlib/std/prl/handoff.cpp:273-277`）：

```
// A taken call runs its activation whole, on this thread: no fork is offered from here. A
// worker that waits for a child of its own would hold a thread the pool needs for that very
// child, and with every worker waiting on a call that is still queued the run stops -- a
// waiting join has to be able to run the work it waits for before a split can go deeper
// than one level (the next step of the granularity work, not this one).
```

同一处再说明一次"无论哪个线程跑"（`handoff.cpp:281-286`），并把这条不变量做成钩子的事实：

```
// No fork is offered from a taken call, whichever thread runs it: a worker that waited for a
// child of its own would hold the thread the pool needs for that very child, and the
// caller that ran it here would wait inside the wait it is already in. The scope says so
// to the interpreter -- the invariant above, made a fact of the hook rather than of the
// thread the activation happens to run on.
const FastVmForkScope noNestedForks({});
```

⇒ 并行只有**一层**：第一层提交多少个分叉，就最多有多少个线程同时在干活。
计数来源：`std::prl stats=true` 的 `[prl] offered=… taken=… inlined=…`
（`src/stdlib/std/prl/taskflow.cpp:1399-1403`；计数点 `handoff.cpp:240`、`:382`）。

## 二、三行表

计数列在 `P ≥ 2` 上取（`-t 2/4/8/16` 逐档相同）；`T_1 / T_S` 是**工作站窗口**
（2026-12-01 04:40:10–04:41:23，**绑核 CPU 2**、`HIGH_PRIORITY_CLASS`、高性能电源计划）
里 `std::prl -t 1` 与 `std::fvm -t 1` 的中位之比，**离散 ≤ 8.0%**（该窗口逐格最大离散；
见 `2026-12-01-w4-prl-window-readings.cn.md`）。

| 程序 | `offered` | `taken` | `inlined` | 有效线程上限 = `offered + 1` | 窗口内实测 `T_1 / T_S` |
|---|---|---|---|---|---|
| `binary_trees` | 6 | 6 | 0 | **7** | 0.7247 / 0.5020 = **1.444** |
| `fib` | 1 | 1 | 0 | **2** | 0.2303 / 0.1259 = **1.829** |
| `merge_sort_pure` | 0 | 0 | 0 | **1** | 1.4664 / 1.4408 = 1.018 |

计数由 `internal/tools/prl-width.ps1` 复核（`-SelfTest` 9/9 PASS），其三程序 × 五档输出与上表逐格一致。

## 三、论文里要照写的两句

1. **`binary_trees`**：`prl` 比顺序引擎**慢**——`T_1 / T_S = 0.7247 / 0.5020 = 1.444`；
   **平台期从 `P = 2` 开始**（`T_P` 在 `P = 2、4、8、16` 上是
   `0.8673 / 0.8578 / 0.8731 / 0.8637` 秒，与 `-t` 无关），因为能并的只有 6 个任务 ⇒ 有效线程上限 7。
2. **`merge_sort_pure`**：这一格写 **"没有并行发生（没有托管分叉）"**——它的 `offered` 在
   `P = 1` 与 `P = 16` 上都是 **0**；**不要写"并行没用"**：没有并行发生时，"有没有用"没有读数支撑。

（两句之外的措辞：有效线程上限要跟着每个 `prl` 数字一起出现，否则"用了 16 个线程"会被读成
"16 个线程都在干活"。）

## 四、下一步（**冻结后**，不是现状）

`join` 先跑它等的活、分叉因此可以更深——这条解掉"`offered` 塌成常数"的机制，
`handoff.cpp:276-277` 自己把它记作 "the next step of the granularity work, not this one"。
**本页不把它当现状**：今天的分叉规则就是"被取走的调用整段在本线程跑、不再从那里分叉"，
所以 `offered + 1` 这个上限在本轮读到的每一个数上都成立。冻结前不改这条规则。

## 附：本页的数据来源与边界

- 计数：`std::prl stats=true`（构建机上的计数，**不是时间**）；
- 秒数与比值：**只**取自工作站窗口那一次（04:40 窗口，绑核 CPU 2，离散 ≤8.0%），
  **不引构建机上的任何时间**；
- 本页不写"应该改成 X"：分叉规则是设计与负责人的决定，页里只记读数、代码原话与裁定给出的下一步。