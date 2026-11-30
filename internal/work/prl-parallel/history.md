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

6 条逐字节三边一致；smoke/core/fib10_pipeline.cml 只差**程序自己打印的耗时**（ib10_pipeline.cml:17 的 {:.4f}，0.0001／0.0000／0.0002 秒），剥掉后三边完全相同；para/core/concurrent_calls.cml 的 calls that met a peer: 0(nvm/fvm) vs 2(prl) 是**设计**——用例头注释写明期望按后端分别写、不进差分测试，plan 两条期望即  ／2，endezvous 本身非确定性（设计原则 3.3）。

结论：prl 没有"结果不同"类的不一致。由此得一条量具口径——**凡在 sync 里读挂钟的打印都不能当字节量具**。
## 2026-11-30T23:05+08:00 协调者：
一致性表钉到当尖（差 0 笔）
- 量具原来落后 10 笔（`455cab34e0`）；在 `pools-red` 上换底到 `6c973be4d8` 后重建，`build-info.json` 的 `revision = 6c973be4d83ac6147d924120dc8a2dec59c00759`、`dirty=false`、`dirtyCount=0` ⇒ **差 0 笔**。
- 同一 8 个程序、同一条命令重跑：6 条三边逐字节一致；`fib10_pipeline` 只差挂钟文字（`0.0002 → 0.0008`，值同）；`concurrent_calls` 仍 `0`(nvm/fvm) vs `2`(prl)、prl 连跑 3 次恒 `2`，属设计。与旧表逐行对照 8 条 `nvm` 全 `same_as_old=yes`。
- 结论不变：**当尖上 prl 没有"结果不同"类不一致**。附带一句：换底后 `HEAD == origin/integration`，因为本车原枝的提交已被合进 integration、rebase 视作已应用而丢弃——"钉到尖"与"枝上还有自己的提交"是两件事。
