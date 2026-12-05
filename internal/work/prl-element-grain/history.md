# prl: the element loop runs one flow per element

## 2026-12-04 20:10（协调者） 立项：两版为何都不采纳，以及真正的病灶

`std::prl` 的慢不是线程池开销：`c1_monte_carlo.cml m=40000` 一次跑出 **40 000 个 task graph**（`streams=8` 时 320 001），`join_wait` 占 wall 81–100 %——**一个元素一个流，发起线程串行 `.get()`**。两版试过、都不采纳：

- **版 A（全部作用域，`7387b35e35`）**：`task_graphs 40 000 → 2`、`join_wait 1.0876 s → 0.26 ms`、wall `1.3534 s → 439 ms`，`stdout` 与 `-t1` 不变——**但** `concurrent_recursion.prl` 的 `leaves that met a peer: 8 of 8` 不再成立、`concurrent_alloc.prl_fans_out` 也红。**一条调度规则如果能让程序看见的并发消失，那是语义面的事**，不是性能优化；不采纳，留枝作反例。
- **版 B（只图顶层作用域，`382b069423`）**：计划读数干净（`feat/para/core` + `jit_framed`：`total 119, pass 70, fail 1`，唯一红是尖上既有的 `console_file_whole_writes.prl`），**但对这条程序零效果**（`task_graphs` 仍 40 000、`join_wait` 929.6 ms）——因为它治的是图顶层作用域，而实际存在的 40 000 个是**调用打开的作用域**（`callDepth > kEntryCalls`）。

**结论（病灶）**：元素循环那一层——每元素一次 `evalGraph`、每个图各自起一个流。要在不碰语义的前提下治它，只能把元素循环换成 `runElements` 的“一个流 + helpers”，那要动 `handoff.cpp` 与字节码解释器的循环驱动，**不是 `runScope` 的形状问题**。判据见 `item.toml`；三列读数（改前 / 版 A / 版 B）与探针原文在 `internal/reports/cc-prelim/readings-1204/element-grain/README.cn.md`（枝 `lane/cc-eval-readings-element-grain`）。开工前先把这张页并进 integration。

- 2026-12-04 21:50（协调者） **等闸位，不派车道**：同上（`D-286` ②，未合 63 条）。排 `opt-impl-bodies` → `slow-cases` → `resource-param-identity` 之后；旧的探针枝 `lane/d254-elem-grain-probe` 已绑进本事项的 `branches`。
- 2026-12-04 23:1x（协调者） **本轮仍不派车道**：插件提醒“空槽 3 个、这两件事项没人经手”，但**分支闸仍在**（`lane/` 未合 32 条，决策者 `D-286` ② 定“除 `opt-impl-bodies` 一条，其余新活等未合回落到 20 以下”）。所以这两件**继续等闸位**，不占槽；闸位一到先开 `resource-param-identity` 的第一步（先在 history 写清“一个形参能否在不同路径上带两种（类,名）”的结论），再开 `prl-element-grain`（它要先并 `internal/reports/cc-prelim/readings-1204/element-grain/README.cn.md` 那页进 integration）。

- 2026-12-05 00:0x（协调者） **设计步答案（只读，尖 `ef8701a07`，`lane-arrangeable` 交回）**：把版 A/版 B 之后“病灶在哪一层”钉到了行号，并提出**第三种形状**。
  - **建图点**：`runItems` 的 `ItemKind::Call` 分支（`taskflow.cpp:2148-2154`）→ `executeCallNodeWithRows`（`:3051`）→ `callGraph`（`:3084-3113`）→ **`evalGraph`（`:1914`）→ `runScope(*plan, *plan->scopes.front(), …)`（`:1953-1954`）** ⇒ **每进一次图实例（每个元素/每轮）就重跑一次 `scopes[0]`**；`runScope`（`:2023`）里池中取 `FlowInstance`、没有就 `make_unique` + 每条链 `precede`（`:2060-2101`）→ `++taskGraphs`（`:2104-2106`，仅 profile）。`c1_monte_carlo` 的 `loop acc = 0 …`（`benchmarks/rq1/matrix/c1_monte_carlo.cml:20-22`）是**带状态的 LOOP**、轮次由 `stepLoops` 推进 ⇒ **循环没把轮次变成任务，一个轮次 = 一次 `evalGraph` = 一张流**。
  - **哪些 scope 真需要 flow**：`graphIsHeavy`（`:593-668`）、`worthTask`（`:1501-1540`）、作用域级 `scope.sequential` / `twoUnorderedWorthyItems`（`:1550-1604`）、运行级闸 `runScope` 入口（`:2043-2050`）。**关键**：`nestedCallScope`（`callDepth > kEntryCalls` 且 `forkLevel < ceiling`）**免预算**（`:2043-2047`）——预算 48、实际起 40000，就是这几个字。元素类算子（`map`/`filter`…）走 `runElements`，**`c1_monte_carlo` 不走那条**。
  - **第三种形状（建议开枝第一步只改三处）**：① `PlanScope::lastFlowCostNs`（`taskflow.h:426-440`）记“这次激活自耗多少”；② `runScope` 新闸（`taskflow.cpp:2043-2050`）= **“从循环轮次进入”**（per-thread 位，`taskflow.h:143-162` 加 `loopRound`，在 `stepLoops` 处 `:2350-2374`/`runEachInBlocks` `:2480-2540` 置位）**且**上次自耗 < `kSpawnNs`（复用既有 200 µs）⇒ 内联；③ **CHAIN 任务里必须把这个位清零**（`taskflow.cpp:2075-2088` 的 `InheritedDepth`/`InheritedForkLevel` 处）——**这条最容易被漏**，不清零则递归子树继承到“我在轮次里”再次内联，判据 2 依旧红（**版 A 失手就在这**）。
  - **判据 2 的命门（读清了）**：`concurrent_recursion.cml:18-28` 的并发**不靠“每元素一张图”**，靠**一次激活内部按链拆任务**（两个 `tree(depth-1)` 是两条链 ⇒ 同一 flow 里两个 CHAIN 任务）；`rendezvous(2,5.0)` 要两片叶子同时在跑（断言 `test/plans/feat/para/core.plan.toml:296-311`）。硬要求三条：只针对**一次新激活的入口作用域**、`FlowInstance` **只能串行复用**（`:2037-2062` 一次一个实例）、新闸判据必须是“**从循环轮次进来**”而非“2 链就内联/深度就内联”（递归子树同样是深而短的激活）。**代价判据只是补充，不能替代那个位。**
  - **读数计划**：判据 1 = **profile 构建** + `gc_stats=1`（计数只在 `kProfile` 下 `++`），`streams=1` 与 `streams=8`（现 320 001）各一次，读 `[taskflow] run: task_graphs=N` 与 `stdout 31287`；判据 2 = `-t 4` 跑 `concurrent_recursion` **至少 5 轮**全 `8 of 8`，加 `concurrent_alloc.prl_fans_out`、`scalar_recursion_inline.prl_fanout_all`；判据 3 = 给 `feat/para/core.plan.toml` **新增 `jit_framed` 条目**（现在一条都没有，写法照 `test/plans/feat/linear/jit_framed.plan.toml`）后与尖上红名单（`console_file_whole_writes.prl`）逐条比。**墙钟/`join_wait` 只在工作站静窗取**。
  - **边界**：只读、未建枝、未起主机（等安装修好与窗口）；本事项**仍受分支闸约束**（等未合回落到 20 以下再开 `lane/prl-element-grain`）。

- 2026-12-05 07:40（协调者） **插件点名“已等 12 小时”的 `lane/d254-elem-grain-probe` 判掉了**：按四问——① 无枝面读数（`.git/camel-read/4654910*.lane` 不存在）；② 它是本事项的**测量探针**（1 笔 `4654910420`，`taskflow.cpp/.h` +124/−7），不是交付；③ 事项尚未开工（无工作树、无绑定）；④ 结论**不排合并车**（`铁律 24`），等开工时用自己的读数窗口取读数，或判删；**不删枝**。**另**：插件那条“比 integration 多 8 笔以上”点名里，`lane/opt-impl-bodies-impl-body-effects` 的 10 笔是坐在未合的前车提交上的假象，等 `opt-impl-bodies` 合入后 rebase 即可，已令其不许现在动。

- 2026-12-05 08:45（协调者） **探针枝已存档并删（清掉插件“等合 14 小时”的口径）**：`git tag archive/lane-d254-elem-grain-probe 4654910420c5` + `git branch -D lane/d254-elem-grain-probe`（本地枝，远端无同名）；提交与读数价值不丢，开工时从 tag 取。**四问的答复不变**：不是交付、不排合并车、无枝面读数。
