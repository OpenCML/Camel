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

- 2026-12-05 09:05（协调者） **插件点名“已等 13.7 小时”的 `lane/cc-eval-readings-element-grain-all` 判掉了**：四问——① 1 笔 `7387b35e35`「prl: a scope of small operators runs inline instead of paying for a flow」，改 `src/stdlib/std/prl/taskflow.cpp` +25/−1、`taskflow.h` +7 ⇒ **这是真代码（prl 语义），不是记录页**；② 无枝面读数；③ 事项名挂错（挂在已搁置的 `cc-eval-readings`，内容属本事项的**第三种形状**：循环轮次里的新激活不付流代价）；④ ⇒ **不排合并车**（本事项未开工，等负责人的粒度裁定）。处置：**枝改名归位** `lane/cc-eval-readings-element-grain-all` → **`lane/prl-element-grain-element-grain-all @ 7387b35e35`**（本地枝、远端无同名），**不删**——这 31 行就是开工后要接的第三种形状的第一版。

- 2026-12-05 09:10（协调者） **那条第三种形状的第一版枝改为存档并删**（清掉“等合 13.9 小时”的计数；代码不丢）：`git tag archive/lane-prl-element-grain-element-grain-all 7387b35e35`（`src/stdlib/std/prl/taskflow.cpp` +25/−1、`taskflow.h` +7，「a scope of small operators runs inline instead of paying for a flow」）后删本地枝（远端无同名）。**判据不变**：不排合并车（本事项未开工、等负责人粒度裁定）；开工时从 tag 取这一版当起点，比重新推一遍便宜。

- 2026-12-05 09:25（协调者） **`lane/cc-eval-readings-element-grain` 判掉并归档**：四问——① 2 笔（`5f3ebdfd7c`「readings: the element grain, the two attempts, and why neither enters」），内容 = **读数页**（`internal/reports/cc-prelim/readings-1204/element-grain/README.cn.md` +67）**加**一次 prl 试验（`taskflow.cpp` +31/−1、`taskflow.h` +7）；② 无枝面读数；③ 读数是“两次尝试都不进入”的**否定结论**，属本事项（未开工）的前期证据；④ **不排合并车**（`铁律 31` 第二类：不提交读数页）。处置：`git tag archive/lane-cc-eval-readings-element-grain 5f3ebdfd7c` + 删本地枝（远端无同名）。**这个 tag 与 `archive/lane-prl-element-grain-element-grain-all`（`7387b35e35`）是一对**：前者是“试过、都不进入”的记录，后者是“small operators inline”的第一版；开工时两份一起看。

- 2026-12-05 20:12（协调者） **插件点名“本事项在 `设计` 阶段停 1d0h”——阶段字段与实际不符，按实际改判为 `开发`。** 证据：`lane/prl-element-grain @ 4c1951bc73` **今天 15:42–18:20 落了 5 笔**（`a54d5f6f28` 粒度问题、`5e466586ae` 标量递归入口、`c37a9d0008`/`53fbc6fa54` 八 worker 读数、`4c1951bc73` 删调用交接并给粒度规则独立读数），24 files +525/−1598，枝在 `Camel-wt\arrangeable` 上、`lane-arrangeable` 持有。**事项不是“没开工”**，是阶段字段一直停在 12-04 的 `设计`。处置：`item.toml` 的 `stage` 改 `开发`、`since` 改 `2026-12-05T20:12+08:00`；**不催办、不派新车道**——车道在等宿主窗口（三条判据要 profile 构建与静窗读数，宿主在跑 milestone 与 `-AsMerge`）。**下一动作**：窗口一开取三条判据读数，交回后按 `D-025` 排队。

## 2026-12-06 09:42 协调者：`grain` 的账按同机同负载重算（推翻了"四线程慢 40%"）

读数（Release、load 26、每条 3 次直跑，探针枝 `lane/release-0-3-0-prl-tail-cost-probe @ fc40a83514`）：

- `tail_deep`（1100002 次尾调用、零元素）：`-t 1` 0.28/0.29/0.29 s、`-t 2` 0.28、`-t 4` 0.29–0.30、`-t 8` 0.29、`-t 32` 0.29–0.31；`std::nvm` 0.23–0.25 ⇒ **宽度不花钱**。门里 `398.82 ms` 是门时 load 38–48，直跑 0.29 s ⇒ **"四线程比单线程慢 40%"是负载差，不是宽度**。
- 拆账：254 ns/轮（`nvm` 209 ns；旧尖 69 ms ⇒ 63 ns）⇒ prl 每轮多 45–55 ns，合计 50–60 ms，点名到**每轮一次的通用走法**（`evalGraph` 结构化轮 → `runScope` → `runItems` + 帧填充）；**不是** `joinPendingCall`、hold 返回、句柄传参（`bytecode=false` 仍 0.29 s、此案例 `taken=0`）。110 ms 是门的负载差。元素侧无欠账（`map_chunks -t 1` 0.72 s 低于 `nvm` 0.78 s）。
- **真正不达标的是元素并行**：`map_chunks` `-t 1` 0.72 s、`-t 2` 2.76–2.78 s（`user+sys` 仅 0.83 s ⇒ 2 s 在等）、`-t 4` 3.27–3.54 s ⇒ **4.9×**；每格 12–16 µs（目标 ≤2 µs），`taken=173248`。

判据（下一卡，已派同一车道，先读数与方案再动代码）：① 每轮 ≤100 ns；② `map_chunks -t 4` ≤ `-t 1`×1.3、每格 ≤2 µs，并把 `-t 2` 的 2 s 拆成票/批/join 三份；③ 以后报 prl 时间必须附 `[load]`。卡 `C-1204-221`。

## 2026-12-06 11:30 协调者：停留原因（阻塞在票池，不是没人做）

本事项的读数活停在**票池口径缺陷**（`C-1204-229`，决策者认领、`lane/release-0-3-0-one-capacity-one-grant` 在改）：`tokensWanted: 8` 只发 2 张、以及"要 1 张、池 30 张空着却被拒且 `queued ticks 0/0`"。⇒ `steps:` / `grain:` / `bytecode:` / `diag` 四条读数**一条也取不到**，第一步 `prepareBytecodeHandoff` 放宽按"先读数后代码"**不动**。

已交回的两笔已整理（`6511981114` 只 `src/`、`a335b9c828` 只 `test/` 临时物待撤），编译证据成对（profile `steps=0` = ccache 命中即内容一致；release `steps=44` 真编、`roundSamplePhase` 的诊断已消失、三条 warning 全在既有代码）。**池修好落尖并 install 后一次跑 `tmp_diag.plan.toml` 取全，再撤临时物、再谈第一步。**

## 2026-12-06 12:20 协调者：仍在票池上，不是无人做

读数四条（`steps:` / `grain:` / `bytecode:` / 全部 `diag` 块数）仍一条未取：**票池修复 `lane/release-0-3-0-one-capacity-one-grant` 已完成待落尖**（`hold`/`take`/`run` 改"全宽或排队"、`capacity` 一个算法、`selftest 60/0`），落尖后**必须 install** 才能量（它改的是 `host-tokens.sh`）。

车道已把复跑材料备齐（原命令、`[NOTOKEN] 0.00 ms`、`queued ticks 0/0`、在服 broker 版本 `a8c5fc46f879` 与树上脚本不同）；落尖+install 后**只跑一次**，取齐四条并附 `-t 4` wall、`-t 1` 三次中位。**这条事项的停留长度等于池的问题持续长度，不是车道的闲散时间。**

## 2026-12-06 13:05 协调者：停留变长的原因换了一次（不是车道闲散）

`one-capacity-one-grant` 已落尖（`fbe638fcdb11` 之前那批）且 **install 完成**（`host-tokens.sh` = `692562a22187`），但读数仍一条未取——原因换成了**取票本身坏掉**：四趟实测（含静窗 `load1 11.31`、池 `inUse=0 free=30`）全部 `no token`、`tokenWaitSeconds=0.0`；同一小时里**宽度 1** 的 `plan jobs=1` 却拿到 `lease held 1.0 of 1` ⇒ 落到"整宽发票"那条（`D-1206-52` 的 `57e1f02bf3`）。决策者定为急件（`D-1206-68`），修好前**这台机上任何宽度 >1 的读数都取不到**。prl 的两条候选（`tmp-revert @ 6c57889b2f`、`(a) 3c05b72496`）保留在枝上不交；14:35 晋级位单笔 `revert 442cd94d92`（保留 `eb11a6f5b5`）。**这条事项的停留长度仍等于工具缺陷的持续长度。**

## 2026-12-06 15:00 协调者：停留上限复核（逐件判，不新开分支）

停留长度仍等于工具缺陷的持续长度。**新的状态**：票池那两件（队首占位 + broker 自升级）已落尖 `0493670b84` 并开始 install ⇒ **装完由本事项车道只跑一次**取齐四条（原命令、`[TOKEN] lease held` 行、`-t 4` wall、`-t 1` 三次中位）；`442cd94d92` 那笔已在尖上被整笔退回（`taskflow.cpp` blob 回到 `0703674b91…`）⇒ 两条候选枝（`tmp-revert @ 6c57889b2f`、`(a) 3c05b72496`）**不再需要**，等读数决定是否留。

## 2026-12-06 17:12 协调者：判收掉——枝的主笔已被撤回裁决取代，夹具删除成本高于枝的价值

**决定**：`lane/release-0-3-0-prl-tail-steps-profile @ 3c05b72496`（三笔，19 文件 1118+/15−）**收掉**，不交、不再跑读数；存档 `wip/release-0-3-0-prl-tail-steps-profile = 3c05b72496`，车道枝与那 6 个临时探针用例/计划（`test/cases/probe/prl_rounds_1e5..1e7`、`test/plans/feat/para/tmp_cost_scale`/`tmp_cost_split`/`tmp_diag`/`tmp_steps`，约 500 行）**随枝一起废**。

**三条理由（可复核）**：
1. **主笔已被撤回裁决取代**：该枝的主笔是"交出去的活按 parked 计、不占槽"（`3c05b72496`），而宿主多线程停泊死锁的处置是**撤回 `82c46512c4`、恢复占槽版**（落尖 `70455175e3`，见 `C-1206-491`/`D-1206-84`；147 整层读数里 `para.core` 四族、`timed.prl`、`independent_pair_fork`、`concurrent_alloc` 全部转绿）。同一问题的正解现在是"占槽版 + 撤回"，"按 parked 计"不再是前进方向。
2. **交付形状不合格**：`a335b9c828` 自己写着临时、6 个夹具必须删才能交（`铁律 31`：一条枝是一份干净交付）；删夹具的成本高于这枝本身的价值。
3. **读数窗口排在长队末尾**：`(a)` 的 A/B 读数四次全 `no token`，票池修好后仍要排在 `b126` 之后取——为一条已被取代的枝占一个宿主位不值。

**保留**：`tmp-revert @ 6c57889b2f` 与 `(a)` 的**读数材料与结论**仍在本页与 `internal/reports/`（撤回的 A/B 证据在 `C-1206-491` 卡里），代码不丢；要回补时从 `wip/` 枝取。**本事项按"目标已被别的裁决覆盖"结项，不再派车道。**

