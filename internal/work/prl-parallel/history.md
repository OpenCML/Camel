# prl 并行加速：交接正确、单线程开销、粒度控制、工作站读数

## 2026-11-30T14:07+08:00 决策者：阶段

（原事项 `prl-handoff`：prl 交接：被取走的激活在 GC 执行区里写帧）

立项，当前阶段：开发。十二小时表第 2 格。机理已由读数坐实：worker 走 runFork→callPrepared 全程不在 GC 执行区里，却在写调用者池的帧。修法：执行被取走激活那段整体进执行区（不包取任务与等待）。

## 2026-11-30T14:07+08:00 决策者：阶段

（原事项 `prl-overhead`：prl 单线程开销与粒度控制（C4 fib T_1/T_S=1.151））

立项，当前阶段：开发。W4 读数：C0–C3 的 T_1/T_S 在 0.97–1.01，C4 fib 1.151 不过，T_4 165 ≥ T_1 160。-t 1 时没有别的线程能取，提供分叉本身应近乎零开销。

## 2026-11-30T14:07+08:00 决策者：阶段

（原事项 `w4-prl-c`：W4 prl C 类的 T_S、T_1、T_P）

立项，当前阶段：验收。T_1/T_S 已出：C0–C3 过，C4 不过（转 prl-overhead）。T_P 等 prl-handoff。

## 2026-11-30T14:18+08:00 协调者：读数坐实机理，修法落了一半、判据缺一条

（原事项 `prl-handoff`：prl 交接：被取走的激活在 GC 执行区里写帧）

`d17b971744`：执行被取走激活那段整体进 GC 执行区，异常路径也 `leave`（只改 `handoff.cpp`，明写不修 `gc_stress`）。`gc_stress_generational`/`major` 各 3 次 **6/6 红**（今天没复现 `double free` 形态但都没过）。`gave_up` 读数**缺**：`[taskflow] gc:` 由 gate 的 `CAMEL_TF_GC_STATS` 打开（`gc_stats=1` 打的是 `fork:`/`bytecode:`，不是它）。下一窗口先取 `gave_up`，再议「等待即停住」（`joinFork` 自旋前 `leave`、醒来 `enter`）。

## 2026-11-30T14:18+08:00 协调者：C4 判为真缺陷，格 2 顺序定了

（原事项 `prl-overhead`：prl 单线程开销与粒度控制（C4 fib T_1/T_S=1.151））

`-t 1` 时没有别的线程能取，提供分叉本身就该近乎零开销。顺序：① `std::prl with stats`（bool 默认 false，关时输出逐字节不变，开时结束打一行 `offered/taken/inlined`，配一条构建机可测的 `feat` 用例）；② 取 `gave_up`；③ 剖析 `fib` 的 `-t 1`（提供分叉记账 / 句柄帧分配 / 汇合检查三段），判据 `fib T_1/T_S ≤ 1.1`；粒度控制按 `parallel-scheduling` 第 3 步、判据 `-t 4` 快于 `-t 1`，先不落码等剖析。

## 2026-11-30T14:18+08:00 协调者：受控重测拿不到静窗，1.151 仍是唯一读数

（原事项 `w4-prl-c`：W4 prl C 类的 T_S、T_1、T_P）

门槛改成「绑核 0,2,4,6 各自即时占用 ≤5%」：11 分钟 191 次只开 3 轮、整机 load 仍 6–34。3 轮读数 C0 1.297 / C4 1.122 —— **C0 与上一批 10 轮的 0.992 自相矛盾** ⇒ 这批不可用、不增强 1.151。`T_4/T_1` 两批 1.03 与 0.988，都在 1.00 附近 ⇒ 本机判不出「有收益」。页 `docsgen/w4-take-and-run@9f2370e3b5`（§七、§八）。

## 2026-11-30T16:55+08:00 读数：`std::prl stats=true` 落地并交回

（原事项 `prl-handoff`：prl 交接：被取走的激活在 GC 执行区里写帧）

枝 `lane/exit-fork-handoff@996ad41f38`（四笔：fork 记账、work-first join 与故障顺序、region 故障路径、`stats=true`），`prl.stats_on`/`prl.stats_off` 两条用例 PASS（`59.53 ms` / `60.72 ms`），`stats=true` 打一行 `[prl] offered=/taken=/inlined=`、默认关输出逐字节不变；`--changed -ChangedBase 9fe43f9d5325` = `3634 / 3625 / 2`，两条红是 pg96 既有红（`transpose_loop_escape.*`）⇒ 新增红 0。**未完成**：`CAMEL_TF_GC_STATS=1` 的 `[taskflow] gc:` 与同一真交接 case 的 `stats=true` 并列（要非零 `offered/taken`）、`-t 1` 三段剖析（判据 `T_1/T_S ≤ 1.1`）；`gc_stress_*` 的 `double free` 仍未解。

## 2026-11-30T18:05+08:00 拆枝裁决：方案 1（`lane/exit-fork-handoff@996ad41f38` 四笔落在三个事项上）

（原事项 `prl-handoff`：prl 交接：被取走的激活在 GC 执行区里写帧）

按铁律 31 拆：① `lane/exit-fork-handoff` 只留事项 A——`5057d4e627`（hand 调用默认开）+ `dacc518b00`（work-first join、故障按程序顺序报）**合成一笔**；② `lane/prl-region-fault`——`d17b971744`（faulted activation 不再把 worker 留在 region，`handoff.cpp:102/200` 两处 `enter/leave`）；③ `lane/prl-stats-param`——`996ad41f38`（`std::prl` 的 `stats` 遍参数，`prl_stats.plan.toml` 是用例本身随它走）。起点 `9fe43f9d5325`，做法是打 `tmp/<名>-pre-split` 标签后在固定起点重建。建议装车顺序 A→C→B（B 与 `gc_stress` 那条红线相关，单独走）。

## 2026-11-30T18:20+08:00 读数：三条枝各一笔，A 枝已绿

（原事项 `prl-handoff`：prl 交接：被取走的激活在 GC 执行区里写帧）

起点都是 `9fe43f9d5325`；`tmp/<名>-pre-split` 标签都打在原 `996ad41f38` 上防丢。
```
lane/exit-fork-handoff  d6dee2baa3  1 笔  prl/handoff.cpp|h
  --changed -ChangedBase 9fe43f9d5325 → total 482, pass 480, fail 0, skip 2   （新增红 0，pg96 那两条不在选择集）
lane/prl-region-fault   9c4a7a9f9a  1 笔  prl/handoff.cpp
  handoff 计划 16/16（d17b971744 那轮）；gc_stress_* 仍红，B 不修它（提交信息写明）
lane/prl-stats-param    84b57bf49e  1 笔  std.cml|prl/taskflow.cpp|h|prl_stats.plan.toml
  prl.stats_on [PASS] 59.53 ms、prl.stats_off [PASS] 60.72 ms；`[prl] offered=0 taken=0 inlined=0`（这跑无交接）
```
三枝 `status` 0、`diff --stat` 只含自己那组文件、`git log 9fe43f9d5325..HEAD` 每枝恰一行、未推、无 `--no-verify`。
**装车**：A `d6dee2baa3` 已排（紧跟 case-threads 那车之后）；C 等 `--changed` 报绿；B 与 A 同文件（`handoff.cpp`），A 合入后 B 要 rebase（冲突点在 `runFork` 的 region/异常路径），且与 `gc_stress` 红线相关，单独走。

## 2026-11-30T18:40+08:00 协调者：两辆 prl 车同车合成，4 条真红消失

（原事项 `prl-handoff`：prl 交接：被取走的激活在 GC 执行区里写帧）

`lane/prl-limit-count@16bf483346` 与 `lane/prl-stats-param@f89cde49a6` **在同一车里一次合、一次推**（`merged 2`、`skipped 0`，`merge-tree` 对新尖 `e5d2ab622b91` 都现核 clean、没撞 `dm/ast-base`）。

**读数**（`-Plan test/plans -Tier fast -Backends all`）：**`7339 case(s) read, 2 red, 0 not in 2026-11-30-promotion-98-reds.tsv`** ⇒ **新增红 0**；2 红是 pg98 表内既有那对 `transpose_loop_escape.*`。

**关键**：4 条真 prl 红**一条都没出现**——`limit.map.fits.prl`、`limit.default.map.prl`、`limit.default.map_exceeded.prl`、`consistency.attempt/attempt.depth.limit.prl` 全不在 fail 里；**`limit.map.exceeds.prl` 这次也绿**（连 flaky 都不用标）。

**副产物**：两辆一次成型 ⇒ **没有"只带一辆"的中间尖**，`ast_hashes` 不会被前一辆弄脏（`prl-stats-param` 的 `std.cml` 重录与前一车在同一合并树上一次成型）。

**一次追尾**：第一次推被拒——尖被决策者的 `Merge fsh-dev: …`（8 笔、49 文件、全 `internal/`）推到 `e5d2ab622b91`；按规矩 fetch 后**重读整层**重跑，不沿用旧读数。

## 2026-11-30T18:55+08:00 协调者：`lane/prl-limit-count@16bf483346` 交回——4 条真红修好，20:00 的 revert 取消

（原事项 `prl-handoff`：prl 交接：被取走的激活在 GC 执行区里写帧）

**读物**：坏尖 `d22744ed8f`（`-Backends all -Tier fast -Jobs 4`）= `total 153, pass 151, fail 2, timed out 1, killed 1`（`limit.map.exceeds.prl` + `attempt.depth.limit.prl` 超时）；修后 `-Jobs 4` 与 `-Jobs 1` 各 **153/153/0**，`attempt` 单计划 `-Tier all` **148/148/0**（`attempt.depth.limit.prl` PASS 55.66 ms），`--changed -ChangedBase origin/integration` 492/490/0/2。`limit.map.exceeds.prl` 按 flaky 单列、未改成绿。

**病因（三处，都在 fork 的账上，不在"上限计数"）**
1. `handles_`/`retired_`/提交序号**无锁**：两个线程同时取调用把 vector 写坏 —— 本地 `-t 16` 上 N=98 直接 `0xC0000005`，`-t 1` 绿。修法：序号与列表同一把锁写、join 排水读前缀的副本。
2. **一次被取走的激活仍会再开 fork**：`runFork` 注释写着"从这里不再分叉"，但只有 worker 线程恰好没有 hook；调用者 work-first 自己跑它时 hook 还在 ⇒"等待里再等"层层套住。修法：`runFork` 里装 `took==nullptr` 的 `FastVmForkScope`（两种线程都成立）。
3. **故障排水只等不跑**：全部 worker 都在这条等待里时没人跑大家等的东西（追查桩原文 `sib-state=1` 的兄弟）。修 2 之后这条不再需要"替跑"，排水还原成等。

**过程（车道自己报的）**：第一版把排水也改成"没被认领就跑"，`-Tier all` 里 `attempt.depth.prl` 被信号杀掉一次；去掉"替跑"、只留 1+2 后全绿。交回的是小改（`handoff.{cpp,h}` +50/−12）。

**决策者的假设对一半**：`D-1130-291` 猜"上限的计数按线程分家"——实测 `-t 1`/`-t 4`/默认三档触发点完全一致（`--max-recursion-depth 100` 下 N=98 过、N=99 在 `9:38` 报，与 nvm/fvm 同），所以计数本来就是对的；红来自上面三处。已当轮报他。

**处置**：插到合并队列**首位**（工具车走后第一个推）；**`d22744ed8f` 不 revert**（原提交留着，由这辆车修掉它造成的红）；2 号位改为"先量基线、等这辆落尖后再跑一次，两次的差应当正好是那 4 条红消失"，然后才 `promote.mjs start --publish`。

## 2026-11-30T19:10+08:00 读数：`gc:` / `[prl]` 两行为什么取不到（红线证据）

（原事项 `prl-handoff`：prl 交接：被取走的激活在 GC 执行区里写帧）

`lane/exit-fork-handoff` 上按 `D-1130-238②` 搭探针（`test/plans/probe/prl_gc_stats.plan.toml`，临时、已删；`envs = ["CAMEL_TF_GC_STATS=1"]` —— **`envs` 计划字段可用**，不需要改 runner，也不需要 `camel-remote` 传 env）：
```
shapes.cml  -t 4  → run 1 / run 2 都 fail 1，既无 [taskflow] gc: 行也无 [prl] offered= 行
shapes.cml  -t 2  → 两次都 fail 1，同样两行皆无
```
**因（原文证据，四条同一条红线）**：
```
shapes.cml -t 4            [stderr] double free or corruption (out)
shapes.prl_counts                   Error: no bytecode statistics line: double free or corruption (!prev)
gc_stress_generational     [stderr] double free or corruption (!prev)
gc_stress_major            [stderr] double free or corruption (out)
```
⇒ `double free` 与 `gc_stress_*` 属**同一条红线**，**发生在运行收尾之前**，所以 `[taskflow] …` 与 `[prl] …` 两行**没有机会输出**；这不是"字段不输出"，是"程序没走到收尾"。
**下一步**（交回后用）：走 `-FetchFile 'fail/<plan-id>/<case-id>/output.txt'` 直取（先 `ls -t .remote-runs | head -3` 定 stamp），再换 `mm.gc_poison_sweep`（显式 `std::prl`），再只开 `gc_stats=1` 分两次取；仍取不到就写"取不到 + 为什么"。

## 2026-11-30T19:27+08:00 协调者：阶段

（原事项 `prl-overhead`：prl 单线程开销与粒度控制（C4 fib T_1/T_S=1.151））

→ **完成**。分支已全部合入 integration（现算在尖上），读数在当日合并批与晋级里。

## 2026-11-30T19:55+08:00 决策者：合并

目标是 `-t 4` 真比 `-t 1` 快。顺序固定：被取走的调用不再崩（double free、attempt.depth 的 SIGSEGV），再压单线程开销，再做粒度控制，最后在工作站量 T_1/T_S 与 T_P。

由 `prl-handoff`、`prl-overhead`、`w4-prl-c` 合成，下面是它们原来的记录，按时间排。

## 2026-11-30T19:34+08:00 协调者：安排

`prl-handoff` 并入本流（决策者 `D-1130-313`）。现状：最后一车 `prl-limit-count`（`16bf483346`，fork 记账三处：序号与列表同锁写、`runFork` 里装 `took==nullptr` 的 `FastVmForkScope`、故障排水还原成等）已落尖，4 条真 prl 红在两处读数里消失（1 号位 7339 例、103 晋级 5625 例）。
**剩下的红线**：`shapes.cml -t 4` 与 `gc_stress_generational/major` 的 `double free or corruption`（发生在收尾之前，所以 `[taskflow]`/`[prl]` 两行没机会输出）。已派 `lane-backend-speed` 排开发格最前：三程序各 3 次原文 + `-t 1`/`-t 2` 对照。
**临时口径（决策者 `D-1130-309`，有到期）**：`attempt.depth*.prl`/`attempt.compiled.prl` 的 SIGSEGV 记 **"SIGSEGV 间歇，归 prl-handoff"**，不进 accepted，**prl-handoff 落地那车起撤销**。证据：基线 `1ad9196154` 单独 4 次崩 1 次、合 `iv-block` 2/4，统计分不开（`iv-block` 洗清）；崩点 128–135 ms、`stdout` 只 1 行；诊断构建 4/4 全绿 ⇒ 线程间数据竞争。
**正在查**：`-fsanitize=thread` 独立构建（不改仓库构建配置、独立 build 目录，只编主程序与 prl/fvm），跑 `attempt.plan` 的 prl 几条与 `shapes.cml -t 4` 各 3 次，要两段 `data race` 栈原文；并行做 `ef38147064` 前后的二分。
读者口径提示（决策者四条疑问的现状）：①"别的线程一真取走就 double free"方向可能对但**未证**；② `-t 1` 的 1.151 单线程开销**未修**；③ 粒度控制**未做**；④ 工作站 `T_4/T_1≈1.0` 与"有效并行没发生"一致。

## 2026-11-30T20:04+08:00 协调者：xec-plan-counters 按结构理由进车，TSan 缺口入档（D-1130-328）

决策者定：lane/exec-plan-counters@0f1e8c49ec **按结构理由进车**（不因缺 TSan 读数被扣下），**这一族不转完成**，TSan 缺口记成一条**待读数**。

结构理由（车道独立复核过的两条）：planOf 的 heldOwner 不再读 layout->execPlanOwner（shared_ptr，写侧在 static std::mutex filling 内、读侧锁外——连控制块引用计数都不是原子），改读同一记录上的 std::atomic<const void*> execPlan：锁内 store(release) 发布一次、此后只读，读侧 load(acquire)，语义与"之前有没有拿过 share"等价；三个 static unsigned long long 计数改 std::atomic + etch_add(1, relaxed)，COUNTS 打印行不变。

读数：门 357/355/0（skip 2）、RUN_EXIT=0、新增红 0、para.plan_counts 与 para.handoff PASS。

**待读数（TSan）**：三族（planOf / siteOfNode / xecPlanAtVersion）ThreadSanitizer: data race **修后** 0 条 × 3 次；astFrameSet*（gotovm.cpp:197/205）**两线程完整栈**（决定"帧复用无交接"还是"同帧多线程驱动"）。**本宿主不可得**：工程 CMakeLists.txt:185 硬性要求 Clang（GCC 路线规定上不通），系统只有 clang 14.0.0、sanitizer 配置下编不出本工程要的 C++20 头（158 error，首个 ssert.h:26 no type named 'source_location'）。决策者的容器（clang 19.1.1 / Ubuntu 24.04）构建位一空就量，与 dev-1 的帧池修复一起。

## 2026-11-30 21:2x fork 的生命周期收束（`lane/prl-fork-lifetime@f4ed12ba77`，交回全文摘）

`fault_deep.prl` 上那族 SIGSEGV 归零，`map` 的并列故障回到"最小下标获胜"。改动四笔：①帧的主人换成真正执行激活的线程——提交方不再预先 `acquire` 帧，把实参在调用方线程读进句柄（`FastVmForkCall.argValues`），执行方 `FastVMSchedPass::callPrepared(site, graph, entryPc, args, openCalls)` 从自己的池取帧、填参、跑完在同一线程还帧，`forkedFrames_`/`releaseForkedFrame` 随之删除，帧不再跨线程，"还到别人的池/还空帧"（`FramePool::_resetTop` 那条 `top_=0`）在结构上没有来源，`frame.h` 未动；②激活只跑一次（`state` 只认一次 `CAS 0→1`，赢了跑、输了直接返回不碰帧）；③排空只跳过"提交前已收尾"的兄弟（取调用与完成 join 共用一个计数器，同组内等齐后按 `seq` 取最小，不加锁、不串行化 join）；④map 报最小故障下标（`prl/taskflow.cpp` 的 `runElements` 接住 tf 从 task 里逃逸的失败，先 `executor_.wait_for_all()`，再让既有的 `ElementFaults` 上报）。

读数（构建机，`-AsMerge` 用的同一二进制，`binary built 2026-11-30T20:36:21+08:00`，tier fast、jobs 4）：`fault_deep.prl -t 4` **20 次全部 `rc=1`、`0` 信号、stderr 首行全部 `Index 105 is out of range for an array of length 3`**（`OK105 x20 bad=0 total_ms=1061 slowest_ms=56`；改前同一用例 3/3 必崩：`Frame::Frame` 于 `frame.h:339` 写 `0x0` ← `FramePool::_placeSentinel` ← `_resetTop` ← `acquireFrameForCall` ← `callBorrowed` ← `callPrepared` ← `runForkBody`，且 5 跑里有 1 跑诊断文本为 `109`）；`-t 2`、`-t 1`、`bytecode=false`、`std::nvm` 各 5 次同样全是 `Index 105`；`attempt.depth`、`attempt.depth.limit`、`attempt.compiled` 在 `-t 4` 下各 **5/5 `rc=0`**（单次约 40–50 ms，与改前同量级）。TSan（12 份日志）：`handoff.cpp:144`/`:199` 前后都是 0；`SEGV` 与 `_resetTop`/`_placeSentinel` **前 3/3 → 这 12 份全 0**；剩余族是既有的调度元数据竞争（`operator_call.h` 158、`exec_plan.cpp:2463` 8），12 次退出码均为 66。合并闸 `-AsMerge`（base `ff45eecfda`）：`total 544, pass 542, fail 0, skip 2`，**新增红 0**，`.lane` 1019……（实为 `f4ed12ba77…lane`）。附带一笔：`prl_stats.plan.toml` 两条 entry 补 `kind = "behavior"`，`check-plan-fields.mjs` 回到 `findings=0 delta=+0 ratchet=ok`。

**决策者裁过的口径**：`map` 的结果（包括报哪个故障）不许随完成顺序或后端变化，实现取"**最小下标获胜**"；另一条"把 `undefined` 写进用例"被否（"改语义让检查变绿"）。
## 2026-11-30T21:20+08:00 协调者：读数
vm 与 prl 在同一程序上的输出一致性（8 个程序，只读，二进制 455cab34e0／Release／dirty=false，比当时尖落后 10 笔，三 scheduler 同一份二进制故列间对比有效）：

6 条逐字节三边一致；smoke/core/fib10_pipeline.cml 只差**程序自己打印的耗时**（ib10_pipeline.cml:17 的 {:.4f}，0.0001／0.0000／0.0002 秒），剥掉后三边完全相同；para/core/concurrent_calls.cml 的 calls that met a peer: 0(nvm/fvm) vs 2(prl) 是**设计**——用例头注释写明期望按后端分别写、不进差分测试，plan 两条期望即 0／2，
endezvous 本身非确定性（设计原则 3.3）。

结论：prl 没有"结果不同"类的不一致。由此得一条量具口径——**凡在 sync 里读挂钟的打印都不能当字节量具**。
## 2026-11-30T23:05+08:00 协调者：
一致性表钉到当尖（差 0 笔）
- 量具原来落后 10 笔（`455cab34e0`）；在 `pools-red` 上换底到 `6c973be4d8` 后重建，`build-info.json` 的 `revision = 6c973be4d83ac6147d924120dc8a2dec59c00759`、`dirty=false`、`dirtyCount=0` ⇒ **差 0 笔**。
- 同一 8 个程序、同一条命令重跑：6 条三边逐字节一致；`fib10_pipeline` 只差挂钟文字（`0.0002 → 0.0008`，值同）；`concurrent_calls` 仍 `0`(nvm/fvm) vs `2`(prl)、prl 连跑 3 次恒 `2`，属设计。与旧表逐行对照 8 条 `nvm` 全 `same_as_old=yes`。
- 结论不变：**当尖上 prl 没有"结果不同"类不一致**。附带一句：换底后 `HEAD == origin/integration`，因为本车原枝的提交已被合进 integration、rebase 视作已应用而丢弃——"钉到尖"与"枝上还有自己的提交"是两件事。

## 2026-11-30T22:40+08:00 协调者：map 故障按下标取最小——修好并交回；另一条泄漏路径与 segment 的"另一半"记缺陷
- 车：`lane/prl-map-fault-order@7969be4a17`（基 `a067b27f1c`，两笔：`handoff.cpp/h +42/−6` 与"用例+plan+golden" +70，5 文件；`.lane` 580 B、`mode=merge`、`base=a067b27f1c`、`total 659 / pass 657 / fail 0 / skip 2`）。换底后 sha 由 `129064cfb4`/`b1efe8b3d7` 变为 `2f426f14db`/`4312306822`（内容逐字节同，只因提交信息重写），车辆按 `7969be4a17` 记。
- **机制**：`ElementFaults`（`taskflow.cpp:2796-2820`）本来就按**最小下标**选；打败它的是 `joinFork`（`handoff.cpp:239-289`）按**整个 run** 的 `seq` rethrow 最早 handle——于是一个被 `attempt` 抓住的 `DivisionByZero` 带着更小的 `seq` 参赛。`-t 1` 不 fork（`handoff.cpp:157`）所以永远对。
- **修法**：每次 hosted call 领一个 run 内不复用的 group（`beginHostedCall()`），fork 带上它，`joinFork` 只与**同 group 且 `seq` 更小**的 handle 比；`ElementFaults`、调度语义、`workers <= 1` 早退、`retired_` 清理都没动。
- **读数**：`-t 4` **39/39 有诊断的运行全是 `Index 105`**、`-t 8` **15/15**、`DivisionByZero` 归零（改前 40 次里 38 次是 Div0、0 次 105）；`-t 1` 输出**逐字节不变**（`sha256[0:12]=f9377d95a82c`）；**现有计划期望一字未改**（`fault_deep` 本来就断言 `line 31 / col 36 / Index 105`，缺陷是 `-t 4` 不给它，且那条是 `tier=slow` 所以合并闸门从没读到）；新用例 `fault_after_caught.cml` + fast 层 plan 条目（`-t 4`、三后端 agree）自身 20/20、10/10 稳定。
- **缺陷一（未修，记下）**：`lane/opt-inline-vjp-tag` 里 `a17724cf49` 覆盖的**第二条泄漏路径**（fault 从 `runOnExecutor(flow)` 逃出、不经 `faults` keeper；修法是先 `wait_for_all()` 再让 `faults.rethrow()` 优先）**不在本车上**；`fault_deep` 上没量出它，但它是一个独立机制，**不并进"map 故障按下标取最小"**。
- **缺陷二（未修，记下）**：同一旧枝里 `0e32d4043a` 的 `fastvm.cpp/h`+`gotovm.cpp`（+171/−97，"a taken call runs on a frame its own thread makes and gives back, and an activation runs once"）**在当尖上不存在**，也不被任何一笔取代——很可能是 `planOf(Frame&)` 段错误的**另一半原因**（`Frame` 生命周期 vs 发布顺序，两者可同时成立）。
- **`planOf` 段错误的修法（决策者 `D-1130-359` 指明走队列里已有的枝）**：`lane/exec-plan-counters@0f1e8c49ec`，1 笔、只有一处读取面（`exec_plan.cpp +5` + `operator_call.h +32/−18`）：三个 `execPlan*` 计数器由裸 `unsigned long long` 改 `std::atomic`（`fetch_add(relaxed)`、打印处 `.load`），`planOf` 的 `heldOwner` 从**读锁内写的** `layout.execPlanOwner` 改成 `layout->execPlan.load(acquire)`。判据：`fault_deep.cml` 在 `-t 4` / `-t 8` **各 40 次、0 崩溃**才算结。
- **实测证据（把"理论竞争"变成"会崩"）**：同一 `fault_deep.cml` 在 `-t 4/-t 8` **偶发 SIGSEGV**，改前 2/40、9/40，改后（本车）1/40、4/38——**同率，非本车引入**；gdb 栈 `planOf(Frame&)` ← `FastVMSchedPass::callBorrowed` ← `callHosted` ← `TaskflowExecSchedPass::runElements<…>` 的 map 元素 lambda（worker 线程）。

## 2026-11-30T22:05+08:00 崩溃的判据**没成立**：`exec-plan-counters` 修掉了 UB 读，但 `-t 8` 仍崩（gdb 在另一条路径）
- **叠枝表（判据，`exec-plan-counters` 叠在 `7969be4a17` 上，临时枝已删）**
```
-t 4 ×40: Index105=40  DivisionByZero=0  crash=0                 ← 过
-t 8 ×40: Index105=32  DivisionByZero=0  crash=8 (segv=7 abort=1) ← 没过
```
- **单枝表（归因，`lane/exec-plan-counters@2cb1e05888`，已换底当尖）**：`-t 4` `105=5 Div0=34 crash=1`；`-t 8` `105=1 Div0=21 crash=18 (segv=14 abort=4)`。`mapfault` 单枝 `-t 8` `10/40`；**当尖（两笔都无）`-t 8` `9/40`** ⇒ 四种组合在 `-t 8` 都崩，率差（20–45%）落在负载波动（`load` 16–25）里，**不可归因于任何一笔**。
- **两次 gdb（原文）**
 · 叠枝、`-t 8`、第 3 次 SIGABRT：`cml::fail_invariant("an operator ran in a frame that has no runtime graph")` ← `planOf(Frame&)` ← `callBorrowed` ← `callPrepared` ← `runFork` ← `joinFork` ← `takePendingFork`。
 · 单枝、`-t 8`、第 1 次 SIGSEGV：`#0 0x0 in ?? ()`（空函数指针调用）← `takePendingFork` ← `fastVmDrainPendingFork` ← `callBorrowed` ← `callPrepared` ← `runFork` ← `joinFork` ← `takePendingFork` ← `fastVmDrainPendingFork` ← `callBorrowed` ← `callHosted` ← `runElements<mark_map_arr…>` ← `executor::_invoke`。
 ⇒ 共同形状：`takePendingFork → joinFork → runFork → callPrepared → callBorrowed → fastVmDrainPendingFork → takePendingFork`，**递归两层以上**；一次 `frameLayout()==nullptr` 被 GUARD 抓住，一次直接跳到 0。**是 Frame/激活状态，不是计数器、也不是 `execPlan` 的发布顺序**（`-t 4` 进不到这个嵌套深度）。
- **决策者处置**：`prl-map-fault-order` 与 `exec-plan-counters` 各作各的正确性修复落地，**不宣称崩溃已修**；`lane/prl-fork-lifetime` **先合**（它就是 `0e32d4043a` 那一半："被取走的调用在取它的线程上整段跑完、不再分叉"），合后 `-t 8 ×40` 复测；还崩由他在容器里起 TSan。**W4 的 `T_P` 先用 `-t 4`（叠枝 40/40 无崩）量，`-t 8` 等修好再量。**
- **闸门口径**：`-AsMerge -Tier fast` 对 `exec/**` 只选 3 个 plan、`backends=fvm`（357 例），**根本不跑 `prl`** ⇒ 对崩溃**零证据力**；崩溃证据只有 `-t 4`/`-t 8` 各 40 次。
- `-t 1` 逐字节：`sha256[0:12]=f9377d95a82c`，两笔各自不变。

## 2026-11-30T23:00+08:00 同题两车的去重：`prl-fork-lifetime` 取代 `prl-map-fault-order`（并列实现，不是超集）
`lane/prl-fork-lifetime` 换底到当尖后 = `8fcea844b7`，4 笔（`git patch-id --stable` 与 `lane/opt-inline-vjp-tag` 的 4 笔 prl 全部 IDENTICAL ⇒ 是同一批原样搬来）：
```
8fcea844b7 prl: a map reports the smallest index that faulted, whichever task its fault left first
14f932617b plan: the two prl stats entries say what kind they are
5dcba5fb68 prl: a join skips only the siblings answered before its call was submitted, …
10ea63899c prl: a taken call runs on a frame its own thread makes and gives back, and an activation runs once
```
`git diff --stat origin/integration...` = 7 文件 +219/−110。

**覆盖关系（逐笔判）**
- **`0e32d4043a` 那半：含。** `10ea63899c` 与它逐字节相同（"taken call 用自己线程的 frame 并归还、激活只跑一次"）⇒ **崩溃真答案那一半确实在这枝上**。
- **`7969be4a17`（map 按下标取最小）：不含本车的实现，含同一可观察的另一种实现**——`5dcba5fb68`（`joinOrder`，与 group id 不同机制）+ `8fcea844b7`（`taskflow.cpp` 的"fault 从 `runOnExecutor` 逃出"路径，+21/−1）。本车的 `handoff.cpp/h +42/−6`（group id）与用例不在它里面。
- **`2cb1e05888`（计数器 + `planOf` 原子读）：不含**（7 个文件里没有 `src/stdlib/std/exec/**`）⇒ 两者完全不相交。
- 附带：`14f932617b` 与闸门前置车 `867064c280` 是同一个 patch ⇒ 合并时当"已在树上"处理。

**结论：不是超集，是"subject 超集 / 实现并列"。**
- `exec-plan-counters`：**不撤**；
- **`prl-fork-lifetime` 取代 `prl-map-fault-order`**，理由是 frame 半的唯一合法载体就是这 4 笔（`5dcba5fb68` 改的正是 `10ea63899c` 引入的 `joined/kJoinedHere` 那套状态，只摘 frame 半会留下一套没人验证过的语义）；
- **前置条件（判据先于合并）**：`prl-fork-lifetime` 在 `fault_deep.cml` 上 `-t 4` ×40 必须 **40/40 `Index 105`、`Div0` 0**，过不了就退回"保 `7969be4a17` + 只摘 frame 半"并报决策者。

**它的 `.lane`**：`8fcea844b7…lane` 519 B，`base=a067b27f1c`、`backends=fvm,prl`、9 plan 整份读、`total 544 / pass 542 / fail 0 / skip 2`，红表 0 条。

## 2026-12-01T00:40+08:00 `prl-fork-lifetime` 过 `-t 4` 但**在 `-t 8` 上丢了"按下标取最小"** ⇒ 合并成一条新枝
宿主机静机（`others=0`，`load` 43–49，三批 `[load]` 都在区间内）：
```
lane/prl-fork-lifetime@8fcea844b7
  -t 4 x40 : Index105=40  DivisionByZero=0  crash=0
  -t 8 x40 (1): 105=39  crash=0  other=1   (Index 109)
  -t 8 x40 (2): 105=36  crash=0  other=4   (Index 109)
  -t 8 x40 (3): 105=34  109=6    crash=0
  合计 -t 8 x120: 105=109, Index 109=10~11, 崩溃 0
对照 lane/prl-map-fault-order@7969be4a17  -t 8 x40: 105=30  Div0=0  crash=10
```
`Index 109` 原文：`error[RuntimeDiag::IndexOutOfRange]: Index 109 is out of range for an array of length 3.  --> test/cases/para/handoff/fault_deep.cml:31:36`。**109 是元素 9 的下标，105 才是元素 5** ⇒ 它报的不是最小下标。

**机制**：`joinOrder` 让"取走一个 call"与"完成一个 join"**共用一个 `seqCounter_`**，靠"兄弟的 join 号小于我这次 call 的提交号"**推断**它属于更早的一次 attempt。8 worker 下兄弟的 join 可以**在我提交之后**才完成、却仍属上一轮 ⇒ 被当成同组，元素 9 的故障参与竞争、把元素 5 的 105 顶掉。`7969be4a17` 按 **group 身份精确分区**（每次 hosted call 一个 group），不依赖序假设 ⇒ 不崩的那 30 次全是 105、零 109。这印证了"frame 半"与"按下标取最小"是**两件事**，`joinOrder` 用一个序数把两件事混在了一起。

**协调者裁决（已报决策者，若他认"`-t 8` 上偶尔 109 可接受"则回退此层）**：不二选一，**相加**——新枝 **`lane/prl-parallel-fault-order`**：基 `8fcea844b7`（4 笔原样：frame 半 `10ea63899c` + `5dcba5fb68` + `8fcea844b7` + `kind` 两行），**在其上加一笔**把 `joinFork` 的兄弟过滤从 `joinOrder` 推断换成 **`group == handle->group`（同组内仍按 `seq < handle->seq`）**。判据：`-t 4` ×40 **40/40 `Index 105`**；`-t 8` ×40 **崩溃 0 且 40/40 `Index 105`**。`prl-fork-lifetime` 与 `prl-map-fault-order` 都被这条新枝取代（收工后存档删）；`exec-plan-counters` 不撤。

## 2026-12-01T02:25+08:00 `prl` 的 TSan：决策者本机容器这条路走不通，转回协调者（`D-1201-012` ②）
- 决策者原打算在**他的本机容器**里补 TSan 读数；**转回协调者**。
- **宿主 clang 编不了 TSan**（没有可用的 sanitizer 工具链）⇒ **记成"待读数"，不算失败、也不算通过**。
- **判据不变**：`lane/prl-parallel-fault-order` 落地后 **`-t 8` ×40 **0 崩溃且全是 `Index 105`** 为准（`-t 4` ×40 同）；TSan 只是**加分旁证**，不是判据。
- 宿主是共用机器（外来重活把 1m load 顶在 35 上下），**崩溃与报哪个下标是语义、不是计时** ⇒ 读数口径：**我们自己的进程 = 0**、记 load 与外来底、只判崩溃数与 `Index 105/109` 分布。

## 2026-12-01T02:50+08:00 交回：`lane/prl-parallel-fault-order@b1d2e0eb90`（5 笔，全绿）；两条旧枝存档后删
**判据（读在交付 sha 自己的二进制上）**：
```
DELIVERED -t 4 x40: Index105=40 Index109=0 DivisionByZero=0 crash=0 other=0
DELIVERED -t 8 x40: Index105=40 Index109=0 DivisionByZero=0 crash=0 other=0
口径：我们自己的进程=0；load 35.68/37.28/36.79（量前）→ 35.23/37.16/36.75（量后），外来底 ~35；只判崩溃数与 105/109 分布
```
**三次换底各量一遍**（`74b31a24`、`e9e8dec7`、`b1d2e0eb9`）**每次都 40+40 全 `Index 105`、0 崩**，且 `src/` 在 `e9e8dec7 → b1d2e0eb9` 之间**逐字节相同**（`git diff --stat` 空）⇒ 不是同一次运气。**TSan 记"待读数"**（宿主编不出，只作旁证）。
**枝的形状（保 4 笔原样 + 第 5 笔，无 squash、无改史）**：
```
b1d2e0eb90 prl: a join weighs the forks of its own hosted call, by the group they carry   ← 新增
5390a26fae prl: a map reports the smallest index that faulted…            (= f4ed12ba77 / a17724cf49)
b986cc3371 prl: a join skips only the siblings answered before its call…   (= ea7a96a347 / 1b3615d42c)
6ae2536632 prl: a taken call runs on a frame its own thread makes…         (= de3c508426 / 0e32d4043a)
```
**第 5 笔只动 3 处谓词 + 删掉推断那套**：`joinFork` 里 `if (sibling->group != handle->group) continue;` 取代 `joinOrder` 比较，同组内仍按 `seq < handle->seq`；`joinOrder` 字段、两处写入、`seqCounter_` 注释里"join 也编号"那句全清，`grep joinOrder|kJoinedHere src/` = **0 命中**，`seqCounter_` 只剩 `handle->seq = ++seqCounter_` 一处读（`handoff.cpp:236`）。新增 `beginHostedCall()`（`thread_local tHostedCallGroup` + `std::atomic gNextHostedCallGroup{1}`），handle 在 `takeCallForFork` 的同一把锁里写 `group`——**"身份是身份，不是从序号猜出来的"（`D-1201-003`）落到代码上。**
**带用例**：`test/cases/para/handoff/fault_after_caught.cml`（50 行）+ `handoff.plan.toml` 一条（fast、`-t 4`、nvm/fvm/prl、`Index 105`/line 29/col 36）+ `ast_hashes.txt` 1 行（`4c81d6d5c370e29d`，`parsecheck --only` 单条重记，闸门 `0 stale`）——锁的正是语义：**早一轮 map 被抓的故障不能顶替这一轮最小下标的故障**。
**`.lane`**：580 B、`mode=merge base=6b04065c3fcc dirty=0 cases=whole backends=fvm,prl tier=fast total=659 pass=657 fail=0 skip=2`，红表 0 条。
**`14f932617b`（`kind` 两行）换底时被 git 重复应用成 4 处**（不是自动消失），用 `git rebase --onto` 摘回 2 处；教训：两行补丁换底后先 `grep -c` 验后置条件再提交。
**存档后删（已执行，本地标签保留）**：`archive/prl-fork-lifetime → 8fcea844b7`、`archive/prl-map-fault-order → 7969be4a17`、`archive/prl-stats-kind → 867064c280`（三条枝均已删）；`lane/exec-plan-counters@2cb1e05888` **保留**（不相交、仍在队列，`.lane` 287 B、`backends=fvm`、`357/355/0`）。

## 2026-12-01T11:15+08:00 `prl` 那辆车已经在尖上了：机制由 `tmp-prl` 并入，旧枝只留测试
**事实（车道的只读核对原文）**：当尖 `77432ce57d Merge tmp-prl into integration`，其内 `b1d2e0eb90 prl: a join weighs the forks of its own hosted call, by the group they carry`、`b986cc3371 prl: a join skips only the siblings answered before its call was submitted, so a group reports its earliest fault` —— 对侧 `src/stdlib/std/prl/handoff.cpp` 改了 **170 行**；而 `lane/prl-map-fault-order@7969be4a17` 的版本是 `handoff.cpp` 33 行 / `handoff.h` 15 行，且它唯一的新用例 `test/cases/para/handoff/fault_after_caught.cml` 与当尖**逐字节相同**。
**判**：**不是冲突，是这辆车已经到尖上了**。换底撞 `UU` 只说明"同一机制有两个版本"，不是"两件事要合"。
**处置**：旧两笔**丢弃**（内容已在尖里），枝重建到新尖，只补三样：② `jobs=1/2/4/8` 扫描、③ 反时序对抗用例（前面长循环、后面立刻失败 ⇒ 仍报最早）、④ 判据来源的 `file#symbol` 级说明（不写行号——行号会漂）。
**一并记下的口径**：**"枝上的改动撞了 `UU`"有两种情况**——(a) 真的两件事撞在同一行；(b) 对面的线已经把这件事做完了，只是做得更大。**先看对侧那几笔的 message 与 diff 规模**，再决定"解冲突"还是"丢枝重做"；后者往往才是对的。
## 2026-12-01T11:35+08:00 两棵废弃的 `D:\Temp` 树清掉；其中一棵留着一句"翻开关"的实验
**清的树**：`D:\Temp\prl3-rebase`（`status` 0 行、sha 与 `lane/tools-vacuous-verdict@a0c1b00aac` 相同 ⇒ 就是那条旧枝的检出，清掉后旧枝不再被任何树 checkout）与 `D:\Temp\prl3-old`（detached @ `d0a44671b3` "prl: step 3 laid on the integration tip for the readings"）。都用 `git worktree remove` + `prune`，**两棵都在 `D:\Temp`，不在工作树池里**。
**要记的一句**：`prl3-old` 里有一行**未提交**改动——`src/stdlib/std/prl/handoff.cpp` 的 `constexpr bool kForkTakeEnabled = false;` 被翻成 `true`。**没有提交，整棵删掉**。
**判据（写下来）**：**"开关翻一个 `true`"是语义改动，不是读数的一部分**——它必须单独立项、单开一笔、带语义判据与回归面；跟着读数一起提交，等于让"读数需要它"变成"程序行为改了"。这类开关（`kForkTakeEnabled` 这种"测量时打开、平时关着"的）尤其危险：**读数在 true 上取的，合进去的是 false 的树**，报告里的数字就不属于那份代码。
## 2026-12-01T05:45:00+08:00 W1-1 工作站窗口量完（30/36 格）；prl-width.ps1 归档
**窗口读数**（页 2026-12-01-prl-w1-window-readings.cn.md，已进尖）：**30 格有读数、每格 3 跑、最大离散 6.0%（>10% 的 0 个）**，四件证据齐（powercfg 原方案 381b4222-…→SCHEME_MIN→恢复、绑核 mask 0x4=CPU 2、HIGH_PRIORITY_CLASS、\System\Processor Queue Length A=0/B=1；LoadPercentage 35% 另注"非标准量、仅旁证"）。
**6 个 cpp 格 
efused**（2/b1/b2/b3/c0/c2）：**编译成功、exe 生成，但 stdout 为空**（stderr 无诊断）⇒ 记 NA，**不是时间读数**；**这是一条独立缺陷线索**（cpp 后端在这 6 个用例上什么都不输出），论文 cpp 列必须写"该格无输出"。
**偏差照实报**：窗口是**两段**（04:52:53–05:04:53 + 05:05:45–05:11:40，约 19 分钟）——第一段副本把相对路径指错、12 格 Cannot open file，挪到保持相对深度的位置补跑；两段各有完整证据，页里没并成一段。
**量具**：prl-width.ps1（-SelfTest 9/9）读既有 [prl] offered/taken/inlined，断言 	aken ≤ offered、inlined = offered − taken、P≥2 宽度恒定；默认路径取 $PSScriptRoot，不写死池槽。

## 2026-12-01T05:35:00+08:00 W1 那 6 个 cpp 格：页里两句被证伪（更正页在做）
**真相分两类**：1/c2 = **Windows runner 少了"把 out\latest\libs 放进子进程 PATH"**（xit 0xC0000135 STATUS_DLL_NOT_FOUND；补上 PATH 后 xit 0、stdout 与 expected 逐字相同、xec_ms **131.0 / 130.8**）；2/2/3/c0 = **矩阵被复制到 D:\Temp\w1-matrix** 跑、../binary-trees/model.cml 失效，**同批 vm/jit 也各红 12 行**（真实目录重跑 2 全流程 exit 0、stdout 与 expected 相同）。
**"编译成功、exe 生成了"是残留错觉**：$WorkRoot 目录复用不清空 ⇒ prog.cpp 是 12-01 04:54、prog.exe/out/rr 是 **11-30 16:23**。
**结论**：**该修不该删**——修 runner（补 PATH、detail 补读 stderr、每格带戳目录并清空），在真实目录**重跑**这 6 个程序的 cpp 列与 2/b2/b3/c0 的 vm/jit 列。docs/design/cpp-standalone/README.cn.md:19-21 与 docs/cpp_export_build.md:3-5 明写"桥"是设计内**可测分支**，"cpp 只保证语义不保证可跑"不成立。
**协调者的错**：把"6 格 refused"直接当"cpp 后端缺陷"报给决策者，**没核产物 mtime**；三查法本就要求这一条。

## 2026-12-01T06:05:00+08:00 两件事：`cpp` 六格重测落页，W1 那页两句作废
**量具修好并重跑**：`lane/rq1-runner-bridge-path @ 75a5dbfb76`（1 笔、`+43/−8`、只动 `benchmarks/rq1/matrix/run_cell.ps1`）——`$here = $PSScriptRoot`、缺失程序报人话、**带戳目录跑前清空**、桥接格把 `<home>\libs` 前置子进程 `Path`（POSIX `-rpath` 的 Windows 等价物）、`refused` 的 `detail` 补读 `build-N.log` 与退出码；**判据门槛一处未动**。重跑（工作站窗口 05:25:37–05:32:33、mask=CPU 2、HIGH_PRIORITY、队列 0）：**42/42 同输出**，`b1` **129.6 ms**、`c2` **128.4 ms**（与 `expected` 逐字节相同，`exec_ms` 取自 `camel-time exec_ns`），`a2/b2/b3/c0` 的 `cpp` 与 `fvm/jit` 全有数，最大离散 9.2%。
**页**：`2026-12-01-rq1-cpp-cells-recount.cn.md`（109 行，已落）——上一页两句作废的原因（**产物是 11-30 16:23 残留**；6 格里**只有 `b1`/`c2` 是 cpp 侧问题**，另 4 格是矩阵被复制到 `D:\Temp\w1-matrix`、`fvm/jit` 也各红 12 行）；`2026-12-01-prl-w1-window-readings.cn.md` 页首加更正块、第五节就地补括注，**其余 30 格读数不动**。

## 2026-12-01 poison 下 prl 与 nvm 分叉的只读分诊（`D-1201-074 ⑦`）

- **定性：不是语义分叉，是 `prl` 在毒化 GC 下读到已移动/被回收的对象（UAF / 竞争）。**
  同一输入、同一二进制，输出没有顺序可言却随机变值，并偶发 SIGSEGV。
- **命令**（`test/plans/feat/mm/gc_poison_sweep.plan.toml` 的 `[[sweeps]]`，`args = ["--gc-check", "poison"]`、`timeout_scale = 20`）：
  源条目 `test/plans/feat/para/handoff.plan.toml` 的 `shapes`（`cases/para/handoff/shapes.cml`，`backends_agree = ["exit_code","stdout_normalized"]`），
  毒化副本实际跑的是 `camel --gc-check poison <case> std::prl` 与 `std::nvm`，两个副本逐行比 `stdout_normalized`。
- **读数**（宿主当尖二进制 `sha256 465f28485146`；最小程序 `D:\Temp\poison-prl\shapes_min.cml`，单次 ~0.2 s）：
  - `prl` + 毒化：**20 次里 13 次 `786497`（正确）、3 次别的值（`684860`×2、`771989`、`732681`）、1 次 SIGSEGV（rc=139，无输出）⇒ 异常 5/20**；
  - `nvm` + 毒化：10/10 `786497`；`prl` **不毒化**：10/10 `786497` ⇒ **毒化是触发条件**；
  - `inner_sum` 单独（map/reduce + 闭包捕获）毒化 prl：10/10 相同 ⇒ **光有并发内层函数不够**；
  - 原始整条用例毒化 prl：10 次里 1 次 `drive(0,6,1)` 打出 `105313`（应为 `786497`），其余 10 行输出逐字相同。
- **触发形状**：串行驱动 `drive` 里调用并行内层函数 `inner_sum`，而驱动自身一直在分配（`churn`/`mix`）——跨安全点保有一个已被移动/回收的对象引用。
- **性质判定**：`diff` 是**值不同**（不是顺序不同）；错误值每次都不一样 ⇒ 竞争/UAF，不是"没表达清楚的设计差异"。
- **不许写成**：口径问题、prl 与 nvm 的语义分叉、`[SKIP]` 或余量问题。冻结夜如实写"占一格、已定性、未修"。
- **不能当证据的东西**：本机 `out/latest` 的 revision 是 `1bd68a04c0`（2026-11-27，"Revert Merge lane/onnx-model…"），**不在 `develop` 也不在 `origin/integration` 的历史里**，用它跑 20 次全同（复现不了）——读数只认宿主当尖二进制。

## 2026-12-01T10:50:00+08:00 UAF 定位收口：**根因 = 在飞的句柄值不在任何根来源里**（`-t 4` 的对照把它钉住了）

**120 次读数（6 批 × 20 次单独进程，最小用例与 `stress` 用例，默认线程宽度与 `-t 4` 各一轮）**：90 次 `786497`、**26 次错值**、**3 次 SIGSEGV（`rc=139`，无输出）**、**1 次毒化守卫（`rc=134`）**。
- **`-t 4` ⇒ 20/20 全绿**；同一提交同一二进制同一用例**默认宽度 ⇒ 9/20 绿**。⇒ **缺陷需要大量 worker**，与 `handoff.cpp:197-230` `takeCallForFork` 的深度门 `call.openCalls > 2*workers`、`inFlight ≤ workers-1` 随 worker 数放宽对得上（默认宽度下在飞的 fork 多一个数量级）。**先前那批 60/60 全绿是 `-t 4` 造成的**，不是"不复现"，必须记住。
- **错值是可重复的内容，不是均匀乱码**：`783707` 共 5 次（本车道 3 次 + 协调者读数 2 次），另有 `784730`×3、`929786`×2、`779243`×2、`786263`×2、`876354`×2、`786407`×2，其中 4 个值在**两台不同二进制**上重复出现 ⇒ 读到的是同一处陈旧内存，**竞态已被升级为"确定的陈旧引用"**。
- **对象**：在飞 fork 的 `ForkHandle::args`（`handoff.cpp:142`，`captureCallArgValues` 在调用者帧里抓取）与 `ForkHandle::value`（`:289-295` 写入，`:320` 读取）——两者都是**引用**，却存放在 C++ 结构里。
- **安全点**：没有线程在 region 里的那个瞬间。`runForkBody` 先把引用写进 `handle->value`，**`region.leave()` 之后才发布 `done`**；`joinFork` 取值在任何 region 之外；排队中的 `args` 跨 region 离开更久。
- **缺口**：**没有任何 root tracer 走 `handles_`**（`handles_` 是一串裸指针）；而 `docs/technical/36_gc_handle_rules.md` 第 4 节"region 外只持不移动之物"**没有覆盖"在飞句柄值"这一种** ⇒ **代码缺口 + 文档契约缺口**。
- **两条佐证**：① `--gc-check poison,verify=both` 的 20 次（15 绿 5 红）**一次都没报 verify 路径**（stderr 全空）⇒ 陈旧引用**不在任何根或对象槽里**，是 C++ 侧 raw 引用；② 唯一非空 stderr 是毒化守卫那句逐字文本：`[camel] GC poison: a pointer to a Camel object was used after a safepoint moved the object (a raw pointer was kept across a safepoint; see docs/technical/36_gc_handle_rules.md)`。
- **修正一处早先的判断**：`joinFork` 的 `yield()` 自旋**是放大器不是根因**（joiner 长时间在 region 外，别人更容易收集）；根因是**句柄里的引用没有任何根源**。⇒ 只把 join 换成已登记的阻塞等待**不会修好**它，只会把窗口缩小。
**处置**：判**大改**（冻结前不动 `handoff.cpp`）；测据已用永久 `stress/` 用例固定（`test/cases/stress/handoff_prl_poison.cml`）；冻结后第一步 = 给"在飞的值"造根来源（`RootHandle` 落在 `ForkHandle` 上，或给 `handles_` 一条 tracer），**同时**把 `joinFork` 换到已登记的阻塞等待（`D-1201-075 ③` 的方向），并请决策者改 `36_gc_handle_rules.md` 第 4 节。
**读数落在**：`D:\Temp\prl-uaf-logs\`（`CREATED.txt`、6 份 batch 日志、`runs.tsv` 120 行）。

## 2026-12-01T11:20:00+08:00 曲线与 Debug 面的收口：`-t 4` 20/20 → `-t 8` 13 → `-t 12` 10 → 默认 9

**曲线（最小用例、`--gc-check poison`、每批 20 次单独进程；连同前几轮共 190 次读数）**

| 宽度 | 通过 | 红的形状 |
|---|---:|---|
| `-t 4` | **20/20** | — |
| `-t 8` | **13/20** | 652339、786263、**647152**×2、105313、645230、876354 |
| `-t 12` | **10/20** | 451102、**587637**×2、929786、786407、502041、876354、784730、849570、786263 |
| 默认（宿主整宽） | **9/20** | 783707×2、786441、784730、929786、786407、561623、647062、779243、645230、SIGSEGV |

合计 **136 次 `786497`、46 次错值、8 次"没有答案"**（4 次 SIGSEGV `rc=139`、1 次毒化守卫 `rc=134`、2 次 Debug 断言、1 次 SIGABRT）。**单调**；同一错值在同一批里出现两次 ⇒ 错值是**原子值**。

**门槛（`handoff.cpp:194-230`，全部按 `workers = executor_.num_workers()`）**：`workers <= 1` 一次都不 offer；**在飞 fork ≤ `workers-1`**；**只从 `openCalls ≤ 2*workers` 的调用里 fork**。`-t` 即 `workerCount()`（缺省取宿主硬件线程数）⇒ `-t 4` = 在飞≤3、深度≤8；`-t 8` = ≤7/≤16；`-t 12` = ≤11/≤24；默认 = 宿主整宽。**这就是"`-t 4` 全绿"的机制**：不是 fork 被关掉，是在飞数量与可 fork 深度被压到几乎没有窗口。**先前那批 60/60 全绿是 `-t 4` 造成的，不能拿来反驳本缺陷。**

**Debug 面（最锐利的一条读数）**：`-Tier debug` 真跑 `out/debug/bin/camel`（`sha256 a9613ec34e64`）后 10 次 = 6 过 / 2 SIGSEGV / **2 次断言中止**：
```
Camel Invariant Violation:
    Location : ../src/kernel/include/camel/core/rtdata/base.h(181)
    Function : T camel::core::rtdata::fromSlot(slot_t) [T = unsigned long]
    Guarantee: slot_value != DeadSlot
    Reading  : Accessing uninitialized slot: the slot was never written, and reading it as an
               8-byte value would take the fill pattern for data
```
⇒ **Debug 下同一窗口表现为"调用者读了一个另一个线程从没填过的帧槽"**：不是内容过期，是**坑位没被写**。与根因同构：值被取走时槽还没被写。

**方法论（两条，都踩过）**
- **`-Config Debug` 只决定建哪个配置，不决定跑哪个产物**：`run-tests.mjs:1360` 只有**本层是 `debug`** 时才用 `out/debug`；所以 `-Config Debug` 配 `slow`/`fast` 计划会**建 Debug、跑 Release**（实测 `summary.json` 里 `build = "release"`），读数等于没证明任何事。
- **`-StackTrace` 在这台宿主上打不出栈**（`Stack Trace: (not available on this platform)`），只点到检查点、点不到调用者；它只作诊断，不判绿红。

**收尾状态**：探针与临时计划全部删除；借用树还回原 detached 点（`c91bf82dec`），工作树与主检出 `status --porcelain -uall` 均 0 行；`src/` 一字未改、无 commit、无 push。证据留在 `D:\Temp\prl-uaf-logs\`（`CREATED.txt`、11 份 batch 日志、`runs.tsv` 190 行、`SUMMARY.md`）。

## 2026-12-01T11:50:00+08:00 决策者 `D-1201-076 ①`：**冻结前修**在飞句柄值（4 小时时间盒）

- **推翻我原先的"冻结前不动"**：理由原话——"RQ1 的 prl 一列加了'不得用于结论'的横幅就等于这一列没有，而缺陷在默认线程宽度、普通 GC 移动下同样可能出错数；并行调度器出错数是可信度问题"。
- **要做三件（同笔）**：(a) 给 `handles_` 里每个在飞 `ForkHandle` 的 `args`/`value` 一条 tracer（加锁遍历、安全点上更新被移动的引用），或等价地让这些值落进已有根来源；(b) `joinFork` 换成**调度器已登记的阻塞等待**（11-29 答复"不另造"；`taskflow.cpp:1328-1332` 的 `setBlockingWaitHooks` 与 `mm::BlockingWaitScope`）；(c) `docs/technical/36_gc_handle_rules.md` 第 4 节同笔补"**在飞的句柄值必须显式登记**"。
- **判据**：最小用例毒化 GC **默认宽度 ×3 批各 20 次全 `786497`、无崩溃**；`-t 4/8/12` 各 20 次同样；**Debug 下 `DeadSlot` 断言 0 次**；**W4 那三个程序输出不变**。
- **到点处置**：4 小时不绿就**回退**、RQ1 的 prl 列横幅照旧、冻结后接着做。
- **11-29 那条答复当时只落在问题页、没立事项（决策者自认漏了）**，本次随修复一起记进本事项判据：**join 必须用调度器已登记的阻塞等待，不另造**。
- 卡片：`task-653`，车道 `lane-block-hash`，分支 `lane/prl-inflight-root`。

## 2026-12-01T13:10:00+08:00 `task-653` 中途判决：缺陷**不是**"在飞句柄值无根"，(b) 是放大器

**判据 1 红（每档 20 跑、`-Jobs 1`、`--gc-check poison`、干净树 `HEAD c387858528`）**：`-t 1` / `-t 2` / `-t 4` **各 20/20 绿**；`-t 8` **14/20**（错值 779243 585260 484371 783707 779243 683231）；默认宽度 **19/20**；三点全上（(a) 根 + (b) 宣告等待）**15/20、12/20（含 2 次 SIGSEGV）**；只留 (a) **11/20**（那批主机 560–1080 ms，负载不同，标非窗口）。⇒ **缺陷从 8 线程起出现**，三点**没让判据变绿**。

**为什么 (a) 不是这条路（插桩读数，一次构建，已随回退删掉）**：每进程末尾 `joins=144 waitEnters=23..37 waitCollections=6132..22110 tracerCalls=3811..8070 handlesWalked=6273..22373 argMoves=0 valueMoves=0 graphMoves=0` ⇒ **collector 走了上万次在飞 handle、一个指针都没搬过**；该用例可交接的调用（`fib/gcd/mix/churn/inner_sum/drive`）参数与返回值**全是 `int`**。⇒ "在飞句柄值无根"（`task-650` 的口径）**解释不了这个用例**，我据此撤回把 (a) 当本缺陷解释。

**(b) 是放大器**：宣告等待让 collector 在等待期**真的进来**（`waitCollections` 从 `0` → `6k–22k`），窗口变宽 ⇒ 红得更多。**不发布**；决策者原批的 (b) 已报撤回。

**比"根"更强的判据**：`src/kernel/core/mm/poison.cpp:48-72` 命中保护页就打印 `GC poison: a pointer to a Camel object was used after a safepoint moved the object` 并 `_exit(134)`；而红的那批是"**一个错数 + `exit 0` + stderr 空**" ⇒ **不是读了被搬走的对象，是算出来的数本身错了**（值进了错的槽，或某次激活的结果没进该进的槽）。这条把"GC 根"方向整个排除。

**改的方向**：在 `joinFork` 的返回值、`forkWriteSlot` 的写入、`captureCallArgValues` 读到的参数值上，逐点与 `-t 1` 的串行结果对照，找**第一次出现分歧的那次激活/那个槽**。插桩只加这三处、一次构建一批跑。

**另立一条（不同判据，别混）**：`taskflow.cpp(2171)` `fillClosureCallFrame` 的 `closure->size() == closureNodes.size()`（"Taskflow closure size mismatch"）——`closure` 是 C++ 参数，跨 `planFor(...)`（`taskflow.cpp:628-663`）与 `framePool_.acquire(...)`（`:2145-2151`）到 `:2171` 才读。

**留档**：`D:\Temp\prl-inflight-root-a-plus-b.patch`（21222 B，含临时插桩，**不应用、不进仓库**）、`D:\Temp\prl-inflight-evidence.md`、`prl-inflight-*.log`。树已回退干净（`src/` 与 `36_gc_handle_rules.md` 均 checkout、`status` 空）。

## 2026-12-01T20:25:00+08:00 协调者：错值的**形状**定出来了——`inner_sum` 的某一项被读成 0，整项从和里消失

**`task-659` 第二轮（`lane-block-hash`，一次构建、`-Jobs 1`、每批带 load）**：红率随负载摆（`-t 8` 20 跑：10/9/5/3 红；`-t 1` 40/40 全绿，全 `786497`），不是插桩造成的。

**四个候选全部由读数排除（都是"计数为零"式的排除）**
- `fastvm.cpp:277-293 takePendingFork` / `:258-264 forkWriteSlot`：40 跑 `offers==joins`（143–192）、`slotChangedUnderFork=0`、`abandoned=0`、`leftPending=0` ⇒ 从挂起到写回，槽里没有别人写进去的值。
- 算子级数组读写：`invokeNativeOperator` 每跑 42–48 次，全是 `:op/tag_null_value`×12、`:op/tag_is_null`×12、`:op/access_key`×18；带数组首参的 2/3 元调用 **0**。
- `fastvm.cpp:1225-1362 evalMarkedOperator_{map,reduce}_arr`：每跑 `maps=0 reduces=0`。
- `gotovm.cpp` `ACC/ACCS/LTST/LEND`：每跑循环退出 `exits=0`（40 跑全零；`ACCS` 只走 Tuple/Struct，`gotovm.cpp:403-428`）。
⇒ `inner_sum` 不是循环、不进标记内核、不走算子表 ⇒ 经 `std::prl` 优化管线后**展开成直线字节码**（一项一条 `CALL`+`IADD`）。与上一轮"不是计数差、是槽内容差"吻合。

**正面结果（可用程序定义离线复核）**：26 种不同红值里 **21 种精确等于"第 k 步的 `inner_sum` 少一项"**（少数少两项）：`585260`=k0 少 234、`700007`=k3 少 90、`786263`=k5 少 234、`643308`=k3 少 149、`647152`=k3 少 145、`105313`=k2 少 90、`730759`=k3 少 58、`783707`=k4 少 90、`69474`=k1 少 56、`779243`=k4 少 234、`876354`=k1 少 145、`683231`=k1 少 234、`561623`=k3 少 234、`781909`=k4 少 148、`698085`=k3 少 92、`786352`=k5 少 145、`786407`=k5 少 90、`815424`=k2 少 234、`777476`=k4 少 57+234、`786173`=k5 少 90+234、`484371`=k1 少 234+102。剩 5 种（`728992`/`856934`/`808170`/`663501`/`922532`）此形状解释不了，**单列不硬凑**。
**读法**：某一项在某一刻被读成 `NullSlot`(0)，和里就整项消失。仍**未分开**"写回落点槽 ≠ 和链读的槽"与"同一帧里展开项与 fork 落点撞槽"两种机制。

**下一轮（成本盒内最后一轮，已派）**：① `joinPendingFork` 记 `(site, 落点槽, 值)` + 该帧此后第一次读该槽的 `(pc, 槽, 值)`，第一次对不上即分歧处；② 同一次构建记"一帧内项落点槽有无重复（撞槽）"。两者都空 ⇒ prl 判**横幅、冻结后做**。

**论文口径**：prl 这一列仍**不写**"已知缺陷"以外的结论；可写的是"错值形状 = 和里少一项（一项被读成 0）"，这是**读数**。证据 `D:\Temp\p659b-probe.patch`（23131 B）+ `p659{b,c,d,e,e2,e3}.log`，证据页 §九。

## 2026-12-01T20:40:00+08:00 协调者：时间盒用完，判**横幅、冻结后做**（判据 A、B 都空）

**`task-659` 最后一轮**（`lane-block-hash`）：一次构建只写日志插桩，`-t 8` 20 跑 + `-t 1` 20 跑，每批带 `-Jobs 1` 与 load。

**判据 A（写回落点槽 vs 该帧此后第一次读该槽）——空**：`joinPendingFork`/`drainPendingFork` 写槽前记 `(site, 落点槽, 写入值, 槽此前值)` 并把 `(frame, 槽, 写入值)` 挂到该线程待读表；`gotovm.cpp:183-204` 两条快速槽位读每读一次查一次表。**每跑 144–148 次 join，`compared==joins`（144/144、146/146、148/148），`mismatches=0`，40 跑全零** ⇒ 每次写回的值都被此后第一次读它**一模一样**读到（`gotovm.cpp:183-204` + `fastvm.cpp:295-314`）。

**判据 B（一帧内项落点槽撞槽）——空**：`collisions=0`、`abandoned=0`、`unreadArmed=0`（40 跑）。附带形状读数（非异常）：`liveWrite=120–130`/144 —— 多数写回落在"此前已有值"的槽上（临时槽复用），这些旧值都先被读过 ⇒ **槽复用是正常的，不是撞槽**。

**本批红率**：`-t 8` ×20 ⇒ **16 绿 / 4 红**（`712158`、`459986`、`561623`、`815424`，load 17.74/16.96/14.48）；`-t 1` ×20 **20 绿**；`handoff calls=306`。

**"第 k 步少一项"这个形状的最终计数**：**21 种精确符合**；**7 种未解释**（`728992`/`856934`/`808170`/`663501`/`922532`/`712158`/`459986`）——本轮两个新红值都不符合，**不硬凑**。

**结论（协调者判，按决策者 `D-1201-078 ②` 的分岔）**：**prl 这一列的横幅照旧，修复排到冻结之后。** 今天已排除的整片（每一项都是计数为零的读数，不是推断）：fork/join 的值路径、`handoff.cpp` 的交接、`native_call.cpp` 的 `FunctionInvoker`、算子表与标记内核的数组读写、`gotovm` 的 `ACC/ACCS/LTST/LEND`、`fastvm` 的 `takePendingFork`/`forkWriteSlot`、写回槽 vs 消费槽、撞槽。
**冻结后第一刀（下一轮的唯一方向）**：`inner_sum` 展开后那串 `IADD` 的**累加槽本身**被别的东西读/写 —— 即"写回之后、和链之内"。本轮授权与时间盒都不允许，交给冻结后的车道。

**论文口径**：可写"错值形状 = 和里少一项（某项被读成 0），21/28 个采样值精确符合"；**不可写**"已定位机制"或"prl 有并发缺陷"。红率必须带 load 与 `-Jobs`。

**证据**：`D:\Temp\p659g-probe.patch`（11439 B，+174/−6：`fastvm.cpp`、`gotovm.cpp`、`handoff.cpp`）、`p659g.log`、`p659b-probe.patch`（23131 B）、`p659{b,c,d,e,e2,e3}.log`、证据页 §九/§十。工作树 `publish` 已交回（`HEAD c387858528`、`status` 空、探针与 `LANE-IN-USE.txt` 删净）。

## 2026-12-01 加速期参照与「不可 fork 的形状」双份损失

**加速期参照（工作站同配方，5 次中位数，树 `42d4603427` = `e63772cd84^`）**：`merge_sort` `fvm -t 1` 0.699 / `prl -t 8` 0.338 ⇒ **2.07×**、cpu/wall **2.31**；`mc_pi` 2.47×、cpu/wall 2.44。`9d94152c05`（10-06）**不可建**（`camel/parse/antlr/OpenCMLLexer.h` 缺失）且**该版本无 `benchmarks/parallel/cases/` 目录** ⇒ 10-06 端点无可比读数。

**`merge_sort` 的 1.26× 不能与 2.07× 直接比**：`merge_sort.cml` 两版之间被重写（叶子 `algo::sorted` → `array::sort`、`merge_sorted_arrays` → `merge_sorted`、打乱加 `next_key()`，`algo` 模块已不存在）；交叉实验两个方向都不可构造（`Unexpected 'module'` / `Unexpected '=>'` 原文）。串行成本 0.699 → 1.3838 s（翻倍）。唯一同程序对照 `mc_pi`：2.47× → 2.31×，**未退化**。

**更要紧的一层**：`merge_sort_pure`（今天尖，`--arg n=1000000 --arg block=16`，清窗）：`fvm -t 1` 8.452 s / `prl -t 8` **29.244 s**、cpu/wall **2.96**、**`[prl] offered=0 taken=0 inlined=0`** ⇒ 递归重调用**没被 fork**，并行路径**烧 3 个核还慢 3.46 倍**（不是安静退回串行）。`[taskflow] graph 'mergesort': 3 scope(s), 1 run as task graphs (5 tasks)`。

**`offered/taken` 不是用例的固定属性**：`shapes.cml` `-t 8` 300 次 `offered` 1685–4289（254/300 恰 1685）、`taken` 183–463；引用须带负载与机器。

**读数纪律**：读数一律对**冻结产物**跑——同机别的车道会重建 `out/latest`，读到半覆盖的 stdlib 会得到 `'println' is not exported`（37 条）与 SIGBUS（1 条）；冻结后同批 1200 次在高负载下全过。

## 2026-12-01 P0 定位：一条过时注释，一根没接上的线

**先撤回一条机制**（同前两次撤回同一规格，不进论文当结论）：早先据 `taskflow.h:124-125` 的注释判断"分配里触发的回收不经过 poll"，**不成立**——`gen.cpp:622-660` 的 `allocUnlocked` 在分配点只 `requestCollectionAtSafepointUnlocked`（置 pending，对象 old 出生），真正收集只在 `safepoint()`（`gen.cpp:388-436`，断言 `atSafepoint_`）。**那句注释是过时的。**

**真正的洞**：`hosted.cpp:33-40` 的 `fastVmSafepointSlowPath` 在没有 `poll` hook 时直接 `autoSpace().safepoint()` 就地收集；而 `handoff.cpp:264-305` 的 `runForkBody`（被取走的 fork 在别的 worker 上跑）只装了 `FastVmForkScope`、**没装 `FastVmSafepointScope`** ⇒ 取走线程的每个 call-boundary 安全点都在本线程收集，不设 `stopRequested_`、不等别区空 ⇒ 别的 worker 区内持裸指针时对象被搬走。

**与插桩读数一致**（`mark_map_arr` 一处插桩，70 次）：字面判据"写进 `res` 的地址 ≠ map 开始时地址"在 30/30（连 `-t 1` 10/10）都成立（poison 每个安全点都搬，代码的重读接住了）⇒ **不能判**；能判的是"**一次 `set` 之内地址被换掉**"：**6/70，6/6 都在失败运行**，59 次正确运行 0 次。写入时 `depth=1` 70/70、`poison_now=0` 70/70 ⇒ 地址是在这次 `set` 期间被换掉的。

**修法**：`runForkBody` 里 `callPrepared` 之前加 `const FastVmSafepointScope safepoints({&pollSafepoint, &region});`（1 行）。判据：开 poison 三宽度（默认/`-t 8`/`-t 1`）各 3×20 全对无 134/139；**不开 poison 默认宽度 3×20 全对**；`stress/para/handoff_prl_poison` 修前红/修后绿；`feat/para`+`smoke` fast 无新红。

**三条纪律由此再确认**：注释不能当机制（第三例）；"字面判据"要问它能不能区分正确与错误运行（第二例）；"无 poison 全对"与"`offered=0`"同规格——都不是证据。

## 2026-12-01 决策者 `D-1201-094`：改了两条口径，其中一条是我派错的

**② 我先前那条派工作废。** 我给 `lane-ssa-residue` 的口径是"`worthTask` 的 Call 分支里递归被调不再算值得一个 task"——**照字面做会把"两半并发"一起关掉**（229 要的正是两半各跑各的）。决策者改成的规格是**粒度**：上面几层递归各起一个 task；**task 数到线程数的若干倍以后，下层递归在本线程按字节码直接跑**；**等待子任务的工作线程去执行别的任务（`corun` 或等价），不许自旋**。判据：`merge_sort_pure` 的 `task_graphs` **不再 ∝ n（给上限式）**、`merge_sort_pure` 吃满 ≥5×、不可分叉形状 `prl` 不慢于 `fvm`、`-t 1/2/4/8` 无活可干时 `cpu/wall` **不随线程数升**。

**① 计时口径也改了**：不再用"把打乱移出墙钟的变体"作验收，而是**在程序里用 `time::now()` 在排序调用前后各取一次**，打乱与输入生成留在区间外；**先验两次取时确实夹住排序**（`main` 是 sync，用 `diag` 或一次已知时长的对照确认）。验收仍是 `prl` 吃满 vs `fvm -t 1` **≥5×**、逐值一致；整程序墙钟与三段分解**同窗照报**，不替换。

**其余五条**：③ `handoff.cpp` 的"在飞 fork 再 fork"在 P0 落地前不动；④ 宿主 `prl -t 1` 比 `fvm -t 1` 快 1.63×、与工作站符号相反 ⇒ **宿主不出性能结论**，工作站同窗重取；⑤ `jit:exec` 只在 `std::jit` 作执行阶段才有机器码 ⇒ **记缺陷**（负责人要的正是"叶子机器码 + 上层 `prl` 调度"），查最小改法先报；⑥ P0 一行认可，`taskflow.h:124-125` 过时注释**同一笔**改；⑦ shuffle 排进冻结前、优先级在 ①②⑥⑤ 之后，判据"同一 key 逐值不变、CPU 与峰值内存回到 10-14 的 1.2 倍内"，**12-03 18:00 不绿单件回退**。

**纪律**：这一轮里有两条是"我派的工被读数与决策者否掉"——`worthTask` 口径与三点 diff。**派工前先把"这个改法会不会关掉已有的并行/已有的事实"问一遍**，再下笔。

### 2026-12-01 二分：era A 内 shuffle 一步翻倍，罪在 `#485`

`0f5f9352ed`（#485，10-20，"numeric arrays are compact and inline"）把 `shuffleArray` 的取元素从**指针交换**改成**逐元素 `getSlot/setSlot`**——同一笔把数值数组改成紧凑内联后，不再有可交换的 `slot_t*` 缓冲。`git log -S 'getSlot' 6ab0e673f8..6775fc9f97 -- modules/random/operators.cpp` **只命中它**。

```
tree         日期    shuffle cpu   1m load   说明
6ab0e673f8   10-15   0.241         79–90     窗口高侧
ac1826e5a7   10-19   0.237         70.6      #485 之前最后一棵可建树
486b11ef2a   10-20   0.488         58.9      #547，洞之后第一棵可建树
db7d934528   10-21   0.666         66.6
6775fc9f97   10-23   0.853         52.4      era A 末
```

⇒ **跳变是单笔（跨过 #485 一步 0.23→0.44），其后沿用同一路径逐渐加码（0.44→0.67→0.85）**。句子要写两半。

**必须交代的构建洞**：`#391 bc441f2ef7` 在 `include/camel/execute/loop_driver.h:202` 引入一处缺 `template` 的依赖模板调用，到 `#547` 才补 ⇒ **`#391..#546` 从零构建必红**（Clean Release 与 Clean Debug 都试过），`#485` 正落在洞里、**不可建不可测**；读数取**洞两侧最近的可建树**，归属由"洞内唯一修改 `shuffleArray` 的笔"这条静态证据给出。

**三个副判定**：① 主因是数据生成变慢不是调度退化（`merge_sort_old` fvm cpu 1.173→2.411，其中 shuffle **+0.61 s 约一半**，叶子 `algo::sort` 只 1.2×，`task_graphs=7`/`peak=9` 两端不变）；② "10-15 与 10-23 不是同一把尺"（同一次运行内加速比 1.51×→1.26×）；③ "当尖只切 5 个 task"与这笔无关（era A 两端都是 7/8，7→5 在窗口之后）。

### 2026-12-01 计时段分解：叶子段等于没有并行，合并段是负收益

`D-1201-094 ①` 的验收（工作站、清窗 105 s、绑核 0-15、High、`SCHEME_MIN`、5 次中位）：

| 段 | `fvm -t 1` | `prl` 吃满 | 比 |
|---|---|---|---|
| 区间（只框排序） | 0.4225 | 1.1221 | **0.377×** |
| 叶子（1024 个独立块） | 0.2411 | 0.2416 | **0.998×** |
| 各层合并 | 0.1814 | 0.8805 | **0.21×** |

`[prl] offered=0 taken=0 inlined=0` ⇒ **1024 个互不相关的块一个 task 都没切**；合并段多出的 0.70 s 全是调度开销。上限 = **15.6×（28 核）/ 8.8×（8 核）** ⇒ **5× 可达，差的是两件正相反的事：独立兄弟要 offer 成 task、合并段不许负收益**。

### 2026-12-01 分叉的安全点：三件已知缺陷（P0 修法 C，不落地）

**修法本身对**：`runForkBody` 里 `callPrepared` 之前加 `FastVmSafepointScope`（与 `handoff.h:89` 同一写法）。
- ① poison 三宽度各 3×20：**9 组全 20/20**，0 错值 0×134 0×139；② 不开 poison 默认宽度 3×20 全对；
- ③ **300 次直跑对照：修前 282/300（15 错值 + 2×134 + 1×139 = 6.0% 非正确）→ 修后 300/300**；两侧 `taken=144`（通道确实走到）。

**为什么不能落**：`prl_handoff_functional` **6/6 红**（`gave_up=1: the gate gave up on a collection`）。`joinFork`（`handoff.cpp:313-325`）在父线程自己的区内 `yield()` 自旋等子任务；修好后取走线程请求收集，收集要等"无人在区内"，等不到的正是抱着区的父线程。

**根因是"这条洞是承重的"**：`ForkHandle` 有两个跨线程裸值都不在根里——`args`（`fastvm.cpp:208` 捕获 → `handoff.cpp:226` 存 → `:299` 消费）与 `value`（子线程写、父线程在 `joinFork` `:326` 读）。它们今天安全**正因为**父线程抱区自旋把世界停住。给自旋包 `BlockingWaitScope` 后，收集会落进"子写 `value` → 父读 `value`"这条缝，两者同时暴露。

**三件已知缺陷**（冻结后按"设计级有根单元"重做）：
1. **fork body 漏接安全点 gate**：`runForkBody` 无 `FastVmSafepointScope` ⇒ 解释器 call boundary 直接 `autoSpace().safepoint()`，不设 `stopRequested_`、不等区空；
2. **`joinFork` 自旋未声明为阻塞等待**：`taskflow.h:116-118` 写了正确形状（会等的地方用 `mm::BlockingWaitScope`），钩子也注册了（`taskflow.cpp:1329`），实现没跟；
3. **fork 交接的 `args`/`value` 无根**，且靠 1 的自旋副作用护住——三者里唯一的设计级洞，也是"为什么不能只修 1"的证据。

**口径（论文必须写）**：**红表里没有这件，因为计划不是探测器**——`stress/para/handoff_prl_poison` 在未修复基上连跑 150 次全绿（它自己的注释写着 "this entry is the evidence, not the guard"）。所以"红表干净"**不等于**分叉运行时是对的；默认宽度下 **6.0%** 的失败率只由 **300 次直跑对照**量得到（poison 开时默认宽度 26/120 = 21.7%，`-t 12` 6/20、`-t 16` 1/20、`-t 24` 3/20、`-t 4/-t 8` 0/40、`-t 1/-t 2` 0/40）。

证据枝：`lane/prl-parallel-forkbody-safepoint @ a43f175ed8`（本地、未推、不合并）。

### 2026-12-01 宽度表（1100 次直跑）：论文三句都要改

尖 `47f62504f4`，binary sha256 前 16 位 `be205aa09663ec6c`，夹具 `test/cases/stress/handoff_prl_poison.cml`，命令 `camel --gc-check poison [-t N] <夹具> std::prl`：

| 宽度 | n | 正确 | 错值 | 134 | 139 | 非正确率（Wilson 95%） |
|---|---|---|---|---|---|---|
| 默认 | 600 | 594 | 4 | 1 | 1 | **1.0%**（0.5–2.2%） |
| `-t 4` | 100 | 99 | 1 | 0 | 0 | 1.0%（0.2–5.4%） |
| `-t 8` | 100 | 77 | 23 | 0 | 0 | **23.0%**（15.8–32.2%） |
| `-t 12` | 100 | 52 | 45 | 2 | 1 | **48.0%**（38.5–57.7%） |
| `-t 16` | 100 | 54 | 42 | 3 | 1 | 46.0%（36.6–55.7%） |
| `-t 24` | 100 | 64 | 30 | 4 | 2 | 36.0%（27.3–45.8%） |

**三条更正**：
1. **"默认宽度 21.7%" 在本尖不成立**：600 次是 **1.0%（上界 2.2%）**。同一夹具的默认宽度读数随尖在掉：`5c4aba744d` 26/120 = 21.7% → `3cffb730a0` 18/300 = 6.0% → 现尖 6/600 = 1.0%。论文引单点百分比**必须同时写尖 + binary sha256 + 宽度来源**。
2. **"加宽反而下降"要改成非单调、12–16 见顶**：`-t 4`≈1% < `-t 8` 23% < `-t 24` 36% < `-t 16` 46% ≈ `-t 12` 48%，默认最低。
3. **"12 worker 以下安全"必须删**：`-t 8` 100 次里 **23 次非正确**，连 `-t 4` 也 1/100；旧尖上的 0/40 零对照在新尖不成立。

**错值的形态**：145 个错值里只有 10 次被信号报出（134/139），**135 次是静默错值**；错值呈两族——19 个与 786497 差 <1000（`786352`×5、`786263`、`786407`…），74 个差 ≥100000（`105313`、`2361`、`926570`）。原始逐行记录在宿主 `~/camel-work/bh-width/width-runs.tsv`。

### 2026-12-01 P0 三件的设计草案

页面：`internal/plans/2026-12-01-fork-handoff-roots.cn.md`。要点：等待用 prl 自己的 `TaskflowGcRegion::leave()/enter()`（`BlockingWaitScope` 在 prl 零使用，且闸侧 hook 不维护 `held_`）；`args` → `rtdata::Tuple` + `mm::RootHandle`、`value` → 调用者帧 `resultSlot`（选型乙，不另起第二套根）；新增影响面是 `thread_local TaskflowGcRegion *tActiveRegion`（`joinFork` 拿不到调用者的区，hook 只有 `host`）；一笔提交、两段可读。

## 2026-12-01 夜：8e6 上 ~1.67× 的钱花在哪（分相读数）

工作树 `D:\Temp\arr663`，枝 `lane/prl-depth-ceiling`（读数笔 `c793c311f7`，只动读数不动调度）。n=8e6、Jobs 1、三次中位；**load 22.97→23.89，按铁律 22 记"不可比"，只报相对量**。做法不改产品代码：`leaf_timed.cml` 量叶子段（把 `n/leaf` 个块逐个 `array::sort` 计时），`total_timed.cml` 量全排序，归并段 = 全 − 叶。

| leaf | 叶子段 L（串） | 归并段 M = T串−L | 全串 T | 全并行 T(32) | 串/并 | M 占串行 |
|---|---|---|---|---|---|---|
| 100 | 198.9 ms | **710.2 ms** | 909.1 ms | 1978.2 ms | **0.46×** | 78% |
| 1000 | 197.1 ms | **524.2 ms** | 721.3 ms | 419.4 ms | 1.72× | 73% |
| 10000 | 247.6 ms | **385.9 ms** | 633.5 ms | 379.4 ms | 1.67× | 61% |

**判读**：`leaf=1e4` 上 `T并行 379.4 ≈ M串行 385.9`（差 1.7%）——**叶子段被并行掉了，归并段原封不动留在关键路径上**，1.67× 就是全部收益；叶子越小归并占比越高（1e4→1e2：61%→78%），且 L 几乎不变（198.9/197.1/247.6），符合"归并 = 每层 O(n)、层数随 leaf 变小而增加"。**不是 handoff 搬移**：`prl -t 1` 与 `fvm -t 1` 在 1e4 上 631.3 vs 633.5（差 0.3%）、1e3 上 698.9 vs 721.3 ⇒ 一个 worker 时调度器 + handoff 的固定代价可忽略。**`leaf=100` 的 0.46× 不是 worker 空转、是 scope 太多**（80000 个叶子调用，每个 scope 几十 µs 固定代价）。

**位置**：`src/stdlib/std/prl/taskflow.cpp` 的 `TaskflowExecSchedPass::runScope`（`:1622–1690`）与 scope 链切分（`:1319–1347`）——一个 scope 按依赖切成若干 `chains`，递归节点里 `[lhs, rhs, merge]` 切成 3 条链，前两条并行、`merge` 要等两个子 scope 回来 ⇒ **归并永远在"返回的线程"上内联执行**；`handoff.cpp:211 takeCallForFork` **只对分支臂的调用 fork，归并调用不是 fork 对象**。⇒ 树顶只有 2→4→8 个线程在跑，32 worker 在归并段大量空转。**"归并能不能成为 fork 对象"是调度语义的改动，归决策者**——先做 `fanout_all=true` 的判别实验（有量再立设计卡）。
- **判别实验（`fanout_all=true`）：判死"归并段被 fork 策略挡住"这一假设。** 同 n=8e6、`leaf=1e4`、`time::timed` 包住整次排序、Jobs 1、一个窗口内交替（`load 22.25→23.05`，按铁律 22 记**不可比**、只报相对量，三次中位）：`fvm -t 1` 609.6 ms / `prl` 默认 398.8 ms / `prl fanout_all` **360.0 ms**。而 `fanout_all` 把可 fork 单位从 **63 张抬到 1026 张（16×）**（`fork_ceiling=6 task_graph_budget_left=144`，深度上限与预算都被跳过；默认是 63 / `budget_left=81`）⇒ **多出来的 16 倍可 fork 单位只换到 10%，且两组区间重叠（默认最小 338.2 < fanout 中位 360.0）、没掉到 300 ms 以下**。⇒ **归并段的瓶颈不是 fork 策略，而是数据依赖的串行归约**（每个节点的归并必须等两个孩子；同一层虽独立，整棵归并树在关键路径上是 9 层 × O(n)）。**fork 策略不立卡。**
- **代价一侧**：`leaf=100`（scope 爆炸档）`fanout_all` 比默认 **+1%**（2055.3 vs 2035.5 ms，区间重叠），串行 892.2 ms ⇒ 仍 0.44× ⇒ **这一档的代价是 scope 数（8 万个叶子调用），不是 fork 策略**；`fanout_all` 既不会更崩也不会变好。三条腿 checksum 全 `7999999` ⇒ **`fanout_all` 不改变结果**。
- **下一手（设计改动，排冻结后、归决策者）**：要动的是**归并本身**——`src/stdlib/array.cml:366 export func merge_sorted::<T>` 与其 C++ 侧模块算子实现，做**并行归并**（输出区间对半分给两个线程 = merge-path）才是那一段的量所在；`mergesort(lhs)` + `mergesort(rhs)` + `merge_sorted` 这种写法天生把归并压在关键路径上。

## 2026-12-01 夜：`call` 档的前提被驳回；0.55× 重新定位到"执行层 + 扩展性"

车道 `lane/prl-call-loop-host`（`dfe24825b4`，**零改动**、`status` 0 行），枝 `lane/prl-slot-init @ 703f683340` 修槽那笔落尖后开始。

**前提驳回（有 diag 原文）**：问题页那句 `graph 'one' is evaluated node by node: it has a loop` **在尖上 0 命中**；实际是 `graph 'one' is one sequential run: runs as bytecode (it has a loop and nothing to fork)`、`graph 'arm' … runs as bytecode` ⇒ 这条在 `50ede6dca2`（11-29）就修掉了，而问题页读数的树是 `333096c058`（在其后）⇒ **问题页读数与诊断对不上今天的树**（记录缺陷）。机制计数（host 无关）：`offered=320000 taken=0 inlined=320000`、`bytecode: calls=17`、`fork: calls=320000 taken=0` ⇒ 320000 次调用**全在镜像内**，改 `handoff.cpp:542-641` 不会有任何变化。

**定位（留给"整段交字节码"那条路）**：被调图进了镜像、**调用者没进**——`graph '__g_63__' stays on the scheduler: it calls a graph that is not serial`；`handoff.cpp:693-705` 的 `obstacle` 闭包按"被调图 serial"传播，而镜像补充（`722-764`）只向 **callee** 方向闭包，从不把 caller 补回来 ⇒ **判据应按"被调图在镜像里"重算，不是按 serial**。即使改也只省 8 次调用，不可能把 0.55× 拉到 2.32×。

**0.55× 的真构成**（同批比值，`load` 自报不可比、绝对值不取）：`prl -t 1 / std::fvm` = **1.05–1.08×**（`call_loopfree` 0.94–0.99×）⇒ 设计页 `T_1/T_S ≤ 1.1` 在这条用例上**已过**，每次调用只多 5–8%；而 `std::fvm` 自己为"带 1 轮循环的被调图"多付 **2.7×**（128.6 vs 47.0 ms，同一 320000 次调用），`prl -t 8` 在同一批是 **0.29–0.33 s**、**比 `fvm -t 1`（128 ms）还慢 2.3–2.6 倍** ⇒ 症结是**执行层循环激活成本 + 8 线程争用**，不在 host 判定、也不在每次调用。两项都在 P0 附近，**要决策者点头**才动。

**两条臂**（不进树）：`D:\Temp\prl-arms\call 臂.cml`、`call_loopfree 臂.cml`；明日窗口四腿（`fvm -t 1` / `prl -t 1` / `prl -t 8` / `prl` 默认）× 5 次中位、绑核，`fvm -t 1` 定第①项、`prl -t 8 / -t 1` 定第②项。

**另**：`prl-slot-init` 的未初始化槽修法已落尖（`3ff9fd5017`），读数 Debug `41/26/0/15`、Release 同、`-AsMerge` `868/541/0/327`、`[PASS] concurrent_alloc.prl_fans_out 84.27 ms`；`taskflow.cpp:1641` 的 `!takeTaskGraphBudget()` 才是真正的 cap（`:1383` 上限 `+= 2`）。


## 2026-12-02（夜）

- **`race.fastest` 的"prl 缺陷"判词**撤回**：非递归慢臂下 `prl -t 8` 连续 5 次取到快臂（987 ms ×5），`-t 1` 连续 5 次取到第一轮（1.124999250000e12 ns ×5）；600 run 在 load 22 下 0 非正确。此前 12 次以上"慢臂总赢"全部来自**静默降级**——程序写的 `race` 在轮足迹为 `unnamed`（递归调用）或 `writes` 时被改写成有序 `LOOP`，且**设计上不报警告**（`builder_control.cpp:3184-3192`）。
- **决策者裁（`D-1202-005 ①`）**：`writes` 那一支**记成设计、不报警告**；`unnamed` 那一支是**资源推断在递归上过保守的缺陷**——纯递归函数的足迹应当为空，按原则 3.3 应在调用图强连通分量上取最小不动点。**冻结前修**：`builder_resources.cpp` 的 `reach` 里对同一 SCC 内的递归调用取不动点，而不是一律 `anyOf`；修好后 `fib` 夹具应落 `EACH[fastest]`；原来那条"递归臂降级"用例改成钉"足迹确实不可命名时才降级"（**经由函数值调用**）；`unnamed` 导致的降级**加一条警告**（点名原因与位置），`writes` 不加。已派车道，判据含"`fib` 的 `race` 在修后 `std::gir` 里是 `EACH[fastest]!`"。
- **merge_sort 的窗口块仍未跑**：`1.9×` **无出处**（`git grep` 4 处命中都与 merge 无关）⇒ 不引。本窗口按**同一次构建、记 sha、两个分母**（`fvm -t 1` 与 `nvm -t 1`）量；`len` 那条指令（`2b789d691c`）改了分母，**跨它前后的比值不可比**，页首必须写明。正确性由窗口内 `data_digest`（stdout 前两行非空数据的 sha 前 12 位）验，同档所有腿所有次指纹必须唯一；隔离读数：只改秒数指纹不变（`323A1593C326`）、改数据指纹变（`31B95868809E`）。
- **`merge_sort` 不走 EACH 块路径**（递归 + 嵌套 subflow）⇒ `each … block(s), fastest` 不出现**不是缺陷**，报告要照实写"本程序不走 EACH 块路径"。

## 2026-12-02（夜）：merge_sort 的窗口读数与判词（5× 未达，卡点在归并串行）

- 树 `b2659bd964`，`camel.exe` sha256 `40bd5a557f061c47`，`build-info` == HEAD、`dirty=False`，窗内 23 min、无顺延。五腿中位数（每腿 5 次）：

| 规模 | `prl` 默认 | `prl -t 8` | `prl -t 1` | `fvm -t 1` | `nvm -t 1` |
|---|---:|---:|---:|---:|---:|
| 8e6/叶1e4 | 1.2950 | 1.4824 | 0.4251 | 0.4158 | 0.4172 |
| 1e8/叶1e6 | 2.5791 | 3.0300 | 8.4249 | 8.9697 | 8.5123 |

- **两个分母**：8e6 `T_S/T_1` = 0.4158/1.2950 = **0.321×**（对 `nvm -t 1` 0.322×）⇒ **并行净亏 3.1 倍**；1e8 = 8.9697/2.5791 = **3.478×**（对 `nvm -t 1` 3.301×）⇒ **未达 5×**。`T_1/T_S ≤ 1.1` 两档都过（1.022 / 0.939）。
- **形状相反**：8e6 上 `-t8/-t1` = 3.487、默认/-t1 = 3.046（线程越多越慢）；1e8 上 = 0.360 / 0.306（并行生效）。⇒ 小规模并行是亏的，大规模才赚。
- **卡点（不是 ceiling）**：`[prl] offered=0 taken=0 inlined=0` + `graph 'mergesort': 3 scope(s), 1 run as task graphs (5 tasks)`，且 8e6 与 1e8 **逐字相同**（`task_graphs=63/15/0`、`fork_ceiling=6/4/0` 只随宽度走）；`array:merge_sorted_l` 钉在第五段链尾，每层一次 O(n) 归并留在关键路径 ⇒ **要 5× 得动"归并本身能不能并行"，不是调 ceiling**（Amdahl 串行占比 ≈29%）。
- **正确性**：`data_digest` 每档唯一（8e6 `323A1593C326`、1e8 `E52DC0989467`，5 腿同一个）。
- **两条诚实项**：① `variant` 那个手写探针在 `prl` 下**完全不并行**（0.4209 vs `fvm` 0.4310）⇒ 分段不能代表案例，叶子/合并两段**不可比**；② 车道自己抓到"取前两行"把 `--timeit target=` 算进指纹的错（3 种指纹对应 3 个 pass 名，不是值不同），修了并补跑 10 run 才敢说"唯一"。
- **决策者口径（D-1202-007）**：不接受"论文改写成 3.478×"了事，定版前修回；三路并行（二分 10-14 `42d4603427`…当尖 的比值、运行时读数实开 task graph 数/嵌套/worker 忙闲、8e6 上 `-t 8` 慢 3.49× 的争用热点）已派。
## 2026-12-02（报点 10:00 前）

- **`each` 的轮体结尾是调用也走分块（车 22，`lane/prl-each-round-frame @ 079aeb7f84`，合 `971867a653e2`）**：限制确实在 `taskflow.cpp:781-783`/`:807-813`，但对 `each for x in xs do f(x)` 不触发（四种形状全 `blocks=1` 却真分了 32 块）；**真根因在 `obstacleOf`（`handoff.cpp:556-619`）**：有 EACH 的图 `buildStructuredPlan` 先拒绝（"it has a loop"）⇒ `structured=false` ⇒ 作用域检查整段跳过 ⇒ 无阻碍 ⇒ 判 serial ⇒ 整图交字节码 ⇒ EACH 永远到不了 `runEachInBlocks`。修法 12 行：分块可跑的重复本身算"不是一次顺序运行"。读数 `fib` 夹具 `-t 8 = 987`（三次）/ `-t 1 = 121393`、`[taskflow] each 'main' … 8 block(s), fastest`；9 个程序三模式 stdout md5 全同；当尖 `-Tier fast` 1044 条 0 fail。代价面：`-t 1` 上只有小 EACH 的图从字节码改为按节点走（`shapes.cml` 0.04→0.06 s）。
- **验收读数（决策者点）**：`each for n in 1 .. 20001 do collatz_steps(n, 0)`、`-t 8` ⇒ `[taskflow] each 'main' at origin 8576: 20000 of 20000 round(s) started, 32 block(s), collect`；**`-t 1` 是 `4 block(s)` 不是 1 块**——`blocks = workers*4` 取上限、单线程串行跑完 ⇒ 论文别写"单线程不分块"。
- **`each` 改写用例（车 30，`lane/prl-cases-to-each @ 1548b51eb4`）**：12 文件 `+43/−60`，7 benchmark + 3 core 用例 + README + golden（10 增 10 删）。判据①：`each` 版 `-t 8` 七例全正 **2.02/2.12/4.55/3.46/4.23/2.62/2.44×**（繁忙主机 load 48.1–49.5，**只表内可比、绝对秒数不可引**）；判据②：7 例 stdout+stderr 逐字节相同、3 例只差墙钟行；判据③：旧判据"加速不低于改写前"作废（改写前是本来就并行的 `map`，旧基准量的是旧调度器）。`map_result_order` **回退为 `map` 拼写**（元素函数过 `->reduce<func …>` ⇒ 足迹 `unnamed` ⇒ `each` 只能按程序序跑），golden 该行恢复 `7f217ca1ac8b5be0`。
- **`fanout_all` 形状读数**：8e6 上 flows 63 → **384**（`-t 28/-t 8/-t 1` 三者相同），而 `offered/taken` 仍 **0/0** ⇒ **handoff 路径本身不启动，不是被深度上限挡住**；`task_graphs` 不是深度计数器（它在 `taskflow.cpp:1693` 与 `:3517` 递增，63/15/0 = 2^6−1/2^4−1/2^0−1 只是相关），且 `task_graph_budget_left` 打印满额而 `takeTaskGraphBudget()` 只有一个消费者（`:1636`）⇒ fork 预算从未被扣。

## 2026-12-02（晨）：判据放宽——两条互相独立的自递归调用值得起任务图

- 枝 `lane/prl-mergesort-worthy-task @ 28fb13e211`（基 35230f92b3，单笔 2 文件 +140/−4），合 **e75956c4c5e2**、新尖 **1ebb86047c7c**（读数 9 plan、0 red、0 new）。判据（原则 229/231）：**两条结果互不相喂的自递归调用、各接到参数上切下来的 `:op/slice_sub` 值**，两半之间那条只记语句顺序的 `Sync` 边从项图去掉；**标量递归仍判轻**（`fib` `task_graphs=0`）、深度上限未动（`fork_ceiling=6`）。
- 老案例 `merge_sort.cml` 1e8：`task_graphs` **0 → 63**、`offered/taken` 2/1 → 0/0、`fork calls` 2 → 0、`cpu/wall` 0.99 → 2.01；`own` 中位 **6.73 → 2.20 s（自身 3.06×）**，同窗对 `fvm -t 1` **3.04×**（6.69/2.20）、`nvm -t 1` 3.03×、最好 3.36×；夹具 `merge_sort_blocks_timed` **2.96×**（改前同口径 2.43×，未回退）；`fib` 30 own 0.1028 对 fvm 0.0970（5.9%）。
- **4.24× 旧的 9.03 s 分母不可搬进新树**：本窗串行参照 6.66–6.69（串行路径自己快 26%）⇒ 只比绝对时间（2.20 对 10-14 的 2.13、差 3.3%）。开毒 **300/300 正确**、`-AsMerge 872/543/0`。
- 读数页 `internal/reports/2026-12-02-merge-sort-threaded-criterion.cn.md`（127 行，含"仍判轻的六类"与 `taskflow.cpp` 行号）；既有缺陷页 `…prl-flow-cost-on-pure-camel-divide-and-conquer.cn.md`（`merge_sort_pure` 287.02 vs 281.76 两侧 63 图；`interpreters` 1→29、`wait_ms` 0.1→6942.4 而 8e6 只占 wall 2.4%）。
- **安全点等待 = `sys` 时间的去处（12-02 上午）**：`merge_sort_pure` 8e6 `-t 28` 的 `sys=3076.620 s`（老尖）；新尖 `914d83b2` 上 `sys=3441.137`、`wall 369.376`、`user 667.352`。strace 只计次数：futex `834,528`（老尖）→ `658,332`（新尖）、`err=301,523→232,787`、`yield 116,132→102,687`；400k `-t 28` 的 `syscall_s 214.126→159.553`（**strace 抬高 sys，绝对秒数不可当基线**）。拟合（新尖 400k）：`block=16` polls 25,921 / futex 837,464 / futex/poll 32.3；`block=100` 1,062,578 / 4,153,199 / 3.9；`block=1000` 3,314,446 / 30,032,533 / 9.1 ⇒ **futex 随安全点数走、不随任务数走**；`capped` 占 polls 的 93%/33%；`futex_err≈1/3` = 超时重试。机制：收集器**持 `registryMutex_` 自旋等静止**（`taskflow.cpp:457-473`，`:469` yield、`:471` sleep 50µs），别的线程 enter/leave 与 `:446` 慢路径被挡在 `:445 collectorMutex_` / `:455 registryMutex_` 上；次要 `bump_ptr.h:324/340`。**判词：不是一行级**，要降得把"等静止"移出锁（发布活动集合/代数计数）+ cap 分支不进等待 ⇒ `runEachInBlocks`/闸门结构改动，与 `C-1202-29` 同档风险 ⇒ **冻结前不开车道**（决策者未裁）。页 `internal/reports/2026-12-02-safepoint-quiescence-lock.cn.md`（77 行，入库 `ed020df106`），口径：判改进看 `futex/poll` 与 `yield/coll`，**不看 `wait_ms`**（那是时长、不是系统调用量）。
- **`C-1202-29` 的 poison 修不完全（12-02 08:54）**：keep 形状 `-t 8 --gc-check poison` ×100 = **81 pass / 19 fail（exit 134）**；17 条 `GC poison: a pointer to a Camel object was used after a safepoint moved the object`、≥1 条 `MemoryExhausted`；`handoff_prl_poison` ×20 = 20/20。失败率**随负载**：load 20–26 时 70 次全过、44.7 时 1/25、47.6 时 14/25；且"只有那笔 fix"的树（`ae6fe07bd2`）load 44.7 也 1/25 ⇒ **残余第三处窗口与合并无关**。过去的 300/300、40/40、10/10 都是静窗口径；已在 `2026-12-02-merge-sort-threaded-criterion.cn.md` §7 加"口径补记"。定位按"能把失败率拉到 >30% 的负载下逐候选打"，判据"降到 0 的那处即第三窗口"。
- **闸门两条原型（决策者 `D-1202-021` 点名）**：(a) 原生核（`array::sort`/`merge_sorted`）开跑前 leave、结束后 enter，前提"核内不持有会被搬动的指针"需反例检验；(b) 触发改成"距上次收集新分配字节/存活堆"、大数组单独计。各在旧用例 1e8 上量 `own` 对同窗 `fvm -t 1` 到 **5×**，Release、三次中位、夹具不回退、poison 300、`-AsMerge` 0 新红；量完决策者定用哪条。

## 2026-12-02 12:40（协调者）

- Task A 交回（`lane-kinds-oper`）：枝 `lane/prl-outside-region-kernel @ aea132aa50`（10 文件 +370/−37，基 `3d84542ee2`，rebase 无冲突，已推 `origin/lane/prl-outside-region-kernel`）。枝面 `-AsMerge` 快层 `total 6616 / pass 4814 / fail 1 / skip 1801 / back-end not selected 1795`，唯一红 = `transpose_loop_escape.two_values_of_two_kinds.nvm`（基线）⇒ **0 新红**；`feat/para`+`feat/mm` `-Tier all -Backends all` `total 5755 / pass 5752 / fail 2 / skip 1 / killed 1`，两条红都是基线（`capacity.fold_clone_limit`、`poison:compile.impl:impl.cross_module.paths`）；红面比基线更窄（`shapes.prl_counts`、`shapes.prl_off`、`fork_counts.handoff_off`、三条 `poison:modules.fusion_group` 已随 integration 修好）。
- poison 300 连跑收尾：**`zero=300 nonzero=0 distinct_outputs=1`**（探针 `/tmp/sortgate.cml`，`-t 8`、`--gc-check poison`，200 轮 × n=20000；输出恒为 `acc= (Function(graph=__g_265__, tupleSlots=3), true, 7999600)`）。1e8 `-t 16` poison rc=0、输出首尾正确（wall 13.5 s 不作读数，load 23）。
- 反例承重证据：`array.cpp` blob 新旧 tip 相同（`fdf3eaa527640b6a46027288a85f109f0f338546`），把 `sortedSlots<T>` 换成裸指针 + `NativeKernelScope` 后 1e8 `-t 16` 仍 3/3 `rc=134`（fatal：`the minor/major collection started for 'taskflow graph boundary' threw (… allocation of ~128 GB does not fit …)`），还原后不炸 ⇒ 之前结论不移。
- 两对独立：`blocking_leaves=false` 只清等待对（A2 1e8 `-t 16`：`bl=true` 2.92 s / `wait_ms` 429 / `max_wait` 20 对 `bl=false` 2.75 s / 400 / 15；若两对共用会拖回 400 ms 级等待，实测 B+false ≈ 3640 ms）；`process_state.stw_sleep_leaves_its_region` 2.54 s、`stw_give_up_escalates` 3.41 s 在本树 PASS。
- 阈值：`kOutsideRegionMinElements = 4096`（曲线 `-t 1` 3 次中位：n=32 1.696/1.730、256 0.5250/0.5378、1024 0.5728/0.6152、4096 0.7047/0.7373、16384 0.7488/0.7934；`-t 8` n≤20000 两构建 `wait_ms=0.0`）。
- **5× 判定仍未做**：旧 base 同窗为 2.6–2.8×（A2 `-t 16` 2.74 s / `-t 28` 2.87 s vs `fvm -t 1` 7.58 s），D 树为 4.4–6×；按 `D-1202-055` ①（reps≥5、同窗分母、中位+分布）等静窗，判时须写清树、二进制与窗口。

## 2026-12-02 18:45（协调者）归并 5× 定底与算子名清理

- **归并到底值多少（工作站静窗 17:54:30–17:58:05，`lane/prl-cases-to-each`）**：`std::fvm -t 1` 中位 12,826 ms（min 12,369）、`std::prl -t 20`（掩码 0xFFF5555）中位 10,624 ms（min 10,328）⇒ **加速比 1.20×（min 基准）/1.21×（median 基准）**；`-t 28` 为 1.20×/1.23×，**与 20 线程无差别**；`same_output=True` 六轮；身份 head `2076690ea3`、bin `FE524EEC3ECC2457`。**GC 补采（gc_stats 实际在 stderr）**：每次 44–50 次收集、`took_ms` 0.05–0.18 ms、`collect_ms` 合计 4.0/4.5 ms（10.6 s 的 0.04%）⇒ **GC 不是这条负载的瓶颈**，1.2× 不是被收集拖出来的。脚本缺陷 `ws_prl_speedup.ps1:74`（只扫 stdout）已修并复跑验证（`-t 20` 10,598/10,688 ms 与窗口一致）。
- **算子名清理（`lane/prl-uri-ids @ 26531f120f`，两笔）**：① `fvm/compile.cpp` 的 40 行 `{URI, OpCode}` 指令表整张搬进新文件 `fvm/inline_operators_registry.{h,cpp}`（文件名带 registry ⇒ 按守卫规则 4 计入 home，**未改守卫、未改基线**），`compile.cpp` 只剩薄壳；② `prl/taskflow.cpp:1310` 的 `":op/slice_sub"` 改问属性——`OperatorTable::subscriptFormOf(oper) == SubscriptForm::Slice`（属性由 `builtin.cpp:863-865` 的 `declareSubscriptForm` 声明，读取 lock-free；**不新增字段、不碰 `operatorTraitBits`**，避免 hash 与 AST 金标跨车道变动）。语义依据：`takesAPiece` 判据要的是"call 拿到的是值的一块"，`Slice` 正是那一块。读数：`check-operator-uri-literals` **440 → 401 → 400**；`feat/para -Tier all` 6 计划 `total 135 / pass 101 / fail 0`；构建退出码 0。差的最后一步是换底到当尖后的 `-AsMerge` 枝面读数。

## 2026-12-02 19:45（协调者）口径更正：上一节的 1.20× 是墙钟，不作判据

- **上面 18:45 那条"归并 1.20×/1.21×"按口径撤回为附注**：那是**进程墙钟**比（`wall` 含 `shuffle` 与建数组约 6.0–6.5 s），而并行判据一律是**程序内 `time::now()` 框被测部分**——负责人 12-01 已定（`D-1201-099` 原话："打乱值当然不能测进去……用 camel 自己测量自己的部分性能吧，全程序墙钟……不作判据"），决策者 12-02 复述（`D-1202-210`）。**含 shuffle 的墙钟比有算术上限**：(6.1+6.7)/(6.1+2.2)=**1.54×** ⇒ 在墙钟上 5× 数学上不可能达到，1.20× 不是回退。
- **判据改挂**：`benchmarks/parallel/cases/merge_sort_blocks_timed.cml --arg n=100000000 --arg leaf=1000000` 的 **`sort_seconds`**（新夹具）/ 老案例 `test/cases/para/core/merge_sort.cml` 的 **`own`**，对同窗同引擎串行。**≥3.04× ⇒ 没退、继续往 5× 修（GC 闸门 a/b）；<3.04× ⇒ 二分 `1ebb..234d46463a`**。墙钟比与 `shuffle` 占比照记 meta 作附注。
- 三步证据：①上午 6.69/2.20 是 `own`（报告 §3 原文"`own` = 程序自己 `now()` 包住 `mergesort(arr)` 那一次调用"），同三轮 `wall` 8.72/8.24/8.37；②`6.69 + 6.1 ≈ 12.8` 正好等于 17:54 的 `fvm` wall；③夹具头注释原文"**the shuffle is 70% of this shape's serial run**, and a wall clock that includes it cannot say what the scheduler did with the part it can actually split"。

## 2026-12-02 19:30（协调者）同一把钟两枚二进制：默认宽度两种写法都在 5 倍以上；`-t 20` 4.97 贴线，仍不算过

- 量具先改：`lane/prl-timed-fixture @ 76a3cea627` 把两个程序的计时换成 `time::timed`（行名 `sort_seconds` 不变），已进合并车；页 `internal/reports/2026-12-02-prl-5x-timed.cn.md`（integration `d247b7cec9`）。
- 身份：`2076690ea3`（`sha256_16 FE524EEC3ECC2457`，本机 Windows 编、干净）与 `1ebb86047c`（`BA486972796281EF`）。同窗 19:01–19:15、每格 5 轮丢热身、同轮 `fvm -t 1` 作分母。
- `2076690ea3`：新夹具默认宽度 **5.37 倍**（1.430 s）、`-t 20` **5.36 倍**；老案例 `own` 默认宽度 **5.66 倍**（1.370 s）、`-t 20` **4.97 倍**（1.512 s）。
- `1ebb86047c`：同四格 **4.02 / 3.72 / 3.60 / 3.01 倍** ⇒ 两枚二进制里 `2076` 的 prl 绝对时间更快，**没有可归因的回退，二分不做**。
- 分母 `fvm -t 1`（`own` 中位）：`2076` 8.216/8.240 s、`1ebb` 7.610/7.770 s。meta：墙钟比 1.86–1.94 倍、`shuffle` 占墙钟 fvm 48.3–48.8 与 prl 76–84 个点、`cpu/wall` prl 2.36–2.77。
- **这窗不是安静窗**（逐轮 31.5/100/99.9/56.4/37.8/31.7 个点），两枚二进制同轮背靠背、按同轮配对，所以对照成立、绝对数不标安静窗。`2076` r1 一次 `MemoryExhausted`（`std::prl` 块空间拒 47.7 MB）记偶发——**后来定性为环境（宿主提交耗尽），见下一节**。
- 17:54 那组 `1.20 倍` 继续作附注、数保留，不作判据。

## 2026-12-02 19:40（协调者）判据更正：默认宽度达标不算过，`-t 20` 也要过；`MemoryExhausted` 定为环境

- 决策者 `D-1202-226` 指出：**判据原文是「`-t 20` 绑物理核」**，老案例 `own` 在 `-t 20` 是 **4.97 倍**（差 0.6 个百分点），且那窗不是静窗 ⇒ **不能写"判据收齐"**。要求：① GC 闸门 a/b 剩下的照修，把老案例 `-t 20` 推过 5 倍；② 冻结夜静窗按 `time::timed` 口径正式量**四格**（新夹具/老案例 × 默认宽度/`-t 20`），**四格都过才算过**；③ `MemoryExhausted` 不当偶发放过。
- ③ 的结论（车道核了报错文本）：`error[...]: Out of memory in pass 'std::prl': The block space (data blocks) is exhausted: the host refused an allocation of 47.7 MB with 3457.1 MB in use; the host has no more memory to give; the space has no limit of its own.` ⇒ 走的是 `src/kernel/core/mm/growable.cpp:100-111` 的**宿主拒绝分支**（`throwHostExhausted` 只在 `VirtualAlloc` 真失败时抛），不是限额分支（那会说 `does not fit in any of the N segment(s)`）。当时系统提交余量只剩 1.1 GB、同一台机上另一条车道的探针工作集 23.7 GB ⇒ **环境（宿主提交耗尽），不是阈值、不是碎片、不是并发预留重复计**。
- 判据改写：`MemoryExhausted` 这条从"查缺陷"改成"**查明为环境，并给出健康窗 0/12 的正向证据**"；`-t` × `block_mb` 扫描取消（没有限额分支就扫不出并发预留）。

- 2026-12-03 07:40（协调者） **确定性两步判结论（`task-692`，`D-1202-430`）**：tiles 的算术与 plan **逐字节确定**（三后端各 5 跑，前 6 行 708 字节全同、三后端互比也同），逐元素对闭式参考 **0 差**；第 7 行 `benchmark` 的差异只落在 77 个计时字段。**不开缺陷行**；唯一建议是用例整洁度（第 7 行把计时打进 stdout，会让"逐字节"用例误红）——归 `misc` 一行改动，原用例未动。宿主必须 `--devices 6`（0–5 被 VLLM 占，属环境）。
- 2026-12-03 07:40（协调者） **prl 加速的经手人查清并重新派车（`D-1202-450`/`452`）**：历史车道 `prl-parallel`（交回枝 `lane/merge/prl-parallel-nested-subflow`）已无成员；读数现状 = P2 默认 28 线程 **5.440×** 过、`-t 20`（掩码 `0x0FFF5555`）**4.906×** 未达 5×；`prl_handoff_functional` **6/6 红**（`gave_up=1: the gate gave up on a collection`）。三件落点：① 上层起 task 粒度（`worthTask` 的 Call 分支；旧口径"递归被调不再算值得一个 task"作废）② 下层就地跑（`handoff.cpp:264-305 runForkBody`、`hosted.cpp:33-40 fastVmSafepointSlowPath` 无 poll hook 时就地收集）③ 等待不自旋（`joinFork` `handoff.cpp:313-325` 的 `yield()` 自旋；正确形状 `taskflow.h:116-118 mm::BlockingWaitScope` 写了、钩子注册在 `taskflow.cpp:1329`、**实现没跟**）。验收：`-t 20` 静窗 5 轮中位 ≥5.0×（分母同轮同引擎串行、掩码写清）、四格都过、6/6 转绿。派给 `lane-stdlib-reds`（它手上 vmap 四笔车仍第 1 位，prl 排在其后；先做零成本读活）。

- 2026-12-03 07:35（协调者） **prl 三件活推进（`lane-stdlib-reds`，枝 `lane/prl-parallel-shape`）**：旧枝判"不能复用"（`lane-merge/prl-parallel-nested-subflow @ 5fbf84c3f0` 落后当尖 1434 笔、`taskflow.cpp`/`taskflow.h` 两文件同冲突，且那 3 笔的语义正是要作废的旧口径 `forkLevel`/`parentForkLevel`），从当尖新起。已落三笔：`03018ce781` 两个 profile 计数器（`forkInlineRuns`、`joinWaitNs`，`if constexpr (kProfile)` 内）、`f44f8bd3b5` ①上层起 task 粒度（`worthTask` 的 `Call` 分支加"预算未用完"，`2 * executor_.num_workers()` 与 `handoff.cpp:243` 同倍数，预算用完退回三条既有判据）、`0448f6fd77` ②下层就地跑（`ForkHandle::awaited` + `AwaitedFlag` RAII + 父线程在等时不再 offer；tree 与含 const 修正的版本相同 `398a35601a`）。
  - 读数：profile 构建 `BUILD_EXIT=0`（增量 15 s），二进制 `afdf4a472b7c`；fast 层 `para`+`compile` `total 2706 / pass 2019 / fail 1 / skip 686`，**唯一红 = `prl.gc_stress_major`（`gave_up=1: the gate gave up on a collection`）**，`history` 早有案（`double free or corruption (out)` 一族）⇒ **新增红 0**。
  - `prl_handoff_functional` 实为 4 条（不是 6 条）：`four_threads_shapes` / `nested_depth_three` / `gc_stress_generational` **PASS**，`gc_stress_major` **FAIL** ⇒ ①② 落地后 **3 绿 1 红**，剩下的正是 ③"等待不自旋"的目标症状，与"③ 等 `joinWaitNs` 基线再改"的顺序一致。
  - 注：跨 commit 比二进制**一律比 `tree` sha、不比二进制 sha**——`build_stamp.cpp` 把 commit id 编进二进制，tree 相同而二进制 sha 不同是正常的。

- 2026-12-03 07:45（协调者） **口径澄清（`lane-stdlib-reds` 查证）**：`prl_handoff_functional` 计划文件里是 **4 条**（`four_threads_shapes`、`nested_depth_three`、`gc_stress_generational`、`gc_stress_major`）；history 早先写的 **6/6 红是"6 次运行"不是"6 个条目"**——`gc_stress_generational` 与 `gc_stress_major` **各跑 3 次**，2×3=6 全红。`prl_stats` 的 `stats_on/off` 属另一个计划文件（`prl_stats.plan.toml`），不在该计划内。**两个数字不并存，口径钉死为"4 条 / 其中 gc_stress 两条各跑 3 次"。**
- 2026-12-03 07:45（协调者） **③ 的判据口径（定稿，不改）**：`等待占比 = Σ_线程 joinWaitNs / (wallNs × workers)`——分子是各线程等待时间之和、分母是"墙钟 × 线程数"= 本轮可用线程时间总量，与 `busyNs` 同量纲；另附只读不判的主线程版 `主线程 joinWaitNs / wallNs`。**明确不用"等待 / (等待+计算)"**（该分母排掉池内等待、会抬高占比）。5 轮取中位，两组（默认 28 线程；`-t 20` + `0x0FFF5555`）各写清。`< 5%` ⇒ ③ 只做 `done.wait(0)` + `mm::BlockingWaitScope`（去掉手动 `region->leave()/enter()`）；`≥ 5%` ⇒ 再加"等待期间扫 `handles_` 认领并跑"。
- 2026-12-03 07:45（协调者） **二进制比对口径**：跨 commit **只比 `tree` sha**（`build_stamp.cpp` 把 commit id 编进二进制，tree 相同而二进制 sha 不同属正常）；库位置写"随可执行文件收在 `out/latest/bin/` 旁、从那里加载"，不再取库 sha。

## 08:07 prl 验收第一窗：两组都未达（A 4.949×、B 4.548×），跑器中位算法记一笔缺陷

- **口径**（`D-1202-454`/`D-1202-480`，一字不动）：A 组 `std::prl` 默认 28 线程、无掩码，分母**同轮** `std::fvm -t 1`；B 组 `-t 20` + 掩码 `0x0fff5555`，分母同掩码；**5 轮中位、预热 1 轮不计**；判 A 组 ≥ 5.0×，B 组照报。
- **读数**（窗口 08:00:48–08:06:42，二进制 `8ccce729` / sha256 `E37859D0F830A2F3`）：
  - A：预热 `4.842`；五轮 `4.725 / 4.949 / 4.813 / 5.14 / 5.21` ⇒ **中位 4.949×**（NOT MET）。
  - B：预热 `4.255`；五轮 `4.681 / 4.553 / 4.543 / 4.744 / 4.174` ⇒ **中位 4.548×**（NOT MET，照报不判）。
  - 分母 8.5–9.25 s 稳定、分子 1.67–2.18 s 波动；**后两轮明显更快**（热机成分），**多个核只跑到 10–50%**（28 线程 / 20 物理核 = 每核 1.4 线程）。
- **跑器缺陷**（决策者 `D-1202-482` 点名）：`RESULT A-default: n=6 median=4.896x` **把预热轮算进了中位**。改法：只取正式轮、打印 `n=5 (warmup excluded)` 与被排除的预热值。**改的是统计，不是判定口径。**
- **下一步**：`task-697`（`lane-stdlib-reds`）用枝上 `joinWaitNs`（`03018ce781`，`if constexpr (kProfile)`）出每轮**等待占比** `Σ joinWaitNs / (wallNs × workers)`：**≥5%** ⇒ 只做 `done.wait(0)` + `mm::BlockingWaitScope`（去掉手动 `region->leave()/enter()`）；**<5%** ⇒ 走并行效率/亲和性（不改语义）。改完同窗重测，报每轮与中位。

## 19:05 `700`/`701` 剖析定案：46× 是「每次递归都重做一次特化可行性」，与线程数、GC、任务图、图形状全都无关

- **口径**：时间用 Release（`db2ed04b2d`），计数用 RelWithDebInfo profile 构建；`prelim-not-quiet`，宿主 load 44–66（1m），`nproc=32`、`workers=32`。**profile 在 n=33 会给出 71 s / 3.5 GB 的测量假象**，那不是产品数。
- **a1 plain**：`[prl-join] join_wait_ns=164816478 workers=32 wall_ns=2832035691`（join 等待 **5.8%**）；`[taskflow] run: task_graphs=0`；`graph 'fib' is serial: runs as bytecode`、`graph 'main' is serial`。Release n=33：`jit 0.11 s`、`prl 0.96 s`；`prl bytecode=false 0.20 s`（n=26）。RSS 28 MB。⇒ 慢在**字节码解释器逐节点跑、无并行度**（32 线程只有 1 个在忙）。
- **a1 opt**：Release n=30 `prl 0.28 s → prl+opt 13.00 s`（**46×**），RSS **28 → 743 MB**（**26×**）；`task_graphs=0` 两侧都是 0；`diag` 显示 opt 后多出 `fib$spec1/141/133` 三张图且全 "runs as bytecode"。
- **决定性对照**（`-vv`，n=10）：含 `spec` 的日志行 plain **0** / opt **54 997**；样例 `Specialize FUNC node 6 callee='fib' bindings=0.` + `constructInPlace begin: name='main$spec0'`。⇒ `std::opt` 的产物被当成**类型特化根**，执行期**每次递归调用**都走一次 `inlineCallableInDraft → specializeDirectFuncInDraft`（`draft_inline.cpp:1458`、`txn.cpp:894/1119`）并做一遍 `collectDirectFuncSpecializations`（`:581`），结论永远为空、`bindings.empty()` 在 `:1479` 才返回 ⇒ **这一趟纯亏**。
- **排除项**：`onCallCycle` 不在空绑定这条路上（只在 `bindings` 非空且位于分支臂内时调用，`:699-702`）；GC 0 次；`task_graphs=0`；图形状 18 节点不变、分支/循环/闭包 0 变化（`lane-enter-shape` 的 `GRAPH_STATS`：plain `{nodes:18,edges:20,opers:5,direct_calls:3,indirect_calls:1}` / opt `{nodes:18,edges:19,opers:6,direct_calls:4,indirect_calls:0}`）。**死图**（opt 后 `main` 无人引用）**被规划、不执行、不花时间**（输出只有一份 `832040`）。
- **两刀**（`D-1202-703` 的修法，一件一交一合）：① 入口处**便宜前置判据**——callee 声明既无 `with` 形参、无闭包槽、无函数类型形参 ⇒ 直接 `return false`，**不碰 `transaction.edit()`**；落前先跑 3 行探针验「空尝试占 99%+」（`inline_entries`/`specialize_entries`/`with_bindings`/`empty`）。② `std::opt` 提交时**不该把结果标成特化根**（或在 plain/opt 之间保持同一 derivation 语义）。
- **判据**（`D-1202-703`）：① 任何程序 `prl ≤ fvm × 1.1`（a1 `fib(33)` ≤ ≈460 ms）；② 掩码 `0x0FFF5555` 下比 `fvm` **≥ 5×**（目标 30–60 ms）；③ 10 轮范围在中位 **±15%** 内；另 `std::opt` 后**不比 plain 慢**。
- **枝**：`lane/prl-specialize-cache @ db2ed04b2d`（探针已撤出树，补丁存 `D:\Temp\prl-lane\opt-variant-probes.patch`）。

## 19:20 opt-variant 崩溃：不是 rewriteNode，是「换值没换声明」那一对（记账，未落）

- 现象：`std::opt` 在 `grad_cse.cml` 上中止（`0xC0000409` / `exit -1073740791`），stderr 首行 `[variant] the reference trace cannot use the type of a Variant: … code 1610612746 … not an enum's`，值 `tag=0 fields=0`。
- 定位（gdb）：mark 期根追踪 `markObject → Variant::updateRefs → abort`，`tracer=FramePool.activeFrames`、`ownerKind=Tuple`、`slot=3`，layout `(void, f32[2], f32[2], <w: f32[2]> (x: f32[2]) => f32 pure, int×6, string, int, int, string)` ⇒ `main` 静态区槽 3 **声明成 `loss` 闭包类型、装的是 `:enum/make` 的 Unit 变体**。
- 缺口：提交处那一对——`draftStaticDataType()`（`draft_session.cpp:441-458`）在 draft 的 `staticSlotTypes_` 未被改时返回 fallback 图的旧 tuple 类型，`cloneStaticSlot`（`:563-579`）按旧声明克隆 ⇒ **值换了、声明没换**。探针 5/6/8 全静默 ⇒ **不在 `rewriteNode`**（`variant.cpp` 一个字节未动）。
- 状态：**记录，今晚不落**（要碰提交路径，冻前风险）；探针是临时文件（`gen.cpp`/`draft.cpp`/`draft_session.cpp`/`defunctionalize.cpp`），**任何提交前必须删净**。

## 2026-12-04 07:16 协调者：`lane/rq1-runner-bridge-path` 判退役并清枝

- 状态：交回后已等 73.6 小时（上限 12），插件点名。
- 判定：**退役**——合并位按四问判过“已完成、不合也不删”，内容已被尖上的 runner 路径取代；它不产生新读数，定版不依赖它。
- 处置：本地打存档标签 `archive/lane/rq1-runner-bridge-path` 后删枝（标签只留本地，铁律 12）；远端无此枝，无需清理。
- 依据：插件 `merge-behind` 提醒 + 合并位 06:5x 交回的丢弃清单（“retired, neither merged nor deleted”）。

- **07:17 更正（清枝没做成，按实际记）**：存档标签已打（本地 `archive/lane/rq1-runner-bridge-path` = `75a5dbfb76`），但**枝删不了**——`D:\Projects\Camel-wt\coverage-table` 这个工作树仍 checked out 在该枝上，且 `git status` 有 **63 个脏路径**（最后一次提交 12-01 05:35，目录最后写入 12-01 04:11）。**不是本会话创建的东西，不删**（铁律 12）；定版后确认没有活会话再用，届时先看那 63 个脏路径是不是要留的东西（可能含未提交的读数），再决定“提交保存 + 删树 + 删枝”。当前它不影响合并与定版：该枝不产新读数、合并位已判不合。
  - 2026-12-04 13:45（协调者） **定版日：本项今晚不排车**。今天 17:00 定版（D-1204-139：16:40 填定版页、16:45 冻结读数、16:50 发布 develop、17:00 定版），车道全部让给定版读数与定版前必须落的车（Tiles 枝、编辑块 A 组、批处理 B1/B3、两处 jvp/macro 缺陷修复、表 3/4 对端移植）。**本项最后一次记录即下次接手的起点**；定版后按该条继续，超期原因不改判（不缩短、不合并）。

## 2026-12-04 夜：`lane/prl-timed-cpu` 判删（协调者）

- 2026-12-04 21:10（协调者） **判删**（事项主人=协调者，`D-286` ③ 口径下自判）：标签 **`archive/prl-timed-cpu-9a2534d9`**（尖端 `9a2534d9a5`，5 笔、落后 1726 笔、末次 12-03 09:06）。这条枝测的“timed cpu”口径已被后来 B3/`D-272` 那几组读数覆盖；`C-1202-69` 曾写“排队前由车主换底”，现按判删处理，**要续从这个标签换底重开**。树 `D:\Temp\wt-timed` 干净后摘除、`-D` 完成。

## 2026-12-04 夜：账目更正与搁置（协调者）

- 2026-12-04 21:30（协调者） 分支清单按实际存在的枝重写：保留 **1** 条，移除 **27** 条已删/已被取代的枝（lane/prl-mergesort-worthy-task、docsgen/w4-take-and-run、lane/exec-plan-counters、lane/prl-map-fault-order、lane/prl-width-tool、lane/prl-handoff-readings、lane/prl-timing-harness、lane/prl-recipe-align、lane/prl-parallel-fork、lane/prl-parallel-forkbody-safepoint、lane/taskflow-wait、lane/prl-depth-ceiling、lane/prl-profile-switch、lane/prl-depth-ceiling-2、lane/prl-call-loop-host、lane/prl-slot-init、lane/prl-merge-sort-window、lane/prl-cases-to-each、lane/prl-gc-defaults、lane/prl-poison-merge-window、lane/prl-outside-region-kernel、lane/prl-monte-carlo-units、lane/prl-uri-ids、lane/prl-timed-fixture、lane/prl-timed-cpu、lane/prl-parallel-safepoint、lane/prl-scalar-split）。移除不是「这件活做完了」，只是那份清单不再指向不存在的枝。
- 2026-12-04 21:30（协调者） 阶段改为**搁置**：本周期（截稿与合并队列）没有车道留给本事项；恢复时从上面保留的枝里挑一条换底，或按 internal/backlog.md 的编号重开，先在本 history 写清「从哪条接着做」。搁置不等于取消。

## 2026-12-04 夜：`lane/rq1-runner-bridge-path` 的判定（协调者）

- 2026-12-04 21:40（协调者） 插件点名它「交回后已等 **87.9 小时**（上限 12）」。查账：**它其实没有交回**——枝停在 `75a5dbfb76`（12-01 05:35 `rq1 matrix: the cpp runner needs the runtime DLL on PATH, and a clean workdir per cell`），树 `D:\Projects\Camel-wt\coverage-table` 里压着 **63 个未提交改动**（`run_cell.ps1`、`docs/*`、一堆 `internal/` 移动与删除），**一笔都没提交**。
- 2026-12-04 21:40（协调者） **判定：不排车、不删。** 没有提交就没有“交回”这回事，合并位无从读起；树里那 63 个改动是**别人 12-01 的工作**，按铁律 12 不代为提交、不丢弃。**恢复条件**：主人（原 rq1 matrix 那条车道）先在那棵树上把改动整理成一两笔提交到本枝，再按铁律 24 出 `-AsMerge` 读数；在此之前它不占合并队列，也不算“在等”。
- 2026-12-04 21:40（协调者） 若到 12-05 中午仍无人认领，再按“存档后删”的规矩判（先打 `archive/rq1-runner-bridge-path-75a5dbfb`，树里未提交的东西在删除前另存一份到 `G:\Temp\` 并记清单）。

## 2026-12-06 清理线：阶段由「搁置」改为「等第四阶段」

- 依据：\internal/plans/2026-12-05-to-0-3-0.cn.md\ 主线条 1 / 9 / 11 与「顺序」四阶段——主线条 11 的注：驻留执行随第四阶段 `prl` 只留一条执行路径的重构一起做。
- 搁置的理由（截稿与合并队列没有车道）已经消失；本项属于 0.3.0，不再作为搁置项挂着。
## 2026-12-06 15:30 协调者：	imed.prl 的 2 秒台阶另起一线，442cd94d92 保持退掉（D-1206-80 ②b）

- 轨迹：142 **456.4 ms（pass）** → 143 2048.3（不可比）→ 144 2097.9（不可比）→ 145 2132.0（红）→ 尖 82c46512c4（442cd94d92 已整笔退回）**2056.3（不可比）**。⇒ **退回没有改善**，回归落在 142→143 之间，不是占槽那笔。
- 处置：442cd94d92 **保持退掉**（不回退这次退回）；	imed.prl 由 lane-parked-rebase 在 142→143 窗口按 **CPU 时间**二分（墙钟在 load 60–76 下不可比），先查 8095650245（prl: the scheduler's granularity is one rule, and the call hand-off it had is gone）在不在窗口里；**不再退第二笔**。
- 记录在案：untime.timed/timed.prl 已连续两次 
otcomparable（143、144），晋级按名重读一次仍不可比 ⇒ 已写进 
ot_judgeable_twice 记录并打印，**不做第三次豁免**。

## 2026-12-10T14:18+08:00 lane-misc：安排

无归属枝登记：branches 加上今天无归属清单里归本事项的 3 条 —— "lane/C-1208-348-each-linear-says-why"、"lane/C-1210-565-block-grain-shape"、"lane/C-1210-566-570-dispatch"。

## 2026-12-16 16:35 协调者：从 backlog 收四张 prl 卡

`C-1204-163`、`C-1204-190`、`C-1204-221`、`C-1204-222` 移入 [worklist-from-backlog.md](worklist-from-backlog.md)。`shapes.prl_off` 的 verify 仍要求“要么两个读数都给、要么都不给”；`abandonPendingCall` 仍只丢结果、不跑被放弃调用位置的 rows；`gc_stress_generational`/`gc_stress_major` 的 GC 闸门仍是未结；`C-1204-221` 的每轮唤醒开销原挂的 `prl-element-grain` 已作废，随本批转来本事项。`C-1204-193` 的 90 s 深尾调用崖已由同机读数否掉（`tail_deep -t4 0.29 s`），余下每轮开销由 `C-1204-221` 接续，故该卡在 backlog 里标作废。移入时原日期、来源、内容与判据原样保留。

## 2026-12-16 17:02 协调者：安排

从 `internal/backlog.md` 挪入 2 张：`C-1204-124`（`.prl` 用例写死的等待与超时让负载变成红）、`C-1204-136`（`prl` 调度器在 hosted call / fault 路径上确定性挂死）。见 `worklist-from-backlog.md`。
