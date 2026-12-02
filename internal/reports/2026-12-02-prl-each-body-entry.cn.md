# `prl` 的 EACH 体：让调度器直接跑父图字节码里那个区域（设计定稿）

**目标**：`prl -t 1` 上 1/4/8 节点的斜率与 `prl` map 相差 ≤10%，`each/map ≤ 1.05`。
**性质**：这是“`prl` 只留一条执行路径”的第一步——做完后**删掉逐节点解释 EACH 体的那段**，不留两条路。**已批准**：主案 A1' 照此做、备案 A2 不做；(b) 取①（链接期按循环把 `prl` 驱动的 EACH 的 `LEND` 出口换成 `RETN`，同图里嵌套的 `loop` 不动）。

**前提读数**（本机 `-t 1`、n=200000，每轮 ns = 时间/200000）

| 体节点数 | 1 | 4 | 8 | 斜率 |
|---|---|---|---|---|
| `prl` each | 22.9 | 59.0 | 170.7 | **28.0 ns/节点** |
| `prl` map | 40.1 | 48.4 | 69.7 | 5.3 ns/节点 |
| `fvm` each | 20.3 | 27.6 | 49.0 | 5.4 ns/节点 |
| `fvm` map | 35.0 | 43.1 | 64.0 | 5.3 ns/节点 |

`fvm` 两行同速 ⇒ 不是 EACH 的语义问题，是 `prl` 里同一份体存在两条执行路。

## 1. 主案 A1'：调度器驱动循环、字节码跑体（不改图、不加图形状）

### 1.1 一句话

不把体 outline 成新图。字节码本来就是一段程序，循环在里面已经是**带边界的三条指令**；让 `prl` 成为“谁推进轮次”的主人：**每轮进程序一次、在轮的出口返回**，体内部仍由程序自己链着跑。

### 1.2 已经有的东西（逐条给位置）

1. **循环在字节码里就是“区域”，有起点/出口**（`src/stdlib/std/fvm/bytecode.h:45-53`）：`LBEG` 开始；`LTST` 条件之后跑、循环停时跳到 `fastop[0]`（LEND）；`LEND` 体之后跑、还有下一轮时跳到 `fastop[0]`（本轮第一条指令）。⇒ **区域起点 = LTST 之后第一条指令；出口 = LEND**，两者都是可寻址 pc（JUMP 目标链接期变绝对）。
2. **“含循环的图”本来就能整段交给字节码跑**（`src/stdlib/std/prl/handoff.cpp:724-737`，“A loop with nothing to fork”）：注释原话 “a walk costs four to six times the bytecode of the same graph”（设计原则 9.10）。**这正是本方案的现成证据**；`each` 没走它，只因为它的轮次是“可分给 worker 的东西”。
3. **进程序入口就是 pc**（`handoff.h:109 call(pc, graph, region, fill)` → `hosted.cpp:60 callHosted` → `callBorrowed(pc, frame)`）：从任意 pc 进入是既有能力，不需要新入口。
4. **每 plan 一次、每轮只读**的缓存层已存在（`GraphPlan` 的 `linearSteps`/`resolvedOpers`/`operArgs`），新表放同一层。
5. **`block_programs.*` 不适用**：`BlockPrograms::add(uri, Program*, GCGraph*)` / `byOper(OperId)` / `byUri(uri)`（`block_programs.h:43,52`）按**算子身份**索引，回答“这个算子有没有现成程序”；EACH 体不是算子，是**图里的节点区间**，没有 URI/OperId ⇒ 新表**按区域（循环）索引，不按 `OperId`**。

### 1.3 缺的三件（就是要写的代码）

**（a）“循环 → (区域起点 pc, LEND pc)”表。这张表编译器里已经有一半**：`compile.cpp:240-241` 注释即 “By loop of the plan: the pc after its LBEG (where a round starts) and the pc of its LTST”，局部变量 `loopRoundStart` / `loopTestPc`（key = 循环在 plan 里的位置），LEND 的 `fastop[0]` 已经是 `loopRoundStart`（`:297-299`）。**它们只是没导出**。⇒ 把 `loopRoundStart` 与 LEND pc 放进编译结果（`compile.h:31-35` 现在只有 `codes`/`graphs`/`offsetMap`）→ 经 `FastVMSchedPass`（`fastvm.cpp:655`）→ `prl` 的 handoff image → 挂到 `ExecLoop`（`exec_plan.h:95`，新字段 `bytecodeRoundPc`/`bytecodeLendPc`，0 = 没编）。**不改图、不改节点、不改图的数量**，只多一张元数据表。
**回答“有没有 node→pc 映射”：没有**（`offsetMap` 只是 图→入口 pc，`compile.cpp:815-843`）；**也不需要**——区域边界不用节点映射，只要循环那三个 pc，编译时现成。

**（b）“单轮模式”的 LEND：跑到 LEND 就 RETN，不跳回本轮起点。** 现状 LEND 无条件跳回轮起点（把自己跑成整循环）。两法取一（建议前者）：①**按循环决定**：链接期给被 `prl` 驱动的循环（EACH，`ExecLoop::join != Join::Loop`）把 LEND 的 target 换成一条 `RETN`，同图里**嵌套的 `loop`** 保持原样；②新增 `LEND_R`（同义、出口是 RETN），链接期替换——更显式，但动指令集。

### 1.3.1 每轮进出契约

| 项 | 内容 | 谁填 |
|---|---|---|
| 元素 | LTST 自己从循环状态算（区间/数组），与 `loopTest` 同一套（`loop_frame.h:319`） | 不填，只要循环状态在位 |
| 轮号 | `roundSlot` | `prl`，每轮一次槽写 |
| 外层读到的槽 | 与今天 `carryInput` 同一套（`taskflow.cpp:2403-2450`） | `prl`，**每 block 一次**（不是每轮） |
| 元素/下标端口 | LTST 写入 | 程序 |
| 结果 | `bodyResultSlot`（已有），RETN 后从帧读；RETN 返回值 = 本轮状态（继续/停） | 程序返回、`prl` 读 |
| join | `Position`：`setSlot(r, result, arrayType)`（`loop_frame.h:266-270` 现成）；`Keep`：`appendSlot`、`if` 为假不 join | `prl`，同一个 `joinEachRound` |
| 早停/故障 | `first`/`fastest` 的停由 `prl` 判（`loopEnd` 停语义不变）；故障从 `callHosted` 以 `Diagnostic` 抛出，块内 `catch`/`faultAt` 不变 | `prl` |

**每轮预算**：进程序 1 次 + 轮号写 1 次 + 结果读 1 次 + join 写 1 次 ≈ 与 map 元素调用同档 ⇒ 目标斜率 ≤ 5.8 ns/节点（map 的 110%）。

### 1.4 动哪几层

| 层 | 改动 | 规模 |
|---|---|---|
| 字节码 `src/stdlib/std/fvm/` | 导出循环三 pc；EACH 的 LEND 出口换 RETN（或加 `LEND_R`） | 小：一张表 + 一处 target 替换 |
| 执行计划 `exec_plan.h` | `ExecLoop` 加 `bytecodeRoundPc`/`bytecodeLendPc` | 极小 |
| 调度器 `src/stdlib/std/prl/` | `handoff.cpp` 判定“这个 EACH 的图按新路编译”；`taskflow.cpp` 轮循环里体段那次 `runNodesInRange` 换成一次 `handoff_->call(roundPc, graph, taskRegion, fill)` | 中，约 80–120 行 |
| 编译侧 `src/stdlib/transforms/`、`src/compile/` | **不动**（A1' 相对 A2 的关键优势） | 0 |

### 1.5 语义清单怎么保持（逐条给现存用例）

| 语义 | 怎么保持 | 用例 |
|---|---|---|
| `Position` join | 结果写本轮位置（`setSlot`） | `test/cases/para/core/unordered_foreach_smoke.cml`、`unordered_foreach_timing.cml`、`benchmarks/parallel/cases/each_vs_map_timed.cml` |
| `Keep` join（带 `if`） | 条件真才追加；条件判定仍由 LTST/条件区在程序里做完 | `test/cases/para/core/keep_keeps_every_round.cml`、`test/cases/consistency/comprehension/each_forms.cml` |
| `first` 早停 | 停仍写在 `roundSlot = -1`（`loop_frame.h:431-459`），轮次选择规则不变 | `find_for_one_or_none.cml`、`find_zero_is_a_value.cml` |
| `fastest`（race）早停 | 同上，赢家由调度器判 | `race_fastest_takes_the_fast_arm.cml`、`race_for_fastest_node.cml`、`race_reports_the_earlier_round.cml` |
| 带效应轮“跑完丢结果” | 效应在程序里照跑；丢结果不影响效应顺序 | `each_effect_joins.cml`、`test/cases/para/core/map_ordered_effects.cml` |
| 故障传播 | `callHosted` 抛 `Diagnostic`，块内 `catch`/`faultAt` 不变 | `test/cases/para/exec_pred/fault.cml`、`handoff/fault_after_caught.cml`、`fault_deep.cml`、`fault_slow_earliest.cml` |
| 每轮 `loopTest` 绑定 | 由 LTST 承担（同一规则），`prl` 不再自己算元素 | `test/cases/consistency/comprehension/range_rounds.cml` |
| 闭包捕获/外层变量 | `carryInput` 那套不变（每 block 一次） | `closure_capture_gives_its_box_back.cml`、`arm_reads_outer_value.cml` |
| 体里含分支 | 程序里本来就是 BRCH；**验收要求全部形状都走新路**，含带分支的体 | `test/cases/para/exec_pred/branch.cml` |
| 区域外出口（`break`/`continue`） | **验收要求新路覆盖**：只有施工中间态可以退回旧路，落地前这一类必须自己有用例 | 新增一条（以该路径今天的读数为准） |
| 计数/轮数 | `roundSlot`/计数语义不变 | `test/cases/para/core/plan_counts.cml` |
| GC | 程序内 safepoint 已是 `pollSafepoint`（`handoff.h:92-97`），与调度器同一契约 | `--gc-check poison` 跑 `feat/para` + `benchmarks/parallel/cases` |

### 1.6 风险

1. **同图两个循环、一个由 `prl` 驱动一个由程序自跑** ⇒ LEND 出口必须**按循环**换、在链接期一次定。
2. **`carryInput` 的时机**：必须仍是每 block 一次；挪到每轮会白付 4–6 个槽拷贝，斜率立刻变差。
3. **`first`/`fastest` 的“跑完丢结果”**：体已跑完但不 join，效应照跑，要有用例证明。
4. **hosted frame**：每轮 `acquireHostedFrame(graph)`；`map` 每元素也这么做（5.3 ns/节点证明可接受），但要确认长循环里帧不被堆住（块化后每块复用同一帧）。**验收读数**：长循环 n=10^6 跑完，RSS 与帧数不涨（前后各一次、跑中一次）。

## 2. 备案 A2：`[condEnd, position)` outline 成独立图、父图放一次 CALL

只在 A1' 的 (b) 做不成时用。**动哪几层**：编译侧新 pass（建子图 + 父图 CALL）＋执行计划（`ExecLoop` 指向子图）＋调度器（每轮 `call(0, bodyGraph, ...)`）。**改图——多一种图形状，是决策者明确不想要的。**
**风险（高两档）**：①换帧后槽编号重映射，错一个槽就是静默算错（`closure_capture_gives_its_box_back.cml` 必须“先红后绿”）；②“体读外层”要从同帧读槽升级成跨图参数搬运；③效应相对次序要靠 CALL 的边保证；④**图的数量与形状**影响 GIR/golden/AST 哈希（`test/plans/feat/parse/golden/ast_hashes.txt`），会带一串期望更新。

## 3. 开工顺序

1. 先判 (b) 能不能做（10 分钟；`LEND` target 链接期可替换性、能否只为 EACH 换、嵌套 `loop` 是否不受影响）→ 判定一行发协调者再动手；
2. `ExecLoop` 两字段 + 链接期表；
3. 单轮出口（LEND→RETN 按循环替换）；
4. `taskflow.cpp` 轮循环换入口（`Position`/无 `if`/无 BRCH 先开，其余走原路）；
5. 每改一处跑 §1.5 对应的一条用例；合并前跑整层（`feat/para` + `benchmarks/parallel/cases` fast、`-t 1`≡`-t 4`、三形状 `sum` 逐位）；
6. 出斜率表（prl each / prl map / fvm each / fvm map）与 `each/map`（`call`/`inline` 两种体）的 `prelim-not-quiet` A/B；
7. **删掉逐节点解释 EACH 体的那段**（第 1 步之后它是死路）——**前提是新路已覆盖全部形状**：`Keep` 带 `if`、体里有 `BRCH`、`first`/`fastest` 早停、故障、**区域外出口**，每一类各有自己的用例。施工中间态允许“某类先走旧路”，**验收时不允许还有回退路径**；冻结前做不全的那一类当场报决策者，不留“暂时退回”的分支。

## 4. 记录：一条被否掉的假设（别再走）

第一步 `runEachInline`（跳过 `loopEnd`/`joinEachRound`/槽往返/每轮 safepoint）**实测零收益**（each_inline 14.8–15.8 → 15.4–16.1 ms），已回退。**钱不在“每轮运输”，在“逐节点解释”。**

## 5 范围更正（2026-12-02 17:05，车道查过代码后）

**第 1 片不是"图按段执行 + 三条缝"，而是"把 EACH 每轮的体换成一次 hosted 调用"：一条缝，120–150 行。**

理由：`prl` 走图时，**EACH 的体节点从来不由外层 walker 走**——今天每轮就是 `runNodesInRange(condEnd, position)`（`taskflow.cpp:2325-2660` 的那个轮循环）。所以只需要把**那一处**换成一次 `handoff_->call(roundStartPc, …)`，外层 walker 一行不用改；不需要让"循环之前/之后的段"也进程序（那是另一个工作项）。缝只有**一条**：`LEND` 之后。

更关键：`loopTest`、`loopEnd`（含 `joinEachRound`）、每轮端口绑定、safepoint **本来就在 VM 的 `LTST`/`LEND` 里**（`gotovm.cpp:479-506`）——`prl` 接上之后这些它**全都不用再调**，这正是"只留一条执行路径"。

**分步（每步一个可验中间态）**：① 编译期加缝（`CompileStrategy::schedulerDrivenEach`，只对 `prl` 的镜像打开；`case End:` 在 `LEND` 后 append 一条 `RETN` 并把 `LEND` 的 `fastop[0]` 改指它；**这一步不改执行，输出必须逐位相同**）；② `prl` 接轮体（先只开 `Position`/无 `if`，第一次出斜率表，期望 28 → 8–12 ns/节点）；③ `Keep` 带 `if` 与结果槽读回；④ `first`/`fastest` 早停 + 故障；⑤ 体含 `BRCH` 与区域外出口（做不全当场报，不留退回）；⑥ 删旧路。**第 2 步依赖第 0 片那张表**（`roundStartPc`/`afterLendPc`），所以第 1 片从第 0 片的枝换底。
