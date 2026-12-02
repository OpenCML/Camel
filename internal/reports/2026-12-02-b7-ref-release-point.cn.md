# B7 地基：`each` 里读同一个 `Ref`、之后再读它，在 `std::prl` 上的不变式违约

> 只读诊断。**没改代码、没改用例、没建枝**。读数枝 `verify/core-transforms-vjp @ a6c9c51903` = 我的 base `d5f7d1788b` + 一笔纯语料导入提交（`git diff --name-only d5f7d1788b..HEAD -- src` ⇒ **0 个文件**；403 个改动全在 `test/cases` 354、`benchmarks` 51、`showcase` 20、`scripts` 2、`internal` 12）。`d5f7d1788b` 是 12:09 构建时的 `origin/integration` —— **它此后又前进了，见第 8 节**。
> 二进制：`out/latest/bin/camel`，`sha256=739242c2c5cd`，建于 `2026-12-02T12:09:20+08:00`，`-NoBuild`（`[provenance] tip … artefact camel … sha256 739242c2c5cd`）。
> 最小程序 15 个（16 行读数），在 `probe-b7/`（未跟踪，不进枝：15 个 `.cml` + 8 个 `.plan.toml`），全部走 `camel-remote.ps1 -Plan probe-b7/*.plan.toml -NoBuild`。构建机 1m 负载 23–59，读数只做定性。

## 0. 一句话结论（先说与派工单不一致的三处）

**在 `std::prl` 上，只要一个 `each` 的体碰过某个 `Ref`（读或写），之后程序再读那个 `Ref`，就必炸** —— 崩点是 **`each` 之后那次读**，不是循环体的第二轮，也不要求 `each` 带写、不要求它降级成 LOOP：

| 派工单的前提 | 实测 | 依据 |
|---|---|---|
| 「第二轮就炸」 | **不成立**：`0..1` 只有一轮也炸；崩点在 `each` 之后那次读 | g/h/i 三例 |
| 「`-t 1` 也炸」 | **成立**：`std::prl -t 1` 同样 SIGABRT | g_t1 |
| 「只落在 `each` 降级出来的 LOOP；与 `fallback.reason="writes"` 强相关」 | **不成立**：体**只读**、不写的 `each` 也炸（n）；体**只写**、不读的也炸（m）；体完全不碰 `Ref` 就不炸（v） | m/n/v |
| 「手写 `loop` 不炸」 | **成立**：`loop acc = 0 for i in 0..2000 do acc + state::get(r)` PASS | c |

⇒ 触发条件是「**体碰过这个 `Ref`** + **之后还有一次读** + **`std::prl`**」三件事，缺一不炸。

## 1. 实测表（15 个最小程序，`a6c9c51903` 的二进制，`-NoBuild`）

| # | 程序 | 后端 | 结果 |
|---|---|---|---|
| a | `let xs = each for i in 0..2000 do state::set(r, state::get(r)+1)`，再 `println(get(r))` | prl | **SIGABRT**（先打印出收集数组，随后崩在最后一次 `get`） |
| b | `each for i in 0..2000 do state::get(r)`，**无**后续读 | prl | PASS |
| c | `loop acc = 0 for i in 0..2000 do acc + state::get(r)`（手写 LOOP） | prl | PASS |
| d | `each for i in 0..2000 do { set(r, get(r)+1) }`，**无**后续读 | prl | PASS |
| g | `each for i in 0..1 do set(r, get(r)+1)`（**一轮**）+ 后续读 | prl | **SIGABRT** |
| h | 同 g 的体，**无**后续读 | prl | PASS |
| i | g + `println("A")` / 读 / `println("B")` | prl | 打印 `A` 后 **SIGABRT**（`B` 从未打印）⇒ 崩点＝那次读 |
| j | 同 i | **nvm** | PASS |
| k | 同 i | **fvm** | PASS |
| m | `each for i in 0..2 do state::set(r, i)`（体**只写不读**）+ 后续读 | prl | **SIGABRT**（打印 `A` 后） |
| n | `each for i in 0..2 do state::get(r)`（体**只读不写**）+ 后续读 | prl | **SIGABRT**（打印 `A` 后） |
| o | **没有 each**：`set(r,1)` / `println("A")` / `println(get(r))` | prl | PASS |
| q | 没有 each、没有 set：`println("A")` / `println(get(r))` | prl | PASS |
| v | `each for i in 0..2 do i*2`（体**完全不碰 r**）+ 后续读 | prl | PASS |
| x | `println(get(r))` **在 each 之前**再来一次，体读 r，之后又读 | prl | 打印 `3`、`2`、`A` 后 **SIGABRT** |
| g_t1 | 同 g，`std::prl -t 1` | prl(1 线程) | **SIGABRT**（⇒ 不是线程竞争） |

报错文本逐字（四个失败例完全一致）：

```
Camel Invariant Violation:
    Location   : ../src/stdlib/state/module.cpp(106)
    Function   : RefBox &camel::statemod::(anonymous namespace)::boxOf(ArgsView &, size_t)
    Guarantee  : !handle->disposed()
    Reading    : a Ref box that is still read has been released: the plan's release point is misplaced (exec_plan.cpp, the LOOP slot and applyRefEntriesForLoopExit)
```

## 2. 问题 1：谁在什么时候把那个 `Ref` 的释放点记到了哪

**记录点（建计划时，一次）：`src/stdlib/std/exec/exec_plan.cpp`**

- `:1841-1864` —— 对每个「counted 值」的**每个 use** 记一行 give-back（归还）。行放在哪个位置由 `:1855-1857` 决定：
  ```cpp
  const auto exit = counted ? loopRepeatingOver(plan, idx, landingAt) : std::optional<uint32_t>{};
  const uint32_t at = exit ? *exit : landingAt;        // ← 归还点：环的出口，或 use 自己的落点
  rows[at].push_back(ExecPlan::RefGiveBack{...});      // 行本身
  ```
- `:1635-1649` —— `loopRepeatingOver`：`at` 落在 `[loop.begin, loop.position]` 内、且这个值不是该环自己产出的，就判定「这个 use 每一轮都跑」，把归还**挪到 LOOP 节点自己的位置**（`loop.position`）：
  ```cpp
  for (const ExecLoop &loop : plan.loops) {
      if (at < loop.begin || at > loop.position) continue;
      if (produced >= loop.begin && produced <= loop.position) continue; // 环内产出：每轮自平
      if (!exit || loop.position > *exit) exit = loop.position;
  }
  ```
- 行存进 `plan.refGiveBacks` / `plan.refGiveBackOffsets`（`:1898-1909`），每位置的条数进 `plan.refGiveBackAt`。
- 环的范围来自 `buildLoopTables`（同文件）：`:300` `loop.position = li`（LOOP 节点在 topo 里的下标）；`:528` `loop.begin = condFirst / bodyFirst / li`；`:432` 的遍历**只看 `at < li`** 的节点来定 body/cond 的首尾。也就是说 `begin`/`position` 都是 **topo 下标**，不是源码位置。

**应用点（运行时）：**

- `applyRefEntriesForLoopExit`（`:2165-2179`）：把 `loop.position` 上的行一次执行完。入口在 `:2165`，取该位置的节点与其值在 `:2175-2178`。
- 调用者一：`loopEnd`（`src/stdlib/std/exec/include/camel/execute/loop_frame.h:453-456`）——离环时。
- 调用者二：`applyRefEntriesOfOpenLoops`（`:2181-2210`，在 `:2202` 补调一次），用于一个后端的故障路径进到另一个后端时。`:2194-2208` 用 `roundSlot = -1` 防止重复执行。

**`each` 降级的体与手写 LOOP 的体在这份表里的差别**：这张表**不区分**两者 —— `buildLoopTables` 把 EACH 与 LOOP 同等对待（`:269-274`：`kind != ViewKind::Loop && !each` 才跳过；`:301-421` 给 EACH 填 `join`、`stateCount = 0`、`indexPortSlot`、`condPortCount`，`loop.position`/`loop.begin` 的算法完全相同）。降级只发生在更前一步：`Builder::buildCollectedLoop`（`src/compile/src/gir/builder_control.cpp:5098`，契约在 `builder.h:3615-3633`）把 EACH 草稿erase 掉、按 join 重建成 LOOP 的体区，并把停止降级的那条判据写进 `fallback.reason`（`builder.h:3604-3611` 的 `unplaced`/`unnamed`/`writes`；`builder.h:3627` 说它挂在 LOOP 上）。**到了计划这一层两者没有区别** —— 这也和实测一致：只读的 `each`（按 `builder.h` 的判据不该降级）与只写降级的 LOOP 炸得一模一样。

## 3. 问题 2：为什么第一轮读得到、盒子却被提前放掉 —— 静态论证（**推断，未核**，不是读数）

树里没有打印执行计划的设施（`exec_plan.h` 无 dump，`grep` 无 `planToString`/`CAMEL_DUMP`），**不为它加打印**（加打印属于改代码）。下面是纯静态论证，只引已有的代码行。

**判据本身**：`loopRepeatingOver`（`exec_plan.cpp:1635-1649`）回答「这个 use 是不是每一轮都跑」用的不是图上的边，而是一个**线性区间**：

```cpp
for (const ExecLoop &loop : plan.loops) {
    if (at < loop.begin || at > loop.position) continue;                  // ← 线性下标区间
    if (produced >= loop.begin && produced <= loop.position) continue;    // 值也是环内产的：每轮自平
    if (!exit || loop.position > *exit) exit = loop.position;             // ← 否则把归还抬到环口
}
```

`at` 来自 `landingOf`（`:1775-1791`）：**不是 use 自己的位置**，而是「use 把它打包进去的那个值最后被读的位置」——`:1768-1771` 明写「The loop rule is asked about that position, because that is the one the row runs at」。`begin`/`position` 都是 topo 下标（`buildLoopTables:300`、`:528`，且 `:432` 的遍历只看 `at < li`）。

**这条判据的两个方向都错，而且只有 prl 会把错的那一面变成崩溃**：

- **(a) 真每轮跑的 use，落点却在线性区间外** ⇒ 归还行留在环内 ⇒ 这一轮结束就把引用还掉，下一轮读到已释放的值。这正是 `state/module.cpp:89-93` 与 `exec_plan.cpp:1599-1604` 已经写下的那个缺陷形态（"a give-back placed at a use inside a loop releases the value at the end of the first round, and the second round reads a box the count already said was dead"）。
- **(b) 只跑一次的 use（循环之后那次读），落点却在线性区间内** ⇒ 它的归还行被抬到 `loop.position` ⇒ 离环时由 `applyRefEntriesForLoopExit` 执行。对**按线性顺序跑**的后端（`nvm`/`fvm`/`jit`）这无害：下标在区间内就等于真的在环内跑，离环在它之后。对 **`std::prl`** 则致命 —— 它只按边跑，下标不说明运行先后（同文件 `:640-645` 自陈：「Only the graph's edges order two of its nodes -- a back end may run anything else in any order, and `std::prl` does」）。

**为什么"只读 each"也会中**：只读的 `each` 体里那个 `state::get(r)` 是区间内的 use，`r` 却在环外产出 ⇒ 走 (b) 的第一半（行被抬到 `loop.position`，由 `loopEnd` 在 `loop_frame.h:453-456` 处一次执行）；紧接着程序在 `each` 之后再读 `r`（`println(state::get(r))`，与 each 的值**没有数据依赖**，`landingOf` 还会把它的落点移到参数打包值的最后读取处）—— 两个归还都在离环时落地，盒子在"程序还要读"之前归零。`nvm`/`fvm` 里同一次读跑在离环之前，所以不炸。

**计数对得上（这条把"两条归还都在环口"钉住，不是猜）**：`exec_plan.cpp:1884-1896` 给一个值取 `copies = held + (kept?1:0) + (takesIt?1:0) - 1`，`held` 是归还行数（每 use 一行，`:1852-1854`「One row per use」）。B7 的程序里 `r` 有**两个 use**（each 体里那次读、环后那次读）⇒ `held = 2`、`copies = 1` ⇒ 出生时 count = 2。**如果只有一条归还落在 `loop.position`**（另一条留在环后那次读自己处），离环后 count = 1，环后读仍能读到东西 —— **不会炸**。所以观察到的那次 SIGABRT 本身就要求**两条归还都在 `loop.position`**，即环后那次读的落点也落在 `[begin, position]` 里。这与上面的静态判据一致，也解释了为什么 `nvm`/`fvm` 同程序不炸（它们按线性顺序跑，落在环内的 use 真的在环内跑、离环在它之后）。
**为什么标未核**：我没有 `loop.begin`/`loop.position`/`landingAt` 的实际数字，因此「(b) 里那次读的落点确实落在区间内」是**推理**，不是测量。不改代码就没有直接核它的办法（加打印属于改代码，按边界不做），所以本页把它明确标成推断，不冒充读数。
## 3.5 与 `box_of_a_round` 的释放行并排（给决策者：同一个根，还是不是）

`box_of_a_round`（`test/probe/refleak/box_of_a_round.cml`，plan `test/plans/feat/probe/refleak.plan.toml` 的 `probe.box_of_a_round.released`）与我这条 B7 例，在 `exec_plan.cpp` 里走的是**同一个 `if` 的两条分支**：

| 项目 | `box_of_a_round` | B7：`g_one_round_trailing.cml` |
|---|---|---|
| 那个 `Ref` 在哪产出 | **环内**：`escaped_box(i)` 是 CALL，在 `loop` 体里，每轮一个新 box | **环外**：`state::ref(0)` 在 `each` 之前，一个 box |
| 哪条 `refGiveBacks` 条目（`exec_plan.cpp:1855-1864`，`rows[at].push_back(RefGiveBack{...})`） | 环内那个值的 use 行，`at = landingAt`（`exit` 为空） | 环外那个 `r` 的**环内读** use 行，`at = *exit = loop.position` |
| `loopRepeatingOver`（`:1635-1649`）的结果 | **`nullopt`** —— 被 `:1641` 的 `produced >= loop.begin && produced <= loop.position` 拦下（「the value is one of the round's own: hold and give-back are per round」），行留在环内的 use 处 | **`loop.position`** —— 值在环外，没被 `:1641` 拦下，行被抬到 LOOP 槽（`:1644-1646`） |
| `applyRefEntriesForLoopExit`（`:2165-2179`）是否触发 | **不触发**（没有环口行）；归还由 `applyRefEntriesForNode` 在环内 use 的位置**每轮**执行一次 | **触发一次**，入口 `loopEnd`（`loop_frame.h:453-456`）离环时；故障路径另有 `:2181-2210` 补一次 |
| 症状 | 图里一个节点、运行期每轮一个新 box ⇒ 归还少于产出：`created=4 released=2 live=2`，环后那次 `state::get(last)` 命中 count 已放掉的 box。**四个后端同红**（该 plan 条目自己写着 "nvm/fvm/jit/prl alike"） | `each` 之后那次读 SIGABRT。**只有 prl**；`nvm`/`fvm`/（`-t 1` 的 prl 仍同）实测 PASS/炸见第 1 节 |
| 缺的那一件东西 | 表示层：**一行能命名"上一轮那个值"**（`exec_plan.cpp:1626-1634` 的话：a per-round version of the value in the representation） | 判据层：**"每轮都跑"不能用线性下标区间判**（`:1635-1649` 的 `[begin, position]` 假设了线性顺序就是运行顺序，而 prl 不保证，`:640-645` 自陈） |

## 3.6 结论句（可直接抄进 backlog）

**`box_of_a_round` 与 B7 不是同一个根：两者共用 `loopRepeatingOver` 这一个函数、站在它的同一个 `if` 的两边**（值在环内 ⇒ 归还留在环内、缺"能命名上一轮那个值"的一行；值在环外 ⇒ 归还抬到环口、依赖"线性下标即运行顺序"）；前者是**表示层缺口**（`created=4 released=2 live=2`，`nvm`/`fvm`/`jit`/`prl` 四个后端同红），后者是**判据层缺口**（只有 `std::prl` 红，`-t 1` 同，`nvm`/`fvm` PASS）。

⇒ **修 `box_of_a_round` 的那件东西（每轮一版的值）修不掉 B7，修 B7 的判据也修不掉 `box_of_a_round`。两件必须分开开票、分开验收**：`box_of_a_round` 的验收是 `created=4 released=4 live=0` 且程序打印 `2`；B7 的验收是 `probe-b7/g_one_round_trailing.cml` 在 `std::prl`（含 `-t 1`）下 exit 0 且打印 `1`。
## 4. 问题 3：是否只有「降级出来的 LOOP」、是否与 `fallback.reason="writes"` 强相关

- **不是只有降级出来的 LOOP**：`n` 的体只读 `state::get(r)`（不写 ⇒ 按 `builder.h:3604-3611` 的判据不构成 `writes` 冲突，不该降级），它照样 SIGABRT。
- **不是与 `writes` 强相关**：`m` 只写不读（`writes` 路径）炸，`n` 只读不写（非 `writes`）也炸；相反 `v`（体不碰 `Ref`）不炸。
- **必要条件是「体碰过这个 Ref」**：`b`/`d`/`h`（体碰了、后面不读）都 PASS；`v`（后面读、体不碰）PASS；`m`/`n`/`g`/`x`（体碰了 + 后面读）全炸。
- **后端是必要条件的另一半**：同一程序 `nvm`/`fvm` PASS（j/k），只有 `prl` 炸。
- 未核的一小块：`n` 的图里那个 `each` 究竟是不是 EACH 节点（而不是某种降级 LOOP）我没读到 —— `std::jgir` 的 stdout 只拿到尾部（runner 对 PASS 用例不留 stdout；我用 `expect_output_contains` 逼它进日志，但输出被 "omitted 621 line(s)" 截了头，`-FetchFile` 又被我误用（见第 6 节）。要说死「EACH 节点也炸」需要一次能拿到完整 jgir 的跑法。

## 5. 可直接复现的命令

```powershell
# 最小程序（g：一轮、写、之后读 —— 最短的炸法）
camel probe-b7/g_one_round_trailing.cml std::prl     # SIGABRT
camel probe-b7/g_one_round_trailing.cml std::fvm     # 2000/1 都正常
camel probe-b7/g_one_round_trailing.cml std::prl -t 1  # 同样 SIGABRT
camel probe-b7/n_read_only_trailing.cml std::prl     # 只读体也炸
camel probe-b7/v_each_untouched.cml std::prl         # 体不碰 Ref：不炸
```

`probe-b7/` 下 15 个 `*.cml` + 8 个 `*.plan.toml`（`b7.plan.toml`…`b7h.plan.toml`），每次跑的 run id：`122539`、`122839`、`122901`、`123040`、`123136`、`123216`、`123345`、`123503`（均在 `test/results/log/20261202_12…` 下）。

## 6. 过程说明（一处我的操作失误）

12:35 我为了拿 `std::jgir` 的完整 stdout 用了两次 `-FetchFile`，其中一次触发了 **17 s 的增量重建**（`[STEP] Building Release…`，`BUILD_SECONDS=15.0`）并因「文件不存在于远端」而没取到东西 —— 在「12:30 起构建机忙」的窗口里这是我不该做的，之后已不再用 `-FetchFile`。三次在窗口内跑的 plan-only 读数各约 1 s（`wall: 1.1 s`、`6.6 s`、`1.5 s`），不占构建。

## 7. 给决策者的一句话判断（不改代码）

这是**计划层的释放点判据问题**，不是 `each` 降级的问题：判据把 `topo` 顺序当成运行顺序，而 `std::prl` 只按边跑。修的位置在 `exec_plan.cpp` 的 `loopRepeatingOver`（判据要用「这条边是否真的把 use 排在环之后」而不是 topo 下标）或 `refGiveBacks` 的放置规则（对不依赖环的 use 不该挪到环出口）；`buildCollectedLoop` 的降级不是必要条件。**最小复现 1 轮就够**，可以用 `probe-b7/g_one_round_trailing.cml` 当修完的验收例。
## 8. 时效警告：`origin/integration` 在我读数期间前进了，且它改了 `std::prl` 本身

- 12:09 构建时 `origin/integration = d5f7d1788b`（我的 base）。到我交回时是 **`4b0a477c87`**。
- 新 tip 相对我的树改了 9 个 `src/` 文件，其中 **`src/stdlib/std/prl/taskflow.cpp` 与 `taskflow.h`（`std::prl` 后端本身）**、`src/kernel/core/operator_table.cpp`、`src/kernel/include/camel/core/operator_semantics.h`、`src/stdlib/array.cml`、`src/stdlib/std/builtin/operators/array.cpp`、`src/kernel/core/mm/native_kernel.*`。
- 我引的四个文件 **`exec_plan.cpp`、`builder_control.cpp`、`state/module.cpp`、`loop_frame.h` 在新 tip 上未被改动**，所以上面第 2、3 节的行号对当尖仍然对得上；但 **`std::prl` 的调度实现变了**，本页所有「炸 / 不炸」是 `d5f7d1788b` 上的读数。
- 因此：在当尖上说「现在仍炸」之前，要在 `4b0a477c87` 上重跑一次 `probe-b7/g_one_round_trailing.cml std::prl`（我本轮不建、不切、不构建 —— 构建机 13:50 前不归我）。若当尖已修，`taskflow.cpp` 的那两个改动就是候选；若未修，本页的三问与复现例直接可用。





