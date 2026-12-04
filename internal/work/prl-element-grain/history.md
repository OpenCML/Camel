# prl: the element loop runs one flow per element

## 2026-12-04 20:10（协调者） 立项：两版为何都不采纳，以及真正的病灶

`std::prl` 的慢不是线程池开销：`c1_monte_carlo.cml m=40000` 一次跑出 **40 000 个 task graph**（`streams=8` 时 320 001），`join_wait` 占 wall 81–100 %——**一个元素一个流，发起线程串行 `.get()`**。两版试过、都不采纳：

- **版 A（全部作用域，`7387b35e35`）**：`task_graphs 40 000 → 2`、`join_wait 1.0876 s → 0.26 ms`、wall `1.3534 s → 439 ms`，`stdout` 与 `-t1` 不变——**但** `concurrent_recursion.prl` 的 `leaves that met a peer: 8 of 8` 不再成立、`concurrent_alloc.prl_fans_out` 也红。**一条调度规则如果能让程序看见的并发消失，那是语义面的事**，不是性能优化；不采纳，留枝作反例。
- **版 B（只图顶层作用域，`382b069423`）**：计划读数干净（`feat/para/core` + `jit_framed`：`total 119, pass 70, fail 1`，唯一红是尖上既有的 `console_file_whole_writes.prl`），**但对这条程序零效果**（`task_graphs` 仍 40 000、`join_wait` 929.6 ms）——因为它治的是图顶层作用域，而实际存在的 40 000 个是**调用打开的作用域**（`callDepth > kEntryCalls`）。

**结论（病灶）**：元素循环那一层——每元素一次 `evalGraph`、每个图各自起一个流。要在不碰语义的前提下治它，只能把元素循环换成 `runElements` 的“一个流 + helpers”，那要动 `handoff.cpp` 与字节码解释器的循环驱动，**不是 `runScope` 的形状问题**。判据见 `item.toml`；三列读数（改前 / 版 A / 版 B）与探针原文在 `internal/reports/cc-prelim/readings-1204/element-grain/README.cn.md`（枝 `lane/cc-eval-readings-element-grain`）。开工前先把这张页并进 integration。

- 2026-12-04 21:50（协调者） **等闸位，不派车道**：同上（`D-286` ②，未合 63 条）。排 `opt-impl-bodies` → `slow-cases` → `resource-param-identity` 之后；旧的探针枝 `lane/d254-elem-grain-probe` 已绑进本事项的 `branches`。
- 2026-12-04 23:1x（协调者） **本轮仍不派车道**：插件提醒“空槽 3 个、这两件事项没人经手”，但**分支闸仍在**（`lane/` 未合 32 条，决策者 `D-286` ② 定“除 `opt-impl-bodies` 一条，其余新活等未合回落到 20 以下”）。所以这两件**继续等闸位**，不占槽；闸位一到先开 `resource-param-identity` 的第一步（先在 history 写清“一个形参能否在不同路径上带两种（类,名）”的结论），再开 `prl-element-grain`（它要先并 `internal/reports/cc-prelim/readings-1204/element-grain/README.cn.md` 那页进 integration）。
