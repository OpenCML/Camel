# The task board's own text

Exported 2026-12-07 07:44 +08:00, before the stale rows were closed. The board held 754 rows then:
498 already deleted, 245 in progress and 11 pending. **This file is those 256 live rows**, verbatim,
each as the board carried it: id, status, revision, owner, blockers, write scopes, subject, and the
description in full. The bucket letter in each heading is the triage of that morning -- A a row whose
own text says its work is finished or waiting on a ruling, B a row nothing had touched, C a row whose
files or branch showed someone at work -- and it is an argument, not a reading.

The board is the live record. This is what it said on that morning.
## task-13 [C] in_progress

- revision: 3
- ownerId: 2fe88d5f-416a-4fdd-ba0d-1c6fcb622653
- blockedBy: -
- writeScopes: internal/reports
- branch still present: -
- subject: Merge seat 2: promote integration to develop, bisect new reds

Promotion seat (merge seat 2), repeating about every two hours. On the current `origin/integration` tip: run the whole fast layer with real exit codes and `[SUMMARY]`, then compare the failing `plan_id` + case names one by one against the last promotion's red table; "green = no new red", never "all green". If clean, fast-forward `develop` to that tip (`--ff-only` only) and report both shas. If there is a new red, bisect it to the commit, hand it to the lane that owns the area or open a fix lane, and if it is not fixed within two hours `git revert -m 1` that merge as a new commit naming what was reverted. Record the promotion's own red table for the next comparison (file name and row count).

Host 88 is shared: one plan at a time; `[camel-remote] no slot …` is exit 4 — no reading, never red, never green. Do not merge lanes into integration (seat 1's job), do not clean `lane/*`, do not run the live plugin sync script. A run whose exit code was not captured is not a reading: quote the `[camel-remote] <plan> exit N (…)` verdict line verbatim and never filter it out.

Report: the tip measured, `[SUMMARY]` and the verdict line, the name-by-name comparison (new reds named), whether `develop` moved (both shas), and what is watched next.

--- promotion 19 (2026-11-27, done) ---
Measured 3c95ed9ef8 (tree20, run 20261127_010505_78960_2phq): 9740 declared, 9128 pass / 551 fail / 28 skip / 33 known, one timeout that failed on its own re-run, [SPLIT] build 15.7 s test 768.1 s, RUN_EXIT=1. Verdict line never printed (the tool queued for a pool token in its post-run checks; recorded as "not read").
Red table: `internal/reports/2026-11-27-promotion-19-reds.tsv` (551 rows); record `internal/reports/2026-11-27-promotion-19.record.json` (tip 6d7d0e422c, measured_tip 3c95ed9ef8), one commit above the tip, landed on integration as a merge.
develop went 1a7cf9ff32 -> 6d7d0e422c (fast-forward; 684 commits). Two pre-push refusals on the way: no promotion record (wrote it), and a dated trace in a comment of internal/tools/host-tokens.sh (one-line fix, F = 6d7d0e422c). GitHub reported "Bypassed rule violations ... Cannot update this protected ref" — an admin bypass, recorded as one.
Still red on develop and owed by task-92: parse.frontend/frontend.ast_record (two draft_* case files not in golden/ast_hashes.txt) and modules.graph_facts/draft_effects_refused (its plan reads stdout for a diagnostic that now goes to stderr). Next round: rerun the whole layer once task-92 lands, with check7 = 1/0/2 in the pre-flight.

## task-55 [B] in_progress

- revision: 2
- ownerId: a96769e6-25a8-4c8a-92b1-6056b742fc3f
- blockedBy: -
- writeScopes: -
- branch still present: -
- subject: SSA 收尾后的残留清扫：名字、死代码、注释

**来源**：负责人 11-26 单子第 ⑦ 条：SSA 收尾后的**残留清扫**。你那支 `lane/ssa-residue` 的收尾工作已经在整合里，这一格是“收尾之后还剩什么”。

**要做**
```
① 在 `git fetch` 后的 `origin/integration` 尖端上，先给“残留”下定义并量三个数（各贴命令与结果）：
   · 名字残留：`git grep -n 'ssa\|SSA'` 在 `src/` 里的命中数（分类：真残留 / 只是注释里的历史说法 / 必须留的术语）
   · 死代码残留：只被“SSA 收尾”之前的路径引用的函数/字段（用 grep 证明 0 调用方）
   · 注释残留：提到“SSA 之前/旧做法”的注释（按设计原则，**注释说约束不说来历**）
② 只清**真残留**：删死代码、把历史说法的注释改成约束说法；**不许**为了清零去改术语定义
③ 每一项给“删了什么/改成什么”与证据（grep 前后数）
```
**判据**
```
① 三个数改前/改后并列（分类计数）
② `git diff --numstat` 原文
③ 计划读数：受影响计划 `[SUMMARY]` 原文 + 逐名比新增 0
④ 若某一项判为“必须留”，写清理由（术语定义/对外契约/测试断言引用）
```
**约束**：不动金标/计划期望；一处根因一笔提交；抢槽 `-SlotWaitSeconds 300 -Jobs 1`；分支 `lane/ssa-cleanup`（不要在你已合掉的那支上续）。
**交回**：①②③④ 原文 + 分支 tip。

## task-83 [B] in_progress

- revision: 2
- ownerId: a96769e6-25a8-4c8a-92b1-6056b742fc3f
- blockedBy: -
- writeScopes: src/compile/src/gir, src/compile/include, test/cases/probe, test/plans/probe
- branch still present: -
- subject: edit/view 主路最后一格：按 id 取库模块声明的算子组（GIR↔Module 之间）

**来源**：`lane-editview-a`（`task-57/51/50` 主路）把五处接线全部做到可编、可跑，最后一段量出唯一缺口，交接页 `internal/reports/2026-11-26-block-root-binding.cn.md`（分支 `lane/editview-a` tip `2bc30a833c`）有 ①–⑤ 逐处照抄。**源文件改动已全部还原，树上只有那份页**。

**缺口读数（同一计划 `test/plans/probe/editview.plan.toml`，三次尝试同一个结果）**
```
[SUMMARY] total: 15, pass: 2, fail: 13, killed by a signal: 7
Camel Invariant Violation … Guarantee : group != nullptr
Reading : The module that declares the operator the compiler emits did not register it: graph:open
```
三条路都拿不到算子组：只问内置模块 / 扫 `importedModules()` 全部模块 / `importModule("graph")` 后取 `getNativeEntity` 查 resolvers。

**最有价值的旁证**：把 DREF 从“按 id”换成**按名字** `"graph::open"` ⇒ 不再中止，计划 `pass 2 → pass 5`，只剩 `Unresolved reference: 'graph::open'`；耗时 145 s → 3.3 s ⇒ **调用形状、类型推断、`edit` 的 `attempt` 包装全通**，缺的只是“把一个库模块声明的算子按 id 拿到它的算子组”这一格，位置在 **GIR ↔ Module 之间**，不在块形式里。`context_->importModule("graph")` 只加载模块、不把名字放进程序作用域（这是对的）。

**要做**
```
① 先复现那条 invariant（贴原文）
② 回答两个问题（每个都要位置与代码原文）：
   ⓐ `graph` 在 context 里的**模块名**是否等于 URI 前缀 `graph`
   ⓑ 无体声明（`#op` 或有 body-less 的 `export func`）的**算子组在哪一步被建出来、挂在哪**：
      `builder_modules.cpp` 里“body-less 声明的组是模块自己的实体，在 step 1 导出”那段附近；
      以及 `camel::core::module::detail::EntityAccess` 的 API（`isGenericTemplate`/`genericTemplates` 的兄弟）
      能不能**按 URI/名字**取到那个实体与它的组 —— 现在 `genericGroupOf(const generic_ref_t&)` 只吃**作用域查询结果**，
      DREF 手里只有一个 `OperId`，这就是缺口
③ 给一条**不经名字**的通路：从 `OperId`（或它的 URI）拿到该模块的实体 → 实体上的组（或该算子对应的模板）
   ⇒ 若机制上必须经名字，就说明为什么，并给出“名字只在这一处出现一次”的替代设计
④ 若判断需要改 `OperatorTable`/`Module` 的公开接口 ⇒ **停下报我**（那是元层/架构，先过决策者）
```

**判据**
```
① 复现原文（同一条 invariant）
② 两问的答案（位置 + 代码原文）
③ 一条能拿到组的通路：`probe/editview` 的 `pass 2` 至少升到 **pass 5 以上**，且不再出现 `group != nullptr` 或 `Unresolved reference: 'graph::open'`
④ 计划读数 `[SUMMARY]` 改前/改后 + 逐名比（新增红 0）；`git diff --numstat`
```

**约束**：只补这一格（不重做五处接线，页里有）；**不动金标与计划期望**；不做 `graph_of` 家族；抢槽 `-SlotWaitSeconds 300 -Jobs 1`；一处根因一笔提交。

## task-120 [B] in_progress

- revision: 4
- ownerId: b91f277b-dd5d-46fc-be53-447a63bf2822
- blockedBy: -
- writeScopes: src/stdlib/tensor, src/kernel/utils, test/plans/feat/para, test/tools
- branch still present: -
- subject: tensor-blas: rebase the OpenBLAS runtime-loading car onto the tip and bring its six readings

**（本卡由 11-27 的旧题"531 条红归类"改写；旧题已被后续晋级取代。）目标**：把 `lane/tensor-blas-runtime-gemm @ b8f2b8f565`（3 笔、底 `49d42a1f97`、工作树 `D:\Temp\tblas`）换底到当尖、补齐读数、交回。冻前要落（决策者 `D-1202-514`：**tensor-blas 先于 claims-drivers**）。

**已有三笔**：运行时打开 OpenBLAS（零编译期依赖、找不到回落内置内核）+ 读数 meta 记实现与版本 + GEMM 读数与用例点名内核。

**先报**：`git status`/`git log -1` 原文 + `git diff --stat 49d42a1f97..HEAD`；要换底就 `rebase` 到当尖（只接 integration 上来）。

**判据（逐条拿读数，缺的明说没拿到）**：
1. **零编译期依赖**：Windows 依赖表与 Linux `ldd` 里**没有 openblas**；CMake 不 `find_package`/不链接；找不到时报出的查找位置清单原文（与 ONNX Runtime 加载器同形）。
2. **"当前用哪个 GEMM 与哪个版本"能从运行中的 camel 查**：一行可解析，含实现名、版本串、线程数，写进读数 meta；不一致要拒。
3. **线程只有一个旋钮**：`-t` 同时设 `openblas_set_num_threads`；贴 `-t 1` 与 `-t 20` 下 `openblas_get_num_threads` 实测值。
4. **有、无 OpenBLAS 两种环境张量计划都过**；期望值若因求和顺序变只许末位差并写明。
5. **内置内核并行**：同一块 B 面板按列带共享（不再每 chunk 各自 packB）；同一枚二进制 `-t 16` 相对 `-t 1`，n=1024 wall ≥8 倍、n=2048 ≥10 倍（**工作站、同窗、3 rep 取中位**；达不到按实测报上限与原因）。
6. **并行粒度**：`-t 8/16/20` 各自 tiles 数与线程占用（`-t 20` 的 20 个线程都要有活，不被 `workers=clamp(...)` 卡在 16）。

**读数走** `camel-remote.ps1 … -AsMerge`（宿主只判对错；**计时只在工作站**），读数头写 `reading tree = merge of <枝 sha> onto <尖 sha>`。

**交回**：枝上本地提交 + 上述读数原文 + `[TREE] clean` + 未推。**不改期望值凑数**；构建用令牌池不抢。

## task-124 [C] in_progress

- revision: 2
- ownerId: fdb3d860-bcd9-49ba-ab57-fc793cf66f92
- blockedBy: -
- writeScopes: src/kernel/runtime, src/kernel/include/camel/runtime, src/kernel/core/type
- branch still present: -
- subject: `std::defunctionalize` 不替换流类型：任何“流 + opt”的程序都红（12 条 + 影响面 14 处 stdlib）

**来源**：`task-123` 的定位（原以为只是 `prelude.cml` 的声明/体不一致，实测是**编译器里流类型的替换缺口**）：
```
失败首行：error[RuntimeDiag::ExitTypeMismatch]: The value the graph 'prelude::range_from' hands on has type
         'FnValue___g_62___0', and the graph declares 'int..'; the value is node 3.
最小复现：只用 `stream::unfold` 一样红（`stream.cml:32`）⇒ 不是 `range_from` 特有
分层：`std::nvm` 单跑 **绿**；`std::defunctionalize` 单跑 **红**；`std::opt` 红（因为 opt 会插 defun）
⇒ 触发点是 `std::defunctionalize` 把闭包换成 `FnValue_*` enum，而**流类型没跟着它的步进函数一起被替换**
   · `defunctionalize.cpp:1414` 造 enum；全文 `git grep -c Stream` = **0**
   · `StreamType::assignableFrom`（`type/composite/stream.cpp:113-132`）只接受 `Stream`/`Function`，不接受 `Enum`
   · 旁证：`stream.cpp:126-131` 注释写着 "a stream is its step function"
影响面：stdlib 里“声明为流类型、体交回闭包”的函数 **14 处**（`stream.cml` 的 unfold/empty/from_array/iterate/advance/
        map/filter/take/scan/chunks/zip + `prelude.cml` 的 range_upto/range_from/`operator for`）⇒ 任何用流又跑 opt 的程序
```

**要做（先读原则，再动类型替换）**
```
① **先读** `docs/design-principles.cn.md` 里与流/闭包/去函数化有关的节（把它点到的节号写进交回），
   确认“流就是它的步进函数”这条是**已定的设计**还是**只是注释**：
   · 已定 ⇒ 这是实现缺陷，按 (a) 修
   · 未定 ⇒ **停下报我**，我不许在没裁定的地方改语义
② 修法（我倾向 a，但要你按读到的原则确认）：
   a) `GraphTypeSubstitution`（`src/kernel/include/camel/runtime/retype.h:91`）把 `StreamType` 当作它的步进函数一起替换
   b) `assignableFrom` 在接受 `Enum` 前先按“替换后与本流步进签名一致”判 —— 这条把判据挪进类型检查器，容易留缝
   c) 检查器不判 —— **不做**（留一处无判据的缝）
③ 只动 (a) 需要动的那几处；**不许**顺手改 `stream.cpp` 的 `assignableFrom` 语义（那是 ②b）
```

**判据**
```
① 最小复现（`std::opt` + 流）改前红、改后绿，命令与退出码原文；同时 `std::defunctionalize` 单跑也绿
② **反向对照**：`std::nvm` 单跑仍绿（不许为了让它绿改坏直跑路径）
③ `test/plans/feat/opt/generic.plan.toml`：`prelude::range_from` 那 12 条消失（你量到 12，我用“12”不用我之前的 14 —— 以你这棵树上的实测为准）
④ `test/plans/feat/linear` 与 `test/plans/feat/trans` 里含流的计划不新增红（贴 `[SUMMARY]`）
⑤ 逐名比 `D:\Temp\promo21-reds-531.tsv`：消失的名字逐一列出、**新增 0**
⑥ `git diff --numstat`
```

**约束**：分支就地 `lane/backend-speed`（不新开分支）；一次一条 run；`mm.gc_poison_sweep` 不跑；收壳按记录 PID、本地与宿主两处都收。

## task-144 [A] in_progress

- revision: 4
- ownerId: 65fffd01-67f0-4ffd-ba10-5f3e7d13b0a8
- blockedBy: -
- writeScopes: src/kernel/runtime
- branch still present: -
- subject: 修值特化的记账断口：取证完成，等作者裁定（变体已撤，不置 completed）

**状态：取证完成，等裁定。不置 completed，不再跑 run。变体已撤。**

## 已撤
```
D:\Projects\Camel-wt\block-hash: 45c1a3d06d → b07643f1c7（git reset --hard）
after: HEAD=b07643f1c7, porcelain 0 行, 工具在树内；本车道的 ssh 残留 0
```
读数留在问题页，提交不留。

## 取证（一次 run，变体 commit `45c1a3d06d` = `b07643f1c7` + 守卫；已撤）
```
[SUMMARY] total: 121, pass: 111, fail: 10        （基线 112 / 9）
RUN_EXIT=1   TREE_STATE=clean   [SPLIT] build 743.2 s, test 13.1 s
变体 diff: src/kernel/include/camel/runtime/graph.h +11；src/kernel/runtime/draft_inline.cpp +13
```
- **① 未达**：存活 13 张、全平铺（`$spec$spec` 归零）= `walk$spec0,1,2,7,9,10,11,13,15,16,18,19,26`；期望 12 张 `0,1,2,7,9,13,15,23,25,27,29,39`。
- **② 未验**：第一条断言（名字集合）先抛，`specializations === 副本数` 没跑到；反控 `simplify_growth_budget.table_is_not_an_owner` 仍 PASS。
- **③ 破 1 条**：`shape_unroll.simplify.rgir` 新红 —— `no unrolled instance of the recursion in the dump: main,forward,run,run$spec0`；该用例靠"副本的调用再被特化"取得 unrolled instance。其余 9 条不变。
- **④ 守住**：只动 `graph.h`（flag bit5 + `isValueSpecialization()`）与 `draft_inline.cpp`（置位 + 早退）；不碰键/表/语义；bit5 确认空；早退在 `!calleeGraph` 之后。

## 判词
判据不是"是不是副本"，而是"这一圈算不算同一个实例"（设计层，转问题页）。默认做法（负责人写定）：按**绑定的值**分——值不同 ⇒ 不同实例、允许再特化（`shape_unroll` 要的）；值相同 ⇒ 同键复用、不再产生副本（本簇要的）；依据 §5.11:504。

**另记（不追）**：期望编号 `23/25/27/29/39` 在任何现存行为里都出不来（基线最高 58 无 39；变体最高 26 无 39）⇒ 那 12 个名字对应**回合/折叠顺序**不同的另一版行为，关掉嵌套复现不了 ⇒ 按"记录口径待核"。

## 前置取证（task-143）
断口：`draft_inline.cpp:1240` base 是副本 → 键用 base 的 revision（`draft_session.cpp:1308-1315`）→ base 副本再被改写 ⇒ `eraseIf`（`:2108-2115`）丢项、图还在。绿→红窗口 = 2026-11-18..11-24（`2026-11-24-promotion-2/3/4-reds.tsv` 起都有它，11-18 那份 28 红里没有）；钉住点 `0960856fe6` 早于 `camel-remote.ps1` 首次提交 `d96cbfc68d`，没有合规跑法。

## 等作者裁后怎么续
裁"按绑定的值分" ⇒ 唤起本车道，沿用 `D:\Projects\Camel-wt\block-hash`（现 clean @ b07643f1c7），在同键复用那一侧落实现（键含绑定的值 + 记账不丢项）；若裁"一律不许再特化" ⇒ `shape_unroll` 的期望另找依据；裁"允许" ⇒ 本簇改用例。

## task-147 [B] in_progress

- revision: 2
- ownerId: f0a1ecde-d416-4b89-a7fe-ea6dbb579619
- blockedBy: -
- writeScopes: test/cases
- branch still present: -
- subject: 用例过时两族：泛型实参 12 条 + 空数组元素类型 5 条（只改测试面，17 条红）

**来源**：`task-145` 归族表里判为**用例过时**的两族 —— 编译器拒得对，是用例写法没跟声明/设计走。**只改测试面，不改 `src/` 语义。**

```
族 ③ `GenericArgumentsMismatch` 0x03000053 —— 12 tests / 4 cases
   root cause：显式泛型实参个数/种类与声明的形参表不一致
族 ⑥ `EmptyArrayWithoutType` 0x030000B2 —— 5 tests / 2 cases
   root cause：空数组字面量无法定型；设计 5.1:374 要求写成 `[] as T[]`
合计 **17 条红 / 6 个用例文件**（同一文件可有多个测试/后端）
数据：`D:\Temp\t122\fail\<plan>\<test>\{meta.json,output.txt}`（tip `065bfb1690`）
```

**要做**
```
① 按 `meta.json.diagnostics[0].path` 去重，列出那 6 个用例文件与每个文件下的测试名
② **逐个用例**读出它被拒的那一行与诊断原文，给出改法：
   · ③ 泛型实参：按声明补齐/改对（引用 `src/stdlib/*.cml` 里那条声明的行号）
   · ⑥ 空数组：改成 `[] as T[]`（设计 5.1:374），T 取该位置期望的类型
③ **只改这 6 个用例文件**；若某个用例改完仍被拒 ⇒ **停下报我**（那说明不是用例过时，是另一条族的成员）
④ 一次 run：跑这 6 个用例所在计划，贴 `[SUMMARY]`/`RUN_EXIT`，并逐名报这 17 条是否消失
```

**判据**
```
① 17 条红的消失/仍在，逐名列（`<plan>/<test>` 全名）
② `git diff --numstat`：只含那 6 个用例文件（不许碰 plan、不许碰 src、不许碰 golden）
③ 无新增红（逐名比 `D:\Temp\promo21-reds-531.tsv`）
④ 若某条改完**红变成了别的诊断** ⇒ 记下来、标"不是用例过时"，不硬改
```

**约束**：一次一条 run；`exit 4` 先查锁是不是自己的旧 run 再换树；**不许为了绿改用例测的东西**（只改被拒的那一行写法，语义不变）。

## task-159 [C] in_progress

- revision: 2
- ownerId: a96769e6-25a8-4c8a-92b1-6056b742fc3f
- blockedBy: -
- writeScopes: src/kernel/runtime, test/plans/feat/opt
- branch still present: -
- subject: 值特化副本按甲落地：守卫转到根上 + 重录 generic.plan 那 12 个编号

**来源**：`D-1127-3` —— 值特化副本那页（`2026-11-27-does-a-call-on-a-copy-count-as-the-same-instance.cn.md`）按**甲**裁：守卫**不早退**，而是**转到根上**。`shape_unroll` 因此照绿。

```
甲的落地方式（作者原话）：
  副本的绑定与新值**合并**，按 **（根，合并后的绑定）** 查表：
    · 命中 ⇒ **复用**（不再造副本）
    · 未命中 ⇒ 在**根上**造**平铺副本**（不是副本的副本）
⇒ 由此：`shape_unroll` 需要“副本的调用再被特化”这件事仍然发生（它在根上造，不嵌套）⇒ 照绿；
   本簇（`copy_is_reused_in_a_later_round`）要的“不再产生嵌套副本”也成立
```

**要做**
```
① 按甲改 `draft_inline.cpp` 的守卫：不 return false 早退，改成"合并绑定 → 按（根，合并后的绑定）查表 → 命中复用 / 未命中在根上造平铺副本"
② 表：键必须含**合并后的绑定**（§5.11:504 的“同键复用”）
③ `generic.plan.toml` 那 12 个编号判为**过期记录**，按新行为重录 —— **重录前先核三条不变量**：
   ① 名字只有**一层**后缀（无 `$spec$spec`）
   ② `specializations === 副本数`（表项数等于副本数）
   ③ 同一 **（根，绑定）** 只出现一次
④ 反控：`shape_unroll.simplify.rgir` 绿、`simplify_growth_budget.table_is_not_an_owner` 仍 PASS
```

**判据**
```
① `[SUMMARY]`/`RUN_EXIT`（`test/plans/feat/opt/generic.plan.toml` 全跑）
② 三条不变量的读数（逐条给数字）
③ 新增 0（与 `D:\Temp\promo28-reds.tsv` 逐名比）
④ 反控两条各一句 PASS
```

**约束**：不改键以外的语义；不为让某条绿去动别的断言；重录只改期望里那 12 个名字，**不改用例正文**；一次一条 run。

## task-179 [B] in_progress

- revision: 2
- ownerId: a96769e6-25a8-4c8a-92b1-6056b742fc3f
- blockedBy: -
- writeScopes: src/stdlib/std/cxx/opt/autodiff, src/stdlib/std/cxx/opt/nn, src/stdlib/std/cxx/opt/profiler.cpp, src/stdlib/std/cxx/opt/tiles
- branch still present: -
- subject: task-179：四处同形的进程级算子组 static（先只读判风险，再决定改不改）

`task-176`（乙的修法，`lane/resolver-owner @ 90a5d6f8fd`）交回时顺带报出一个**同形残留**：built-in 之外还有四处 `static const std::vector<oper_group_ptr_t>` 之类的进程级组对象。

已知位置（该车道只读给出的行号，接手时复核）：
```
src/stdlib/std/cxx/opt/autodiff/operators.cpp:206
src/stdlib/std/cxx/opt/nn/optim.cpp:582
src/stdlib/std/cxx/opt/profiler.cpp:50
src/stdlib/std/cxx/opt/tiles/src/module.cpp:674
```
**第一步（只读，先做并先报一句）**：逐处确认三件事 ——
① 是不是 `static`（进程级）还是每次新建；
② 有没有**跨轮/跨 Context 的读取者**（谁在读它、读的时候是否可能已经换了 Context）；
③ 它的组里是否含**某个 Context 造出来的名义类型**（若只含结构签名，风险低但仍是进程级持有）。

**第二步（按读数决定）**：
```
· 若某处含 Context 名义类型 ⇒ 与 task-176 同一形状、同一修法（归该 Context、随它析构），做；判据照抄 task-176 的四条 + 两轮 `natives`/`setResolver`
· 若四处都只有结构签名 ⇒ **先报“风险低、建议不动”**，由协调者报决策者定；不要为“统一形状”去改
```

**边界**：一次一条 run；不改断言、不改设计页；`Entry::resolver` 那一半（`OperatorTable`）**不在本卡**（它是 `D-1127-29` 后一半，另起一格）。

## task-185 [C] in_progress

- revision: 3
- ownerId: f0a1ecde-d416-4b89-a7fe-ea6dbb579619
- blockedBy: -
- writeScopes: docs/cli.md, src/tools/camel-cli
- branch still present: -
- subject: task-185：命令行“一种拼写”收尾 —— docs/cli.md 与 MemoryExhausted 诊断语改成键值式

`D-1127-39 ②`：命令行“一种拼写”那一步（`8bec4b99c2`）**没收尾**——代码改了，**说明文档与诊断文案还写着已删的拼写**。依据是 `docs/design/cli/README.cn.md:56`：
```
--gc kind=generational,nursery_mb=4,…,heap_limit_mb=…        （一个选项一组 key=value）
```
**要改的地方**
```
① `docs/cli.md:57` 与 `:607` 附近：`--gc` / `--spaces` 那几处，把 `--gc-heap-limit-mb <megabytes>` 这类**已删选项名**
   改成设计稿的键值式（`--gc heap_limit_mb=<megabytes>` 之类，**对照 docs/design/cli/README.cn.md:56 逐字写**）
② `MemoryExhausted` 诊断语（`raise it with --gc-heap-limit-mb=<megabytes> (it is 16 now)`）改成同样的新拼写
   —— 这是**产品侧文案**，改在 `src/**` 里出这句话的地方
③ 顺手检查 `docs/design/cli/README.cn.md` 与 `docs/cli.md` 之间还有没有别的“一种拼写”没对齐的选项（`--spaces` 一族优先）
```
**判据**
```
① **`git grep -F -- '--gc-heap-limit-mb' -- docs src` 结果为 0**（这是决策者点名的验收条；`--spaces-block-mb` 等同理）
② `docs/cli.md` 与 `docs/design/cli/README.cn.md` 里 `--gc`/`--spaces` 的写法**逐字一致**（贴两处原文对照）
③ `MemoryExhausted` 触发用例（`collection_oom.cml` 一类）重跑：诊断语里出现的是**新拼写**，贴原文
④ 新增红 0（改动只涉及文案与文档，跑 `-Plan` 覆盖 `docs` 与那条用例即可）
```
**边界**：只改文档文字与该诊断语；**不改 `--gc`/`--spaces` 的解析**（产品已按设计稿实现，是对的）；不改用例期望。
**分支**：`lane/cmd-word` 那条线做完子命令修复后再开 `lane/cli-docs`（或合并在同一轮，按你的判断，但**两件事分两笔提交**）。

## task-188 [C] in_progress

- revision: 2
- ownerId: f0a1ecde-d416-4b89-a7fe-ea6dbb579619
- blockedBy: -
- writeScopes: src/tools/camel-cli, test/plans/feat/tools
- branch still present: -
- subject: task-188：`--gc`/`--spaces`/`--gc-stress`/`--gc-check` 空格写法给一句人话（“逗号后不要留空格”+ 紧凑写法）

`D-1127-43 ①`：逗号后带空格**不接受也不用 trim**（一个选项一种写法；不加引号时 shell 本来就在空格处断词），但**报错要说人话**。

```
今天：`Invalid --gc key: ' large_threshold_kb'` —— 只说“key 非法”，不说“逗号后别留空格”
要改：遇到**前导或尾随空格**时，诊断直接说「逗号后不要留空格」并给出紧凑写法（把正确的那个词原样打出来）
```

**要做**
```
① 找到 `--gc` / `--spaces` / `--gc-stress` / `--gc-check` 的解析处（`src/tools/camel-cli/config.cpp` 的 `take(...)` + `splitSpec`），
   确认这四个**共用同一套解析**；若今天不是共用，先改成共用（同一句话只写一处）
② 遇到 `a=1, b=2` 或 `a=1,b=2 ` 这类**前导/尾随空格**时：
   诊断原文写成「逗号后不要留空格」+ 紧凑写法（例：`--gc kind=generational,large_threshold_kb=64`）
③ 诊断码沿用现有家族（不新造诊断种类）；**不改解析行为**（仍旧拒绝），只改“怎么说”
```
**判据**
```
① 四条命令 `--gc` / `--spaces` / `--gc-stress` / `--gc-check` 各跑一条“逗号后带空格”的命令，**四条诊断原文都带那句“逗号后不要留空格”并给出紧凑写法**
② 紧凑写法（逗号后无空格）照旧被接受（四条各一条正例）
③ 该诊断的用例：一条负例（空格形态 → 新原文）+ 一条正例（紧凑形态 → 接受）；`test/plans/feat/tools/cli_removed_options.plan.toml` 一类计划里挂上
④ 新增红 0；`git diff --numstat`
```
**边界**：只改诊断措辞与共用解析的事实；**不改** `splitSpec` 的拒绝行为、不改用例期望之外的东西、不动计划侧（`task-186` 管计划文本）。

## task-190 [B] in_progress

- revision: 2
- ownerId: f0a1ecde-d416-4b89-a7fe-ea6dbb579619
- blockedBy: -
- writeScopes: tools/scale
- branch still present: -
- subject: task-191：`tools/scale/scale.py` 造的 `--spaces` 串逗号后带空格（5 条 capacity.* 红的真因）

`task-182/186` 的验证跑把 5 条 `capacity.*` 红的真因暴露出来：**带空格的 `--spaces` 串不是计划里拼的，是 `tools/scale/scale.py` 里造的**。

```
capacity.meta_limit_diagnostic / capacity.graph_limit_diagnostic / capacity.perm_limit_diagnostic
capacity.perm_query_types / capacity.fold_clone_limit
计划条目：`tool = "python"`、`case = "../../../tools/scale/scale.py"`、
          args = ["${case}","limit","meta","1","string","2000"]
⇒ scale.py 里拼出 `--spaces meta_mb=1, graph_mb=1`（逗号后带空格）⇒ CLI 拒：`Invalid --spaces key: ' meta_mb'`
⇒ 计划里所有 `--spaces` 已写成紧凑形态（`git grep` 余 0），红仍在这 5 条 ⇒ 要改的是 `tools/scale/scale.py`
```

**要做**
```
① 在 `tools/scale/scale.py` 里找到造 `--spaces` / `--gc` 的字符串拼接，改成**紧凑形态**（逗号后无空格）：
   `--spaces meta_mb=1,graph_mb=1`、`--gc kind=generational,heap_limit_mb=...`
② 判据：上述 5 条红转绿（贴改前/改后逐名）；`python tools/scale/scale.py limit meta 1 string 2000` 手工跑一次，贴它打印的命令行与 CLI 原文
③ 新增红 0；`git diff --numstat` 只含 `tools/scale/**`
④ 交回：sha + numstat + 5 条逐条绿 + 手工跑的原文
```
**边界**：只改 `tools/scale/**`（脚本）；不改 `splitSpec`/`config.cpp`（决策者已定“不 trim”）；不改计划期望值；报错话术那格归 `task-188`。

## task-192 [B] in_progress

- revision: 2
- ownerId: b91f277b-dd5d-46fc-be53-447a63bf2822
- blockedBy: -
- writeScopes: src/compile/src/gir, src/kernel/ops
- branch still present: -
- subject: task-193：丢弃返回值的判据放到调用点 —— 读选中候选的 `with` 形参类型（void ⇒ 报 UnusedPureResult，无约束 F ⇒ 不报）

`D-1127-47` 裁决：`new_values.dropped_foreach_lambda` **该报**，但判据**不挂模板实化后的签名**。

```
规则（一条、一处判定，算子走不走重载都一样）：
  在**调用点**读「重载决议选中的那个候选声明」的 `with` 形参类型 —— 函数候选与算子候选**一样都有声明**
  （本例：`with <f: (item: int) => void>`）；
  实参是一个「函数体以**非 void 纯值**结尾的函数」而该 `with` 形参声明**交回 void** ⇒ 在**实参处**报 `UnusedPureResult`；
  形参是没约束的泛型 `F`（类型没说交回 void）⇒ **不报**
```

**背景**：`task-25` 车道的探针已证明 `(0 .. 3)->foreach<lambda>` 走的是**算子重载**（`operatorOverload` 2 次 / `drefNode` 1 次），
`genericDrefs_` 一次没进、`yield`/`has-graph` 打点一次没响；`boundWithArgs_` **确实取走了那 1 个 with 实参** ⇒
不是“实参丢了”，而是当时那条判据只在**函数图落点**上判、这条走算子候选时没有同样一处判定。

**要做**
```
① 找到“重载决议选中的候选声明”手里能拿到的 `with` 形参类型（函数候选与算子候选两条路都要能取到；取不到就算这条没做到）
② 在**实参处**判：实参是“函数体以非 void 纯值结尾的函数”（与已有 `rejectValueDroppedByParameter` 的判法一致，见 `builder_call.cpp` 现成实现）
   而对应 `with` 形参声明为 `void` ⇒ 报 `UnusedPureResult`，位置钉在**实参**（本例 `:12:33` 那类）
③ `with <f: F>`（无约束泛型）⇒ 不报（反控）
④ 正控/反控各一条：lambda 体以 `println(...)`（void）结尾 ⇒ 不报；以表达式值结尾 ⇒ 报
```
**判据**
```
① `new_values.dropped_foreach_lambda` 期望原文全部出现：`exit 1` + `UnusedPureResult`@`10:9` + `:12:33` 字样
② 反控：无约束 `F` 形参的写法不报；void 结尾的 lambda 不报
③ 算子候选与函数候选两条路都判（各一条用例）
④ **新增红 0**（对当时尖端跑该组计划逐名比）；`git diff --numstat`
```

**边界**：不改 `discardsCallbackResult` 的历史决定（已删，不复活）；不改期望，除非期望与裁决不一致时先报协调者；一次一条 run。

## task-195 [B] in_progress

- revision: 5
- ownerId: 65fffd01-67f0-4ffd-ba10-5f3e7d13b0a8
- blockedBy: -
- writeScopes: src/kernel/facts, src/kernel/runtime, src/kernel/include/camel/runtime
- branch still present: -
- subject: task-196（3b 事实车道·1）：两套事实存储合成一套（`facts::Store` 与 `runtime::fact::FactStore`）

`D-1127-48` 3b「算子与事实车道」的第一格：**把两套事实存储合成一套**。

```
今天：
  · `camel::facts::Store` —— `src/kernel/facts/include/camel/facts/facts.h:403` 一族（`src/kernel/facts/facts.cpp`、`control_regions.cpp`）
  · `runtime::fact::FactStore` —— `src/kernel/include/camel/runtime/facts.h:275`（另有 `runtime/core_facts.*`、`runtime/fact_persist.*`、`runtime/fact_slots.h`）
```

**要做**：① 判哪一套更完整 ② 合成一套（跨进程持久做成**一个存储的两个面**）③ 删被合掉那套 ④ 接口只许加不许改

**判据**
```
① 合并后 `camel::facts::Store` / `FactStore` 只剩一处定义 + 一处实现
② 原读者逐个改完（贴 `文件:行` 改前/改后）③ 命中缓存 / 版本变失效 各一条追踪读数
④ code-size 净减读数 ⑤ 新增红 0
```
**边界**：不动 `camel/facts` 的对外名字（3c 之后再说）；不动 `fact_slots`/`fact_persist` 的对外契约；一次一条 run。

---

**盘点读数（基 `ef2cd2eb63`，`lane-parked-rebase`）**

可复算口径（`cd` 到工作树原样可跑）：
```powershell
foreach ($p in 'camel::facts::Store','runtime::fact::FactStore','FactStore','ControlRegions','GCUseIndex','GraphAccess','KindId') {
  $f=(git grep -l -- $p | Measure-Object).Count
  $n=(git grep -c -- $p | % { [int](($_ -split ':')[-1]) } | Measure-Object -Sum).Sum
  "$p`tfiles=$f`thits=$n" }
```
读数：`camel::facts::Store` **8/17**；`runtime::fact::FactStore` **13/25**；`FactStore`（宽松）28/106；`ControlRegions` **32/61**；`GCUseIndex` **8/18**；`GraphAccess` **11/41**；`KindId` **24/164**。**以全名两数为准，宽松匹配作上下文。**（下一任切分支时请重取尖端并夹这两组数。）

四维对照：留 `facts::Store`（已通过 `GraphAccess::setSlot/setNodeSlot` 写 runtime 的 `GCGraph::factSlot`，但无跨进程持久）；`FactStore` 读者面大、有 `fact_persist`/`fact_slots`。

**收口顺序（`1'→4'`，每步一笔、每笔报三处数 + `--numstat`）**
```
1' 给 `facts::Store` 补 runtime 侧能力  2' 锚点桥 `gc_node_ref_t ↔ facts::NodeId` + `GraphAccess::byId`
3' `FactStore` 读者逐个改成 `facts::Store`（13 文件全名那批），类最后删  4' `code-size` 读数
```

**1' 已被缩小到只剩一件事（`lane-parked-rebase` 复核，基 `e55c87e220`）**
```
· `Status::Revalidated` **已有**：`facts.h:366-369` 同一个四态枚举（注释 `// stored, a revision changed, what the computation reported did not: still valid`），
  `Counts`（:376-377）有 `revalidated` 计数，`probe`（:429）是出口 ⇒ “把 Revalidated 搬进 stamp 判定”是**零工作量**
· Cone 依赖**不用搬**：runtime 的 `Dependency::Cone`（重算依赖锥哈希）已被 `facts::Store` 的 `Dependence::Reported`（`facts.h:238`，`ReadLog` 逐项报
  节点版本/区域成员/名字绑定/算子记录）严格覆盖；`Dependency::Anchors` 对应 `Dependence::Anchors`
⇒ 1' 只剩 **encode/decode 面 + 谁注册它**：
  a) `facts.h`：`KindInfo` 加 `encode`/`decode` 两个 `std::function`（`std::function<std::string(const void*)>` / `std::function<std::shared_ptr<const void>(std::string_view)>`），
     `Kind<T>` 加对应 optional 钩子（`encode(const T&)` / `decode(std::string_view) -> optional<T>`），`registerKind<T>` 里包一层类型擦除转发；
     照 `runtime/facts.h:190-196` 的既有约定：**只有 `GraphContent` 与 `Derived` 给编解码，`Target`/`Content` 不给**
  b) 唯一消费者 = `fact_persist`（它今天读 `runtime::fact::KindInfo::encode/decode`）：这一笔只让它的**编解码面**改读 `facts` 注册表，**读者面不动**（那是 3'）⇒ 有真实消费者、不是死代码
  c) 判据：`facts::Store` 上一条 `encode→decode→verify` 往返（Derived kind）+ `fact_persist` 路径读数对基线逐名比不变
```
**2' 的现成事实**：`GCGraph : public camel::graph::Graph`（`runtime/graph.h:631`）；`GraphAccess`（`facts.h:161`）有 `view/version/callee/setSlot(+setNodeSlot)`，缺的那个就是 `byId`（owner 回答 `GraphId → const graph::Graph*`），只加这一个面。

**进度**：盘点 + 1' 形状已压缩到 a/b/c；代码未动、无提交、未开跑。**下一任从 `a)` 起手**，新开 `lane/facts-one-store`。

## task-234 [B] in_progress

- revision: 2
- ownerId: f0a1ecde-d416-4b89-a7fe-ea6dbb579619
- blockedBy: -
- writeScopes: docs
- branch still present: -
- subject: 文档清理：`func f(…): R` 旧返回类型改 `=> R`（unit → void）+ 删箭头 lambda 旧写法与“本页其余示例是旧写法”

**来源**：`D-1127-96` ① ②（文档清理，杂项格）。设计原则里那 8 处决策者已改（fsh-dev `eba9e377a`），这卡只做 `docs/` 下的。

## ① 旧返回类型写法一律改 `=> R`
```
git grep -cE 'func [A-Za-z_]+(::<[^>]*>)?\([^)]*\): [A-Za-z(]' -- docs   （据报 105 处，你自己重量一次）
  ⇒ 全部改成 `func f(…) => R`；**unit 写 `void`**（不是 `()`、不是省略）
  涉及 technical / tutorial / language 各处；行文其它部分不动
```
## ② 语言参考里旧的箭头 lambda
```
08 第 65 行概要文法、消歧表、06 第 22 与 103 行的 `(x: int): int => …`
 ⇒ 与 6.9 节「lambda 只有 `func (参数) { 体 }` 一种」矛盾 ⇒ **按 6.9 改**（改成 lambda 的正确写法或删掉那条示例）
07 第 112 行「本页其余示例是旧写法」这句：**改完后删掉**（它存在的原因就是那些旧写法）
```

## 判据
```
`git grep -cE 'func [A-Za-z_]+(::<[^>]*>)?\([^)]*\): [A-Za-z(]' -- docs` = **0**
`git grep -n ': int =>\|: string =>' -- docs` = **0**（箭头 lambda 残留）
`git grep -n '本页其余示例是旧写法' -- docs` = **0**
文档自洽检查（`check-grammar --check` / 文档引用检查）按 skill 的方式跑并与改前同绿
--numstat + 涉及的章节清单（哪几篇、各改几处）
```

## 边界
只改 `docs/`。**不动** `test/`、`src/`、`internal/` 的语义；**不动**设计原则里决策者已改的 8 处。改完提交在 `docs/rules-*` 分支、推 integration（按铁律 7：只推文档提交到 integration，不推 develop）。

## task-244 [B] in_progress

- revision: 2
- ownerId: 65fffd01-67f0-4ffd-ba10-5f3e7d13b0a8
- blockedBy: -
- writeScopes: -
- branch still present: -
- subject: 退树与删枝方案：19 棵挡住删除的 worktree 逐棵判“可退/待确认/保留”，5 条未过守卫的枝给裁定建议（只读，不执行）

**来源**：`task-239`/分支清理的余账 —— 19 条已合分支删不掉，因为分支被 worktree 检出；另有 3 条 `pass-registry` 家族枝、2 条 TEMP 探针枝、`pass-classify-tests` 待判。本卡只出**退树与删枝的方案表**，不执行。

## 要做
```
① 对那 19 棵挡住删除的树逐棵判：树路径 | 检出分支 | `status --porcelain` 行数 | 最近提交时间 | 该分支是否 ancestor(origin/integration) | 对应的板任务是否 completed/无人认领
   ⇒ 给结论三选一：`可退`（分支已合、树干净、板上无活）/ `待车道确认`（树脏或有活）/ `保留`（如 `docs`、`coord`、合并位的树）
② 对 5 条未过守卫的枝给裁定建议（不执行）：`loop-tape-values-wip`、`task-216-probe`（TEMP 探针，非 ancestor）、`pass-classify-tests`（非 ancestor 但 `cherry -1`）、`pass-classify`（hold）、`pass-registry`/`-salvaged`/`-from-e0`（内容被 `c1-measure` 覆盖但未合）
   ⇒ 每条给：建议动作（保留/删/归档到 `archive/<名>` 标签）与**判据**（哪条提交、哪次 range-diff）
③ 给出一份**可执行的退树顺序**（先退谁后退谁、每步用什么命令），但**不执行**；标注哪些需要当事车道先交回
```

## 判据与交回
```
· 表①②③ 都带命令与原文读数；数量对得上：19 + 5 = 24 条逐条在表里
· 一句总结：现在能安全退几棵、退完能删几条枝
· `--numstat` 为空（只读）
```

## 边界
**只读**：`git worktree list`/`status`/`log`/`for-each-ref`/`merge-base`/`cherry`；**不执行** `worktree remove`、不 `branch -D`、不 `checkout`、不碰 `docs`、`coord`、合并位那几棵树、不碰锁。

## task-246 [B] in_progress

- revision: 2
- ownerId: f0a1ecde-d416-4b89-a7fe-ea6dbb579619
- blockedBy: -
- writeScopes: test/plans/probe, test/cases/probe, internal/tools, test/tools/selftest
- branch still present: -
- subject: 把 5 处探针产物收进仓库一笔（editview-b / gc-pacing / hdrweight-tools / _pjprobe 的 cml+plan / timeout-retry 的 _compare），收完那些脏树才能退

**来源**：`task-245` 判定表里“应提交 / 应留证据”的 5 处探针产物 —— 它们别处没有、有内容价值，但留在脏工作树里既不能进仓库也挡着退树。本卡把它们**收进仓库的一笔提交**，然后那几棵树才能退。

## 要收的东西（从各脏树里取，逐条）
```
① `editview-b` 树：`test/plans/probe/editview_b.plan.toml` + `test/probe/editview_b/` 三个 case
   （`design_view_min.cml` 517B、`draft_handle_leaves.cml` 1052B、`escapes_accepted.cml` 2344B）
   ⇒ 目标：`test/plans/probe/editview_b.plan.toml` + `test/cases/probe/editview_b/`（按现有 probe 目录形状）
② `gc-pacing` 树：`test/cases/probe/gc_pacing_probe2.cml` 与 `test/plans/probe/gc_pacing_probe2.plan.toml`
   ⇒ 目标：同名原样收进 `test/cases/probe/` 与 `test/plans/probe/`
③ `hdrweight-tools` 树：`internal/tools/header-weight-{edits,edits-fix,iface}.py`（230/221/373 行）
   ⇒ 目标：`internal/tools/` 原样收进；**提交前过 `nodes scripts/headers.mjs` 或对应的成员文件头检查**（这三个文件是被 `internal/reports/2026-11-26-header-weight.cn.md` 引用的量测工具）
④ `pooljvp` 树：`internal/_pjprobe/` 里 **4 个 `probe_*.cml` + 2 个 `*.plan.toml`**（**不要 .log**）
   ⇒ 目标：`test/cases/probe/` 与 `test/plans/probe/`（按现有形状）
⑤ `timeout-retry` 树：`test/tools/selftest/_compare/` 三个文件（`compare_base.mjs` 5.5KB + 两个 plan.toml）
   ⇒ 目标：`test/tools/selftest/_compare/` 原样收进
```

## 做法与判据
```
· 文件**原样搬**（`Copy-Item` 绝对路径），不改内容、不改断言、不改 plan 的 tier
· 一笔提交，提交信息说清“这些是探针/量测产物，原树要退，收进仓库留档”
· 提交后：`node scripts/headers.mjs --check`（或等价）exit 0；`node scripts/check-doc-links.mjs`（若动了文档）exit 0
· 跑一遍你收进来的那三个 probe plan（`editview_b`、`gc_pacing_probe2`、`_pjprobe` 那两个）**只报它们自己能不能跑起来**（绿/红都行，红要贴原文——探针本来就可能是红的，这里验的是“搬完还能运行”）
· `--numstat`；不推远端
```

## 边界
不改这些探针的内容与期望；不动别的文件；不收任何 `.log`；不 `--force`、不退树（退树由另一张卡做）。

## task-264 [C] in_progress

- revision: 3
- ownerId: b91f277b-dd5d-46fc-be53-447a63bf2822
- blockedBy: -
- writeScopes: src/stdlib/transforms
- branch still present: -
- subject: 缺陷加急：`jvp` 拒绝规则右端里的分支（普通程序里同一个分支却接受）—— 按区域递归拷分支

**决策者裁定（`D-1127-171` 三/四）**：`max`/`min` **该可导**，走 Camel 那条路（依据原则 9.9「求导由局部规则与三个通用的图算子组成」）—— 正向规则写在 `src/stdlib/rulesets/jvp.cml`、右端用 `if`；反向由 `vjp = split(reinterp<jvp>(f))` 再转置得到。转置一个「条件只读非线性值、两臂对切线都线性」的分支，**按给循环定的同一口径允许** ⇒ **不需要 `VjpBuilder` 写分支、也不加 select 原子**。C++ 求导引擎（含 `VjpBuilder`）是原则第 1 节的冻结对照：**不加规则、不碰**。`check-vjp-parity` 与 `vjp_api.the_two_tables_are_compared` 同口径：**规则库独有的 = 冻结之后新增的能力，不判红；引擎独有的才是迁移缺口**。

**要修的缺陷（这是本卡的主体）**：`jvp` 拒绝**规则右端**里的分支，却接受**普通程序**里的同一个分支 —— 同一层两套口径，原则 `:55/:81/:116` 把分支当一等结构、没有"规则右端不许出现 BRCH"这一条。

**交接件（必读，别自己重查）**：`D:\Temp\c-branch-handoff.md`（由 `lane-stdlib-reds` 写好）—— 缺陷点 `src/stdlib/transforms/rule_expand.cpp:1115-1118`（region 守卫）与 `:1292-1300`（`default` 拒收，实测 `kind 6` = Brch）；同层三处"分支怎么拷"的成例 `split.cpp:1341-1392`（`addJoinNode`→`addBrchNode`→条件接线→臂用 `setInsertRegion`/`setRegionResult`）、`jvp.cpp:1880-1895`、`transpose/walk.cpp:2161`；改动形状 = 把 `rule_expand.cpp:1060` 的单层平铺循环改成按区域递归 `copyRegion`，四张表 `copied`/`keep`/`collapsed`/`statedShapes` 仍按 ref 索引；估计 150–250 行。

**判据（缺一不可）**
- ②‑1 普通程序里的 `if` 仍能转：`func g(a: float) => float { return if a > 0.0 then a * a else 0.0 - a }`，`jvp(g)(2.0,1.0)` → `value=4.0 tangent=4.0`；`jvp(g)(-3.0,1.0)` → `value=3.0 tangent=-1.0`（现值，改后一字不变）
- ②‑2 规则右端里的 `if` 被接受，`max` 的 jvp 在 `a>b`、`a<b` 两点都给对
- ②‑3 并列点（`a==b`）有明确说法：`if a >= b then da else db` ⇒ 并列取 `da`（子梯度，不是平均），贴读数
- ②‑4 **不整体关掉直线性检查**：仍拒收「臂里读了非线性值 / 臂里有拷不了的节点」，拒收文案指名**哪条臂、哪个节点**，并给一个反例读数
- 逐名比 `feat/trans*`、`feat/opt`、`feat/linear` 对上次晋级红表，**新增红 0**

**约束**：新工作树 `D:\Projects\Camel-wt\rule-branch`、分支 `lane/rule-branch`（从 `origin/integration` 尖端），不推远端；一次一条 run；不碰 `VjpBuilder`/`kConversions`/C++ 引擎；`killed by a signal` 一出现即停手报。
**交回**：分支 tip、每笔 numstat、②‑1..②‑4 读数原文（含 `[provenance]`/`[SUMMARY]`）、哪些只能在下一跑 CI 上验。

## task-269 [B] in_progress

- revision: 2
- ownerId: 9a270fbb-cd10-42c7-8ea3-b5428fb8cf59
- blockedBy: -
- writeScopes: src/kernel/core/type, src/kernel/include/camel/core/type, src/compile, src/parse
- branch still present: -
- subject: 类型表挂到 Context：内置类型进程级只读前缀表共用，编译期 intern 的其余一切随 Context 生灭

**决策者裁定（`D-1127-175` 问 1，按甲）**，落点与判据原文在 **`internal/questions/2026-11-27-does-a-type-table-belong-to-a-context.cn.md` 末尾**（在 `origin/fsh-dev` 的最新一笔上；integration 还没有那份页 ⇒ 必须先 `git show origin/fsh-dev:<path>` 读，别按 integration 里的旧版做）。

**裁定的形状**
```
① 内置类型（内建标量、内建容器与元组那类）留在**进程级只读的前缀表**，所有 `Context` 共用
② 编译中 intern 出来的其余一切 —— 按名字的类型变量、函数类型、结构与元组类型 —— 进 **Context 自己的表**，随 Context 生灭
③ 跨 Context 拿**非前缀** `TypeId` 去查 = **缺陷**，用断言报出来（不是返回空、不是兜底）
④ **挂 Context，不挂 Program**（问题页的甲就是按 Context 定的）
```
**先读**
```
· 问题页末尾的裁定与判据（`origin/fsh-dev`）
· 现行 `TypeTable`/`TypeId`/intern 的落点：`src/kernel/core/type/**`、`src/kernel/include/camel/core/type/**`；
  以及"一个 Context 是什么、谁建立它、生命周期多长"（`Context` 的定义处与所有构造点 —— 逐个列出来再动手）
```
**判据**
```
① `TypeTable` 的所有权：贴"改前 / 改后"的所有权位置（谁建、谁持有、何时销毁），并给 `git grep` 计数
② 前缀表只读：一条用例/断言证明"两个 Context 拿到同一个内建 TypeId"
③ 非前缀不串：两个 Context 各自 intern 同名类型变量，得到的 `TypeId` **不同**；跨 Context 用对方的非前缀 TypeId 查 ⇒ 断言触发（贴断言原文与触发点）
④ 逐名比 `feat/compile`、`feat/modules`、`feat/parse` 对上次晋级红表：新增红 0
⑤ `--numstat` + `code-size` 净变化
```
**边界**：不改类型**语义**（同一类型还是同一类型）；不为绿改 intern 规则；`TypeId` 的表示不变（只改它归谁管）；问题页若有与代码冲突处，报我，不自行取舍。

## task-270 [B] in_progress

- revision: 2
- ownerId: fdb3d860-bcd9-49ba-ab57-fc793cf66f92
- blockedBy: -
- writeScopes: src/kernel/runtime, src/stdlib/graph, test/cases
- branch still present: -
- subject: `lane/cc-blocktail` 换底到 integration 尖端（落后 416 笔、领先 9 笔；只解机械冲突，语义冲突报我）

**插件点名**：`lane/cc-blocktail` **落后 integration 416 笔、领先 9 笔**（我实测 `merge-base=426500675d`、`behind=416 ahead=9`；插件记录的是旧数 136）。没有车道在做它（C6 那格 `task-209` 仍 pending）。按规矩：**判"换底"而不是"判删"** —— 它是 C6（edit/view B+C 段）唯一的载体，9 笔是真活，删了等于把那段活扔掉。

**要做**
```
① `git checkout lane/cc-blocktail` 后 `git rebase origin/integration`（**只接 integration 上来，不把 integration 合进枝**）
② 逐笔解冲突；**只解"位置/上下文漂移"这一类机械冲突**；一旦某个冲突要判断"这两边的语义哪个对"，**停下、报我**，
   附：冲突文件、两侧原文各 5 行、你的判断与理由。**不许自己选一边**
③ 换底后跑一次构建 + 那 9 笔各自的判据（若原卡有）；读数给 `BUILD_EXIT` + `[SUMMARY]` 原文
```
**判据**
```
① 换底成功：`git rev-list --count origin/integration..lane/cc-blocktail` = 9（笔数不变）、`merge-base --is-ancestor origin/integration lane/cc-blocktail` 为真
② `git range-diff` 与换底前原尖端对一遍：**9 笔逐笔对应**（给 range-diff 的摘要行），说不清的停下报我
③ `BUILD_EXIT=0`；换底前后的红表逐名比，新增红 0
④ 若冲突需要判断语义 ⇒ 不换底、报我（原枝原样保留，不留半截 rebase）
```
**边界**：不推远端；不改那 9 笔的内容（除了冲突处必需的机械适配）；**正在合并的检出里不许提交**；若 `rebase --continue` 半路失败，按"崩溃后恢复"那条走：当结果是不可信的，从原尖端重来。

## task-272 [C] in_progress

- revision: 2
- ownerId: 65fffd01-67f0-4ffd-ba10-5f3e7d13b0a8
- blockedBy: -
- writeScopes: src/cli, src/kernel/execute, test/cases, test/plans
- branch still present: -
- subject: 驱动缺陷：`main` 的返回值不应当成为进程退出码（退出码只由 `process::exit` 给出）＋迁移靠返回非零表示失败的用例

**决策者裁定（`D-1127-178`）**：`docs/design-principles.cn.md` **第 706 行**（负责人 11-26 定）写明 —— `main` 是**普通函数**、程序本身没有结果；**退出码只由 `process::exit(code)` 显式给出**，不借返回值表达；不调用就是 0；只有**没处理的错误值与故障**给非零。

**缺陷（已实测）**
```
func main() => int { return 7 }   →  camel x.cml std::gir  ⇒  退出码 7（错，应为 0）
func main() => int { return 0 }   →  exit 0
设计原则 3.2 那个程序（main 返回 3） ⇒ exit 3，导致 `check-doc-snippets` 把它判成 "does not compile"
⇒ 驱动把 main 的返回值当成了进程退出码；**驱动没跟上原则，不是量具的错，判据不改**
```

**要做**
```
① 找到驱动里"把 main 返回值转成进程退出码"的那一处（`src/cli/**`、入口 `main`、以及 `std::gir` 这类翻译遍之后的收尾路径），
   贴改动前后原文
② 退出码按第 706 行定：**不调用 `process::exit` ⇒ 0**；`process::exit(7)` ⇒ 7；**没处理的错误值 / 故障仍非零**（这条不能退化成 0）
③ 返回值若要写出，是**驱动在边界上接在 main 后面的一次输出效应** —— 可选；若做，说明写到哪里、为什么在那
④ 迁移：仓库里靠 "main 返回非零" 表示失败的用例/计划，改成显式 `exit(code)`，**逐条列出**（文件:行 + 旧断言 → 新断言）；
   **只返回 0 的不用动**
```

**判据（缺一不可）**
```
① `func main() => int { return 7 }` 跑 `std::gir` ⇒ 退出码 **0**（贴 shell 读数）
② `func main() => int { func body calls process::exit(7) }` ⇒ 退出码 **7**
③ 没处理的错误值到 main 出口仍**非零**（贴一个用例的退出码）
④ 迁移清单齐（每条 `file:line`），且这些用例仍红/绿与原来意图一致
⑤ 设计原则那 2 条 `check-doc-snippets` 转绿（`stale` 2 → 0），**`PENDING_MAX` 不抬**
⑥ 逐名比 `feat/compile|modules|parse` 对上次晋级红表：**新增红 0**；`--numstat`
```
**边界**：不改设计原则文本；不改 `check-doc-snippets` 的判据（决策者明确"前提不成立"）；不动 `PENDING` 表；不推远端。

## task-276 [B] in_progress

- revision: 7
- ownerId: 41063ea3-7175-4141-a440-2fbd61586af2
- blockedBy: -
- writeScopes: -
- branch still present: -
- subject: C6: the edit block's value is the function the commit returns — land the block-tail commit

目标：把 edit 块尾的提交（块尾 commit / `graph:commit`）真正落上去，使 `probe/editview` 与 `probe/blockscope` 的那几条红**随实现转绿**，而不是改期望。

依据（决策者 `D-1127-188`）：设计第 2、6 节写明 **edit 块的值是提交得到的新函数**；现在报 `Return type 'Graph!' does not match the function's declared return type '((x: float) => float)!'`，说明 edit 块交出的是**图**而不是提交得到的函数 —— **期望是对的，缺的是实现**。因此：不许改这些用例的期望去迁就半成品；只有"期望本身与设计不符"的才改，且必须逐条引用设计哪一句。

要转绿的具名清单（promo52 逐名比，P=49dd2cfcc8）：`probe.editview|editview.body_return.nvm`、`editview.body_fault_keeps_function.nvm`、`editview.edit_value_is_not_the_body.nvm`、`editview.edit_value_is_not_the_body_twin.nvm`、`editview.edit_value_is_the_function`、`probe.blockscope|blockscope.imported_type_in_body`。

判据：
① 上述 6 条转绿（附两个计划的 `[SUMMARY]` 与对上次晋级红表的逐名比）；
② `D-1127-180` 四句仍成立：一步失败=故障沿草稿顺序边传播、块外 `attempt` 接成块的错误值；块体普通故障同样变块的错误值；草稿由块藏起不以值出现；`attempt` 保留；
③ `D-1127-186` 第③点：view 块故障**不**隔离，不给 view 加 `attempt`；
④ 新增红 0；`git diff | grep -cE 'rtol|atol|tolerance'` = 0；
⑤ 交回写清"哪一条红由哪一处实现改动转绿"。

分工边界（硬）：你拥有提交路径（`src/stdlib/graph/txn.cpp`）与 edit 块尾降级；`lane-editview-a` 拥有"把类型实参 F 写进那次调用"（`compile/gct` 侧）；`gct/builder_expr.cpp:288-310` 两边都可读，**不许同一函数同时改**，撞上先报协调者；不许动 `src/stdlib/graph.cml:496` 签名。

工作树 `D:\Projects\Camel-wt\editview-commit`，枝 `lane/editview-commit`；不开新枝、不推远端。

---

## 事故记录（2026-11-27 夜）：合进 integration 后 8 条 SIGABRT，已 revert

**现象**：这 8 笔合入 `integration` 后，尖端 8 条 `SIGABRT`，同一个不变量违反：
```
Camel Invariant Violation:
    Location   : ../src/compile/src/gir/builder_variables.cpp(76)
    Function   : oper_group_ptr_t camel::compile::gir::Builder::internalOperatorGroup(camel::core::OperId)
    Guarantee  : group != nullptr
    Reading    : The built-in module did not register the operator the compiler emits: graph:commit
崩的 8 条：editview.edit_value_is_the_function / edit_value_is_not_the_body.nvm / edit_value_is_not_the_body_twin.nvm /
          body_fault_keeps_function.nvm / body_return.nvm / sec2_log / blockscope.imported_type_in_body / probe.t345_effects
```
**根因（两步改，未落）**：
```
a) gct/builder_expr.cpp:213 用 lookup("graph:commit") + makeDRef(oper) 走 internalOperatorGroup，而它只问内建模块 ""
   (gir/builder_variables.cpp:71)。graph:commit 的 group 在 per-unit 表 (builder_modules.cpp:808 / ownNativeEntity:1328)。
   ⇒ 改用模块内名 DRef (makeDRef("commit")) 或按 ownNativeEntity 取 group；**不碰 builder_variables.cpp:76 那道 group != nullptr**
b) 这笔在 graph/module.cpp 里新加的 registerNativeType("graph","Draft", HandleType::ofDraft(nullptr)) 与同段算子登记表
   初始化时机冲突（整表未装成）；⇒ Draft 注册挪到 handle 类型全注册之后、且不依赖顺序
```
**证据**：`D:\Temp\ab-4.log` 同一用例 `[PASS] editview.edit_value_is_the_function`（18/17/1）vs `ab-5.log` `[FAIL]`（18/6/12）⇒ 构建/注册顺序敏感，不是"缺一行登记"，也不是合并丢行。
**处置**：合并位执行 `git revert -m 1`；forward 待派。

**这条卡必须记住的一条（比修复本身更重要）**：
> **不稳定红不能记成"已知红"；凡红贴名字，不贴个数。**
> 事故前我给的交回是 `probe/editview 15/14/1` —— 那条红就是这个随构建漂移的 `edit_value_is_the_function`，我把它当"1 条已知红"记在旧树上、换底后没在同基重跑，于是"读数与尖端对不上"。凡红贴名字，对不上立刻能看出来。

---

## forward 收尾判据（本卡完成只认这三样原文 + 归属标注）

**阻塞**：等合并位 `git revert -m 1 42fb0fc369` 落地并给出**回退后的尖端 sha**。在那之前：不建新枝、不换底到会被 revert 的基、`lane/editview-commit` @ `f0841af218` 保持原位不动。

**forward 顺序**：换底到回退后尖端 → 改 a)（模块内名 DRef / `ownNativeEntity` 取 group） → 改 b)（`Draft` 注册挪到 handle 类型全注册之后、不依赖顺序） → 按名一条一条跑（`-Jobs 1`）。

**完成判据（原文）**：
1. **8 条按名逐个绿**，一条不落：`editview.edit_value_is_the_function`、`editview.edit_value_is_not_the_body.nvm`、`editview.edit_value_is_not_the_body_twin.nvm`、`editview.body_fault_keeps_function.nvm`、`editview.body_return.nvm`、`editview.sec2_log`、`blockscope.imported_type_in_body`、`probe.t345_effects`；
2. `probe/editview_draft_type` → `[SUMMARY] total: 3, pass: 3, fail: 0`；
3. `smoke/core` → `[SUMMARY] total: 10, pass: 10, fail: 0`；
（并附 `[provenance] tip <回退后 sha>`，证明读数在同一棵树上。）

**归属标注（必须标，否则"绿在哪笔上"说不清）**：revert 把 **editview-commit 那批** 与 **blocks-scope 探针那批** 一起退了，两批的基都变了 ⇒ 交回时逐条标：
| 用例 | 属于哪一笔 |
|---|---|
| `editview.edit_value_is_the_function` / `edit_value_is_not_the_body(.nvm)` / `edit_value_is_not_the_body_twin.nvm` / `body_fault_keeps_function.nvm` / `body_return.nvm` | 本卡（块尾提交 / `graph:commit`） |
| `editview.sec2_log` | blocks-scope 探针那笔（`sec2_*` 一族），只报"仍绿/仍红"不认领 |
| `blockscope.imported_type_in_body`、`probe.t345_effects` | blocks-scope 那笔；若 forward 后仍红，单列报 lead，不自行改期望 |

**仍需成立**：上面 ②③④⑤ 四条（设计四句、view 不隔离、新增红按名比 0、哪一处改动让哪条绿）。**不许**为了让某条绿去改期望、不许碰 `builder_variables.cpp:76` 的 `group != nullptr`。

## task-280 [C] in_progress

- revision: 2
- ownerId: 65fffd01-67f0-4ffd-ba10-5f3e7d13b0a8
- blockedBy: -
- writeScopes: -
- branch still present: -
- subject: The stale documentation snippets and the one line-shorthand citation: clear them this round, classified as we go

**`task-272` 交回后接着做（`D-1127-193` 口径：顺手的事不往后推）**：清掉 `docs.snippets_compile` 的既有 stale 与 `docs.links.citations` 的行号引用。

两件，都在同一枝 `lane/main-exit` 上后续提交（不新开枝）：

① `docs.snippets_compile` 的既有 stale（交回里报的是 **26 条**，`PENDING_MAX = 30` 未抬）：
- 先跑 `node scripts/check-doc-snippets.mjs`（或 `docs_links` 计划里那个 case）把 **26 条全部列出**：`file:line` + 原诊断 + 该条属于"range 值过期 / 教程条目未写 / 其他"。
- 逐条修：示例里写死的范围值按现行输出更新；教程条目该补的补；**若某条是"检查器认不出合法写法"⇒ 停手单列报协调者**，不许改示例迁就。
- 判据：26 → 0（或 26 → 明确单列的 N 条），贴修前/修后两段原文（含 `X of the … do not compile` 那行 与 `PENDING` 相关计数）；`PENDING_MAX` **不许抬**；PENDING 表**不许动**（除非某条确实已经不再 stale，那是删不是加）。

② `docs.links.citations` 红在 `src/stdlib/transforms/transpose/walk.cpp:3079`：`'`:1085`': is a line shorthand; cite a symbol instead`
- 把该处 `:1085` 的行号引用改成 `file.ext#symbol` 形式（引用被改代码里的符号），这是全仓唯一让整轮 `EXIT=1` 的那条。
- 判据：`docs.links` 计划里 `citations` 转绿，贴原文。

边界：只动 `docs/**` 的示例文本与 `src/stdlib/**/*.cpp` 的注释；不改语义、不改检查器判据、不动跑测器；不推（等合并位）；换底用 `git rebase origin/integration`；报读数标树/枝/sha。若 26 条里某一类需要超过 1 小时，先修最容易的十条并报清单与剩余分类，别硬撑。

## task-284 [C] in_progress

- revision: 3
- ownerId: session-f8384437-ed2d-4708-a0c9-d9096d456e36
- blockedBy: -
- writeScopes: test/plans/feat/modules
- branch still present: -
- subject: stdlib_faults stops asserting the line count of the standard library's comments

**决策者 `D-1127-202` 的根上修：`modules.stdlib_faults` 里 20 条断言把标准库源码行号钉死，库里加一段注释就红 20 条 —— 测的不是 clamp 的故障，是注释行数。**

改法：
① 故障位置在**标准库**里的用例：断言从"钉死行号"改成"**文件对 + 带行列号**" —— 即匹配 `stdlib/math.cml:\d+:\d+` 的形式，同时保留诊断种类（`InvalidArgument`）与消息（`clamp needs lo <= hi` 等）原样
② 故障位置在**用户程序**里的用例：**照旧钉死行号**（那里行号是被测程序的一部分，不是注释的副产物）
③ 同一份改动里把 `modules.stdlib_faults` **一次改完**（不只这 4 组：`zip_with` 那条旧红也一并核，若同族就一起改成新形状）

判据：
- 改完 `stdlib_faults` 计划逐条读数：4 组 × 5 后端 + `zip_with` 全绿（或 `zip_with` 若另有原因**单列**说明）
- **反向验证**：在 `src/stdlib/math.cml` 的 clamp 前**插一行注释**，重跑该计划——先前会红 20 条，改后应**不红**（这是"删掉与被测行为无关的断言"的证据）；验完把那行注释撤掉
- 用户程序位置的用例仍能因行号变化报错（说明没把断言一起削掉）：给一条最小说明或读数

边界：不改诊断种类与消息文本、不改产品语义、不放宽用户程序的行号断言；不推、不开枝。

## task-288 [B] in_progress

- revision: 2
- ownerId: b91f277b-dd5d-46fc-be53-447a63bf2822
- blockedBy: -
- writeScopes: src/stdlib/transforms, src/stdlib/rulesets
- branch still present: -
- subject: The engine-only derivative keys get jvp rules, most-used first, and transposition carries the reverse

**决策者 `D-1127-201` 后半：把"只有引擎有导数"的键按 JAX 常用度补 `jvp` 律（补完靠 `vjp = split(reinterp<jvp>)` 转置自动得反向，不另写反向律）。**

前置（按顺序等）：
- `task-285`（`lane-ssa-residue`，只读清单：按 JAX 常用度排序 + "可自动/需手写"分类）
- `task-283`（`lane-stdlib-reds`，量具按"种类"比 + 5 条 jvp 律）
⇒ 本卡拿 `task-285` 的清单从**排在前面的键**开始，一次补 2–3 个键，每批一读数。

判据：
① 每个键一条 `jvp` 律，位置与既有律同处（`src/stdlib/transforms` 或 `rulesets` 的既有约定处）
② 每个键给"有律前：只有引擎有导数 / 有律后：两边都有"的量具原文
③ 转置自动得到反向：给一条 `vjp` 读数证明反向可用，且与引擎对应实现（`reshapeLikeVjp`/`concatVjp` 之类）在采样点上一致
④ 采样点值要贴数值（不是"通过"二字）
⑤ 新增红 0（标树 + sha + 同一尖端）

边界：不改量具（那是 `task-283`）；不改引擎侧实现；不推、不开枝；"需手写"的键**不在本卡内**，单列报协调者另开卡。

## task-292 [B] in_progress

- revision: 2
- ownerId: fdb3d860-bcd9-49ba-ab57-fc793cf66f92
- blockedBy: -
- writeScopes: test/cases/probe, test/plans/probe
- branch still present: -
- subject: A block written at the program level: the branch that has no module to import from needs a probe

**来源：`task-291` 的结论 —— `d2ef3af827` 的 `module_ == nullptr` 分支（块写在程序层、没有可导入的目标模块）**仍然必须**，但 `probe/` 里没有用例覆盖它**（`gct/builder_expr.cpp:247-256`）。

做什么：
① 在自己的工作树上写一条 probe：在 `func main()` 里直接写块（`view d = f { … }` / `edit d = f { … }`），即块站在程序层 ⇒ 走到 `module_ == nullptr` 那条路
② 先**在有绑定的枝上**（`lane/editview-commit` 的尖端，`Draft<F>` + 块根绑定都在）跑，贴原文读数：能编能跑、块值类型正确
③ 再在**当前 integration 尖端**上跑同一条，贴原文：应当报什么（`UnresolvedReference` / 别的）—— 这条差异就是"该分支必须"的证据
④ 用例放进既有 probe 计划（`test/plans/probe/…`）里，按该计划既有形态写；**不许改既有期望**

判据：
- 同一份用例在"有绑定的枝"与"integration 尖端"上的两段原文读数（前者绿、后者红，且红的原因指到 `graph:open`/`graph:graph_of` 解析）
- 判据行标树 + sha + `[provenance] tip`
- 新增用例在既有计划里不推红其它条目（逐名比）

边界：只写这条用例（+ 计划里那一行）；不改编译器、不改 stdlib、不推、不开枝。

## task-294 [B] in_progress

- revision: 2
- ownerId: fdb3d860-bcd9-49ba-ab57-fc793cf66f92
- blockedBy: -
- writeScopes: test/cases/probe/blockscope, test/plans/probe
- branch still present: -
- subject: A probe that only the block-root binding can pass: three candidates, keep the one that differs

**来源：`task-292` 的负结果 —— 顶层块用例在两条线上都绿，因为它走的 `module_ == nullptr` 分支在 integration 上根本不存在。要一条**有区分度**的用例，否则"这条枝必须"没有可观测证据。**

事实（`task-292`，已量）：
```
① 绑定枝 lane/editview-commit @ a5c29944d5：4/4 pass（含 toplevel_block_view）
② integration @ 8edfa031b1：4/4 pass
⇒ 新增红 0、新增绿 0；该用例对枝是回归护栏，对"证明枝必须"无用
```
做什么：
① 写**候选用例**，目标是"只有块根语义才能过"：
   - 甲：`edit d = f { <改图> }` 的**提交**（块值是新的函数 `F!`、`d` 是块根而不是名字）
   - 乙：块体里把 `d` 当**图**用（`d` 参与 `graph:` 模块的调用，如 `nodes(d)` / `replace(...)`）
   - 丙：块体里读 `d` 再作**函数**调用（`d(q)`）—— 若块根与名字在这条路上可区分
② 每条在**两条线**上各跑一次，逐条给"绑定枝 / integration"两个结果；只保留**结果不同**的那条
③ 若三条都同结果：**这就是结论**，要单列并说清"什么情况下块根绑定才可观测"，附你试过的每一条与其两段结果
④ 留下的那条用例进 `test/cases/probe/blockscope/`，计划里加一行；**不改既有期望**

判据：
- 每条候选的两段原文读数（绑定枝 + integration），标 sha/`[provenance]`/`[SUMMARY]`
- 至少一条结果不同（或③的"都不同"结论 + 三条各自读数）
- 新增用例不推红同计划其它条目（逐名比）

边界：只写用例 + 计划那一行；不改编译器/stdlib、不推、不开枝。**用例要留在枝上**（这次别随临时枝一起删；写在自己的 `lane/cc-blocktail` 上）。

## task-295 [C] in_progress

- revision: 2
- ownerId: 29e53810-f308-47a8-9ac4-6fcec2f4fba9
- blockedBy: -
- writeScopes: -
- branch still present: -
- subject: Independent check of the three checker changes: zero, thirty-eight, and the run-step comparison

**独立复核（只读）**：`lane-parked-rebase` 在 `D-1127-172`/`199`/`205`/`210` 下改了三处元层行为（编译步、自由名字自动 import、`wholeRun` 比对）与一处分层。这几条判据已经被我误报过两次（onnx 三条、`transforms.cml:38`），所以要**在另一棵树上自己造读数**。

要复核的声明（逐条"证实/证伪 + 原文"）：
① 库示例：`0 of the standard library's 734 @example(s) do not compile`，且 `38 more are exempted by their @example-fragment marker`（计数不许涨）
② `docs.snippets_compile` 页面侧：`no stale snippet in 195 reader-facing document(s)`、PENDING 计数与 `PENDING_MAX` 现值（应 30）
③ `transforms.cml:38` 与其余六条示例现在**真的编译**（不是被豁免）：`git grep -c '@example-fragment' -- src/stdlib` 的处数与基线比
④ `prelude.cml:396` 的 `to_bytes` 示例已搬到 `src/stdlib/array.cml` 的声明旁；`prelude` 里 `Bytes` 的 `==` **没有造写法**（原声明处不应新增示例）
⑤ `wholeRun`（stdout+stderr）只在"带位置的故障诊断"分支生效，且**页面声明的故障文本不同仍判红**（要它给一条负例读数，或你自己造一条）
⑥ `docs.snippets_compile` 已移进 slow 层：**快层选靶不含它、slow 层选靶含它**（两段命令原文），`timeout_ms` 仍是 180000

判据：每条一声明 → 证实/证伪 + 原文；**证伪单列在最前面**；读数标树/枝/sha/`[provenance] tip`；与基线比时用同一棵树。
边界：只读；不改用例/不改检查器/不录 golden/不推/不开枝。需要构建就用自己的工作树跑 `camel-remote`。

**前置**：`lane-parked-rebase` 交回后开始；若它还没交回，就在它的枝（本地 fetch 得到）上量，并标明是"未定形读数"。

## task-298 [C] in_progress

- revision: 2
- ownerId: a96769e6-25a8-4c8a-92b1-6056b742fc3f
- blockedBy: -
- writeScopes: src/stdlib/nn, src/stdlib/rules
- branch still present: -
- subject: Three engine-only keys that need a hand-written derivative: the two cross-entropy losses and batch_norm_train

**来源：`task-285` 清单 G4 的 3 条"需手写"键 —— 它们不能靠 `jvp` + 转置自动得到反向（三输出元组/离散标签/广播回 logits），必须手写律。**

清单（`task-285` 交回原文，`acf2c87110` 上的 `scripts/vjp-parity.mjs`：engine-only 36 = G4 8 + G3 3 + G2 11 + G1 14）：
```
1 softmax_cross_entropy_labels  nn:softmax_cross_entropy_labels @ src/stdlib/nn/tensor_ops.cpp:1051（softmaxCrossEntropyLabelsVjp）
                                库无律；f32 标量输出；标签离散 ⇒ 律只能对 logits 写
2 softmax_cross_entropy      同文件 :1050（softmaxCrossEntropyVjp）；无律
                                `(logits: f32[...], target: f32[...]) => float`；标量损失的反向要广播回 logits
3 batch_norm_train           同文件 :1046（batchNormTrainVjp）；无律；`=> (f32[...], f32[...], f32[...])`
                                三输出元组 ⇒ 三个余切，一个表达式转不出来
```
做什么（一次一条，第一轮只做 1 与 2；3 单独一轮）：
1. 先写 `jvp` 律还是直接写反向，按库里同族键的现有写法定；**交回要说清选了哪种、为什么**（若同族已有 `jvp` 律则照它写，让 `split(reinterp<jvp>)` 转置生成反向）
2. 数值判据：至少 2 个采样点（含一个 boundary，例如全零 logits / 单类标签），给**数值**（解析值 vs 有限差分），不是"通过"
3. 标签离散那条要说明：为什么不能对标签求导、律只对 logits 成立
4. `node scripts/vjp-parity.mjs --tables/--json` 读数：`engine-only` 36 → 33（或 34，视第一轮做几条），`both` 相应上升（差 1 要解释）
判据：
- 每条律的文件/行 + 采样点数值 2 组 + 反向读数可用
- `vjp-parity` 计数变化（原样贴）
- `feat` 快层逐名比新增红 0（标树/sha/`[provenance] tip`）
边界：
- **不要碰 `lane/foreach-infer` 那 5 条"可自动"键**（`pow`/`broadcast_like`/`cast_like`/`expand_axis`/`permute_inverse` 已派给 `lane-editview-a`，任务 `task-297`）
- 量具以 `task-283` 改好后的版本为准，不改量具
- 你交回里提的 C 段（`explicitOperatorTypes_` / `visitLinkNode` 注入口）**不是你的活**：那归 `lane-editview-commit`（`D-1127-209` 已把落点定在 `castSafetyFrom`）。**把你已找到的线索写成一条消息发给 `lane-editview-commit`**，然后不要再动 editview 那棵树的代码
- 不推、不开枝

## task-299 [B] in_progress

- revision: 2
- ownerId: d161bc59-f353-41de-a201-dbc17a8429c7
- blockedBy: -
- writeScopes: -
- branch still present: -
- subject: Does jvp already give a zero tangent when the output type has no tangent space

**`D-1127-215` 的前置核查（只读+最小实验）：库的 `jvp` 遇到"没有律、但输出类型没有切向"的算子时，是否已经自动给零切向。**

背景（决策者原话）：
```
G2 那 11 条（`ge/gt/le/lt/strict_eq/strict_neq`、`numel`、`shape`、`zeros_like`、`ones_like`、`one_hot`、`tangent/zeros_arr`）
 与 argmax/argmin/dim 是同一类：输出是整数或离散值，切向为零
 ⇒ 库里应当由**一条通用规则**处理（输出类型的切向空间为空/零，原则 9.9 的 `Tangent<T>`），
   而不是每个算子各写一条零律，也不是"不补"
```
要给的读数（每步都要原文/`file:line`）：
① **规则在哪**：找"求 jvp 时按输出类型的切向空间判空/判零"的那段代码（`file:line`/函数名）；找不到就明写"没有"
② **机制**：若存在，说明它凭什么判"没有切向"（`Tangent<T>` 为空的类型谓词？整数类型？枚举？），并指出它是**在缺律时兜底**还是在**有律时也生效**
③ **实测**：一个"没有律、输出为整数"的算子（如 `argmax` 或 `numel`）在 `jvp` 下取切向，贴实际输出：是 `0`/空切向，还是报"没有 jvp 律"
④ **实测**：一个"没有律、输出为浮点"的算子（如某个 engine-only 浮点键）在同样条件下**报错**（这条用来证明③的绿不是"缺律一律给零"）
⑤ 结论一句话：`是`（14 条都不用写、`D-1127-201` 里给 argmax/argmin/dim 补零律作废）/ `不是`（需要补一条通用规则，给落点 `file:line` 与覆盖哪 14 条）

判据：
- ①②③④⑤ 齐全，③④ 是**成对读数**（一个给零、一个报错），否则不能证明"按切向空间判"
- 结论只有"是/不是"两种，不许"可能"
- 只读 + 最小实验；不改库、不改量具

边界：不推、不开枝；不改 `scripts/vjp-parity.mjs`；不碰 `task-297`（5 条可自动）与 `task-298`（3 条手写）的文件。

## task-300 [B] in_progress

- revision: 3
- ownerId: session-f8384437-ed2d-4708-a0c9-d9096d456e36
- blockedBy: -
- writeScopes: scripts/vjp-parity.mjs
- branch still present: -
- subject: vjp-parity must read the same tangentSpaceOf predicate instead of excluding keys by name

**`D-1127-216`：量具与库的判据同步 —— `vjp-parity` 不许再按名单排除，必须读 `tangentSpaceOf` 的同一个判据。**

背景（决策者原话）：
```
`D-1127-215` 核实结果：库在 `src/stdlib/transforms/jvp.cpp:2447-2456` 已有通用兜底 ——
  节点被复制后、**查规则之前**：`if (!tangentSpaceOf(node->dataType()).hasSpace()) break;`（不查律、不建切向、值为零）
  判据来自 `src/kernel/core/tangent_space.cpp:107-111`（`isDiscrete(primal) ⇒ 无切向空间`）
⇒ G2 的 11 条 + argmax/argmin/dim 共 14 条**不写律**；`D-1127-201` 里给 argmax/argmin/dim 补零律的安排作废
```
做什么（只改量具，不改库）：
① `scripts/vjp-parity.mjs` 里"这个键算不算库侧覆盖"的判定，改成**读同一个判据**：算子输出的类型若无切向空间 ⇒ 记为"库侧由通用规则覆盖"（新分类，比如 `covered-by-rule`），
  **不再算进 `engine-only`**
② **不许**在量具里写死名单（不许出现 `argmax|argmin|dim|numel|shape|one_hot|…` 这类枚举）；判据只能来自 `tangentSpaceOf`（若脚本是 JS、读不到 C++ 侧，就用**现有导出**的同一份数据：查 `DerivativeRegistry::instance().isDiscrete` 的导出路径，或运行 `camel` 打印该键的输出类型再判 —— 交回要写清你走的是哪条，且必须是**判据**不是名单）
③ 读数：改前/改后 `--tables/--json` 的四栏计数（`both` / `forward-only` / `reverse-only` / `neither-half` / `library-only` / `engine-only`），
  `engine-only` 应从 **36 降到 22**（36 − 14），并逐条列出**离开 `engine-only` 的 14 个键名**
④ 剩下的 `engine-only` 应正好是 **8 条（G4）+ `unsqueeze` + `concat` = 10 条**；若不是 10，逐个解释差在哪
判据：
- 量具里无写死名单（`git diff` 里 grep 不到键名枚举）
- 改前/改后计数原文 + 离开 `engine-only` 的 14 个键名逐条
- 剩余 10 条与 `task-285` 清单逐名对上（差一条要解释）
- 其它分类计数（`both`/`neither-half`/`library-only`）不动（或变化有解释）

边界：只改 `scripts/vjp-parity.mjs`（这是决策者点名要改的量具，属例外）；不改库、不改 `jvp.cpp`/`tangent_space.cpp`；不推、不开枝。
**注意**：这张卡先于 `task-283` 里"量具升级"的其余部分做完，做完当轮报数。

## task-302 [C] in_progress

- revision: 4
- ownerId: 29e53810-f308-47a8-9ac4-6fcec2f4fba9
- blockedBy: -
- writeScopes: -
- branch still present: -
- subject: zeros_like and ones_like return the argument's own type, and one_hot's zero law is written on top of that

**`D-1127-222`（覆盖 `D-1127-218` 的①口径）：`one_hot` 的零律**不撤**，写成 `dy = zeros_like(y)`（`y` 是这次前向算出的值）；根因是 `zeros_like` 的**签名**丢了维度。**

决策者原话：`zeros_like` 的返回类型若不等于实参自己的类型（交回开形状），那是**签名的缺陷** —— "照着实参造"的构造器，返回类型就是实参的类型：`zeros_like::<T>(x: T) => T`；`ones_like` 同理。修完 `one_hot` 的零律照写，**不需要新的"保形状零构造器"**。

做什么：
① 改签名：`zeros_like::<T>(x: T) => T`、`ones_like::<T>(x: T) => T`（`src/stdlib/prelude.cml` 里现有声明就地改；不新增算子）
② 恢复 `jvp_one_hot` 与 `one_hot_t`，右式写 `zeros_like(y)`（`y` = 本律里前向算出的 `one_hot(...)` 值）；**不许**再用 `stop_gradient`（它的前向律返回开形状，已验证不行）
③ 顺带核：`zeros_like`/`ones_like` 签名改了之后，**别的地方**有没有依赖"开形状"的用法（`git grep zeros_like`：规则文件、stdlib、测试计划），逐条报有无影响

判据（缺一不算完）：
- `one_hot` 那条**真跑通**（不是只有规则文件）：`vjp(func (labels: int[]) { one_hot(labels, 3) })(labels)` 编译通过、余切为同形状零；贴 `f32[?, 3]` 那个类型不再报错的原文
- `zeros_like`/`ones_like` 在**定维度实参**上返回同维度类型：写一个程序 `zeros_like(t)`（`t: float[3]`）经库 `vjp`/`jvp` 求导，与 `with_grad` 一致；贴类型与数值两份读数
- `both 55 → 58`、`engineOnly 36 → 33` 用**同一 tip**的 delta；`--strict` 仍 PASS（`stale=0`）
- 负例：`zeros_like` 用在**非数组**实参上仍按原规则报错（贴原文，证明没把签名放宽成任意类型）
- 丙四条读数保持（(a) 变换内处理；(b)(c) 归 `task-307`；(d) `i32(x)` 签名拒、归 `D-1127-217`）

边界：不改 `one_hot` 本身语义；不碰 `tangent/*`、`struct/*_arr`；不推、不开枝。

## task-304 [C] in_progress

- revision: 2
- ownerId: fdb3d860-bcd9-49ba-ab57-fc793cf66f92
- blockedBy: -
- writeScopes: internal/tools/host-tokens.sh, internal/collab/merge-seat.md, scripts
- branch still present: -
- subject: Merge funnel: token priority for the merge and promotion seats, and no rebuild when the tip only moved by docs

**`D-1127-219`：合并位是全队漏斗（排队 20 分钟 / 编 31 秒）⇒ 按"瓶颈修复一件一格"加急，两件一起做，并把它们写进合并位那页。**

起点读数（今晚实测）：
```
合并位 `-Jobs 1` 一次拿 **8 枚**令牌（`token-11..19`、`12:56:44Z` 一次拿齐），`wait 1,200.2 s` / `build 31.0 s` / total 1236 s
池子 24 枚，采样时全被活运行持有：merge-seat-1 ×8、bang-suffix ×3、editview-commit ×2、onnx-run ×2、cli-rework ×4、misc ×4、witness ×1
⇒ **排队比构建贵 40 倍**
```

**① 令牌池给合并位与晋级位优先**
- 令牌空出来时**先给它们**：实现"按身份分两级排队"或"给它们保留一份份额"**二选一，选实现更小的那个**（你自己判并写明为什么更小）
- 普通车道排在它们后面；**不许饿死普通车道**（要有"合并位无需求时令牌立即回普通队列"的行为）
- **判据**：合并位在**全队满载**时等令牌 **≤ 60 s**；贴 `HOST_TOKENS` **改前/改后各一行**（含等待秒数字段）+ 一次满载实测的 `wait … s` 读数
- 池子与锁在 `internal/tools/host-tokens.sh`（约定页 `agents/dispatch.md` §6 只指路）；改法与参数名以该文件的现状为准

**② 远端尖端被文档提交推动时不重编**
- 场景：合并位已拿到 `camel-built/<T>`，准备 push 时被拒，因为远端多了几笔（例如纯文档）
- 规则：若**远端新增提交不碰构建输入**（`BUILD_INFO_ROOTS` 那份清单），合并位把 `origin/integration` **合进自己已有构建记录的 HEAD**（要求**第一父是有记录的那个 HEAD**），预推钩子沿**第一父**走到有构建记录的提交就**放行**，**不重编**
- 否则（远端新增提交碰了构建输入）回到旧路径：在尖端上重合、重编
- **判据**：构造一次"远端只有文档笔"的实测 —— push 成功、**没有新的 `camel-built/<新 sha>` 记录也能过钩子**，贴钩子放行原文 + `git log --format='%H %P'` 证明第一父是有记录的那个 sha；
  再构造一次"远端碰了构建输入"的实测 —— 必须**被要求重编**（贴拒绝原文）
- 钩子位置与 `BUILD_INFO_ROOTS` 的定义以仓库现状为准（先 grep 找，别猜）

**③ 车道 tip 后来又动了的不追**（写进口径，不改代码）：合进去的是**交回读数时那个 sha**（例如 `lane/scalar-derivs` 交回读数在 `7f2eaae766`，后来动到 `1aa3821e4c`），新的增量下一批再合。把这一条写进合并位那页，并在合并位流程里落成一句话。

**④ 把 ①②③ 写进合并位那页**：`internal/collab/merge-seat.md`（写在工作树里，与代码同批提交；这是唯一允许它改的文档）

判据汇总：
- ①：`HOST_TOKENS` 前后各一行 + 满载时合并位 `wait ≤ 60 s` 的实测读数
- ②：两个方向各一次实测（文档笔放行 / 碰构建输入必重编）原文
- ④：`merge-seat.md` 的 diff 与本批代码同提交
边界：不改 `src/`；不改测试计划；不推、不发新枝以外的东西；**不开第二条枝**。做完报数。

## task-305 [B] in_progress

- revision: 3
- ownerId: f0a1ecde-d416-4b89-a7fe-ea6dbb579619
- blockedBy: -
- writeScopes: test/plans/feat/modules/stdlib_faults.plan.toml, test/tools, test/cases/modules/stdlib
- branch still present: -
- subject: Stop pinning stdlib line numbers in fault cases: assert file, kind and message only

**`D-1127-220`（`D-1127-202` 后半那条根上的活，之前只做了止疼）：标准库里的故障位置用例，不许再钉 `expect_diagnostic_line`。**

现状（今天实测）：`5870d0b8f` 只把 `stdlib_faults.plan.toml` 里 `expect_diagnostic_line` 从 495 改成 506 —— 下次 `src/stdlib` 里再加一段注释，同样 20 条又红。这就是要根掉的东西。

做什么：
① **改口径**：故障位置在**标准库**（`src/stdlib/**`）里的用例，**不钉行号**，只断言 **文件 + 种类（`expect_diagnostic_name`/`code`）+ 消息（`expect_output_contains` 之类）**。
   涉及今天这 20 条：`stdlib.fault.clamp_bounds`×5、`stdlib.fault.clamp_nan`×5、`stdlib.fault.gcd_overflow`×5、`stdlib.fault.lcm_overflow`×5（pass 维度 nvm/fvm/jit/opt/prl）
② **若运行器不支持"只断言文件"**：在 `expect_diagnostic` 的**位置断言**里允许 `file` 不带行号（这是运行器一处小改，`D-1127-220` 已明确授权同一条车道做）。**不许**为了绕开它去改诊断本身、改断言文本或放宽种类/消息。
③ **用户程序里的位置（`test/cases/**` 里自己写的 `.cml`）照旧钉行号** —— 只有标准库里的位置不钉，因为那份行号会随库里任何一段注释漂移。
④ 顺手把 `stdlib_faults.plan.toml` 里**同一类**"钉了 stdlib 行号"的条目一并清掉（不止那 4 个 case；报出总共几条）。

判据（缺一不算完）：
- **根上的证明**：在 `src/stdlib` 的对应文件里**临时插一行注释**（例如 `clamp` 之前），**不改任何用例**，重跑 `stdlib.fault.*` 20 条 ⇒ **必须仍全绿**；然后把注释撤掉，再跑一遍仍绿。两段 `[SUMMARY]` 原文都要贴（这是"下次加注释不会再红"的直接证据）
- 改口径前后：这 20 条各一次 `[SUMMARY]`（改前应有 20 红，改后 20 绿）
- **不许放宽过头**：故意把 `expect_output_contains` 里的消息改错一个字，必须变红（证明消息断言还有效）；把 `expect_diagnostic_name` 改错，必须变红（证明种类断言还有效）。两条负例原文
- 用户程序的位置用例抽 3 条（自己写 `.cml` 的那种）跑一遍，行号断言**仍有效**（贴读数）
- `test/plans/feat/modules/stdlib_faults.plan.toml` 与运行器（若改）的 diff 行数报告；不含 `src/stdlib` 改行

边界：**不改 `src/stdlib` 的语义**（临时注释只用于读案例外，必须撤掉）；不改诊断文本；不推、不开枝。做完与 `task-303` 一起交回。

## task-319 [B] in_progress

- revision: 2
- ownerId: 9a270fbb-cd10-42c7-8ea3-b5428fb8cf59
- blockedBy: -
- writeScopes: src/compile/src/gct, src/compile/src/gir, src/compile/semantic, test/cases/probe, test/plans/probe
- branch still present: -
- subject: An index dimension beyond the rank compiles instead of being diagnosed

**`xs[[1], 0]` 在秩 1 的 `float[3]` 上编过了，还编出 `idx_arr(xs, 0, axis=1)` 且 `value_type=float[3]` —— 维号超出秩，既没报错也不报越界。这是"少一条检查"，与 jvp 无关。**

证据（`lane-editview-a`，`[provenance] tip 7fbde520b6`）：
```
程序：`let xs: float[3] = [1.0, 2.0, 3.0]`；`let y = xs[[1], 0]`
`xs[[1], 0]` 是两个写出的维：维 0 = `[1]`（int[] ⇒ take），维 1 = `0`（int ⇒ 位置）；秩 1 没有维 1
今天：不报错、不报越界，GIR 里编出 `:op/idx_arr` 3 操作数、`value_type=float[3]`（形状也错）
对照 `design-principles.cn.md:416`（每一维写一个位置/范围/整数数组，后面没写到的维整维保留）+ `:271`（编译期能知道长度时，越界应当是编译期错误）
```

做什么：
① 复现并缩小：最小程序 + 稳定命令，贴"编译通过"的原文（exit code 与 GIR 片段）
② 定位：维号超出秩的检查该在哪一层（parse 的下标形状 / gct 的 `buildIndex` / semantic 的 shape 检查），给结论与调用链
③ 在那里报**一条普通诊断**（名字与措辞按既有惯例；贴逐字诊断与位置）
④ 负例：合法的多下标（2-D `m[i, j]`、`x[.., 0]`、`xs[[0,1]]`）**仍编译通过**，证明没过度拦截

判据：
- 最小复现 + 改前"编过"的原文
- 改后：一条诊断（逐字 + 位置 + exit code），**不 abort**
- 负例三种合法写法仍通过（贴读数）
- `feat/parse`/`feat/trans`/`feat/compile`/`smoke` 新增红 0（`[provenance] tip <sha>`）

边界：不动 `:op/idx_arr` 的 arity；不改 `operator []` 声明；不碰 jvp 律（`task-317`）；不推、不开枝。

## task-320 [C] pending

- revision: 1
- ownerId: -
- blockedBy: -
- writeScopes: src/kernel/core/forward.cpp, src/kernel/include/camel/core, src/stdlib/std/builtin/modules
- branch still present: -
- subject: A derivative law should be found through the operator record, and the two name tables should go

**决策者 `D-1127-226`：设计缺口 —— "找一个算子的求导律"今天有**两条路**，其中一条是"按名字的第二份真相"。收敛方向已定：律经**算子记录**找到，两张名字表删掉。本卡排在 CC（常数折叠）之后，截稿前不动。**

缺口（决策者原文口径）：
```
原则 9.9：律以 `#jvp(rule)` 等标签挂在**原语的声明**上，按**结构**读回
实际：`src/kernel/core/forward.cpp` 另有一套**按名字推键**的机制
  · `kWrittenOperations` 把 `add → +` 之类写死
  · `kRuleKeyExceptions` 再列 8 条推不出键的例外（今天为 `:op/idx_arr` 的轴形式加第 9 条）
⇒ 同一个问题有两份真相；每加一个形态就要加一行例外（这次 `idx_arr` 三操作数就是），而声明侧的标签不在读回路径上
```

收敛方向（决策者定的，不是本卡再讨论）：
① 律**经算子记录找到**：声明上的标签（`#jvp(rule)` 等）或算子记录上的一个字段 —— 二选一，选之前报我
② 两张名字表（`kWrittenOperations`、`kRuleKeyExceptions`）**删掉**
③ **C++ 声明的内核算子也走同一条**（不许留"内建走名字、CML 走标签"的双轨）

做什么：
① 先把两份真相的**现状清点**成表：`kWrittenOperations` 的每一条（名字 → 键）、`kRuleKeyExceptions` 的每一条（uri → head/arity + 为什么推不出）、以及它们各自被谁读（`git grep` 出处）。表要能回答"删掉这一行，哪条路径会失去键"
② 给出"律经算子记录找到"的最小可行形状（声明侧标签 vs 算子记录字段），各写一段：怎么登记、怎么读回、C++ 内核算子怎么登记。**报我裁，不直接动**
③ 裁完再做：迁移 + 删两张表；每步在 `feat/trans`/`feat/parse`/`smoke`/`vjp-parity --strict` 上有读数

判据：
- ① 的清点表（逐行：名字/键/被谁读）
- ③ 之后：两张表 `git grep` = 0；`vjp-parity --json` 计数**不降**（`stale=0` 仍 PASS）；`feat/trans`/`feat/parse`/`smoke` 新增红 0；至少一条"只存在于例外表里"的形态（`idx_arr@3`）与一条"只靠 `kWrittenOperations` 推出来"的形态（`add → +`）各自仍有律可找
- 若有形态必须继续留例外 ⇒ 报我，并写明为什么它不能经算子记录找到

边界：不改求导语义、不改任何律的内容；不在截稿前动；排在 CC 之后；不推、不开枝。

## task-321 [B] in_progress

- revision: 2
- ownerId: 9a270fbb-cd10-42c7-8ea3-b5428fb8cf59
- blockedBy: -
- writeScopes: src/compile/src/gir/builder_call.cpp, src/compile/src/gct
- branch still present: -
- subject: The graph builder must ask the real overload resolution instead of resolving overloads a second time

**`D-1127-228`：`builder_call.cpp`（`ec790e568a` 合进来的 `+100 withParameterOfSelectedEntry`）在建图器里又做了一遍重载决议 —— 这是**第二份重载决议**，决议规则一改（精确档、转换代价、歧义判定）它不会跟着变。`D-1127-215` 批的是"实参定型后再问一次**既有的**决议"，不是另写一份。**

现状（决策者抽查原文）：`withParameterOfSelectedEntry` 从 `operatorOverloads_`、算子组、模板**三处收候选**，逐个拿 `assignableFrom` 比普通实参，再比 `with` 参数是否一致 ⇒ 自写的候选收集 + fits 循环。

做什么：
① **找到正式的重载决议**：调用最终会用的那**同一个函数**（`git grep` 出调用侧决议发生在哪、用的是哪个函数/入口；把 file:line 与函数名贴出来）
② 改成**调用它**、取它选中的那一个入口（拿到选中入口后只做"读它的 `with` 参数"这一件事，不再自己判 fits）
③ **删掉**自写的候选收集与 fits 循环（贴删除后的 `git diff --numstat`：净行数应显著为负）
④ **选不出唯一**时保持原来的诊断（贴"改前/改后同一程序同一诊断"的原文对照）—— 不许把歧义变成静默成功
⑤ 核**第三份实现**：`lane/foreach-infer @ 0c31cf4724` 与 `lane/rule-branch` 是否各写了一份同类逻辑（`git diff origin/integration...<枝>` 里搜 `assignableFrom` / 候选收集 / `with` 参数比对）⇒ 报"几条实现、各在哪、建议留哪一条"。**只报告，不在本卡删别人的实现**

判据：
- ① 正式决议函数的 file:line + 函数名
- ③ `git diff --numstat`（净删行）+ 改后 `git diff` 里 `assignableFrom` 出现在 `builder_call.cpp` 的次数（应为 0 或只剩注释）
- 改后：原来那批"结果仍开放的 lambda 从位置取参数"的用例仍绿（`feat/compile`/`feat/parse` 逐名与 `f01a8da73b` 比，新增红 0）
- ④ 歧义/无匹配各一例：诊断逐字相同（贴原文）
- ⑤ 第三份实现的核查结论（条数 + 位置 + 建议）
- `[provenance] tip <sha>` 每段读数都带

边界：不改决议规则本身（那是另议）；不动 `lane/foreach-infer` 的枝；不推、不开枝（开 `lane/call-resolve-fix` 从当前 integration 尖端）。

## task-332 [B] in_progress

- revision: 2
- ownerId: fdb3d860-bcd9-49ba-ab57-fc793cf66f92
- blockedBy: -
- writeScopes: scripts/hooks
- branch still present: -
- subject: A push that only carries documentation should not need a build record

**`D-1127-219` ② / `D-1127-236` 派给协调者这一格：**远端只进文档时（`internal/**`、`docs/**`、`AGENTS.md` 等非构建输入）不该触发重编，也不该因为没有构建记录而被拒。**（① 令牌池由决策者那边做，不在这张卡里；`host-tokens.sh` 不许碰 —— 已核过没有车道在改它。）**

今天的事实（今晚实测）：
```
· `docs/pitfalls @ 4016c4b125` 与 `docs/pitfalls2 @ 933a9df6f8` 都是**纯文档**，但要靠"前面那笔 `6bd8b5e281` 已有 camel-built 记录"才被钩子放行（`scripts/hooks/pre-push` 走第一父链、遇到第一笔有记录的放行）
· 若一次推送的工具里**没有任何**带记录的提交（例如刚清空、或第一个 arrival 就是文档 merge），钩子会要求一次构建 ⇒ 为一笔文档编 15 秒到 16 分钟
· `pitfalls.md` 里已记：`scripts/**` 不在 `BUILD_INFO_ROOTS`（`dead-citation` 那笔 +1/−1 未触发重编）—— 说明"哪些路径算构建输入"已经有一份清单，**这条要复用同一份清单，不新开第二份**
```

做什么：
① 先读 `scripts/hooks/pre-push` 与构建记录的产生方（`camel-built/<sha>` 由谁写、`BUILD_INFO_ROOTS` 在哪定义），说清今天"文档-only 的 arrival"为什么会走到"要记录"的分支
② 改：**当这次推送的提交区间（第一父链）里没有一个触及构建输入的提交时，允许放行而不要求构建记录**；判据必须复用**已有的那份构建输入清单**，不新建清单；仍需 `Lane-Reading: docs-only` 尾行（与今天规矩一致）
③ **安全阀**：区间里只要有一个文件在构建输入清单里 ⇒ 仍按今天的方式要求记录，**一行都不放宽**；"文档-only"判不出来时（例如清单读不到）⇒ 按"要记录"处理（失败的默认值必须偏向严格）

判据（先在 integration 尖端与最近一天的合并上**空跑**，闸门类改动必须空跑通过再算数）：
- 三组空跑读数：① 纯文档区间（今晚的 `docs/pitfalls2`）⇒ 放行、**不触发构建** ② 含构建输入的区间（`onnx-run` 那批）⇒ 仍要求记录 ③ 混合区间（文档 + 源码）⇒ 仍要求记录
- 空跑命令与原文（`git push --dry-run` 或钩子自带的自测入口），贴 exit code
- 陷阱：**不许**按"提交信息的 subject 里有没有 docs"这类文本判据；只看路径是否在构建输入清单里
- 若改的是钩子自身：贴 `git diff` 与被改的判据行；不改 `BUILD_INFO_ROOTS` 的内容（除非发现它缺项，另报）

边界：只动 `scripts/hooks/**` 与那份清单的**读取方式**；不碰 `host-tokens.sh`（决策者的活）；不改 `camel-remote.ps1` 的调度语义；不推、不开枝（新枝 `lane/docs-only-arrival` 从当前 integration 尖端，先 `ls-remote origin` 回读）。

## task-337 [C] in_progress

- revision: 2
- ownerId: 65fffd01-67f0-4ffd-ba10-5f3e7d13b0a8
- blockedBy: -
- writeScopes: src, test, docs
- branch still present: -
- subject: Rebase and re-verify the two old waiting lanes, editview-commit first and cc-blocktail second

按 `D-1127-244` ①：把两条老的待合车道在尖端上做成可合状态。

**A. `lane/editview-commit` @ `30d5845372`（ahead 8 / behind 210）排第一** —— 里面有 `Draft<F>` 与 C5 两件实质改动，`task-276` 已交回。
1) 换底到 `origin/integration` 当前尖端（先回读，回读为准；现在应是 `d51684cd4c`，但以你取时为准）
2) 换底后在尖端跑它碰过的计划（`task-276` 交回里点名的那几张；不确定就跑 `test/plans/feat/compile` 目录 + 它 diff 里碰到的 plan 文件）
3) 与尖端同批计划的红名单做差集：**零新增红才合**；有差集就停下报协调者判"预期变化 / 回归"
4) 注意：尖端当前有一条 `check-doc-links` 红（`src/stdlib/rulesets/jvp.cml:1018` 引用不存在的 `idxArrayResolver`），由作者单独一笔修；**它的存在不许算到这条车道的头上**，读数里要写清整笔 exit 码的原因

**B. `lane/cc-blocktail` @ `0286a8697e`（ahead 8 / behind 226）第二** —— 同样流程：换底 → 尖端跑它碰过的计划 → 零新增红才合。

**交回**：两条枝各自的"换底后 sha / 尖端 / 碰过的计划名单 / `[SUMMARY]` 原文 / 与尖端红名单的差集 / 判定（合 / 退回）"；合了报 integration 新 sha 与未合数。
**边界**：红枝不硬合；不推 develop；`BUILD` 与 push 走既有 `merge-batch.mjs` 流程。

## task-338 [B] in_progress

- revision: 2
- ownerId: 41063ea3-7175-4141-a440-2fbd61586af2
- blockedBy: -
- writeScopes: internal/reports
- branch still present: -
- subject: Judge the four stale lane branches by the four questions and hand back one table

按 `D-1127-244` ②：四条落后 100+ 的车道分支，按"落后分支四问"逐枝取证并给判定，**取证不动代码**。

**四问**：① 为什么没合（卡在谁手上：任务号 / 上次交回内容 / 是否有未决读数）② 还有什么价值（它的改动是否已被 integration 里别的东西覆盖：用 `git log --oneline <tip>..origin/integration -- <它碰过的文件>` 与 `git diff origin/integration..<枝> --stat` 判）③ 最快合法路径（换底 + 尖端跑碰过的计划 / 抽单笔 cherry-pick / 打存档标签）④ 要不要测（若合并则必须跑它碰过的计划；若不合并则写明"不需要测"的理由）。

**四条枝**：
- `lane/review-1127` @ `aeeef714c6`（ahead 2 / behind 298）
- `lane/comment-traces-a` @ `7b52508415`（ahead 3 / behind 298）
- `lane/resource-wordtable` @ `f9fe0ad7d6`（ahead 7 / behind 298）
- `lane/gauge-three-state` @ `4f97f19ae6`（ahead 1 / behind 287）

**产出（一张表，一行一枝）**：枝名 | 为什么没合（含依据：哪个提交、哪个任务、什么读数缺） | 它碰过的文件与"integration 里是否已有等价改动"的证据 | 判定（**挑着合** / **存档后删** / **红枝不动**） | 若合并：换底后 sha + 尖端跑的 plan + `[SUMMARY]`；若删除：要打的 archive 引用（`refs/archive/lane/<短名>@<sha>`）
**规则**：有价值的挑着合（可抽单笔 cherry-pick，但要说明为什么只挑那笔）；没价值的打存档标签后删；**红枝不硬合**；删枝命令只写出来、**由协调者执行**（你不动 refs）。
**禁止**：不改 `src/**` 语义、不改断言、不推 develop、不开新枝。

## task-339 [B] in_progress

- revision: 3
- ownerId: fdb3d860-bcd9-49ba-ab57-fc793cf66f92
- blockedBy: -
- writeScopes: src/stdlib/transforms/transpose
- branch still present: -
- subject: The general walk has to cross a control node: transpose BRCH/JOIN inside the arm walker, one code path for the loop body and the top level

**承 `task-325`（已完成，见其卡面"锚点"一节，那里有完整设计）；本卡只做"让通用走查认控制节点"。**

**裁定（`D-1127-243`，原文口径）**：机制与 `D-1127-231 ②` 对齐 —— "走查器只认 `Oper`、撞 `JOIN` 即否决"就是那条"分支的转置还不在通用走查里"。**修法是让通用走查认 `BRCH/JOIN`**（按非线性条件选臂 → 各臂分别转置 → `JOIN` 处汇合余切），**循环体与顶层分支用同一套**；**不要为循环另开"body 区不归走查器"的旁路**。条件区里的 `$done` 分支是非线性控制，它的选臂靠重算的条件，正好是这套逻辑的一个**实例**，不单写一支。**红线一条都不放宽。**

**落点（承 `task-325` 锚点）**
- 抽 `std::function<gc_node_ref_t(gc_node_ref_t brchRef, gc_node_ref_t ctIn, std::span<const gc_node_ref_t> stops)> transposeBranchInRegion;`（返回合并后的那一个余切，`tupleOf` 包装留在调用点）；顶层 `stops` 留顶层算 ⇒ 顶层逐位不变；臂内 `stops` = `runArm` 既有形参；前向引用照 `forwardInArm`（`walk.cpp:1180`）的既有缝
- 工作树 `D:\Projects\Camel-wt\console-res`，枝 `lane/transpose-fix` @ `9a50010041`（已提交、干净、临时物已清）
- 先读 `walk.cpp:2175-2320`（顶层 Join case）与 `:1795-1810`（`runArm` 起点）

**三笔分开，每笔"提交或回退"二选一，不许留半成品**
① 纯抽函数（顶层只调用一次）→ 读数须与改前逐名一致（`transpose_branch.*`、`vjp_loop.*` 全绿；`[SUMMARY] 218/209/8/1`）
② 接进 `runArm` 否决点之前（只处理 region 内的 BRCH/JOIN；用户分支仍走顶层规则）
③ 文案 cause 分离：保留 `State` 给真红线②；新增 `Control`，`why=the-body-holds-a-control-node-the-arm-walk-cannot-cross node=<ref> kind=<Join>`，**不叫 linear**

**判据**
- `thrice`/`quad`（`transpose_runs_a_loop_rounds_backwards.nvm`）打出 `TRANSPOSE … graph=… same=?`，即真的进到逆序循环
- 三条 `transpose_loop_escape.{names_the_value_one_read, one_value_read_twice_is_one_capture, two_values_of_two_kinds}` 由"线性值拒绝"改判：**若确属红线②仍必须拒且文案不变**；确属"走查穿不过控制节点"则改报新 cause
- 两条当前 **timeout** 的用例（`two_states_before_the_escape`、`second_state_of_the_same_loop`）**不许再靠超时收场**：要么进到计数、要么给逐字拒绝
- `0` 新增红、`timed out` 不增加；`vjp_loop.*`（含 fvm/jit/prl）与 `transpose_branch.*` 全绿
- 每段带 `[provenance] tip <sha>` 与 `[SUMMARY]` 原文

**边界**：不改断言、不动 golden（金标若因"多一次控制重跑"变，要写明设计后果）；不碰 `builder_control.cpp`；`cml_var_holding_a_lambda`（`task-329`）与本卡无关。

## task-342 [C] in_progress

- revision: 2
- ownerId: 38d13dae-687c-4548-a80f-842cec985a92
- blockedBy: -
- writeScopes: test/plans/feat/modules, test/cases/modules/onnx, test/plans/examples
- branch still present: -
- subject: Retire or rewrite the 31 export-request cases the thin-shell change made obsolete, each with its reason

**背景（合并位二分结论，`[provenance] tip f9a7ea8f83`）**：`a1a0fa03e0`「onnx: the stage form translates the program the command line hands it」删掉请求机制（`collectRequests`/`readRequest`/`exportEntry` 的 fallback）之后，`test/plans/feat/modules/onnx.plan.toml` 里 **30 条 `pass_export_*`** 仍按旧语义跑：用例程序里带 `export_model(...)` 调用 ⇒ 整程序被判 impure，原文：
```
TranslationRefused … impure operator 'onnx:export_model' cannot be exported (the program is translated as a whole:
its parameters are the model's inputs, its result the outputs; a program that does more than compute exports one of
its functions with onnx.export_model instead)
⇒ 文件没写 ⇒ ENOENT … pass_export_fold.onnx
```
另有 1 条 `examples.ml.export_onnx_translate` 同因。

**依据（不是新决定）**：`D-1127-102` 已定"阶段形式是薄壳 —— 给 `out` 就翻译那个函数并写文件、没给就拒绝，不在程序里找请求；`isRequest`/`collectRequests`/先跑请求循环那套整体删掉"；`D-1127-176` 那族断言"改新文字、逐条写明依据"。所以这 31 条**不是回归要修**，是**该随机制退役/改写**、只是计划文件没跟着退。

**做什么（逐条判，不许整族一刀切）**
1. `grep -n 'pass_export_' test/plans/feat/modules/onnx.plan.toml` 列出 30 条与 `examples.ml.export_onnx_translate` 的用例文件。
2. 每条二选一并写一行理由（写进提交信息，按用例名分组）：
   - **退役**：该用例测的就是"程序里找请求"这条路 ⇒ 从 plan 删条目；若用例文件本身只服务它，一并删（删文件要 `git rm`、并在提交信息写"测的是已删机制"）。
   - **改写成新形态**：该用例测的是"导出这个函数"这个能力 ⇒ 改成程序内 `model(f, ex)` → `save<out:…>` 的形态（参照 `model_save.cml` 已跑通的写法：命令行只 `["${case}"]`、默认 `std::nvm`、不挂导出遍），断言改成"文件存在、非空、首字节 `0x08`"这类**能判的**。
3. 至少保留**一条**改成新形态的（证明"能力仍在"，不是整族删光）；其余按"测已删机制"退役。
4. 跑 `test/plans/feat/modules/onnx.plan.toml` 与 `examples` 相应计划，贴 `[SUMMARY]` 原文；再跑一次 `-Plan test/plans -Tier fast` 的**相关子集**（onnx 目录 + examples 目录）做逐名比。

**判据**
- 这 31 条**全部**有归属：转绿（改写）或明确退役（有计划文件 diff + 理由）
- onnx 计划 + examples 计划：`fail` 数下降 31（除非有明确保留说明），且**不新增任何其他红**
- 改写的用例贴 stdout/文件字节证据；退役的用例贴"删了哪几行 plan、哪几个文件"
- 每段带 `[provenance] tip <sha>`

**边界**：复用现枝 `lane/onnx-run`（**闸门破线，不开新枝**）；不改 `src/**` 语义去凑绿（薄壳语义已定，不动）；不碰别人的计划目录；`docs/stdlib-reference.md` 的重生成由合并位做，不重复做。

## task-353 [B] in_progress

- revision: 3
- ownerId: b91f277b-dd5d-46fc-be53-447a63bf2822
- blockedBy: -
- writeScopes: -
- branch still present: -
- subject: A when-predicated generic pass used as a fallible value segfaults when applied

缺陷：把"`when` 谓词形式的泛型遍 + `F` 已被位置定下来 + 结果作为可失败值被绑定/应用"三者合起来会**段错误**。

**三元读数（`seat-merge-2` 已在同一二进制上做完，不用重跑）**
```
a) 去掉 when 的泛型遍当值取用：p2.cml `export func ident::<F>(f: F) => F! { return f }`；e1.cml `let g = f->p2::ident; println(g(2))`
   → EXIT=1，error[SemanticDiag::CalledFallibleValue]：This value has type '((x: int) => int pure)!' and it is fallible:
     calling it as a function leaves the error it may hold nowhere to be read. help: … take it apart first ('!!', '->' or 'match')  ⇒ **不崩**
b) 只取值不应用：e2.cml `let g = passes::optimize; println(1); return 0`
   → EXIT=1，error[SemanticDiag::GenericFunctionAsValue]：The generic function 'optimize' cannot be given its types here: … F cannot be determined  ⇒ **不崩**
c) 不给函数实参：`let g = passes::optimize; let h = g(2);` → EXIT=1，同 GenericFunctionAsValue（卡在取值处）  ⇒ **不崩**

崩的三条（同一二进制）：
d.cml  `let g = f->passes::optimize; println(g(2))`                       → EXIT=139（有 when、F 由 f 定下、作为可失败值取用）
f2.cml `let g: (x: int) => int = f->passes::optimize !! f; println(g(2))` → EXIT=139（显式类型 + `!!` 回退）
f1.cml `let g = (f->passes::optimize)!!;`                                 → EXIT=1，SyntaxDiag::UnexpectedToken（`!!` 是中缀）
```
⇒ 定性：**`when` 谓词形式的泛型遍，一旦 `F` 被位置定下来、且结果作为可失败值被绑定/应用，就段错误**；没有 `when` 的同形只报 `CalledFallibleValue`。

目标：定位到 `file:line`，修成"要么正确执行、要么明确诊断"。**不许**用空指针检查/关断言接住；不得放宽 `CalledFallibleValue` 或 `GenericFunctionAsValue` 这两条既有诊断。

判据（交回贴原文）：
1. 上面 `d.cml`/`f2.cml`/`f1.cml` 三个复现的 `EXIT` 与 stderr（修后）；
2. 定位到具体 `file:line`，说明"为什么是崩而不是诊断"（例如 `when` 谓词求值后类型/值槽位为空）；
3. 修后 `d.cml` 与 `f2.cml` 不再 139，且 a)/b)/c) 三条既有诊断**逐字不变**；
4. `2841/2819/19` 逐名不变；`probe/editview` 与 `probe/pass_boundary` 相关项对 `2854e6cec2` 逐名新增红 0；
5. `[provenance] tip <sha>` + `binary built`。

原始触发（论文探针，`8e29d45d1c`）：`camel prog.cml std::fvm` / `std::gir std::nop` / `passes::optimize std::fvm` 全部 EXIT=139、无输出。修好后 `seat-merge-2` 会重跑论文四样。

## task-354 [B] in_progress

- revision: 2
- ownerId: 38d13dae-687c-4548-a80f-842cec985a92
- blockedBy: -
- writeScopes: -
- branch still present: -
- subject: onnx::export_model says nothing when it refuses: the export fails silently and the graph reaches execution

缺陷（`lane/onnx-run @ 41a4718980`，完整体实测）：`onnx::export_model` **拒绝之后不产生任何诊断**，失败只表现为"图留到执行阶段"，运行期报一条与导出无关的错。

**现象原文（同 args、只有程序不同）**
```
最小体（`reshape<[6]>(x)`）：标准输出有 `onnx::export_model: wrote …`，verify 读到文件 ⇒ 遍消费了图 ✅
完整体（`let l = {…}` 捕获 + `forward<l>` + `with <l: Layer>` + 递归 `unroll<l>`）：858 B 用例
  [FAIL] pass_export_fold
  stderr 唯一一行：export_fold.cml:22:1: [Error]: No value was given for the parameter 'x' of 'main'.
                   The parameters of 'main' are the inputs of the program. To run it, give each one a value...
  ⇒ 无 `wrote`、无任何 `TranslationRefused` / Refusal 行
⇒ 差别精确落在"`let l` 捕获 + `forward<l>` 泛化捕获 + `unroll<l>` 递归"这三件事的组合上
```

**判据**
1. 一次跑里**要么有 `wrote`、要么有 Refusal**；两者都没有即为缺陷 —— 修后完整体那条必须出现**说清原因的 Refusal**（贴原文）；
2. **不许**靠"加一个 print"当修复：要找到拒绝点之后为什么没有诊断上报（哪个 `refuse(...)`/`Refusal` 被吞了、或走了一条不报告的分支），定位到 `file:line`；
3. 修后最小体行为**逐字不变**（`wrote` 行、verify 仍能读到文件）；
4. 含捕获/递归的 A 类条目（`export_fold`、`export_loop`、`export_slice_loop`、`export_train_step*`）**红且知道为什么**：交回里每条贴它的 Refusal 原文；
5. 不涉及捕获的条目（`export_var_local`、`export_float_array`、`export_grad_mean` 等）仍按 `task-342` 的配方推进，**不受本卡影响**；
6. `2841/2819/19` 逐名不变；对当前尖端逐名新增红 0；`[provenance] tip` + `binary built`。

**同类先例**（今晚两处"静默失败"）：`walk.cpp:1918` 的 `arm-join-entry` 守卫失败不返回理由；`arm-stop` 从未出现。判据都是"要么有产物、要么有理由"。

排位：排在 `task-342` 的"不涉及捕获那批"之后；做完再跑含捕获那批。

## task-355 [B] in_progress

- revision: 2
- ownerId: 65fffd01-67f0-4ffd-ba10-5f3e7d13b0a8
- blockedBy: -
- writeScopes: -
- branch still present: -
- subject: Rebase the parked timing lane (scalar-derivs, 103 behind) and say which of its six commits still stand

把 `lane/scalar-derivs` 换底到当前 integration 尖端，并核对换底后它的六笔是否仍成立。

现状（我核过）：
```
lane/scalar-derivs tip = 9a6a3dc02e（ahead 6、落后 103）
工作树 D:\Projects\Camel-wt\timeit-iter 占着这条枝，clean；**该树上有活会话**（node.exe/pwsh.exe 命令行点名 timeit-iter）⇒ 不要删枝、不要移除工作树
archive/scalar-derivs 标签指向同一 sha（保留）
```
要做：
1. 在 `D:\Projects\Camel-wt\timeit-iter` 里 `git fetch origin` 后换底到当前 `origin/integration` 尖端（**只接 integration 上来，不反向合**）；
2. 若出现冲突：能按"integration 侧更新"解的按其解，解不了就**停在冲突处、把冲突文件与双方意图写清报回来**，不要硬选一边；
3. 换底后跑它碰过的计划（至少它六笔 diff 覆盖的组；拿不准就用 `node scripts/test.js --changed`）；
4. 判据读数（缺一不可）：
   - `git -C <tree> rev-parse HEAD`、`git rev-list --count HEAD..origin/integration`（应为 0）、`git status --porcelain`（应为空）
   - 换底前后计划 `[SUMMARY]` 与**逐名红表**对照，新增红 0
   - 若某笔在换底后已失去意义（尖端上已被别的改动替代）⇒ 说清是哪一笔、为什么，**不要静默丢弃**
5. 交回：换底前后 tip、冲突处理记录（若有）、读数、以及"六笔是否仍全部成立"的逐笔判断。

## task-356 [A] in_progress

- revision: 2
- ownerId: f0a1ecde-d416-4b89-a7fe-ea6dbb579619
- blockedBy: -
- writeScopes: -
- branch still present: -
- subject: Clear the eight stale PENDING snippet entries left behind by C-1123-61 landing

`check-doc-snippets.mjs` 的快照里现在有 **8 条 PENDING 过期记录**，它们指向的 `C-1123-61`（`lane/op-overload-merge`）已经落地，所以这些记录本身就是过期数据。清理它们，**不改机制**。

读数（同一条命令、两个尖端、比集合；`cap-probe` 在 `3a0fceef56` 与基尖端 `0136257d15` 上各跑一次，问题集合逐条相同）：
```
node scripts/check-doc-snippets.mjs --default-roots --camel <build>/camel
  10 stale snippet problem(s) in 195 reader-facing document(s) (353 snippet(s) checked)，exit 1
构成：src/stdlib/onnx.cml:78 / :114（fn / m 未解析）2 条  ← **不在这张卡**（既有红、属 onnx 那族）
      8 条 PENDING 过期（"…now compiles, so the entry is stale: remove it from PENDING"），理由都指向 C-1123-61 已落地：
        docs/language/06_expressions.md:109     （及 en 一份）
        docs/language/06_expressions.md:718     （及 en 一份）
        docs/tutorial/05_arrays_and_loops.cn.md:123 （及 en 一份）
        docs/tutorial/05_arrays_and_loops.cn.md:157 （及 en 一份）
        docs/tutorial/tutorial.cn.md:307        （及 en 一份）
```
要做（严格按"生成的表合并后：只读检查 → 重生成 → 再只读检查"）：
1. **只读检查**：跑上面那条命令，把 8 条的原文与本卡对比逐条对上；
2. **确认前提**：这 8 条指向的能力确实在尖端上成立（`Range` 已有 map/filter/reduce/len；必要时用一条最小 `.cml` 命令行确认，再用同一条最小程序确认"删掉 PENDING 后该片段确实编得过"）；
3. **重生成**：用仓库既有的 regenerate 路径更新 PENDING 表（先 `git grep -n "PENDING" scripts/ test/ docs/` 找生成入口；**不许手改表格内容**，若确实是手写清单则逐条删除并说明）；
4. **再只读检查**：问题数应从 10 降到 2（仅剩 onnx 两条），exit 仍 1（那两条不归你）；
5. 交回：前后两次 `[SUMMARY]` 行与问题清单原文、重生成用的命令、`git diff --stat`、以及"onnx 两条仍在"的确认。

约束：只动文档与生成物；**不动 `check-doc-snippets.mjs` 的机制**（那属决策者的元层）；不碰 `src/**`；`docs.snippets_compile` 计划条的断言若因此需要调整，先报我不许自己改。

## task-357 [B] in_progress

- revision: 2
- ownerId: 65fffd01-67f0-4ffd-ba10-5f3e7d13b0a8
- blockedBy: -
- writeScopes: -
- branch still present: -
- subject: Decide two parked lanes behind 119 commits: rebase them or archive them

两条落后 >100 笔的停着车道要换底或判删。按插件点名（落后笔数为采样时刻，自己 `git fetch` 后以 `git rev-list --count HEAD..origin/integration` 为准）：

| 分支 | 落后 | 现在有没有人做 |
|---|---|---|
| `lane/foreach-infer` | 119 | 无人（停着） |
| `lane/jvp-manual` | 119 | 无人（停着） |

要做（逐条，判据相同）：
1. 先 `git fetch origin`，用 `git log --oneline origin/integration..lane/<n>` 看它到底带了什么（是真代码还是探针/日志）；
2. **有真代码** ⇒ 在该分支的工作树里换底到当前 `origin/integration`（只接 integration 上来，不反向合）；冲突解不了就停在冲突处、把冲突文件与双方意图写清报回来，不许硬选一边；
3. **只有探针/日志/已被尖端替代** ⇒ 说清理由，我按规矩打 `archive/<n>` 标签后删 `lane/` 分支（活不会丢）；
4. 换底后读数：`git rev-parse HEAD`、`git rev-list --count HEAD..origin/integration`（应为 0）、`git status --porcelain`（应为空）、它碰过的计划换底前后 `[SUMMARY]` + 逐名红表、新增红 0；
5. 交回：逐条判断（换底／存档删除）、理由、读数。**工作树被活会话占着就不许删枝、不许移除工作树**。

## task-359 [C] in_progress

- revision: 2
- ownerId: 38d13dae-687c-4548-a80f-842cec985a92
- blockedBy: -
- writeScopes: -
- branch still present: -
- subject: Fix the two uncompilable onnx @examples (fn and m are undefined), so the library has zero

`src/stdlib/onnx.cml:78/:114` 两条 `@example` 编不过，决策者 `D-1127-267` 要求**修掉、不留作既有红**（库示例标准 = 0 条编不过，`D-1127-193` 起就是这条）。

读数（`node scripts/check-doc-snippets.mjs --default-roots --camel <build>/camel`，尖端 `5c60cc61bd` 附近）：
```
2 of the standard library's 743 @example(s) do not compile, 38 exempted
  src/stdlib/onnx.cml:78    UnresolvedReference: fn
  src/stdlib/onnx.cml:114   UnresolvedReference: m
```
性质：这两条示例是 C7 加 `model` / `save` / `run` 时写的，`fn` / `m` 从未定义。

要做：
1. 读这两处示例想演示什么（`model` 形状？`save` 路径？`run` 调用？），按**现行签名**补上 `fn` / `m` 的定义，或改成**单表达式能编**的写法 —— 两种都行，选能体现原演示意图的那种；
2. 只改这两处示例（必要时同文件邻近注释），**不改 `onnx::` 的签名、不改变行为**；不动 `check-doc-snippets.mjs` 的判据；
3. 读数：`check-doc-snippets.mjs --default-roots --camel <build>/camel` ⇒ **0 条问题**（另一张卡清 8 条过期 PENDING，两卡合计到 0）；被检 `@example` 计数不能掉（743 至少不变）；`docs.snippets_compile` 计划条转绿；
4. 交回：两条改动前后原文、`[SUMMARY]` 行、`git diff --stat`；若发现"补定义"会让示例偏离原本要演示的东西，说清并给出替代写法。

## task-360 [B] in_progress

- revision: 2
- ownerId: 2fe88d5f-416a-4fdd-ba0d-1c6fcb622653
- blockedBy: -
- writeScopes: -
- branch still present: -
- subject: Figure 1 second reading: inc(x) stays a call until inline, then cse merges it and algebra folds 3+4

`D-1127-269`：论文 Figure 1 换例子，量法与 `internal/reports/2026-11-27-figure1-cse-algebra.md` 相同（`std::gir` 原文 + `cmp`），**最高优先级**。

程序（仓库外，例如 `/tmp/paper-1127-269/`）：
```caml
func inc(x: int) => int { return x + 1 }
func f(x: int) => int { return inc(x) * 3 + (x + 1) * 4 }
func main() => int sync { println(f(2)); return 0 }
```
先确认 `camel fig.cml std::fvm` 打印 `21`、EXIT=0。

要四样读数，每样贴 `std::gir` 原文 + 与其他样的 `cmp` 结果：

① **流水线前**：`camel fig.cml std::gir std::nop`
   - `inc(x)` 是不是**一个调用节点**（Call），与 `x + 1` 那个节点**不同** ⇒ 证明"构图不内联"；把这两个节点各自的名字/编号点出来

② **不内联时**：`camel fig.cml opt::cse std::gir std::nop` 与 `camel fig.cml opt::cse opt::algebra std::gir std::nop`
   - 是否**什么都合不了**（与 ① `cmp` 逐字节相同）、**algebra 也不开火**

③ **内联之后**：`camel fig.cml std::cxx::inline std::gir std::nop`、`camel fig.cml std::cxx::inline opt::cse std::gir std::nop`、`camel fig.cml std::cxx::inline opt::cse opt::algebra std::gir std::nop`
   - **每一步之后的图各一份**；最后是否 `x → (+1) → (*7)`
   - 顺带 `camel fig.cml std::cxx::inline std::cxx::cse std::cxx::algebra std::gir std::nop`，与上一条 **`cmp`**（两条都应在 x→(+1)→(*7)；相同就写 IDENTICAL，不同就贴差异）

④ 读数页**另起一页**写在 `internal/reports/` 下（例如 `2026-11-27-figure1-inline.md`），包含：环境两行、四组原文、`cmp` 结论、以及一句"这张图说明了什么"。

约束：全程命令行流水线（不碰 `passes::optimize` 崩溃路径）；不写 `src/**`、不推分支；读数必须带 `[provenance] tip` + `binary built`。

## task-367 [C] in_progress

- revision: 2
- ownerId: fdb3d860-bcd9-49ba-ab57-fc793cf66f92
- blockedBy: -
- writeScopes: src/kernel/execute, src/tools/camel-cli, test/plans
- branch still present: -
- subject: CC 第二段格 5：`std::run` 的默认后端换成 `std::fvm`（B 形态：先量后迁移）

决策者 `D-1128-15` 补格 + 车道现场读数：`std::run` 在 `origin/integration` 尖端**不存在**（`git grep -l 'std::run'` 只命中 docs/ 与 internal/），实现里只有旧名字 `std::default` ⇒ 计划页 `internal/plans/2026-11-27-std-run.cn.md` 第 1–3 项（引入 `std::run`、fallback 改它、删 `std::default`）都还没做。

本卡只做**第 4 项的最小形态（B）**，别名迁移（A）另开卡：
1. `src/kernel/execute/pass.cpp:117` 的 `{"std::default", "std::nvm"}` 默认后端改成 `std::fvm`；**不改名、不删 `std::default`、不引入 `std::run`、不碰 docs**。
2. 改后跑整层快层一次，红表按两类分：类 1 = fvm 与 nvm 答案不同**且**用例测参考语义（真缺陷，逐名 + 两边输出）；类 2 = 用例测的是 nvm 写法（应显式写 `std::nvm`，逐名）。
3. 对 `D:\Projects\Camel-wt\coord\internal\reports\2026-11-28-promotion-26-reds.tsv`（149 名，绝对路径读、别复制进树）逐名比：**甲（新增红）必须 0**，乙/丙照报。
4. 三个**显式**后端（`std::nvm`/`std::fvm`/`std::jit`）各一条用例仍绿。

判据：上述四段的原文 + `[provenance] tip` + `binary built`；改前先 `git rebase origin/integration`（枝 `lane/std-run`）。

边界：不改语义凑绿；不碰冻结目录；不推远端；一次一条 run。写作用域 `src/kernel/execute`、`src/tools/camel-cli`、`test/plans`。

## task-371 [C] in_progress

- revision: 2
- ownerId: 3926ebe5-27c0-43df-9470-8154ae37e9b0
- blockedBy: -
- writeScopes: src/kernel/core, src/stdlib/transforms, src/stdlib/autodiff, test/cases, test/plans
- branch still present: -
- subject: 求导正确性（实现）：离散值的切空间就是它自己 ⇒ jvp 给同型零，不许拒绝

`task-370` 的判读（`cap-probe`）定位出一条**真缺陷**：设计原则 `docs/design-principles.cn.md:720`（§9.9）说"数字与布尔**有**切空间，就是它自己的类型（离散值的梯度是同形状同元素类型的零）"，但实现两处都答"没有"：
- `src/kernel/core/tangent_space.cpp:107-111`：`isDiscrete` ⇒ `return {}`（注释还自称遵循 9.9）
- `src/kernel/core/type/typecall.cpp:48-56,80`：离散 ⇒ 空元组

结果：`jvp` 对 `(x: float) => (float, int)`、`() => int`、`(float, int[2])` 三种签名**报错拒绝**（原文：`jvp takes a function whose result has a tangent space, and this one's result is a (float, int), which has none`），而它们按原则都该有切空间。

**要做（同型零已经写好，只是只装在前向半边的反面）**：
1. `tangent_space.cpp:107-111` 的 `isDiscrete` 分支从"没有切空间"改成 `{Self, primal}`（离散值的切空间 = 它自己的类型）。
2. `src/stdlib/transforms/jvp.cpp:896-910` 现在把 `tangentPorts` 设 `kInvalidNodeRef`、类型给 `emptyTupleType()` ⇒ 换成**反向半边已经在用的同一个零**：`src/stdlib/autodiff/pullback.cpp:2205-2221 discreteZeroSlot`（Int32/Int64→0、Bool→false）与 `:2242-2250 addZeroTangent`。**一处实现、两个半边共用**，不许复制第二份。
3. 上面三个签名用例（探针在 `D:\Temp\cap370\`，`cap-probe` 手上有）改成**能跑且给同型零**：`(float, int)` 的 jvp 结果对 int 分量给 `0`、对 float 分量给真实切线；判据是**真退出码 0 + stdout 逐值**。

**判据（缺一条不算）**：
① 三条签名用例改前"报错拒绝"→ 改后"退出 0 且数值同型零"（贴两侧原文）
② `discrete_int_node` / `discrete_bool_node` 仍绿（`15.0 / 6.0 / 6.0 / 2.0`）
③ `node scripts/vjp-parity.mjs --strict` 仍 **exit 0**、`0 new`、`stale=0`
④ `feat/modules/autodiff`、`feat/opt`、`feat/linear` 相关计划新增红 0；`[provenance] tip` + `binary built`
⑤ 若改后从 `no-tangent 步覆盖 8` 桶里掉出条目（`ge/gt/le/lt/numel/shape/strict_eq/strict_neq`），贴出来并说明为什么合法

**边界**：不动冻结目录里除这两处外的实现；不改 `vjp-parity` 的判据（元层）；不开新枝（闸门 18 条，可开 1 条：`lane/discrete-tangent`）；一次一条 run。写作用域 `src/kernel/core`、`src/stdlib/transforms`、`src/stdlib/autodiff`、`test/cases`、`test/plans`。

## task-374 [B] in_progress

- revision: 5
- ownerId: 41063ea3-7175-4141-a440-2fbd61586af2
- blockedBy: -
- writeScopes: src/stdlib/graph.cml, src/stdlib/graph, src/compile/src/gct, test/cases, test/plans
- branch still present: -
- subject: edit/view 大三件：重落 `Draft<F>`、降级按 URI 引用、删 `commit_of`（+ 嵌套四条用例从存档标签取出收进 feat）

`D-1128-21` 抽查 `blockroot` 的后续；**`D-1128-24` 更正了其中两处判断**，以更正后为准。

**① 更正：`graph_of` 不是停止条件**。`builder_expr.cpp` 里 `hasRootParam = !isEdit && …`，`:285` 的 `graph_of` **只在 view 发射**（view 的根是只读图，合设计）；edit 的 `d` 在 `:228-230` 由 `draftNameNode` 绑到 `open(f)`，**就是草稿根图** ⇒ "`d` 绑草稿"成立。**那条读数照样取一次贴上**（`open` → `edit` 改 → 原函数未变、`commit` 后新函数有改动）。

**② 真正的口子（`D-1128-24` 定的判据）**：降级里引用 `open`/`commit`/`graph_of` 时**按算子身份（URI）造**，不要按 `"graph::名字"` 这个**限定名**——代码注释自己承认：用户遮蔽 `graph` 模块会让降级跟着跑到用户的模块。`D-1127-275` 也定了这几个只由降级按 URI 引用。⇒ **判据改为**：`git grep -n '"graph::\(open\|commit\|graph_of\|commit_of\)"' src/compile` 在降级路径里为 **0**，改为按 URI/算子 id 造（`graph_of` 在 view 里按名字用它是对的，**不许动**）。

**③ 照着卡做（顺序不变）**：
1. 修"原生类型注册与算子登记表初始化先后"（`Draft<F>` 上次撤回的根因）：给"改前次序 / 改后次序"的读数，并证明 `Draft<F>` 能声明。
2. 重落 `Draft<F>`：`open(f)` 返 `Draft<F>`；`edit` 的 `d: Draft<F>` 绑草稿根图（`:228-230` 的 `draftNameNode` 就是现状证据）；`commit(d: Draft<F>) => F` 自推 `F`。
3. 删 `commit_of`（`:231` 发射点 + 降级路径），降级改调 `commit(草稿)`；按 ② 把限定名改 URI。

**④ 嵌套四条用例（`D-1128-44`，2026-11-28 追加）**：blocks-as-scopes 计划（`internal/plans/2026-11-27-blocks-as-scopes.cn.md:33`）要的"嵌套四条"**已有现成底稿**，不用重写 —— 它们在存档标签 **`archive/lane-blocks-nesting-2638cbac59`** 上（原 `lane/blocks-nesting`，2 笔探针、179 行、零 src 改动）：
```
test/cases/probe/editview_b/edit_wraps_edit.cml            edit 套 edit
test/cases/probe/editview_b/edit_wraps_view.cml            edit 套 view
test/cases/probe/editview_b/inner_reads_outer_handle.cml   内层读外层句柄
test/cases/probe/editview_b/inner_hands_node_to_outer.cml  内层把节点交给外层（应报类型错）
test/plans/probe/blocks_nesting.plan.toml                  这四条的旧计划
```
做法：`git show archive/lane-blocks-nesting-2638cbac59:<path>` 取出 → **按 `Draft<F>` 落地后的新模型改期望**（旧期望是 `Draft<F>` 之前录的）→ 收进 `test/plans/feat/` 下（新建 `feat/.../blocks_nesting.plan.toml` 或并入相邻计划，按目录规则判）→ 逐条跑出原文、逐条写 `verify`。**不许整文件照搬旧期望**。

**新增证据（`task-373` 这轮跑的，卡 `internal/collab/task-blockroot-handover.md dbd05e2fb6`，工作区留三处未提交改动）**：
```
把 export func commit_of 改成 func commit_of 后，probe.editview = 21 / 14 / 6：
  [PASS] editview.commit_of_user_visible        ← 用户直写被拒，成立
  六条 edit_* 同因失败：Reference 'graph::commit_of' is declared as imported but is not exported
⇒ "不导出"不能单独落，必须与"降级改调 commit(草稿)"同一笔
```
工作区三处：`src/stdlib/graph.cml`（`export`→`func`）、`test/plans/probe/editview.plan.toml`（+12/−1 新条目 `editview.commit_of_user_visible`）、`test/cases/probe/editview/commit_of_user_visible.cml`（未跟踪）。

**判据（缺一条不算）**：① 修次序读数；② 最小用例读数（`d` 绑草稿、原函数未变、commit 后新函数变）；③ `git grep -n 'commit_of'` 收敛（发射点 0）；④ ② 的 URI 判据；⑤ `probe.editview` 六条 `edit_*` 绿、`feat/**` 相关计划新增红 0（同尖端、149 名对照）；⑥ **嵌套四条进 `test/plans/feat` 并逐条有原文读数**；⑦ `[provenance] tip` + `binary built` + `numstat`。

**边界**：复用 `lane/editview-commit`（不开新枝；`lane/blockroot` 已退役）；不推远端；不动冻结目录；一次一条 run；上下文过半先写交接卡。写作用域 `src/stdlib/graph.cml`、`src/stdlib/graph`、`src/compile/src/gct`、`test/cases`、`test/plans`。

## task-376 [B] in_progress

- revision: 3
- ownerId: 65fffd01-67f0-4ffd-ba10-5f3e7d13b0a8
- blockedBy: -
- writeScopes: docs
- branch still present: -
- subject: `docs.snippets_compile` 从 1 涨到 10：先判是编译器新红还是文档债

**先判它是"文档债"还是"编译器新红"；两条读数已把天平压在后者。本卡的前置阶段（判因）未完成前，不许改任何文档。**

**已核到的现场事实（`lane-parked-rebase` 交回）**：
- `docs.snippets_compile` **不在** `promotion-26-reds.tsv`（149 名，`9c6f270c87`）里 ⇒ 对那张表是**新红**；
- 旧基线 `internal/archive/red-baseline.cn.md` 记这条以前是"已知 **1** 条"（`04_execution_model.md` / `tutorial.cn.md` 写捕获的 `var`），现在 **10** 条 ⇒ **涨了 9 条**，是"最近才红"的旁证；
- `docs/` 的 md 里 `git grep 'func('` = **0 命中** ⇒ 那 10 条的源码**不在 md 正文**，须先跑用例拿 stale 名单再反查来源。
- 它是 **slow 层**用例，挂在 `test/plans/feat/docs_links.plan.toml` 里（`check-doc-snippets`），`-Tier fast` **从不跑它**；必须**指名计划文件**：
```
internal\tools\camel-remote.ps1 -Path <树> -Plan test/plans/feat/docs_links.plan.toml -Jobs 1 -SlotWaitSeconds 1800 -NoGpuWatch
```
输出里 `check-doc-snippets: N stale` 与逐条 `stale …` 行就是清单。

**候选因（决策者 `D-1128-25` 的线索）**：`foreach_lambda`×4 与这 10 条可能同一件事——都在 lambda 形参类型推断上，而 01:54 合入的 call-resolve-fix `cb878a817`（`withParameterOfSelectedEntry` → `resolveGroupedCall`）正改这条推断。合并位正在测 `cb878a817^` vs `cb878a817`。

**分支判定**：
- **落在 `cb878a817`** ⇒ 编译器缺陷，**文档一个字都别改**；本卡改成"修好后复核 `check-doc-snippets: 0 stale`"，并附修前/修后 `[SUMMARY]`。
- **两点都红** ⇒ 文档债：按三分法**教写法迁**（补形参类型或改成不用 lambda 的等价写法）、**史料留**（带出处/日期的旧写法）、**判据本体留**（诊断/规则页正举这个错法的例子）；中英各一份一起迁。

**判据**：① stale 名单逐条（文件 / 片段位置用符号或小标题、**不写行号** / 原文 / 诊断原文）；② 改前改后 `[SUMMARY]` 与 stale 计数；③ `docs_links` 不新增红；④ 每条"原文→新文→为什么"；⑤ `numstat` + `[provenance] tip` + `binary built`。

**分寸**：只改 `docs/`；不碰 `src/`、不改运行器、不加 `known_fail`、不放宽判据；提交走 `D:\Projects\Camel-wt\docs` 树推 integration（推前核 `origin/integration..HEAD` 只有文档提交）；**不开新枝**。

## task-379 [B] in_progress

- revision: 5
- ownerId: 9a270fbb-cd10-42c7-8ea3-b5428fb8cf59
- blockedBy: -
- writeScopes: src/compile/src/gir
- branch still present: -
- subject: `task-321` 未完成部分：一次调用只有一个候选集（group 与内建层声明合在一处）—— 等一格新会话

**这是 `task-321` 的未完成部分，不是新活**（决策者 `D-1128-26` 明确）。**现状：等一格空出来的新会话**（`lane-kinds-oper` 上下文已到零、如实拒接；开发位 8/8 满 + 并发上限 16 已到，等一条车道自然交回再派）。

**设计缺口（一句话）**：**一次调用有两个候选集** —— 正式决议 `resolveGroupedCall` 只问 `group`；而内建层同名声明的可接受入口（例：`Range` 上的 `foreach`）放在 `operatorOverloads_` 的 `graphs/templates` 里，**不在 group 里**。于是 `with` 参数取型若只问 group 就会 `chosen=none` → 没有 `with` 类型 → `LambdaParameterWithoutType`。

**证据（`lane-enter-shape` 的探针，`D-1128-26` 采纳）**：`range_form.cml` 上 `set=1 group=1 norm=1 with=0` → `chosen=none`；退回自写候选挑选后 5 条红全绿、`docs.snippets_compile` PASS。

**起手四句（上一格交接，省掉重新摸索）**
1. **只读第一站**：`git grep -n "operatorOverloads_" -- src/compile/src` 找 `graphs`/`templates` 的写入与读取；`git grep -n "takeCallResolutionInputs\|selectOverloadFor\|resolveGroupedCall" -- src/compile/src` 贴出**两处查询点**与**自写挑选的调用点**（引用符号，不写行号）。
2. **树**：`kinds-oper` 上有 `task-410` 的三处未提交改动（`base.h`/`fastvm.cpp`/`nodevm.cpp`）**不许碰**；`op-names` 归 `oper-shape-guard`；`value-ports` 归 `facts-version-key`；`mm-capacity`（`lane/loop-tape-values`）已交回可让出。开工前一律 `git status --porcelain` 必须空。
3. **判据口径是 70 表 142 名**（卡里原有那张 `promotion-26` 的 149 名已旧）：`newestRedTable` 现指 `2026-11-28-promotion-70-reds.tsv`。
4. 写文件只用**绝对路径**；主检出 `D:\Projects\Camel` 归负责人，不碰；不推远端。

**要做**：把两处**合到同一处查询接口**，正式决议与 `with` 取型**都只问它**；然后**删掉**那次退回的自写候选挑选（`builder_call.cpp` 里 `takeCallResolutionInputs` 一带与 `selectOverloadFor` 那份重生版）。

**判据（缺一条不算）**
① 单一入口的探针读数（`candidates=2 sources=group+builtin` 一类原文）；
② 删掉自写挑选后：`probe.foreach_lambda`、`probe.foreach_lambda_family`、`feat/docs_links`（`docs.snippets_compile`）三处仍绿 —— `D-1128-25` 修好的 5 条不能因这次收敛再红；
③ `feat/compile`、`feat/modules` 对 **70 表 142 名**新增红 0；
④ 正式决议路径**只发生一次选择**（贴两段源码定位，引用符号不写行号）；
⑤ `numstat` + `[provenance] tip + binary built`。

**边界**：不动冻结目录；不改语义凑绿；不推远端；一次一条 run；上下文过半先写交接卡。

## task-383 [C] in_progress

- revision: 12
- ownerId: b91f277b-dd5d-46fc-be53-447a63bf2822
- blockedBy: -
- writeScopes: src/stdlib/onnx, src/stdlib/autodiff, src/stdlib/rulesets
- branch still present: -
- subject: 收集循环的反向：把携带数组上的 `:struct/append_arr` 降成 ONNX 序列（SequenceInsert/SequenceAt）或动态长度 Concat

**方向（2026-11-28，决策者 `D-1128-39` 推翻"无解"结论）**：ONNX `Loop` **可以携带 sequence 类型**（`SequenceEmpty` / `SequenceInsert` / `SequenceAt` / `ConcatFromSequence`，opset 11 起），也可以携带**长度逐轮变化的张量 + `Concat` 追加**；"scan 输出形状固定"**只约束 scan 输出，不约束携带量**。原则原文 `docs/design-principles.cn.md:723`：*"带循环的梯度的 ONNX 导出另作一项：残差是值，导出时映射为 `Loop` 的 scan 输出与反向 `Loop`（必要时用 ONNX 的序列类型容纳参差的嵌套循环）"*。

**已定读数（勿重验，`lane-block-hash`，同一次 `BUILD_EXIT=0` + 运行，`binary built 05:20:02`）**
```
[t383p] residual[0] type=float[] users=#15(:struct/append_arr[22],ty=float[]) #42(-,ty=(大元组))
[t383p] residual[1] type=float   users=#18(:op/add_d[158]) #15(:struct/append_arr[22]) #20(-) #42(-)
[t383p] residual[2] type=float[] users=#20(-,ty=(float[], int, float, float)) #42(-)
[t383p] residual[3..4] float；residual[5] (float)=>(float[4],float[4]) pure；residual[6] (float[4])=>(float[4,4],) pure
[t383p] existingCollections=1 r=7 tapeSlots=7 existingSlots=1 states=3 ⇒ 1+7=8=scans
```
`residual[0]`（累积数组）被 `:struct/append_arr` 当**第一个操作数**消费（反向 body 每轮把本轮贡献 append 进上一轮数组），`residual[2]` 无算子消费者。

**要做的（分两段）**
1. **过渡（先落，小改）**：拒绝诊断改成 `this exporter does not yet lower a collecting loop's reverse into ONNX sequences` —— **是"还不会"，不是"做不到"**；同一命令仍 exit 1。
2. **正活（降级本体）**：循环体里对**携带数组**的 `:struct/append_arr` 降成对**携带 sequence** 的 `SequenceInsert`（或对**动态长度携带张量**的 `Concat`）；**读它的地方**用 `SequenceAt` / `ConcatFromSequence`。

**判据**：① 过渡诊断原文（含"does not yet lower … into ONNX sequences"）；② 降级后同一命令 **exit 0 且产出 `.onnx`**（路径 + 大小）；③ **ORT 与 `std::nvm` 逐值相同**（真正的验收）；④ `[scan]` 逐路读数（`scans=8 / carried=2 / states=3` 或降级后新表）；⑤ 相邻计划对**基线 `internal/reports/2026-11-28-promotion-26-reds.tsv`** 新增红 0；⑥ `numstat` + `[provenance] tip` + `BUILD_EXIT=0` 与 `binary built` 同一次运行。

**边界**：不改语义凑绿；不实现"恒等 lowering"；探针与 `cherry-pick -n 616f65b436` 跑完还原；不开新枝名（用 `lane/loop-tape-values`）；换底到当前尖端；过渡诊断 30 分钟内交，降级本体 2 小时时间盒，到点写卡停。

## task-385 [C] in_progress

- revision: 3
- ownerId: fdb3d860-bcd9-49ba-ab57-fc793cf66f92
- blockedBy: -
- writeScopes: src/kernel, test/plans/feat/para
- branch still present: -
- subject: 并行调度器 `frame.h(71) Frame::codeAt` 的 index!=0 崩溃（D-1127-142）：高负载下偶发，修好后删 `fault_deep.prl_off` 的 flaky 字段

**来源**：决策者 `D-1128-36` 第③条 —— `promotion-66` 若只剩 `fault_deep.prl_off` 则放行（计划里自证的 flaky），但**这条崩溃不能一直挂着**：名额一空就排一格专修，**排在 C7（`task-368`）之后**。

**缺陷原文（promo65 复跑抓到的）**
```
Camel Invariant Violation: Location ../src/kernel/include/camel/core/context/frame.h(71)
  Frame::codeAt  Guarantee index != 0
  Reading: Data index is invalid.
⇒ SIGABRT (rc=134)，并行调度器偶发崩溃
```
**已有的证据（不要重验）**
- `test/plans/feat/para/handoff.plan.toml` 的 `fault_deep.prl_off` 条目里 `flaky = "并行调度器的偶发崩溃（internal/backlog.md#D-1127-142）；四次里两绿两崩；该崩溃修掉就删本字段"`，注释原文 *The crash this entry sometimes dies of is the parallel scheduler's…*；
- **同一棵树、同一 tip `cd4c77534c` 两次结论相反**（load 22.29 PASS / load 25.35 first+re-run 两次 SIGABRT）⇒ 与负载相关、与哪一笔无关；
- 二分区间最后只剩 3 笔、全是 `docs/backlog`、无一碰 `src/`。

**要做的**：在并行调度器里定位 `frame.h(71) Frame::codeAt` 的 `index != 0` 保证被违反的那条路径（帧索引在读一个已被回收/被另一并行任务改写的帧），修到 **`fault_deep.prl_off` 在高负载下连续多次不复现崩溃**；修好后把计划条目里的 `flaky` 字段删掉（那是"修掉就删"的约定）。

**判据**：① 崩溃复现读数（`frame.h(71)` 原文 + rc）与修后**同一高负载条件下连续 ≥5 次**跑 `fault_deep.prl_off` 全 PASS（用 `-Jobs 2` 与高 `--jobs` 各来一组）；② 计划条目的 `flaky` 字段删除，`handoff.plan.toml` 同步；③ 相邻计划对**基线 `internal/reports/2026-11-28-promotion-26-reds.tsv`** 新增红 0；④ `numstat` + `[provenance] tip` + `BUILD_EXIT=0` 与 `binary built` 同一次运行。

**排期**：**C7（`task-368`）之后**，名额空出时开；用已有枝名（闸门 22），不开新枝。

## task-389 [C] in_progress

- revision: 3
- ownerId: 65fffd01-67f0-4ffd-ba10-5f3e7d13b0a8
- blockedBy: -
- writeScopes: src/compile/src/gct, src/compile/src/gir, src/stdlib/graph.cml, src/stdlib/graph
- branch still present: -
- subject: edit 块的提交要在 `attempt(closure)()` 新模型上重做（"类型有了、提交语义还没有"，6 条甲即验收清单）

**交接卡（先读这张）**：`internal/collab/task-389-edit-block-handover.md`（`lane/editview-commit` 枝上 `7e87b7b9d6`，91 行，七节）。第一行标题即结论：**"类型有了、提交语义还没有"**。

**枝的现状（2026-11-28 06:01）**：`lane/editview-commit @ ce14a0e31a`，8 笔原位（未删、未推、未再 rebase），`status` 空，`ahead 8 / behind 0`（换底到 `2df5a3d156` 时的状态；**integration 随后又前进，起活时从最新尖端重新对表**）。

**为什么不可合**：集成侧已把 `edit` 块的值改成 **`attempt(closure)()`** 模型（`src/compile/src/gct/builder_expr.cpp:267/295-300`：`*transform << tree_->makeDRef(camel::execute::kFaultIsolationName) << funcNode;`）。换底时按三条判词 skip 两笔、取集成侧一处：
```
a9f38f7fb2  src/compile/src/gct/builder_expr.cpp ⇒ skip（集成侧 attempt(closure)() 模型取代手造 graph:commit + setBlockHeadModule）
67133faaf3  test/cases/probe/editview/{body_fault_keeps_function,body_return}.cml ⇒ 取集成侧（注释原文："The body was rewritten for the block's new reading: `d` is the draft's root, so the body no longer calls it as a function"）
515a74cca0  src/stdlib/opt.cml ⇒ skip（等价补丁已在 opt.cml:192 / :246 的 `return commit(d)`）
```
⇒ 余下 8 笔只带来**类型/句柄/文档/诊断**这一侧，**没有一笔补上 GCT 侧的提交语义**。

**读数（同一次运行，`[provenance] tip ce14a0e31a`）**
```
枝   probe/editview            20 / 13 / 7        尖端 20 / 19 / 1
枝   probe/editview_b           3 /  1 / 2        尖端  3 /  1 / 2（同名 escapes_accepted、draft_handle_leaves ⇒ 0 新增）
枝   probe/editview_draft_type  3 /  3 / 0        尖端：**该计划文件不存在**（本枝新增）
```
**6 条甲（就是本卡的验收清单，逐名）**：`editview.edit_value_is_the_function`、`editview.edit_value_is_not_the_body.nvm`、`editview.edit_value_is_not_the_body_twin.nvm`、`editview.body_fault_keeps_function.nvm`、`editview.body_return.nvm`、`editview.head_evaluated_once.nvm`。

**要做的**
1. 读集成侧 `attempt(closure)()` 模型与 `fault_isolation.cpp` 的 transform，把它当**唯一模型**；
2. 在这 8 笔之上**重新表达** edit 块提交：块头类型照旧由块头写出、**块的值 = `commit` 产物**、**故障仍在边界内**、模块是体的一层；
3. **不许再新增第二套提交模型**：GCT 里不许手造 `graph:commit` 调用（`git grep -n 'graph:commit' src/compile` 只应剩集成侧那处）。

**判据**：① 上表 6 条甲全部转绿，且 `editview` 计划回到 `20/19/1`（唯一红仍是 `sec2_log`）；② `editview_b` 仍是 `3/1/2`（同名、0 新增）；③ `editview_draft_type` `3/3/0`；④ 与尖端逐名比新增红 0；⑤ `numstat` + `[provenance] tip` + `BUILD_EXIT=0` 与 `binary built` 同一次运行；⑥ 不动集成侧 `attempt` 那 4 行、不为 6 条红改断言。

**约束**：不删那 8 笔、不 `--skip` 更多、不改断言；写域 `src/compile/src/{gct,gir}` + `src/stdlib/graph*`；开枝前看闸门。

## task-391 [B] in_progress

- revision: 3
- ownerId: 38d13dae-687c-4548-a80f-842cec985a92
- blockedBy: -
- writeScopes: test/plans/feat/modules/autodiff.plan.toml
- branch still present: -
- subject: 4 条 `resnet*_gradient_*`（slow）：裁判脚本那条路与 runner 直接跑之间还差一处，取两条路的 env/cwd 差集

**来源**：`lane-oper-shape-guard` 2026-11-28 08:3x 定因（原文见交回）。**已排除两层，剩下的是"裁判调用层"**，本卡只做取证，不改工具（裁判脚本 `benchmarks/tools/grad_referee.py` 的行为归决策者，铁律 18）。

**已知事实（都带原文，勿重测）**
1. 调用处参数写错已修：`--spaces block_mb=8192`（脚本从来没有这个选项，`git log -S'"--spaces"'` 在脚本上零命中）→ `--block-limit 8192`，共 5 行，提交 `970ca175d2`（`lane/nvm-int-compare`）。修后 argparse 的 `exit 2` + usage 消失，裁判打印头行 `==== resnet seed=benchmark activation=tanh torch 2.14.1+cu130` 后即止（stdout 仅 66 字节，无 verdict）。
2. 环境层**不成立**：`_camel_env` 是 `child_env = dict(os.environ)`（继承）、`CAMEL_HOME` 用 `setdefault(REPO_ROOT/out/latest)`；`REPO_ROOT == $R == CAMEL_HOME` 同根（远端实测）。
3. 树产物**不成立**：远端直接跑 `./out/latest/bin/camel --version` ⇒ `exit 0`、`Camel v0.2.47 (Build c56254ac8d81_970ca175d2)`；`camel.real` 是 ELF，`ldd` 全解析到 `out/latest/libs/`。**此前那句 "launcher … loader is missing (/lib64/ld-linux-x86-64.so.2)" 不是本次裁判失败输出的，已收回。**

**要做（只读取证）**
1. 在远端取**两条路的环境差集**：① runner 直跑那条路的 `env | sort`；② 裁判脚本那条路（`cwd = camel_model(model).parent`、`env = _camel_env(...)`）里 camel 子进程真实收到的 `env | sort`（最省事：在裁判脚本里临时加一行 `print(sorted(os.environ.items()))` 并跑一次，或用一个 `tool = "python"` 的计划条目把两条路各跑一次并 diff）。贴 `diff` 全文，**只贴差集**。
2. 同时记 `cwd`：`camel_model(model).parent` 的实际路径（它决定相对路径解析，例如用例程序里的相对导入）。
3. 用 runner 直跑那条命令**复现裁判的 argv**：`<REPO_ROOT>/out/latest/bin/camel --block-limit 8192 <case> --model ... --require --no-fd --no-sensitivity`（argv 照 `grad_referee.py:230-234` 原样），看**同样的 argv 直跑是否也停在同一处**。
   - 直跑也停 ⇒ 差在 argv/`cwd`（可归计划层，给出唯一改法）
   - 只有裁判那条路停 ⇒ 差在 `env` 或 `cwd`，贴差集与判断
4. **不改** `benchmarks/tools/grad_referee.py`、不改 `camel-remote.ps1`、不改计划条目去凑绿；要改工具行为就停下把差集与建议写进交回，报 Lead。

**判据**
- `diff` 两条路 `env` 的**差集全文**（不是"看起来一样"）
- 复现命令与它停住的原文（同 argv 直跑的 `exit` 与 stdout/stderr 前 5 行）
- 判词一句：**argv 层 / env 层 / cwd 层 / 仍是环境**，附依据
- 若是计划层且改法唯一 ⇒ 改 4 条 `args/envs`，给改后 4 条 `[PASS]` 原文与 `feat/modules/autodiff` 逐名比（尺子 = `promotion-68` 的 147 名，当前尖端 143 红）
- 全程带 `[provenance] tip + binary built`

**边界**：只读为主；写作用域 `test/plans/feat/modules/autodiff.plan.toml`（若判为计划层）；**不开新枝**（复用所在车道枝）；一次一条 run；临时探针跑完按名删除。

## task-393 [C] in_progress

- revision: 3
- ownerId: d161bc59-f353-41de-a201-dbc17a8429c7
- blockedBy: -
- writeScopes: src/compile, test/cases
- branch still present: -
- subject: `with` 实参被推理读取时必须是编译期常量：加编译期拒绝 + 两侧用例（反向用例防"一律拒绝"）

**背景**：`internal/backlog.md` 的"洞"条目（2026-11-28 早）：native op 的 `with` 实参如果是**运行期值**（如 `conv2d<len(x)/3, 0>`），**不被编译期拒绝** —— 类型退成 `f32[...]`，运行期核才撞 `conv2d requires stride > 0`。这条要堵。

**目标**
1. 加一条编译期检查：**推理所读的 `with` 实参必须是编译期常量**；不是的，在进入降级之前就以一条诊断拒绝，诊断文案要说出"哪一个 `with` 实参、为什么它不是编译期常量"。
2. 新增用例覆盖两侧：①`conv2d<len(x)/3, 0>` 这类被**编译期拒绝**（断言诊断名 + 位置 + 一句话）；②常量实参的同形程序仍然**通过并给同样的输出**（反向用例，防"一律拒绝"）。
3. 语言与设计原则的冲突：这条检查是"编译期拒绝运行期值"，先读 `docs/design-principles.cn.md` 对应条目；若原则里没有覆盖、或与现有规则冲突 ⇒ **停**，把条款原文与你的判断贴出来报 Lead，不自行决定。

**判据**
- 新用例两侧的 `[PASS]` 原文（拒绝侧要贴诊断原文与位置）
- `feat/compile`（或相关目录）整层红集对 `internal/reports/2026-11-28-promotion-68-reds.tsv` 逐名比，**甲 0**
- `[SUMMARY]` + `RUN_EXIT` + `[provenance] tip + binary built`
- `numstat` 全文；`git status` 空、未推、未开新枝
- 若"编译期常量"已有现成的判定函数可用，交回里写清用的是哪一个（`file:line`），不要另造一套

**边界**：写作用域 `src/compile/**` 与 `test/cases/**`；不改运行期核的检查（它继续兜底）；不动别的诊断；临时探针跑完按名删。

## task-395 [C] in_progress

- revision: 2
- ownerId: f0a1ecde-d416-4b89-a7fe-ea6dbb579619
- blockedBy: -
- writeScopes: scripts/law-cotangent-ports.mjs, test/tools/emit-transform-matrix.mjs
- branch still present: -
- subject: 两处"读返回类型只认 `: T`"的读取缺陷：`law-cotangent-ports.mjs`（129 处读不到）与 `emit-transform-matrix.mjs`（4 条规则）

**来源**：`internal/backlog.md` 两条工具读数缺陷（都发现自其它车道，未修）：
- ① `scripts/law-cotangent-ports.mjs:384-385` 读返回类型只认 `)` 之后的顶层 `:`（`head.slice(colon+1)`）⇒ 新写法 `func f(x: int) => T` 被读成空串，`stdlib/rulesets` 的 **129 处**函数都读不到返回类型，`docs.ev…` 的证据表因此失真。
- ② `test/tools/emit-transform-matrix.mjs:113-115` 的 `(y: float) => y * x`（带类型参数的 lambda 不带 `func`）4 条规则读不到。

**目标**
1. 两处都改成**认两种写法**：老的 `: T` 与新的 `=> T`（不要再按冒号位置切片；按返回类型语法把两种形式各自解析）。
2. ①改完后重跑那个生成/检查，把"129 处读不到"的读数变成"读到的数量"，贴**改前/改后**两组数字（不要只贴改后）。
3. ②改完后那 4 条规则要能读到其返回类型；贴改前/改后。
4. 这两处只改读取逻辑，**不改生成的文档内容**；若生成的表内容因此变化，先贴 `diff` 摘要（哪些行变了、为什么这是"读到了本该读到的"），报我后再决定是否重生成。

**判据**
- 两处 `numstat` + 改前/改后读数对照（129 → ?；4 → ?）
- 相关检查命令的 `exit` 与输出尾部
- 若动到生成物：`diff --stat` + 三行样例（改前/改后）
- `git status` 空、未推、未开新枝

**边界**：写作用域 `scripts/law-cotangent-ports.mjs`、`test/tools/emit-transform-matrix.mjs`；不碰 runner、锁、钩子、合并工具（那是元层）。

## task-399 [B] in_progress

- revision: 2
- ownerId: 9a270fbb-cd10-42c7-8ea3-b5428fb8cf59
- blockedBy: -
- writeScopes: src/stdlib, src/compile, test/cases, test/plans
- branch still present: -
- subject: 求导补齐的三条尾巴：`:op/idx_take` 前向律、`pow` 签名读不到、`xs[[1],0]` 越秩不报错

**来源**：`internal/plans/2026-11-28-next-12h.cn.md:37`（第三段第 4 项，第三段计划），三件尾巴，按顺序做，**一件一提交、一件一读数**。

**① `:op/idx_take` 的前向律**（与 `idx_arr` 同一族缺口）
- 现状：`rulesets` 里 `:op/idx_arr` 有前向律而 `idx_take` 没有 ⇒ `jvp` 穿过带 `idx_take` 的函数时缺一路。
- 要做的：按 `idx_arr` 那条律的形状补 `:op/idx_take` 的前向律（**照抄形状，不创新写法**）；贴 `idx_arr` 那条律的 `file:line` 与 `idx_take` 现在缺失的证据（`rulesets` 里 grep + 一条红读数）。
- 判据：一条带 `idx_take` 的 `jvp` 用例改前红原文 → 改后 `[PASS]`；数值与解析解一致（至少一个非平凡输入）。

**② `pow` 的签名读不到**
- 现状：`pow` 在某处读不到签名（前一位在 `law-cotangent-ports.mjs` 那族工具缺陷里也见过"读返回类型只认 `: T`"，但**那是工具**，这里是语言侧）。
- 要做的：先给证据——哪个检查/哪条用例读不到 `pow` 的签名、`file:line`、报什么；再判是**声明写法**问题还是**读取方**问题，只改一处。
- 判据：改前读数原文 → 改后读数（读到了什么签名）。

**③ `xs[[1], 0]` 维号超出秩不报错**
- 现状：下标写法里维号超出秩时**静默**，应当编译期报错（设计原则：下标越界是编译期能判的）。
- 要做的：`file:line` 指出现在在哪一步吞掉；补一条编译期诊断（说清"第几个维号、秩是几"），新增正/反两侧用例（越秩拒绝 + 合法下标仍通过）。
- 判据：反例 `[FAIL]`→`[PASS]`（带诊断原文与位置），正例仍 `[PASS]`。

**共同判据**
- 每件：`numstat`、`[SUMMARY]`/`RUN_EXIT`/`[provenance] tip+binary built`、相关计划整层红集对 `internal/reports/2026-11-28-promotion-69-reds.tsv`（143 行、`plan/case` 两键、**两侧 Trim**）**甲 0**
- `git status` 空、未推；AST 若因新增用例而陈，按"只读 check → `-UpdateAstHashes` → 只读 check"单列一笔
- 三件之间**可以**在同一枝上顺序做，但**每件单独提交**；做完一件先报一次读数，别攒到最后

**红线**：不为绿改语义；与设计原则冲突 ⇒ 停、贴条款报 Lead；不重录 golden。

## task-400 [C] in_progress

- revision: 6
- ownerId: f0a1ecde-d416-4b89-a7fe-ea6dbb579619
- blockedBy: -
- writeScopes: src/tools, src/kernel, test/cases, test/plans
- branch still present: -
- subject: 命令行三件：clipp 参数解析的 UAF（ASAN 口径已定）、浮点打印统一、超越函数 ulp 界测试

**① 已被接走（2026-11-28 09:15）：`lane-arrangeable` 在 `task-398` 的 ASAN 工作里撞到的正是这条缺陷，Lead 已指派它修 `src/tools/camel-cli/config.cpp` 的 `clipp::group`/`parsing_result` 生命期（不进 `third_party/clipp`），判据 = ASAN 下 `camel --version` 改前 `heap-use-after-free` → 改后 exit 0。本条卡剩 ②③。ASAN 配方已写进 `camel-lane` skill（`-fPIC` 必写、运行期 `LD_LIBRARY_PATH`）。**

**来源**：`internal/plans/2026-11-28-next-12h.cn.md:39`（第三段第 6 项）。三件，按顺序做，**一件一提交、一件一读数**。

**侦察已有（`lane-parked-rebase` 交回，2026-11-28 08:5x）**
- 枝已开：`lane/cli-float-ulp @ 027d024787`（`perf` 树，clean、未推、零提交）
- ① 的两个可疑落点（`src/tools/camel-cli/config.cpp`）：`:96-115` `parsePassSpec(std::string_view spec)` 把 `countToken.data()` 存成 `begin/end` 后继续解析 —— 若实参是**临时 `std::string`**（隐式转换或 `splitCommaScopes` 的返回值）⇒ `data()` 当场悬空；另一处 `:260` `std::string_view a = argv[i]` 若被塞进 `vector<string_view>` 而 `argv[i]` 又来自被改写的临时缓冲，同样悬空。
- **ASAN 实测坐实的落点更靠外**：`clipp::group` 先析构、`parsing_result` 仍引用它数未映射参数（`third_party/clipp/clipp.h:2750` / `config.cpp:1062`），`camel --version` 也崩。

**ASAN 口径（Lead 定，默认执行，决策者可推翻）**：允许**一次**独立的本地诊断构建，条件是**不碰 `out/latest`**；`-fPIC` 必须显式写（见 `camel-lane` skill 的配方）。验收读数仍必须来自 `camel-remote.ps1` 的正常构建。

**② 浮点打印统一**
- 先 `git grep -n 'precision\|setprecision\|%\.[0-9]*[fgeG]\|to_chars' -- src` 出 `file:line` 清单，定成**一处格式化函数**、其余调用它；贴"改前同值不同写法"三组样例与改后一致样例。
- **若格式变化会让 golden 变，先列清单报 Lead**，不许顺手重录。

**③ 超越函数的 ulp 界测试**（依赖 ② 的打印，顺序在 ② 之后）
- `exp/log/sin/cos` 一组，界与来源写一句；先证明"故意收紧界会红"一次。

**共同判据**
- 每件：`numstat`、`[SUMMARY]`/`RUN_EXIT`/`[provenance] tip+binary built`、红集对 `internal/reports/2026-11-28-promotion-69-reds.tsv`（143 行、`plan/case` 两键、**两侧 Trim**）**甲 0**；`git status` 空、未推
- AST 因新增用例而陈 ⇒ 走"只读 check → `-UpdateAstHashes` → 只读 check"，单列一笔

**红线**：不改语言语义去迁就打印；不重录 golden；诊断构建只许 `D:\Temp\asan-build`（Linux 侧为 `/tmp/asan-<卡号>`）。

## task-403 [B] in_progress

- revision: 3
- ownerId: 3926ebe5-27c0-43df-9470-8154ae37e9b0
- blockedBy: -
- writeScopes: src/stdlib/tensor.cml, src/stdlib/rulesets, src/stdlib/tensor/ops/elementwise_ops.cpp, scripts/vjp-parity.mjs, scripts/vjp-parity-exemptions.tsv, test/cases
- branch still present: -
- subject: pow：先补数组形的原生声明与反向律（库），再让 vjp-parity 从算子记录读元数、删豁免（工具）

**来源**：决策者 `D-1128-71`（pow 的签名读不到，两条都做；(B) 先、(A) 后；归"求导补齐"那一格，**在 `task-397` 十条律之后**，不占新格）。

**背景读数**（`node scripts/vjp-parity.mjs --tables`，两条都是 `[exempt]`）
```
pow_d@2  [exempt]  … | the engine's table: no row reduces to pow_d@2
pow      [exempt]  tensor:pow: src/stdlib/tensor/ops/elementwise_ops.cpp:790 (setVjp) | the library's table: no rule files pow
```
机制：`setVjp(defs,"pow",&powVjp)` 只给裸名，工具读不到元数 ⇒ 键成了没有元数的 `pow`；而元数在树里本来就有：`defs.push_back(binaryDef<k::BinaryOp::Pow>("pow", {"__pow__"}))`（`elementwise_ops.cpp:736`）与 `OpDef::params`。

**决策者的定性（照抄执行）**：「豁免表那句'数组形没有独立声明'**不是设计事实，是缺口**：设计原则第 663 行'一个算子一条记录'，每个算子的签名都要在记录上、Camel 能叫出它的名字。给 `tensor.cml` 补数组形 `pow` 的**无体原生声明**，不是为让检查好看改语义，它就是这个算子本来该有的那条记录。然后在库里写它的反向律。」

**(B) 先做**（单列一笔或两笔：声明 + 反向律）
1. 在 `src/stdlib/tensor.cml` 给**数组形** `pow` 补**无体原生声明**（形状对齐同族 `binaryDef` 算子的既有声明：元数 2、参数名与 `OpDef::params` 一致），并写它的**反向律**（与标量/数组族其它算子的律同形，写在规则集里）
2. 判据：新律在 `vjp-parity` 里把 `pow_d@2` 的 `engineOnly/forwardOnly` 关系改动如实反映；`feat/compile` + `feat/modules` 读数**逐名不变**；任何红集变化必须逐名贴出并归属

**(A) 后做**（元层工具行为，决策者已明确授权这几步）
3. `scripts/vjp-parity.mjs` 改为**从算子记录读元数**（`OpDef::params`/`binaryDef`），键成 `pow@2`（`pow_d@2` 同理）
4. 删掉 `scripts/vjp-parity-exemptions.tsv` 里 `pow` 那一行豁免（`pow_d@2` 那行按新读数处理）
5. 判据：`--tables` 不再出现无元数的 `pow` 键；`pow@2` 有明确归属（table/engine/library 哪一侧）；`newDebt 0` / `staleCount 0`；**改完先空跑**（integration 尖端 + 最近一天的合并）确认不误拒，再作为拦截口径

**红线**：不为了消豁免去改判据/放宽比较；两条分开提交（(B) 库、(A) 工具）；不顺手重录任何 golden 或 AST 记录（AST 若因 `tensor.cml` 而陈，单列一笔走 `-Check ast-hashes` 三步）。

## task-408 [C] in_progress

- revision: 2
- ownerId: b91f277b-dd5d-46fc-be53-447a63bf2822
- blockedBy: -
- writeScopes: src/kernel/core/forward.cpp, src/kernel/include, src/stdlib/rulesets, src/stdlib/tensor.cml, test/cases
- branch still present: -
- subject: 内核键表缺 `:op/slice_sub`（`kRuleKeyExceptions` 无此行）⇒ 该算子的前向律不可写

**来源**：`cap-probe` 在 `task-397` 第四条律 `slice_sub` 上的读数（2026-11-28，`lane/arg-parse-uaf-w @ 73cf9bab6c`）：**律不可写，卡在键表，不是律也不是 cut**。

**读数原文**
```
READING_REFUSAL {"transform":"jvp","function":"cut","cause":"rule","uri":":op/slice_sub"}
transforms: jvp has no forward rule for :op/slice_sub (the operator has no forward rule bound at all)
```
**根因**（`src/kernel/core/forward.cpp#ruleKeyOf` 的 `:op/` 分支）：`operationOf("slice_sub")` 去匹配 `kWrittenOperations`（**6 条**：`add/sub/mul/div/neg/pow`，**无 slice**），再试 conversion，都不中就 `return std::nullopt`（注释原文："Another `:op/` name … No key, no guess."）⇒ 与规则写在哪个名字下无关，`forwardRuleOf` 直接答"没有绑定任何前向律"。

**对照先例**：`:op/idx_arr` 能立法，是因为 `kRuleKeyExceptions`（**9 条**）里有它两行（→ `index_into`/2、`index_into_axis`/3）；**`:op/slice_sub` 在该表里 `grep slice` 零命中**。

**要做的**（内核侧一处 + 库里一处）
1. `kRuleKeyExceptions` 给 `:op/slice_sub` 留键。构件是"`value, axis, start, end, step`"五个字；**第六个字是"哪两个界写了"的掩码** ⇒ 很可能要**两条**条目（arity 5 与 arity 6），与 `:op/idx_arr` 那一对同形（两条各 arity 2/3）。
2. 库里按 `index_into_axis` 的形状写一个 5 参数（必要时 5/6 两条）的**调用形 `#op` 声明**，然后才写律 `d(slice(x,axis,start,end,step)) = slice(dx,axis,start,end,step)`（slice 线性、只读 extents）。
3. **这张表是"按名字的第二份真相"**（与 `kWrittenOperations` 同族）：**只加条目，不改查找语义**；若发现必须改 `ruleKeyOf` 的代码才能成立（例如掩码字与名字拼法不一致），**先贴读数停下报协调者**。

**判据**
1. `jvp` 探针：`cut` 上写 `slice(x,…)` 由 `no forward rule for :op/slice_sub` 转为**拿到切向**（贴 `READING` 原文与数值，slice 的切向应等于对切向做同一 slice）
2. 新增那两条 `kRuleKeyExceptions` 条目**逐字贴出**，并给"其余 9 条一字未动"的 `git diff` 读数
3. `feat/transforms` 逐名比当前晋级红表 **甲 0**；`vjp-parity --tables` 的 `newDebt 0 / staleCount 0`
4. `[provenance] tip + binary built`、`dirty=0`；AST 因动内核/库而陈 ⇒ 单独一笔走 `-Check ast-hashes` 三步
5. 律本身单列一笔（内核键表一笔、库声明+律一笔，**分开提交**）

**红线**：不为让这条律成立去改 `ruleKeyOf` 的判定语义；不动其余 9 条例外；不改 `slice_sub` 的既有行为。

## task-410 [B] in_progress

- revision: 2
- ownerId: 38d13dae-687c-4548-a80f-842cec985a92
- blockedBy: -
- writeScopes: src/kernel/core/rtdata, src/kernel/runtime, src/kernel/include/camel/runtime, src/stdlib, test/cases
- branch still present: -
- subject: i32 槽的"一个值两种编码"：找到未截断的宽→窄写入点并在写入时归一（撤掉 equality.cpp 的只读低 32 位）

**来源**：决策者 `D-1128-73`（抽查 `seat/bigbatch`）。`rtdata/equality.cpp` 的 i32 比较改成**只读低 32 位**能让 `int_compare` 那条用例绿，但**修的是症状**。

**病灶（注释自己写着）**：`'a value that reached the slot through a wider one keeps its sign there, and the same -3 then has two encodings'` —— **一个值两种编码就是两份真相**，而且别的读者还在读整个字：`src/kernel/runtime/specializations.h` 的 `ProgramSpecializationKeyHasher` 直接 `std::hash<slot_t>(binding.value)` ⇒ 同一个 i32 的两种编码会落成**两个特化**。

**要做的**
1. **找到那个写入点**：谁把**更宽的值**写进 i32 槽而**没截断**（多半是某条 `i64→i32` 的路径，或某个后端的 move/拷贝：`slot_t` 赋值、`toSlot`、`memcpy`、`std::move` 旧实现、fvm/jit 的常量搬运）。给出**文件:行**与该处"为什么宽度没被归一"的原文（注释/条件分支）
2. **在写入时归一**成 `toSlot<Int32>` 的编码（正负号位按 i32 的规范形式落定），**不是**在读的时候兼容两种编码
3. **把 `equality.cpp` 的整字比较恢复**（撤掉"只读低 32 位"那笔症状修法），让用例在**整字比较**下仍绿

**判据（缺一条不算）**
1. `equality.cpp` 恢复整字比较后，`nvm-int-compare` 那三条用例（即 `test/cases/compile/equality/i32_compares_by_number.cml` 相关与 `feat/compile` 里对应的 `int_compare` 三条）**仍绿**，贴 `[SUMMARY]` 与逐条 `[PASS]`
2. **新增一条用例**：同一个 i32（例如 `-3`）经**两条路**进**同一个特化键**（一条经更宽的槽再落回 i32、一条直接落 i32），断言**只生成一个特化**。观察手段自选并写明（`ProgramSpecializationKeyHasher` 的键计数、`std::jit`/`std::fvm` 的特化张数、或 `GRAPH_STATS`/诊断输出）；**读数要能看到"1 个"而不是"2 个"**
3. 逐名对**当前晋级红表**：**甲 0**；`feat/compile` 与 `feat/transforms` 相邻计划不变
4. `[provenance] tip + binary built`、`dirty=0`；`numstat` 贴出（写入点 + equality 回退 + 新用例，分开提交：**归一写入点一笔、`equality.cpp` 回退一笔、用例一笔**）
5. 若"两种编码"还有**第三个读者**（除 `equality.cpp` 与 `ProgramSpecializationKeyHasher` 之外），**列出来**并说明归一后它们是否自动一致

**红线**：不许用"读时兼容两种编码"的办法（那就是这次的症状修法）；不许为让特化只生成一个而改 `ProgramSpecializationKeyHasher` 的键语义；不重录 golden。

## task-413 [B] in_progress

- revision: 3
- ownerId: b91f277b-dd5d-46fc-be53-447a63bf2822
- blockedBy: -
- writeScopes: src/kernel/core/rule_index.cpp, src/kernel/include/camel/core/rule_index.h, src/kernel/core/forward.cpp, src/stdlib/transforms/vmap.cpp
- branch still present: -
- subject: `vmap` 查不到 `index_take/2`：实测**不复现于本基**（同一个 `indexed`、无 take 律），真正缺的是 `:op/idx_take` 的键与律 ⇒ 并入 `task-408` 同一次改动

**结论（`lane-block-hash` 只读实测，2026-11-28 10:5x，探针已 revert、`dirty=0`）：按原描述在这条基上不复现 —— 真正缺的是"键"和"律"，与 `task-408` 同族。**

**① 实例同一性（原头号嫌疑 (ii)）已排除**
```
IDXPROBE insert indexed=0x755605dfbba0 family=rulesets.vmap key=min@1 slotsBefore=1
IDXPROBE insert indexed=0x755605dfbba0 family=rulesets.vmap key=reshape@1 slotsBefore=0
    … unsqueeze@1 / transpose@1 / permute@1 / concat@2 / dim@1 / where@3 …
IDXPROBE lookup indexed=0x755605dfbba0 family=rulesets.vmap key=index_take@2  absent=1
IDXPROBE lookup indexed=0x755605dfbba0 family=rulesets.vmap key=index_into@2 absent=0
IDXPROBE lookup indexed=0x755605dfbba0 family=rulesets.vmap key=+@2           absent=0
IDXPROBE lookup indexed=0x755605dfbba0 family=rulesets.vmap key=-@2           absent=0
```
入槽与取槽是**同一个 `indexed`（`0x755605dfbba0`）**⇒ 不是两份 static 实例；`index_take@2 absent=1` 也不是键拼错，而是**这一族里从头到尾没有 `index_take` 这条律**（insert 那一串里没有），`src/stdlib/rulesets/vmap.cml` 只有 `vmap_rule_idx`（左式 `index_into(x, i)`、head `index_into`/2）。

**② 更关键的（这才是真正的前置）**
`:op/idx_take` 在 `kRuleKeyExceptions` 里**也没有条目**（表仍 9 条：`idx_arr`×2、六个轴归约、`multiply`、`sum_axis`）；`operationOf("idx_take")` = `"idx"`（不在 6 条 `kWrittenOperations` 里）、也不是 conversion ⇒ `ruleKeyOf` 对 `:op/idx_take` 直接 `nullopt`（"No key, no guess."）。而 `vmap` 对**算子节点**按 URI 问（`vmapRulesOf(uri)`），只有对**调用**才走 `vmapRuleByHead`（`transforms/vmap.cpp:660-690`）。

**⇒ 处置**
- 本卡**与 `task-408` 合并执行**：同一张 `kRuleKeyExceptions`、同一次改动里给 `:op/slice_sub`（5/6 两条）与 `:op/idx_take`（head/arity 与其律对上）留键；
- `lane/enter-shape` 那条 `key=index_take/2 found=0` 的读数，它那条枝上**已有键与律**（或已有其中一样），所以那里才查得到键、查不到律 —— **不在这条基上复现**；
- 剩下"律已有、键已对、仍取不到"那一格，**按现有读数很可能不存在**：先做 408 那条改动，再回看本卡是否需要单独立项。

**判据（若最终仍有残余格）**：`lookupRules("rulesets.vmap","index_take",2)` 返回 1 槽 + `vmap` 探针 `READING_LAW_APPLIED`；`feat/trans` 与 `feat/modules` 逐名新增红 0；AST 单列一笔；`dirty=0`、不推远端。

## task-415 [C] in_progress

- revision: 3
- ownerId: f0a1ecde-d416-4b89-a7fe-ea6dbb579619
- blockedBy: -
- writeScopes: src/stdlib/tensor.cml, src/stdlib/tensor/signatures, src/builtin, src/kernel/include/camel/core/type, test/tools/vjp-parity
- branch still present: -
- subject: `signatures/tensor.cml` 那一整族"算出来的签名"改由 Camel 类型函数写（`pow` 第一例）：先出一页方案，再迁移

**来源**：`task-403` (B) 撞墙 + 决策者 `D-1128-77`（他认了"丙 + 现在落律 + 乙另开卡"，并**把 415 的范围放大**）。

**现状（明文，不是缺陷结论）**
```
src/stdlib/tensor/signatures/tensor.cml:1-12 文件头：这一族"算出来的签名"（元素类型或形状随实参走）
    —— "a declaration cannot state them（没有 TensorLike / TensorOrScalar / 可选参数）"
src/stdlib/tensor.cml 文件头：这类算子"left in C++（design principles 6.4）"
设计原则第 23 行（目标）："只有一门语言：根据类型算出类型……都用主体语言写，类型函数是在编译期运行的普通函数"
```
`pow` 是这一族的第一个（`elementwise_ops.cpp:736` `binaryDef<BinaryOp::Pow>("pow", {"__pow__"})`、`kBinaryParams={lhs,rhs}`、kind `TensorOrScalar`）。

**范围（决策者定，比"只给 pow 一个原生特例"大）**
1. **第一阶段只交一页方案给我看，不改代码**：把 `signatures/tensor.cml` 那一整族"算出来的签名"列全（多少条、各是什么形状：`TensorLike`/`TensorOrScalar`/可选参数/形状随实参……），给出**用 Camel 类型函数统一表达**的方案：类型函数写在哪、怎么注册、声明怎么写、`pow` 作为第一个落地例子的样子、迁移顺序、每步判据
2. **第二阶段（方案批准后才动手）**：实现类型函数，先让 `pow` 走通，再按方案把同族其余条目**逐条迁过去**；迁移期间同一算子**只能有一个入口**（663），不许出现"C++ 记录 + Camel 窄声明"并存

**判据（第二阶段，缺一不算）**
1. **加载器不报 663 冲突**：`tensor:pow` 及每个迁移过的算子只有一条记录（贴加载日志）
2. **`--verify-ops` 与 C++ 记录逐条一致**：迁移前后逐条比对，**不一致的条目单列并说明为什么**（这一条是本次的关键判据，不是"跑通就行"）
3. 三条形状各自能编译并跑：`T[...]×T[...]`、`T[...]×number`、`number×T[...]`；标量×标量仍走标量 `pow`
4. `vjp-parity --tables`：`newDebt 0 / staleCount 0`
5. `feat/transforms` 与 `feat/compile` 逐名对当前晋级红表 **甲 0**；AST 单列一笔
6. `[provenance] tip + binary built`、`dirty=0`

**第一阶段判据**：方案页含①整族清单（条数 + 形状分类）②类型函数与声明形态（含 `pow` 的例子）③迁移顺序与每步判据 ④`--verify-ops` 怎么逐条比 ⑤风险与不改的部分。

**红线**：不做"只给 pow 的原生特例"；不改 `elementwise_ops.cpp` 的算子记录（唯一入口）；不用窄重载当第二入口；不算术进类型函数。

## task-419 [C] pending

- revision: 2
- ownerId: -
- blockedBy: -
- writeScopes: src/stdlib/transforms/transpose
- branch still present: wip/c4-replay
- subject: 条件读状态的循环反向：重放循环交出"每轮非线性状态"的收集输出当残差，反向体按轮倒序走 `TapeLength` 那条既有路径（不新造反向体构造）

**决策者 `D-1128-80` 定的语义（原话，照此实现，不许另立新机制）**：

> 甲的方向，但不另立新机制——按已有两条原则：'残差是值'（`docs/design-principles.cn.md` 第 723 行）与'循环可以收集每轮的输出'（第 293 行）。重放循环就是正向循环的非线性部分（条件、控制、以及反向体要读的非线性状态），它除了计数器，再把反向体要读的那些每轮状态作为收集输出交出来；这份收集出来的数组就是残差，反向体按轮倒序从里面读，和有残差数组的第一种来源走同一条路（`TapeLength` 那条）。反向体若一个非线性状态都不读，收集输出没人用，DCE 删掉，只剩计数器。这样第三种来源在反向体那一侧不需要新构造。

**WIP 起点（`D-1128-81`：已推远端，接手者从这里开始）**
- 远端枝：**`wip/c4-replay`**，尖端 **`c12c06f527a015cd255b26d213073d09eeb4087c`**（`git fetch origin wip/c4-replay` 即可取；**前缀是 `wip/` 不是 `lane/`，不进分支闸计数**）
- 基底：`ad71e9d0df`（`stateCount` 修复那一笔）；**5 个文件、346+/12−**：`src/stdlib/autodiff/pullback.cpp` (+3)、`src/stdlib/autodiff/pullback.h` (+5)、`src/stdlib/transforms/transpose/walk.cpp` (+331/−10)、`test/cases/compile/transforms/transpose_loop_condition_reads_state.cml` (+5)、`test/plans/feat/compile/transforms.plan.toml` (+4/−2)
- 提交说明写明"**不合并不评审**，只为让接手者不从拒绝开始"；本地已不再依赖 `D:\Temp\c4-replay-wip.patch`（工作树回收也不会丢）
- 开工方式：`git fetch origin wip/c4-replay`、从它开工作枝，**不要**把 `wip/` 直接合进任何东西

**现状（已做通、已验证的部分，别重做）**：`ReverseRoundCount` 加 `Source::Replayed` 后**消费端不用改逻辑**（`reverseFirstRound` 只在 `Source::TapeLength` 读 `len_arr`，其余读 `value`）；生产端替换 `walk.cpp:3077` 那条拒绝已逐层推进——端口形状 `cond=3 body=3 state=3` 对上 → 补 `FILL` 节点复制（按 `tupleOf` 重建）→ `OPER` 按 `GCOperBody{op, oper}` 原样复制（`OperId` 重载、不查表）→ 修 `stateBase` 五处写死 `(iterates ? 1 : 2)`（`walk.cpp` 3630/3642/3836/3906/4018-4019 一带）。"必须仍然拒绝"的自证也过：复制器只认 Port/Data/Fill/Oper，别的形状继续走**原文一字不差**的拒绝。

**要做**
1. 重放循环除计数器外，**把反向体要读的每轮非线性状态作为收集输出**交出来（按原则第 293 行的收集写法，不新造机制）；
2. 反向体**按轮倒序**从这份收集数组读，**走 `TapeLength` 那条既有路径**（`reverseFirstRound` 只在 `Source::TapeLength` 时读 `len_arr`）—— 反向体侧不新增构造；
3. 反向体不读任何非线性状态时，收集输出**必须**能被 DCE 删掉（只余计数器）—— 给一条读数证明（该形状下生成图里没有收集节点/或 DCE 前后节点数差）；
4. 拒绝文本：**别的形状**仍走原文一字不差的拒绝（自证保留）。

**判据（缺一不算）**
1. 目标红转绿：`transpose_loop_escape.{two_states_before_the_escape,second_state_of_the_same_loop}.nvm` 由红转绿（基线读数：改后 `168/177 ms` 干净失败，见 `ad71e9d0df` 交回）；
2. `feat/trans` 与 `feat/compile` 对当前晋级红表**新增红 0 / 甲 0**；
3. 三后端一致：同一程序 `nvm`/`fvm`/`jit` 读数相同（至少目标两条 + 一条既有 `while` 反向用例）；
4. **无收集时的 DCE 读数**（第 3 条）；
5. `numstat` + `[provenance] tip + binary built` + `dirty=0`，换底到当时 integration 尖端。

**排期**：**CC 之后第一个空格**（决策者指定）。分支闸破线期间不开枝；开工时用 `lane-editview-a` 的既有工作树/枝（`hdr-channel`）或它的继任车道。

**另有一条独立缺陷**：`task-420`（通用反向循环构造产生非法 draft 引用 `4294967295`），与 419 分开。

**边界**：不动 `src/stdlib/autodiff/` 引擎体；不碰 `TapeLength`/`Recomputed` 的判据语义；不改 `known_fail`/golden；不为通过放宽拒绝。

## task-420 [B] in_progress

- revision: 2
- ownerId: 65fffd01-67f0-4ffd-ba10-5f3e7d13b0a8
- blockedBy: -
- writeScopes: src/stdlib/transforms/transpose
- branch still present: -
- subject: 通用反向循环构造产生非法 draft 引用（`node 29 names draft node 4294967295 … not one of the 61 nodes`）—— 只读定位 + 复现路径

**来源**：`lane-editview-a` 在做 `task-419`（条件读状态的循环反向）时，重放循环建完后执行进入 `walk.cpp:3599+` 的通用反向循环构造，图上出现**非法 draft 引用**。决策者 `D-1128-80` 指定：**这是与 419 分开的独立缺陷，单独记一行**。

**原文**
```
():?:?: [Error]: Pass 'std::nvm' failed with an internal error: The norm input list of node 29
names draft node 4294967295 ... which is not one of the 61 nodes this graph's payload plan holds
```

**已知事实（别再重新发现）**
1. 在 `case NodeCase::Loop` 末尾加"扫全 draft 找空引用"的探针，**一条都没打**（`DEBUGEND`/`DEBUGBAD` 零命中）⇒ **洞是 Loop case 返回之后才落下的**（答案装配 / 成员构造那侧），不是重放循环自己带出来的；
2. `4294967295` = `0xFFFFFFFF`，是"未初始化/无效句柄"的典型哨兵值 ⇒ 某处**默认构造的 node 句柄**被写进了 norm 输入表；
3. 那个"通用反向循环构造"是写给"有流 / 轮数已知"的循环的，**可能隐含假设"没有状态端口"** —— 但这句话**是推测，不是结论**，卡里不许当结论写。

**要做（只读定位在前）**
1. **复现路径**：用最小程序（把 `lane-editview-a` 那次的形状缩到最小）在**当前 integration 尖端**上复现这条 internal error，贴命令与原文；若当前尖端已不复现（例如 `stateBase` 修复后变了），**照实记"不复现"**并给出为什么；
2. **只读定位**：`walk.cpp:3599+` 那段里，谁把节点句柄填进 norm 输入表（找"构造节点 → 设 norm 输入"的配对），以及**哪条路径可能填 `0xFFFFFFFF`**；
3. 给出**一句**结论 + 一句**修法建议**（不许在卡里直接开工修）；
4. 若结论是"通用构造隐含假设没有状态端口"，写成**设计缺口一行**报协调者，转决策者。

**判据**：复现命令 + 原文（或"不复现"的原文 + 原因）；定位到 `file:line`；一句结论 + 一句修法建议。**这一步不要求修好。**

**边界**：不改 `walk.cpp` 的构造逻辑（只读）；不动 `src/stdlib/autodiff/` 引擎体；与 `task-419` 分开做（419 先落地，这条在其后或独立）。

## task-424 [B] in_progress

- revision: 2
- ownerId: d161bc59-f353-41de-a201-dbc17a8429c7
- blockedBy: -
- writeScopes: internal/reports/cc-eval-prelim/2026-11-28
- branch still present: -
- subject: A-libraries 补 int8 量化规则集 + 每类文件清单（D-1128-146）

决策者 D-1128-146。A-libraries（RQ3 库规模）漏了量化：**glob 写错**（`src/stdlib/**quant**` 匹配不到 `int8.cml`），不是"没有量化"。

基上读数（integration 尖端，供对照不代替重测）：`src/stdlib/rulesets/int8.cml` 69–70 行；**1 条 `export rule matmul_int8`（第 70 行）、0 条 `export func`**；用例 `test/cases/modules/rules/quant_int8.cml`(65)、`quant_int8_without_change_precision.cml`(39)。

要做：
1. `quant` 一类重测：行数 + 声明条数（`export rule` / `export func` 分两列），文件 `src/stdlib/rulesets/int8.cml`，用例文件也列。
2. 拆类：原 `autodiff_rulesets_cml` glob `src/stdlib/rulesets/**` 若已含 int8，把量化与求导拆开（jvp/transpose/vmap 属求导，int8 属量化）。口径：**Camel 写的库与它替代的 C++ 各算各的**。
3. 新增 `A-libraries-files.csv`：列 `category,file,lines,decl_kind,decl_count,replaces_cxx_file(s)`，每类一条文件一行；无对应 C++ 写 `—` 并给理由。
4. 改 `summary-A-libraries.md`：加"每一类用的是哪些文件"逐类路径；"nothing matches quant"→"glob 写错，已补 int8.cml"；写明工具（`Measure-Object -Line`=物理行含注释空行；声明计数 `git grep -c '^export rule'`/`'^export func'`）。

判据：① `quant` 行有数字不再是 `—`；② `A-libraries-files.csv` 每类的 lines 之和 = `A-libraries.csv` 该类 `lines`（逐类核对，差值逐条解释）；③ summary 每类可追到文件路径；④ **与前次读数（tip `fd950804d6`）的差逐条解释：换基还是真漏了**。

交给：lane-witness；写域 `internal/reports/cc-eval-prelim/2026-11-28/`。探针文件 `rulesets/probe_batch.cml`/`probe_missing.cml` 不算进任何一类。

## task-425 [B] in_progress

- revision: 3
- ownerId: b91f277b-dd5d-46fc-be53-447a63bf2822
- blockedBy: -
- writeScopes: internal/reports
- branch still present: -
- subject: 独立核：30 条被删别名现在确实被拒、且拒的话点到那个 pass

作者（`work/c1-c2`）把 `passAliases` 的 30 条别名删净了。**检查者不能是作者**：独立核"那 30 个旧拼写现在真的被拒，且拒的话里点到了那个 pass"。

背景读数：`lane/arg-parse-uaf-w`/`work/c1-c2@0b1f54dc29` 上 `git grep -c passAliases -- src` = 0 文件；旧拼写非 `internal` = 0 行；`opt/pass_params` 60/60、`modules/pass_not_found` 18/18；整层 `9841/9639/143/26/33`。

要做（只读 + 一次构建，自己树里 `git checkout` 到那个提交，**不改代码**）：
1. 从 `git show 186dff396f^:src/...` 里把**被删掉的 30 条别名逐条列出来**（名字 + 目标 pass），写进报告表。
2. 对**每一条旧拼写**跑一次：`camel <一个能跑到该 pass 的用例> std::<旧拼写>`（或 CLI 的对应形式），记录 `exit code` + stderr 首行原文 ⇒ 判：**拒绝并点到该 pass（对）/ 静默接受（错）/ 拒绝但话里没点到（次错）**。
3. 同时确认 **30 个新名字仍然可用**（`std::cxx::opt`、`std::fastvm::jit`、`gc::*` 12 个、`fastvm::*` 6 个、`tfdump`/`profile`、`topo_node_seq`、`cpp::module_file`/`cpp::inspect`、`arraytype`/`identitytype`、`nvm`/`fvm`），各给一次成功读数。
4. 检查"不留指向新名的诊断"这条：旧拼写被拒时**不许**出现"did you mean std::cxx::opt"式的迁移提示（那是被禁止的中间态）；若出现，逐条列出。

判据：① 30 条旧拼写逐条有读数与判词；② 30 个新名字可用有读数；③ 无迁移提示（或逐条列出）；④ `git status` 干净（只读）；⑤ 表里 `git grep` 出来的别名条数必须等于 30 —— **若不是 30，先报数不对，不要凑**。

约束：不改代码、不改计划、不改金标；发现"静默接受"立刻停手报我（那是真的把能力删了）。

## task-428 [C] in_progress

- revision: 2
- ownerId: fdb3d860-bcd9-49ba-ab57-fc793cf66f92
- blockedBy: -
- writeScopes: src/stdlib/std/fvm
- branch still present: -
- subject: D-1128-148 ①：元素路径的调用计数喂给 tier policy，让 std::jit 编译 map/filter 的元素核

决策者 D-1128-148 第①步（**今夜做完**，CC 的活，RQ1 的论点靠它）。

**修那个真缺陷**：`callElement` 调 `invokeCallOrJit` 时没传调用计数（`src/stdlib/std/fvm/fastvm.cpp:500`，签名默认 `callCount=0`），而 `TierPolicy::shouldJit(0, hasLoop=false)` 恒假（`src/stdlib/std/fvm/jit/tier/tier_policy.cpp:8-18`）⇒ `std::jit` 永不编译 map/filter/foreach 的元素核。

要做：把元素路径的**真实调用计数**喂给 tier policy（用与直接调用同源的计数机制，参考 `fastvm.cpp:1512` 的 `incFuncExtraCount`）。**不改语义**；高频形状下 `shouldJit` 立刻触发正是目的。

判据（全要读数）：
1 `loop` 12M：`std::jit` **不再等于** `std::fvm` —— 改前/改后的 jit/fvm 中位数 + `ns/元素` 对照；
2 `fib`：jit 相对 nvm/fvm 的 **3.0× 不退**（同表三后端中位数）；
3 **三后端逐值相同**：同程序 `std::nvm`/`std::fvm`/`std::jit` 的 stdout **逐字节相同**（"不改语义"的读数）；
4 `feat` 相关计划对 integration 尖端**新增红为空**（逐名）；`BUILD_EXIT=0`、`dirty 0`。
5 **停手线**：若接入计数后 jit 仍等于 fvm，**停下报我**（说明计数口径不对）；**不许自己改 tier policy 的门槛阈值**（那是元层/决策者）。

交回：`git diff --numstat`、前后两组中位数表、三后端 stdout 逐字节比较结论、`file:line`。

## task-429 [B] pending

- revision: 1
- ownerId: -
- blockedBy: task-428
- writeScopes: src/stdlib/std/fvm
- branch still present: -
- subject: D-1128-148 ②：元素调用快路径 —— 一次 map 只进一次帧，去掉每元素一次入口/退出

决策者 D-1128-148 第②步（**在 `task-428` 之后做，各自一笔、各自读数**）。CC 的活。

**做元素调用的快路径**：一次 map/filter/foreach 调用**只进一次帧**，在帧里沿元素跑核（或把核融进元素循环），去掉"每元素一次完整入口/退出"。当前逐元素付：`higherOrderCallSite()`/`graphEntryPc` + `jitFnOf`/`jitCompileFailedOf`/`shouldJit` + 完整字节码帧进入/退出（`fastvm.cpp:729-741` → `callElement:497-509` → `invokeCallOrJit:1575-1607`）。**不改语义**。

判据（全要读数）：
1 `ns/元素` **改前/改后对照**：`loop` 3M/12M、`closure` 2M/8M、`tasks` 1.5M/6M（六行）；
2 **差分三后端逐值相同**：同程序 `std::nvm`/`std::fvm`/`std::jit` stdout 逐字节相同；**且 `loop`/`closure` 的 `std::fvm` 与 `std::jit` 输出与改前逐字节相同**（改的是路径、不是结果）；
3 `feat` 相关计划**新增红为空**（逐名对 integration 尖端）；
4 **对着上界报实际值**：上界 `loop` 3.1×（440→145 ns/元素）、`closure` 3.7×（1054→282 ns/元素）—— 给出**实际拿到多少倍**，没拿到就说差在哪；
5 `BUILD_EXIT=0`、`dirty 0`、探针不进仓库。

停手线：
- 若必须改语义才能融合（例如元素核里出现 `sync`/早退/异常顺序差异），**停下报我**；
- 若改后 `closure` 的 jit 反而变慢或缺席编译，停下报我（说明快路径与 tier 判定打架）。

交回：`git diff --numstat`、六行 `ns/元素` 前后表、三后端逐字节比较、实际倍数 vs 上界、`file:line`。

## task-431 [B] in_progress

- revision: 2
- ownerId: a96769e6-25a8-4c8a-92b1-6056b742fc3f
- blockedBy: -
- writeScopes: test/plans/feat/modules, test/cases/opt/inline, test/cases/modules/onnx
- branch still present: -
- subject: D-1128-149 ①：退役导出拒绝那条 B 行 + 新开一条用 inline 自身读数测内联预算

决策者 D-1128-149 ①：B 族那条**退役**（导出遍把函数整体译成模型、ONNX 里没有效应可放，不纯算子被拒是对的；原则："能翻译就翻译，翻译不了再报错"）；**另开一条新用例，用 `std::cxx::inline` 自己的读数测"内联预算挡住调用"**，不再借 `onnx::export_model` 的拒绝。

要做：
1 **退役** `pass_export_refusal_located.compute_nodes_over_limit`：删计划行 + 该用例文件（若只被这一行引用），提交正文与迁移地图写明：**它测的事实（九节点超预算 ⇒ 内联不发生）在新形态（请求移到 plan 阶段）下没有表达处，因为导出的不纯检查先于内联预算被问**；并引决策者这句裁决。
2 **新用例**：对象 = `std::cxx::inline` 的内联预算。**必须**：
   - 用 `--cxx::inline` 或 `std::cxx::inline` 阶段自己的可观察读数（例如 `std::gir` 图上"调用还在/已被展开"、或该阶段报告的节点计数），**不借导出拒绝、不借 `expect_exit` 的拒绝文本**；
   - **正控**：同一程序把 compute 节点数降到预算**以下** ⇒ 调用被内联（图上 call 消失 / 节点展开）——这是"预算确实在起作用"的证据；
   - **反控**：超预算 ⇒ 调用保留。两条都要读数原文。
3 计划里写清 `desc`：测的是 inline 的预算边界，不是导出属性。

判据：① 退役那一行的删除 + 地图/正文说明原文；② 新用例两条读数（超预算 call 保留 / 未超预算 call 展开）各贴 `std::gir` 片段或阶段输出；③ `[SUMMARY]`（含新用例 PASS）；④ `git diff --numstat`；⑤ 新增红为空。
**不要**顺手改 `onnx` 那侧的拒绝语义（已裁为正确）。

## task-435 [B] in_progress

- revision: 2
- ownerId: d161bc59-f353-41de-a201-dbc17a8429c7
- blockedBy: -
- writeScopes: internal/reports/cc-eval-prelim
- branch still present: -
- subject: 论文侧读数刷新：评测 B（21 对）+ Figure 1 三图在 integration 尖端重取

论文侧读数刷新：**当前 integration 尖端**（`git rev-parse origin/integration^{commit}` 全长，取你开工那一刻）上，把两处会被"合并后又前进"弄 stale 的读数重取一遍，并给"变化逐条"。

要做：
1 **评测 B（21 对程序）**：`std::jgir canonical=true` + `compare_fields=[exit_code, stdout_normalized, stderr_normalized]`，结论是否 21/21 逐字节相同；**每对给一行**（名字 / 三个字段是否相同 / 若不同，第一个不同的字节位置与两侧原文）。
2 **Figure 1 三张图**：`7067 / 6155 / 4431` B 这三份的**重新生成命令与体积读数**；并核对"6/6 对图相同、四对两侧都不内联、两对两侧各展开一个普通调用（nodes +9, edges +10, operators +6）"这条句子在新尖端上**是否仍成立**（逐对给 nodes/edges/operators 六个数）。
3 若与旧记录不一致：**只报差异，不改论文正文**，但要指出**哪一句**现在不成立。
4 产物路径写进交回（`internal/reports/cc-eval-prelim/<日期>/` 下），**新文件不覆盖旧读数**（新增日期目录）。

判据：① 21 对逐行表 + 结论一行 ② 三张图的体积与生成命令 ③ 六对 nodes/edges/operators 表 + "两对展开"的逐对证据 ④ 与旧记录不一致处逐条列出（没有就写"无差异"）⑤ `dirty 0`、探针不进仓库、不推枝。
**约束**：只读代码 + 写 `internal/reports/`；不改 `src/`、不改论文正文；一次 run 一条。

## task-437 [B] in_progress

- revision: 2
- ownerId: f0a1ecde-d416-4b89-a7fe-ea6dbb579619
- blockedBy: -
- writeScopes: test/tools
- branch still present: -
- subject: D-1128-154 ①：修 `test/tools/progen` 生成器（100/100 在 nvm 能跑）+ 重跑前缀矩阵

决策者 `D-1128-154`：评估 C 里最要紧的一句是 **"树里的程序生成器生成的程序，这个尖端拒收：100 个程序 300 格 0 过"** —— **前缀差分测试（`tab:stage-faults` 的另一半）靠它**。所以评估那格的下一件就是**修生成器**。

要做（`test/tools/progen` 一系的脚本/工具，**不改语义**）：
1 先拿**拒收原文**：对生成的 100 个程序逐个跑，把**每一条拒收诊断逐名列出来**（原文，不是概括）；
2 照现行语言改生成器，至少这些（**以拒收原文点名的为准，一条一条对上，不许只改其中几条**）：
   - `main` **不声明返回值**（入口不接最后一句的值 —— `D-1128-141` 的形态）；
   - 遍名**一个一个名字**写（`std::fvm` 这种，不要复合/旧别名写法）；
   - `const` 形参写法**已删**；
   - 其余每条被点名的语法/遍名/参数写法。
3 **判据一**：生成的 **100 个程序在 `std::nvm` 上全部能跑**（逐个数，不是抽样；有任何一个不能跑就贴它的拒收原文）；
4 **判据二**：再跑**前缀矩阵**（`tab:stage-faults` 的另一半：对每个程序逐个截短前缀，看每个前缀能否跑），报矩阵规模与结果（`N 个程序 × K 个前缀 = 多少格、多少格过`）；
5 生成器改动进**一处**提交；生成的程序是**临时产物**，不进仓库（除既有的产物路径约定）。

判据：① 拒收诊断逐名清单（原文）② 100/100 在 nvm 上能跑 ③ 前缀矩阵的规模与通过数 ④ `git diff --numstat` 只含 `test/tools/` ⑤ `dirty 0`、不推枝。
**停手线**：若某条拒收诊断指向的是**语言/编译器缺陷**（不是生成器写法过时），停下报我，**不要改用例/改诊断文字去迁就**。**不改 `src/`。**

## task-438 [B] in_progress

- revision: 2
- ownerId: d161bc59-f353-41de-a201-dbc17a8429c7
- blockedBy: -
- writeScopes: internal/reports/2026-11-28-paper-readings-tip
- branch still present: -
- subject: 论文句子×出处对照：可进正文的 / 必须撤回或重测的（只列不改）

论文页里的**句子**与**出处**逐一对照（只列句子，不改正文、不改读数、不改页里的既有内容）。

输入：`lane/paper-readings@5bc4263b8f` 的 `internal/reports/2026-11-28-paper-readings-tip/readings-at-integration.md`（115 行）+ 现有 `internal/reports/cc-eval-prelim/**` 与 `internal/reports/2026-11-28-c4-and-figure1/**`。

做两张清单，写进同目录新文件 `sentences-and-sources.md`：
**清单 A「可以进正文」**：每行 = 句子要点 + **出处页 `path:line`** + 该出处量的尖端 sha。
**清单 B「必须撤回或重测」**：每行 = 句子 + 为什么（`无出处` / `出处尖端过旧` / `口径不符`）+ 建议（撤回 / 重测 + 重测命令）。

至少覆盖这五类（缺哪类就写"未查到相关句子"）：
1 评测 B「21 对两侧相同」类 —— 口径写成"**计划声明的比较字段**"，不得写 `jgir canonical` 三字段；
2 Figure 1 三个体积与三对相同类 —— **旧 `7067/6155/4431` 已被 `7431/6463/4627` 取代**，凡引用旧数一律标"过旧、须改"；
3 "**6/6 对 / 两对各展开一个普通调用（`nodes +9 / edges +10 / operators +6`）**"类 —— 已知**无出处**；
4 容量/性能类 —— 注意 `capacity.plan.toml` **没有计时断言**，凡把"容量计划通过"当性能证据的句子标口径问题；
5 `std::run` 默认后端类 —— 默认值**未改**，凡引用"默认走 fvm"的句子标出处。

判据：① 两张清单（A 逐行带 `path:line` 与 sha；B 逐行带理由与建议）② 五类都有交代 ③ **不改任何既有页与正文**、`dirty 0`、不 push、不新开枝（提交到 `lane/paper-readings`）。

## task-440 [B] in_progress

- revision: 2
- ownerId: 38d13dae-687c-4548-a80f-842cec985a92
- blockedBy: -
- writeScopes: src/kernel/facts
- branch still present: -
- subject: D-1128-162 一·末：没有算子记录的 OPER 节点按"有效应对待"判 kept（修新事实）

决策者 `D-1128-162` 一·末：**没有算子记录的 `OPER` 节点，新事实判错了 —— 修新事实。**

裁定原文要点：**设计原则 165 行"没有声明的算子按有效应对待" ⇒ 旧算法对、新事实错**。`oper_no_record` 期望成 **`[1, 0, 1]`**（该节点 **kept**）；**`DATA`/`PORT` 值节点照旧可摆**。

前一条车道（上下文用尽、零改动）留下的落点：
- 第五项在 `src/kernel/facts/include/camel/facts/arrangeable.h`，实现与查询在 `src/kernel/facts/facts.cpp`；消费者 `region_outline.cpp:166`。
- 改点：**"没有算子记录"那一条判定** —— `OPER` 且无记录 ⇒ **false（kept）**；`DATA`/`PORT` ⇒ **保持既有答案**。

**最容易做错的边界（必须单独立一条读数）**：`DATA`/`PORT` 本来就没有算子记录，**不能**写成"没有记录 ⇒ 一律不可摆"；一个 `oper == 0 ⇒ false` 的早退会把值节点一起打死，**而 `feat/modules/graph*` 未必立刻红**。

要做：
1 只改新事实侧（不改旧算法、不改期望表其它行）；
2 期望改成 `oper_no_record [1,0,1]`；
3 提交体抄原则 165 行原文一句。

判据（全给读数）：
① 那个节点在新事实下 **kept**；
② **`DATA`/`PORT` 仍 free**（单独立一条读数）；
③ 改前/改后 `test::facts_compare` 那条对照原文（`DIFF node=15 oper=0 new=[11111] old=[00000]`；改后**应无差异或方向反过来**，两种都贴）；
④ **八族表全贴**（八族都要，不只 `oper_no_record` 一行）—— `lane-parked-rebase` 正在逐节点解释 22 个 kept，等这张表；
⑤ `feat/modules/graph*` + `arrangeable_families` 逐名（变了要说清为什么）；
⑥ `BUILD_EXIT=0`、`dirty 0`、不 push。

## task-444 [B] in_progress

- revision: 3
- ownerId: f0a1ecde-d416-4b89-a7fe-ea6dbb579619
- blockedBy: -
- writeScopes: test/tools/progen, test/plans/feat/opt, test/cases/opt/progen, src/compile/src/gir, src/kernel/runtime
- branch still present: -
- subject: D-1128-169：progen 三件（Ref 版计数器 / progen_check 重录 VERSION 9 / 修两条图不变量缺陷 + 回归用例）

决策者 `D-1128-169` 三件，同一格按 A→B→C 顺序做（都是 `test/tools/progen` 与它引发的修复）。

**A（先做，最省）：让生成器产出 `Ref` 版"跨调用保持状态的计数器"。**
- 背景：删掉"闭包给捕获名赋值"形状后，生成器不再产出跨调用保持状态的计数器；决策者**不认这处覆盖损失**。
- 做法：用 **`state::Ref`** 写（`ref`/`get`/`set`，见 `src/stdlib/state/module.cpp`），让生成器**产出 Ref 版本**的该形状；参考模型同步（`model.py`），保证 `stdout` 仍可判。
- **额外价值（要写进报告）**：这批程序天然是**"读一个被写的键"的样本** —— 第五项那条线正缺这个。
- 判据：① 生成器能产出该形状（贴 2 个程序原文）；② 参考模型与程序 `stdout` 一致（`progen` 跑该形状全过）；③ **不许**把 `Ref` 当成"绕过捕获规则"的手段（程序的语义必须真的通过 `get`/`set`）。

**B：`progen_check` 计划用工具重录。**
- 用 `node test\tools\run-tests.mjs --update-golden <plan>`（文档拼写；决策者写的 `-UpdateGolden` 是同一个东西）重录、**`desc` 改成 `VERSION 9`**、重录后**跑一遍交 1025 格新读数**（`[SUMMARY]` 全给、逐名）。
- **在那之前不许拿旧 1025 格读数说"过"。**
- 边界：只改那份计划由工具写出的自记录与 `desc`；**不改任何断言口径**。

**C（优先级排在 CC 格 1–5 之后、评估之前）：修那两条编译器缺陷。**
- 记录在 `internal/reports/2026-11-28-progen-findings/`：`seed39-cycle.md`（21 行，`main` 图入口成环 `7(11) <- 27(8) <- 25(4) <- 19(10) <- 17(4) <- 7`）、`seed71-branch-arm.md`（11 行，`:op/copy`/`:op/access` 跨 BRCH/JOIN 属两臂）。
- **修法从"哪一步建图时让不变量坏了"查起**：贴出**引入它的那段建图代码 `file:line` + 原文**（GIR builder / 编码 / 某条改写规则，三者要指名是哪一个；seed 39 与 seed 71 各一段）。
- **两个最小程序随修复进 `test/cases` 作回归用例**（修之前只留在 reports，**不加 `known_fail`**）。
- 判据：① 两条最小程序在新树上**不再报不变量错**（`std::nvm` 与七个前缀都跑，贴读数）；② `progen` 从 `98/100` 变 **`100/100`**（`100×7=700` 格全过）；③ 新增红 0（对 81 表逐名）；④ `BUILD_EXIT=0`、`dirty 0`、不 push。

**共同边界**：不改语义去让用例过；若查出来"坏在图的不变量检查本身"（即检查太严），**停手报我**，不许改检查。

## task-446 [B] in_progress

- revision: 3
- ownerId: b91f277b-dd5d-46fc-be53-447a63bf2822
- blockedBy: -
- writeScopes: src/stdlib/transforms, src/compile, test/cases/modules/transforms
- branch still present: -
- subject: D-1128-171①：求导格开工（十条规则 + pow 前向 + idx_take，各有用例且与 with_grad 数值一致）

决策者 `D-1128-171` ①：**求导那格现在开**（计划第 6 格）。

范围：**那十条规则 + `pow` 的前向规则 + `idx_take` 的规则**。
- 上下文为零的车道接手：**先自己把"那十条规则"在树里数出来并逐条列出**（`src/stdlib/transforms` 的 `jvp`/`vmap`/`transpose` 与 `src/compile` 的求导面），**列不出十条就停手报我**（不许按记忆凑数）。
- 每条规则要有**用例**，且**与 `with_grad` 的数值一致**（`f64`/`f32` 各自容差按已有用例的写法，不许自己发明容差）。
- `24:00` 那条读数的口径是：**"对齐工具只剩真要补的"** —— 意思是已经有工具在比"手写规则 vs `with_grad`"，**你要复用它，不另造工具**（造工具是元层）。

判据：
① **十条规则的清单**：逐条给"规则名 / 所在 `file:line` / 现状（已实现/缺）"；
② `pow` **前向**规则与 `idx_take` 规则：`file:line` + 用例 + 与 `with_grad` 的数值对照（给数，不给"一致"两个字）；
③ 新增/补齐的规则各有用例，`transforms` 与求导相关计划**逐名**前后比（新增红 0）；
④ `BUILD_EXIT=0`、`dirty 0`、不 push。

边界：不改 `with_grad` 的语义去迁就规则；数值不一致就停手报（可能是规则错、也可能是 `with_grad` 错，两边都可以）；不造新工具。

## task-448 [B] in_progress

- revision: 2
- ownerId: fdb3d860-bcd9-49ba-ab57-fc793cf66f92
- blockedBy: -
- writeScopes: src/stdlib/std/fvm
- branch still present: -
- subject: D-1128-172：fvm 元素级激活复用帧（map 调用建一帧、逐元素复用 ⇒ map/closure 每元素 ≤ 2× nvm）

决策者 `D-1128-172`：**这件排在 `429(a)` 前面**，它是 `D-1128-148` 的**修法②**，不单记一笔了事。

事实（车道已量）：`map` 形状上 `fvm` 解释器路径 **1020–1070 ns/元素**，`nvm` 同形状 **145 ns/元素** —— **7 倍**，且**不依赖 JIT**（`std::jit hot_threshold=1e9` 纯解释格也是 1020），而 **`std::run` 默认就是 fvm**，RQ1 矩阵量的也是它。

修法②（决策者口述）：**每次 `map` 调用只建一帧，逐元素复用** —— 重置寄存器与参数槽，**不再走完整的字节码调用入口**。

判据（缺一条算没做完）：
① **map 形状**：`fvm` 每元素耗时 **≤ 2 × nvm 同形状**（`loop`：nvm 145 ns ⇒ 目标 ≤ 290 ns/元素）；
② **closure 形状**：同上口径（同形状的 nvm 基线要现量，别拿别的形状的数替代）；
③ **三后端输出逐字节相同**（`nvm`/`fvm`/`jit` 同一程序）；
④ **`fib` 不退**（贴改前改后的数）；
⑤ 对 81 表**逐名**：新增红 0；`BUILD_EXIT=0`；`dirty 0`；`--numstat`；
⑥ 性能读数**只许在工作站**、**同一次构建、同一会话、交错 3×3**，并报当轮 `[load]`；
⑦ **每一笔提交单独报读数**（不许把两笔合成一句）。

边界：不改三后端的语义与字节码格式（只改调用入口的帧复用）；`std::run` 默认目标不动；解释器与 JIT 的分界不动。若帧复用会改变可观察语义（异常栈、GC 根、debug 帧），**停手报**，不许"先合再说"。

## task-449 [C] in_progress

- revision: 2
- ownerId: 38d13dae-687c-4548-a80f-842cec985a92
- blockedBy: -
- writeScopes: src/kernel/execute/pass.cpp, src/stdlib/std.cml, scripts, docs/technical
- branch still present: -
- subject: D-1128-176一：别名收尾（名字只由模块导出回答；删 passAliases/别名回退/std.cml 旧拼写节/gc 12 条；fastvm→fvm 并名；grep 零命中）

决策者 `D-1128-176` 一（并进"遍即函数"第 1 步的**别名收尾**；与 `lane-oper-shape-guard` 的 `src/compile` + `src/stdlib/cxx.cml` 分工，**不重叠**）。

要做（作者 11-28 已定：`std::run` 就是原来的 `std::default`，默认 `std::fvm`，**`std::default` 别名删**）：
1 **名字只由模块导出回答**：删 `src/kernel/execute/pass.cpp` 里的 `passAliases`，删 `findDescriptor` 的**别名回退**分支。
2 删 `src/stdlib/std.cml` 里 `'The spellings a pipeline has always written'` 那一节，以及 **gc 旧拼写那 12 条**（`NOTE-gc-alias-list`）。
3 **`std::fastvm::*` 并进 `std::fvm::*`**：调用方（`src`）、`scripts/camel-pass-pipelines.mjs`、`docs/technical/**` 一并改。
4 **不留旧名诊断**（不做"你写的是旧名，请改用新名"这类提示）。

判据（缺一条算没做完）：
① `git grep -n 'std::default\|std::fastvm\|passAliases\|alias fallback'` 在 **`src`、`test`、`docs`（日志除外）、`scripts` 零命中**（把四条 grep 的原文与 `0` 一起贴出来；`docs` 里若命中日志/历史记录，逐条说明为什么算"日志除外"）；
② 命令行侧：`std::fastvm` 现在**解析不到**（贴诊断原文），`std::fvm` 照常跑；`std::default` 同上；
③ `BUILD_EXIT=0`；`feat/opt`+`feat/modules`+`smoke/core` 对 81 表**逐名**新增红 0；
④ `dirty 0`、`--numstat`、不 push。

边界：**不动** `src/compile`（那条车道在改名字解析与导出）、**不动** `src/stdlib/cxx.cml`、**不改**任何测试期望（要改期望先报我）。

## task-453 [B] in_progress

- revision: 2
- ownerId: d161bc59-f353-41de-a201-dbc17a8429c7
- blockedBy: -
- writeScopes: internal/reports/2026-11-28-c4-and-figure1, test/plans/probe
- branch still present: -
- subject: 格7：Figure 1 两侧字节在尖端重取，把"初读"页改成可引用读数

在**当下 `origin/integration` 尖端**（读之前先 `git fetch` 报 sha）重取 Figure 1 三张图的两侧字节，把 `internal/reports/2026-11-28-c4-and-figure1/figure1-two-inliners.md` 从"状态：初读，非定稿"改成**可引用读数**。

要求：
1 两侧各跑一次：`std::cxx::inline` 版与 `opt::inline` 版（或该页现在写的两种写法），每侧贴**命令原文**、`[load]` 那行、三张图的**逐图 SHA-256**，并写清两侧相等/不等的**图名**；
2 若读数与页里旧数字（before 4976 / inline 7067 / +cse 6155 / +algebra 4431、`3 of 3 graphs identical`）不一致，**写清"旧读数作废、新读数是多少"**，不许悄悄改数；
3 探针驱动必须是**已跟踪文件**（提交到枝上），且第一行自报身份（`print(hashlib.sha256(open(__file__,'rb').read()).hexdigest())`），读数里带上该行——远端跑的是哪一份要一眼可判；
4 不许用未跟踪文件跑远端；不许改断言、不许改金标。

判据：`BUILD_EXIT=0`；两侧命令原文与三图 SHA-256 对照表；页头状态改成"读数（可引用）"并注明读数时的尖端 sha 与 `[load]`；`dirty 0`；`numstat`；不 push。

## task-454 [B] pending

- revision: 1
- ownerId: -
- blockedBy: -
- writeScopes: src/compile/src/gir/defunctionalize.cpp, test/cases/opt/defun
- branch still present: -
- subject: defunctionalize: 入口自己那一族不许被整族 erase

`std::defunctionalize` 第 (5) 步：入口函数自己的族被**整族** `erase_if`（判据 `sameFamily(family.members.front()->type, rootFunctionAsType)`，比参数与结果、忽略 effect 限定符），于是"入口类型 == 某族的类型"时，**程序自己建的那个族的成员也一起被删**。

现象（`D-1128-190` 那一轮实测）：`D-1128-141` 之后无声明结果的入口是 `() => void`，而 `family_shape.cml` 要测的正是 `() => void` 族（`notice`）⇒ 整族被 erase，读数 `types=2 values=2` → `types=1 values=1`、`calls` 少一条、`n` 的调用留成间接调用，**且 `refused=0` 不报任何东西**（静默）。

正解：把**入口自己的那个成员**从族里拿掉、族照常降（`notice` 降成 enum，入口签名保持 `() => void`），并连带处理 root 里 `Function(graph=main)` 那个同类型值。

判据：
1 `defun.family_shape.by_structure` 在**入口不声明结果**（`() => void`）的形状下也应读到 `types=2 values=2`、`indirect_calls 0`；
2 现有那条"入口声明结果"的规避写法可以保留为第二条用例，但**不能是唯一**；
3 `feat/opt` 整层逐名红绿（新增红 0）、`BUILD_EXIT=0`、`dirty 0`、`numstat`、不 push。

边界：只改 `std::defunctionalize` 的那一步与它的族表示，不改 `family_shape.cml` 的期望去迁就洞。

## task-455 [C] pending

- revision: 1
- ownerId: -
- blockedBy: -
- writeScopes: src/parse/src, src/compile/src/gir/builder_call.cpp, src/compile/src/gir/builder_generics.cpp
- branch still present: -
- subject: 调用定型只有一个解析器（lambda 实参 / 带类型字面量 / 选条目）

按 `D-1128-195` ①：三件同一个根，并成一件做 —— **调用的定型次序**："先定普通实参、解出类型变量，再拿实例化后的形参类型去定 lambda 与带类型期望的字面量"。

三件（同一根的三张脸）：
1 **实参位置的 lambda 不取形参类型**：`mymap(xs, func (x) { x * 2 })` ⇒ `SemanticDiag::LambdaParameterWithoutType`（"nothing here expects a function type"），而 5.9（`docs/design-principles.cn.md:495-496`）说实参位置也应由函数类型推出；`with` 实参位置**今天能**（`mymap_w<func (x) { x*2 }>(xs)` 输出 `3 / 6`）⇒ 断在普通实参这条期待链。
2 **`[] as U[]` 在泛型函数体里过不去**（`LiteralNotRepresentable`：`The literal '[]' cannot be represented as type 'int[]'`）—— 同一件事的"带类型期望的字面量"那一半。
3 **`foreach` 作用在 `Range` 上另走一条选条目的路**（审查第 2 条，`builder_call.cpp` 的 `withParameterOfSelectedEntry`）—— 重载/条目选择不应有第二个解析器。

判据（三件都要拿到读数）：
- 三件各给最小程序 + 改前/改后诊断原文（`name=`/`code=`/`file:line:col`）；
- 5.9 的每一处位置（实参、`with` 实参、带标注的绑定）**同一套规则**，不再有"这个位置能、那个位置不能"；
- `withParameterOfSelectedEntry` 删除后，重载选择的唯一解析器一处；
- 整层 `test/plans/feat` 逐名红绿（新增红 0）、`BUILD_EXIT=0`、`dirty 0`、`numstat`、不 push。

边界：这是**语义/前端定型**改动，不许为让某条用例变绿而特例化；与原则冲突时以原则为准并记缺陷。排期：四件重构之后，不卡 CC 关键路径。

## task-461 [B] in_progress

- revision: 3
- ownerId: 29e53810-f308-47a8-9ac4-6fcec2f4fba9
- blockedBy: -
- writeScopes: -
- branch still present: -
- subject: 新 SSA 降级路径：骨架 + 平直一类的新旧比对（D-1128-221 第一笔）

按决策者 `D-1128-221`（架构 §8「迁移靠比对」）：**另写一条"从类型完整的树直接降成 SSA"的新路径**，旧格子路径**一行不动**留作对照。

**做法（硬约束）**：新路径放在**新文件**里；**不建格子、不调 `newVariable`、没有事后折叠（不跑 `collapseNonEscapingVariableReads`）**；用**一个编译选项**选新旧（默认走旧，保证既有行为不变）。

**语料（新旧都编译）**：`progen` 100（`test/cases/consistency/progen/` 一族）、`examples`、`feat/compile`、`test/cases/consistency/new_values/` 那几条（含 `rebinding_loop.cml`）与两件新进语料（`fannkuch_v1_original.cml` 复现件、`loop_carried_counter.cml` 反证件）。

**比什么**：每条的 **`std::jgir canonical=true` 规范图**（逐字节）与 **`std::nvm`/`std::fvm`/`std::jit` 三后端 stdout**（逐字节）。

**增量顺序**：**平直 → 臂 → 循环携带 → 捕获**；加一类、比齐一类。全部比齐后**才**删旧路径与格子（这一步不在本次）。

**本次只交第一笔**：
1. 新路径**骨架**（能从类型完整的树降出"平直"那一类的程序：顺序、`var` 读写、算术/调用），加编译选项；
2. **平直一类的比对读数**：语料里属于"平直"的那些程序，**新旧两条都编译**，给 ① 规范图 `sha256`（新旧各一列）② 三后端 stdout `sha256`（新旧各一列）③ 逐条 `IDENTICAL`/`DIFFERENT`；
3. **旧路径零改动**的证据：`git diff --stat` 里不许出现 `builder_variables.cpp`/`builder.cpp` 的格子相关行（贴 `git diff -U0` 原文为空那段）；
4. `BUILD_EXIT=0`、`git status` 空、两行 `rev-parse` 相等、`numstat`。

**判据**：平直类全部 `IDENTICAL`（规范图与三后端各一列）；有一条 `DIFFERENT` 就必须**点名它、贴差异原文**，不许算完成；新路径尚不支持的类（臂/循环携带/捕获）必须**明确拒绝并打印哪个类没实现**，**不许落到"看起来对"的默认值**。

边界：探针/临时文件不进树；不 push；不碰 `perf` 树；不拿旧路径的读数冒充新路径的；宿主口径只看我们自己的并发 run ≤2。

## task-465 [B] in_progress

- revision: 3
- ownerId: d161bc59-f353-41de-a201-dbc17a8429c7
- blockedBy: -
- writeScopes: -
- branch still present: -
- subject: 调用定型只有一个解析器（审查第 2 条 + 两条类型缺陷）

按决策者 `D-1128-227`（依 `refactor-not-patch` 那页）：**"调用定型只有一个解析器"** —— 对应审查第 2 条 + 两条类型缺陷。目标是把"调用怎么定型"收成**一个解析器**，而不是若干处各写一份近似逻辑。

**开工第一件事**：读那页（`internal/reports/` 下 `refactor-not-patch`），并把**审查第 2 条**与**两条类型缺陷**的原文抄进交接（哪两条缺陷、各自现在哪个 `file:line` 上表现）。找不到页或对不上条目就报协调者，别自己编靶子。

**只读准备阶段（现在）**：`git grep` 出"调用定型"的**全部**解析点（函数名/枚举/分支都算），给一张表：位置 / 它回答什么问题 / 与其他解析点的分歧点。**这张表是这一格的核心产物**——"只有一个解析器"要删掉的那些点必须逐个点名。

**分支闸门**：未合 20 条（上限 20）⇒ **先不建分支**，等我说"可以开枝"。已有枝能承载优先用已有枝。

**判据**：解析点表逐行有 `file:line`；结论要回答"合并后还剩几个解析器、为什么其余都能删"；不改语义、不改期望。

## task-473 [C] pending

- revision: 2
- ownerId: -
- blockedBy: -
- writeScopes: src/stdlib/std/fvm, src/stdlib/std/prl, src/stdlib/transforms
- branch still present: -
- subject: 重构 4 第二刀（按 D-1128-245 改形状）：字节码生成里把 `map` 节点降成一个循环，fvm/jit 共用；prl 改按性质判定

**背景（决策者 `D-1128-245`，更正 `D-1128-234` 给的做法）**：重构 4「map 是循环」的**第一刀已落** = `f229687410`（推导式降低不再造 `$elementN`，从位置取类型；照旧有效）。**第二刀的形状不是"把 prelude 的 `map` 改写成 `out = [] … out->append<f(x)>`"——那是错的**：每个元素都依赖上一轮的 `out`，图上元素之间不再独立，而原则 **3.6** 定了 `map` 要求元素函数纯（元素互不影响 ⇒ 并行调度器可并发）。改写成收集循环等于在图上丢掉这条性质。

**正确的第二刀（唯一范围）**
```
1 **`map` 在图上仍是声明"元素互不依赖"的高阶算子**——prelude 的 `map` 定义**一行都不改**。
2 改**字节码生成那一处（`fvm` 与 `jit` 共用）**：把 `map` 节点降成一个**字节码循环**——元素函数**能内联就内联**；`fvm` 解释这个循环、`jit` 编这个循环 ⇒ **一个机制，两个后端用**（判据就是"同一处代码承担两个后端"，不许各写一份）。
3 `prl` 侧顺带：`src/stdlib/std/prl/taskflow.cpp` 的 `mark_map_arr` 今天**按算子名**认 `map`；按 3.6「并行来自声明的性质，不来自名字」改成问：**元素函数是否纯、元素是否互不依赖**（这正是 `map` 声明的那条性质），名字不再参与判定。
```

**读前先读**：`internal/reports/2026-11-28-c4-and-figure1/refactor-4-first-cut-and-path-trap.md`、`internal/reports/2026-11-28-refactor-4-map-is-a-loop.cn.md`（**其中"改写成收集循环"那段按 `D-1128-245` 作废**，以本卡为准）、`internal/reports/2026-11-28-refactor-4-schd-change-list.cn.md`、设计原则 **3.6**、**9.11**/5.9。

**边界（现在有人）**：`state/module.cpp`、`rules.cml`、`graph_edges.cpp`、`src/stdlib/rewrite/module.cpp` —— 改到同段停手报，不硬解。

**判据（缺一件不算交回）**
```
① 一处代码两个后端：贴出"`fvm` 与 `jit` 共用这一处"的 `file:line` 与调用链（两个后端各一次实际走到的读数）；
② 元素独立性**没被丢掉**：同一程序 `std::jgir`（或 `std::stats`）改前/改后各一份，说明 `map` 节点仍在、且 `prl` 仍判定它的元素可并发（改前改后 prl 的并行读数都要）；
③ `prl` 的 `mark_map_arr` 改成问性质后：一个"名字叫 `map` 但元素函数不纯"的**反例**必须不再被判为可并发（给原文）；一个"纯元素函数、名字不叫 `map`"的**正例**必须被判为可并发（给原文）——两条都要，否则分不清"按名字"与"按性质"；
④ `feat/trans`、`feat/opt`、`feat/modules` 对 `internal/reports/2026-11-28-promotion-89-reds.tsv`（129 条）**逐名新增红 0**（建枝那一刻重取基线）；
⑤ `BUILD_EXIT=0`；三后端 stdout 同串（`std::nvm`/`std::fvm`/`std::jit`，改的是执行形状）。
```
**不写语义新规、不为让检查变绿改断言**；断言要改必须说清旧断言断哪个语义、新断言断哪个，并附改前/改后各一行读数。

## task-474 [B] in_progress

- revision: 2
- ownerId: 65fffd01-67f0-4ffd-ba10-5f3e7d13b0a8
- blockedBy: -
- writeScopes: -
- branch still present: -
- subject: 工作树盘点：73 棵里哪些是没活会话的空壳、哪些挂着未存档改动

**目的**：`Camel-wt` 下 73 个工作树里，有些是**没有活会话**的（会话已结束/失控），却还挂着 dirty 改动或占着 `lane/*` 的 ref。这些没有登记、没人认领，删也不敢删、留也说不清。量出来才能决定"哪棵树该 `-Release`、哪棵树的改动该存档（`wip/` 或 `archive/` 标签）、哪棵纯属空壳"。

**做法（只读；不 `worktree remove`、不 `-Release`、不删 ref、不 push）**
```
1 `git worktree list --porcelain` 全量，对每棵树取：路径、`branch` 行（detached 就记 HEAD sha）、`prunable` 标记。
2 每棵树三样读数：`git -C <tree> status --porcelain | Measure-Object`（行数）、`git -C <tree> log -1 --format='%h %ad %s' --date=iso`、`rev-list --left-right --count origin/integration...HEAD`。
3 **判"有没有活会话"唯一可用的代理判据**（写清是代理）：该树最近 **30 分钟**内有没有文件被写过（`Get-ChildItem -Recurse -Force <tree> | Sort LastWriteTime -Desc | Select -First 1`，跳过 `.git`）；**不要**按进程名猜。
4 分四类，每类一张表：
   · `空壳可 Release`：dirty=0 且 detached 或已合枝且 30 分钟无写入；
   · `有改动待存档`：dirty>0 且 30 分钟无写入 ⇒ **列出改了哪些文件（前 5 个）+ 差几笔**，建议存档方式（`wip/` 提交 / `archive/` 标签 / 丢弃），**不自己动手**；
   · `活着`：30 分钟内有写入（别碰）；
   · `说不清`：读不到（权限/锁/路径不在）。
```
**交回**：四张表 + 计数 + 一段"如果按上面的建议做，`Camel-wt` 下会少几棵树、几棵树要人看一眼"。**禁止任何写操作**；处置要我先点头。

## task-475 [B] in_progress

- revision: 3
- ownerId: fdb3d860-bcd9-49ba-ab57-fc793cf66f92
- blockedBy: -
- writeScopes: src/kernel/graph, src/compile/src/gir, src/kernel/runtime, test/cases, test/plans
- branch still present: -
- subject: EACH 第 1 步：节点与体区域（图模型/编码/jgir 规范形 + 提交把各轮视为无先后）

**决策者 `D-1128-254` 一：EACH 第 1 步「节点与体区域」。取代重构 4 第二刀；第一刀 `f229687410` 照旧。**

来源计划页：`internal/plans/2026-11-28-each-node.cn.md`（`fsh-dev@debd7d2650`，尖端 `bfdf37ed07`，正在整枝合进 integration）。开工前 `git fetch` 后从 `origin/integration` 读该页；读不到从 `origin/fsh-dev` 读并在交回里写明读的是哪个 ref。

## 做什么（只做第 1 步，一笔提交）
- 图模型加 `EACH` 节点：**迭代空间**（一个或几个等长集合，长度不等规则同今天 `zip`）；**体区域**（输入这一轮的元素与下标，输出这一轮结果；区域机制与分支的臂、循环体同一套）；**汇合方式**只做两种——按位置收集（`map`）、按位置保留（`filter`）。`reduce` 待负责人定，本步不做。
- 编码与 `std::jgir` **规范形**都能表达它（`canonical=true` 那份也要）。
- **提交检查把各轮视为无先后**：体里一旦写共享资源 ⇒ 提交拒绝（复用现有「冲突的访问有先后」检查，不另立规则）。
- 用例：体里写共享资源被拒，且**错误带位置**。

## 判据
① `std::jgir` 与 `canonical=true` 各一份 `EACH` 节点输出原文；
② 那条拒绝用例的 stdout/stderr 逐字 + 退出码；
③ `feat/trans`/`feat/compile`/`feat/modules` 对 `origin/integration:internal/reports/2026-11-28-promotion-89-reds.tsv`（129 条）逐名新增红 0；
④ `BUILD_EXIT=0`。

## 边界
不写第 2–6 步（`nvm` 执行、字节码循环、`prl` 切块、删标记算子、求导与融合都不碰）；不改 `prelude.cml`；`reduce` 维持现状；节点名就叫 `EACH`（与 `LOOP` 对称）。分支从 `origin/integration` 最新尖端拉 `lane/each-node`，不叠在 `lane/ssa-path` 上。不 push。

## task-484 [C] in_progress

- revision: 2
- ownerId: 3926ebe5-27c0-43df-9470-8154ae37e9b0
- blockedBy: -
- writeScopes: -
- branch still present: -
- subject: `std::prl` 开销实测（只读）：三个程序的 T_S / T_1 / T_P 与"开销来自哪一处"的判断

**`D-1128-262` 第 1 步：只读实测，不改一行代码、不建分支。**设计页在 `docs/design/parallel-scheduling/README.cn.md`（`fsh-dev@2ea0989306`，正在合进 integration）。目的是拿到"现在的 `std::prl` 开销在哪"的一张表和一句判断，供负责人决定下一步怎么做。

## 必须先取的前提读数（别跳）
1 `git show origin/integration:benchmarks/parallel/cases/merge_sort.cml` 与 `fib.cml` 的**完整内容**：确认 `merge_sort.cml` 今天是否还在调 `array::sort`/`merge_sorted`（**我量的是它调着它们**）。**若不是纯 Camel，就按现状量，并在表里标"今天不是纯 Camel 版"**；纯 Camel 版属 EACH 计划第 9 步，不在本次。
2 `std::prl` 怎么设工作线程数：`git grep -n 'prl' -- src/stdlib/std.cml docs/cli.md` 找参数名（`bytecode=` 之类），把**你实际用的命令行原样写进交回**。
3 构建：**T_S 用"回归之前那颗快构建"**——`b40a415f62`（"a call site holds the plan it applies its rows with"）的**父提交 `4ada220bf5`**，那上面 `fvm` 是 3360.8 ms 量级；**在交回里注明 T_S 是这颗构建量的、不是当前 tip 量的**。同一张表里再给一列**当前 tip 的 fvm**（现在会慢 5 倍）作对照，并注明。

## 量的东西（每个程序一张小表，最后给总表）
```
程序：benchmarks/parallel/cases/merge_sort.cml、…/fib.cml，以及一个纯计算第三个（若 merge_sort 非纯 Camel，用它只作对照）
指标：T_S  = std::fvm 单线程（上面那颗快构建）
      T_1  = std::prl，1 个工作线程
      T_P  = std::prl，P = 1/2/4/8/16（能到几就量到几，到不了写"该档不可用 + 原文"）
      每个任务的成本（ns）、锁等待时间（若可从计数/日志取，取不到就写"取不到 + 为什么"）
方法：每档 1 次热身 + 至少 2 轮取 **min**；同一颗构建、同一轮跑完；`[load]` 起止原文照贴
```
## 交回（必须三样）
1 **一张表**：行 = 程序 × 档位，列 = T_S/T_1/T_P、`T_1/T_S`（工作开销）、`T_S/T_P`（绝对加速）、`T_1/T_P`（自身扩展）。
2 **一句判断**："开销主要来自哪一处"——在**逐节点解释 / 现建任务图 / 锁 / 粒度**四者里指一处为主，附**支撑它的读数**（例如 T_1/T_S 接近 1 但 T_P 不降 ⇒ 粒度或任务图；T_1/T_S 明显 >1 且锁等待大 ⇒ 锁）。
3 **"对外只报三个指标"** 这一条照做：交回里**不要**用"比 `nvm` 快/慢"作判据。

## 边界
只在**工作站净场窗口**量（起前报 `[load]`，>10 写的就不量、等一句）；不改代码、不改用例、不建分支、不 push；`dirty 0`；工作表放 `D:\Temp\rq2\` 专用根。若某档跑不起来或超 10 分钟，**如实报"没量到 + 原文"**，不许拿别的档代替。

## task-485 [B] in_progress

- revision: 2
- ownerId: 65fffd01-67f0-4ffd-ba10-5f3e7d13b0a8
- blockedBy: -
- writeScopes: -
- branch still present: -
- subject: 同名协议重复注册改硬失败（所有构建、启动即报双方并终止）

**`D-1128-264` ②：同名协议重复注册一律硬失败（所有构建）。** 缺陷来源：`lane/parked-rebase` 换底时撞出"协议 `std` 有两个注册者"，而后注册者**静默覆盖**——因为 `src/stdlib/std/exec/executor.cpp:39-47` 是 `ASSERT` 后 `executorFactories[name] = fact;`，而 **Release 里 `ASSERT` 编成 `((void)0)`**（`src/kernel/include/camel/utils/assert.h:104`），于是 `.cmo` 后加载的那张表赢了，其余六条声明在导入期被 `builder_modules.cpp:517` 判 `NativeDeclarationNotLoaded`，**任何 import std 的程序都编译不过**，且没有任何报错指向"两个注册者"。

## 要做的
把重复注册变成**启动即失败**，所有构建（Release/Debug/Profile）一致：同名协议第二次注册时，**报出双方**并终止，措辞：

```
protocol `std` is already registered by `<A>`, and `<B>` registers it again
```

**不许**"合并两张表"——决策者原话：合并会把归属错误藏起来。

## 判据
1 **一条用例**：两个模块（或测试模块）注册同一协议，**Release 构建下启动即报错**，贴 stderr 原文与退出码（非 0）。
2 **正常路径不受影响**：整棵树里正常 import 的模块不触发（`smoke` fast 层，贴 `[SUMMARY]`）。
3 `BUILD_EXIT=0`、`dirty 0`、不 push；`git diff --numstat` 只含 `executor.cpp`（+ 新用例文件）。

## 边界
- 只改这一处语义；不要顺手改 `registerExecutorFactory` 的其它行为。
- 报错文本要带调用方标识（`__FILE__:__LINE__` 或模块名），否则"谁注册的"仍不可查。
- 用例放在现有测试计划目录里（`test/plans/feat/modules/` 一类），别新开一层。

## task-487 [B] in_progress

- revision: 2
- ownerId: d161bc59-f353-41de-a201-dbc17a8429c7
- blockedBy: -
- writeScopes: -
- branch still present: -
- subject: Ref 盒子被过早释放：先三后端 ≥2 轮复现，再修释放点并把 boxOf 三条检查改成不变式断言

**`D-1128-267`（= `D-1128-241` 的摘要 + `D-1128-242` 的执行要求）：`Ref` 盒子被过早释放的运行期缺陷。**

## 缺陷
"**读到被执行计划提前释放的 Ref 盒子**"——执行计划把**释放点放在第一轮末**。这不是用户可见的故障（`get` 仍不声明 `panic`），但它让"循环里被下一轮读到的值"在第一轮末就被放掉。

## 第一步：复现形状（先做，不许先改）
- **三个后端**（`nvm`、`fvm`、`jit`；`prl` 能跑就跑，跑不了写"该后端不可用 + 原文"）× **至少 2 轮**；
- 形状：一个 `loop`/循环，**循环里产生的 Ref 盒子被下一轮读到**（即跨轮次的读）；
- 交回要贴：`args`/用例原文、三后端 × 2 轮的输出与退出码、以及**哪一轮第一次读到已释放的盒子**（`boxOf` 的哪条检查先炸、崩在哪个函数）。
- **复现不出来也要交读数**（三后端 × 2 轮的现象原文），然后**停手报我**，别改。

## 第二步：复现出来后修（不是只报不修）
1 **修释放点**：循环里**被下一轮读到的值，释放点不得落在第一轮末**——释放点要落在"最后一次读之后"（由执行计划自己在 `exec_plan.cpp` 里决定，别在调用方打补丁）。
2 **`get` 仍不声明 `panic`**：不要靠"声明故障"绕开。
3 **`boxOf` 的三条检查改成不变式断言**：消息用 **「一个还被读的 Ref 盒子已被释放：执行计划的释放点放错了」**；**指路写 `exec_plan.cpp` 的函数名，不写行号**。
4 **不许**关掉/绕开 `disposed()` 一类不变式来"让它跑通"；**不许**加"只在 debug 生效"的分支来躲 Release。

## 判据
- 复现：三后端 × ≥2 轮，形状成立（原文）。
- 修后：同一复现用例三后端全绿（`[SUMMARY]`/stdout 原文）；`boxOf` 三条不变式仍在（贴断言原文与通过读数）。
- 整层新增红为空：`feat/opt` + `feat/compile` + `feat/linear` 对 `internal/reports/2026-11-28-promotion-90-reds.tsv`（129 行）逐名。
- `BUILD_EXIT=0`、`dirty 0`、不 push、换底到 integration 尖端后再交回。

## 边界
- 只动释放点判定与那三条不变式；**不动** `pure`/`may_fault` 的语义（那是 `D-1128-265` 的事）。

## task-488 [B] in_progress

- revision: 2
- ownerId: f0a1ecde-d416-4b89-a7fe-ea6dbb579619
- blockedBy: -
- writeScopes: -
- branch still present: -
- subject: 文档两件：`01_hello.svg` 重画 + 手册补"数组合并要写成 loop 状态"

**两件文档活（只动文档，不改语义）。**

## 一、`docs/tutorial/images/01_hello.svg` 重画
现有图与正文对不上（README 里那节讲的东西与图的元素不一致）。要求：
- 先读 `docs/tutorial/` 里引用这张图的那一节，**按正文实际讲的内容**重画（不按旧图猜）；
- 图上文字用正文里的真实标识（节点名、文件名、命令），**不要发明**；
- 保持既有配色/字号体系（看同目录其它 svg）；
- 交回贴：改前/改后各一张渲染图（PNG 或直接 `read_image` 能看的），以及"图里每个元素对应正文哪一句"的三行对照。

## 二、手册里补"数组合并要写成 `loop` 状态，否则是 O(n²)"
**依据（今晚实测，`cap-probe` 在 `D:\Temp\rq2\` 测的，同一颗 build、同一输入）**：
- `var out: int[] = []` + `out = out->append<x>`：每次 append **复制整个数组** ⇒ 最自然的合并写法是 **O(n²)**：`n=20000` **8074 ms**、`n=40000` **30141 ms**（42× → 240×）；
- 把数组作为 `loop` 状态（`loop i = 0, j = 0, acc = none while … do (i + 1, j, acc->append<…>)`）：`n=20000` **189 ms**、`n=40000` **126 ms**；
- 预分配 + 逐元素写 `out[k]=v`：`n=20000` **492 ms** → `n=40000` **1627 ms**（也超线性）。
要求：
- 写在手册**讲数组/`append` 的那一节**（先找，`grep -n 'append' docs/*.md docs/**/*.md`），**不要新开一章**；
- 正文写"为什么"（复制语义）+ 一个**两行对比**的正确写法/错误写法，数字作为**实测注释**放进去（注明测量条件：哪台机、哪颗 build、单跑取最小）；
- **不写"优化建议"式承诺**（"以后会更好"之类一律不写），只写今天的事实与写法；
- 交回贴 `git diff --numstat` 与前后的渲染片段（那个小节的原文）。

## 判据
- 两件都 `dirty 0`、不 push、树在 `lane/misc-docs`（从 `origin/integration` 起）；
- 一件一笔提交（互不掺）、提交说明写清"改的是哪个文件、为什么"；
- `node scripts/check-doc-links.mjs --citations`（或你确认的入口）exit 0，贴原文；
- 交回贴四行：两件各自 `numstat` + 两个判据原文。

## task-491 [B] in_progress

- revision: 2
- ownerId: 3926ebe5-27c0-43df-9470-8154ae37e9b0
- blockedBy: -
- writeScopes: -
- branch still present: -
- subject: 格 9：std::prl 两层分工与粒度（第 2、3 步），闸门 &lt;20 当轮开工

九格表的格 9（`internal/plans/2026-11-29-next-12h.cn.md`）：`std::prl` 两层分工与粒度，第 2、3 步。方向见 `docs/design/parallel-scheduling/README.cn.md`。

**开工条件（决策者 D-1128-287 明确）**：七条那批一落地、**闸门（未合 `lane/*` 条数）降到 20 以下当轮就开**，不等下一轮。当前闸门 22，1 号正在合三条 `src=0` 的（22 → 19）。**开之前先复核闸门数（`oversight_readings`），<20 才动手。**

工作树 `..\Camel-wt\op-names`（相对 `D:\Projects\Camel`），分支 `lane/parallel-tasks`，teammate `lane-parallel-tasks`。

判据（第 2 步）：带 `loop` 的函数与 `fib` 不再逐节点解释 ⇒ `T_1/T_S` 显著下降，且**输出与 `std::nvm` 逐字节相同**；第 3 步：`fib` 出现任务，C4 有读数（加速或粒度开销都照实报）。读数用 C0–C4 五程序的 `T_S/T_1/T_P`，同一窗口、带 `[load]`（前置读数由 task-490 提供）。

## task-493 [B] in_progress

- revision: 4
- ownerId: 29e53810-f308-47a8-9ac4-6fcec2f4fba9
- blockedBy: -
- writeScopes: src/stdlib/std/prl, test/plans/feat/para
- branch still present: -
- subject: 格 6：`std::prl` 第 3 步 —— 等效应层的冲突判定函数（`D-1129-008`），等到了就接

**状态：等前置（不再是“设计任务”）。** 决策者 `D-1129-008`：prl 不自己算效应（这条判断对），但**不用阻塞**——足迹与冲突判定**两样都已经有，只差接起来**。

**已有的（不要重造，直接用）**
- `runtime::footprintOf(program, graph)`：`src/kernel/include/camel/runtime/resources.h:126`/`:133`，实现 `resources.cpp:1132`；**按 `(closureRevision(program, graph), …)` 缓存**（`draft_session.cpp:1964` 注释）⇒ 已是“按图版本算一次”的事实，prl 计划期**只读**。
- “两组访问冲不冲突”的判定今天在**提交检查**里就在用（同一资源上一对访问、至少一方是写、又不满足交换）。**等 `task-494` 把它提成效应层唯一函数**，我 `reassign` 给你接着做。

**分叉的条件（决策者原话，写死）**：**被分出去的那次调用的足迹，与调用方从这里到汇合点之间要做的事的足迹不冲突**（纯的调用足迹为空，**fib 就是这种**）。**不是**“可自由摆放”那五项——分叉**不需要**“不出故障”“一定终止”：两边都出故障时，汇合处报顺序执行会先遇到的那个；不终止的调用顺序执行也一样不终止。

**判据（四条，不变 + 决策者新加两档）**
①`fib` 从 `2 scope(s), 0 run as task graphs (0 tasks)` 变 **`≥1 tasks`**，`__root__`（`stays on the scheduler: it calls a function value`）与 `main`（`is serial: runs as bytecode`）**原句不变**；②n=20/n=25 两档 `std::prl` 与 `std::nvm` **逐字节相同 + rc 相同**；③`feat/para` 逐名比 **0 新红**；④`bytecode=false` 一档探针原文；⑤**反例**：两臂写同一 `var` ⇒ 仍印 `is serial`；⑥**`T_1/T_S ≤ 1.1`**（决策者口径）与 **`fib` 有分叉**两件同时成立；⑦**足迹原文**（被分出去的调用足迹 + 调用点到汇合点之间那段事的足迹 + 二者不相交的依据）。

**已知事实（沿用，不必重查）**
- `0 tasks` 的判定在 `prl/taskflow.cpp:1195-1213`：`sequential` = “每个 item 都有边指向下一个”，即**依赖串成一条链**；
- `succs` 的边**全部来自 `collectWaits()`**（`:1139`/`:1158`，`:1120` 去重）⇒ **没有假边可删**；
- `PlanBranch`（`taskflow.h:424`）只有 `brch/join/armScopes`，**没有效应**；`git grep 'writesSet|writeSet|effectSet|WritesOf'` = 0 命中 ⇒ 效应必须从 `footprintOf` 那条路来；
- fib 的递归在 `if` 两臂里，两臂各自是独立 arm scope、**本来就互不依赖，但从未被并发提交** ⇒ 并行点在**分支层**。

**边界**：不改 `footprintOf` 的粒度（若不是按图，停下报）；不碰“可自由摆放”五项；不改期望/`known_fail`；不新开枝；`gate-without-a-wait` 不动。

## task-494 [B] in_progress

- revision: 2
- ownerId: 6c6a265a-7ab7-4b87-81e6-ed36ec3bc25d
- blockedBy: -
- writeScopes: src/kernel/include/camel/core/resource_semantics.h, src/kernel/runtime/resources.cpp
- branch still present: -
- subject: 效应层：把“两组访问冲不冲突”提成唯一函数，四处调用（提交检查 / EACH-LOOP 退路 / LOOP→EACH / prl 分叉）

决策者 D-1129-008：**两样都已经有，只差接起来**。这一笔是“接起来”的那一半，小改、带用例。

**要做的（一件）**：把**“两组访问冲不冲突”**提成**效应层唯一的一个函数**，四个调用点都调它，不各写一份：
1. **提交检查**（今天它在用的那处，判据原文：**同一资源上的一对访问、至少一方是写、又不满足交换 ⇒ 冲突**）；
2. **推导式落 EACH 还是 LOOP 的那条退路**（各轮访问冲突 ⇒ 收成按下标顺序的 LOOP）；
3. **LOOP→EACH 的改写**（只在各轮不冲突时做）；
4. **`std::prl` 的分叉判断**（格 6 会来调，见 `task-493`）。

**已有的材料（不要重造）**
- `runtime::footprintOf(program, graph)`：`src/kernel/include/camel/runtime/resources.h:126`（`GraphFootprint`；另有 `GraphView` 重载 `:133`），实现 `src/kernel/runtime/resources.cpp:1132`；`draft_session.cpp:1964` 的注释说明它**按 `(closureRevision(program, graph), …)` 缓存** ⇒ 已经是“按图版本算一次”的事实，prl 计划期只读。
- 提交检查里那条冲突判定**已经在用**（在 `src/kernel/include/camel/core/resource_semantics.h` 一带；`resource_semantics.h:446-454` 说明 `runtime::footprintOf`（冻结图）与 `Builder::footprintOf`（构造中的体）两次走法“representation 不同、问题相同”）。

**判据（四条，缺一不算完）**
1. **一个函数**：四处调用点都指向它（`git grep` 出四处、逐处贴 `file:line`）；**没有第二份判定逻辑**（旧的那份要么删、要么变成转调，贴 diff）；
2. **语义不变**：提交检查的既有用例逐名比 **0 新红**（红表判词行原样）；
3. **带用例**：至少三个——**冲突**（同资源、一方写、不可交换）、**不冲突**（纯调用 / 不同资源）、**同一资源两次读**（不冲突）——每个给程序原文与判定输出；
4. **不许**把“可自由摆放”那五项里的“不出故障/一定终止”塞进这个判定（决策者原话：分叉不需要那两项；两边都出故障时汇合处报顺序执行会先遇到的那个）。

**边界**：不改 `footprintOf` 的粒度（若发现它是全程序而非按图，**停下报**，别改）；不改 EACH/LOOP 的语义，只换判定的来源；不改期望/`known_fail`；不新开枝（用效应事实那条车道的既有枝，闸门 20）。

**交回**：枝名 + tip + 四条判据读数 + 一句判词（“四处现在调的是同一个判定”的证据）+ `git diff --stat`。

## task-495 [B] in_progress

- revision: 2
- ownerId: dfbfcd2e-73c8-459f-885c-294fb9627029
- blockedBy: -
- writeScopes: src/stdlib/std/cxx/opt
- branch still present: -
- subject: A1：律拼进算子节点时按拼接后的实参重新定型（`reduceAxisInfer`），计划一字不改

`D-1129-006`/页面答复里的 **A1**：律拼进算子节点时**按拼接后的实参重新定型**，而不是抄律体按符号形参推出的类型。

**修法（页上原句，逐字照做，别改写成你的话）**：拼进来的算子节点按拼接后的实参，由算子记录上的同一个推断函数（这里是 `reduceAxisInfer`）重新定型；律给的答案仍对不上时，由提交检查“端口与声明的类型一致”拒绝。**不取“把类型钉成原式的类型”**（律写错时会安静地给错值，违反原则“跑通却给出错值不允许”），也不需要“让推断读别处已定型的节点”。

**判据**：`stated_extents.plan.toml#stated_mean_axis_answered_by_the_engine` 转绿，**计划一个字不改**（贴 `git diff --stat origin/integration..HEAD` 证明计划文件没动）；同计划其余用例逐名比 **0 新红**。

**边界**：不改计划、不改期望、不加 `known_fail`；不新开枝（用既有枝，闸门 20）；若发现要动 `reduceAxisInfer` 的契约（不只是调用点），**停下报**。

**交回**：枝名 + tip + 判据原文行 + 逐名比读数 + `git diff --stat`。

## task-496 [B] in_progress

- revision: 3
- ownerId: 38d13dae-687c-4548-a80f-842cec985a92
- blockedBy: -
- writeScopes: src/compile/src/gir, src/stdlib/std/each
- branch still present: -
- subject: 格 8：推导式冲突时落收集式 LOOP 的退路（`lane/each-node`，接效应层冲突判定）

十二小时表**格 8**：`each` 表达式 + 推导式冲突时落 LOOP 的退路（在**既有枝 `lane/each-node`** 上做，不开新枝）。

**背景（决策者 `D-1129-006`）**：`each for x in xs if c do e` 与 `loop` 对称，值是各轮值按下标排成的数组；一轮之内像普通块一样排序，**不同轮之间不定先后**、访问可交错、每次访问原子，写 `each` 即接受这份不确定；体里给外部 `var` 赋值仍是编译错误。**推导式是糖**：各轮访问互不冲突 ⇒ 降 EACH；**冲突 ⇒ 降成按下标顺序收集的 LOOP、不报错**，结果永远确定。**遍不得给 EACH 加“不定先后”声明**；`LOOP→EACH` 改写只在各轮不冲突时做。

**本格只做**：①**推导式冲突时落 LOOP 的退路**（今天可能直接报错或用错路径）；②**接效应层的“两组访问冲不冲突”判定**（`task-494` 由 `lane-arrangeable` 提出，**不要自己写第二份判定**；它未交回前先用现有判定并在交回里点名“用的是哪一处”）。**不做**：`each` 语法本身、`unordered_foreach` 改写删除（都排 CC 截稿后）。

**判据（四条）**：①一个**各轮冲突**的推导式程序：今天的行为原文（报错/错值）+ 改后的行为原文（降 LOOP、结果确定）+ 与顺序写法**逐值相同**；②一个**互不冲突**的推导式程序：仍降 EACH（探针/图原文证明）；③它们所在计划逐名比 **0 新红**；④`git diff --stat` + `[provenance] tip`。

**边界**：不新开枝；不改期望/`known_fail`；不加 `each` 语法；冲突判定不自己写。

## task-497 [B] in_progress

- revision: 2
- ownerId: 9a270fbb-cd10-42c7-8ea3-b5428fb8cf59
- blockedBy: -
- writeScopes: src/stdlib/std/builtin/executors, src/kernel/execute/pass
- branch still present: -
- subject: 格 4：pass-as-function 第 3 步（`lane/program-pass-call`）

十二小时表**格 4**：pass-as-function 第 3 步（在**既有枝 `lane/program-pass-call`** 上做，不开新枝）。

**已知（上一格交回的读数，沿用不要重做）**
- `[diag] passKernelOperators` 印出 **7/7** 预期 URI；
- 表里另有 `std:cxx::{arm,small,hybrid,devirtualize,specialize}` 这五条**不在** `kPassCallUris` 里 ⇒ **两个清单已经不一致**（这是读到的偏差，不是要你加的条目）；
- 守卫已落并可自证：把清单里某个 URI 改错一个字符 ⇒ `camel: operator 'std:cxx::inlin' is listed as callable as a pass but the table holds no pass kernel for it`。

**本格要做**：把**第 3 步**做出来——按表里这一格的原文为准（`internal/plans/2026-11-30-next-12h.cn.md`），做完给 `git diff --stat` 与逐条读数。

**判据（四条）**：①第 3 步的具名用例/探针原文（`rc` 与 stdout）；②`feat/opt` + `feat/tools` + selfchecks 逐名比基线 `total: 1660, pass: 1632, fail: 0, skip: 28` **0 新红**；③那五条 `std::cxx::*` 漂移**只记录、不增删**（是否补齐属决策者层，`D-` 未答前不许动清单）；④`[provenance] tip` + `binary built` + `git diff --stat`。

**边界**：不改语义让它绿；不改期望/`known_fail`；不动 `kPassCallUris` 的内容（只可加注释）；不新开枝。

## task-498 [B] in_progress

- revision: 2
- ownerId: fdb3d860-bcd9-49ba-ab57-fc793cf66f92
- blockedBy: -
- writeScopes: src/stdlib/std/exec/include/camel/execute/operator_call.h, src/stdlib/std/prl, src/stdlib/std/fvm
- branch still present: -
- subject: fvm 热路径：执行计划的持有放到帧上，构站只借引用（D-1129-050 ②）

目标：把执行计划的持有从“每次构造 operator 调用站拷贝一份 shared_ptr<const ExecPlan>”改成“帧上持有、构站只借引用”。

背景：`b40a415f62`（2026-11-28，合并 `455e08934a`）为修 use-after-free 给 `OperatorCallSite` 加 `keepAlive`，`siteOfSlot`/`siteOfNode` 逐站拷贝 shared_ptr，而 `siteOfSlot` 在 fvm 热路径被逐次调用（`fvm/fastvm.cpp:1148/1184`、`gotovm.cpp:337/503/531/576/908`、`native_call.cpp:68`），导致 `gc_soak_long.generational` 从 ×1.80 掉到 ×2.84（+57%）。

做法（决策者 D-1129-050 定 ②，不做不计数持有）：执行计划由**帧**持有——每次进入某图版本的帧时取一次（**一个**计数），调用站（`operator_call.h:55-78`）只保存**不计数的指针/引用**；帧寿命覆盖其所有调用站。理由：不计数持有要靠事实存储保证“计划在版本存活期间不被替换”，这条无人担保，正是那次 UAF 的成因。

验收读数：
1. `fault_deep.prl_off` 20/20 全过；三路并发 15/15 全过（照旧）。
2. fvm 热路径上不再有逐站原子加减：贴 `OperatorCallSite` 构造的最终形状，并指出计数发生在“进帧”处；`siteOfSlot`/`siteOfNode` 内不再出现 shared_ptr 拷贝。
3. `gc_soak_long.generational`（`perf/gc`，同宿主同 `-Jobs`）改前改后各一次，回到 ×1.80 量级（对比 ×2.84）。

约束：回落段剩的那 +15% 另记、不在本任务范围；性能读数在净场（忙核 <4.2×60 s）下量，正确性两条不受 load 限制可先跑。交回带改前改后读数与页。

write scope：lane/frame-plan-keepalive 工作树（`src/stdlib/std/exec/include/camel/execute/operator_call.h`、`src/stdlib/std/prl/*`、`src/stdlib/std/fvm/*`）。

## task-501 [B] in_progress

- revision: 2
- ownerId: d161bc59-f353-41de-a201-dbc17a8429c7
- blockedBy: -
- writeScopes: internal/collab, internal/reports, internal/README.md, scripts/collect-out.js
- branch still present: -
- subject: 换底 `lane/canonical-walk-termination`（落后 280 笔，3 页文档 + 两行注释）

`lane/canonical-walk-termination`（尖 `6141fd4c6b`，4 笔，落后 integration **280** 笔）超过“落后 100”的点名线。内容**未进 integration**（三份页 `internal/collab/pre-merge-trace-scan.md`、`internal/reports/2026-11-29-why-the-coverage-table-is-red.md`、`internal/reports/2026-11-30-tonight-readings-index.md` 在 integration 上都不存在），另有 `internal/README.md` 与 `scripts/collect-out.js` 各 1 行注释改动。

判定：**换底，不删**（内容还有用：trace 表与“coverage 表为什么红”的根因页；今晚 §7 有近亲条目但它是一份成页的报告）。

要做：
1. `git fetch`，`git branch -f <本地名> origin/lane/canonical-walk-termination`（若本地无同名枝），`git rebase origin/integration`；
2. 冲突只有两处各 1 行（`internal/README.md`、`scripts/collect-out.js`）：**取 integration 一侧的现状**，把本枝那行“注释说清做了什么、不写什么时候改的”改动**按内容重新写一遍**（不要机械 `--theirs`；`--theirs`/rerere 旧解 ≠ 对的解）；
3. 三份页若与 integration 现有页重复（同名/同主题），**保留本枝页但在页首写清与哪一页什么关系**；不重复的照放；
4. 换底后自证：`git diff --stat origin/integration` 只剩三份页与那两行改动；`git status` 空；`git merge-tree --write-tree origin/integration` exit 0（贴原文）。

判据：`git rev-list --left-right --count origin/integration...<枝>` 的 behind 变 0（或极小）、`dirty 0`、`merge-tree` exit 0、三份页的文件名与首段原文。

边界：只动这条枝上的文档与那两行注释；**不改任何代码行为、不动 `scripts/` 的其它内容**（`collect-out.js` 只允许改注释）；不 push。做完报新尖 sha 与 `status`。

## task-502 [B] in_progress

- revision: 2
- ownerId: 9a270fbb-cd10-42c7-8ea3-b5428fb8cf59
- blockedBy: -
- writeScopes: src/kernel/core/type/typevar.cpp, src/kernel/core/type/composite/func.cpp, test/cases/probe
- branch still present: -
- subject: `opt::cse` 丢 `pure`：修在实例化，让“资源子句未定的函数类型”不被 intern 冻结

缺陷：`opt::cse` 自递归纯函数报 `internal error`——`opt::cse<(n: int) => int>` 图交回的值类型是 `((n: int) => int)!`，而图声明出口是 `((n: int) => int pure)!`（`pure` 丢了）。

证据链（已验，勿重查）：
- `typevar.cpp:674-679`：`TypeVar` 替换 `return bound != nullptr ? bound : type;` ——**替换返回绑定对象本身**，实例参数与主题函数共享同一类型对象。
- `typevar.cpp:441-442`：`rebuildFunctionType` 把**出口**（`setExitType(replaced(func->exitType()))`）与**资源子句**（`setResources(func->resources())`）**分两次写**。
- `func.h:8-12`：类型 **interned** ⇒ 在 `F` 的资源子句未定稿时算出的具体类型（`commit` 的 `F!`）被 intern 冻结，之后 `F` 定稿成 `pure` 也改不动它。
- `functionOf` 构造处断言**未触发** ⇒ 值不是 `commit` 造的（排除）；对照组 `cse_recursive.plain` 绿。

修法（按“一个事实一个来源”）：
1. 先在 `substituteTypeVars`/`rebuildFunctionType`，**只对“函数类型且资源子句未定（`Mode::Generic`）”这一窄情形**，让替换结果**不落成冻结类型**（保留待定），等 `setExitType`/资源定稿**一次补齐**。其余（数组/元组/具体函数类型）一字不动。
2. 若拿不到“是否定稿”的事实 ⇒ 退到“命中实例且绑定事实已变则**替换原实例**”，并防：自递归要在一次实例化内闭合（`tmpl->instances.size()` 不因递归增长）、图身份只由内容与规范位置决定（不得并出第二张图，`D-1130-013①`）。
3. 只有体推断与出口**真不一致**才报诊断，点在 `setExitType` 调用处，措辞用既有分类句。

判据（四样都要读数）：
① `cse_recursive.self_call` 绿（stdout `6765`/`0` 原文）；② `cse_recursive.plain` 仍绿（`84`/`0`）；③ `feat/opt` 逐名 0 新红（`opt.jit_compile` 等 `lane/jit-exec-onto-invoke` 合入后再按 6/6 复核，**不要为它改基**）；④ **`functionOf` 断言仍不触发**——用以证明改的是实例化那一步、不是 commit。

探针在树外 `D:\Temp\each-fannkuch-probes\t1130\`（`cse_recursive/fib.cml`、`plain.cml`、`cse_recursive.plan.toml`）；入库时连同 `dm/cc-supplements` 落地后的真例（`benchmarks/cc/hot/a1_fib.cml`）。枝 `lane/scheduler-pass-diagnostic`（尖 `4772626727`，`status` 空、未推），新工作时**单独一笔**，不并进那六笔。

## task-505 [B] in_progress

- revision: 2
- ownerId: fdb3d860-bcd9-49ba-ab57-fc793cf66f92
- blockedBy: -
- writeScopes: -
- branch still present: -
- subject: land lane/soak-two-steps: the frame that keeps its plan, and the version cache that amortises

Owner lane: lane-backend-speed, branch lane/soak-two-steps (worktree outside the workspace: D:\Projects\Camel-wt\backend-speed).

Goal: land the backend-speed pair (the frame holds its execution plan; the version cache cleanup amortised) on top of the current integration tip.
1. First read out `git status --porcelain` and `git log --oneline -3` verbatim (do not restart from scratch).
2. `git fetch`; `git rev-parse origin/integration` verbatim; `git rebase origin/integration` (only take integration up, never merge integration into the lane branch).
3. Re-run the two criteria separately, each with `[load]` + `[provenance]` + `dirty: 0`: (a) `gc_soak` back to the x1.8 band; (b) `graph_space_grad` "mean after the first run" holds at each size; (c) the two commits' readings reported separately, not as one number.
4. Per-name comparison against the pg91 baseline's four names (internal/reports/2026-11-30-promotion-91-reds.tsv): probe.editview/editview.sec2_log; stated_extents/stated_mean_axis_answered_by_the_engine.nvm; transforms/transpose_loop_escape.int_is_a_zero_tangent_space.nvm; transforms/transpose_loop_escape.two_values_of_two_kinds.nvm. Cross-tip `total` differs (integration re-tiered a batch of cases to slow) so compare by name, never by number.
5. Hand back: tip sha + [SUMMARY] + both criteria's readings + per-name comparison + empty `status`. Do NOT merge and do NOT push; the merge seat does that.

Acceptance: every criterion above has a reading taken on the rebased tip, and the branch is ready for a merge batch.

## task-506 [C] in_progress

- revision: 2
- ownerId: 29e53810-f308-47a8-9ac4-6fcec2f4fba9
- blockedBy: -
- writeScopes: -
- branch still present: -
- subject: reverse export: split the aggregate column by fields, reusing the forward exporter's splitting

Owner: lane-kinds-oper (worktree pools-red / export-model-one-road, branch lane/d1130-main-reverse).

Dispatch D-1130-044: export the reverse tape's aggregate column by splitting it into fields, tonight — not just the refusal text.

The rule to reuse (do NOT write a second splitting rule for scan): the forward exporter already turns a struct parameter { w: f32[...] } into one input per field. Find that place (file:line, quote it), then make the reverse scan's column set and carry layout call the same splitting code: each aggregate column expands into one column per field; at the exit the fields are reassembled; nested aggregates recurse. Only what cannot be split (a field whose own value ONNX cannot express, e.g. a sequence) is refused, and the refusal names the aggregate, the field, and where it came from.

Scope: you own src/stdlib/onnx/exporter.cpp, test/cases/modules/onnx/export_collect_reverse.cml, test/plans/feat/modules/onnx.plan.toml, internal/reports/2026-11-30-c4-reverse-export-readings.cn.md. Do not edit src/stdlib/onnx/passes/export.cpp (another lane owns it); if the splitting site turns out to live there, stop and report which file.

Criteria (all required):
1. export_collect_reverse becomes a positive case: expect_exit 0, and the exported model runs under ORT;
2. ORT's gradient of the exported reverse equals Camel's own gradient within 1e-5 (print the two numbers);
3. the positive main case ort_grad_loop passes the same way;
4. feat/modules directory -Tier fast, per-name against pg91's four names: 0 new;
5. no second splitting rule: quote the forward site and show the reverse path calls it (grep evidence);
6. tree clean, AST hashes re-recorded for any new/changed .cml.

Report: commits + tip, the forward site's file:line, the per-field column names for the reverse case, the 1e-5 numbers for both cases, [SUMMARY] + [provenance] + [load], per-name comparison, empty status.

## task-512 [C] in_progress

- revision: 2
- ownerId: 3926ebe5-27c0-43df-9470-8154ae37e9b0
- blockedBy: -
- writeScopes: src/stdlib/onnx, test/cases/onnx, test/plans/feat/modules/onnx
- branch still present: -
- subject: 反向导出①：收集槽的结构体字段按张量拆开（抽共享字段枚举，Value 侧与 Type 侧同源）

**来源**：接手 `lane-kinds-oper` 的交接页（`lane/d1130-main-reverse @ dbac9c936c`，页 §1–§7）。它上下文用尽、**代码一个字没改**（`status` 空），页里已写清四个改动点与两个精确站点。

**目标（决策者 `D-1130-044` ①）**：反向导出把**结构体字段按张量拆开**——复用正向导出器已有的拆分（**不写第二套拆法**）；嵌套聚合递归拆；只有**不可拆的字段**才拒绝，拒绝要点名「聚合 / 字段 / 出处」。判据：`export_collect_reverse` 正例 `expect_exit 0`、ORT vs Camel 数值差 **1e-5** 内、`ort_grad_loop` 同样。

**已裁决的关键选择（照做，不要再议）**：调用方 `src/stdlib/onnx/exporter.cpp:3174`（`scanElem` 构造 `:3161-3172`、出口 `:3188-3204` 的 `fields[states + c] = emission.scans[scanned++]`）手上**只有类型** `loop.collectionElemType(c)`，没有 `Value` ⇒ 正向 `flattenValue`（`:1334`，吃 `Value`）在那里直接用不了。
 ⇒ **不写“按类型拆”的第二套规则，也不为拿 `Value` 去求值**；把“字段序 + 每字段怎么变成一个张量”从 `flattenValue`/`rebuildValue`（`:1352`）**抽成一处共享枚举**，Value 侧与 Type 侧两个入口都调它；Type 侧的张量事实用已有 `tensorFactsOf`。**抽取后正向行为逐字节不变**（正向用例一条不掉）。
**下游风险**：出口若重装成 struct-of-arrays，`fields[states+c]` 的使用者必须按字段投影；否则走 `sequenceCarried` 已有先例。

**纪律**：抽共享枚举 → 接 Type 侧 → 递归嵌套聚合 → 拒绝路径，**每步编过就提交**（`wip:` 允许、`status` 必须空）；不换底、不合、不推；读数走 `camel-remote.ps1` 带 `[provenance]`。
**判据**：新尖 sha + 抽取前后正向用例**逐名比新增红 0** + 两个计划的真退出码与数值差 + 不可拆字段的拒绝原文（点名聚合/字段/出处）+ `--numstat` + `status` 空。

## task-514 [C] in_progress

- revision: 2
- ownerId: 29e53810-f308-47a8-9ac4-6fcec2f4fba9
- blockedBy: -
- writeScopes: src/stdlib/std/prl, test/plans/perf/prl
- branch still present: -
- subject: `lane/prl-step3`（优先级第一）落后 330 笔：换底到 `4bca2a6b1c`、解冲突、构建跑读数、交回进车

**状态（2026-11-30 03:20 读的树）**：`D:\Projects\Camel-wt\prl-step3 @ a661d1cbc0 [lane/prl-step3]`、`status --porcelain` **空**、**ahead 11 / behind 330**（插件按“落后超 100 笔”点名；实际落后 330）、相对 integration 的 diff = 9 文件 **+484/−14**（`src/stdlib/std/prl/taskflow.cpp | 49+`、`taskflow.h | 18+`、及另 7 个文件）。这是**决策者 `D-1130-023` 里优先级最高的一条**（`prl step 3 > W7 > timed > reverse export > jit kernel`），不能按“落后者”删掉。

**要做**
1. 在该树里 `git fetch`，`git rebase origin/integration`（现尖 `4bca2a6b1c`）；冲突按“prl 的帧/表/锁”语义逐处解，**不许为过 rebase 丢行为**（`--ours/--theirs` 整块取一律不许）；
2. 解完**构建**（`npm run build` 或既有命令），跑与 prl 相关的计划（`test/plans/perf/prl/**` 或 `test/plans/feat/para/**`，按枝上 11 笔实际触到的面选，至少含 prl 后端执行计划）；
3. 交回：新尖 sha、`--numstat`、受影响计划 `[SUMMARY]` + `[provenance]` + `[load]`、与 pg92 四条逐名比新增 0；**若 rebase 出现语义性冲突（不是文本冲突）⇒ 停手报我**，附冲突文件与两边的意图。

**判据**：`git log --oneline origin/integration..HEAD` = 11 笔（rebase 后数量可因合并冲突消失而变少，变少要报原因）；`behind` 归零；`status` 空；读数齐全。
**边界**：只这条枝；不推不合；**不删枝、不归档**（它是要落地的活）。

## task-516 [C] in_progress

- revision: 2
- ownerId: d161bc59-f353-41de-a201-dbc17a8429c7
- blockedBy: -
- writeScopes: benchmarks/resnetbn/model.cml, docs/reading-discipline.cn.md
- branch still present: -
- subject: 机械重生成两处：`benchmarks/resnetbn/model.cml` 与 `docs/reading-discipline.cn.md:45,46` 的按行引用

**来源**：`task-508` 慢层清查（页 `internal/reports/2026-11-30-slow-layer-sweep.cn.md`）量出 5 处“不在基线的红”，其中 3 处是**机械重生成**。**两处生成物（`test/selection/coverage-table.json`、`internal/reports/README.md`）不归本卡**——它们在 landing 那一刻由合并位重生成（`node scripts/coverage-table.mjs --tier fast` / `node scripts/reports-index.mjs`，两边 `--check` 必须 exit 0），这里**不要动**。

**本卡只做两件（各自一次一条命令/一处编辑）**
1. **`benchmarks/resnetbn/model.cml` 与生成器不一致**：原文 `model.cml is not what this generator produces; run python tools/gen_model_cml.py > ../model.cml`（`@@ -7,192 +7,98 @@`）⇒ 跑生成器、把输出落到该文件，**只这一笔内容**，不手改生成物、不改生成器。
2. **`docs/reading-discipline.cn.md:45,46` 按行引用**：原文 `cites a source by line; name the symbol instead (file#Symbol)`，两处把 `test/plans/feat/linear/loops.plan.toml:34` 这类改成**符号引用**（`test/plans/feat/linear/loops.plan.toml#<测试名>`），改到 `node scripts/doc-links.mjs --source-line-citations` **exit 0**。

**判据（缺一不算完成）**
- `python tools/gen_model_cml.py` 之后 `git diff --numstat` 只含 `benchmarks/resnetbn/model.cml`，且重跑生成器输出与文件**无差异**（幂等）；
- `node scripts/doc-links.mjs --source-line-citations` **exit 0**（原文前后各一行）；
- `node scripts/doc-links.mjs --citations` 仍 **exit 0**（两个量具都要绿）；
- `-Check all` 里 `model-generators` 与 `doc-links` 由红转绿（报 `checks: N run, M failed` 前后两行）；
- `status` 空、提交各一笔、枝从 `origin/integration` 尖端起（起手 `git fetch` + `rev-parse` 现查）。

**边界**：**不接进 `-Check`、不改任何脚本的判据、不改计划 `tier`**（那是元层，归决策者）；不动 `frontend.ast_record` 的 `tier`；不动那两份生成物。

## task-517 [B] in_progress

- revision: 2
- ownerId: 38d13dae-687c-4548-a80f-842cec985a92
- blockedBy: -
- writeScopes: src/kernel
- branch still present: -
- subject: `a4_permute n=5` 的单轮 profile：最热三函数是否随节点数平方增长 + 轮次是否在不动点就停

**决策者 `D-1130-056`（一）的裁定，覆盖我先前的“按工作量记账”方向：不做那种预算。** 新判据是**单轮的超线性**：`16 轮 × 4200 节点 ≈ 6.7 万次节点访问却要 51 s`，摊到每节点每轮约 **3 ms** ⇒ **单轮本身就超线性**，要找的是那个。

**要做**
1. **Release 构建**，对 `a4_permute --arg n=5`（即 `test/cases/probe/a4/a4_permute.cml` 或既有探针）跑**一轮**的 profile：容器里 `perf` 没权限就用 `valgrind --tool=callgrind`（`callgrind_annotate`）。**报单轮最热的三个函数**：函数名、自身耗时占比、**调用次数**；
2. **判超线性**：把同一段代码在 `n=3 / n=4 / n=5` 下的**同一函数调用次数**列出来，看是否**随节点数平方增长**（把三组数与 `nodes²` 比例并排列出，给出比例是否近似常数）；
3. **查轮次是否在不动点就停**：`simplifyGraph` 那约 16 轮，若某轮**没有任何改写**却还继续跑，就是浪费；给出“最后一次真正改写的轮号 / 总轮数 × n”的表（3/4/5 各一行）。

**判据（缺一不算完成）**
- 单轮 profile 原文（前 20 行）+ **最热三个函数**；
- `n=3/4/5` 的**调用次数表**与 `nodes²/次数` 比值；
- **轮次表**：真正改写的最后轮号 vs 总轮数，3/4/5 各一行；
- 一句结论：**超线性在哪个函数、是不是平方、轮次有没有空转**；
- `status` 空。

**边界**：**这一步只读**（可临时插探针但读完 revert、`--numstat` 空）；**不做“按工作量的预算”设计**；不改 `growth_budget` 默认值；若 profile 显示超线性在别处（如 `dce`/`cse`/折叠），照实报，不迁就。

## task-520 [B] in_progress

- revision: 2
- ownerId: a96769e6-25a8-4c8a-92b1-6056b742fc3f
- blockedBy: -
- writeScopes: internal/reports
- branch still present: -
- subject: 格 2（SSA）04:00 读数：循环体分支臂不再报内部错误 + `fannkuch_v1_original n=7` 在 `--lowering ssa` 下跑完且输出正确

**来源**：`internal/plans/2026-11-30-next-12h.cn.md` 格 2 的 04:00 读数，今晚无人取（我 04:00 报点里如实写了“未验”）。这一格是决策者**不让让位**的那几格之一。

**要做（只读 + 读数，不写实现）**
1. 起手 `git fetch` + `rev-parse origin/integration`（现 `103b1af265`，工程尖仍是 `4bca2a6b1c` 之后一笔文档）；枝 `lane/ssa-path`、`lane/ssa-residue` 的尖与落后笔数各报一行。
2. **两条判据逐个取读数**：
   ① **循环体里的分支臂不再报内部错误**：找到当初报“内部错误”的那个用例（`internal/reports/` 里 SSA 相关的报告页有名），用 `--lowering ssa` 跑它，报 `[SUMMARY]`/退出码/诊断原文；
   ② **`fannkuch_v1_original n=7` 在 ssa 下跑完且输出正确**：`--lowering ssa` 跑该程序，报 stdout 与退出码，并与默认路径的输出**逐字节比**（`Compare-Object` 或哈希）。
3. 三样一起报：① 的读数、② 的读数与输出比对、以及**枝尖相对 integration 的 `--numstat`**（判断这两条是否已经在枝上、还是要先换底）。

**判据（缺一不算完成）**
- 四件套 `[SUMMARY]`/`RUN_EXIT`/`[provenance]`/`[load]` 原文；
- ①②两条各自的结论（成立 / 不成立 / 报什么错），带诊断原文一行；
- 一句“这两条要成立还差什么”（若差，是差代码还是差一次换底）。

**边界**：**只读**——不改实现、不写计划、不动 `tier`、不推分支；如需换底先报我；`status` 空。

## task-522 [B] in_progress

- revision: 2
- ownerId: 9a270fbb-cd10-42c7-8ea3-b5428fb8cf59
- blockedBy: -
- writeScopes: internal/reports
- branch still present: -
- subject: 格 4（遍即函数第 3 步）04:00 读数：程序形态跑通没有（`f->std::cxx::cse` 与命令行同一入口）

**来源**：决策者 `D-1130-059` —— 格 4（遍即函数第 3 步）现在就开，不等 05:00 全层日跑；上主机走令牌池排队，日跑不挡车道。

**计划原文（`internal/plans/2026-11-30-next-12h.cn.md` 格 4）**：程序里 `f->std::cxx::cse` 与命令行同一入口；04:00 列要“**程序形态跑通**”；08:00 列要“`nvm`、`fvm`、`jit` 三个后端的规范图逐字节相同”。**今晚先取 04:00 那一列。**

**要做（只读 + 读数）**
1. 起手 `git fetch` + `rev-parse origin/integration`；报枝 `lane/cc-eval-gen` 与 `lane/cc-forward-backward` 的尖、ahead/behind、`--numstat`。
2. 找到**程序形态**的那个用例（`.cml` 里写 `f->std::cxx::cse` 这类“遍即函数”的写法；`internal/reports/` 里点过名的那个），在**该枝的树**上跑它，报 `[SUMMARY]`/`RUN_EXIT`/首行诊断。
3. 若跑不通：报**断在哪**（诊断原文），并给一行“要跑通还差什么”。
4. 若跑通：补一行“命令行入口与程序形态入口是否都到达同一个 `cse`”（同一程序两种写法的输出哈希并排）。

**判据（缺一不算完成）**
- 两枝信息（尖/ahead/behind/`--numstat`）；
- 程序形态那条的 `[SUMMARY]`/退出码/诊断原文；
- 一句结论：“格 4 的 04:00 判据成立 / 不成立 / 差哪一步”；
- `[provenance]`（tip 与 binary 时间）、`[load]`；`status` 空。

**边界**：**只读**——不改 `src/`、不改计划、不动 `tier`、不推枝；要换底先报我；发现修法只报不写。

## task-524 [C] in_progress

- revision: 2
- ownerId: 6c6a265a-7ab7-4b87-81e6-ed36ec3bc25d
- blockedBy: -
- writeScopes: -
- branch still present: -
- subject: 06:00 清账取证：逐行核「在做」任务是否已完成/已被取代（只读，不改状态）

**目的**：06:00 报点要清「在做」超 2 小时的行（现约 16 行 >2 h 未动）。我只做判断，取证给你：**逐行给证据，别改任何任务状态**。

**做法（只读）**
1. 用 `team_task_list` 取 `status = in_progress` 的全部行（**注意：单次 `limit` 要小、按 `owner` 分几次读**，一次拉全会吐 9 万字节；也可用 `team_task_get` 逐条读。**不要**把大输出贴进交回）。
2. 对每一行取四样证据：
   ① `id` / `subject` 一句话 / `ownerName`；
   ② 它的**枝**是否还在（`git branch --list`）+ 是否**已进 integration**（`git merge-base --is-ancestor <tip> origin/integration` 或 `git cherry`；枝名从任务描述里取；取不到就写“描述未给枝”）；
   ③ `internal/backlog.md` 里最近一条与它相关的记录（`git log -1 --format=%h -S <关键词> -- internal/backlog.md`，给出 sha 与日期）；
   ④ 一行建议：**close（已完成/已被取代）**、**keep（仍在进行）**、**reopen-as-new-card（活还在但卡的定义过期）**，每条给半句理由。
3. 汇总表按建议分组，**计数**（close 几条、keep 几条、reopen 几条）。

**判据（缺一不算完成）**
- 表里每一行都有 ①②③ 三样证据（缺的写“无”并说明为什么取不到）；
- “已进 integration”的判定必须带命令与一行原文（`git cherry` 的 `-` / `is-ancestor` 的退出码）；
- 一句话结论：“N 行里 M 行可以关、K 行要留、J 行该换卡”；
- `status` 空（不改任何枝/文件/任务状态）。

**边界**：**只读**——不 `complete`、不 `reopen`、不 `edit` 任何任务；不改 `internal/**`；不推分支；判断由我做。

## task-527 [B] in_progress

- revision: 2
- ownerId: a96769e6-25a8-4c8a-92b1-6056b742fc3f
- blockedBy: -
- writeScopes: src/kernel, test/plans/feat/compile
- branch still present: -
- subject: 实现 `--lowering ssa` 的循环携带 `var` 降级：让 `fannkuch_v1_original n=7` 跑完且与默认路径逐字节相同

**来源**：`task-520` 的读数（`task-520` 已 `complete`）：`test/plans/feat/compile/ssa_lowering.plan.toml` 12/12 全绿（四个 `arm_*.ssa` 都 PASS ⇒ “循环体里的分支臂不再报内部错误”**已成立**）；但 `fannkuch_v1_original n=7` 在 `--lowering ssa` 下**仍不成立**，诊断原文：`fannkuch_v1_original.cml:53:9: [Error]: --lowering ssa does not handle a loop-carried \`var\` yet:`（`:54:9`、`:55:9` 同）。

**要做**
1. 实现 **循环携带 `var`** 的 ssa 降级（`--lowering ssa` 下 `var` 跨迭代的 phi/回边表示）；**只动 ssa 降级那一层**，不改语义、不改 nvm/fvm/legacy 路径。
2. 判据（逐条都要读数）：
   ① `fannkuch_v1_original n=7`：`--lowering ssa` 的输出与**默认路径**的输出**逐字节相同**（`sha256` 并排两列）——**必须在 `load1m ≤ 20` 的净场窗口跑**（legacy 那条在 `load 53–60` 下两次超时，属忙机，不作为判据）；
   ② `ssa_lowering.plan.toml` 仍 `12/12 fail 0`；
   ③ `feat/compile` 整目录 `-Tier fast` 一次读数，与 `internal/reports/` 里当前红表**逐名**比，新增红 **0**；
   ④ `git diff --numstat` + `[provenance]`（tip、binary 时间、tier、jobs）+ `[load]` 前后两行。
3. **测试面（按决策者裁定执行，未裁定前不要动）**：`fannkuch.not_lowered` 那条用例断言的是“仍不降级”；实现之后它必须变成“跑完且输出正确”，并**另留一条负例**（挑一个仍确实不支持的构造，保持“期望拒绝”）。**先按裁定问过再改**——卡里若没写“已裁定”，就先实现 + 用 `D:\Temp` 下的临时探针计划取证，不动 `test/plans`。
4. 交回里给一行：**“还差什么”**（若 ① 做不到逐字节相同，报差在哪一位/哪个值）。

**判据（缺一不算完成）**：①②③ 的读数原文 + ④ 的 `--numstat`/`[provenance]`/`[load]` + 一行“还差什么”。

**边界**：枝 `lane/ssa-residue`；**先换底到 `origin/integration` 尖端**（现 `16983cd4dc`，起手现查）再动手；不推、不改 `tier`、不动 `known_fail`；**不把忙机超时当判据**。

## task-529 [C] in_progress

- revision: 3
- ownerId: 3926ebe5-27c0-43df-9470-8154ae37e9b0
- blockedBy: -
- writeScopes: src/stdlib/onnx
- branch still present: -
- subject: `export_collect_reverse` 到 `exit 0`：`:struct/len_arr` lowering 已落（`c127be072b`），现在第三关 `exporter.cpp:952` 的 `unbound parameter`

**来源**：`export_collect_reverse` 到 `exit 0` 是一条**多关卡**的路。第一关（聚合拆法，`task-512`，`d0cd849856`）已过；第二关 `:struct/len_arr` 没有 ONNX lowering 已由 **`c127be072b`** 补上（复用 `tensor:dim` axis 0 的 `Shape`→`Gather 0`→int64 构造；**按 `__len_arr__` = `Array::size()` 而不是 `tensor:numel` 的语义**；无维值当场点名拒绝、不静默给 0）；**9 个正向模型产物仍逐字节相同（`same=9 diff=0`）**。现在停在**第三关**：`ExportUnsupported: unbound parameter`，抛出点 `src/stdlib/onnx/exporter.cpp:952`（`GCNodeKind::Port` 走到时 `act.ports` 里没有它的绑定），位置映射到 `test/cases/modules/onnx/export_collect_reverse.cml:22:12`，发生在反向磁带 Loop 的体内（`body` 从 `round.ports = act.ports` 起、再绑 `bodyStateParam`/`roundPort`）。

**裁决（已给 `cap-probe`）**：**一张卡只认一件可独立验收的机制**——第二关已自证，按“lowering + 两条负例 + 逐名比新增红 0”收；第三关在本卡继续，判据换下面这一组。**（任务板已到 256 上限，不再新开卡，故并入本卡；卡的终点仍是“`export_collect_reverse` 到 `exit 0`”，但每关各自交读数、各自可停。）**

**第三关要做**
1. **先说清那个 Port 是谁**：哪张图、哪个节点号、它的类型、它在**外层**对应哪个值/参数（`m` 的字段？捕获值？loop 状态？），以及它为什么没进 `act.ports`。做法：在 `exporter.cpp:952` 拒绝处加一行临时打印（图名 / 节点 / 类型 / `act.ports` 的键集合），跑一次，**读完撤掉、不提交**。
2. **再判性质**（二选一，必须给依据）：**(i) 该绑没绑** ⇒ 补绑定（`round.ports`/`bodyStateParam`/`roundPort` 之外漏了一种来源）；**(ii) 不该出现** ⇒ 上游造了多余引用，导出侧**拒绝并点名**。**不许**“找不到绑定就当常量 0”这类放宽。
3. 判据（逐条读数）：① 打印原文；② 修后 `export_collect_reverse` 读数（`exit 0` + ORT/Camel ≤1e-5；**若仍不 0，报停在哪一关、下一关叫什么**）；③ **9 个正向产物仍 `same=9 diff=0`**；④ `feat/modules/onnx -Tier fast` 逐名比新增红 **0**（三个既有红按原样定性）；⑤ `--numstat` + `[provenance]` + `[load]`。
4. **第二关的收口读数（补齐才能收这一段）**：两条负例原文（喂非数组 ⇒ `'len() takes an array, and this value has no dimension -- it is a scalar, so it has no length'`；普通前向图上的 `len_arr` ⇒ 能导出或明确拒绝，二选一报清楚）。
5. 交回一句：**“同一条路上还有几个关”**（列出已知下一处缺口，没有就写“没有”）。

**边界**：枝 `lane/d1130-main-reverse`；`src/stdlib/onnx` 是你的写范围；**`pullback.cpp`/`derivative.cpp` 只读**（结论若是 (ii)，只改导出侧）；不推、不改 `tier`、不动金标。

## task-535 [B] in_progress

- revision: 2
- ownerId: 6c6a265a-7ab7-4b87-81e6-ed36ec3bc25d
- blockedBy: -
- writeScopes: -
- branch still present: -
- subject: SSA: a branch join carries the state list a loop already carries

Implement on the existing lane branch `lane/ssa-residue` @ 5f67efd4bb the rule the decision-maker fixed in D-1130-074: design principles line 194 says a `var` is a name that is rebound and the compiler turns it into a wire between values (SSA); there is no mutable cell. A write to a `var` in a branch arm produces a new version of that name for that arm; the join merges by name. The semantics are settled; only the SSA lowering's representation was open, and that is the decision-maker's: same rule as the loop, whose carried quantity is a state list (A5 generalised it). A branch join carries a list too: besides the branch's own value, every `var` written in any arm gets one join output, and an arm that does not write it passes the entry's version. Do not invent a second carrying mechanism for branches.

Criterion (D-1130-062): `fannkuch` lowers, runs, and matches the default path byte for byte; `ssa_lowering` all green; `feat/compile` 0 new reds against the current red table. Do not change `fannkuch.not_lowered`'s expectation before the behaviour changes; when it does, change it in the same card and say why that follows the fact rather than making a check green.

Worktree: D:\Projects\Camel-wt\review-1127 (branch lane/ssa-residue). Not pushed. Report [SUMMARY], RUN_EXIT, [provenance], [load], numstat, status.

## task-540 [C] in_progress

- revision: 2
- ownerId: b91f277b-dd5d-46fc-be53-447a63bf2822
- blockedBy: -
- writeScopes: src/stdlib/onnx/exporter.cpp
- branch still present: -
- subject: 探针：`__g_66__` 的 ref=79 属于哪个区域参数（onnx 导出拒因）

背景：`test/plans/feat/modules/onnx` 的导出用例拒了 `__g_66__`，原文 `ExportUnsupported: unbound parameter`，被拒的操作数是 **ref=79，type=int**。已排除两个假设：它不是图的形式口（探针读到 `ports(PortGroup)` 的 Normal/Context/Capture 全 0），也不是特化漏留捕获口。新假设：**它是区域参数**（区域参数经 `regionParameters`/`LoopView` 绑定，不在 `ports()` 三类里）。

只做一件事：一次只读构建，回答"`ref=79` 出现在哪个区域的参数表里、那个区域是什么类（LoopBody / LoopCond / …），以及它的 Normal 使用点是否在该区域之外"。

**代码已备好**：`D:\Temp\batches\cap-probe-region.cxx`，粘进 `src/stdlib/onnx/exporter.cpp` 的 `GCNodeKind::Port` 分支（`it == act.ports.end()` 那条路），构建一次，跑那个被拒的导出，读 `[probe-region]` / `[probe-user]` 两行，**然后立刻 `git checkout -- src/stdlib/onnx/exporter.cpp`**。

必须遵守：
- 只加这两处打印，**不改任何判定**；`numstat` 前后各 0，`git grep 'probe-region'` 无命中。
- 打印里不编 `inside_region`（没有"节点属于哪个区域"的查询），由区域 owner 与打印出的 refs 人工判读。
- 与 `lane-kinds-oper` 错开：它现在在改 `reverse`/`scan` 一族、**不碰 `exporter.cpp`**；本卡只允许那两处打印的临时改动（撤干净）。

出口（照此判，不要自行扩）：
- `has79` 落在 **LoopCond**（条件图）⇒ 判 (ii)-cond：`evalLoopScanning` 的 guard 那条路没绑该区域参数，**修那一处绑定**（另一个任务，本卡不做），并补一条用例锁"cond 区域引用体参数"。
- `has79` 落在 **LoopBody** 且使用点在区域外 ⇒ 判 (ii)-outside：图构造问题 ⇒ **点名拒绝**（图 + 区域 + 参数序号 + 类型 `int`），拒句形状与 `unbound parameter` 同族。
- 没有区域带 79、且调用者是 `evalCall` ⇒ 判 (ii)-call：**点名拒绝**，且**不得**给 `evalCall` 补区域参数绑定（会改调用语义）。

交回：`[probe-region]` / `[probe-user]` 原文 + 判词（上面三条选一）+ `numstat` 前后 + `status` 空 + `git grep` 无命中。只读，不改 `src/` 的最终状态、不改计划、不加 `known_fail`。

write_scopes: `src/stdlib/onnx/exporter.cpp`（仅那两处打印，且必须撤）

## task-541 [B] in_progress

- revision: 3
- ownerId: 6c6a265a-7ab7-4b87-81e6-ed36ec3bc25d
- blockedBy: -
- writeScopes: src/kernel/runtime, src/compile
- branch still present: -
- subject: 修 `DEFECT-nested-loop-array-write-read-stale`：默认路径上 fannkuch n=2..8 都跑不完（最高优先级）

**最高优先级（决策者 `D-1130-096`）**：默认执行路径上 `fannkuch` **跑不完** —— 这是**默认路径给错行为**，与静默错数同级；`fannkuch` 在 RQ1 矩阵里。

## 判据前提已按实测更正（`lane-misc`，2026-11-30）
**`n=2` 也跑不完**，不只是 n=3/n=4：
```
树 dc-base @ 2fdd5e7b38（= origin/integration），默认路径 --arg n=2 std::nvm，timeout_ms=60000
[FAIL] fannkuch_n2.default timed out on the first pass and again on re-run (load 44.43 54.02 55.56)
[SUMMARY] total: 1, pass: 0, fail: 1, timed out: 1
```
用例自己的头注释 `fannkuch_v1_original.cml:12-13` 也写「`n=2`/`n=3`/`n=4` 各跑了 8 s 不结束」⇒ **三处独立读数一致**。`n=3`/`n=4` 另有宿主 run `60152-20261130050656`、`tip 5f67efd4bb` 的原文。
⇒ **"n=2 输出逐字节不变"这条回归钉作废**（n=2 本来就没有正确输出）；判据改为 **n=2..8 都要跑完且输出正确**。

## 机制名更正
- 现名：**`DEFECT-nested-loop-array-write-read-stale`**（同块里写 `count[rr]` 再读，读到写之前的值）。
- 旧名 `DEFECT-loop-condition-stale-outer-var` **按用例头 `fannkuch_v1_original.cml:2-4` 已作废、不留别名**；`:9-10` 明确"循环携带的条件（`loop … while more`）**不是**机制"，反证用例 `loop_carried_counter.cml` 打印 `i = 5`。
- `test/plans/probe/ssa-path-write/fannkuch.plan.toml` **不在 `origin/integration` 上**（只存在于 `review-1127`/`ssa-residue2` 树与更老 ref）⇒ 它是"过时旁证"，**以用例头为准**；引用时不得再用旧名。

## 做（顺序固定）
1. **最小复现 n=2**（最小、最快）：默认降级、`std::nvm` 与 `std::fvm` **各一条命令**、各自贴原文（**不许**把"没打印"当"也超时"；若 fvm 不超时那就是执行侧的强线索）；
2. **定位是一侧**（贴原文，不猜）：**建图侧** = 同块里写后读的版本接错（用 `std::jgir` 打该块，把 `count[rr]` 的写 ref 与随后读的 ref 逐个对上）；**执行侧** = 图对但执行器读了旧槽（打该槽每轮的写/读 ref）；
3. **修在产出处一处**，单独一笔提交；交回写清"为什么这里就是产出处"；
4. **判据**：
   - `fannkuch` **n=2..8** 默认路径都跑完（每条约 60 s 量级内，不是 240 s 边缘），且**输出正确** —— 与 `D:\Temp\` 下一份 **python 独立实现**（不提交）逐字节相同（SSA 路径对 n≥3 是拒绝，不能当参照）；
   - `branch_join.fannkuch_n3/n4.legacy` 由超时转 `[PASS]`（贴原文），并补一条 n=2 的常驻用例读数；
   - `feat/compile` + `feat/linear` `-Tier fast` 对 `2026-11-30-promotion-93-reds.tsv` 逐名比 **新增红 0**；
   - 若 n=2..8 中有区间仍跑不完：**如实报哪一档、差多少**，不许只报"大的那几档绿了"。

## 边界
- **单独一笔提交**，挂已有枝（不新开枝 —— 闸门 40/40）；不夹带别的工作。
- 不改超时、不改期望、不加 `known_fail`、不动 `runner-output.mjs`/`perf-gate.mjs`/计划 tiering。
- 修好后**回到 `D-1130-062`**：区间恢复 n=3..8，先录基线 golden 再动 JOIN 形状。
- 交回：最小复现程序 + 两侧判读原文 + 修点（文件:行）+ 七档读数 + 两次逐名比 + `status` 空。

## task-544 [B] in_progress

- revision: 4
- ownerId: 3926ebe5-27c0-43df-9470-8154ae37e9b0
- blockedBy: -
- writeScopes: src/stdlib/onnx/exporter.cpp
- branch still present: -
- subject: 聚合常量按字段拆成常量张量，让反向导出写出模型（CC C4 读数，`D-1130-100`）

**决策者 `D-1130-100` 点头：这条不是"带名字的拒绝"就够 —— 主案例的反向导出是 CC 的 C4 读数，导出必须**写出模型**。**

## 起点
`lane/kinds-oper` 的同一枝（`lane/main-reverse-fields`）接着做，**不开新枝**。已完成：`083f809c9e`（聚合列按字段拆，`164/42`）+ 根因修（`elementsOf` 解引用前核载荷类型，不成立带图名拒绝）+ 页 `f6eebb8fb2`。

## 关键判断（决策者给的）
那个 slot 7 的 Constant struct **很可能就是反向循环给结构体权重余切累加器的初值零** —— 与库侧刚修的同一处（`zeroOfCotangentType` 对开秩成员答不出 ⇒ 整个结构体的零成了空）。所以导出器的规则是：
> **对"聚合常量"应当与对"聚合列"同一条规则：按字段拆成常量张量；形状不定的成员按"秩 0 零起"，与库侧一致；而不是去读一个本空间没有的槽。**

## 做
1. 在 `flattenValue`/`elementsOf` 那条链上，把"Constant 形态的 struct/tuple 聚合值"按上面那条规则处理：按字段拆（用 `standingInFor`/`flattenValue` 既有句，不新造拆法），开秩成员按秩 0 零起（沿用库侧同一条规则，不在这里另立规则）；
2. 只在**确认是"本空间没有物化的槽"**时才拒绝（拒绝仍要带图名与原因），不许把"能按字段拆"的情况也拒掉；
3. 保证不收集聚合的图**零变化**（现有 `columns==1 && !aggregate` 直取那一支不动）。

## 判据（逐条读数）
1. **`ort_grad_loop` 主案例的反向导出写出模型**（贴命令 + `out=` 路径 + 文件存在与大小）；
2. **ORT 跑出的梯度与 Camel 引擎的 3×3 梯度 1e-5 内相同**。引擎读数（决策者给，照抄核对）：
   `值 -0.0757515728…`，梯度第一行 `2.3428855, 1.7414762, 3.6271384`；
3. **x 取反再一次**（同上两条）；
4. `onnx.plan.toml` 对 pg94 三条（`git show d11e4cdfa1:internal/reports/2026-11-30-promotion-94-reds.tsv`）逐名比**新增红 0**；`feat/modules` + `feat/linear` `-Tier fast` 新增红 0；
5. 探针零残留（`git grep probe-scan|probe-cap` 无命中）、`status` 空；
6. 若某一条判据仍达不到：**如实报差了什幺/差多少**（ORT 与引擎逐元素差表），不许用"看起来对"顶替。

## 边界
- 同枝连做、一笔或两笔提交（拆法与常量规则可分开）；不碰 `x64_backend.cpp`；不改超时/断言/`known_fail`。
- 交回：命令 + 模型文件信息 + 引擎与 ORT 的 3×3 两组数（贴原文）+ x 取反那一组 + 三个逐名比 + `status` 空。

## task-546 [B] pending

- revision: 1
- ownerId: -
- blockedBy: -
- writeScopes: src/compile, src/kernel/runtime
- branch still present: -
- subject: `Oper` 边的提交检查：刷新点由"图被交付那一刻"的 owner 决定（`D-1130-104`）

**决策者 `D-1130-104` 点名：`Oper` 边的提交检查。已有车道接活，不开新枝。**

## 背景（今夜已测过的两刀，别重复）
`internal/reports/2026-11-30-oper-edge-records-two-cuts.cn.md`（`b12142f47e`，已在 integration 上）：`oper` 边记录的**两刀**都测过 —— ① 5 入口标记 ⇒ 红未变（5 条）；② `CompilerScope` 栈守卫 ⇒ 4 旧 + 4 新 = 9。判词：**"记录的刷新点应当由'图被交付那一刻'的 owner 决定，而不是由'当前有没有 pass 在栈上'决定"**；机制当时已整笔回退（枝回到 `d2eab74ee4`）。

## 本卡的目标（就是那句判词的下半句）
1. **先给读数**：`git grep -n 'oper.*edge\|OperEdge\|operEdge' -- src` 找出现行的 `oper` 边记录/提交路径（文件:行 + 用途），并说明"图被交付那一刻"的入口在哪（`commit` 路径上的哪个函数）；
2. 在**那个入口**做一次提交检查（**owner 决定刷新点**，不是"栈上有 pass"），使 `oper` 边在提交后**与图中的实际边一致**；
3. 若读数显示"已经在这个入口做过" ⇒ 报"已成立，无活可做"+依据，别为做而做。

## 判据
- 读数：`feat/opt/commit_checks`（或它所在计划）在**干净尖**与**枝尖**各一次，贴 `[SUMMARY]`；差异逐条解释；
- 对 `2026-11-30-promotion-93-reds.tsv` **四行**逐名比新增红 0；
- 探针零残留、`status` 空；
- 交回：`oper` 边的入口与现在的刷新点（文件:行）、改法一句、两组读数、逐名比。

## 边界
- 排在 `task-374` 第 1 笔之后做（同一棵树，别并行）；只动提交/记录路径；不改超时/期望/`known_fail`。
- **不许**把"5 入口标记"那条已回退的机制再搬回来 —— 除非读数证明它就是 owner 的入口。

## task-547 [B] pending

- revision: 1
- ownerId: -
- blockedBy: -
- writeScopes: src/compile/src/ssa, src/compile
- branch still present: -
- subject: SSA 分支汇合：汇合点的版本写对（`D-1130-104`，排在 fannkuch 之后）

**决策者 `D-1130-104` 点名：SSA 分支汇合。已有车道接活，不开新枝。** 排在 `task-541`（fannkuch 死循环）之后。

## 目标
SSA 路径上**分支汇合（join）**的那一处：`branch_join` 一族的语义/形状（`feat/linear`、`feat/compile` 里有 `branch_join.*` 用例），把"两路值在汇合点各是什么版本"写对。

## 动手前
1. `git grep -n 'branch_join\|join' -- src/compile/src/ssa` 给出现行的汇合实现（文件:行）；
2. 干净尖上跑 `test/plans/feat/linear/`（或 `branch_join` 所在计划）+ `feat/compile`，贴 `[SUMMARY]`；
3. **`task-541` 修完后**先读它的修点：若 fannkuch 的根因就是汇合/版本接错，本卡可能改成"把那条修法推广到 join 一族"——**先看读数再定**。

## 做
- 一处一处落，每笔单独提交、每笔编译（`BUILD_EXIT=0`）；语义按汇合点的应有含义写，**不为让用例变绿改断言**。

## 判据
- `branch_join.*` 一族全绿（逐名贴）；`feat/linear` + `feat/compile` 对 pg93 四行**新增红 0**；
- 探针零残留、`status` 空；
- 交回：`branch_join` 相关行号表、每笔 `numstat`、两组读数、逐名比。

## 边界
- 不新开枝（闸门 40/40）；`src/stdlib/graph.cml` 归其它车道；不改超时/期望/`known_fail`。

## task-551 [C] in_progress

- revision: 2
- ownerId: 65fffd01-67f0-4ffd-ba10-5f3e7d13b0a8
- blockedBy: -
- writeScopes: -
- branch still present: -
- subject: 两条落后超 100 笔的 lane 枝：认领、内容核对、换底或存档后删的判词

**来源：oversight 提醒（两条 lane 落后超 100 笔）。只读 + git，不上构建机（宿主 load 75）。**

枝：
- `lane/arrangeable-one-answer`（落后 integration 104）
- `lane/canonical-walk-termination`（落后 101）

## 每条要出的读数
1. **有没有人认领**：`git log -1 --format='%h %ad %s' <枝>`；`git for-each-ref --format='%(refname) %(committerdate:iso)' 'refs/heads/lane/*'`；`git grep -n '<枝名>' -- internal/backlog.md internal/reports`。结论只写"有人（谁）/ 没人"。
2. **内容是否已被 integration 吃掉**：`git cherry origin/integration <枝>`、`git range-diff origin/integration...<枝>`（换底过就按 patch-id），逐笔给"已在 / 只在它"。
3. **判词**：
   - "没人 + 内容已被吃掉" ⇒ 判**存档后删**：给 `archive/<枝名>-<日期>` tag 名与删除命令（**不执行**）。
   - "有人 或 内容只在它" ⇒ 判**换底**：给相对 integration 的冲突预检（`git merge-tree`），点名谁该换底。

## 边界
- 只读；临时目录建在 `D:\Temp` 下的专用根（如 `D:\Temp\parked-probe`）并写清单；**不删枝、不打 tag、不推、不碰任何工作树**；
- 结论与命令交回由协调者批。

## 交回
两条枝各一段：认领状态 / cherry 逐笔 / 判词 / 要执行的确切命令（不执行）；`status` 空。

## task-553 [B] in_progress

- revision: 2
- ownerId: 6c6a265a-7ab7-4b87-81e6-ed36ec3bc25d
- blockedBy: -
- writeScopes: src/compile/src/gir
- branch still present: -
- subject: SSA 分支汇合：臂里写过的每个 var 各占一个汇合输出（D-1130-074/121）

**决策者 `D-1130-121`（承 `D-1130-074`）**：SSA lowering 里“分支臂里写 var”的表示 —— **分支汇合与循环同一规则带一张列表：分支自身的值之外，每个在任一臂里写过的 `var` 各占一个汇合输出（多出口）**。

## 语义依据（已定，不需要再问）
- 设计原则第 194 行：`var` 是**重新绑定的名字**，编译器化成**值之间的连线**；SSA 里臂写 `var` 的**表示归实现**。
- **“落回 cell”不取**：SSA 路的目的就是取代 cell，12-02 翻默认要它自己能降。
- “值槽已被机器状态元组占满”是**要多出口**的理由，不是塞进一个槽的理由。

## 现状读数（`lane-ssa-residue`，只读）
- `test/cases/**` 4266 文件里“用户分支臂里写循环携带 `var`”**只有 1 处**：`compile/var/loop_branch_write.cml:22-26`（`total` 在 if/else 两臂里写），今天**落 cell 就通过**（`expect_exit=0`、`assert out==='22'`）。
- 需要**值槽**的只有 SSA 路：`fannkuch --lowering ssa` 实测拒绝 `does not handle a branch arm yet: the var nperm`（`:53/:54/:55`）。
- 对照形状 6 处（读在值分支臂、写在体级），默认 lowering 落 cell 通过。

## 判据
1. `fannkuch --lowering ssa` **不再**拒 `a branch arm`，且输出与默认 lowering **一致**（逐行比，不只看 exit）；
2. `loop_branch_write --lowering ssa` 输出 `22`、`exit 0`，与默认同；
3. `feat/linear` 整层对 pg94 红表逐名比**新增红 0**；`feat/compile` 同；
4. 臂里写多个 var、只在一臂里写、两臂写同一 var 这三种形状至少各有一条读数（可以临时探针，不留在树里）；
5. 每臂写过的 var 在汇合处**各占一个输出**（贴 `std::jgir` 里 JOIN 的输出数与名字）。

## 边界
- 只动 SSA lowering（`src/compile/src/gir/**` 的 `ssa_env.*` / `builder_control.*` / `builder_variables.*` 一带）；**不改默认 lowering 的 cell 行为**。
- 不加 `known_fail`、不改超时/断言、不碰 `pools-red`/`mm-capacity`。
- 排在 `task-541`（fannkuch 死循环）之后做。

## 交回
五条读数（含 `std::jgir` 的 JOIN 输出清单）+ `numstat` + 新枝尖 + `status` 空。没读数不算完成。

## task-556 [C] in_progress

- revision: 2
- ownerId: 3926ebe5-27c0-43df-9470-8154ae37e9b0
- blockedBy: -
- writeScopes: src/stdlib/onnx, src/stdlib/tensor
- branch still present: -
- subject: C4 零值：zeroOfType 作为 Evaluator 成员，元素类型走 tensorFactsOf

**C4 的"零值"一格**（论文项）：导出器里给 tensor 类型造零值，不许用 `elemTypeOf`，要用 `tensorFactsOf`。这是之前只做到一半的活（半成品补丁在仓外 `D:\Temp\cap-probe-uncommitted-zeroOfType.patch`，5724 B，可复用）。

## 已知的正确写法（照它做）
- `zeroOfType` 必须是 **`Evaluator` 的成员**（`Activation` 在 `src/stdlib/onnx/exporter.cpp:257` 是它的**缩进成员类型**，成员声明 `:266-275`）；
- 元素类型从 **`tensor::ops::tensorFactsOf(ty)`**（`src/stdlib/tensor/type.h:80`，`TensorFacts` 在 `:58`，字段 `dtype`/`shape`）取 `dtype`；
- 再按 dtype 调 `toSlot<bool/int32_t/int64_t/float/double>(0)`（或等价的标量构造），最后 `Value::constant(slot, ty)`（`src/stdlib/onnx/value.h:74`）；
- **禁止** `elemTypeOf`（那是旧路，语义与 `tensorFactsOf` 不一致）；
- 标量（rank-0）与数组都要能造（`value.h:14` 说 Scalar 是 rank-0 ONNX tensor）。

## 判据（都要读数）
1. 构建通过（`BUILD_EXIT=0`）；`zeroOfType` 有**至少一个真实调用点**（不是死代码）——说明接在哪条规则上、为什么是那里；
2. 该调用点对应的**一条既有用例**跑通（贴 `[PASS]` 原文 + 用时），且**不新增红**：`onnx.plan.toml` 整层对 pg94 三条红（`editview.sec2_log`、两条 `transpose_loop_escape.*`）逐名比 **新增红 0**；
3. `toSlot` 的分支**每条都有读数**：至少两种 dtype（例如 `f32` 与 `i32`）各造一次零值，贴出得到的 `Value` 的 dtype 与 shape（用 `std::jgir` 或临时打印，跑完删）；
4. `feat/modules` 或该模块所属层 `-Tier fast` 新增红 0（若跑得动；跑不动就说明为什么）。

## 边界
- 只在 `src/stdlib/onnx/**` 与必要的 `src/stdlib/tensor/**`；**不动白名单/`gpu-plans.exceptions.txt`/断言/`known_fail`**；不碰 `pools-red`（`lane/kinds-oper` 在用）。
- 半成品补丁里的东西**逐段核过再用**，别整块套（那份里有过 `zeroOfType` 放错命名空间导致 `BUILD_EXIT=1` 的先例）。
- 交回：修点（文件:行）+ 调用点 + 四条读数 + `numstat` + 枝尖 + `status` 空。

## task-557 [B] in_progress

- revision: 2
- ownerId: 29e53810-f308-47a8-9ac4-6fcec2f4fba9
- blockedBy: -
- writeScopes: src/kernel/runtime/graph_edges.cpp, test/cases/runtime
- branch still present: -
- subject: 可见性检查扩到"区域内普通节点被区域外读"（D-1130-125 ①）

**决策者 `D-1130-125` ①**：把“区域可见性”规则从“只审被读方是 `Port`”扩到“被读方是**任何住在区域里的节点**”。**独立一笔，不必等 `export_collect_reverse` 的修点定下来。**

## 现状（只读调查结论，带行号）
- 该拦的函数：`src/kernel/runtime/graph_edges.cpp:1235-1268`（`EdgeChecker` 的 region 可见性规则），由 `validateRuntimeGraphEdges`（`:985-1010`）在提交时跑。
- 它检查的性质：节点读到的 **`Port`** 必须是自己所在区域可见的（`:1251-1254` `portRegion = graph.nodeRegion(input)` / `graph.regionIsVisibleFrom(portRegion, input, ref)`）。
- **漏的原因（`:1247-1250`）**：
  ```
  if (!inRange(input) || input == kInvalidNodeRef || kindOf(input) != GCNodeKind::Port) continue;
  ```
  ⇒ 被读方若是**普通节点**（例如 `:op/ge_l` 的 Oper，kind=11）就不进判据 ⇒ “区域内部算出来的值被区域外的边读到”**没有任何检查覆盖**。

## 要做的（一处判定，不另写一份）
1. 在**同一条**规则里把判据扩成：**被读方 `input` 住在某个区域里时，读它的节点必须在同一区域、或在该区域的内层**（用现成的 `regionIsVisibleFrom` / `nodeRegion`，**不许**复制一份新的可见性逻辑）；
2. `Port` 的既有行为**不变**（`Port` 也要走同一条判定，别把它摘出去）；
3. **最小负例**：一个最小程序/图，造出“区域内部节点被区域外的边读到”，期望**具名拒绝**；判词必须点名**图、被读节点、读它的节点、区域**（例如 `runtime graph '<name>' reads 'g5n18' (region 7) from 'g5n30' outside it` 的形状）；先手工跑确认原文，再进计划；
4. **不许**加 `known_fail`、不许改既有断言的期望、不许改超时。

## 判据（都要读数）
1. 最小负例：修前**不拒绝**（或不具备该拒绝）、修后**具名拒绝**，两段原文都贴（修前那段可以把检查临时关掉跑一次，或引用它在基线尖上的行为）；
2. **整层快层**（`test/plans` `-Tier fast`）在修后跑一次：`[SUMMARY]` 原文 + **新增红逐条列出**（决策者要求：这些红是“今晚这类越界边的其它实例”，**逐条列、不当回归掩掉**）；同时给出每条的形状（哪个图、哪两个节点、哪个区域）；
3. `feat/modules`/`feat/compile` 若被波及，同法列出；
4. `status` 空、`numstat`、枝尖。

## 边界
- 只动 `src/kernel/runtime/graph_edges.cpp`（必要的话加负例用例/计划文件）；**不动 `camel-remote`/钩子/闸门**（元层）。
- 不碰 `pools-red` 之外的车道树；不推。
- 若扩规则后**合法程序被拒**（假阳性）⇒ 立刻回退这一笔，交读数（这是“先在尖上空跑、会拒掉合法东西就先修检查”的规矩）。

## task-558 [B] in_progress

- revision: 2
- ownerId: 38d13dae-687c-4548-a80f-842cec985a92
- blockedBy: -
- writeScopes: src/kernel/runtime, src/compile
- branch still present: -
- subject: E8：提交路径对程序规模超线性（n^2.3），修成只碰受影响的图（D-1130-126）

**决策者 `D-1130-126` ①：E8 立项修，排在今天最前面几件之一。**

## 为什么（读数，已量在三档）
`--commit-check all` vs tiered，同机同档 3 次取中位：
```
n:        100       1 000      10 000      100 000
tiered:  40.6 ms   80.3 ms   1 027 ms   234 970 ms
all:     39.9 ms   68.6 ms   1 040 ms   277 885 ms
```
- **`tiered` 不随“受影响的图固定”而平**：n 从 10⁴ 到 10⁵（×10）耗时 **×229（≈n^2.3）**；
- `all/tiered` 只差 **1.18×** ⇒ 不是 `--commit-check` 的锅，是**提交路径本身**；
- **这是缺陷，不是量具问题**：选择性提交在“受影响的图固定、程序变大”时本该近乎不变。

## 要做的（照 `a4_permute` 那次的查法）
1. **在 n=10⁴ 与 n=10⁵ 各打一次逐段计时 + 调用次数**（同一份代码、同一次构建，两档各跑一次；探针只在排查时留，交回前撤净）；
2. 找出**随程序规模走**的那一段（以及它被调用的次数——注意可能是“按图数量线性 × 每次按程序规模”这种乘积）；
3. 修成**只碰受影响的图**（不是“把循环写快点”，是“别按整程序规模做”）；
4. 与 `task-545`（`commitViolation` 提交内复用）**同一片代码**——你正在做那件，**两件合在一起看**，但**各自一笔提交**。

## 判据（都要读数）
1. **修后三档计时**（n=10²/10³/10⁴/10⁵，同机 3 次取中位）：`tiered` **近乎持平**，或至多**线性且斜率小**（给出斜率与决定系数或最小/最大比）；
2. `all` 的行为**照常**（不许为了压 tiered 把 all 也改掉；给出修后 all 的三档读数）；
3. **逐段计时前后对照表**：哪一段从“随程序规模”变成“只随受影响图”；
4. **修好后再取 10⁶ 那一档**（能跑就跑、跑不动就写“仍跑不动 + 卡在哪一段”）；
5. 该路径上的既有用例不新增红（`feat/opt`、`feat/linear` 所在层对 pg94 三条红逐名比 **新增红 0**）。

## 边界
- 探针与生成器（`D:\Temp\e8\gen-commit-scale.mjs`、`run-e8.ps1`）**不进树**；跑完撤净、`status` 空。
- 不改 `--commit-check` 的判据、不改计划里的层级/超时、不加 `known_fail`。
- **论文图在修好前不画**（这条也写进交回，别让读数页先出图）。

## task-559 [C] in_progress

- revision: 3
- ownerId: 29e53810-f308-47a8-9ac4-6fcec2f4fba9
- blockedBy: -
- writeScopes: src/kernel/runtime/draft_regions.cpp, src/kernel/runtime/draft.cpp, src/kernel/include/camel/runtime/branch_draft.h
- branch still present: -
- subject: 区域形参口属于其区域：setRegionPorts 中央写区域（替代 loop.cpp 治标）

**决策者 `D-1130-128` 定：以"区域的形参口属于它的区域"为准，不做 `loop.cpp` 治标那笔，直接治本。**

## 为什么不做治标
让 `LoopView::externalInputs()` 容忍"口落在 body"这个错误区域，等于**给错答案开第二条路**：可见性（`regionNodes`）、外部输入（`externalInputs`）、导出（`Evaluator`）三个读者会对"口属于哪个区域"得到不同答案，而这个概念只能有一个答案。

## 根因（打印出来的）
- `draft.cpp:1364-1366`：`bodyKind = kind==Data || kind==Port` ⇒ **Port 一律落 region 0（body）**；`init.region != 0` 是唯一出口；
- `addPortNode`（`draft_construct.cpp:201-210`）**不传 `init.region`**；`setRegionPorts`（`draft_regions.cpp:101-110`）**只写端口表、不写节点区域**；
- transpose 路径 `pullback.cpp:5639/5641` 因此没有区域；正着建的前端有 `builder_control.cpp:3610-3612` 的 `setNodeRegion(nodeIdOf(port), part.region)`，所以 `captures=1` 正确；
- 旁证：`branch_draft.h:93-101` 的 `addRegionPorts` 同样漏写，**当前无人调用**。

## 要做的（一笔）
1. `GraphDraft::setRegionPorts`（`src/kernel/runtime/draft_regions.cpp:101`）**中央**把每个口写进它的区域（对前端幂等，前端已经自己写过也不变）；
2. **删掉** `src/kernel/include/camel/runtime/branch_draft.h:93-101` 的无用助手 `addRegionPorts`；
3. **同笔改准** `draft.cpp:1364` 的注释：常量属于 body；**口属于它所在的区域**（执行与否与区域归属是两件事，旧注释把后者带错了）；
4. 不碰导出器、不碰 `walk.cpp`、不改 `externalInputs`。

## 判据（都要读数）
1. `camel test/cases/modules/onnx/export_collect_reverse.cml` → **`RC=0`**、stdout `collect_reverse value=9.0`、stderr 无 `unbound parameter`；
2. **整层 fast**：`[SUMMARY]` 原文 + **新增红逐条列**；**新增红必须为 0**（硬门：若新增红且与口的区域相关 ⇒ **立刻回退这一笔**并把读数交回）；
3. `test::loop_inputs`（`captures_constants.cml`）`captures=1`、`state=1` **不变**；
4. `export_collect_reverse_refused_by_name`：若它因能力具备而转绿 ⇒ **按 `D-1130-128` 摘掉那条"拒绝"期望**（改成"现在能导"的断言，不加 `known_fail`、不调超时）；若仍红 ⇒ 原样保留并说明原因；
5. `onnx.plan.toml` 整层对 pg94 三条红逐名比新增红 0；
6. `status` 空、`numstat`、枝尖。

## 边界
只动 `src/kernel/runtime/draft_regions.cpp`、`src/kernel/runtime/draft.cpp`（注释）、`src/kernel/include/camel/runtime/branch_draft.h`（删无用助手）；不推；`pools-red` 归你。

## task-561 [B] in_progress

- revision: 2
- ownerId: 29e53810-f308-47a8-9ac4-6fcec2f4fba9
- blockedBy: -
- writeScopes: src/compile/src/gir, src/kernel/execute
- branch still present: -
- subject: module-ref — 遍声明成为模块导出的函数值（std::opt/nvm/macro 可当值、可调用）

事项 module-ref。车道 lane-kinds-oper，树 D:\Projects\Camel-wt\...（该车道自报）。

范围：编译器侧条件化（有 executor 才 declareNativeOperator）+ std_pass_call.cpp 加 std:opt/std:nvm/std:macro 三条 executor；按 D-1130-242④ 删 builder_modules.cpp 跳过 passDeclarations 的分支、把 builder.cpp:1042 的注释改成现行说法。

判据：两条用例 PASS（let p = std::opt；import { opt } from std; let p = opt）；pass_as_value 11/11/0；git grep 'not an entity the module exports' 零命中；--changed 新增红 0；diff --stat 干净；status 0；不推；不许 --no-verify。

## task-562 [B] in_progress

- revision: 2
- ownerId: a96769e6-25a8-4c8a-92b1-6056b742fc3f
- blockedBy: -
- writeScopes: test/cases/probe/ssa-residue, test/plans/feat/probe/ssa-residue
- branch still present: -
- subject: ssa-default-path — extract 的两条最小形状钉成回归用例，换底到现尖取干净读数

事项 ssa-default-path。车道 lane-ssa-residue。

已交的用例与计划：test/cases/probe/ssa-residue/extract_sync_fork_{map,nested}.cml + test/plans/feat/probe/ssa-residue/extract_sync_fork.plan.toml（id regress.extract_sync_fork，5/5 PASS）。

本卡：换底到 origin/integration 尖端（! 只按补丁正文判，正文变就 abort 报协调者），换底后重算 coverage 与 AST 并单独一笔；判据 = 两 repro exit 0 且 stdout sha256 相同 + 5/5 + --changed 新增红 0 + diff --stat 干净 + status 0 + 不推 + 不许 --no-verify。

## task-563 [B] in_progress

- revision: 2
- ownerId: fdb3d860-bcd9-49ba-ab57-fc793cf66f92
- blockedBy: -
- writeScopes: src/stdlib/graph, test/plans/feat/modules
- branch still present: -
- subject: iv-block-commit — iv 十四笔的提交层合体枝，压平六条红后进车

事项 iv-block-commit。车道 lane-backend-speed，树 D:\Projects\Camel-wt\inline-use-gate。

枝 lane/iv-block-commit@bbd4ace0e4（cherry-pick 四笔 + rebase 18 笔干净）：三计划 92/89/3，AST 三条已绿；剩 nullable_argument_not_plain / nullable_argument_not_generic（改用例产生侧 + 补一条隐式来源用例）与 fusion_group.profile.none（预期重录，提交信息写清 7 次分配各是什么，经决策者 D-1130-245 批准）。

判据：三计划 92/92/0；--changed 新增红 0；diff --stat 只含两枝文件；status 0；不推；不许 --no-verify；不动 D:\Temp\w4。

## task-564 [B] in_progress

- revision: 2
- ownerId: 3926ebe5-27c0-43df-9470-8154ae37e9b0
- blockedBy: -
- writeScopes: test/tools/run-tests.mjs
- branch still present: -
- subject: case-threads — 注释去过程痕迹后重起车，核 python3 CPU 不超令牌

事项 case-threads。车道 cap-probe。

枝 lane/case-threads@89a6a1302f（run-tests.mjs 四处过程痕迹改成代码做什么，钩子正常通过，--changed 45/45 零红）。装车时核 python3 的 CPU 不超过它持有的令牌数并贴原文（D-1130-241），落地即报 sha 供晋级 98。落地后再做 docs-examples-self-contained 的收尾（三检查×2、基线对照、--changed）。

## task-565 [B] in_progress

- revision: 2
- ownerId: fbbd5ca3-067e-414c-96c5-d5283f870f88
- blockedBy: -
- writeScopes: internal/reports
- branch still present: -
- subject: merge-throughput — 合并位成批装车与晋级：撤未交回的枝、按签名分因

事项 merge-throughput。车道 seat-merge-1 / seat-merge-2。

1 号：车 A = 9 条去掉 e8-heldgraph+inline-variadic 与两条 main-reverse，基取现尖；车 B = 车 A + 两条 main-reverse；ast_record_changed 当合并痕（按合并树重录成一笔，做不成停手报）；kinds-oper/function-value-signature 未交回不进车；case-threads 落地即报。
2 号：晋级 97 已落（develop=3353f7585b），case-threads 一进 integration 就当轮起 98（promote start --publish，--accept-missing 七条），新红逐名比，有红先贴。

## task-566 [B] in_progress

- revision: 2
- ownerId: f0a1ecde-d416-4b89-a7fe-ea6dbb579619
- blockedBy: -
- writeScopes: src/stdlib/tiles/src/module.cpp, docs
- branch still present: -
- subject: devices-warning — 落主机时的警告合入，并补 --devices 1 的空卡读数

事项 devices-warning。车道 lane-misc。

枝 lane/devices-warning@061edbdd3b（tiles module.cpp +20/−4、三处文档）：tiles 计划 90/84/0/6，两条新用例 PASS，--changed 3169/3158/2（pg6 那对基线红），docs_links 27/27。装车时记 device_startup.one_device_named_missing 因 8 卡全占而 SKIP（等空卡补读数，skip_unless 不动）。

## task-567 [C] in_progress

- revision: 2
- ownerId: a96769e6-25a8-4c8a-92b1-6056b742fc3f
- blockedBy: -
- writeScopes: internal/reports
- branch still present: -
- subject: batch — 把 ssa-residue 的一条枝按事项拆成四条（铁律 31）

事项 batch：ssa-default-path / w8-saturation / find-race-lowering / opt-budget。车道 lane-ssa-residue（枝就是它的）。

按铁律 31 把 lane/ssa-residue@637a5eb30c 按事项拆成四条枝，**在固定起枝点上做**（cherry-pick，不用 rebase 改历史）：
1. lane/w8-saturation（事项 w8-saturation）：06180ba36d、11d68d4336、ec21cd2185（extract 两处修 + 回归用例）
2. lane/find-race-lowering（事项 find-race-lowering）：c31704d451、f0cf32e4ae、92dc36c798、48d5f0bb7a（each 停止规则）
3. 事项 opt-budget：eb1c462e8a、c9cf6377b0（内联预算按行为 + 退役测量内联大小的导出拒绝）
4. lane/ssa-default-path（事项 ssa-default-path）：86fe024265、771fe31e4b（fannkuch 探针移出测试树）、59f5e2ace3、a6836edee1 的门禁部分（若含 record 页则只留代码部分）

丢掉：所有 subject 以 `record:` 开头的提交、生成物重生成（internal/reports/README.md、test/selection/coverage-table.json、ast_hashes.txt 全量重录）；`dm/each-syntax` 那 7 笔（3215397e62/d82591e9e7/3f612201fc/6b94891bd8/f4e83b8bcd/7e1be65372/448b24bc98）不复制到任何新枝。
判据：四条枝各自 status 0、diff --stat 只含该事项文件、--changed 新增红 0（与 pg96 逐名比）、块内无 record: 提交（git log --format=%s 自查）、不推、不许 --no-verify；报一张 commit → 事项/枝 的对照表，放不下的提交停下报我。

## task-568 [B] in_progress

- revision: 2
- ownerId: a96769e6-25a8-4c8a-92b1-6056b742fc3f
- blockedBy: -
- writeScopes: src/kernel/runtime/writings_extract.cpp, test/cases/probe/ssa-residue
- branch still present: -
- subject: w8-saturation — extract 的两处守卫与最小回归用例（拆枝交付）

事项 w8-saturation。车道 lane-ssa-residue（拆枝来的三笔：06180ba36d、11d68d4336、ec21cd2185）。

内容：`rewrite::extract` 两处守卫（链位只在 replacement 没有链位时调用；汇 `wait` 前查 `to` 的输入是否含 `node`，只挡直接一环）+ 两条最小图的回归用例（regress.extract_sync_fork）。

判据：两条 repro exit 0 且 stdout sha256 895DCB97…F8F167 与程序原样跑 fvm 逐字节相同；regress.extract_sync_fork 5/5；--changed 与 pg96 逐名比新增红 0；diff --stat 只含本事项文件；块内无 record: 提交；status 0；不推；不许 --no-verify。

## task-569 [B] in_progress

- revision: 2
- ownerId: d161bc59-f353-41de-a201-dbc17a8429c7
- blockedBy: -
- writeScopes: test/plans/probe/ssa-path-write
- branch still present: -
- subject: find-race-lowering — SSA 探针读今天的拒绝，缺陷挂 C-1130-247

事项 find-race-lowering。车道 lane-witness（witness 那一笔 bcf0906fb8 已就位并排进车）。

内容：两条 fannkuch SSA 探针改成断言今天的具名拒绝（expect_exit=1 + 原文子串 :53:9/:54:9），注释三句（这是缺陷/条目待登记/修好后改回 expect_exit=0 与参考输出两行）。缺陷条目已登记为 backlog C-1130-247。

另：本条事项还会来拆枝的四笔（each 停止规则：c31704d451、f0cf32e4ae、92dc36c798、48d5f0bb7a），到货后另立判定。

判据：该计划单跑两条 PASS、无新增红（legacy 那条 load>8 判负载、≤8 才判新红）；不加记录页；不改断言凑绿。

## task-570 [B] in_progress

- revision: 2
- ownerId: a96769e6-25a8-4c8a-92b1-6056b742fc3f
- blockedBy: -
- writeScopes: src/stdlib/opt.cml, test/plans/feat/opt
- branch still present: -
- subject: opt-budget — 内联预算按行为读，退役测内联大小的导出拒绝

事项 opt-budget。车道 lane-ssa-residue（拆枝来的两笔：eb1c462e8a、c9cf6377b0）。

内容：内联预算按行为读（不按它恰好留下的节点数）；退役那条"通过错误门测量内联大小"的导出拒绝。

判据：两笔各自 diff --stat 只含 opt/inline 相关文件；--changed 与 pg96 逐名比新增红 0；块内无 record: 提交；status 0；不推；不许 --no-verify；报读数原文。

## task-571 [B] in_progress

- revision: 2
- ownerId: a96769e6-25a8-4c8a-92b1-6056b742fc3f
- blockedBy: -
- writeScopes: src/compile/src/gir, test/plans/feat/compile
- branch still present: -
- subject: ssa-default-path — 探针移出测试树，拒绝诊断指名那堵墙

事项 ssa-default-path。车道 lane-ssa-residue（拆枝来的：86fe024265、771fe31e4b 探针移出测试树；59f5e2ace3 拒绝指名到墙；a6836edee1 里属于代码/用例的部分）。

内容：fannkuch 探针从测试树移出并说明为什么；拒绝诊断指名"名字跨不过去的那堵墙"而不是它先跨过的第一个区域。

判据：diff --stat 只含本事项文件；--changed 与 pg96 逐名比新增红 0；块内无 record: 提交、无生成物重录；status 0；不推；不许 --no-verify；报读数原文。

## task-572 [B] in_progress

- revision: 2
- ownerId: dfbfcd2e-73c8-459f-885c-294fb9627029
- blockedBy: -
- writeScopes: src/stdlib/std/prl
- branch still present: -
- subject: prl-handoff — 拆成三条：work-first join / region 故障 / stats 参数

事项 prl-handoff。车道 lane-editview-a（正在拆枝：方案 1）。

目标形态：lane/exit-fork-handoff 只留事项 A（5057d4e627+dacc518b00 合成一笔：hand 调用默认开 + work-first join + 故障按程序顺序报）；lane/prl-region-fault 单独（d17b971744：faulted activation 不再把 worker 留在 region）；lane/prl-stats-param 单独（996ad41f38：std::prl 的 stats 遍参数，prl_stats.plan.toml 是用例随它走）。

判据：三枝各自 status 0、diff --stat 只含自己文件、--changed 与 pg96 逐名比新增红 0、不推、不许 --no-verify；报三 sha 与各自读数；建议装车顺序 A→C→B。

## task-573 [C] in_progress

- revision: 2
- ownerId: 2fe88d5f-416a-4fdd-ba0d-1c6fcb622653
- blockedBy: -
- writeScopes: internal/tools/host
- branch still present: -
- subject: test-throughput — 合并位在构建机上 install（camel-run + host-tokens）并自检

事项 test-throughput。车道 seat-merge-2（install 由合并位做，D-1130-248）。

按 internal/collab/merge-seat.md §6：在构建机上从干净检出（13625a1cf9 或现尖）跑 bash internal/tools/host/camel-run.sh install（tmp+mv 原子替换，正在跑的 run 不受影响），然后 camel-run status 与 camel-run self-test。

交回：installed <sha> … 一行原文、selftest: N checks, 0 failed 一行原文、以及检查命令原文（git log -1 的 sha、git status 是否干净）。不改任何源文件、不推分支；装完立刻报，我让杂项车道取装后读数。

## task-579 [C] in_progress

- revision: 4
- ownerId: f0a1ecde-d416-4b89-a7fe-ea6dbb579619
- blockedBy: -
- writeScopes: test/plans, test/selection
- branch still present: -
- subject: test-kinds — 四类单一定义与探针计划的归位

事项 test-kinds（`feat/`、`regress/`、`perf/`、`stress/` 四类与 `test/tools/plan-kinds.mjs` 单一定义）。探针计划要放在 `test/plans/feat/probe/...` 才会被 `--changed` 选中（`test/plans/probe/` 除点名外不在选型规则里）。

**第一批已交回**：枝 `lane/test-kinds-probe-plans @ ace9481cbc`（7 文件）把 5 个常驻计划（`dpack`、`dpack5`、`index_axis`、`refleak`、`rule_branch`）搬到 `test/plans/feat/probe/`，计划 id 与条目名未改；`--changed --list` 能选中、`plan-kinds --check` 0 problem、红绿不变（28/4/0/24，慢层 8/8/0）、20 条 case 路径全在；`scripts/plan-inventory.mjs` 2 行 `SLOW_PLANS` 路径随之改（不改则 stale）、`refleak` 搬后暴露的 3 处注释 trace 已按"只讲事实"重写、`coverage-table.json` 留给合并时重生成。

**判据勘误（以工具判据为准，不以本卡为准）**：本卡原先写"`moved-entries.json` 要记旧名→新名"，**对"纯路径搬迁、条目全名不变"这种情形是错的**——该表判据是"被移动条目的旧名必须消失"，加 `old == new` 行会判红；实测 `check-moved-entries` `7722 entries before, 7722 after: the batch holds`、exit 0 即合格。**只有真改名（如 `t301_tangent` 去掉工单号）才需要该表的行。**

**下一批（待点名）**：① `block_footprint`、`editview_draft_type`、`frame_header` 三个常驻搬迁；② `t301_tangent` 改名 + `moved-entries` 真行；③ B 组基线红（`gate.plan_inventory`/`gate.case_ledger` 报两个新 `.test.mjs` "no plan names it"）清掉后，同一批跑一次证明转绿。

## task-581 [B] in_progress

- revision: 4
- ownerId: dfbfcd2e-73c8-459f-885c-294fb9627029
- blockedBy: -
- writeScopes: src/compile/src/gir
- branch still present: -
- subject: refusal-scope — 循环里写的拒绝范围收窄（297f59bec6 误伤三条）

事项 refusal-scope（挂 `internal/work/ssa`）。来源：`lane-arrangeable` 的 `297f59bec6`（"写点跨过表达式位置的 LOOP 就拒"）**范围过宽**，`--changed` 三条新红（`var.loop_carry_nested`、`probe.max_reverse.nvm`、`probe.avg_reverse.nvm`）。那笔已摘，multi-exit 主体按 `d8fe710e07` 落地。要做：把条件收窄成"仅当该名字在**外层**还要被读/写"的更窄一类；**不是**取消拒绝。边界：只动 `src/compile/src/gir` 一处判定 + 一条新用例。判据：①三条误伤逐条 `[PASS]`；②`ssa_lowering.plan.toml` 全绿 + fannkuch 四条具名拒绝仍成立；③`--changed` 新增红 0；④一条"该拒仍拒"最小用例。

## 停点（2026-12-02T10:35，静窗前暂停）
枝 `lane/refusal-scope-narrow`，树 `D:\Temp\ssa-cmp`（池位 `ssa-cmp`），tip **`1b3aaaa265`**，`status -uall` **0 行**，**零代码改动、零提交**，未推、未换底。探针在手边：`D:\Temp\probe-581\`（9 个 `.cml` + 一份临时计划）。

## 已测形状（tip 原样、`--lowering ssa`、values 也断言）
绿：单层表达式循环（值用/值丢，均 3/3 正确）｜单层丢值 + 外层读｜语句循环里写 + 外层读｜两层**都丢值**（=`loop_nested.cml`）｜内层丢值+外层用值｜单层用值且体内读。
**hang（20 s 超时，复跑同样）**：两层、内层体写外层 `var`、**内层循环的值被用** —— 外层用值（P1）与**外层丢值（P4）都挂**；内层丢值（P3）绿。
⇒ 分界指向"**写点所在的最内层表达式循环，其自身的值被使用**"，而不是"跨过任何表达式循环"。但单层同形状（A）是绿的 ⇒ 还需"该名字要跨出**至少两层**循环头"这一半才能排除 A（否则 A 会被新拒）。

## 唤醒后的下一步（按序）
1. 探两条边界再定判据：**Q1** 两层但名字只跨内层一头（声明在外层体内、内层之后读）——验"≥2 头"这半；**Q2** 外层是语句循环、内层表达式+用值（名字跨两头）——验"外层是语句循环是否也挂"。
2. 若 Q1 绿、Q2 挂 ⇒ 条件 = `跨≥2 个循环头 && 最内层循环是表达式位置且其值被使用`。**"值被使用"的判定**：`builder_expr.cpp:481-489` 用 `GCT::kDiscardName` 记 `discardedValues_`；`let _ = loop …` 的 VARI 名字节点即 `GCT::kDiscardName` ⇒ `scanBodyForSsa` 里可据"声明名是 discard 名且初值是 LOOP"把该 loop 记为**值未使用**，`OpenRegion.expressionLoop` 取 `LOOP && !statement && !值未使用`（改 `builder_ssa.cpp:104-112`、`:334-340`，`declares` 分支 `:342-383` 先记）。跨头数按 `use()` 里 `regions` 的 LOOP 头计数（`declaredIn[decl] != depth` 那支已在遍历 regions）。
3. 判据 ①②③④ 全跑，greens/reds 逐条贴原文；每步一提交，不推、不换底。

## 待裁定
①判据 4 的新用例必须挂计划才跑："不碰 `test/plans`（元层）" vs 加**纯增量**的新计划文件，取哪个？②池位租约 12:17 到期，续不续。

## task-582 [B] in_progress

- revision: 3
- ownerId: f0a1ecde-d416-4b89-a7fe-ea6dbb579619
- blockedBy: -
- writeScopes: scripts/rewrite-backtick-format.mjs, test/cases, docs, test/tools, src/stdlib
- branch still present: -
- subject: misc-1130-252 — 字面格式串一律改模板字符串（1563 处/709 文件，按目录分车）

决策者 `D-1130-252` + `D-1130-253`（范围扩大；设计原则插值那条已补，`fsh-dev 3a3dbe02f0`）：**往文字里放值统一用模板字符串（反引号插值）；`format` 只在格式串本身是运行时得到的值时用。**

现状：integration 上用例里 `->format<` 约 **1563 处、709 文件**，其中「反引号串带 `{}` 再接 `->format<…>`」406 处 / 约 167 文件（compile 115、modules 45、probe 5 等）。
保留 `format` 的**只有两种**：① 格式串是运行时值（变量/运行时拼出）；② 计划本身就在测 `format`（按目录白名单，如 `test/cases/format/`）。

要做（事项 misc，不占开发格；**按目录分四小车，串行：每车前必须等上一车落进 integration**）：
① 可重跑 `scripts/rewrite-backtick-format.mjs`：`` `…{}…{:.4f}…`->format<a, b> `` → `` `…${a}…${b:.4f}…` ``（`{{ }}` 转义按规则）；`'…'->format<…>` 字面格式串 → 模板串；`->format<…>->println` 链路化简为 `` `…`->println ``；实参是复杂表达式照搬进 `${…}`；**改不了的列出不动**；
② 每车只跑被改到的计划，核对输出**逐字节不变**（`expect_stdout` 不许改）；
③ 语料检查并进现有用例检查（不另起框架），判据改成「**字面格式串不许接 `format`**」，白名单同上（runtime 值 + 计划目录白名单）；
④ `stdlib` 的 `.cml` 与 `docs` 里的例子一并改，**跳过 `docs/language/`**（决策者那边改）；
⑤ 在飞枝换底后重跑脚本即可（脚本可重跑为此）。

边界：语言**不改**（单引号字面格式串仍合法，只是语料统一用插值）；不改期望、不改断言、不动语义、不加 `known_fail`、不 `--no-verify`、不推枝。
判据：① 脚本第二次跑 0 改动；② 每车被改计划 `[SUMMARY]` 与输出逐字节不变（贴原文）；③ 新检查在尖上 rc 0、故意造一处违规 rc 非 0；④ 每车 `diff --stat` 只含被改语料（第一车另含脚本 + 检查）；⑤ `status` 0、未推、无 `--no-verify`。

## task-584 [C] in_progress

- revision: 2
- ownerId: d161bc59-f353-41de-a201-dbc17a8429c7
- blockedBy: -
- writeScopes: -
- branch still present: -
- subject: merge-throughput · 无 JIT 配置的只编译检查进每日全量闸门

背景：「只在 x86-64 的 JIT 支路之外藏编译错误」已第二次发生——有 JIT 支路编译通过、无 JIT 配置下编译不过，CI 与日常闸门都没抓到。工作树：`D:\Projects\Camel-wt\witness`。

目标：给**每日全量闸门**加一项"无 JIT 配置的只编译检查"；**不进合并的频繁流程**（不加进 `merge-batch`、pre-push、`--changed`）。

要求：
1. 先读 `internal/tools/camel-remote.ps1`、`camel-remote-checkers.ps1`、`camel-gate.example.json` 与 `internal/collab/` 的登记方式，照现有形态加，不另造机制；写清开关（哪个参数/config 键默认关、每日全量怎么开）。
2. 判据：构建机空跑两次——(a) 放一个**故意藏编译错误的临时探针**（不提交）⇒ 检查必须红；(b) 去掉探针 ⇒ 必须绿。两次原文都要贴。再给全量闸门里它的耗时。
3. 不绕过钩子、不改 `merge-batch`/`run-tests.mjs` 行为；这是**新增一项检查**，不是改已有判据（工具行为仍归决策者，交回由他确认）。

交回：新增文件 `git show --stat`、开关说明、红/绿两次空跑原文、耗时、以及"没进频繁流程"的取证（`git grep` 证明 merge-batch/pre-push 未引用它）。

## task-587 [C] in_progress

- revision: 2
- ownerId: a96769e6-25a8-4c8a-92b1-6056b742fc3f
- blockedBy: -
- writeScopes: Camel-wt/review-1127
- branch still present: -
- subject: inplace-append-in-arm: 分支臂里对循环携带变量的 append，连同它的 AST 记录

事项 `inplace-append-in-arm`。车道 `lane/inplace-append-in-arm`（owner：lane-ssa-residue）。

目标：把"分支臂里对循环携带变量的 append"这条用例连同它的判据落进 `var.plan.toml`，并让它进 AST 记录（否则 `--changed` 门读不到、且枝上会报 `frontend.ast_record_changed`）。

判据（交回逐条贴原文）：
1. `var.append_in_arm_values`、`var.append_in_arm_copies_verdict`、`var.append_in_body_copies_verdict_is_the_state` 逐条 PASS；
2. `test/plans/feat/compile/var.plan.toml -Backends all` = `total 43, pass 43, fail 0`；
3. `--changed -ChangedBase origin/integration` 新增红 0（先 `git fetch origin integration`；`(does not resolve)` 停手报协调者）；
4. 基 = 当尖 `078c042683`（或更新的尖），`status` 空；
5. "补 `ast_hashes.txt` 一行"必须**折进用例那一笔**（不得单独成"只改生成物"的提交，铁律 31）；提交正文写明记录是机械补的（1 added / 0 removed）；
6. 在干净检出上跑 `camel-remote.ps1 -AsMerge`（不塞 `-ChangedBase`），交回贴启动命令原文、`[INFO] --as-merge` 行、`summary` 的 `reading_record`、本机写出的记录路径（完整路径 + 字节数）、`[SUMMARY]`、`[provenance]`（tip = 折笔后新 sha）。

已达成（19:05）：旗 `f689d4998f` 上 `var` 43/43、`--changed` 143/143/0；待折笔与 `-AsMerge` 首跑。

## task-588 [B] in_progress

- revision: 2
- ownerId: 29e53810-f308-47a8-9ac4-6fcec2f4fba9
- blockedBy: -
- writeScopes: Camel-wt/pools-red
- branch still present: -
- subject: native-decl-unloaded-badalloc: 声明了资源的遍被当值取用时，拒绝要是诊断而不是 internal error

事项 `native-decl-unloaded-badalloc`（板上"开发"、无分支）。车道 `lane/native-decl-unloaded-badalloc`（owner：lane-kinds-oper）。

底座（协调者 19:05 判 A）：从 **`522c4649`（`lane/module-pass-export` 的尖，未落 integration）** 起，因为"声明了资源子句的遍被当值取用"这个现场只存在于那套口径里；交回第一行必须写 `base = 522c4649（module-pass-export，未落尖）` 并写明"叠枝，等 `lane/module-pass-export` 落尖后换底到新尖再交一条读数"。module-pass-export 落尖后必须 `rebase --onto <新尖> 522c4649`（上游填旧基、不是旧尖）并重跑判据 3/4/5。

目标：把"声明了对资源说话的遍被当值取用"这条**拒绝**从 internal error / `bad_alloc`（`operator new(sz=9.38e13)`）改成一条指名诊断。

判据（交回逐条贴原文）：
1. 最小程序（一个遍声明 `uses var driver` 这类资源子句、并被当值取用/调用）⇒ `exit` 非 0 但**不崩、不报 internal error**，给**指名诊断**（诊断文字里说明"这个遍声明了资源、暂不能当值取用"这类意思）；
2. 对照：不声明资源的遍（`transforms::reinterp` 那类）**仍能**当值取用并调用（`module-pass-export` 判据① 不退）；
3. `pass_as_value` 与 `native_declarations` 两页在**当底座**上 `-Backends all` 各跑一次，逐条 PASS；
4. `--changed -ChangedBase origin/integration` 新增红 0（先 fetch；`(does not resolve)` 停手报）；
5. `check-doc-links` exit 0。

边界：不改 `module-pass-export` 已落的口径（"说了资源的遍只做词不做值"）；不动 `known_fail`、不动既有期望语义；不碰 `internal/reports|work`；不推；`-AsMerge` 不用。

## task-590 [B] in_progress

- revision: 3
- ownerId: 6c6a265a-7ab7-4b87-81e6-ed36ec3bc25d
- blockedBy: -
- writeScopes: -
- branch still present: -
- subject: ssa: multi-exit-join 先补 c1 诊断读数，再按读数实现一处

事项 ssa（`internal/work/ssa/item.toml`）。现状（车道 2026-11-30 报）：`lane/multi-exit-join@1629d06aba`（工作树 `D:\Projects\Camel-wt\cond-262`）**已有**一笔实现（多名字 JOIN 承载 + k==1 保持原路径 + fannkuch 期望跟着走），在 `edfd02449f` 基上读数 2535/2533/2、新增红 0、fannkuch 10/10；C1/C2/C3 只是**只读诊断方案**（c1 那次没留下 SUMMARY，c2/c3 从未跑过）。

第一步（已批，约 10 分钟）：补 **c1** 读数——`D:\Temp\c1e` 只带 `builder_control.cpp`+`builder_ssa.cpp`，其余取尖版，`-Plan test/plans/feat/compile/ssa_lowering.plan.toml -Backends all -Tier fast`，要 `[SUMMARY]` + `fannkuch` 行 + `[provenance]`。

判定：c1 出 `Unresolved reference` 连锁 ⇒ 语义交互缺陷，在 `1629d06aba` 的源码上补该交互（不改计划页）；不出 ⇒ 再跑 c2（只带 `ssa_env.h/.cpp`）定另一半；两端都无 ⇒ 按 `1629d06aba` 形态收尾。

实现判据三项，缺一不收：① 触及计划 `-Plan` 的 `[SUMMARY]` 原文；② 与基线逐名比（红的名字一样或更少，逐名列）；③ `-AsMerge -Tier fast -Jobs 4` 读数 + `.lane` 路径（枝基须等于当时尖，先 rebase）。

不改 `internal/work/`，不推，不碰 `prl/handoff.*`。

## task-598 [B] in_progress

- revision: 4
- ownerId: 9a270fbb-cd10-42c7-8ea3-b5428fb8cf59
- blockedBy: -
- writeScopes: CMakeLists.txt, src/stdlib/rewrite/CMakeLists.txt, src/stdlib/verify/CMakeLists.txt
- branch still present: -
- subject: misc: 子集构建 -DCAMEL_MODULES 时 verify 缺位 —— 改成"用的一方声明依赖"

决策者 D-1130-335 ①：子集构建（-DCAMEL_MODULES=<子集>）会断，形状是"用的一方声明依赖"。

现状：CMakeLists.txt:286 的 CAMEL_ALL_MODULES 里的 verify 不是语言模块，是源码目录（src/stdlib/verify/ 只有 CMakeLists.txt、translate.cpp、translate.h）。CMakeLists.txt:316-318 的 foreach 同时是 add_subdirectory 的目录名表；verify/CMakeLists.txt 用 PARENT_SCOPE 交出 CAMEL_VERIFY_SOURCES，src/stdlib/rewrite/CMakeLists.txt:10 消费它，且清单里 verify 排在 rewrite 之前。⇒ -DCAMEL_MODULES=rewrite 时 verify 不进去 ⇒ CAMEL_VERIFY_SOURCES 未设 ⇒ rewrite 缺 translate.cpp ⇒ camel::verify:: 四个调用点链接失败。

要求（取能一笔做完的那种）：
1. 首选：verify 做成一个库目标（如 add_library(camel_verify STATIC translate.cpp) + target_include_directories），rewrite 的 CMakeLists 里 target_link_libraries(rewrite PRIVATE camel_verify)；删掉 CAMEL_VERIFY_SOURCES 的 PARENT_SCOPE 传递。
2. 退路（首选做不干净时）：rewrite/CMakeLists.txt 自己确保 verify 已加入（if (NOT TARGET ...) add_subdirectory(...)），不依赖清单排序。
3. 不许改"清单里 verify 的位置"来绕过。

判据（缺一不收）：
- `-DCAMEL_MODULES=rewrite` 单独配置 + 构建：链接通过、exit 0（贴命令与末尾原文）；
- 完整构建（npm run build 或等价）exit 0，且产物不变（贴构建前后 camel.exe 的 --version 或目标表，或说明为什么只比 exit）；
- 两种构建都不新增 warning-as-error 失败；
- git diff --stat 只含 CMake 文件（可能加一个头文件包含路径调整）；
- 分支 lane/misc-cmake-verify-deps，工作树 D:\Projects\Camel-wt\mm-capacity（先 git status 必须 0 行；若被占报协调者）。不推、不改 internal/work/。

交回：命令原文 + 两种构建的 exit 与关键输出末尾、改法一句话（库目标 还是 rewrite 自己 add_subdirectory）、git diff --stat、构建耗时。

## task-599 [B] in_progress

- revision: 2
- ownerId: 9a270fbb-cd10-42c7-8ea3-b5428fb8cf59
- blockedBy: -
- writeScopes: test/cases/modules/graph_function, test/plans/feat/modules/graph_inline.plan.toml, test/plans/parse/golden/ast_hashes.txt
- branch still present: -
- subject: misc: 把 inline 实参个数不符的拒绝用例搬进尖（按尖上措辞）

来源：`lane/graph-inline-args`（作废枝，标签 `archive/graph-inline-args-1130`）里唯一有价值的一份用例。只读判定已做完（见 task-597 交回）。

要搬的只有两处：
1. `test/cases/modules/graph_function/inline_args_refused.cml`（40 行，从 `git -C D:\Projects\Camel show 66fb8f96e6:test/cases/modules/graph_function/inline_args_refused.cml` 取出，**尖上不存在这个文件**）。用例正文可原样用：`inline(at, add, arg)`，`add` 两形参、只给一个节点 ⇒ 拒绝。
2. `test/plans/feat/modules/graph_inline.plan.toml` 加一条 refusal 区（尖上现有 3 条，没有一条测"实参个数不符"）。

**期望串必须改成尖上的措辞**（尖上 `src/stdlib/graph/txn.cpp:992-1000` 原文）：
- 枝上旧期望 `"graph.inline", "takes 2 parameter(s) and 1 argument(s) were given"` —— 尖上不是这句；
- 尖上应为 `the function value takes 2 argument(s), 1 were given`；`expect_exit = 1`、`expect_diagnostic_name = "RuntimeDiag::InvalidArgument"` 不变。
- **先手动跑一次那个 .cml**（`camel <case> std::nvm` 或按该计划的 args）拿到实际报错原文，再照实写期望，不许照抄本卡里的句子。

其它面全部弃（不要搬）：`inline_args.cml`（尖上已有同名同路径的新形态用例）、`ast_hashes.txt` 里那 6 行（生成物，但**新加的 .cml 需要在同一笔里补它自己那一行记录**，按现有工具 `node scripts/check-ast-hashes.mjs` 的写法，跑绿为止）、`7545c099dc` 的两个文件（前提已不存在：尖上 `exit` 返回 `Node` 不是 `Node?`）。

判据：
- `node scripts/test.js test/plans/feat/modules/graph_inline.plan.toml --tier fast` → 4 条全 PASS（贴 [SUMMARY] 与 4 条 PASS 原文）；
- `node scripts/check-ast-hashes.mjs --changed`（或该计划要求的形态）绿，贴原文；
- 全 fast 层新增红 0（-AsMerge 读数）；
- 分支 `lane/misc-inline-refusal-case`，工作树 D:\Projects\Camel-wt\mm-capacity（先 git status 必须 0 行；被占报协调者）。不推、不改 internal/work/。

## task-601 [C] in_progress

- revision: 2
- ownerId: 29e53810-f308-47a8-9ac4-6fcec2f4fba9
- blockedBy: -
- writeScopes: src/stdlib/tensor.cml
- branch still present: -
- subject: misc: tensor::fuse 的 when 用了没导入的 is_function

缺陷（`lane-misc` 在 `lane/module-ref` 用例里撞出来的，原文）：

```
take_module_pass.cml:425:56: [Error]: 'is_function' is declared in module 'types', but that name is
not imported where the 'when' condition of 'fuse' is written.
```

位置：`src/stdlib/tensor.cml:25` 的 import 表里没有 `is_function`，而 `:425` 的 `export func fuse::<F>(f: F) => F! when is_function::<F>()` 用了它。对照 `src/stdlib/transforms/signatures/transforms.cml` 同样写 `when is_function::<F>()`，那边 import 里有这个名字 ⇒ 一旦有人把 `tensor::fuse` 当值取起来就会命中；此前没人取过所以没露。

修：`src/stdlib/tensor.cml:25` 的 import 列表加 `is_function`（一行）。
判据：
- `camel test/cases/modules/pass_as_value/take_module_pass.cml`（文件在 `lane/module-ref@3a45660bbf`，从中 `git show` 取到 temp 目录跑，别提交那个文件）exit 0 且输出 `taken: f`；
- `node scripts/test.js test/plans/feat/modules/tensor.plan.toml --tier fast` 全绿（证明 import 加了没扰乱 tensor 模块）；
- `-AsMerge` + `.lane`，新增红 0；
- `git diff --stat` 只这一个文件一行。
分支 `lane/misc-tensor-when-import`，工作树用你现成那棵（先 `git status` 0 行），不推、不改 `internal/work/`。

## task-602 [B] in_progress

- revision: 2
- ownerId: 65fffd01-67f0-4ffd-ba10-5f3e7d13b0a8
- blockedBy: -
- writeScopes: test/cases, test/plans, src/compile
- branch still present: -
- subject: commit-check: 重跑 exit-path-crash-rebased 的 -AsMerge 读数

枝：`lane/exit-path-crash-rebased@7cadda4987`（2 笔：`7cadda4987` `tests: the byref page no longer passes one variable twice` + `578cc3d1c4` `compile: a call whose two var arguments name the same place is refuse`），已换底到 `6209731e1d`、`status` 0、树干净。上一跑的读数**没出来**（停在主机构建阶段、日志 17 分钟不增长、`.lane` 不存在、控制句柄随会话丢了）——按失败处理，重跑一次。

树：`D:\Projects\Camel-wt\editview-commit2`（原属主 `lane-editview-commit` 已交回、上下文用尽，**这棵树现在归你**；先 `git status` 必须 0 行、`git rev-parse --abbrev-ref HEAD` 必须是 `lane/exit-path-crash-rebased`）。

做法（r24）：`git fetch origin` → 若落后就 `git rebase origin/integration`（现尖 `46190721de`，冲突按"保留尖上改动 + 枝上语义"逐处解并写清）→
```
pwsh -NoProfile -File D:\Projects\Camel-wt\editview-commit2\internal\tools\camel-remote.ps1 -Path D:\Projects\Camel-wt\editview-commit2 -AsMerge -Tier fast -Jobs 4 -NoGpuWatch -QueueOnTreeLock -SlotWaitSeconds 5400
```
**只跑一次**：报 "rebase first" 就换底后重来一次；若卡住超过 20 分钟无新行，停手贴日志尾 + 宿主锁状态报协调者，**不跑第三遍、不杀进程、不动锁**。

交回：`[INFO] --as-merge … against <尖>`、`[SUMMARY]`、`.lane` 路径 + 字节数、`[provenance]`、`git diff --name-status origin/integration..HEAD`（`D` 必须 0）、逐名对基线（新增红 0 / 哪条新红）、**负例两条的报错原文**（`duplicate_root_refused` / `subscripted_root_refused` 的诊断名 + 两侧位置）、`array_alias` 三条 PASS 原文、`ast hashes: N file(s) checked, 0 stale`。

## task-603 [C] in_progress

- revision: 2
- ownerId: b4df4317-4473-4ec6-abd6-ee3712382e1c
- blockedBy: -
- writeScopes: -
- branch still present: -
- subject: cc-eval-readings: 把这条事项剩下的读数缺口清成一张表

`cc-eval-readings` 这条事项现在没人经手。你这件是**只读清点 + 交回**，不构建、不改 `internal/work/`（我来落）：

1. 通读 `internal/work/cc-eval-readings/` 下的页（含 `SUMMARY.cn.md`、W1/W6/W9 各页）与 `internal/backlog.md` 里 `cc-eval` 相关的行，产出一张**缺口表**：每一格/每一条"未取得/待量/待补"的读数写三列——**是什么**（哪张页哪一行）|**为什么没有**（需要工作站？需要 pinned 窗口？工具没有口子？数据不在仓库？）|**能不能现在量**（宿主可量 / 只能工作站 / 数据缺）。
2. 已知的两条按这两条口径写进表里：① `verify` 的运行时算子数**永远取不到**（没有 `verify.cml`、`import verify` 报 `ModuleNotFound`），要换成"声明位置"的记录方式；② `perf.startup` 一列只能在工作站净场窗口量，宿主读数无效。
3. 表里**按"现在就能在宿主量"的多少排个序**，并在末尾给一句"下一件最值得做的读数是什么、需要什么条件"。

判据：缺口表逐条有出处（文件 + 行号或页内小标题）；"现在就能量"的条目给出**具体命令形态**（可复算）；交回里附 `node scripts/work.mjs` 或 `oversight_readings` 里该事项的当前状态原文。不写文件、不提交。

## task-604 [B] in_progress

- revision: 2
- ownerId: 38d13dae-687c-4548-a80f-842cec985a92
- blockedBy: -
- writeScopes: -
- branch still present: -
- subject: prl-parallel: 判 exec_plan.cpp:2463 那一族 TSan（只读诊断）

`prl-parallel` 剩下的最后一族 TSan 元数据竞争：`exec_plan.cpp:2463`（12 份 TSan 日志里出现 **8** 次）。`handoff.cpp`/`_resetTop` 那两个族已归零，这一族不属 fork 生命周期。

**只读诊断，不改代码**：
1. 读 `src/kernel/.../exec_plan.cpp` 里 `:2463` 附近的原文（贴 40 行），说明**被并发读写的是什么状态**（哪个字段、哪张表、按什么键）。
2. 从 12 份 TSan 日志里把这一族的**栈**对齐（写侧栈 vs 读侧栈，各贴一份原文），说明是哪两个入口撞在一起（例如 `execPlanAtVersion` 的读写 vs 提交/换版）。
3. 给一句判定：**是"本该加锁/本该原子"还是"本该只由版本号保护"**，以及**最小修法候选**（具体到字段与函数，一句话），并指出它会影响的相邻用例（`attempt.*`、`exec-plan-counters` 相关计划名）。
4. 若判定这条不是缺陷而是 TSan 的已知误报/无锁读的合法竞态，也要给出依据（设计原则里的哪一条、或该字段本就是 immutable after publish）。

判据：`:2463` 原文 + 两侧栈原文 + 一句判定 + 修法候选 + 相邻用例清单。**不提交、不构建**；TSan 日志在宿主 `tsan-w4` 目录，读不到就写"读不到 + 需要谁给"，别猜。

## task-605 [C] in_progress

- revision: 2
- ownerId: d161bc59-f353-41de-a201-dbc17a8429c7
- blockedBy: -
- writeScopes: -
- branch still present: -
- subject: pass-as-function: 判 ONNX 的序列承载能否吃掉"元素是数组的列"

`pass-as-function` 这条事项现在没人经手，最后留下的是 `lane/pass-as-function-tangent-arr@e241f09cef` 的**明确缺口**：三条新 lowering（`:tangent/init_arr`、`last_arr`、`scatter_add_arr`）没有用例，唯一能让它们进模型的路是"收集循环 → 序列承载"，而这条路上"元素是数组的列"在 `emitter.cpp:203-205` 被**点名叫停**（已从内部错误改好）。

**只读评估，不写代码**：
1. 读 `src/stdlib/onnx/exporter.cpp:4700-4743`（sequence-carrying 路径）、`:4745`（"does not yet lower a collecting loop's reverse into ONNX sequences" 那条具名拒绝）、`:4761-4764`、`:4853-4854`，以及 `src/stdlib/tensor/ops/support.cpp:273 tensorOf()` 与 `emitter.cpp:203-205` 的调用链。
2. 回答三问：①"元素是数组的列"能不能被 sequence-carrying 路径表示（ONNX 的 `SequenceConstruct`/`SequenceAt` 是否够）；②若够，**最小改动落点**是哪几处（文件:行 + 一句话），大概多少行；③若不够，**为什么**（哪个 ONNX 约束），并把 `:4745` 那条拒绝的措辞是否需要改成"序列承载也做不到"给一句判断。
3. 给"要不要做"的判断依据：这 3 条 lowering 现在**有没有**别的可观测路径（原生读数 `value=10.0 gx=[1.0,1.0,1.0] gv=1.0` 已证明 lowering 正确），以及做它的收益（会不会解锁 `export_collect_reverse` 那 4 条 PASS 用例）。
4. 末尾一句："下一件最值得做的动作是什么、需要谁批"。

判据：三问逐条有行号原文；结论要能让我直接决定"做/不做/等"。只读，不构建、不改文件、不提交。

## task-606 [B] in_progress

- revision: 2
- ownerId: b4df4317-4473-4ec6-abd6-ee3712382e1c
- blockedBy: -
- writeScopes: -
- branch still present: -
- subject: cc-eval-readings: W6 十六条 not attributed 的逐条归因与最小复现

来源：`task-603` 缺口表里的 #8 —— W6 的 **16 条 "not attributed"**（页 `internal/reports/cc-eval-w6/2026-11-30/SUMMARY.cn.md:95` 自己写明："差的是哪一个优化阶段的哪一步、最小复现是什么——这一列现在是缺口"）。

口径（已由决策者定，照做、不重议）：
- 决策者说"竞争只会出现在程序声明的地方"，且"`map` 的结果不许随完成顺序变化"——**W6 的归因只做"差在哪个阶段/哪一步 + 最小复现"，不改任何生成器/后端语义**。

做法：
1. 宿主按**当尖**构建一次（`camel-remote.ps1 -Path <你的树> -Plan test/plans/smoke -Tier fast -Jobs 4 -NoGpuWatch -SlotWaitSeconds 2400 -QueueOnTreeLock`，读数里带 `[provenance]` 的 tip）；
2. 从 `w6-2-prefix-matrix.csv` 里取出 `bad_cells` 那 6 个程序的 16 个坏格（`bad_cells` 列求和 118 是全部坏格，页里那 16 条是"未归因"子集——**先精确取子集**，把取法写清）；
3. 对每条跑 `test/tools/progen/progen.py diff --seeds <n> --cell <id>`（或 `reduce --seed N --cell ID`）拿**最小复现**与**差在哪个阶段**；归因到"生成器 / 前端 / 某优化阶段 / 后端"四类之一，写明依据（哪一步前后值不同）；
4. 交一张 16 行表：`seed | cell | 差在哪个阶段 | 最小复现（缩到多少行）| 一句白话原因`，并单独列出"归因不了"的行与原因。

判据：16 行都有 `progen.py` 的**命令原文 + 输出原文**；最小复现每一行都给出**行数**（从多少行缩到多少行）与文件位置（放 `D:\Temp\` 下，不入仓库）；`[provenance]` 原文。**不构建第二次、不改任何代码、不改 `internal/work/`、不推。**

## task-608 [B] pending

- revision: 1
- ownerId: -
- blockedBy: -
- writeScopes: -
- branch still present: -
- subject: cc-eval-readings: 把 W6 四条分歧的最小复现真的缩下来

接 `task-606` 的末行：把最小复现真的缩下来。**先缩两条本来就小的，再缩两条最值钱的**，按此顺序，缩到不动为止：

1. `opt/e9/rc07_seed140.cml`（原 13 行，分歧是**少一个空行**）——目标 3 行以内仍复现；
2. `opt/e9/rc29_seed311.cml`（原 20 行，**少两个空行**）——同上；
3. `modules/autodiff/tensor_grad_check.cml`（原 185 行，`cse` 后 GIR 首差 1158 行）——缩到 ≤40 行；
4. `modules/onnx/cc/backward_collect.cml`（原 143 行，`fold` 后 48 项 vs 6 项）——缩到 ≤40 行。

做法：`progen.py reduce` 或在 `D:\Temp\w6-reduce\` 手缩（**文件不入仓库**），每缩一版就跑两侧全流水线确认**分歧还在**（`rc`/输出差照样出现），记录"从 N 行到 M 行、分歧仍在/已消失（那说明缩过头）"。

判据：四条各给**起止行数**与**最后一版的完整文件内容**（≤40 行，贴原文）、复现命令与输出原文（两侧）、以及一句"这条分歧最少需要哪几行才出现"。若某条缩到 5 行以内仍复现，说明分歧极局部，**指出那几行里哪个构造是关键**。不提交、不写 `internal/work/`。

## task-610 [B] in_progress

- revision: 2
- ownerId: fdb3d860-bcd9-49ba-ab57-fc793cf66f92
- blockedBy: -
- writeScopes: -
- branch still present: -
- subject: autodiff: grad 规则交 (float,float) 而图声明 float —— 判用例错还是实现错

来源：W6 归因时撞出的独立缺陷（`lane-stdlib-reds` 的原文）：

```
[Lang 侧, 全流水线 opt::fold opt::cse opt::dce opt::inline std::nvm]
error[RuntimeDiag::ExitTypeMismatch]: The value the graph 'grad(use_mix)' hands on has type
'(float, float)', and the graph declares 'float'
exit 1
[C++ 侧 std::cxx::* 同一程序] exit 0
```
程序：`test/cases/modules/autodiff/custom_rule.cml`（66 行）。

**先判这是不是缺陷、是哪一层的缺陷**（只读 + 一次宿主读数）：
1. 复现：两侧各跑一遍并贴原文（`std::nvm` 与全流水线两种；Lang 侧与 `std::cxx::*` 侧）；
2. 定位：`grad(use_mix)` 的**声明返回类型**写在 `custom_rule.cml` 的哪一行、`use_mix` 的 `grad` 规则返回的是什么（贴两处原文）；判断是"用例自己声明错了"（那就是用例缺陷，改用例并说明）还是"`std::cxx::inline`/`opt::inline` 之后图声明与体不符"（那是实现缺陷，给出落点文件:行）；
3. 若是实现缺陷：给出**最小复现**（缩到 ≤20 行，文件放 `D:\Temp\custom-rule\`，不入仓库）与"哪一步之后开始不符"（逐 pass 前缀比 `std::jgir canonical=true`，贴首差行）；
4. 若是用例缺陷：直接给出改法（一行）与"两侧应得的输出"，**先不提交**，报我。

判据：两侧命令与输出原文、声明与实现两处原文、逐 pass 前缀的首差（若适用）、一句结论（用例错 / 实现错 / 口径错）+ 落点。**不改语义、不加 `known_fail`、不碰 `internal/work/`、不推。**

## task-611 [B] in_progress

- revision: 2
- ownerId: 65fffd01-67f0-4ffd-ba10-5f3e7d13b0a8
- blockedBy: -
- writeScopes: src/stdlib/onnx/lowering.cpp, src/stdlib/onnx/lowering.h
- branch still present: -
- subject: pass-as-function: 给 :tangent/init_arr 与 :tangent/last_arr 两条 Slice/Squeeze lowering

接 `lane-witness` 的交接（它这一轮写不动，只交了形状与原文）。**这一笔只加两条 lowering，不碰 exporter。**

**落点**：`src/stdlib/onnx/lowering.cpp` 注册处 `:1504-1507`（现有 `add(":tangent/scatter_slice_arr", lowerScatterSliceArr, 13);` 与 `add(":tangent/zeros_arr", tangentZerosArrOp(), 9);`），在 `tangentZerosArrOp` 那行之后插两条：
- `:tangent/init_arr` = `Slice(starts=[0], ends=[具体 n-1], axes=[0])`（语义 `dy[0..n-1]`，见 `src/stdlib/rulesets/transpose.cml:1246-1256`）
- `:tangent/last_arr` = `Slice(starts=[-1], ends=[<既有代码的"到末尾"常量>], axes=[0])` + `Squeeze(axes=[0])`（语义 `dy[n-1]`，标量）

**抄写约定（照现有代码，别自创）**：先**读完整** `lowerSliceSub`（`lowering.cpp:474` 起，含 opset 分支与 extent 未知分支）与 `tangentZerosArrOp`（`:995`，10 行最小样例）；`LowerFn` 签名见 `lowering.h:120`；取值用 `ctx.emitter()` / `ctx.facts(0)` / `ctx.constInt(i)` / `ctx.input(0)`；int64 常量向量用 `e.int64s(...)`；"到末尾"的常量**抄既有代码用的那个**（`:474` 附近用的是 `std::numeric_limits<int64_t>::min()`），**不要**写 `INT64_MAX`。

**最容易错的一处**：`init_of` 要的是**长度 n-1**，而 ONNX `Slice` 的 `-1` 表示"该轴最后一位"、**不是**"减一"。静态长度时必须落成**具体常量 n−1**；动态长度走既有函数里的未知分支写法。

判据（缺一不收）：
1. 两条注册处原文 + 编译通过（宿主编译，贴 exit 与末尾 5 行）；
2. 导出含静态长度 `append` 转置的程序**不再报** `operator ':tangent/init_arr' has no ONNX lowering …`（改前/改后 stderr 各一份）；
3. 导出物里 grep 到 `Slice`/`Squeeze`，并**贴导出 JSON 里 `ends` 的实际数值**（不是"看起来对"）；
4. `test/plans/feat/opt/onnx.plan.toml --tier fast` 里**只**相关条目变化、其余不许新红（逐名比，贴 `[SUMMARY]`）；
5. `git diff --stat` 只 `lowering.cpp`（必要时 `lowering.h`）。

`export_collect_reverse_refused_by_name` **不动**（属第二笔）。不碰 `internal/work/`、不推、不加 `known_fail`、不改 tier。

## task-612 [C] in_progress

- revision: 2
- ownerId: b4df4317-4473-4ec6-abd6-ee3712382e1c
- blockedBy: -
- writeScopes: -
- branch still present: -
- subject: cc-eval-readings: 判列表字面量跨调用是否共享（#11 的语义差异）与 rc29_j 的内部错误

`task-608` 缩出来的东西里，**只有这一条是语义差异、其余是打印差异**：`back_e.cml`（22 行）——`loop acc = [] as float[] … acc->append<…>` 这个前向**被调用两次**（`loss(xs)` 两次）时：

- **Lang 侧**：第二次调用**新建**列表 → `l2 = 108.0`、`residuals` 3 项；
- **C++ 侧**：第二次调用**复用同一列表** → `l2 = 216.0`（=108×2）、`residuals` 9 项（重复三遍）；
- 原程序的 48 vs 6 是这个机制的放大（6 轮 × 8 次调用）。

**只读判定，改代码不在此任务**：
1. 读 `docs/design-principles.cn.md` 里关于**列表/数组字面量与 `loop` 携带值**的条文（**引用原文与节号**），回答"同一个 `[] as float[]` 字面量在两次函数调用之间是否应当共享同一个对象"——**设计原则说了就以它为准**；说了但两侧都不符、或没说，就写"原则未覆盖，须由语言作者定"。
2. 从代码上定位两侧的差异点：Lang 侧在哪里每次新建（贴文件:行 + 3–5 行原文），C++ 侧在哪里复用（贴文件:行 + 原文）。**不修**。
3. 判"哪一侧与原则一致"，并给出**它是不是 `opt::*` 与 `std::cxx::*` 的等价性缺陷**（若是，说明这是"两个实现不同"而不是"某个 pass 有 bug"）。
4. 再加一条（`rc29_j` 顺手撞出的）：一行式版本会让 `opt::inline` 抛 `RuntimeDiag::PassInternalError: graph 'main' has effect node 1 (':io/println') with neither a read of its value nor a place in its chain`——**内部错误必须变成具名拒绝或正常工作**，给出最小复现（≤6 行，`D:\Temp\w6-reduce\`）与"哪一步之后出现"（逐 pass 前缀）。

判据：原则原文引用（含节号）+ 两侧代码落点原文 + 一句判定（Lang 对 / C++ 对 / 原则未覆盖）+ `PassInternalError` 的最小复现与首现步骤。**不改代码、不改 `internal/work/`、不构建（复用现有二进制，写明 tip 与 `src` 是否同尖）。**

## task-614 [B] in_progress

- revision: 2
- ownerId: a96769e6-25a8-4c8a-92b1-6056b742fc3f
- blockedBy: -
- writeScopes: -
- branch still present: -
- subject: tools: 最近 20 次装车的"交回→装车"时长表

`tools` 事项的下一步，**只读、产出表**：合并吞吐现在靠"每辆车的 `.lane` 读数齐不齐"和"交回→装车"的时长判断，但**没有一张实测的时长表**。请从仓库里能读到的记录统计最近 **20 次装车**（`git log origin/integration --first-parent --merges` 里能认出是合并批的那几笔 + `internal/work/*/history.md` 里记了交回时刻的条目）：

每行：**装车提交 sha | 装置的是哪条枝（从合并信息或对应 history 读）| 该枝"交回"记在哪（文件:行）| 交回时刻 | 装车时刻 | 时长（小时）**。末尾给三条结论：①中位数时长 ②最长的三条与它们卡在哪 ③有多少车是"读数齐但等了超过 2 小时"（铁律 9 的线）。

判据：20 行齐、每行的时刻都有出处（文件:行 或 git 提交时间）；**口径写清**（"交回时刻"取 history 里那一条的时间戳还是 git commit 时间，二选一并说明为什么）；**读不到的时刻就写"读不到 + 缺什么记录"**，不要估。只读：不 checkout、不改文件、不推。

## task-615 [C] in_progress

- revision: 2
- ownerId: b4df4317-4473-4ec6-abd6-ee3712382e1c
- blockedBy: -
- writeScopes: src/stdlib/graph/txn.cpp
- branch still present: -
- subject: opt: C++ 侧 inline 让两次调用的追加数组共享同一个对象（违 11.3）

`task-612` 判定了：**`opt::*` 与 `std::cxx::*` 不等价，C++ 侧违反设计原则**。

**原则依据（已核，尖 `644e2cae86`）**
- `docs/design-principles.cn.md` **§11.3（L859）**："`append` 返回新数组，不修改原数组…**就地改写只是实现层面的优化（旧值不再被使用时可以在原处追加），不进入语义**"；
- **§3.5（L194）**："值本身不可变…没人共享时原地更新（10.5）"。

**症状（`D:\Temp\w6-reduce\back_e.cml`，22 行，两侧只差前缀）**
```
lang: l1 108.0  l2 108.0  rounds 3  residuals [10.0, 2.0, 2.0]
cxx : l1 108.0  l2 216.0  rounds 3  residuals [10.0,2.0,2.0,10.0,2.0,2.0,10.0,2.0,2.0]
```
第一次调用的 `acc` 仍被使用（打印了 `residuals`），所以第二次调用**不许**在原处追加——C++ 侧把两次调用的结果累积进同一个数组。
**分歧首现于 `inline`**：stage0–3（fold/cse/dce）输出全 SAME、GIR 全同；**stage4（`inline`）输出 DIFF、GIR 差 1298 行**，且 C++ 侧 GIR 里多出 `"kind":"DATA","value":{"elems":[],"k":"array"}` 的空数组节点。

**要做的事（先定位、再最小修）**
1. 读 `src/stdlib/graph/txn.cpp:1376` 的 `inlineKernel`：**"复制被调图时 DATA 常量节点是共享还是新建"** 这一段，贴 30 行原文，指认哪一处让两次调用的空数组成为同一节点（或同一运行期对象）；
2. 若修法只有一种（复制 DATA 常量 vs 复用节点），按 `agents/refactor.md` 的口径改；**改法要能被 11.3 的括号直接判定**（"旧值不再被使用时才允许原地"—第二次调用时旧值仍被用 ⇒ 必须新建）；
3. 判据：①`back_e.cml` 两侧输出**逐字节相同**（贴原文）②`tensor_grad_check` 的 33 行缩小版两侧仍只差尾数（那条是 f32 精度，**不属本任务**，不许为它改）③`test/plans/feat/opt` 整层 `--tier fast` 全绿、逐名对基线新增红 0 ④`-AsMerge` + `.lane` ⑤`git diff --stat` 只含 `txn.cpp`（必要时它引用的头文件）；
4. **不改 `opt.cml` 一侧**（Lang 侧是对的）；不改 `docs/design-principles*`。

分支 `lane/opt-array-share`，用你现成树。先 `git status` 0 行、`git fetch` 从当尖起枝。

## task-616 [C] in_progress

- revision: 2
- ownerId: d161bc59-f353-41de-a201-dbc17a8429c7
- blockedBy: -
- writeScopes: src/stdlib/opt.cml, src/kernel/diagnostics/registry.tsv, docs/diagnostics.md
- branch still present: -
- subject: opt: opt::inline 对 effect 节点抛 PassInternalError（应正常工作或具名拒绝）

`rc29_j` 的最小复现已由 `task-612` 拿到（6 行，`D:\Temp\w6-reduce\rc29_j.cml`）：

```cml
func f() => int { return int(1.0) }

with <k: int>
func w(a: int) => int { return 0 }

func main() sync { println(''); let n = w<f()> }
```
`opt::inline` **单独一步**就抛：
```
error[RuntimeDiag::PassInternalError]: Pass 'opt::inline' failed with an internal error:
graph 'main' has effect node 1 (':io/println') with neither a read of its value nor a place in its chain,
written at .../rc29_j.cml:5:19
```
前四步（空 / fold / +cse / +dce）全 exit 0。

**按决策者的口径**："内部错误**必须**变成具名拒绝或正常工作"——内部错误等于"我们不知道自己错在哪"，不许当成诊断留在主路径上。

**要做的事**
1. 定位：读 `src/stdlib/opt.cml` 里 inline 之后对 effect 节点的处理（`opt.cml:405-414` 附近与 effect/链相关的那段），贴 30 行原文；说明为什么"effect 节点既没被读、也不在链上"会让它断言而不是**接进链里**或**具名拒绝**。
2. 判"哪个才对"：这个程序（`println('')` 在 `main` 里、`n` 未被使用）**正常情况下应当跑通并打印一个空行**——先确认原生 `std::nvm` 与 `std::cxx::inline` 两侧对这个程序的行为（贴原文），再决定是"inline 应当把它接进链"还是"应当具名拒绝（诊断名 + 一句人话）"。
3. 实现（一笔）：让 `opt::inline` 对这类图**正常工作**（首选）或**具名拒绝**（次选，必须新诊断名进 `registry.tsv`/`semantic.h`，且 `docs/diagnostics.md` 补一行）；**不许**保留 `PassInternalError`。
4. 判据：①`rc29_j.cml` 与 `rc29_final.cml` 在 Lang 流水线下 exit 0 且输出与 C++ 侧逐字节相同（贴原文）②`test/plans/feat/opt` 整层 `--tier fast` 全绿、逐名对基线新增红 0 ③`-AsMerge` + `.lane` ④`git diff --stat` 只含相关文件与诊断表（若走具名拒绝）。

分支 `lane/opt-inline-effect-chain`，树 `D:\Projects\Camel-wt\console-res`（`lane-witness` 已交回、`status` 0）。先 `git status` 0 行、`git fetch` 从当尖起枝。

## task-620 [B] in_progress

- revision: 2
- ownerId: 6c6a265a-7ab7-4b87-81e6-ed36ec3bc25d
- blockedBy: -
- writeScopes: -
- branch still present: -
- subject: tools: 收工前全平台 CI（develop 三平台腿 × 0.2.49 红表逐名对比）

决策者 `D-1130-292` 的收工前全平台 CI。**这条不占构建机锁，可与合并队列并行。**

**做法**：对 `develop` 当时的尖起一轮 GitHub Actions（`develop` 不是 push 触发器，只能手动派）：
```
gh workflow run ci.yml --ref develop
gh run list --workflow=ci.yml --limit 3
gh run view <id> --json jobs
```
等三个平台腿跑完（约 40 分钟），再取"平台 → 红数 → 新红名单"。

**报告形状**：逐名对比 0.2.49 闸门那轮的红表（**win 9 / linux 5 / macOS 7**），**重点是平台特有那 10 条在当前尖上重测**：
- win：`dup_protocol_is_refused`、`node_body_without_payload`、`facts.self_check`、`op_record` 注册、`math_scalar_gradient`
- linux：`model_run_mlp`、`stream.interval_loop_not_materialised`
- macOS：`gelu_both_legs`、`cc_model_run_in_program`、`cc_trained_mlp_as_model`
- 两平台共有：`transpose_loop_escape` 两条
每条标注 **"旧尖读数"** 还是 **"仍红"**。

**已核实、必须遵守的一条**：`frontend.ast_record_changed` 在**当前 integration 尖上已经是绿的**（`7/7 PASS`、整表 `4930 checked, 0 stale`）；0.2.49 那轮它是装 14:34 旧尖的读数。**所以这趟它若在某平台仍红，要单独核是不是那条腿的问题，不许直接记成"ast record 有缺陷"。**

判据：`gh run list` 原文、`--json jobs` 里每条腿的结论、逐名对比表（平台 × 条目 × 旧尖/仍红）、以及一句"这轮有没有新的平台特有红"。**不推任何东西、不改仓库、不动 `develop`。**

## task-622 [B] in_progress

- revision: 2
- ownerId: 6c6a265a-7ab7-4b87-81e6-ed36ec3bc25d
- blockedBy: -
- writeScopes: -
- branch still present: -
- subject: tools: 14 条无主 lane 分支 → 事项的映射表（只读，产出可落的 branches 文本）

插件每轮都点一次：有 **14 条 `lane/`、`dm/` 分支没有归属**（没有事项在 `branches` 里列它）。这件事**只读产出文本**，落文件由协调者做。

**做一张映射表**：对下列 14 条分支，逐条给出"它属于哪个事项、凭什么判"：
`lane/block-identity`、`lane/edit-block-g`、`lane/exec-plan-counters`、`lane/exit-path-crash-rebased`、`lane/misc-cmake-verify-deps`、`lane/misc-comment-traces`、`lane/module-ref`、`lane/opt-array-share`、`lane/pass-as-function-tangent-arr`、`lane/prl-fork-lifetime`、`lane/tools-vacuous-verdict`、`lane/var-paths-field-root`、`lane/devices-warning`、`lane/export-model-one-road`。

每行的判据**必须有原文依据**（两者的组合，不要猜）：
1. 分支上**最后一笔提交的信息**（`git log -1 --format=%s <branch>`）里点名的事项或路径；
2. 该分支改的**文件路径**落在哪个事项的 `internal/work/<item>/item.toml` 的 `write_scopes`/描述范围内（读那个 `item.toml` 原文，指出匹配的那一行）；
3. `internal/work/<item>/history.md` 里有没有提到这条分支名（`grep -n '<branch>' internal/work/*/history.md`）。

输出三列：**分支 | 事项 | 依据（1/2/3 哪一条 + 原文片段）**。判不出来就写 **`判不出`** 并说明缺哪条依据（**不要给建议值**）。

**再给一段可直接落进 `item.toml` 的文本**：对每个有归属的分支，写出该事项 `branches = [ … ]` 该追加的那一项（原样一行）；同一事项多条就给出合并后的整行。**不改任何文件、不提交、不推。**

## task-623 [B] in_progress

- revision: 2
- ownerId: d161bc59-f353-41de-a201-dbc17a8429c7
- blockedBy: -
- writeScopes: -
- branch still present: -
- subject: cc-eval-w6: 把 16 条归因表与四条最小复现的形状落成可贴的页文本

W6 归因已完成（16 条 "not attributed" 全部有结论、4 条缩到 ≤33 行），但 `internal/reports/cc-eval-w6/2026-11-30/SUMMARY.cn.md` 里**只有一段方法更正**，**归因表本身还没落页**。这一件**只产出文本，不落文件**（落文件归协调者）。

**要产出的三段（中文，直接可贴）**
1. **归因结论表**（6 列）：`程序 | 归到哪一层 | 落点（pass 名或文件:行）| 是等价性缺陷/实现缺陷/口径问题 | 最小复现行数 | 依据一句话`。数据来源：`lane-stdlib-reds` 的交回（前端 0、后端 0、优化阶段 15〔fold 7 / cse 5 / inline 3〕+ macro 展开 1、归因不了 1；`vjp_cross_module` 是口径造成的假分歧；`check_program_parameter` 五步 GIR 逐字节相同却差 18 行 ⇒ pass 运行时对候选类型集的副作用）。
2. **四条最小复现的形状**（不是全文，是"触发构造"）：`rc07` 要"`let` 绑定调用 + 实参含 `while false` 的循环"同时在场；`rc29` 要 `with` 参数化函数 + `w<f(true)>` 且 `f` 里必须是 `int(1.0)`；`#7` 是 f32 尾数差（相对 ~1.3e-7）；`#11` 的关键是"同一个 `loop acc = [] as float[]` 被调用两次"。
3. **一句"这批读数说明什么"**（不许夸大：不要把 15 条优化阶段的差异一律写成"实现有 bug"——其中 `#7` 是浮点精度、`vjp_cross_module` 是口径）。

**判据**：三段齐、每条都有"来自哪条交回/哪一行原文"的出处；**若某个数的出处只有一句交回消息（没有仓库里的记录）**，在表下用一行注明"这些数字来自车道交回，仓库内无对应记录"。不构建、不跑读数、不改文件。

## task-625 [B] in_progress

- revision: 2
- ownerId: b4df4317-4473-4ec6-abd6-ee3712382e1c
- blockedBy: -
- writeScopes: src/stdlib/opt.cml, src/stdlib/std/cxx, test/cases/opt, test/plans/feat/opt
- branch still present: -
- subject: pass-as-function: fold 不许折掉 :struct/copy_arr（Lang 与 C++ 两侧同改）

`back_e.cml` 的"同一函数调两次、列表被共享改写"缺陷，落点在 `fold`：**不跑任何 inline、只跑 `fold` 就出现，且 Lang 与 C++ 两侧同错**。

判据读数（`lane-stdlib-reds` 交回原文，逐 pass 前缀，两侧各自跑）：
```
stage0 无 pass        lang 108.0 / 3 项    cxx 108.0 / 3 项   ← 都对
stage1 opt::fold      lang 216.0 / 9 项    cxx 216.0 / 9 项   ← 都错
stage2 +cse           同上                 同上
stage3 +dce           同上                 同上
stage4 +inline        lang 108.0           cxx 108.0
```
GIR 计数佐证（`std::jgir canonical=true std::nop`）：`:struct/copy_arr` 从 **1 → 0**、`DATA` **19 → 20** ⇒ `fold` 把"循环起点的私有副本"折成了常量本身，之后 `append_arr_owned` 写在共享常量上。克隆没参与；`draft_clone.cpp:405-414` 的 `.runtimeFlags = sourceNode->flags` 证明克隆带了 `kGCNodeFlagConstant`。

**修**：让 `:struct/copy_arr` **不参与 `fold`**，Lang（`src/stdlib/opt.cml` 的 fold 规则集）与 C++（`std::cxx::fold` 同一处）**同一判据、两侧一起改**。不动 `copy_arr` 的实现、不动 `writableInPlace`、不给值加位、不折成别的东西。

**判据**：①`back_e.cml` stage0–stage4 **五段**两侧逐字节一致，且 stage1–3 必须是 `108.0` / 3 项 ②新增用例进仓库（同一函数调两次各 3 项；`std::nvm`/`std::fvm`/不开优化三者一致）③`feat/opt --tier fast` 新增红 0 ④`-AsMerge` + `.lane` ⑤`diff --stat` 只该有两侧 fold 那一处 + 新用例与计划。

**枝**：`lane/opt-array-share`（现 `cb732ca3e6`，净 0 行，含一次 revert）——**在这一枝上继续，不删、不另开**。

## task-626 [B] in_progress

- revision: 2
- ownerId: f0a1ecde-d416-4b89-a7fe-ea6dbb579619
- blockedBy: -
- writeScopes: benchmarks/rq2
- branch still present: -
- subject: cc-eval-readings: benchmarks/rq2 训练程序补成四段并在构建机跑通 C0/C2/C3

决策者 `D-1130-351` 的 CC 数据缺口里**最要紧的一件**：RQ2 头条 H2 一个数都没有（替身 mlp 没有设计要的四段，C0/C2/C3 都待跑）。设计页在 integration 上：`internal/plans/2026-11-30-cc-data-gaps.cn.md` —— **先读它**（`git show origin/integration:internal/plans/2026-11-30-cc-data-gaps.cn.md`），按页里"四段"的定义与行列来，不自己发明分段。

**交付**：`benchmarks/rq2/` 下的训练程序，**四段可分别运行**：
1. 读数据（data）
2. 标量特征（scalar features）
3. 训练（train）
4. 评估（evaluate）

**今晚的判据（构建机，`camel-remote.ps1`）**：
1. **四段各自能跑通**（`BUILD_EXIT=0` + 每段 `exit 0` + 每段最后一行有可读的输出），**逐段贴 stdout 末几行**。
2. **C0 / C2 / C3 三条对比配置的对错**（按设计页的定义；若页里 C0/C2/C3 指"基线/某两级优化/某后端"，以页为准并在交回里写明你实际跑的是哪三条命令）：每条给出 `exit` 与**结果是否一致**（同一随机种子、同一数据；不一致就贴两份输出原文）。
3. **`tiles::compile` 能编它**：贴编译命令与 `exit 0`、以及产物路径；不能编就把诊断原文贴出来（那是读数，不是失败）。
4. **固定随机种子**并写进程序（结果可复现），数据用仓库里已有的 benchmark 数据或程序自己生成（**不要联网、不要下载**）。
5. **C1 不做**（等 `jit-exec-onto-invoke` 合入后补），**GPU 计时不做**（工作站核 GPU 后另做）。

**约束**：只动 `benchmarks/rq2/`（新目录）；不改 `test/plans/**`、不改 `internal/work/**`、不推枝；跑完在交回里写清"哪段用了多长"只作参考（构建机时间不是性能读数）。

**交回**：四段程序的文件清单 + 四段各自的命令与末行输出 + C0/C2/C3 的对错表 + `tiles::compile` 的读数 + 一句"四段是不是设计要的那四段"（是/不是+原因）。

## task-628 [B] in_progress

- revision: 3
- ownerId: d161bc59-f353-41de-a201-dbc17a8429c7
- blockedBy: -
- writeScopes: benchmarks
- branch still present: -
- subject: cc-eval-readings: "不捕获"覆盖面表（公开代码移植六个程序，Lang/JAX/torch 三列）

**决策者 `D-1130-354` 订正后的定义（取代任务原描述）**：RQ2 另一半"不捕获"的覆盖面表（§3 RQ3 与 §6.5）。

**样本必须是公开代码的移植**：
- 从公开仓库挑**六个**，各取几个函数移植到 `benchmarks/rq3/` 下（新建子目录，例如 `benchmarks/rq3/capture/`）；
- 挑**带数据相关循环、效应或动态形状**的。决策者点名的例子（按需选六个）：`pytorch/examples` 的 `reinforcement_learning/reinforce.py`（回合长度由环境决定）、`time_sequence_prediction`（未来步预测循环）、seq2seq 的 beam search（数据相关 `while`）、minGPT/nanoGPT 的 `generate`（逐 token 采样循环）、torchdiffeq 的 `odeint`（自适应步长）、带提前停止的训练循环；
- **每个程序页首写**：仓库 URL、**提交号**、**许可证**、**取的函数名**。
- **不用** `benchmarks/rq3/autodiff/` 那批（决策者子代理自写，不是公开代码移植）；**不用** `known_defects/` 与 `refusals/`（那是 Lang 自己的短处，不能当"不捕获"的论据）。

**三列**（每个函数一行）：
1. Lang：**是否要改写**（`#gpu`/阶段调用/改循环形状），依据=触发改写的那一行；
2. JAX：在 `jit` 下**是否要改写**（`lax.while_loop`/`fori_loop` 等），依据=异常或触发行的原文；
3. `torch.compile`：**断图次数** + `torch._dynamo.explain` 的**原文**。

**环境**（已确认）：网络可用（`raw.githubusercontent.com` 可取原文）；JAX 列用 `G:\DevEnvs\Python\Python312\python.exe`（jax 0.12.1）；torch 列用 `G:\DevEnvs\Python\Python311\python.exe`（torch 2.4.1+cpu）。**交回里写明哪一列用哪个解释器。**

**交付**：移植程序 + 比较脚本 `benchmarks/rq3/capture/capture_table.py`（构建机跑、**不计时**）+ 清单；到 12:00 **至少一半样本有读数**（先交 3 个的读数即可）。

**约束**：只加 `benchmarks/` 下的文件；不改语义、不改 `test/plans/**`、不改 `internal/work/**`、不推枝；**移植要写清出处与取了哪几个函数**，不要把原文整文件抄进来（只移植需要的函数并注明）。

**交回**：清单（六程序 × URL × 提交号 × 许可证 × 函数名）+ 脚本路径 + 每函数三列读数（含 `explain` 原文与依据行）+ 一句"到没到一半"。

## task-629 [B] in_progress

- revision: 2
- ownerId: 6c6a265a-7ab7-4b87-81e6-ed36ec3bc25d
- blockedBy: -
- writeScopes: benchmarks/rq1
- branch still present: -
- subject: cc-eval-readings: W7 外部参照程序清单与跑数脚本（Camel 对 CPython/Node/g++）

十二小时表（`ac4343e9b9`）开发**第 3 格**：RQ1 的 **W7 外部参照**（§1.3）：`std::fvm` 对 **CPython**、`std::jit` 对 **Node**、`std::cpp` 对 **g++**，程序取 **AWFY（Are We Fast Yet）** 与 **CLBG（The Computer Language Benchmarks Game）** 的**官方实现**。

**到 12:00 的判据（表里原文）**：「程序清单、各语言版本的出处、跑数脚本在 integration，构建机上逐个核输出一致；计时排工作站」。

**要做的**：
1. 程序清单：从 AWFY / CLBG 官方实现挑几个基准（每个都要**同一算法、各语言版本**：Camel 侧 + CPython + Node + C++），把**出处 URL + 提交号/版本 + 许可证 + 取的哪个实现**写清。
2. Camel 侧程序放 `benchmarks/rq1/crosslang/`（或表里已定的位置，先看表）；**构建机上逐个核输出一致**（`std::fvm` vs CPython、`std::jit` vs Node、`std::cpp` vs g++），贴每对的两份输出与 `cmp`/等值判定。
3. 跑数脚本进仓库（构建机跑，**不计时**；计时排工作站，脚本要给"工作站怎么跑"的一段说明：绑核、窗口、重复次数）。
4. **网络可用**（我验过 `raw.githubusercontent.com` 200）；取官方实现原文再移植，**不要凭记忆写**。

**约束**：只加 `benchmarks/` 下文件（+ 必要时 `docs/` 支撑说明）；不改语义、不改 `test/plans/**`、不改 `internal/work/**`、不推枝。

**交回**：清单（基准 × 四种实现 × 出处 × 许可证）+ 脚本路径 + 每对输出一致的原文 + 一句"哪些对已核、哪些没核"。若某语言版本构建机上没有（如 node 未装），贴 `node --version` 原文并列为卡点，别猜。

## task-630 [B] in_progress

- revision: 2
- ownerId: 9a270fbb-cd10-42c7-8ea3-b5428fb8cf59
- blockedBy: -
- writeScopes: benchmarks/rq1, scripts, test/plans
- branch still present: -
- subject: cc-eval-readings：覆盖面表（六个移植程序 + 比较脚本 + 一半样本读数）

事项 cc-eval-readings，枝 lane/cc-coverage-table（工作树 D:\Projects\Camel-wt\coverage-table，从 c06817d296 起）。

目标：RQ2「不捕获」覆盖面表（internal/plans/2026-12-01-00-to-12.cn.md 第二节）。六个公开代码移植的程序合成一张清单（移植自哪个公开实现、文件、算什么）；一个比较脚本按至少 fvm 与 cpp（能跑的加 jit）跑并比输出、不比时间；test/plans 下加一个计划钉住脚本行为；构建机上取得至少一半样本读数。

判据（只认读数）：git diff --stat 只有脚本/清单/计划/用例；比较脚本构建机自跑 exit 0 并给逐程序原文；所加计划 [SUMMARY] 与 fail 逐名；未取到读数的样本逐个写原因；读数页不进枝。

交回：枝名与尖 sha、换底后 -AsMerge 读数（[SUMMARY]、fail 逐名、.lane 路径字节、[provenance]）、上述验收读数，不推远端。

## task-631 [B] in_progress

- revision: 2
- ownerId: d161bc59-f353-41de-a201-dbc17a8429c7
- blockedBy: -
- writeScopes: benchmarks/rq1, scripts
- branch still present: -
- subject: cc-eval-readings：W7 外部参照（AWFY/CLBG 官方实现、版本记录、跑数脚本、构建机核输出）

事项 cc-eval-readings，枝 lane/w7-crosslang（工作树 D:\Projects\Camel-wt\mm-capacity，先 rebase 到 c06817d296）。

目标：W7 外部参照（internal/plans/2026-12-01-00-to-12.cn.md 第三节）。AWFY/CLBG 官方实现的六个程序清单（官方出处、文件、工作参数）；CPython/Node/g++ 的版本、优化级别与来源由一个脚本打印；跑数脚本比输出（不比时间）；List 按 DESIGN 13.3 不移植、binary-trees 不纳入并写原因。

判据（只认读数）：版本脚本构建机原样输出；六程序 × 各语言的输出相等读数，跑不通的逐个点名并写原因；git diff --stat 只有清单/脚本/用例；读数页不进枝。

交回：枝名与尖 sha、换底后 -AsMerge 读数（[SUMMARY]、fail 逐名、.lane 路径字节、[provenance]）、上述验收读数，不推远端。

## task-632 [B] in_progress

- revision: 2
- ownerId: 38d13dae-687c-4548-a80f-842cec985a92
- blockedBy: -
- writeScopes: src/stdlib
- branch still present: -
- subject: perf：优化器三笔之第三笔（opt::inline 声明标签两侧同改）

事项 perf，枝 lane/opt-array-share（工作树 D:\Projects\Camel-wt\stdlib-reds，先 rebase 到 c06817d296）。

目标：优化器三笔的第三笔——opt::inline 的声明属性标签两侧同改（internal/plans/2026-12-01-00-to-12.cn.md 第四节 W6）。Camel 侧 src/stdlib/opt.cml 声明的标签与 C++ 侧 std::cxx::inline（src/stdlib/transforms/）各自用自己的拼写读，要让两侧成为同一事实（一个拼写、一个来源），并在注释里写明为什么不能各写一份字符串。第 1 笔已在枝上（fold 的声明属性）、第 2 笔是 lane/opt-inline-vjp-tag（在队列，不归本任务）。

判据（只认读数）：两侧改前/改后 file:line 与那句字符串；一条两侧不一致时会失败的反例 + 改后转绿；feat/opt 计划 [SUMMARY] 与 fail 逐名；--changed 新增红 0 逐名；git diff --stat 只有自己的文件；读数页不进枝。

交回：枝名与尖 sha、换底后 -AsMerge 读数（[SUMMARY]、fail 逐名、.lane 路径字节、[provenance]）、上述验收读数，不推远端。

## task-633 [B] in_progress

- revision: 2
- ownerId: 2fe88d5f-416a-4fdd-ba0d-1c6fcb622653
- blockedBy: -
- writeScopes: src/stdlib/opt.cml, src/stdlib/std/cxx/opt, test/plans/feat/opt, test/plans/feat/parse/golden/ast_hashes.txt
- branch still present: -
- subject: perf：装车 lane/opt-array-share@add0fc478f（fold fresh_result + growth_budget 单一来源）

合并位装车：lane/opt-array-share 尖 add0fc478fa4a0b57555f2a4b55ececc8a19c961，父 = origin/integration ab089c1fff（ahead=2 behind=0，树 0 行，未推）。2 笔：66e528060e（fold 的 freshResult 声明属性，13 文件 +310/−4）、add0fc478f（growth_budget 默认值单一来源，4 文件 +26/−5）。
读数：-AsMerge 4706/4699/fail 1/skip 6，唯一红是 baseline（transpose_loop_escape.two_values_of_two_kinds.nvm）；--changed 344 计划新增红 0；feat/opt 544/544。
.lane：D:\Projects\Camel\.git\camel-read\add0fc478fa4a0b57555f2a4b55ececc8a19c961.lane，1225 字节，base=ab089c1fff、dirty=0、tier=fast、backends=fvm。
注意：opt.cml 只动过 L32 与 L287-300；188-362/560/579-582 未碰；opt.cml 的 golden 行会与 lane/editview-commit 冲突，后合者重录，别抄 6e38f66ca00f8829。
验收：装进 integration 且新尖通过合并门；逐车判词报 Lead。

## task-634 [C] in_progress

- revision: 2
- ownerId: 2fe88d5f-416a-4fdd-ba0d-1c6fcb622653
- blockedBy: -
- writeScopes: test/cases/modules/std/env/unicode/env_paths.cml, docs/test-plans.md, test/tools, test/plans/feat/tools, test/plans/feat/parse/golden/ast_hashes.txt
- branch still present: -
- subject: misc：装车 lane/misc-cwd-writers@ecfbf187d7（CWD 产物修复 + runner 自测）

合并位装车：lane/misc-cwd-writers 尖 ecfbf187d719a5bcee5fe06e2df27e5cb1a71ffc，父 = origin/integration 1f06410fa2（树 0 行，未推）。5 文件 +164/−3：env_paths.cml（认 CAMEL_TEST_TMPDIR）、docs/test-plans.md、ast_hashes.txt 一行重录、test/plans/feat/tools/selfchecks.plan.toml（账本要求）、test/tools/case-writes-stay-out-of-the-checkout.test.mjs（130 行 runner 自测，含反向验证）。
读数：-AsMerge -Tier fast ⇒ 141/141/0、[TREE] clean（0 before/0 after/1050 dirs）、RUN_EXIT=0、no unverified citation 1289/1289、[PASS] selfchecks.case_writes_stay_out_of_the_checkout。
.lane：D:\Projects\Camel\.git\camel-read\ecfbf187d719a5bcee5fe06e2df27e5cb1a71ffc.lane，513 字节，base=1f06410fa2、dirty=0、tier=fast。
注意：check-doc-links 的红是引用格式（要 文件#符号，不能写行号），已改成 check-plan-refs.mjs#worker / ort_const_under_as.py#main；重读再撞按同一形状修，别改检查器。
验收：装进 integration 且新尖通过合并门；逐车判词报 Lead。

## task-635 [B] in_progress

- revision: 2
- ownerId: 41063ea3-7175-4141-a440-2fbd61586af2
- blockedBy: -
- writeScopes: test/plans/feat/modules/graph_function.plan.toml, test/plans/feat/runtime
- branch still present: -
- subject: pass-as-function 收口核（纯读数）

事项 pass-as-function 的收口核，纯读数。在当尖上逐条核它 item.toml 里列的判据，报"成立/不成立/对象不存在"，不改任何代码或期望。

要核的（每条给命令与读数原文）：
1. `pass-as-function：3b 进 integration` —— 用 `git log --oneline origin/integration --grep` 或按 item 正文里点名的枝/提交，确认已进尖；给出 merge commit 与它带的文件数。
2. `inline` 一族：`-Plan test/plans/feat/modules/graph_function.plan.toml -Tier all` ⇒ 贴 `[SUMMARY]` 与每条 `inline_*` 的 `[PASS]/[FAIL]`。
3. `test/plans/feat/runtime` 里与本事项相关的那几条（按 `git grep -n 'function value' test/plans/feat/runtime` 找），贴读数。
4. item.toml 里"第 4 步——已判未达并降为可停格、不追"那条：只核它**没有**被后来的改动重新打开（尖上确实没有相应半成品或 `known_fail`）。

交回：四条各一行"成立/不成立 + 证据原文"，外加一句"这个事项可以关吗、缺什么"。不改文件、不推远端、读数不落页。

## task-639 [B] in_progress

- revision: 2
- ownerId: f0a1ecde-d416-4b89-a7fe-ea6dbb579619
- blockedBy: -
- writeScopes: test/plans/mm
- branch still present: -
- subject: misc: poison 下 prl 与 nvm 输出分叉的只读分诊

只读分诊（`D-1201-074 ⑦`），不改代码、不改计划。

**现象**：`-Tier all` 在当尖读到的 4 条新增红之一：`mm.gc_poison_sweep/poison:para.handoff:shapes.prl` ⇒ `[INFO] differs from poison:para.handoff:shapes.nvm: stdout_normalized`。

**要回答的**
1. **最小复现**：从 `test/plans/mm/` 里找到 `gc_poison_sweep` 的用例定义，把"毒化 GC + `para.handoff` + `shapes` + `prl` 与 `nvm` 两份输出"的命令原文抄出来，缩到一个能 10 秒内跑完的最小程序（放 `D:\Temp\poison-prl\`，不入仓库）。
2. **是否稳定复现**：同一命令跑 10 次，`prl` 侧输出是否逐次相同；`nvm` 侧同样 10 次。贴两个 `sha256` 或 `diff` 首行，判断"每次都不同"（⇒ 竞争/释放后使用嫌疑）还是"稳定不同"（⇒ 语义分叉）。
3. **分叉在哪一行**：给 `diff` 全文（不是前 5 行，若超过 40 行给首 40 行 + 总行数），并判断是"顺序不同"还是"值不同"。
4. **一句判断**：这是**释放后使用 / 数据竞争**的嫌疑（若是，给出你看到的证据：毒化后读到什么值、哪一行）还是**语义分叉**（prl 与 nvm 对同一程序本就该不同且计划没表达）。

**边界**：只读；用现有二进制（写明 `build-info.json` revision 与当尖的关系）；不编译、不改 `src/`/`test/`、不加 `known_fail`、不推、不碰 `internal/work/`。程序与日志放 `D:\Temp\poison-prl\`。交回：四问各一段，末行"释放后使用/竞争 嫌疑 或 语义分叉"。

## task-640 [B] in_progress

- revision: 2
- ownerId: 38d13dae-687c-4548-a80f-842cec985a92
- blockedBy: -
- writeScopes: test/plans/mm
- branch still present: -
- subject: misc: rules.every_exported_rule 的超时按 4 倍余量抬高并写明理由

按 `D-1201-074 ⑦` 与 `D-1201-062 ⑤` 的办法：这条红是**余量口径**问题，不是崩溃。

**读数**：`mm.gc_poison_sweep/poison:modules.rules:rules.every_exported_rule_enters_the_check` ⇒ `[INFO] used 312687 ms of CPU against a 1200000 ms timeout, below the 4x margin: the bound is the work's own time, not a bound`。

**要做的**
1. 找到这条 entry 的 `timeout_ms`（读 `test/plans/mm/*` 里 `poison:modules.rules` 那个计划与 `[defaults]`），把**原文行号与当前值**贴出来；
2. 按 `D-1201-062 ⑤` 的办法把超时抬到"实测 CPU 的 4 倍以上且写清理由"：给出算式（`312687 ms` 实测 ⇒ 取 4× = `1250748 ms`，再留一档余量 ⇒ 具体值由你算，写进注释/字段旁）并**只改这一个值**；
3. 判据：改后在当尖上单独跑这条（`-Plan <该计划> -Tier <该计划所在层> -Jobs 4`，不用等全量），贴 `[PASS]/[FAIL]`、`[SUMMARY]`、`[provenance]`；若仍红，贴新判词并说明为什么余量还不够；
4. `git diff --stat origin/integration..HEAD` 只应有那个计划文件的一两行。

**边界**：**只改超时值**（不改用例、不改期望、不改 `test/tools/`）；`.cml`/`.cpp` 一律不碰；不推；交回前换底到当尖。交回：①原文+当前值 ②算式与新值 ③改后读数 ④`diff --stat` ⑤一句"这个值为什么是它"。

## task-641 [B] in_progress

- revision: 2
- ownerId: 3926ebe5-27c0-43df-9470-8154ae37e9b0
- blockedBy: -
- writeScopes: -
- branch still present: -
- subject: misc: 快层整层在 Debug 产物上的读数（一次，只分类不修）

`D-1201-074 ⑥` 批准的一次读数：**快层整层 × Debug 产物**（**不是 `-Tier all`**）。

**命令**（在宿主、用既有 Debug 产物 `sha256 86f84ebca56d` / `built 2026-12-01T09:17:10`，**只跑不建**；`--build debug` 是既有开关，`camel-remote` 不转发它 ⇒ 走你上次那条路径，允许，但**只此一次**）：
```
node scripts/test.js test/plans --tier fast --jobs 8 --build debug
```
· **先确认宿主空**：`[load]` 若 > 8（1 分钟负载）就**等**，别在高负载下跑；跑前把 `[load]` 或 `uptime` 一行记下来。
· **产物指纹必须是 `86f84ebca56d`**；不是就停手报。

**交回**
1. `[provenance]` 原文（含 `tip`/`binary built`/`sha256`/`tree`/`tier`）；
2. `[SUMMARY]` 原文（`total/pass/fail/skip/killed by a signal`）；
3. **逐条 `[FAIL]` 名字 + `[INFO]` 首行**（有 signal 的写明 `signal`）；
4. **与已分诊的 5 条对照**：`runtime.invariants.node_body…`、`analysis.parallelism.fvm`、`commit_checks.camel_pass_is_asked_when_the_build_asks`、`opt.rewrite_application.abandoned_leaves_nothing`、`opt.savepoint.rewrite_and_round` —— 哪几条还在、哪几条不见了；
5. **新增的 Debug 红**（不在那 5 条里的）逐条列名 + 判词首行 —— **只分类，不修**（口径 / 真缺陷 二选一，附一句依据；不确定就写"待定位"）。
6. 日志落 `D:\Temp\dbg-fast-all\`，**不入仓库**。

**边界**：不重建、不改仓里任何文件、不加 `known_fail`、不做分诊结论之外的改动。

## task-646 [C] in_progress

- revision: 2
- ownerId: f0a1ecde-d416-4b89-a7fe-ea6dbb579619
- blockedBy: -
- writeScopes: test/cases/stress, test/plans/stress, test/selection/coverage-table.json
- branch still present: -
- subject: prl-parallel: 把 prl 的 UAF 做成永久的 stress 用例（不会被自动跑到）

**目标**：把今天定性为 **UAF** 的 prl 缺陷做成一个**永久的、不会被自动跑到的压力用例**，让它不再只活在临时目录里（现在证据只在 `D:\Temp\poison-prl\shapes_min.cml` 与我写的 `internal/work/prl-parallel/history.md`）。

**已定的读数（`task-639` 交回，别重测）**
- **prl + poison 20 次：13 次 `786497`（正确）、4 次错值（`684860`×2、`771989`、`732681`）、1 次 SIGSEGV `rc=139`** ⇒ 这不是语义分歧，是**读已移动对象**。
- nvm + poison 10/10 正确；prl 不毒化 10/10 正确；宿主二进制 `sha256 465f28485146`。
- 触发形状：**串行驱动在并行内层函数周围分配**（`churn`/`mix`），最小复现 `D:\Temp\poison-prl\shapes_min.cml`（30 行，0.2 s）。
- 判据必须是"**20 次全同且无崩溃**"，偶尔跑绿不算好。

**要做**
1. 新增 `test/cases/stress/` 下的压力用例（`plan-kinds.mjs` 把 `stress/` 判作 stress ⇒ **任何自动读数都不跑它**，这正好承受它的偶发性），内容取最小复现的形状（去掉临时文件里的宿主路径）。
2. 新增对应 `test/plans/stress/…plan.toml`：**不写 `tier` 之外的自动层**，只登记这一条；期望写成"**正确值是 `786497`**"，并把 UAF 的性质写进计划注释（哪一行、为什么偶发）。
3. 用 `node scripts/coverage-table.mjs --tier fast` 重生成 `test/selection/coverage-table.json`（新增计划会动选择表），把重生成的表一起提交。
4. 宿主上真跑一次这个用例 **20 遍**（`-Plan <这个 plan> -Tier all` 或直接重复单条），把 20 次的 `rc` 与输出逐行贴回（**允许看到错值/崩溃**——它是缺陷的证据，不是你做错了）。

**判据**：`node test/tools/plan-kinds.mjs` 判它为 stress（贴那行）；`coverage-table --check` rc=0；20 次逐行读数；`check-plan-fields` 0 finding；`git diff --stat` 只应有新用例、新计划、重生成的表。

**边界**：只加用例与计划，**不改 `src/`**；不把它放进 `feat/`、`regress/` 或任何自动层（偶发红会污染整层读数）；不 `known_fail`（那不是"允许失败"的东西，是"已知的缺陷"，而这个还没有被修的计划）；不推远端。

## task-648 [C] in_progress

- revision: 2
- ownerId: 29e53810-f308-47a8-9ac4-6fcec2f4fba9
- blockedBy: -
- writeScopes: test/cases/modules, test/plans/feat/modules, test/plans/feat/parse/golden/ast_hashes.txt, test/selection/coverage-table.json
- branch still present: -
- subject: pass-as-function: 用一条用例认证 tiles::census 能当值调用（模块遍即函数值）

来自 `task-644` 的只读盘点：`module-pass-value` 三条判据里**只有第 ① 条还站着**，而它**只差一条用例**（`tiles::census` 当值取用并调用）。`36ed88c471` 已给 `src/stdlib/tiles.cml` 补上 `import { is_function } from types`（尖上已是 `tiles.cml:30`），所以现在这条用例应当绿。

**背景读数（`task-644` 在宿主 `e9c08fcc7e` 上取，别重测机制）**
- `graph::probe_handle` 取值 `rc=0`；调用跑完它的自测序列并以**文档写明的** abort 收尾（`graph.cml:609-612`「the abort the region guard raises」），**不是缺陷**；
- `tiles::census` 在**缺那行 import 的旧树**上被 `error[SemanticDiag::WhenPredicateNotImported]` 拒；当**流水线词**是好的（`rc=0`、`TILES_CENSUS ops=4 device=4 gap=0`）⇒ 只有"当值调用"这条路径会实例化 `when`；
- `tiles::compile` **按规则不可能当值**（`PassDeclarationStatesResources`，它声明 `uses var driver, external`）⇒ **不要为它写用例**。

**要做**
1. 在**当尖**上真跑一条手写程序（宿主或本地都行），确认 `let p = tiles::census; let g = p(f) !! f` 这条路径 **rc=0**，并把 stdout 原文贴回。
2. 把它落成用例：`test/cases/` 下按现有目录惯例（`test/cases/modules/…`）新增一个 `.cml`，`verify_*` 断言用**现有字段里能表达的最小判据**（如 `expect_exit_code` / `expect_stdout_contains`），**不要**发明新字段。
3. 在**已有**的 `test/plans/feat/modules/…plan.toml` 里登记这一条（能复用就别新建计划文件）。
4. 新增 `.cml` 要重录 golden：`node test/tools/run-tests.mjs --update-golden -Check ast-hashes`（或项目惯用形态，按 `--help` 来），贴 `N file(s) checked, M stale` 与重录后 `0 stale`；`node scripts/coverage-table.mjs --tier fast` 若选择表随计划条目变化就重生成并提交。
5. `node test/tools/check-plan-fields.mjs` ⇒ `0 finding(s)`。

**判据（要读数原文）**：① 手跑 stdout 与 `rc`；② 该条目在 `feat/modules` 计划里的 `[PASS]` 行与 `[SUMMARY]`；③ `-Check ast-hashes` 的两行；④ `check-plan-fields` 的 `findings=0` 行；⑤ `git diff --stat origin/integration..HEAD`（只应有新 `.cml`、计划条目、`ast_hashes.txt` 那行、必要时选择表）。

**边界**：**不改 `src/`、不改 `tiles.cml`、不改语义**；不为 `tiles::compile` 写用例；不 `known_fail`；不推远端；交回前换底到当尖并给 `-AsMerge` 读数（规则 24）。

## task-649 [B] in_progress

- revision: 2
- ownerId: 41063ea3-7175-4141-a440-2fbd61586af2
- blockedBy: -
- writeScopes: src/kernel/runtime/draft_undo.cpp, test/passes/test/undo_selfcheck.cpp
- branch still present: -
- subject: misc: undo 审计改成比图不比槽表，并补一条会追加节点的自检探针

先读 skill `camel-lane`。自己建车道：枝名 **`lane/undo-check-graph-not-slots`**，cwd 用自己的工作树（`internal/tools/new-worktree.ps1`），不要在 `D:\Projects\Camel` 或 `Camel-wt\docs` 里干活。

## 背景（已定位，不要重查根因）
`draft_undo.cpp(712)` 的两条 Debug 红是**同一根因**：
- 审计 `draft_undo.cpp:702-714` 用标记处的整份草稿副本**逐槽**比（`takeUndoSnapshot` `:180-231` 每节点槽一条）；六类 `Nodes/Regions/Scalars/Ports/Types/LowLevel`（`undoMismatch` `:234-275`）。
- `Nodes` 两半：体内改写（`noteOriginalNode:346`，有钩子）与**追加节点**（无钩子，靠"回滚把计数退回去"补偿）。补偿只补一半：`addNode`（`draft.cpp:1363`）无记录；回滚走 `eraseNode`（`draft.cpp:2069-2070`）**只置 `nullptr`、表不缩**，`rollbackTo` 也不 `resize`（同函数截了 `staticSlots_`/`lowLevelEdits_`/`lowLevelSeen_`，唯 `nodesById_` 不截）⇒ `sameNodes:74` 第一条立刻倒（3 槽 vs 5 槽）。
- **契约现行**（决策者已确认）`draft.h:987-992`「The **ids** are not given back: `addNode` never reuses one… the nodes go and the id space keeps them.」⇒ **逐槽比较本来就和契约矛盾**。

## 决策者 `D-1201-075 ③` 的裁定，照做
1. **现在就把检查侧改成"比图"**：`sameNodes` 改为 —— ① 标记前**每个 id 的节点体与五张读者表**相同；② `id >= snapshot.nodes.size()` 的槽**必须全是 `nullptr`**。**这不是放宽**：任何**活着的**泄漏节点仍抓得到（占着 `>= mark` 的槽且非空）；"删掉节点只留死槽"不再算泄漏。注释写清与 `draft.h:987-992` 契约的关系。
2. **补一条会追加节点的自检探针**：`test/passes/test/undo_selfcheck.cpp:107-120` 的 `UndoClass::Nodes` 探针只 `setNodeRuntimeFlags`（体内改写）、从不追加 ⇒ 这是覆盖缺口。新增追加探针（`addNode` 后回滚，断言活节点数回去、死槽允许留着）。

## 判据（都要读数原文）
1. **Debug 复验两条红转绿**：Debug 产物上跑 `opt.rewrite_application.abandoned_leaves_nothing`、`opt.savepoint.rewrite_and_round`，贴 `[PASS]` 行 + `[SUMMARY]`；同一产物上 `--tier debug` 仍全绿（`3/3` 之类）。
2. **Release 不退化**：`-Plan test/plans/feat/opt -Tier fast` 贴 `[SUMMARY]`，`fail` 不高于基线。
3. **新探针确实能抓**：先临时改成会泄漏**活**节点的写法跑一次，贴它**报红**原文；还原后贴**绿**原文。**这步不能省。**
4. `check-plan-fields` ⇒ `findings=0`；`git diff --stat origin/integration..HEAD` 只有 `draft_undo.cpp` 与 `undo_selfcheck.cpp`。

## 边界
**不动 `draft.h` 契约**、不动 `rollbackTo` 记账（冻结后另一件事）；不改测试期望；不 `known_fail`；不推远端；交回前换底并给 `-AsMerge` 读数。Debug 构建走宿主（`--build debug` / `out/debug`），不要在合并位本地建。

## task-650 [C] in_progress

- revision: 2
- ownerId: b91f277b-dd5d-46fc-be53-447a63bf2822
- blockedBy: -
- writeScopes: src/kernel/runtime
- branch still present: -
- subject: prl-parallel: 定位毒化 GC 下读到已移动对象的根因（哪个对象、哪个安全点漏根）

先读 skill `camel-lane`。自己建车道：枝名 **`lane/prl-parallel-uaf-root`**，cwd 用自己的工作树，不要在 `D:\Projects\Camel` 或 `Camel-wt\docs` 里干活。**两小时为限**。

## 已有的读数（不要重测）
- prl + 毒化 GC 跑 20 次：13 次 `786497`（正确）、**4 次错值**（`684860`×2、`771989`、`732681`）、**1 次 SIGSEGV `rc=139`**；nvm+毒化 10/10 正确；prl 不毒化 10/10 正确；宿主二进制 `sha256 465f28485146`。
- 触发形状：**串行驱动在并行内层函数周围分配**（`churn`/`mix`）；最小复现 `D:\Temp\poison-prl\shapes_min.cml`（30 行，0.2 s）。
- 性质已定：**不是语义分歧，是读到已移动对象**。

## 要回答的（每条要 `file:line` 与原文）
1. **哪个对象被移动后仍被读**（closure 捕获？结点数组？帧？）：给据以判断的代码位置。
2. **哪个安全点漏了这个根**：prl 的根集合怎么收集、哪些"借出/交接的帧"参与、**漏的是哪一处哪一句**。看的是"根集合的构造"，不是"读的时候有没有加锁"。
3. **核一条旧答复是否照做**：11-29 有一页答过「借出的帧是不是改它的那个线程的根」。找到它（`grep -rn '借出的帧' internal/reports` 或 `git log --all -S`），抄出结论，再**核对现在的实现是否照那个答复做了**——没做就是根因。
4. **判定修法规模**：若"漏登记一处根"（≤2 行、一处），给补丁与"为什么覆盖全部失败路径"；若牵动根集合模型/帧所有权 ⇒ 判大改、停手。

## 判据
- 定位结论三段（对象 / 安全点 / 漏的那一句）。
- 若判小修并做了：**20 次逐行**（要求 20 次全同 `786497` 且无崩溃）+ **四路不毒化仍对**（`-Tier fast` 的 prl 相关计划 `[SUMMARY]`）+ `git diff --stat` 只有那几行。
- 若判大改：停手、不提交、写清"哪一层要动"。

## 边界
不改测试期望、不加 `known_fail`；不跑全量整层；不推远端；**两小时到点就交回**（写清"到哪一步、下一步是什么"比硬撑有用）。毒化开关用法见 `D:\Temp\prl-w03\` 与 `internal/work/prl-parallel/history.md`。

## task-654 [B] in_progress

- revision: 8
- ownerId: 6c6a265a-7ab7-4b87-81e6-ed36ec3bc25d
- blockedBy: -
- writeScopes: -
- branch still present: -
- subject: prl-parallel: 当尖三程序三条腿窗口读数（fvm / prl 默认 / prl bytecode=false，P=1/4/8/16 各 5 次）

决策者 `D-1201-083`（负责人原话："定版前完成，没有商量余地"）：**prl 在负责人自己的三个程序上不再加速，这是回退，要找回来。**

**这一格 = 第 (1) 步：当前尖上的窗口读数（配方照 W4），只量、不修。**

**三个程序**：`benchmarks/parallel/cases/merge_sort.cml`（叶子 1e6 由 C++ `array::sort` 算、上层 Camel 自动调度）、`mc_pi.cml`、`monte_carlo.cml`。
**线索（未核）**：`benchmarks/parallel/README.md:67` 写 `std::prl bytecode=false evaluates every graph itself, as before 4.3.3`；4.3.3 起 prl 默认走字节码交接；昨晚分诊看到**图节点求值器一次没被调用**。

**要做**
1. **先印命令，别自己发明**：`pwsh -NoProfile -File internal\tools\prl-window.ps1 -Commands` —— 它从 `internal/reports/2026-12-01-w4-prl-window-recipe.cn.md` 的页面原文打印命令（T_S = `std::fvm -t 1`、T_1 = `std::prl -t 1`、T_P = `std::prl -t P`）与窗口纪律；**贴它打印的原文（含它标的 `文件:行号`）**。缺行或缺二进制时它 exit 2 且不写文件——**照实报，不许绕**。
2. 在**当尖**（`bad2e432fc` 或更新，`fetch` 记 sha）上跑：三程序 × {`std::fvm -t 1`、`std::prl -t P`（默认）、`std::prl bytecode=false -t P`} × `P=1/4/8/16`，**每配置 5 次取中位数**；另采 `stats=true` 的 **offered/taken**（这是"图里彼此独立的部分有没有被切成任务"的直接读数）。
3. `pwsh -File internal\tools\prl-window.ps1 -Table` 把日志读成表（`<program>.<leg>.<i>.txt`，一个 run 一个文件），贴**表原文**（runs/median/四分位/min-max/dispersion/sum/ratios）。
4. 给判据读数：`T_1/T_S <= 1.1`、`T_S/T_P` 与 `T_1/T_P` 各程序各 P 一行；**一句话**：默认 prl 在 P=8/16 相对 fvm 到底加不加速。
5. **窗口纪律**：本机是负责人工作站——**不关他的程序、不动安全防护**；绑核号、电源计划原文、前后负载都进读数；做不到就记"不可比"，**不许把不可比的数当读数**。

**交回**：① `-Commands` 原文；② 三条腿 × 3 程序 × 4 个 P 的表；③ offered/taken；④ "默认 vs `bytecode=false` 谁快"的一句判定（**这决定回退在默认路径还是别处**）；⑤ 窗口纪律四项原文；⑥ 树 `status` 空、未推。

**边界**：只读只跑；读数落 `D:\Temp\prl-window\`；不改 `src/`、`test/`、`internal/`；**不改三个用例**；不为让数字好看改 `-t`。**一步一报**（决策者每半小时查一次）。

## task-655 [C] in_progress

- revision: 4
- ownerId: f0a1ecde-d416-4b89-a7fe-ea6dbb579619
- blockedBy: -
- writeScopes: -
- branch still present: -
- subject: tools: 记录目录排出覆盖表扫描范围（+自测"只加一页报告仍绿"）与 merge-batch 推前最终门禁

决策者 `D-1201-081 ①` 定了口径（上一条派工在此基础上再加一条）：**`internal/reports/`、`internal/work/` 这类记录不进覆盖表的文件清单**——"覆盖表回答的是'改了哪些文件该读哪些计划'，记录不选计划、也不该让表过期"。

**这一格做两件（同一枝、同一批）**

**(A) 把记录目录排出覆盖表的扫描范围**（`scripts/coverage-table.mjs`）：让 `files` 输入不再把 `internal/reports/`、`internal/work/` 算进去（看它现在是按什么范围枚举文件的，最小改动把那两类排除；生成物里若有这些路径的行，一并去掉）。**判据**：`node scripts/coverage-table.mjs --check` 在当尖 exit 0；`node scripts/coverage-table.mjs --tier fast` 重生成后 `git diff --stat` 只该动那张表本身；**自测**：只新增一页 `internal/reports/` 的报告（新建一个临时 `.tsv` 或 `.cn.md`）后 `--check` **仍 exit 0**（这是决策者点名要的那条自测，把临时页删掉再交回）。

**(B) 推前最终门禁**（前一条派工的原内容，继续做）：合并与生成物提交之后、push 之前，在这棵"要推的树"上跑 `coverage-table --check`（红则 `--tier fast` 重生成再 check）与 `reports-index --check`（同处理），红了不推；推送后核 `origin/integration` 等于刚才检查的 HEAD，不等按"尖动了"重来。**判据**：两棵树在干净检出里 `--check` 绿（一条代码车 + 一条带新页的车）+ "红树被拦下不推"的一次读数。

**边界**：只改 `scripts/coverage-table.mjs`、`scripts/merge-batch.mjs`（与必要夹具 `test/tools/merge-batch.test.mjs`）；不改判据口径、不放宽检查、不 `--no-verify`、不手工补表；`internal/` 归协调者；分支沿用 `lane/tools-merge-batch-check-once`。夹具：`node --test test/tools/merge-batch.test.mjs` 原文 + `selfchecks.merge_batch` 计数不得变差。

## task-656 [B] in_progress

- revision: 2
- ownerId: 65fffd01-67f0-4ffd-ba10-5f3e7d13b0a8
- blockedBy: -
- writeScopes: -
- branch still present: -
- subject: release-0-3-0: 论文数字的冻结前彩排——每个数字的命令在当前尖端真跑一遍，标出照抄会失败的

目的：冻结夜（12-03 20:00 之后）要**按 release commit 重跑论文的每一个数字**。现在先在同一套命令上做一次**彩排**，把"照页面敲会失败"的地方提前抓出来（上一轮已经连抓三个量具陷阱：`-Tier` 少 `-Plan`、`-Tier all` 少 `-Backends all`、`--verify-doc` 要本树安装）。

**要做**
1. 从冻结页 `internal/reports/2026-12-03-freeze-night-plan.cn.md` 与 `internal/reports/2026-12-01-w6-freeze-night-commands.cn.md` 里，把**每一个论文数字**对应的命令抄成一张表：**数字 | 它的命令 | 期望读数 | 所属页面 | 需要的前置**；
2. 在当前 `origin/integration` 尖端上**逐条真跑**（用干净的检出；一次一条，`-QueueOnTreeLock`），把**实际读数**填进同一张表；每条记下 `[provenance] tip` 与 `binary built`；
3. 标出三类问题：**命令跑不起来**（缺开关/名字变了/路径不对，贴报错原文）、**跑得起来但读数与页面不符**（贴两个数）、**读数相符**（打勾即可）；
4. 特别核这三条已知易错项：① 要"整层"读数必须 `-Plan test/plans -Tier all -Backends all` 三件齐（缺 `-Backends all` 会得到 `14713 / back end not selected: 3437` 那种假读数，正确形如 `16276 / 0`）；② `docsgen`/`reports-index`/`diagnostics-catalog`/`stdlib-reference` 这类工具**只有 `--check` 是只读**（`--help` 会真的写文件或 exit 2）；③ 重生成类命令必须"只读检查 → 重生成 → 再只读检查"。

**交回**：① 数字总表（数字 | 命令 | 期望 | 实际 | 判定）；② **"照抄会失败"清单**（每条给页面 `file:line`、错在哪、正确写法）；③ 一句"冻结夜这份清单还缺哪一步"。
**边界**：**只跑只读**；不改页面、不改脚本；不 `-Generate`、不 `--update`、不 `--write`、不推；产物写进 `D:\Temp\` 下自建目录并写清单。

## task-657 [B] in_progress

- revision: 3
- ownerId: b4df4317-4473-4ec6-abd6-ee3712382e1c
- blockedBy: -
- writeScopes: -
- branch still present: -
- subject: effect-declarations: #5 `pure` 读外部资源不算超承诺（改检查一处判断），冻结前

决策者 `D-1201-079 ①`：**走 (i)——检查让步**。原则 3.3 原句写明"`pure` 承诺函数没有写入……**读什么都可以**（读是依赖，负责人 2026-11-14）"。所以把"外部资源的**读**"排除出 `pure` 的超承诺判定。

**事实**：`test/cases/effects/pure_reads_an_external_resource.cml` 的 `exists` 明写 `pure`（源文件 `:11`），体读 `fs::exists`；判据在 `src/kernel/.../resources.cpp:1562-1564` 把 external 读算作"超承诺"⇒ 该用例红。

**要做**
1. 在 `resources.cpp:1562-1564` 一带，把**读**（external 的 `r` 位 / 纯读访问）排除出"承诺超了"的判定：`pure` 只禁**写**（`w`/`m`）。**"写 external 仍算超承诺"这一半不许动。**
2. 判据（决策者原话）：
   - `test/cases/effects/pure_reads_an_external_resource.cml` **转绿**（贴运行原文）；
   - **其余 11 例不变**：`PassEffectContainment` 那 12 例里除 #5 之外的 11 个，贴改前/改后逐个名单（12 例名单在 `internal/work/effect-declarations/history.md`）；
   - **全量效应计划** `[SUMMARY]` 改前/改后**不变差**（逐条比，新红 0；若计划目录名不是 `test/plans/feat/effects`，先 `git grep -l effects test/plans` 找对）；
   - 交回前换底到当尖、干净检出，按 `camel-lane` skill 的 `-AsMerge` 读数。
3. **不许**改用例、改原则文档、改 `pure` 的定义；只改检查的那一处判断。若发现还有孪生检查（第二个发布口 `builder.cpp:1911-1917` 一类），**列出来并说明为什么这次不动它**。

**边界**：只碰这一族检查（`resources.cpp` 与直接相关的判据函数）；不改语义其它部分；`internal/` 归协调者；分支 `lane/effect-declarations-pure-reads`。**两小时盒**，到点交回。

## task-658 [B] in_progress

- revision: 6
- ownerId: b4df4317-4473-4ec6-abd6-ee3712382e1c
- blockedBy: -
- writeScopes: -
- branch still present: -
- subject: release-0-3-0: 冻结夜彩排（批 B）——把"当时不可量"的那几条逐条判成 能跑/缺什么/该删

批 A 彩排已交回（结论已进 `2026-12-03-freeze-night-plan.cn.md` 的「冻结夜彩排」段）。**这一格是批 B**：论文里另外那几条**当时被记为"不可量"**的读数，现在再试一次——冻结夜不能带着"不可量"的格子交稿。

**背景（页面 §6.1 批 B 与 §3-4 / W2·§4-1 / W3·W6）**
- §3-4 的几条、W2 / §4-1、W3 / W6 当时都记成"不可量"，原因分别是：没有可重跑的命令、依赖未落尖的枝、或要在工作站上绑核才可比。
- 现在尖已到 `87028974c8`（或更新），**其中一些可能已经可以量了**。

**要做（只读只跑；每条都要能重跑）**
1. `git fetch` 记尖 sha；**逐条**打开 `2026-12-01-paper-numbers-copyable.cn.md` / `2026-12-02-paper-number-provenance.cn.md` / `2026-12-03-freeze-night-plan.cn.md` 里标"不可复现 / 不可量"的行；
2. 对每一条给三选一：
   - **现在能量**：给命令原文 + 读数 + 树 sha + `-Backends`/`-Jobs`（静态计数写"不适用"）；
   - **仍不可量**：给**缺什么**（缺命令？缺落尖的枝？缺工作站绑核？缺哪台机器上的什么读数？）——**要具体到"缺哪一件事"**；
   - **该删**：这条数字在论文里没有定义、也没有可重跑的路径 ⇒ 给"建议删除"及其理由；
3. 特别注意这三类：
   - **W2 / §4-1**（若涉及并发/负载）：**构建机不量时间**，只判对错；时间类只能标"需工作站绑核"；
   - **W3 / W6**：若依赖某条未落尖的枝（`lane/opt-inline-vjp-tag`、`lane/fvm-signature-probe`、`dm/*`），**点名是哪条枝、它现在落后多少**，不要笼统写"依赖未完成"；
   - **§3-4**：逐条给"能/不能"；
4. 一句总结：**批 B 里有几条冻结夜必须重跑、几条可以在论文里删掉、几条需要另外的机器**。

**交回**：① 逐条三选一表（命令原文 / 缺什么 / 建议删）；② 总结一句；③ 树 `status` 空、未推、仓库零改动；④ 读数落 `D:\Temp\paper-batchb\` 并写清单。

**边界**：只读只跑；不改 `internal/`；不 `--update`/`-Generate`；构建机有人跑就 `-QueueOnTreeLock`；**不许为了"有数"自己发明命令**——要能指到页面原文或说明"这是新命令、定义是我补的"。

## task-659 [B] in_progress

- revision: 6
- ownerId: b91f277b-dd5d-46fc-be53-447a63bf2822
- blockedBy: -
- writeScopes: -
- branch still present: -
- subject: ssa: 冻结夜彩排——在当尖把论文 ssa 那一节的每个数（4564/3170/173/55/1166/3301/3289/12）重新量一遍

**ssa 那一段的冻结夜彩排**：论文里 ssa 那一节的每个数都是在 **`ea062afec2`** 上量的，而尖已经走到 **`bad2e432fc`**（中间还落过 promotion 106/107）。冻结夜要按冻结尖重数——**现在先干跑一次**，把"哪些数已经漂了、哪些数只随语料变"提前钉死。

**论文正在用的那行（`ea062afec2`）**
```
语料 4564 = 3170(ssa 跑通) + 173(具名拒绝) + 55(内部) + 1166(其它)
3301 = 3289(graphOk) + 12(containment)
默认可用 3301 / 图可读 3289 / containment 12 / 退回 cell 0
```
**173 的七个形状**：`var` 到写调用的调用 87、捕获 `var` 54、flat 21、loop-carried 3、branch arm 2、导出值 0（=167），加 arm-crossing 5、JOIN-type 1；19 例（11%）命中 ≥2 形状；粒度 = 每个顶层语句只报第一次拒绝。

**要做（只读；用你自己那套 `census.mjs`，脚本不进仓库）**
1. `git fetch` 记**当尖 sha**（`bad2e432fc` 或更新），在同一二进制/同一 `-Jobs` 下把上面**每一个数**重数一遍；
2. 给表：`数字名 | 论文值 | 本次读数 | 差 | 命令原文 | 树 sha`；**差不为 0 的**要说清原因（是"语料变了"、"某个用例被改/删/加"，还是"读法不同"）；
3. 特别核这三条**恒等式**是否仍成立：`语料 = 3170+173+55+1166`、`3301 = 3289+12`、`173 = 167+5+1`；
4. 给一句：**这五个数里哪些"只随语料变"（冻结尖再落用例就会漂）、哪些"已经漂了"、哪些"重跑不出来"**；
5. 若某条重跑不出来（例如需要未落尖的枝、或旧脚本依赖旧路径），**照实说缺什么**，不许拿旧值顶。

**交回**：① 上表（带命令原文与树 sha）；② 三条恒等式的成立/不成立；③ "可复现 / 已漂 / 只随语料变 / 跑不出来" 四类名单；④ 树 `status` 空、未推、仓库零改动。

**边界**：只读只跑；读数落 `D:\Temp\ssa-dryrun\`；不改 `internal/`；不跑 `stress`；不 `-Generate`/`--update`；构建机有别的 run 时 `-QueueOnTreeLock`。

## task-662 [B] in_progress

- revision: 2
- ownerId: d161bc59-f353-41de-a201-dbc17a8429c7
- blockedBy: -
- writeScopes: -
- branch still present: -
- subject: pass-as-function: 把 lane/pass-entry-from-tip 换底并解 pass_call_operator.cpp 冲突

目标：把 `lane/pass-entry-from-tip` 换底到当前 `origin/integration` 尖，并在唯一冲突文件上做出**两边都对**的解法，重出枝面读数交回。

工作树：`D:/Projects/Camel-wt/pass-fn-3b`（该枝在这里，工作区外，故 write_scopes 留空）。刀口：
- `merge-tree --write-tree <尖> e79e6e99f1` ⇒ exit 1，唯一冲突 `src/stdlib/std/exec/pass_call_operator.cpp`；
- 冲突来由：今 18:06 落的 gate 车 `49060f192a` 也改了同一文件（`77+/5−`，**把程序内 `with` 参数写成管线词**），而该枝对同一文件是 `25+/83−`；其余 14 个文件与尖无冲突。
- 尖：`7ac720cb10b5`（先 `git fetch`，以当时尖为准）。

判据（交回必须带）：
1. `git rebase <尖>` 干净结束，冲突只用真读两边意图的方式解决：**既保留 `49060f192a` 的"程序内 `with` 参数照管线词写"**，又保留该枝"程序内可调用 pass"的能力；不许为了消除冲突丢掉任一边的行为。
2. 逐条给出**两边原意**（引用 `49060f192a` 的 diff 与枝上 diff 的对应行）与取舍理由；若判断"两边不能同时成立"，**停下报 lead**，不许自选一边。
3. `camel-remote.ps1 … -AsMerge` 出枝面读数（`node scripts/test.js --as-merge`），把 `[SUMMARY]` 与红的用例逐名列回。
4. 该枝原有的 4 份用例 `test/cases/runtime/pass_call/{run_in_program,nvm_in_program,fvm_in_program,run_after_opt}.cml` 必须在读数里出现，并单独报这四条的判词（lead 手上有"当尖二进制 + 该枝用例文本"的旧读数：四条全是 `MaxRecursionDepthExceeded` + rc=1，要报这枝上是不是仍然这样）。

边界：只在该工作树；不推远端；`internal/work/` 不改；读数写进交回由 lead 摘进事项。

## task-665 [C] in_progress

- revision: 2
- ownerId: b4df4317-4473-4ec6-abd6-ee3712382e1c
- blockedBy: -
- writeScopes: scripts/stdlib-reference.mjs, src/stdlib/jit.cml
- branch still present: -
- subject: stdlib-registry: `jit.cml` 是声明模块但 MODULES 未列，消掉这条一直红

慢层与 12-01 基线里的一直红，冻结前应清零：`modules.stdlib_registry` 的 `registry.migrations_stay_migrated` 判词原文 `src/stdlib/jit.cml: 'jit' is a declaration module but MODULES in scripts/stdlib-reference.mjs does not list it`。同一判词在尖 `c4200dc57c` 上单跑同样 FAIL（不是最近哪枝带来）。

要求：
1 先读 `scripts/stdlib-reference.mjs` 的 `MODULES` 与 `src/stdlib/jit.cml` 的声明方式，判断正确修法是"把 `jit` 加进 `MODULES`"还是"`jit.cml` 不该是声明模块"。**若两者都说得通，按"声明的模块清单必须覆盖所有声明模块"这条量具的意图修**，并在提交信息里写理由。
2 若选"加进 MODULES"：核对 `jit` 的 `passes`/`decl` 字段要求，别只加名字。
3 判据（全部带原文）：① `node scripts/test.js test/plans/feat/modules/stdlib_registry.plan.toml --tier all` 该条目 `[PASS]`；② 同计划其余条目红数不增加（`registry.docs_complete` 的 CPU 预算边红照旧、不算本件）；③ `-AsMerge` 0 新红；④ `--stat` 只该 1-2 文件。
4 边界：不改 `jit.cml` 的语义、不动 `jit` 的 pass 实现、不登记 known_fail。

## task-667 [C] in_progress

- revision: 2
- ownerId: fdb3d860-bcd9-49ba-ab57-fc793cf66f92
- blockedBy: -
- writeScopes: scripts/merge-batch.mjs, internal/tools
- branch still present: -
- subject: tools — merge-batch 空门：按条目所需配置建 Debug 读该层并写进合并记录

决策者 D-1202-027 ④ 批的元层改动（归 tools 事项）。

现状（工具洞第五个）：`merge-batch` 只认"有读数"与"没路径可读"两种。选中计划但该 plan 在本次层（fast）里没有任何条目时，`--changed` 报 `[FAIL] this run selected no test at all: 1 plan file(s) were read and none of their entries is in the 'fast' layer`，`camel-remote` 把 `no [SUMMARY]` 判成 failed，`merge-batch` 以 `plan run exit 2` 结束、整枝不落。

要的行为（决策者原话）：选中的计划只有 debug 层时，`merge-batch` 不判失败，也不能当通过。它要按条目所需的配置建 Debug（约 30 s）、读那一层，结果写进合并记录。

判据：① 用"只含 debug 层条目"的计划做夹具复现旧行为（`plan run exit 2`），改后同一夹具：构建 Debug、读到那一层的 `[SUMMARY]`、合并记录里有一行写明"读完的是 debug 层、共 N 条、fail M"；② 该行不是 `Lane-Reading:` 的替代品——有读数的车仍按原路；③ 空选择（没有任何计划被选中）仍按原样（覆盖守卫不改）；④ 既有 merge-batch 自检全绿（`merge-batch.test.mjs` 的既有失败不计：`pages and their generated table arrive meanwhile…` 等两条在基与尖逐名相同）。

边界：只改 `scripts/merge-batch.mjs` 与 `internal/tools/camel-remote.ps1` 的调用/记录，不改 `--changed` 的 exit 2 守卫、不改 `run-tests.mjs` 的层选择规则；不推远端。

## task-668 [C] in_progress

- revision: 2
- ownerId: fdb3d860-bcd9-49ba-ab57-fc793cf66f92
- blockedBy: -
- writeScopes: internal/tools/camel-oversight, scripts/work.mjs
- branch still present: -
- subject: tools：把事项机制在流程里强制住（四项元层）

目标（`D-1202-036`，冻结前做，全是元层、决策者已批）：让"事项"成为流程里绕不过去的东西。

① `/oversee/say` 服务端按同一条规则拒收：没有 `item`，或 `item` 在 `internal/work/` 下不存在，就不入队（任何客户端都绕不过）。
② 车道必须绑事项：任务卡标题不以已有事项编号开头、或起车道时没有 `oversight_bind` 带 `item`，插件就拒绝；并让 `node scripts/work.mjs` 的"无人经手"与真实绑定一致（现在 `cc-eval-readings`、`ssa`、`tools`、`debug-reds`、`prl-each` 显示无人经手但其实有车道在做）。
③ 派工落账可查：插件按 `item` 记下每条派工的编号；`work.mjs` 对比各事项 `history.md`，把"派工编号没有记进对应 history"的标出来，协调者每轮清零。
④ 插件提醒加一条：`work.mjs` 有"超阶段上限"或"开发中无人经手"的事项，就唤醒协调者；协调者的报点从 `work.mjs` 生成。

现状代码：`internal/tools/camel-oversight/`（`index.js` 的 `route('/oversee/say', 'POST', …)` 在 `:1049`、`items.js`、`rules.js`、`slots.js`、`measure.js`、`client.js`、`cordis.patch.yml`、`README.md`）、`scripts/work.mjs`、协调者的 `pace.sh`。

判据（每条都要读数）：
1. 不带 `item` 的 `/oversee/say` 投递被拒（给出状态码与原文）；`item` 指向不存在的事项也被拒；带合法 `item` 正常入队。
2. 起一条不绑事项的测试车道被拒（给出拒收原文）；绑了合法事项的正常；`work.mjs` 输出里那五件"无人经手"与真实绑定一致。
3. 故意让一条派工不进 `history.md` ⇒ `work.mjs` 标出来；补记后不再标。
4. 造一个"超阶段上限"或"无人经手"的事项 ⇒ 提醒真的发出（贴提醒原文）。
5. 既有自检绿：`internal/tools/camel-oversight` 的自检（若有测试）、`node scripts/work.mjs` 能读、`node scripts/plan-inventory.mjs` rc=0。
6. 不改既有通道行为（`D-…` 回执、`mode: queue|steer`、重复 id 丢弃照旧）。

边界：只动 `internal/tools/camel-oversight/` 与 `scripts/work.mjs`（以及 `pace.sh` 若存在）；不碰 `scripts/merge-batch.mjs`、`test/` 下别人在改的文件；不开新量具、不改测试断言；不推远端。

## task-669 [C] in_progress

- revision: 2
- ownerId: 6c6a265a-7ab7-4b87-81e6-ed36ec3bc25d
- blockedBy: -
- writeScopes: src/stdlib/onnx, test/cases/modules/onnx, test/plans
- branch still present: -
- subject: n4-library-chain：四个库依次串在一张图上（探针优先）

事项 `n4-library-chain`（决策者 `D-1202-041`，负责人点名要做、冻结前完成、优先级紧跟 prl 与 A 组读数）。

目标：同一个训练程序里，一张图依次经过四个库，每一步都接着上一步的输出：
`loss -> opt::cse`（Lang，`opt.cml`）→ `with_grad`（Lang，`vjp.cml`，**不是** C++ 引擎）→ `onnx::model`（原生导出）→ 程序内 `onnx::run`。
四件各自都已在尖上，**没有一条用例把它们串起来过**；风险在衔接处，尤其是梯度图里的算子不一定都能导出。

判据（每条都要读数原文）：
① **头两小时只做探针**：用 MLP 训练程序把四步串一遍，报**卡在哪一步、原文是什么**；导出被拒绝的，**列出缺的算子**。
② 缺的算子在 ONNX 模块的降级表里补，**每个带用例**；**不绕开导出、不改成只导前向**。
③ `onnx::run` 跑出的值与同一函数在 `fvm` 上的值**逐元素比**，float32 相对误差**写实数**；训练若干步后再用导出的前向做一次推理，同样比。
④ 每一步记图的**节点数（前、后）**，meta 里写每一步跑的是**哪个实现（Lang 还是 C++）**。
⑤ 钉成**一条计划用例**防回退。
⑥ 读数页 `internal/reports/cc-n4-library-chain.cn.md`，先交初步版。

边界：不改四个库各自的语义（串起来时缺什么补什么，缺的算子只补降级表条目+用例）；不绕开导出；不推远端；构建与跑测试走 `internal/tools/camel-remote.ps1`；12:10 前不动工作站（11:30–12:30 工作站在测四格与蒙特卡洛）。

## task-670 [C] in_progress

- revision: 2
- ownerId: d161bc59-f353-41de-a201-dbc17a8429c7
- blockedBy: -
- writeScopes: test/tools/run-tests.mjs, internal/tools/camel-run.sh, internal/tools/host-tokens.sh
- branch still present: -
- subject: tools：超时与退出都按进程组收（publish 留下 21 小时孤儿）

事项 `tools`（决策者 `D-1202-044` ②，冻结前做）。

缺陷：`camel-work/publish` 树上 21 小时前的一次跑动留下 4 个孤儿 `camel` 进程（`ppid=1`、`pgid/sid=524815`、含 `loop_forever.cml` 死循环 fixture）——`loop_forever` 本来就是"等超时被杀"的用例，它活了 21 小时，说明**超时只杀了直接子进程、没杀整棵进程树**，或者 **publish 退出时没有收子进程**。

要求：
1 **查清是哪一个**（贴证据）：运行器的超时处理在哪、杀的是谁（`test/tools/run-tests.mjs` 的 kill 路径、`camel-run.sh`、`host-tokens.sh`，以及 `publish` 的退出路径）；给 `文件:行`。
2 **改成超时与退出都按进程组收**：超时用进程组（POSIX 进程组 / Windows Job 对象或 `taskkill /T` 等价），退出时也收干净后代；只改"怎么收"，不改超时阈值、不改判据、不改用例语义。
3 **判据**：跑一次**含超时用例**的计划（冻结前后皆可用的那一条，点名它），跑完检查 `pgid` 里无遗留、`ps` 里无该树的后代进程；贴"跑前 / 跑后"两次进程清单原文；既有超时用例的行为不变（超时仍判红/判 skip 照原样）。
4 若同时发现 publish 退出路径也要改，一并改；两者都改不了就只改一个，另一个开一行 TODO 写清。

边界：只动运行器/启动脚本的**进程收尾**部分；不动 `scripts/merge-batch.mjs`；不推远端；构建机跑。

另附（同轮、只读）：把 `pools-red` 两个进程（`2285636` `camel cal.cml std::prl`、`2181141` `camel -t 8 busy.cml std::prl`）与 `tipcheck-4efe` 的 `3089054`（`camel --help`、18h28m）的**完整命令行、父进程身份（pd/命令行/是谁的会话）**给出来；若 `--help` 是 camel 自身挂住，单独立一条 CLI 缺陷报协调者转决策者，不是这条活的一部分。

## task-671 [B] in_progress

- revision: 2
- ownerId: d161bc59-f353-41de-a201-dbc17a8429c7
- blockedBy: -
- writeScopes: -
- branch still present: -
- subject: vmap-branch-support：分支的值能被同一函数体的节点读（冻结前第一优先）

目标（决策者 `D-1202-375` ③，冻结前第一优先）：让 `let y = if a then x * 2.0 else x * 3.0; return y * 2.0` 这类"分支值再被算子读"的形状在 vmap 上通过，而不是在 `:op/mul_d` 上被拒。

枝：`lane/vmap-branch-support-walk`（现 `07e2ab5982`，基 `origin/dm/core-transforms@1c5e5e74e8`），在它上面追加提交，不新开枝。

四步改法（改 `ReinterpWalk::run()` 的节点循环，不动 `dependencyOrderOf` 的排法）：
1. 按现成依赖序走，但输入未 lift 的节点先挂起（用现成 `hasLift` 查 `normInputs`/`withInputs`，不猜原因）；
2. 一条支的臂全部就绪时在循环内立刻关它，关支从"循环后一遍"移进循环，`takenBranches` 退役；
3. 把 `stop` 的"操作数未 lift"标成可重试，与真拒绝区分开（否则挂起会吞掉真拒绝、把首个拒绝的位置挪错）；
4. 读数梳理：`feat/compile/transforms` + `rulesets` 的红绿名逐名比。

判据（每条原文）：
- 新用例（同目录既有命名风格）+ plan 条目，`verify_stdout_exact` 钉值，形状必须是"取回分支值再运算"，如 `[2.0, 4.0, 6.0]` 类的确定值；
- 五条既有探针（`unbatched_condition`/`two_default`/`mixed_take_and_default`/`nested`/`batched_condition`）仍全绿；
- `-Plan feat/compile/transforms,rulesets -Tier fast` 的 `[SUMMARY]` 与红名集合对基 `337/249/0/88` 逐名相同或差额逐名解释；
- `ast hashes: N checked, 0 stale`、`[TREE] clean`。

边界：`internal/work/` 不碰；枝上不放读数页；不 push；`-AsMerge` 仍按栈车规矩（transforms 线落地后由合并位在合并树上读）。

交回：枝名+sha、`diff --stat`、四条判据原文、新用例名与它钉的值、以及"节点被写次数/one-writing 约束有没有被打破"的一句结论。

## task-672 [C] in_progress

- revision: 3
- ownerId: fbbd5ca3-067e-414c-96c5-d5283f870f88
- blockedBy: -
- writeScopes: -
- branch still present: -
- subject: tools：落 alert-scope（批准号只认真需批准的运行；删 daily-all-due）并实跑两种验证

决策者派工 `D-1202-377`：落 `dm/core-oversight-alert-scope@7d87f49513`（一笔、基 `62ac218f64`、5 文件 +18/−24：`rules.js` 删 daily-all-due、`run-tests.mjs` 只在真需批准的运行上承认/宣布批准号、`camel-remote.ps1` 登记行改从 `[APPROVED]` 行取号、两个测试）。

**先实跑两种，再落：**
1. **带 `-ApprovedBy` 的普通小计划**（例如 `test/plans/smoke/core.plan.toml -Tier fast -Jobs 2 -ApprovedBy D-1202-377-check`）：期望运行器打一行 `approval id … not used`、登记表该行 `approvedBy` 为空、插件 `run-flagged` **不报**。贴运行器原文那行 + 登记行原文（`D:\Temp\camel-gate-state\run-registry.jsonl` 里该 runId 的 `approvedBy`）。
2. **一个用自检口缩短截断的压力计划**：期望登记行 `approvedBy` 有号、`run-flagged` 报**一次**（`/oversee/state` 的 `alerts` 有 `run-flagged`、`/oversee/acks` 的 `tells` 对应一条 `urgent=true`）。贴 `[APPROVED]` 行、`[CAP]` 行、登记行、alert 原文。

**落的路径**：`git fetch origin`；把 `origin/dm/core-oversight-alert-scope` 合到 `origin/integration` 尖端（尖前进就按新尖重来；这是决策者的 `dm/` 枝，**只合并不改写**）；跑该枝自带的四组测试（`run-tests-gate`、`oversight-test-time`、binding、items）；推 integration（**推的形状是合并**）；推成功后把插件 live 目录同步到新落地 sha（`node internal/tools/sync-oversight-live.mjs --repo D:\Projects\Camel --json`），`POST http://127.0.0.1:3080/oversee/reload`，报 `plugin.loaded` 与 `plugin.synced`。

**注意**：`camel-remote.ps1` 改过 `[APPROVED]` 解析与登记行初值 ⇒ 第 1 种若登记行仍有号，说明解析没接上，**停下报原文**，别自己改。

交回：两种实跑原文（运行器行/登记行/alert）、四组测试计数、落地 sha 与推的形状、插件 `loaded/synced`。

## task-673 [B] in_progress

- revision: 2
- ownerId: b4df4317-4473-4ec6-abd6-ee3712382e1c
- blockedBy: -
- writeScopes: src/stdlib/transforms, src/compile/src/gir, src/compile/include/camel/compile/gir, test/plans/feat/compile, test/cases/compile/transforms
- branch still present: -
- subject: vmap-branch-support：走查器加"按实体调库函数"的口（A），带批条件 float/int 各一条钉值

决策者 `D-1202-382` 定：`select` 通路走 **A**——给走查器加"变换能调库函数"的通用口，vmap 第一个用户。**加急，一格车道，不并别的活。**

**形状（按此做，免得以后返工）**
1. `WalkHost` 加一个口：按**实体**（模块 + 限定名，例如 prelude 的 `select`）解析库函数，**不是**按裸名字在调用处查。
2. 类型参数实例化走**前端泛型实例化那一条路**，与 `genericCandidateBinds`（声明 `builder.h:4181`、定义 `builder_generics.cpp:1243`）同一个绑定，**不另写绑定器**；实例化用同族既有路径 `Builder::instantiateForCallBinding`（`builder.h:1880`）／`instantiateGenericAs`（`builder.h:1910`）。
3. 造出来的是**普通调用节点**，照常过"一种写法"（`requireOneWriting`）与区域规则。
4. 宿主不支持该口时**具名拒绝**；`jvp` 不走这个口，不许因加口改变它的行为。

**验收（都在）**
- vmap 带批条件选两个数组：**float 与 int 各一条**，都钉成值（`expect_stdout_exact`），**不写成拒绝**。
- 效应拒绝仍绿（`vmap_branch_with_an_effectful_arm_is_refused`），纯臂反例仍绿。
- 两条钉值用例（`value_read_by_an_operator` / `second_branch_reads_the_first`）仍绿。
- 干净枝读数：`feat/compile/transforms` + `feat/compile/rulesets`，`[TREE] clean`，0 红。
- 负例：类型参数与参数类型不符（如 `select::<float>` 给 `int[]`）必须**具名拒绝**，不许造出错节点。

**提交形状**：`vmap.cpp` + 新口一笔；用例 + AST + plan 条目一笔；`prelude` 的 `select` 单列一笔。

**边界**：不动 `dm/core-transforms` 线以外的东西；只加口与其实现、不改 builder 既有语义；`internal/` 不动；枝 `lane/core-transforms-vmap-batch`（栈在 `5520db7f0c` 之上）。

## task-674 [B] in_progress

- revision: 2
- ownerId: d161bc59-f353-41de-a201-dbc17a8429c7
- blockedBy: -
- writeScopes: src/stdlib/onnx, test/plans/feat/modules, test/cases/modules/onnx
- branch still present: -
- subject: autodiff：ONNX 导出把转置后广播的归约/收集降成 EACH/LOOP（按 B3 后形状）

决策者 `D-1202-384` ①：ONNX 导出必须能把**转置后广播产生的归约/收集**降成 ONNX 循环（已知形状下展开），**按 B3 之后的形状做**——B3 会删掉 `:mark/*_arr`、改成 `each`/`loop`，所以导出降 **EACH/LOOP**，**不要**为 `:mark/reduce_arr` 补单条特例。

**现状（五行）**：`export_grad_mean`、`export_train_step_adam`、`export_train_step_conv`、`export_train_step_frozen`、`export_train_step` —— 已过转置，停在 `impure operator :mark/reduce_arr cannot be exported`。

**做什么**
1. 复现：五行各跑一次，取 `onnx::export_model` 原文诊断 + 当前树 sha（流水线先按现状跑，别改计划）。
2. 找到导出器里"遇 `:mark/reduce_arr`（或 B3 后的 `each`/`loop`）就拒"的那一处，读清它为什么判 impure。
3. 在**导出器**里把"转置后广播的归约/收集"降成 ONNX 循环：已知形状优先展开成静态 ONNX 子图；形状不定降成 ONNX `Loop`。**不碰 B3 语义**、不加 `:mark/reduce_arr` 特例。
4. 与 B3 作者对齐"B3 之后长什么样"；交回里写明"B3 未落时这五行处于什么状态"。

**判据（交回四样）**
- 五行**逐个**：导出成功（写出 `.onnx`）或被**具名**拒绝（说明哪条规则、为什么），不许"崩了/没输出"。
- 导出成功的模型跑一遍 `onnx::run`（或既有 onnx 校验路径），**值与前向一致**（给比对方式与结果）。
- `feat/modules/onnx` + `feat/compile/transforms` 快层：逐名比基线**新增红 0**。
- `git diff --stat` 只该有导出器与必要用例/计划；**不提交只改生成物的提交**。

**边界**：只动 ONNX 导出侧（`src/stdlib/onnx/**`）与必要用例；不动 `:mark/*_arr` 的语义决策；不为绿改期望；交回前在固定起枝点 rebase。

**另**：决策者 `D-1202-384` ② 不属本卡（那 8 条是流水线问题，归宏展开枝的作者）。

## task-678 [B] in_progress

- revision: 2
- ownerId: 3926ebe5-27c0-43df-9470-8154ae37e9b0
- blockedBy: -
- writeScopes: benchmarks/cc, benchmarks/rq3, internal/reports/cc-prelim
- branch still present: -
- subject: cc-eval-readings：libraries.csv 两行重数 + 探针数与 parity 新数 + check.py 三方对照 5 例 + v1_version_live 改 from vjp

决策者 `D-1202-404`（事项 `cc-eval-readings`，论文侧三件 + 一个 import 修正）。**基一律当尖**（`9e15d50197` 或更新；动手时 `git rev-parse origin/integration` 读实际基并写进交回）。**按初步读数随时量**：一件量完交一件，不必等三件齐。

**① `libraries.csv` 在尖上重数两行**：求导行算子列写 **`reinterp, split, transpose`**；批处理行算子列写 **`reinterp`**；其余各列**用同一脚本重数**（不照抄旧值），脚本路径与命令进交回，`from` 里写的注册表/目录与读数一致。

**② 库对引擎的探针数 + parity 新数**：旧数 `ea778b18ec` 上是 **20 中 9**；在尖上重读，给"20 例逐例归属表"（哪 9 例、什么类别）与总数；`parity` 360 例 → **same 214、different 3、库拒 64**，连同原文行与 `different` 三例逐名。两者一起交，写清命令。

**③ `benchmarks/rq3/autodiff/check.py` 三方对照加 5 例**：`nested_if_recursion`、两层嵌套分支、三层嵌套分支、一个非尾递归、`local_tensor_literal_argument`；每例给**三方数值（库、中心差分、JAX）与容差**写进表；**库拒或 JAX 写不出的照实标**（写原因，不填 0、不填估计）。

**④ `benchmarks/cc/probes/v1_version_live.cml`**：现在 `import { with_grad } from autodiff`（引擎）；论文若引它作**库的链**，改成 **`from vjp`** 后重读，与 `train-timed.cml` 一致；给改前/改后数值对照。

**交回**：三件读数各一小节（命令、原文、数值表）+ ④ 改前改后对照；读数页按 `internal/reports/cc-prelim/<名>.csv` + `.meta.json` 形状（meta 写树 sha、机器、窗口、是否绑核/线程数）；交归档后报路径。不新造断言、不改语义。

## task-679 [B] in_progress

- revision: 2
- ownerId: 9a270fbb-cd10-42c7-8ea3-b5428fb8cf59
- blockedBy: -
- writeScopes: src/kernel, src/stdlib, test/cases/modules
- branch still present: -
- subject: module-cache：按 handoff §6 第 1 步（单位边界与可重定位编号）起手，冻结前能做多少做多少

**决策者拍板（`D-1202-407`）**：pace 报本事项"开发中却无人经手"，负责人要**冻结前开做、能做完尽量做完**；格式重构三件只剩边那条（中午前），**不再挡它**。现在就配一格，按 **`internal/plans/2026-12-03-graph-cache-handoff.cn.md` §6 第 1 步（单位边界与可重定位编号）** 起手；**不必等 `ref-giveback` 排完**。

**做什么**：先把该页 §6 第 1 步原文读完再动手（"单位边界"=缓存单元以什么为界，`file:line` 落到代码；"可重定位编号"=编号在模块重定位后仍稳定的表示与生成点）。

**判据**
- 开工前报 `git status --porcelain -uall` 与 `git log -1` 原文；从当尖（`9e15d50197` 或更新，`git rev-parse origin/integration` 读实际）起枝 `lane/module-cache-<描述>`（事项编号起头）。
- §6 第 1 步要有**可检查的读数**：单元边界定义落到 `file:line`；可重定位编号的表示与生成点；一条用例或断言证明"重定位后编号不变"（改前不成立、改后成立，贴改前改后的原文）。
- 逐名比 `feat/modules`（含 `module_cache_ownership` 相关计划）对**当尖同命令同层**跑出的 known 名单：新增红 0；贴 `[SUMMARY]` 与 `[TREE] clean`。
- 不改语义、不为绿改断言；给 `git diff --numstat` 与 `code-size` 净变化。

**边界**：格式重构三件不挡这条，但**不许顺手改格式重构的文件**；`ref-giveback` 还在合并队列里，动它碰过的文件前先 `git diff --name-only` 比一下，撞了就停下报协调者。读数在干净树上取（`[provenance]` 无 `(dirty: N)`）。

## task-681 [B] in_progress

- revision: 2
- ownerId: 29e53810-f308-47a8-9ac4-6fcec2f4fba9
- blockedBy: -
- writeScopes: src/kernel/runtime, src/kernel/include
- branch still present: -
- subject: prl-each B7①：Ref 归还按边定（打包值的归还在每个读者处到期），dm/core-ref-giveback，冻结前完成

**决策者 `D-1202-411`（事项 `prl-each`，B7①）**：判据里"Ref 归还按边定（决策者子代理在做）"这条改由我们这边做完，**冻结前完成**；枝 `dm/core-ref-giveback`。WIP 那笔的说明就是规格：**打包值的归还在打包的每个读者处到期**。

**已核的包含关系**：远端 `c81098871b` 与本机 `95616ed8e7` **互不包含**（`merge-base e36e0bc57d`；远端独有 WIP + 一个 integration-mirror 合并，本地独有一个 integration 合并；两笔实活 `de04`/`77c5` 两边都有）⇒ 以本地为基把 WIP 的改动 cherry-pick 上来，不在大枝上 rebase 远端。

**第一步（先交设计，决策者当轮批）**：3–5 行写清 ① 归还点怎么定（`refActionsAt(position)` 与"最后一次使用"的关系）；② 与已落的 `dm/core-ref-fields` 访问模式怎么接（`p.0` 算不算读者、读两次是否两次归还）；③ nvm 与 prl 两张豁免表怎么收成 `exec_plan` 里一处定义；④ 每处 `file:line` 先核，核不到写"待核"。

**第二步（批了再写代码）**：按批下来的形状落地；判据：碰 Ref 的计划（`feat/para`、`feat/loops`、ref 相关的 `feat/linear` 与 `feat/modules`）`fast`+`slow` 双层对"当尖同命令同层" known 名单新增红 0；`refleak` 探针计数不变；`box_of_a_round` 若红要写清仍是另一个根。

**第三步**：换底当尖、`-AsMerge` 读、交回排车。

**边界**：不为绿改断言；不把两张豁免表统一成第三张；`dm/core-ref-fields` 的形状只接不改。`tensor-blas` 停在干净点、报一行状态。

## task-682 [B] in_progress

- revision: 2
- ownerId: 65fffd01-67f0-4ffd-ba10-5f3e7d13b0a8
- blockedBy: -
- writeScopes: src/stdlib/std/cxx/opt/jit, src/kernel
- branch still present: -
- subject: core-jit-classb：换底当尖、逐笔判去留、解冲突、按 jit 路径表读快层+慢层、排车

**决策者 `D-1202-412`（事项 `core-jit-classb`）**：`dm/core-jit-classb`（7 笔 jit 改进：无机器码时 `jit:exec` 调原图、带帧代码就地调无帧被调者、整转浮与开方成机器指令）交我们这边**换底当尖、解冲突、按 jit 后端路径表读快层+慢层、排车**。作者已不在：**冲突按当尖语义解；哪笔已被尖上改动取代就丢掉并写明**。

**现状**：只在远端 `origin/dm/core-jit-classb`（7 笔、tip 12-02 13:34 UTC 停约 8 小时、对尖 491 落后 / 7 领先）。

**做什么**
1. 先 `git fetch`，读数写实际尖（现 `0f107e8fa3` 或更新）；为该枝建树（`new-worktree.ps1`），**分支从远端尖起** `lane/core-jit-classb-rebase` 或就地 rebase 到当尖（只接 integration 上来，不把 integration 合进枝）。
2. **逐笔判**"当尖是否已取代它"（`git cherry`/`--cherry-pick` + 逐笔看 diff 与当尖同处代码）：被取代的丢掉并在交回写明"第 N 笔 `sha` 因当尖已有 X 而丢"；冲突按当尖语义解，**不硬保旧写法**。
3. 读数：按 **jit 后端路径表**（`{backends}` 里 jit 覆盖的计划）跑**快层 + 慢层**，基线用"当尖同命令同层"跑出的 known 名单，**新增红 0**；若 7 笔里有性能声明，**不在构建机量**（铁律 22），只报功能与输出一致。
4. 交回：新枝 sha（或替换后的枝名）、7 笔的逐笔去留表（保留/丢弃+理由）、`-AsMerge` 读数头 `merge of <sha> onto <尖>`、`[SUMMARY]`、`check-process-traces`。

**边界**：不改 `dm/` 原枝（在本地副本上做，交回写明"远端 `dm/core-jit-classb` 未被改动"）；不动别人的 `jit` 车道文件（先 `git diff --name-only` 与当尖的 jit 路径比）。

## task-683 [B] in_progress

- revision: 2
- ownerId: 3926ebe5-27c0-43df-9470-8154ae37e9b0
- blockedBy: -
- writeScopes: benchmarks/cc/probes
- branch still present: -
- subject: v1 vjp 超线性的归因读数：三档 rounds 的 [camel] spaces 计数（versions_max/programs_max/collections/sweep_ms）

**决策者 `D-1202-415`（事项 `cc-eval-readings`）**：`v1_version_live.cml` 改 `from vjp` 后**超线性**（rounds 100/1000/3000 → 0 s / 3 s / 68 s；10^4 >6.5 min 未完；engine 全 <1 s；两臂数值逐位相同）。**开格子但先归因、不先修**。

**做什么（只读计数，不改程序）**
1. 用**探针自己的命令**（该探针页/计划里写的原命令，形如 `--gc graph_mb=1 … opt::cse std::profile gc_stats=1 std::fvm`）在**当尖**（`0f107e8fa3` 或更新）上跑 **vjp 版**三档 `rounds=100/1000/3000`。
2. 每档交 **`[camel] spaces:` 整行**，并摘出四个字段：`graph_versions_max` / `graph_versions_final`、`graph_programs_max`、`graph_collections`、`graph_sweep_ms`。三档并列成表。
3. 判读（只判"计数涨不涨"）：若 `versions_max` 或 `programs_max` **随轮数线性涨** ⇒ 每轮建的图没被回收、每次提交重编整个可达闭包 ⇒ 平方，与"内核修复（提交时引用表按存活节点重推、无人引用的静态槽释放）"对上；**若计数不涨**，再查 `split` 的被调表是否按名线性查找（程序变换侧已让改按图编号）。两种情形都照实写，不预设结论。
4. 若某档在本机跑不完（10^4 已知跑不完），**只跑三档 100/1000/3000**，不跑 10^4。

**交回**：三档 `[camel] spaces:` 原文 + 四字段表 + 判读一段（涨/不涨、可能的根因指向）+ 命令原文与树 sha；**不改探针、不改 rounds、不改引擎与库**。读数干净树。

## task-684 [C] in_progress

- revision: 2
- ownerId: f0a1ecde-d416-4b89-a7fe-ea6dbb579619
- blockedBy: -
- writeScopes: test/plan-selection.json, test/plans/feat/tools
- branch still present: -
- subject: tools：plan-selection 加 test/selection/ 规则 + selfchecks 补一例（改选择记录必须选出非空集）

**决策者 `D-1202-421`（事项 `tools`）批了：**`test/plan-selection.json` 加一条规则 `paths: ["test/selection/"]` → `plans: ["feat/tools/selfchecks.plan.toml", "smoke"]`。

**为什么**：`moved-entries` 小车（`lane/misc-moved-entries-gap @ e17a89ba81`，只改 `test/selection/moved-entries.json`）合并时被 `--changed` 拒读——`no rule in test/plan-selection.json matches … so the selection is empty; an empty selection must not become a plan expansion`（rc=2）。这条规则补的是自指缺口：`scripts/selection-cases.mjs` 读的就是这份记录。

**做什么**
1. `test/plan-selection.json` 的文件规则段加这条，位置紧邻 `test/cases/`、`test/tools/` 那几条之后；`comment` 照该文件写法说明理由（"改选择记录的车道必须被某个计划读到，否则 `--changed` 选出空集、工具拒读"）；`plans` 用 `["feat/tools/selfchecks.plan.toml", "smoke"]`。
2. `selfchecks` 计划补一例：**改 `test/selection/` 下的文件 ⇒ `--changed` 选出非空集**（照该计划已有的选择类用例写法；判据=选择结果含 `feat/tools/selfchecks.plan.toml` 与 `smoke`，用既有工具输出断言，不新写工具）。
3. 自证：在只改 `test/selection/moved-entries.json` 的树上跑 `node scripts/test.js --changed`（`CAMEL_TEST_BASE` 指当尖），**不再 rc=2、选出非空**；改前（那条 `[ERROR] --changed: no rule …`）与改后两段原文都贴。
4. 回归：`feat/tools/selfchecks.plan.toml` `[SUMMARY]` 0 红；`feat/tools` 整层 0 红；`check-process-traces`。

**边界**：只动 `test/plan-selection.json` 与 `selfchecks` 计划（+ 它读的用例）；不改别的规则、不改 `--changed` 的实现（元层归决策者）；不动 `test/selection/*` 的内容（那是 `moved-entries` 车的活）。交回给 sha，我据此让合并位重排 `moved-entries`。

## task-685 [B] in_progress

- revision: 2
- ownerId: b4df4317-4473-4ec6-abd6-ee3712382e1c
- blockedBy: -
- writeScopes: src/stdlib/rulesets, test/cases/transforms
- branch still present: -
- subject: vmap-batch：从当尖起新枝只搬"批处理循环规则 B"（含 JAX 对照），逐笔判去留，旧枝随后删

**决策者 `D-1202-423`（事项 `vmap-branch-support`）：`lane/core-transforms-vmap-batch` 不存档删**——它带着"**批处理循环规则 B**"（负责人 12-02 批的，**JAX 对照是重点**）。照 `branch-arms` 的 (b) 办法接它：从当尖起新枝、**只搬当尖没有的那块**（批处理循环的 vmap 规则与用例）、逐笔判去留、旧枝随后删。

**现状**：`lane/core-transforms-vmap-batch`（`D:\Temp\vmaps`）相对当尖 **+63 / −105**、无绑定、无归属。先例：`lane/vmap-branch-support-branch-arms @ aaafeef9c6`（56 笔里 52 个文件当尖已逐字节相同，只搬当尖没有的那块）。

**做什么**
1. `git fetch`，读数写实际尖（现 `02f82e81c3` 或更新）；**不要 `rebase` 那 63 笔**（会一路撞"当尖已有"）。
2. 先交对照表：从 `merge-base <枝> <尖>` 起算，枝改的文件里**多少在当尖上逐字节相同（已吸收）**、多少不同；点出"批处理循环规则 B"的规则文件与用例名（逐条）。
3. 从当尖起新枝 **`lane/core-transforms-vmap-batch-loop-rules`**，只搬当尖没有的那块（`git cherry-pick -n` 或按 hunk 搬），**逐笔判去留**并写"第 N 笔 `sha` 因当尖已有 X 而丢"。
4. `ast_hashes`：只对本枝改/新增的 `.cml` 重录，贴 `check-ast-hashes --base <尖>` rc 0 与"改了几个 `.cml`／每行 file 都在清单里"自证。
5. 读数：`feat/compile/transforms` + `feat/compile/rulesets`（+ vmap 相关计划）`[SUMMARY]`、`git cherry <尖> <新枝>` 自证、`-AsMerge` 读数头、`[TREE] clean`。
6. **JAX 对照**：批处理循环那块若有 JAX 对照用例，必须在新枝上跑通并贴数值（这是负责人批这条的理由）；跑不了照实写为什么。

**边界**：不带读数页与记录页（铁律 31）；`vmap.cml` 比较规则那几笔归 `lane-stdlib-reds` 手上那车，**先要它的 sha 再定要不要并**；不动 `reinterp_walk.cpp` 的冻结区（等 `branch-arms` 落尖）；旧枝等新枝落尖后由协调者下令存档删。

## task-686 [C] in_progress

- revision: 4
- ownerId: fdb3d860-bcd9-49ba-ab57-fc793cf66f92
- blockedBy: -
- writeScopes: internal/tools, scripts, test/plans/feat/tools
- branch still present: -
- subject: tools：并发闸按负载限（负载 ≥32 排队、池收到 12）+ 三处止血（phase=capped、merge-batch -ExcludeKind、promote 超时/慢层）

**`D-1202-430`（合并了 `D-1202-425` 的 ① 与工具线三件）：宿主限流落进代码，不靠车道自觉；三处工具止血一并做。**

**甲·负载闸（唯一一处）**：`internal/tools/host-tokens.sh:143` 的 `POOL_SIZE="${CAMEL_TOKENS:-24}"` 是唯一的闸（`camel-remote.ps1:4155` 与 `:4437` 只是把这个数传下去）。现状证据：`D-1128-215` 已记"24 令牌、按设计负载不该过 32"却实测 load 52。
- `take` 取第一个令牌前读 `/proc/loadavg` 的 **1 分钟值**，**≥ 32 不放行、走现有排队路径等**（不改队列语义）；`< 32` 放行。
- `POOL_SIZE` 收到 **12**（24 令牌 → load 52，约 2.2 核/令牌，32/2.2≈14，取 12 留构建宽度）；**环境变量只许压低**：`POOL_SIZE=min(${CAMEL_TOKENS:-12}, 12)`。
- 单测：**"负载超限 ⇒ 排队，且不占工作树锁"**；`camel-remote-args`/`gate-layers`/`run-registry` 三组全绿。
- 读数（**07:15 后同窗口取**）：改前/改后 `upl`、同时运行数、一条"排队发生"原文（判词行自己定，写进代码注释）、连续 10 分钟负载峰值。

**乙·`[CAP]` 截断给自己的 phase**：现在出口 3 的跑在登记表里是 `phase=fail`，面板当失败跑 ⇒ 改 `phase=capped`（面板不计失败），别动出口码与 `[CAP]` 文案。

**丙·`scripts/merge-batch.mjs` 整树 `-Tier fast,slow` 读路径补 `-ExcludeKind perf,stress`**，与其它读法一致。

**丁·`selfchecks.promote` 超时 300→420 s 先批作止血**；**并把这一例挪到慢层**（5 分钟一例不该在快层；若已在慢层就只抬限值），并在**测试时长预警记录**里记一笔。

**边界**：元层活、决策者已批；只动上述几处；**代码改完先交，宿主上的一切读数等 07:15 后**（06:45 起不得起新运行、07:00–07:15 只给计时那路）；不推远端；新枝 `lane/tools-host-load-cap` 从当尖起，三处止血可与它同枝但**各自一笔**。

## task-687 [B] in_progress

- revision: 2
- ownerId: 3926ebe5-27c0-43df-9470-8154ae37e9b0
- blockedBy: -
- writeScopes: scripts, internal/tools, benchmarks
- branch still present: -
- subject: cc-eval：计数器（profile 构建 + 唯一 CAMEL_PROFILE 开关 + Release 无开销）+ committed 一行 + 双构建读数

**`D-1202-430`：论文"匹配/改写"两列要的计数器——派（不写 absent），排在 07:15 计时窗口之后、受负载上限约束，冻结前做完。**
```
【口径**：计数器**只在 profile 构建里存在**，唯一开关是 `CAMEL_PROFILE`（不新造第二套开关）；**Release 读数必须证明"无开销"**（同一程序 Release/Profile 两种构建的 `declared`/`run` 列相同、只有 Profile 多出 `committed` 列）。
【现状**：WIP 在 `lane/tools-pass-counts @ def1a7fe12`（未进尖），差 ① `committed` 那一行；② profile 与 Release 双构建各一次读数（约 1 小时连续编译）。
【做什么**：查同题旧枝（`lane/tools-pass-counts`、`lane/tools-pass-counts-def1`）能复用就换底复用、只搬当尖没有的那块；从当尖起新枝 **`lane/cc-eval-counts-committed`**；补 `committed` 行（在既有计数脚本上补，不新写工具；口径=提交时真正落地的 pass 调用）；两种构建各跑一次，读数头写构建 sha、`build-info.json` fingerprint、机器、负载。
【交回**：`git diff --stat <尖>..HEAD`（只该有计数器那几处）、两组计数表原文（Release 与 Profile 并列）、`committed` 与 `declared`/`run` 的关系一句话、`check-process-traces`、**"Release 无开销"的对照读数**。
【窗口**：**07:15 之后**才起连续编译；06:45–07:15 不得起新运行。**两车各补一次 `-AsMerge`**（`cc-eval-readings-matching-throughput @ f02df9c3d764`、`cli-pass-defaults @ fcf411478a0e`）**排在计数器之前**（它们小、且是论文读数）。

## task-688 [C] in_progress

- revision: 2
- ownerId: f0a1ecde-d416-4b89-a7fe-ea6dbb579619
- blockedBy: -
- writeScopes: test/plans/feat/benchmarks, benchmarks
- branch still present: -
- subject: tools：benchmarks 冒烟计划收到 2 分钟以内（逐条耗时 + 缩输入或挪 slow 层）

**`D-1202-433`：`test/plans/feat/benchmarks/smoke.plan.toml` 23 条跑 17 分钟（过载下，静机也要数分钟）不配叫冒烟。新判据：冒烟层**整份 ≤ 2 分钟**（静机、`-Jobs` 默认）。**
```
【归属**：决策者点名"交 tools 车道一笔小改"（元层里"测试计划内容"的活，他批了）。**06:45–07:15 禁跑窗口之后做**。
【做法**：
 1. 取这份计划**逐条耗时**：`-Tier fast` 跑一次（静机；静不下来就在读数头写当时的 1 分钟负载与并发数），列出 23 条的逐条秒数。
 2. **单条超过 10 秒的**，二选一：① 输入尺寸再缩（判据只留"能编、能跑、出数"，不要性能意义）；② 挪进 **slow 层**（按 `test/tools/plan-kinds.mjs` 与 run-tests 的 tier 规则，别自创字段）。
 3. 改后**再跑一次**同一命令，给"改前逐条 / 改后逐条"两列 + 整份 wall；**整份 ≤ 2 分钟**才算达。
【交回**：① 改前 23 条逐条秒数 + 整份 wall；② 改后逐条秒数 + 整份 wall + `[SUMMARY]`；③ `git diff --stat`（只该有 plan 与必要的输入尺寸）；④ 每条改动一句"为什么缩/为什么挪 slow"；⑤ `check-process-traces --range <尖>..HEAD`、`[TREE] clean`。
【边界**：**不改判据语义**（`verify_*` 阈值不动，只动输入规模与层级）；**不动 `benchmarks/cc/`**（论文读数脚本，选择面已确认只有 1 份计划）；不新增计划文件（除非某条只能单独进 slow，先在交回说明）。新枝 **`lane/bench-smoke-two-min`**。

## task-689 [C] in_progress

- revision: 2
- ownerId: f0a1ecde-d416-4b89-a7fe-ea6dbb579619
- blockedBy: -
- writeScopes: internal/reports, scripts/lib/known-reds.mjs, test/selection
- branch still present: -
- subject: tools：把干净尖 2f7d339c23 的 fast,slow 29 红登记成合并工具的同层基线

**`D-1202-436`：把"干净当尖 `2f7d339c23` 的 fast,slow 29 红逐名清单"登记成**合并工具的同层基线**，取代"03:24 整树 fast+slow 基线"那项需求；工具判新红对 fast,slow 读数用它，下一次晋级的表自动接替。**
```
【为什么要做**：不登记的话每车都要像批 B 那样人工同层否证一遍，合并位的时间全耗在这上面（决策者原话）。
【材料（现成）**：合并位在干净尖 `2f7d339c23` 上跑了同一 `-Tier fast,slow`、76 目标（73 份在尖上存在），留了 `-FetchFile summary.json -FromThisRun` 的产物；`[SUMMARY] total 10521 / pass 7248 / fail 29 / skip 3235`，29 条红逐名在 `internal/work/core-editblocks/history.md` 的 06:25 条里（也可从 summary.json 重算）。
【工具怎么读基线（先读再动手）**：`scripts/merge-batch.mjs:1109 newestRedTable()`（快层基线 = `internal/reports/*-promotion-<n>-reds.tsv`，需旁边有 record 且 record 写明它推的 develop sha）；慢层基线 = `scripts/lib/known-reds.mjs:63 slowRedTable()`（取 `internal/reports/*-daily-all-<sha>-reds.tsv`，需旁边 `*-daily-all-<sha>.record.json` 且 `comparison.comparable === true`）；两张表的写法在 `scripts/red-table-context.mjs`（`writeRedTable(file, provenance, rows)` / `readRedTable`）。
【要做**：
 1. 判定"这份 76 目标的 fast,slow 读数"应以**哪种形状**登记（新加一张 `*-daily-all-<sha>-reds.tsv` + record？还是加一类新表并在 `slowRedTable`/`newestRedTable` 里认它？）。**哪种都不许伪造语义**：表头/provenance 必须写清"73 份 `--changed` 选出的目标、fast+slow、尖 `2f7d339c23`，不是整树"。
 2. 用 `writeRedTable` 生成表（不要手写 tsv），record 的 `comparison.comparable` 与 provenance 照实。
 3. **自证**：拿一次真实读数（可用批 B 那 76 目标、或四车并批之后的同范围读数）看它把 29 条判成 known、`new` 只剩真正新增的；把读数头（**它会列出读了哪几张表**）与新旧 `[SUMMARY]` 两行原文贴回。
 4. 若判"必须改工具行为才能认这张表"（`newestRedTable`/`slowRedTable` 的选择逻辑），**停下**、把"要改哪一行、为什么"写成一段给协调者——**工具设计归决策者**，你不改判据逻辑。
【边界**：只动 `internal/reports/` 下的表与 record、以及（若决策者批）一行选表逻辑；不改闸门判据、不动测试计划、不碰 `benchmarks/`。新枝 `lane/baseline-fastslow`（`misc` 事项）。
【交回**：新表路径 + provenance 原文 + record 片段 + 自证读数两行 + `git diff --stat` + `[TREE] clean`。

## task-691 [B] in_progress

- revision: 4
- ownerId: a96769e6-25a8-4c8a-92b1-6056b742fc3f
- blockedBy: -
- writeScopes: test, internal/reports, src/stdlib, src/compile, src/runtime
- branch still present: -
- subject: core-ssa：尖上 SSA 留下的慢层红清零（期望/残差/未查三组）

**`D-1202-446`：尖上 SSA 留下的慢层红，冻结前清零（事项 `core-ssa`，决策者的 SSA 子代理已交接、不再开发）。三块分包：甲/乙/丙归本卡（`lane-ssa-residue`），JIT 的 `var_param_jit` 归 `lane-parked-rebase`，打印器归 `lane-witness`。**

**判据：这批红在尖上 `-Tier fast,slow` 读数里全部消失；任何"改期望"的都要写清"期望错在哪"，不许为变绿改语义。**

## 甲 · 期望钉着已删的算子（按 SSA 设计改期望，属正当更新）
`cell` 为 0、`:var/*` 已无产出者 ⇒ 这些期望钉的是已删的算子：
1. `declared_resources`：`resources.plan.toml:258-263` 删 `:var/new`、`:var/get`、`:var/take`、`:op/assn_owned` 四行。
2. `registry.purity_declared`：`stdlib_registry.plan.toml:55`、`:61` 同删。
3. `order_graph.before_after`：`var_reference.plan.toml:1160` 改成断言"`modify` → 读该值的调用"的先后。
4. `an_escaping_var_keeps_its_cell`：`var_reference.plan.toml:3260-3276` 翻成断言"**没有 cell**"并改名；`internal/reports` 那份 tsv 同步。
每条提交说明里写"算子已删、按设计"。

## 乙 · 先对照程序真实 `std::jgir` 再定（期望错 / 真缺陷）
5. `order_direct_user.graph`（缺 `before→modify` 的边）、6. `order_edges_regions.gir`（`BRCH` 上期望一条序边、得 0）：**若期望的边是 cell 时代的产物就改期望；若是分支携带构建缺了真序边，是缺陷、修代码**。
7. `new_values.sort_rebinding.graph`（`in-place 4`、`copied 5`）：查 `v = v->sort` 对 `var` 形参是否**真多了拷贝**——是拷贝回归就修代码、不改期望。
**做法**：先用 `camel <case> std::jgir` / `std::argir` 打真实图（贴原文关键片段），逐条给"期望错在哪"或"缺哪条边/哪次拷贝由哪个函数产生"。**不许两种都猜**——每条给出结论与证据行。

## 丙 · 未查的三条 + 一条疑负载
8. `agree_with_fvm`、`every_expect_program_links_no_runtime`、`var_pipelines`：先读 `test/results/log/*/fail/` 里这三条的全文，再定"改期望 / 修代码 / 另有根因"。
9. `registry.docs_complete`：疑负载余量红，**静机复跑定性**（07:15 后窗口），别在负载高时下结论。

> **丁组已撤销（`D-1202-453`）**：曾要求"写回节点按源名 + `var` 标志记进 GIR 元数据"——**不做**。决策者定性：负责人 11-15 认可"`var` 是写法不是实体"，局部 `var` 只是同一名字上的一串值，图里**不该有**"这个新版本是 `t` 的写"这条事实（加了就是给不存在的实体补一份真相）；打印器打成新名语义完全对。错的是 `cml_contract.py:292` 的 `MARKERS`（cell 时代期望），**改契约归打印器那条车**。

**边界**：不碰 `src/stdlib/std/prl`、不碰 JIT（归 `lane-parked-rebase`）、不碰打印器与 `test/cases/trans/cml` 契约（归 `lane-witness`）；不为让检查变绿改语义；改期望必须给"期望错在哪"。

**交回**：每条红的处置结论 + 证据原文 + `-Tier fast,slow` 逐名比（这 9 条消失、新增红 0）+ `[TREE] clean`。

## task-693 [C] in_progress

- revision: 4
- ownerId: 6c6a265a-7ab7-4b87-81e6-ed36ec3bc25d
- blockedBy: -
- writeScopes: src/stdlib/transforms/split_loop_cut.cpp, src/stdlib/transforms/jvp.cpp, src/stdlib/transforms/split_internal.h, test/cases/loops
- branch still present: dm/core-transforms-2
- subject: core-transforms: 循环切口（机制证据 + 按状态逐个切的收集槽 + 答值残差携带）

D-1202-479（更新 ①/② 口径，新增 ③）。事项 core-transforms。基 = `dm/core-transforms-2 @ 8df73b6116`（**作者已解掉数组状态那件**：根因 "半走图与循环闭包把'读构造的一个位置'当成读整个构造、前向半因此拉进切线成员"，修在 `halfInputsOf`/`makeCopy` 与 `regionClosure`，新例 `loop_array_append_gradient`）。新枝 `lane/core-transforms-loop-cuts`（工作树 `D:\Temp\loop-cuts`）。

**真身路径**：`src/stdlib/transforms/split_loop_cut.cpp`（`readLoopStates`/`readLoopCut`/`cutLoopGraph`）、`jvp.cpp`、`split_internal.h`。

① **机制证据（已拿到，结论：行为对了、机制没接）**：磁带路（`autodiff.grad`）四后端全 `2.0`、`--trace transforms` **0 条 `REINTERP`** ⇒ 该例走磁带；切口路（`with_grad` 写）**exit 1**：`REINTERP split … skip=forward construct=a loop why=this loop is on the chain the exit reads and neither half has a value for it` + `READING_REFUSAL`。**真拦阻石不是 exit 链，是 `split_loop_cut.cpp:129–136` 的 `collectionCount % 2`**：空数组状态被 builder 加了收集槽（`collectLoopAppends`），`int[]` 无切线空间 ⇒ 收集槽只有值没有切线 ⇒ 奇数即拒。
  ⇒ **改法（决策者批"按状态逐个切"）**：`%2` 换成按状态/类型配对（约 20 处：值与切线数组、磁带、两个循环体，约半天）；未配对槽**在切线侧根本不出现**（不是长度 0 的切线）；只覆盖"前若干有切线、后若干没有"，其它顺序保持原样拒绝；不动 `pullback.cpp`、不动 `jvp.cpp` 的 lift 值类型、不动 `dm/` 枝。

② ~~数组状态的循环~~ **已由作者在 `8df73b6116` 解掉**：自己的"进循环前初始化切线数组"那版**丢弃不交**；换底后先实测"体读自身位置"是否仍红，仍红才按作者形状重做。

③ **新增**：调用答值里有**未被读的数组成员**（如 `(float[], int, float)` 的循环答值）时，transpose 没有该成员的零——**形状见证只随形参携带**。做法：**切口把答值的值作为残差携带**，同时修 `loop_residual_grad`；约半天。**动手前先交 5–10 行做法给协调者。**

每笔交回读数：`transforms`、`modules/autodiff`、`parity`（**库拒数要降**、different 不增）+ 逐名比新增红 0 + `[TREE] clean` + `git diff --numstat`；依赖：枝基于 `8df73b6116`，**交回后须排在那一笔之后合**。

## task-694 [B] in_progress

- revision: 2
- ownerId: dfbfcd2e-73c8-459f-885c-294fb9627029
- blockedBy: -
- writeScopes: src/stdlib/std/cxx/opt, test/cases/compile/opt, test/plans/feat/opt
- branch still present: -
- subject: opt-speed: fold 的 screen/memo 在内联改图后失效（最小复现 rb 二分递归）

D-1202-472。事项 opt-speed。

**缺陷**：`fold` 的 screen 与 fold 本身又不一致（`D-1202-417` A 方案之后同一类）。最小复现不涉及任何库，在 `core-no-publish`、`core-ptables`、`core-rep` 三棵树上同样失败：

```
func rb(xs: int[], lo: int, hi: int) => int { return if hi - lo == 0 then 0 else if hi - lo == 1 then xs[lo] else rb(xs, lo, lo + (hi - lo) / 2) + rb(xs, lo + (hi - lo) / 2, hi) }
func main() sync { let xs = [1, 2, 3, 4]; println(rb(xs, 0, len(xs))) }
```
`camel r1.cml "std::opt check_screens=true"` ⇒ `'std::cxx::fold rewrote graph rb, which its screen or memo had skipped'`。
**根因方向**：内联展开递归之后，screen（或 memo）没认出 fold 会改的东西。

**修法（`D-1202-472` 原话）**：screen 读 fold 判定用的**同一事实**；或 memo **在内联改了图之后失效**——按**图版本**作键，**不按名字/图号**。**不放宽 `check_screens`**。

**验收**：① 最小复现加成用例并逐字钉住上面那条诊断（改前红、改后绿）；② `std::opt check_screens=true` 在该复现上不再报；③ `opt` 相关计划逐名比新增红 0；④ `[TREE] clean`、`git diff --numstat`、`git diff --stat <基>..HEAD` 只有自己的文件。

基：`origin/integration` 当尖。枝名：`lane/opt-speed-fold-screen`。

## task-695 [B] in_progress

- revision: 2
- ownerId: 3926ebe5-27c0-43df-9470-8154ae37e9b0
- blockedBy: -
- writeScopes: src/stdlib/std, scripts
- branch still present: -
- subject: opt-speed: 把 std::opt 的 5.3 s 拆开并按读数修大头（冻结验收第 5 节）

D-1202-473。事项 opt-speed（冻结验收第 5 节：负责人 12-02「能优化尽量优化」）。

**起点读数（07:00，chain-128）**：`std::opt` 本身 **5292 ms**，远超 `specialize 684` / `inline 523` / `cse 355` —— 这一项就是该修的大头。

**三步**
① **拆开 5.3 s**：profile 构建里按阶段量——每轮各遍（fold/dce/inline/cse/…）、规则匹配、提交、库载入各占多少；给出逐项 ms 表（同窗、绑核、进程高优先级，写清核号与负载）。
② **按读数修大头**：三类候选照第 5 节——(a) 库跨运行复用；(b) 遍里数组/映射「写一次拷一次」的超线性；(c) 提交只碰改过的图。**不改语义、不为某个遍开特例**、不为让读数好看改判据。
③ **同窗重量三档规模**（1e3/1e4/2e4 节点附近，或第 5 节定义的三档），给修前/修后对照；另报冻结验收要的三样数（稳态 Lang 版对 C++ 版倍数、库一次性编译时间、伸缩是否线性）。

**基**：`lane/opt-speed-numbers` 落后当尖 22 笔 ⇒ 先换底到 `origin/integration` 再接着用（铁律 10）。

**交回**：逐项 ms 表、改动 `git diff --numstat`、修前/修后同窗读数、三档伸缩、`[TREE] clean`、`opt` 相关计划逐名比新增红 0。计时只在工作站测量线（铁律 22）。

## task-696 [B] in_progress

- revision: 3
- ownerId: 38d13dae-687c-4548-a80f-842cec985a92
- blockedBy: -
- writeScopes: src/stdlib/tensor/kernels, src/stdlib/tensor/CMakeLists.txt, benchmarks/cc/paper-data, src/stdlib/tensor
- branch still present: -
- subject: tensor-blas: 矩阵乘走运行时打开的 OpenBLAS，-t 定其线程数，meta 写 GEMM 来源

D-1202-474。事项 tensor-blas（冻结验收第 4 节）：矩阵乘走**运行时打开的 OpenBLAS**、`-t` **同时定它的线程数**、**读数 meta 写 GEMM 来源**。

**基**：`lane/tensor-blas-runtime-gemm`（已换底到 `dade83cc1c` 之后重取尖）。

**三件事**
① **运行时打开 OpenBLAS**：新写 `src/stdlib/tensor/kernels/openblas_library.{h,cpp}`（照 `src/stdlib/onnx/ort_library.h` 的做法），候选名 Linux `libopenblas.so.0`/`.so`、Windows `openblas.dll`/`libopenblas.dll`，`dlopen`/`LoadLibrary` 解析 `cblas_sgemm`/`openblas_set_num_threads`/`openblas_get_num_threads`/`openblas_get_config`；**打开失败不静默**——`libraryGemmName()` 返回 `builtin`，并把"未打开、为什么"（候选路径逐个试过、错误码）暴露给读数与 `tensor` 模块查询。
② **`-t N` 同时定 BLAS 线程数**：`setGemmThreads(N)` 记预算并应用到已打开的库；**防超订**：整块乘积走一次 `cblas_sgemm`（BLAS 用 N 线程、pool 不分块）↔ 批次/区域内走分块（每块 BLAS 1 线程），两者互斥、永不 8×8。可核：`openblas_get_num_threads()` 在 `-t 1`/`-t 8` 分别读回 1/8，写进交回。
③ **读数 meta 写 GEMM 来源**：在读数写点加一行 `gemm=openblas@<path> threads=<n>`；未打开写 `gemm=builtin (openblas not opened: <原因>)`。写点若在 `benchmarks/cc/paper-data/*.meta.json`，就落那里。

**计时口径（协调者裁定，见 `D-1202-474` 冲突）**：冻结验收第 4 节写的"官方读数统一在装有 OpenBLAS 的环境量"与铁律 22（计时只在工作站）冲突——**唯一装有 OpenBLAS 的是宿主**（0.3.20）。裁定：**GEMM 的官方计时在宿主静窗量**，读数头必须写 `load`、核号、绑核、窗口起止，并标"与工作站读数不可比"；工作站上不放 `openblas.dll`（找不到、也不该为此装）。

**验收**：GEMM 大小-时间修前/修后同窗；数值按声明容差逐值对；`tensor` 相关计划逐名比新增红 0；`[TREE] clean`；`git diff --numstat`。

## task-697 [B] in_progress

- revision: 2
- ownerId: b4df4317-4473-4ec6-abd6-ee3712382e1c
- blockedBy: -
- writeScopes: src/stdlib/std/prl, test/cases/prl
- branch still present: -
- subject: prl-parallel: 测 A 组等待占比，按值补那 0.05（4.949× → ≥5.0×），口径不动

D-1202-480。事项 prl-parallel。

**背景读数**（工作站静窗 2026-12-03 08:00:48–08:22，二进制 `8ccce729` / sha256 `E37859D0F830A2F3`）：A 组（`std::prl` 默认 28 线程、无掩码 vs 同轮 `std::fvm -t 1`）五轮 `4.725 / 4.949 / 4.813 / 5.14 / 5.21` ⇒ **中位 4.949×，线 5.0 下方 0.05**。分母 8.7–9.15 s 稳定，分子 1.67–1.89 s 波动；后两轮明显更快（热机成分）。

**不做**：不放宽判定口径（28 线程默认、分母同轮 `fvm -t 1`、5 轮中位、预热 1 轮），不挑轮次，不延长预热凑数。

**做**：① 用 `lane/prl-parallel-shape` 里已有的 `joinWaitNs` 计数（`03018ce781`，`if constexpr (kProfile)` 内）取 **A 组每轮"等待占比" = Σ_线程 joinWaitNs / (wallNs × workers)**，另附只读的主线程版 `主线程 joinWaitNs / wallNs`。② 按值二选一：**≥5%** ⇒ ③ 只做 `done.wait(0)` + `mm::BlockingWaitScope`（去掉手动 `region->leave()/enter()`）；**<5%** ⇒ 机制在调度（核利用率 10–50%、28 线程压 20 物理核），走默认线程数/亲和性，**不改语义**。③ 改完**同窗重测 5 轮中位**，报中位与逐轮。

**判据**：A 组中位 **≥ 5.0×**；B 组（`-t 20` + `0x0FFF5555`）照报不判；`prl_handoff_functional` 4 条里 3 绿 1 红不变差（`gc_stress_major` 是 ③ 的目标症状）；`transforms`/`runtime` 相关计划新增红 0；`[TREE] clean`。

**写面**：`src/stdlib/std/prl/`（`taskflow.cpp`/`taskflow.h`/`handoff.cpp`）、`test/cases/prl`。**计时只在工作站**（构建在宿主，二进制取回工作站后量）。

## task-699 [C] in_progress

- revision: 2
- ownerId: 2fe88d5f-416a-4fdd-ba0d-1c6fcb622653
- blockedBy: -
- writeScopes: internal/tools/host-tokens.sh, internal/tools/host
- branch still present: -
- subject: tools: 令牌池加负载判据（load ≥ CAMEL_TOKEN_LOAD_MAX 拒发新令牌，退 6）

决策者 `D-1202-484`（急，当轮）。`D-1202-425` 定的"宿主负载 ≥32 走排队、由令牌池强制"**从来没有实现**：`internal/tools/host-tokens.sh` 全文 grep `loadavg|LOAD|nproc` 只在注释里命中 `upto`，池子只看空位（`CAMEL_TOKENS=24`、`CAMEL_TOKEN_WAIT_S=5400`）。

**现状读数**（2026-12-03 08:1x，宿主 32 核）：`load 77.18 / 59.07 / 46.05`；24 个 token 全满，4 条 run × 8（`vmaps`、`dm-giveback`、`editview-block-type` 5+1、`679` 2）；**没有"无 token 的面板测试进程"**；高负载的其余来源：① **2 个遗留 `pools-red` 的 `camel … std::prl`（`-t 8`，无 token，已跑 29 小时）**；② 1 个 token 能烧 >1 核（`grad_referee.py` 多线程 100–165%）；③ **别人在这台机器上**（qemu VM 43 天、sidekiq、另一用户的 python）。

**改法**（一个判据、三处调用）：
1. `take` / `acquire` 入口读一次 `/proc/loadavg`：`l1 >= 阈值` ⇒ **不发令牌**，打印 `[tokens] refused: 1m load $l1 >= $MAX`，**退出码 6**（工具自己的"拒绝"），**不进静默等待**；
2. 已在队里的 taker：每次被唤醒前重判，超阈值 ⇒ 标 `deferred load=$l1`，**队列头不动**；
3. `take-up-to` / `run` 复用同一函数；
4. 阈值 `CAMEL_TOKEN_LOAD_MAX`（默认 32），便于临时调。

**判据（要贴原文）**：
- 在宿主上造一次高负载（或直接把 `CAMEL_TOKEN_LOAD_MAX` 调到当前 load 以下）⇒ `take` **拒并退 6**、打印 `[tokens] refused: …`，且**没有把 token 发出**；`free` 计数不变；
- 低负载（`CAMEL_TOKEN_LOAD_MAX=0` 或正常）⇒ 行为与现在一致（`take` 成功、`held H NICE WAIT_MS` 输出不变）；
- `take-up-to` / `run` 两处同样拒（各贴一条）；
- 改完按铁律 26 **立刻在构建机上 install**（`host-tokens.sh` 是宿主脚本），贴 install 后的 `sha256`；
- `git diff --numstat`、`[TREE] clean`。

**不做**：不动 token 的发放宽度的语义（仍是 24、仍是一条 run 八宽）、不改等待上限、不动 `covered` 那套。

**边界**：这是工具行为改动，按决策者的派工做；改法与阈值若要再调，报协调者转决策者。

## task-700 [B] in_progress

- revision: 2
- ownerId: 65fffd01-67f0-4ffd-ba10-5f3e7d13b0a8
- blockedBy: -
- writeScopes: -
- branch still present: -
- subject: core-ssa: 帧化代价（a3/c1 的 jit 列）——SSA 落地前 vs 当前，同窗

决策者 `D-1202-486`（core-ssa）：「帧化本身的代价」要量。**排在 prl join-wait 重测与 GEMM 之后**的静窗，初步读数即可。

**要量什么**：论文基准里受影响的图只有两个 —— **a3 `place`**、**c1 `prelude::upto_round`**（判据是 GIR 里 `:op/fill` 且 `value_type` 是元组的图，且被 JIT 编译；带包的其余 16 个图没被编译）。用 **SSA 落地前的二进制** 对 **当前二进制**，**同窗、ABAB 交错**，量这两个程序的 **jit 列**（论文量具 `benchmarks/rq1/matrix/run_cell.ps1 -Backend jit -Opt 1 -Size bench -Reps 1 -Cores 2`，`exec_ms` 即 jit 列），报每轮 ms、中位、`after/before` 百分比差。

**第一步（先做，不构建）**：点出"SSA 落地"是哪一笔 —— 即**`var` 形参的图从"无帧"变"带帧"的那笔提交**。依据要能给：`git log -S` 命中的提交、或 `internal/work/` 里记该行为的记录行、或"`var_param_jit.cml` 的期望在这一笔前后由无帧改带帧"的 diff。**候选与依据先报协调者**，点头再构建（避免白编）。

**前置**：参考读数 `a3` bench 单轮 ≈ 31.9 s（`D:\Temp\perf\before` 的冒烟），a3+c1 × 2 二进制 × 5 轮 ≈ 10 分钟窗；先过干净门（≥30 s 基线、外来 CPU >10% 或等效满核 >2 即报"窗口不干净"）。

**判据**：差 **≤3%** ⇒ 记一行结案（写进交回即可）；**>3%** ⇒ 报协调者转决策者（他会考虑把"JIT 侧调用者只拆分量时标量替换"提到冻结前）。

**边界**：不改期望、不动 `C-1203-1` 那层的代码；只在工作站量、宿主不参与计时。

## task-701 [B] in_progress

- revision: 4
- ownerId: 29e53810-f308-47a8-9ac4-6fcec2f4fba9
- blockedBy: -
- writeScopes: src/stdlib/std/fvm, src/stdlib/std/exec, test/plans/feat/probe, test/cases/compile/ref
- branch still present: -
- subject: prl-each: 专用指令绕行钩子；编译侧 emit 发 APPLY_ROWS(pc)，三后端只认这条

决策者 `D-1202-488` / `D-1202-493` / `D-1202-498`（事项 prl-each）。

**已定的根因（只读代码 + 三份表，证据链完整）**：`ref.member_read_in_arm_and_after` 上 **nvm 15 行 / fvm 14 行 / prl 14 行**，fvm 与 prl 逐字节相同，**只差 `pos=8 slot=1 value=1 give-back`**。位置 8 是 `:op/access`（`PLAN_REFS main at 8 value 7 kind OPER`），字节码把它编成**专用指令 `OpCode::ACCS`**（`fvm/compile.cpp:348`，同处还有 `CAST`/`COPY`/`CONSTRUCT`），而三个后端的行只在 `callOperator`/`runNode`（`execute/operator_call.h:199-203` → `applyRefEntriesForNode`）里应用 ⇒ **专用指令不经过行钩子，该位置的行从来没人应用**。计数对上：箱子 `1 自有 + 5 holds − 5 归还 = 1` ⇒ `live=1`（fvm/prl 红）；nvm 归还 6 次 ⇒ 0 ⇒ 绿。

**已否决**：`landingsOf` 的 packed 行 `value/slot` **不改**（行名字没错：`value=1 slot=1` = `state::Ref`，两边都执行）；"槽复用规划"与"计划侧计数句柄 vs 槽的码"两条口径都不成立（后者只作诊断、不作闸门）。

**修（`D-1202-498` 定的"一处定义"，编译侧）**：
1. **表在计划里按 pc 生成**（`refActionsAt(position)` 的 pc 视图，只有计划能回答）；
2. **字节码编译发每条指令的唯一出口 `emit` 去问计划"这个位置有没有行"**：有 ⇒ 在该指令**后**发一条显式 **`APPLY_ROWS(pc)`** 指令；没有 ⇒ **什么都不发**；
3. **解释器、JIT、prl 只认 `APPLY_ROWS` 这条指令**——不在任何指令 case 里加判断、不在运行时中央分派加数组读（那会给 prl 5× 与 map/filter 1.1× 的热路径加每条指令一次分支）；
4. JIT：让带 `APPLY_ROWS` 的块**退回解释器**或按既有"不支持指令不编进块"的先例；**不许重构 JIT 成大工程**，超出小改就按"解释器已绿、JIT 缺口点名"交回；
5. `landingsOf`、`applyRefEntriesAtPosition` 的判断语义、`draft_construct`、`nvm` 树遍历、`prl` 的 node 循环（`taskflow.cpp`）**都不动**。

**判据（逐条贴原文）**：
1. `ref.member_read_in_arm_and_after` **四后端全绿**（`created=1 released=1 live=0 disposed=0` 那形）；
2. **三份 `[ref] apply` 对照表**（nvm/fvm/prl）**各 15 行、逐行相同**；
3. 绿探针 `probe.loop_carried_packed.released` 三后端仍 `created=2 released=2 live=0 missing=0`；
4. `ref.tuple_member_read_twice` / `ref.struct_field_read_twice` / `ref.two_tuples_one_box` 仍绿；
5. `feat/tools/plan_refs`（含 `closure_holder`）、`inspect_reuse` 仍绿；`feat/compile/ref` 27 条与尖逐名一致；
6. `feat/fvm`、`feat/compile`、`feat/transforms` 的 `[SUMMARY]` 与尖**逐名一致、无新红**；
7. `[TREE] clean`、`git diff --stat` 只有本事项文件、不 push 枝面；
8. **同窗 `map` 与 `fib` 的指令数，改前改后不升**（两侧都打出来；编译侧统计，宿主上取）。

**边界**：不改期望、不改运行时判断语义（诊断只加"报"）；`C-1203-1` 与这条**同族不同根**，不连带改；诊断计数保留为诊断、不作闸门（交回里写明）。

**写面**：`src/stdlib/std/fvm/`、`src/stdlib/std/exec/`、`test/plans/feat/probe/`、`test/cases/compile/ref/`。

## task-703 [B] in_progress

- revision: 2
- ownerId: d161bc59-f353-41de-a201-dbc17a8429c7
- blockedBy: -
- writeScopes: -
- branch still present: -
- subject: bisect: 四车并批报的 22 条 slow 层"new"红，逐条二分到引入提交

四车并批的读数（`merge-batch`，base `f12dd12ffa`）报了 **22 条"new"**，但对照发现：**`2026-12-03-promotion-128-reds.tsv` 只有 fast 层**（表里就 2 行），而这 22 条**全是 slow 层**，所以在 128 的表上必然判 new。真正的问题是：**它们在 12-02 的 daily-all 表里没有 ⇒ 是过去一天里新变红的**（`comparable=true` 的那个比较里被判 new）。按铁律 5：新红要**二分到那一笔**。

**任务：把这 22 条二分到引入它的提交**（只在构建机上跑，**只跑选中计划**，不整树）。

22 条逐名（`plan case`）：
```
opt.inline loop_wait_after_inline.non_contiguous_loop.refused
trans.cpp agree_with_fvm / every_expect_program_links_no_runtime
trans.canonical_gir canonical_document_and_equivalence
trans.cml print_and_recompile / print_then_run_agrees_with_the_origin
linear.var_reference order_graph.before_after / var_param_jit / var_param_reference.an_escaping_var_keeps_its_cell
linear.captured_writes order_direct_user.graph
linear.order_edges_regions order_edges_regions.gir
consistency.new_values new_values.sort_rebinding.graph
modules.stdlib_registry registry.purity_declared
modules.resources declared_resources
runtime.graph_draft_ledger runtime.graph_draft_ledger.never_rises
exemplars 01_scalar_boundary / 02_branch_shape_contract / 05_effect_order / 08_structured_control_flow
tools.debugger debugger.dap_frames
tools.member_init tools.member_init.sweep
tools.selfchecks selfchecks.selection_ast_scope
```

**已知的三条**（不必再二分，直接引用）：`var_param_jit` 由 `6b130d9172`（B 车）改绿；`exemplars` 四条另有定性（`C-1202-94`，尖上存量、`02f82e81c3..` 区间）；`order_direct_user.graph` 有 `C-1202-96` 的现场记录。**其余 16 条是本任务的目标**。

**做法**：
1. 用 `camel-remote.ps1` 在宿主上按**单个计划**跑（`node scripts/test.js <plan> --tier slow` 或该计划的条目），先确认每条在**当尖**红、在 **`2026-12-02` 的 daily-all 基线提交 `feb3fed120a`**（或那天的尖）绿——**两边都要有原文**，否则该条不算"新红"。
2. 对确认新的条目做 `git bisect`（base = 绿的那侧、head = 当尖），二分时**只跑那一条或那一小组计划**；能合并多个条目同一区间就合并跑一次，省宿主。
3. 输出：**每条 → 引入提交（短 sha + subject + 日期）**；同一提交的多条归一组。

**交回**：
- 一张表：22 条 ×（当尖红原文首行 / 12-02 绿原文首行 / 引入提交）；
- **按引入提交分组**：哪几个提交各带几条；
- 二分过程里跑过的命令与关键读数（不要贴全量日志，贴每条的首行与 `[SUMMARY]`）；
- 结论一句：**哪一组的"是不是真回归"可以定、哪一组要先改期望**（不自己改，只报）。

**边界**：只读 + 二分；**不改代码、不改期望、不改表**；宿主上别的 run 在跑，用令牌池拿令牌、不抢；**不整树、不 `--tier all`**。

## task-704 [B] in_progress

- revision: 6
- ownerId: 6c6a265a-7ab7-4b87-81e6-ed36ec3bc25d
- blockedBy: -
- writeScopes: src
- branch still present: -
- subject: core-edges：守卫 edge-kind-layer 215→207（syncInputsOf 直读改经 GraphView 同步前驱读）

**`D-1202-559` ③ 的机械活（取代本卡旧内容）。目标：守卫 `edge-kind-layer` 从 215 降回 207。**

**改什么**（只这几处，其余不动）：把**直接读 `syncInputsOf(...)`** 的几处改成**经 `GraphView` 的同步前驱读**（与 S3 链门谓词合成 `chain_place.h` 同一形状：读视图，不自己摸边集）——
- `generic.cpp` 里直读 `syncInputsOf` 的位置；
- `screen.cpp:308` 与 `screen.cpp:358`；
- `rewrite.cpp` 里直读 `syncInputsOf` 的位置。

**判据（原样贴原文）**：
1. 守卫读数 **207**、失败清单空：`node scripts/check-edge-kind-layer.mjs`（或该守卫实际入口）的 `[SUMMARY]`/守卫输出。
2. **不改 `guards-baseline.json`**、不放宽检查（数字要真的降，不是基线挪）。
3. 宿主两趟绿：`camel-remote.ps1 -Plan test/plans/feat/compile -Tier fast` 与 `… -Plan test/plans/feat/trans -Tier fast`，贴 `[SUMMARY]`/`[TREE]`。
4. `git diff --stat <基>..HEAD` 只含上述几处与必要 include。

**分支**：闸门已破线，**不新开 `lane/` 名字**，在 `lane/arrangeable` 上做（先换底到当尖）。
**交回**：读数 + 两趟 `[SUMMARY]` + `git log --oneline`；不推远端。

## task-705 [C] in_progress

- revision: 6
- ownerId: b91f277b-dd5d-46fc-be53-447a63bf2822
- blockedBy: -
- writeScopes: -
- branch still present: dm/core-macro-transforms-2
- subject: autodiff: 程序不 import 规则集时 with_grad 不被 std::macro 展开（只查不改）

事项 autodiff（`D-1202-567` 二）。**冻结前查清，修法由决策者定；本条只查不改。**

现象：程序自己不 `import` 规则集时，库的 `with_grad` 调用不被 `std::macro` 展开，报 `with argument 1 is not a constant` —— 模块级的 rules 值进到 main 时成了捕获端口，宏展开认不出它是常量。设计原则 10.1：模块顶层只有不可变声明，对遍来说就是常量。

步骤：
1) 在 `dm/core-macro-transforms-2@35db8347c8` 上复现（重点是 `41a9548507` 那笔已让 `std::macro` 展开"捕获为程序值的闭包"上的变换——先判它是否已覆盖本现象）：`import { with_grad } from vjp`、**不** `import` 规则集 的用户路径能否走库。
2) 若不行，查两处并给 `file:line`：
   ① 模块级 `let` 在图里怎么接到使用者（捕获端口 / 静态槽 / 函数常量），**各后端是否一致**（nvm/fvm/jit/prl 至少各一句）；
   ② `opt::fold`、`jvp` 的规则选取是否也把模块常量当变量。
3) 结论要能回答：这是"`std::macro` 少一条形态"还是"模块常量在建图时就丢了身份"，以及修法落点在哪一层。

判据：复现命令 + 报错原文；两问各给 `file:line` 与代码引用；结论一节写清"修法落点 + 是否需要设计原则裁决"。**不写实现、不改枝、不提交。**

边界：只读；宿主上必要时起一条小 run（复现用，起前报我一行）；不碰 `D:\\Projects\\Camel`。

## task-706 [B] in_progress

- revision: 2
- ownerId: 3926ebe5-27c0-43df-9470-8154ae37e9b0
- blockedBy: -
- writeScopes: internal/tools, scripts
- branch still present: -
- subject: tools: 三段计时（module-load/遍本身/pass-commit）换底并交回，供 cap-probe 用

决策者 `D-1202-499`（事项 tools / opt-speed）。**保留不删**的旧枝：`lane/tools-phase-entries @ 8cc2109b73`（1 笔「报告计时模块载入与遍内提交」，落后 342，未在尖上）。它正是**冻结验收第 5 节**"按三段分开计时：module-load / 遍本身 / pass-commit"要的条目（尖上查不到 module-load / pass-commit）。

**要做**：
1. **换底**到当时的 `origin/integration` 尖，只接尖上来；`git diff --stat <尖>..HEAD` 只应有它自己那一笔的文件。
2. 若它与 `lane/opt-speed-numbers`（`opt-speed` 事项的枝）有重复/冲突，**以先落者为准，把独有部分并进来，只留一份**；报冲突文件与取舍一句话。
3. **读数**：它要能被 `opt-speed` 的 cap-probe 车直接用——报"三段时间分别怎么取、打在哪个输出里"的一段原文（`module-load` / 遍本身 / `pass-commit` 三个字段各自的来源行），以及在本枝上跑 `feat/tools` 的 `[SUMMARY]`。
4. `[TREE] clean`、`status` 空、不 push 枝面。

**边界**：只动 tools 侧的计时与报告代码，不改语义、不动测试期望；**不新增量具到定时检查/合并/晋级/钩子**（铁律 17）。

**写面**：`internal/tools/`、`scripts/` 里计时相关处（按它原枝改过的那几个文件）。

## task-707 [B] in_progress

- revision: 2
- ownerId: b4df4317-4473-4ec6-abd6-ee3712382e1c
- blockedBy: -
- writeScopes: src/stdlib/std, test/plans, benchmarks
- branch still present: -
- subject: prl-parallel: `time::timed_cpu` 量具换底、与另两条计时枝查重后只留一份

决策者 `D-1202-499`（事项 prl-parallel）。**保留不删**的旧枝：`lane/prl-timed-cpu @ 8ccce7299c`（4 笔：`time::timed_cpu` 仪器、两个 merge sort 报 section 的 CPU 跨度、标准库参考、CPU 时钟用例；落后 253，未在尖上）。它对应 `prl-each` 判据"`prl -t 8` 下 cpu/wall 明显大于 1"，而**尖上查不到 `timed_cpu`**。

**要做**：
1. **先查重**：与 `lane/prl-timing-harness`、`lane/prl-timed-fixture` 对比——**以先落者为准**，把另一条的独有部分并进来，**只留一份仪器**；报三枝各自独有文件与"留哪一份、为什么"。
2. **换底**到当时的 `origin/integration` 尖，只接尖上来。
3. **读数**：在 `merge_sort` 上给出 `prl -t 8` 的 `cpu/wall` 两个数（同一轮内取），以及该量具的字段名与打印行原文；外加 `feat/tools` 或该仪器所在计划的 `[SUMMARY]`（不许有新的红）。
4. `[TREE] clean`、`status` 空、不 push 枝面。

**边界**：只做量具与打印，不改调度语义、不改 prl 的计时口径（论文用 wall 口径不受影响）；不动 `lane/prl-parallel-shape` 的三笔（那是同事项另一件）。

**写面**：`src/stdlib/std/`（time/timed 相关）、`test/plans/`、`benchmarks/`（按它原枝改过的文件）。

## task-708 [C] in_progress

- revision: 2
- ownerId: 3926ebe5-27c0-43df-9470-8154ae37e9b0
- blockedBy: -
- writeScopes: test/tools, docs/test-plans.md, internal/tools
- branch still present: -
- subject: tools: a case's child process gets exactly the threads its tokens allow

**目标（决策者 `D-1202-505` 定行为，元层）**：一个测试用例的子进程可用的线程数 = 它持有的令牌数。运行器起子进程时把 `OMP_NUM_THREADS`/`MKL_NUM_THREADS`/`OPENBLAS_NUM_THREADS`/`TORCH_NUM_THREADS`（以及同类）与 camel 的 `-t` 都设成该数，**不由用例自己定**；用例自己设的同类变量被运行器覆盖（不是被拼接）。

**判据（全要读数）**：
1. 同一计划在 `jobs=1` 与 `jobs=N` 下各跑一次，**每个 python3 子进程的 CPU 占用不超过它持有的令牌数**（profile 或 /proc 采样：把每个 python3 pid 的 `%CPU ÷ 100` 与它那一格持有的令牌数并列打出来）。
2. 整批跑时宿主负载不再因测试子进程超过令牌总数（同一窗口 `[load]` 前后对照 + 令牌占用峰值）。
3. 前后的自检不变：`feat/tools` 计划绿、`[TREE] clean`、`node scripts/test.js --changed` 选出的计划不因这一改红。
4. `doc`：`docs/test-plans.md` 或运行器帮助里写明"子进程线程数 = 令牌数，用例不能自己加线程"（一句话，别写成新机制）。

**边界**：只动运行器与它的设置注入；不改用例期望、不改计划选择规则、不改令牌池本身（令牌池归决策者）、不动 camel 的 `-t` 语义（只把值设成令牌数）。

**交回**：`lane/case-threads` 上本地提交（不推）+ `feat/tools` 与 `--changed` 的 `[SUMMARY]`/判词行原文 + 判据 1/2 的并列表 + `git diff --stat`。

## task-709 [B] in_progress

- revision: 6
- ownerId: fdb3d860-bcd9-49ba-ab57-fc793cf66f92
- blockedBy: -
- writeScopes: scripts/merge-batch.mjs, test/tools/merge-batch.test.mjs
- branch still present: -
- subject: tools: merge-batch 开跑校验 HEAD==base，判"已在尖上"改用祖先关系

事项 tools（决策者 `D-1202-575` ①）。**只动工具，小车。**

两处改（`scripts/merge-batch.mjs`）：
1. **开跑先校验座位树 `HEAD == base`**：不等就**拒**，报 `座位树不在基上，先复位（git checkout --detach origin/integration）`。理由：被打断的 `merge-batch` 会在座位树里留下**已提交未推**的合并提交，重跑时旧判据把它读成"已经合过"。
2. **判"某枝已在尖上"改用祖先关系**：`git merge-base --is-ancestor <枝 sha> <尖 sha>`，**不用** `git diff --cached --quiet` 返回 0 判"已在尖上"。

自检一条（进既有自检文件）：**座位树留着一个未推的合并提交时重跑，必须被拒**，而不是报 `already in the tip`；贴被拒的原文。

判据（贴原文）：
- 复现案：`seat/coverage` 假跳过那次 —— 座位树 `HEAD` 是一个未推的合并提交（`d06e853f67` 形态）、`origin/integration` 尖更新；旧代码判 `seat/coverage: already in the tip`，新代码必须报"座位树不在基上"并拒。
- 祖先关系两向：真已在尖上的枝 ⇒ 正确判"已在"；未进尖的枝（即使树里已有合并提交）⇒ 不判"已在"。
- 全部自检：`node test/tools/merge-batch.test.mjs` 与 `known-reds.test.mjs` 0 失败（`merge-batch.test.mjs:942` 那条 `always?.join` 是尖上既有红，先记明是否仍红）。
- `git diff --numstat` 只该有这两个文件与自检；`[TREE] clean`；traces 干净。

边界：不改红表格式、不改层选择、不改 `--changed` 选计划规则；不 push；`lane/` 不推远端。

## task-710 [B] in_progress

- revision: 4
- ownerId: 9a270fbb-cd10-42c7-8ea3-b5428fb8cf59
- blockedBy: -
- writeScopes: src/stdlib/transforms, src/stdlib/autodiff, src/compile, test/plans/feat/trans, test/plans/feat/compile/transforms
- branch still present: -
- subject: vmap-branch-support: transplant the 6 cases + file the branch's arm choice under a rule key (no rule name in C++)

**做法（决策者 `D-1202-510` 改回 `D-1202-423` 的 (b)）：不整枝换底 66 笔，只搬当尖没有的那块；并按 `D-1202-512` 增加一处语义改动。**

**已知事实（`lane-enter-shape` 用 `git diff --numstat` 与名称集合证明）**：
- `lane/vmap-rules-only @ db1b21a8d6` 与 `batch`（`4560891561`）在 5 个源文件（`prelude.cml`、`rulesets/vmap.cml`、`kernel/core/forward.cpp`、`scripts/vjp-parity.mjs`、`rulesets.plan.toml`）上**逐字节相同**；规则名集合 74 = 74、双向差集 ∅。
- 相对 `rules-only`，**真缺的是**：`test/cases/compile/transforms/` 的 6 个 `.cml`、`transforms.plan` 的 6 条条目、`ast_hashes` 6 行（`extract-entries.ps1` 机器证明：batch 版 `FOUND` 6 块、rules-only 版 6 个 `MISSING`）。
- `vmap.cpp` 的 191 行旧写法（`batch` 那两笔）**一行不搬**，以 `branch-arms` 的 `closeBranch` 线为准。

**工作项**：
1. **时机**：等六车批落尖（含 `rules-only` + `branch-arms`），从**新尖**起 `lane/vmap-branch-support-loop-batch`（工作树 `D:\Temp\vmaps-rebase`，先建先 `status`）。
2. **搬 6 用例 + 6 计划条目 + 6 行 AST**（`check.py snapshot --update --only '<glob>'`，**绝不整体重录**）。
3. **语义改动（`D-1202-512`）**：`branch-arms` 的 `vmap.cpp:542` 现在按**名字** `"select_choice"` 找规则（`vmapRuleByHead("select_choice", 3)` 这类形状）——**改成经 vmap 规则集按键查**：分支构造自己的**规则键**，C++ 侧不出现任何规则名。`select::<T>` 仍留在 `prelude.cml` 由 Camel 写（泛型不搬进 C++）。交回写明**查找改成了什么键**，并贴改动前后各两行 C++ 原文。

**判据**：① 三条断言先跑（`export func select_choice` ≥1；`WrittenOperation, 10` 含 `gt/ge/lt/le`；**按名字查找在 `vmap.cpp` 里 0 处命中**）；② 6 条用例全绿（`closeBranch` 线真能批条件）；若红 ⇒ 先判"能力缺口（停下报）vs 预期形态（按新线读数重录并写依据）"；③ `--changed --list` + `feat/compile/transforms`、`feat/trans`、`rulesets` 的红名逐名对照基；④ `ast hashes` 无 stale；⑤ `git diff --stat <新尖>..<新枝>` 逐文件可解释；⑥ `[TREE] clean`、`status` 空；⑦ `-AsMerge` 枝面读数；⑧ **逐笔去留表**（sha + subject + 去/留 + 理由）。

**边界**：`walk`/`arms` 不动（本车落尖、内容核完再存档删）；191 行旧 `vmap.cpp` 不搬；不改期望（除"新线形态"重录并写依据）；不推远端；一次一笔交付；宿主用令牌池、不抢。

## task-711 [C] in_progress

- revision: 6
- ownerId: 41063ea3-7175-4141-a440-2fbd61586af2
- blockedBy: -
- writeScopes: -
- branch still present: seat/wzj-tiles
- subject: tiles-backward: 把负责人 Tiles 工作（wzj-dev@457f3d43a2）合到 integration 之上

事项 tiles-backward（`D-1202-567` 一）。**排在格式线 `dm/core-edges-storage-2`（`5ad1141709` 或更后）落尖之后。**

目标：从 integration 起 `seat/wzj-tiles`（工作树 `D:\Projects\Camel-wt\tiles-wzj`），合入 `wzj-dev@457f3d43a2`（80 笔、241 文件 +17390/−2145、底 `8dfcfee4a3`）；**不改 `wzj-dev` 本身**。

要求：
1) 冲突以 integration 的图接口为准、套 Tiles 的新逻辑；
2) Tiles 里"找效应 / 找控制依赖"的地方一律按格式线口径改：读视图的等待前驱（同步+顺序），不给已退役的控制边留引用；
3) `ast_hashes` 按当尖重生成，不手改；
4) 核心侧两处属本车范围：`Block` 的设备身份（`DLDevice`）、原生算子读数组时的"在宿主上"检查。

第一阶段（现在做，不落提交）：起 `seat/wzj-tiles`、`git merge --no-commit --no-ff wzj-dev` 摸底冲突面，报：冲突文件清单（逐个一句"谁跟谁冲突、按哪边解"）、预计文件数/笔数、需要格式线落尖后重解的部分。

读数（格式线落尖后）：`-AsMerge`（不带 `-Tier`）+ `--changed` + `feat/modules/tiles`，层 `fast,slow`；GPU 用例宿主上按无设备跳过并记明；CUDA 对错另在工作站跑一次 tiles 计划（不计时，记"不可比"）。

交回：枝 sha、`git diff --stat`、冲突清单、读数原文（known/new 逐名）、`[TREE]`。

## task-712 [B] in_progress

- revision: 2
- ownerId: f0a1ecde-d416-4b89-a7fe-ea6dbb579619
- blockedBy: -
- writeScopes: -
- branch still present: -
- subject: prl-parallel: the opt path's copies, and the fix at the producing end

Goal (worktree D:/Projects/Camel-wt/opt-path, branch lane/prl-parallel-opt-path): `opt` produces 6 copies of a self-recursive `fib` (graphs 3→10, direct_calls 3→208, specializations 0→6) because it specializes on arguments that change along the recursion cycle; `prl` then builds a task per graph and spends ~40 of 59 s in task setup. Fix per D-1202-733 at the producing end: when specializing a call on a recursion cycle, specialize only on arguments invariant along the cycle; changing arguments stay dynamic; dedupe specializations of one function on one set of static arguments (reuse). Hard conditions: a1 `--arg n=33` still prints 3524578; `feat/opt` 57 plans fail 0; `feat/para` 107/0; a1 specializations 6→0 and graphs back to 3; `opt prl <= fvm*1.1`. Also prove the fix does not overshoot: a recursion passing an invariant argument still specializes (minimal case). Readings: a1/b1/c2 × nvm/fvm/jit/prl × plain/opt, interleaved, cpu/queue/host recorded, median and min–max. Evidence to quote: the `OptimizationStoppedShort` warning (growth_budget 4096 reached, round 9 changed nothing).

## task-713 [C] in_progress

- revision: 2
- ownerId: b4df4317-4473-4ec6-abd6-ee3712382e1c
- blockedBy: -
- writeScopes: test/cases, test/plans, test/selection/moved-entries.json
- branch still present: -
- subject: release-0-3-0：cases-layout 第 1 段（用例目录并入所属特性）

车道 `lane-stdlib-reds`，枝 `lane/cases-layout`，基 `618922724127`。只做最小可交付：挑一个“只有一两个文件的目录并入所属特性”的迁移。\n判据：迁移前后 `--list-cases` 逐行 diff 为空（命令与两次输出都贴）；旧路径→新路径逐条写进 `test/selection/moved-entries.json`。边界：只动 `test/cases/**`、`test/plans/**` 的 `case =` 路径、`moved-entries.json`、必要时 `plan-selection.json`；不改用例内容与断言；不装生成物。

## task-714 [B] in_progress

- revision: 2
- ownerId: a96769e6-25a8-4c8a-92b1-6056b742fc3f
- blockedBy: -
- writeScopes: docs/design
- branch still present: -
- subject: release-0-3-0：module-cache 设计页（只写 .md，不碰代码）

车道 `lane-ssa-residue`，枝 `lane/module-cache`，基 `618922724127`。\n内容：`docs/design/` 下一篇设计页，说清“按模块一张的环境表”与“函数值不绑 `Program`”是同一张表：初心、构成、与 `GraphId`/`Program` 语义层（那半边冻结前删、属另一行）的关系、待定项逐条、迁移与验收判据草案。\n边界：只写 `.md`；不改一行代码；不自行裁定待定项（交负责人）。交回：路径、diff --stat、待定清单、porcelain。

## task-715 [B] in_progress

- revision: 2
- ownerId: b91f277b-dd5d-46fc-be53-447a63bf2822
- blockedBy: -
- writeScopes: scripts
- branch still present: -
- subject: release-0-3-0：header-coupling 量具与基线（只量不拆）

车道 `lane-block-hash`，枝 `lane/header-coupling`，基 `618922724127`。\n量两件：每个头被多少 TU 包含；改一个头要重编多少 TU（以 `ninja -t deps` 为准）。产出：前二十名表 + `node scripts/code-size.mjs` 同格式基线；量具脚本放 `scripts/` 单独一笔。\n判据：同一棵树跑两次输出逐字节相同（贴两次 sha256）；表里每个数字可追到一条命令；不占宿主；不装生成物。

## task-716 [B] in_progress

- revision: 2
- ownerId: 6c6a265a-7ab7-4b87-81e6-ed36ec3bc25d
- blockedBy: -
- writeScopes: src/stdlib/transforms, src/kernel/sched
- branch still present: -
- subject: release-0-3-0：prl-element-grain 收口（宿主 -t 1/4/8 + 三判据 + 快速层）

车道 `lane-arrangeable`，枝 `lane/prl-element-grain`（原 @ bc96629d79，先换底到 `618922724127`）。\n判据：① `-Build release` 各跑一次 `-t 1/4/8` 的 `std::prl gc_stats=1`，读 `task_graphs=`、`fork: calls/idle/taken`、`[prl-join]` cpu/wall（构建机数字，标“不与 12-03 前工作站数字并排”）；`-t 1` 判据 = `task_graphs=0` 且 `calls=idle=taken=0`；② 三条判据各一次读数（`profile`/`gc_stats` 两档、`concurrent_recursion` ≥5 轮、`jit_framed` 入口）；③ 快速层 `test/plans/feat/para` 红按三类写（规则变 ⇒ 判据变/真红/既存红 `capacity.fold_clone_limit` 归 C-1204-135）。交回：枝尖、diff --stat、三档原行、三判据原行、[SUMMARY]、load 起止、porcelain。

## task-717 [B] in_progress

- revision: 2
- ownerId: fdb3d860-bcd9-49ba-ab57-fc793cf66f92
- blockedBy: -
- writeScopes: -
- branch still present: -
- subject: release-0-3-0: the poison layer's four red shapes (GC handle, execution-order range, recursion limit, DOT control edge)

在 integration 尖 4571c5a6aba2 上，修 milestone 层在安静窗口复现出的 18 条 poison 红（另有 2 条 branch-arm 归 lane-ssa-residue、4 条浮点除零归随原则欠账车、1 条 gpu 归 lane-enter-shape）。

四组，按 stderr 首行分（不是我编的名字）：
A GC poison 5 条：「GC poison: a pointer to a Camel object was used after a safepoint moved the object」
   poison:compile.pass_call:cse_in_a_macro_body.{fvm,nvm}
   poison:compile.pass_call:inline_in_a_macro_body.{fvm,nvm}
   poison:consistency.attempt:attempt.lowest_index.prl
B 执行序区间 2 条：「Runtime graph '__root__' has a loop whose nodes are not one contiguous range in the execution order」（std::fvm / std::prl internal error）
   poison:compile.collections:edges.macro_opt_fvm
   poison:compile.collections:edges.simplify_prl
D 递归深度 7 条：「depth_across.cml:21:38: Maximum recursion depth (1000) exceeded」，名字说 fits 却三后端都在 1000 被拦
   poison:para.handoff:depth_across.fits.{fvm,nvm,prl}
   poison:para.handoff:depth_across.bytecode_only.fits.{fvm,nvm,prl}
   poison:para.handoff:depth_across.prl_off.fits
F DOT 前驱表缺 control: 边 4 条（verification exited 1，stderr 空）
   poison:para.exec_pred:{fault,linear,sync_block}.predecessors
   poison:linear.captured_writes:order_direct_user.graph

判据（每组各自）：
A：给出“哪个指针跨了哪个 safepoint”的定位（源文件:行/阶段名），修后同 5 条点名跑绿；
B：给出“哪几段执行序被 loop 拆开”的 DOT/序列读数，修后 2 条绿；
D：给出 1000 这个限值从哪来（配置/默认/宿主栈），并说明 fits 这族名字期望什么；修后 7 条绿；
F：给出缺的 control: 边是谁该产出（DOT 打印器还是验证器），修后 4 条绿。
每组都要有“改前/改后”两条点名读数（-Entry <名字>，-NoBuild 用现成 binary），不要跑 --changed 全集（D-1205-054）。
记录：树 62f5bf4b22dd 上的复现读数是 seat-merge-2 给的（run 20261205_203255_31904_l1fe）。

交回：每组的定位 + 改前/改后点名读数 + check-process-traces --range + porcelain。

## task-722 [C] pending

- revision: 1
- ownerId: -
- blockedBy: -
- writeScopes: -
- branch still present: -
- subject: cases-layout: op_record.uses_reach_the_record computes the checkout root one level short on the build host

晋级 136（`job 20261205-131857-cc803df0`，tree `cc803df06d17`）里的一条**真行为红**（不是 load 窗产物）：

`modules.op_record/op_record.uses_reach_the_record` → `expected exit 0, got exit 1`；stderr：
`Error: Cannot open file /home/zjwei/camel-work/test/cases/modules/stdlib/registry_all.cml`

实测：文件在 `/home/zjwei/camel-work/tree/test/cases/modules/stdlib/registry_all.cml`（存在，3192 B）⇒ **用例把 checkout 根算少了一层 `tree`**（构建机的工作树根是 `camel-work/<lane>`，安装树在 `<lane>/tree`）。

要做：找到该用例里算 checkout 根的那一行（`test/plans/feat/modules/op_record.plan.toml` 对应 case 或它的 `.py`/`.mjs` 驱动），改成**用本次跑给的安装/工作树路径**（`--camel`/`INSTALL` 或 `camel-remote` 传进来的那句），不要写死；同文件/同计划里若有同类“少一层 `tree`”的写法一并修（grep 该计划下所有 `camel-work/` 与 `out/latest` 字面量）。

边界：**只改路径的来源，不改断言、不改被跑的 .cml**；修完在构建机上点名跑这一条（`-Entry op_record.uses_reach_the_record`），报 `[PASS]` 原文；再跑同计划整份确认没连带红。

判据：该条在构建机上 PASS；`--list-cases` 逐名不变；`porcelain` 0；交回写“原来那一行 → 现在这一行”。

## task-723 [B] pending

- revision: 1
- ownerId: -
- blockedBy: -
- writeScopes: -
- branch still present: -
- subject: release-0-3-0: python_binding.boundary cannot import the camel module on the build host

晋级 136（`job 20261205-131857-cc803df0`，tree `cc803df06d17`）里的另一条**真行为红**（不是 load 窗产物）：

`feat.bindings.python/python_binding.boundary` → `expected exit 0, got exit 1`；stderr：`ModuleNotFoundError: No module named 'camel'`（`test/cases/bindings/python_boundary.py:34`）。

要做：判定这是**构建机上的安装/搜索路径问题**还是**该用例自身假设问题**：
1. 在构建机上核 `python -c "import camel"` 在该用例的运行环境下是否成立；`camel` 这个 python 包从哪来（`out/latest/...`？`PYTHONPATH`？`pip install -e`？），与 `test/tools/*.mjs` 里别的 python 用例（例如 `test/cases/modules/tiles/*.py`）怎么取路径的差别在哪；
2. 若别处有既成写法（`camel_arg`/`INSTALL`/自拷快照），**照那写法改**；
3. 若结论是“构建机上没有装这个包”，**不要**在用例里兜底成 skip——写成环境问题的读数，报给合并位/协调者。

边界：不改被跑的 `.py` 断言语义；不改 `python` 包本身的源码（除非缺陷就在那，那要另立卡）。

判据：给出“为什么找不到 `camel`”的读数（1–2 条命令原文）；修好后在构建机上点名跑该条报 `[PASS]`；若判为环境问题，交回写清“要装什么、装在哪、谁装”。

## task-724 [B] in_progress

- revision: 2
- ownerId: 65fffd01-67f0-4ffd-ba10-5f3e7d13b0a8
- blockedBy: -
- writeScopes: -
- branch still present: -
- subject: release-0-3-0: the CPU-margin check reports "not comparable" when the one-minute load is above 8

决策者 `D-1205-057` 批准。改 `test/tools/` 里的测试运行器（`run-tests.mjs` 及其按用例判定的模块）：**1 分钟负载 > 8 时，“低于 4 倍余量”（CPU-margin）不算 fail、也不算 pass，单列报成“不可比（负载 x.x）”；真超时照旧是 fail。**

背景：晋级 136 在 `[load] 15.58` 的窗口上出了 16 条 `used N ms of CPU against a M ms timeout, below the 4x margin`，全是编译重的 onnx/tiles 用例，属负载误报。

要做：
1. 读当前 CPU-margin 判定的位置（`used … against … below the 4x margin` 这句的产出点）与 timeout 判定的位置，把两件事分开：**真超时 → 仍 `[FAIL]`**；**只是余量不足且负载 > 8 → 新状态（例如 `[INC]` / `not comparable`）**，并从 `fail` 计数里移出，既不进 pass 也不进 fail，单独计数（`[SUMMARY]` 里新增一栏，例如 `not comparable: N`）。
2. 负载来源：1 分钟 `loadavg`（构建机 `/proc/loadavg`；测试里要能注入）。**判据只在负载 ≤ 8 的读数里生效**——负载读不到时按“不可比”处理还是按老判法？**默认老判法（fail）并打一行 WARNING 说明读不到负载**，写进交回。
3. `[SUMMARY]` 与 red 表的衔接：`not comparable` 的条目**不进 red 表**（它们要等下一次安静读数复核），但要在 `[SUMMARY]` 与日志里留名（名字+实测/预算两个数）。
4. 测试（这是判据）：`test/tools` 下加一条用例，**钉住两种负载下的判法**——注入 load 3.0 时一个 `used 2000 / timeout 8000` 的用例必须是 `[FAIL]`（余量不足、仍红）；注入 load 15.0 时同样输入必须是 `not comparable` 且不计 fail。另外钉一条：注入 load 15.0 时 `used 9000 / timeout 8000`（真超时）**仍是 `[FAIL]`**。

边界：不改既有 timeout 值、不改 4x 这个倍数、不改 `--tier`/选择逻辑；**不 `--no-verify`**；不为了测试方便把“负载”写死成常量。

判据：两条（或三条）新用例单独跑过（`node --test` 原文）；在构建机上点名跑一组含 onnx 的小计划，展示“负载 > 8 时那 16 条从 fail 移到 not comparable”的 before/after `[SUMMARY]` 两行；`scripts/guards.mjs` 不超基线；porcelain 0。

排期：现在起。若宿主忙，先用 `node --test` 与本地小计划验证判法，构建机读数等窗口。

## task-726 [B] in_progress

- revision: 2
- ownerId: a96769e6-25a8-4c8a-92b1-6056b742fc3f
- blockedBy: -
- writeScopes: -
- branch still present: -
- subject: release-0-3-0: copying a subgraph remaps its region ids into a region it makes in the target draft

决策者 `D-1205-060` 裁定：**区号是图内编号，和节点号一样，拷进另一张图必须一起重映射；被拷节点所在的 EACH/LOOP 区随它在目标图里新建。这不是语义取舍，是正确性。** 不做②（压平到外层会改语义）、不做③（丢掉正当内联）。

事实（`lane-ssa-residue` 的只读定位）：`draft.cpp:114 makeInitFromNode()` 的 `:124 init.region = node->header.region;` **逐字搬区号**，无任何克隆/映射；它是全树“拷一个节点”的唯一实现（8 处调用，其中 `draft.cpp:2458`、`:2480` 的 splice 循环把 body 拷进 caller）。症状：`GATE 462` 带 callee 的区号 140 落进 caller，`LOOP 458` 在 region 0 ⇒ `branch-arm invariant: LOOP 458 … reads GATE 462, which lies in the body of EACH 452 (region 140)`。

**做法（按“在产出处修”）**：
1. **公共实现只有一个**：拷贝节点、端口、区号三者一起走同一条路。若 `engine.cpp` 或别处有自己拷节点的写法，改成用这个公共实现；`makeInitFromNode` 是产出点，就在它这一层（或它的封装）做重映射，不在 8 个调用点各打补丁。
2. **重映射**：拷贝时维护 `srcRegion → dstRegion` 的映射；首次遇到某区 `r≠0` 时，在目标草稿里**新建对应的区**（父区链也要先建/递归建），再把新节点的 `.region` 写成 `dstRegion`。区 0 保持 0。
3. **区数与端口**：新建的区要带它该有的端口/成员语义（照 `draft.h` 关于 region 记录与成员关系的说明）；不要只写 id 不留记录。
4. **不越界**：不改 `control_regions.h` 的判据、不改 `branch_arms.cpp` 的 invariant 文案、不为让它绿放宽任何检查。

**判据（点名跑，逐条报原文）**：C 组 6 条（`stdlib.array_hof.inline_opt`、`stdlib.array_hof.macro_opt`、`attempt.library.inline_opt.{nvm,fvm,jit,prl}`）+ `block_body` + `rules.differential`；**它们必须在修前红、修后绿**（修前读数可用 136/135 的红表行）。另附：修后同一批用例的 `closure/committed` 那几栏（若 TEMP 仍在）不应变化——carry 与 region 是两件事。

**交回**：改了哪几处、区映射怎么建、8 处调用里哪几处真的会跨图（其余同图内拷贝应不新建区）、判据读数 before/after 原文、`porcelain` 0、`check-process-traces --range`。

## task-727 [C] in_progress

- revision: 2
- ownerId: b91f277b-dd5d-46fc-be53-447a63bf2822
- blockedBy: -
- writeScopes: -
- branch still present: -
- subject: release-0-3-0: the three corpus tools read one list and fail loudly when a corpus directory is gone

决策者 `D-1205-061` ②：三处量具残留**由他定：改，不等**。三处都是同一批迁移（`internal/exemplars/` → `test/exemplars/`）的漏改，现在**静默读到空**：

1. `scripts/diagnostics-catalog.mjs:1015` — `walk(path.join(root, 'internal', 'exemplars'), …)`，目录已不存在 ⇒ 静默 walk 到空。
2. `internal/tools/w6-bucket-count.ps1:62` — `-Corpus @('test/cases','benchmarks','examples','exemplars')`，仓根 `exemplars` 已不存在 ⇒ 少读一柜。
3. `test/tools/cppexec/census.sh:77` — `CORPORA=${CORPORA:-"test/cases benchmarks examples exemplars"}`，同上。

**做法（决策者原话三条）**：
- **指向迁移后的新位置**（`test/exemplars`）；
- **目录不存在时报错退出，不许静默读到空**——“这才是真缺陷”；
- **三个工具各写一份语料目录清单是第二份真相** ⇒ **收成仓库里一个清单文件**，三处都读它（你来定位置与格式：JSON 最省事，三个工具都能读；PS 用 `ConvertFrom-Json`，sh 用 `node` 或简单解析——**选 sh 侧不引入新依赖的读法**，例如 `node -e` 或让清单同时是“一行一个目录”的纯文本，二选一并说明理由）。

**判据（逐条要读数）**：
- 三处各自跑一次：**改前静默读到空 / 改后读到 `test/exemplars` 且条目数 > 0**（贴条目数）；
- **负控**：把清单里某一项目录临时改名/用一个不存在的目录跑一次 ⇒ **必须非零退出并点名那个目录**（三条各贴原文），**不许 OSError 吞掉、不许 `2>/dev/null`**；
- 清单文件是**唯一真相**：`grep -rn 'exemplars' scripts internal/tools test/tools/cppexec` 里除清单文件与注释外不应再有硬编码目录列表；
- `scripts/diagnostics-catalog.mjs` 若已有 `node --test` 用例，加一条钉“缺目录报错”（其余两个脚本不要求新测试，但负控读数必须有）；
- `node scripts/guards.mjs` 不超基线；不碰 `test/plans/**`、不动断言。

**边界**：只改这三处 + 新清单文件（+ mjs 的测试）；`census.sh` 与 `.ps1` 不改它们量什么，只改“目录从哪来、缺了怎么办”。

## task-728 [B] in_progress

- revision: 2
- ownerId: 41063ea3-7175-4141-a440-2fbd61586af2
- blockedBy: -
- writeScopes: -
- branch still present: -
- subject: transforms-skeleton: the four refusal carriers become one WalkStop and the sentence assembly one function

负责人 12-05 定（`D-1205-065` 原 `D-1205-029` ①）：0.3.0 目标是清遗留、理架构、集中重构。第一批“变换骨架”三车之一，互不依赖。

**活**：把四份拒绝载体收成一份 `WalkStop`（`src/kernel/.../reinterp_walk.h:53`）：
- `JvpGraph`（`jvp.h:55`）、`SplitGraph`（`split.h:196`）、`TransposeRefusal`（`transpose.h:239`）、`VmapGraph`（`vmap.h:64`）的 `refusedOrigin/refusedConstruct/refusedWhy` 字段收成一个 `WalkStop`；
- 五个 `*_operator.cpp` 里拼拒绝句子的代码收成一个函数，**含 `transpose_operator.cpp:321–334` 按 lookup 字符串分支的那段**（那是“按名字特例”，一并收进这个函数）。

**硬约束**：**报错句子字面一字不改**（被 `expect_stdout_contains` 钉着）。改完逐条比对受影响的报错文本与改动前逐字节相同。

**判据**：
- `node scripts/code-size.mjs` 的 transform skeleton 一行**前后对比**（贴两行）；
- 受影响计划点名读（`feat/transforms/*`、`feat/modules/autodiff*`、`feat/compile/{transforms,rulesets}`、`feat/modules/rules`）**不新增红**（按同尖基线逐名比）；
- 报错文本逐字节不变的证据（改前/改后各贴 3–5 条被 `expect_stdout_contains` 钉住的句子）；
- 只编译、按 `:11` 合并；porcelain 0。

**边界**：只做载体合一与拼句收拢，不动语义、不改断言的期望值、不动第 4 步（`ReinterpWalk` 公共遍历器与 `Loop/Bind/Func` 后补，等设计页）。

## task-731 [B] in_progress

- revision: 2
- ownerId: 6c6a265a-7ab7-4b87-81e6-ed36ec3bc25d
- blockedBy: -
- writeScopes: -
- branch still present: -
- subject: release-0-3-0: a step is inlined when the plan shows its caller has nothing else to run, and a new case proves a real fork

决策者 `D-1205-065`（原 `D-1205-032`）批了四件，全在这张卡：

**① 判法（选 (b)，且不是新的判断来源）**：负责人规则原话“**有空闲工作线程时，独立的工作才交出去成为任务**”（原则 3.6），“独立”就是判断：**调用者在需要这一步的结果之前，手里还有别的可跑的步**。有序算子（fold/foreach/reduce 的顺序步）每一步交出去后调用者立刻 join，它没有别的事可做 ⇒ **这一步不独立，就地跑**。**判断读执行计划本身**：在 offer 处看到达线程的下一个就绪步是不是**正在等这一步（join）**，是就内联；**这是计划里已有的依赖，不是按算子名或静态轻重的特例**。`ordered_operators_inline` 的陈述保留（`task_graphs=0`），按此实现。
**② `fork_counts` 不要指到 `ordered_operators_inline`**——按 ① 改完它会回到 `calls=0`。**新起一条最小用例**：两份真正独立的重活（两个互不依赖的调用、或无冲突的 each 轮次），worker 空闲时 **fork 计数非零**；**不许把断言弱化成“形状在”**。
**③ 记卡（认可）**：规则一变，量具与探针跟着改；卡名 **“量具对齐新规则”**，HotSpot 第二步那张并入（这条我记进事项 history，不占车道）。
**④ 等静窗重跑逐名比（认可）**——读数等宿主安静。

**判据**：① 的实现点在 offer 处（给出函数与行），并贴“下一个就绪步在等 join ⇒ 内联”那段判据原文；`ordered_operators_inline` 的 `task_graphs=0`、`calls=0` 两条读数；② 新用例的红/绿两读（改前红、改后绿）+ 它的 `[SUMMARY]`；受影响计划（`feat/para/*` 与 prl 相关 fast 层）不新增红；只编译合并、porcelain 0。

**边界**：不改原则文本；不按算子名加白名单；不为让 `fork_counts` 好看去改计数口径。

## task-732 [C] in_progress

- revision: 2
- ownerId: dfbfcd2e-73c8-459f-885c-294fb9627029
- blockedBy: -
- writeScopes: -
- branch still present: -
- subject: docs-cleanup: move the process pages out of docs and fix every reference

决策者 `D-1205-065`（原 `D-1205-037`）：0.3.0 的设计已在 `docs/design/release/` 从头重写（README 与 AGENTS.md 已写，随 fsh-dev 落地），**不涉及规范内容的过程件现在就清**。派一车 docs-cleanup：**只搬与删，不改任何规范正文**（原则、architecture 的 README 与 abstractions、各设计组 README 的内容都不动）。

**① 移到 `internal/archive/docs/`（保持相对路径）**：
`docs/design/architecture/{layout-map,layout-ownership,plan-layering,refactor-plan}.cn.md`（**`layout-map` 是 `scripts/layout-move.mjs` 的输入——搬家若已做完，脚本一并删；没做完先报我**）；`arrays-memory/plan`；`gpu/{plan,plan-modules,perf-report}`；`effects/{plan,liveness-fills}`；`graph-store/{plan,plan-roundtrip}`；`io-concurrency-streams/plan`；`rewrite/{plan-verification,rule-inventory}`；`program-transforms/{m6-combination-numbers,route5-one-derivative-census,vjp-parity-baseline}`；`showcase/README`；`testing/{ratio-gate-experiment,stable-performance-metrics}`；`training/implementation`；`docs/technical/` 的 53、54、55、56、59、60、62 号与 `ddpm-primitives`；`docs/performance/` 整个；`docs/roadmap.cn.md`（与 `internal/ROADMAP.md` 只留一份，**留 internal 的**，内容取两者现行部分）；`docs/reading-discipline.cn.md` 移到 `internal/collab/`。

**② 删**：`docs/technical/nn-autograd.md`（指路条）；`docs/tutorial/tutorial.cn.md` 与 `tutorial.en.md`（旧 16 章，分章教程已取代——**先 grep 引用**，README 与 tutorial 索引里的链接改指分章）；`docs/handover/` 若还有残留目录壳一并去掉。

**③ 跟着改**：`scripts/hooks/check-process-traces.mjs` 里对 `docs/design/*/plan` 等的豁免、`check-references` 与 `check-doc-snippets` 里已不存在的 `docs/reviews`、`check-doc-links` 的 technical 索引与入口、**所有引用被搬文件的路径**（docs、`src` 注释、test、scripts；`grep` 全仓）。

**验收**：`node scripts/check-doc-links.mjs`（含 `--technical-index`）与 `check-references` 绿、钩子不报痕迹、`porcelain` 0、**只编译合并**。估约 45 个文件、约 1.4 万行移出 docs。

**边界**：**不改任何规范正文**；`docs/` 是协调者单写者——你在自己的 worktree 上做、提交在 `docsgen/docs-cleanup` 枝交回，由协调者合；搬家逐条在交回里列“旧路径 → 新路径”。

## task-733 [B] in_progress

- revision: 2
- ownerId: d161bc59-f353-41de-a201-dbc17a8429c7
- blockedBy: -
- writeScopes: -
- branch still present: -
- subject: slow-cases: split differential and promote, and let host_tokens wait on events

决策者 `D-1205-065`（原 `D-1205-063`）：`slow-cases` 三份方案**全批**，派车道实施。方案原文在 `D:\Temp\slow1205\plans.md`（`lane-witness` 写，17,981 B）。**三处各带“拆前拆后条目一一对上”的证据**。

**① `backend_differential.tree` 按计划目录拆两条 + `--plans`**：按 `feat/compile`+`feat/opt`+`feat/mm`+`stress/mm`+`feat/probe`+`feat/trans` 与其余切（1,961 / 1,867 program）；`backend-differential.mjs` 加 `--plans <prefix[,prefix]>`（约 10 行，过滤点紧挨现有 `--only`，按“第一个声明块”归属，保证 3,828 总数不变）；每条 `--jobs 6` + 计划 `cores = 12`；`timeout_ms` **不动**。证据：两条 `--list` 拼起来与今天逐行相同、计数相加 = 3,828 / 2,763、`--report` 路径不能同名（`check-load-class` 会拒）。
**② `selfchecks.promote` 按段拆四条 + TRACE 进计划 `envs`**：按现有 `// ----` 段落分 worker/start（31 条）、compare（22）、publish（23）、cancel/lock（6）；`promote.test.mjs` 加 `--sections` + 4 处守卫（约 30 行）；**`CAMEL_SELFCHECK_TRACE=1` 写进该计划的 `envs`，不落 runner**（落 runner 会连带 merge-batch）。
**③ `selfchecks.host_tokens` 真时钟换事件、断言一条不动**：21e 五处 `read -t 20`→`-t 3`、`sleep 1/1.5/1`→轮询 `$root/served`；23 `sleep 3`→轮询已有 errf；24 `ST_HOLD=2`→`gate=3`；14 barrier 轮询 100→20；18/18a `sleep 4`→`sleep 1.5`；21d `sleep 5`→`wait $srv_pid`。
**③ 的前置**：`host_tokens` 现在有 **6 条红**（serve/lease/grow 一族，两处复现、与“宿主同时有两个 serve”同时出现）——**先读出失败原文与共同点、能看出原因就直接修；③ 在它绿了之后再合**。

**判据**：三处各自的“条目一一对上”证据（① 两条 `--list` 拼接、② 四条 section 的 check 名并集与今天相同、③ 改前改后 `[SUMMARY]` 的 `checks`/`failed` 不变）；两处新墙钟读数（静窗）与旧值对比；`plan-inventory`/`check-plan-fields` 不增 finding；`guards` 不超基线；porcelain 0。

**边界**：不放松任何断言、不改 tier、不挪层、不改 15 分钟上限；`test/tools` 与计划属元层但**本卡已获决策者批准**，改动面就上面三处。

## task-736 [C] in_progress

- revision: 3
- ownerId: 41063ea3-7175-4141-a440-2fbd61586af2
- blockedBy: -
- writeScopes: -
- branch still present: -
- subject: resource-param-identity: the two remaining index-keyed parameter identities in builder.cpp

事项 `resource-param-identity`，第一步。`D-1205-065` 裁 **B**：**一个参数的 identity 是 (参数序号, 类, 名) 三元组**，记录侧与检查侧同一套——同一三元组并 mode，不同三元组各记一条；签名与类型打印带上类；`uses` 里同一形参写两次，同三元组并 mode、不同三元组报声明错误。

**前提已更新（2026-12-06 02:10）**：卡上原先写“4 处按序号 `Unknown` 兜底”**撤回**——那是早期探针“9 处改动面”的转述、未在尖上核过。`0a729100f7`（"`A var parameter carries the place and what its cell holds`"，经 `6a7f58f0a8` 并入 `ca993c453e`）**已经**把 `uniteReach`/`addParamUse` 的合并键做成三元组、把打印带上类，并落了 `var_handle_identity` 三条计划 —— 即 `C-1204-105` 的复现与判据**已在 integration**。全仓 `git grep 'ResourceClass::Unknown'` 的 19 处逐行核对后，**只剩 2 处**按序号判形参身份，都在 `src/compile/src/gct/builder.cpp`：
- `:1354-1361` 声明侧 `uses` 第二次出现按 index 判、命中即 `continue` ⇒ 写被静默丢掉、mode 不并；
- `:1429-1441` 补 `(Variable,"")` 时按 index 判 ⇒ 被 clause 点名的 `var` 句柄形参把 `(Variable,"")` 挤掉 ⇒ **声明只说 handle、量体说两类**（`0a729100f7` 修的是调用者那一半，被调用者自己的声明没动）。

**顺序**：① 先贴**尖上两条新用例的红**（原文）；② 改这 2 处（合并键三元组、同三元组并 mode、不同三元组报声明错误、不静默丢）；③ 同一命令贴绿；④ 六条 `min_var*` 探针用例随后收进仓库。

**判据**：
- 两条新用例：① `as_handle` 自己的声明签名同时含 `uses var c variable` 与 `c handle state::Ref`（尖上现在只有 handle）；② `uses r, var r` 同形参两写的签名是 `var`/rmw 而非 `read`（尖上现在是 `read`）——**改前红、改后绿各贴原文**；
- 2 处改动逐处列（文件:行 + 改了什么）；`git grep` 显示**没有第 3、4 处**（写明这 2 处是全部）；
- 两个同号不同类的形参在打印上分得开（贴签名行原文）；
- `check-plan-fields` findings=0、`guards` 不超基线、`coverage-table --check` 绿、`porcelain 0`；
- **不改既有期望值**；不跑 `-AsMerge`。

**边界**：不做第二步 `C-1204-106`；不改设计原则文本；不引入第四种记录形状；若某处按 B 改会改变既有输出文本、且被 `expect_stdout_contains` 钉着，先报我。

## task-737 [B] in_progress

- revision: 2
- ownerId: 3926ebe5-27c0-43df-9470-8154ae37e9b0
- blockedBy: -
- writeScopes: -
- branch still present: -
- subject: release-0-3-0: the helper graph is a pass-local fact and a premise of the graph, not a flag on it (tail_loop, D-1205-073)

`task-730` 的第四处（`src/stdlib/std/opt/tail_loop.cpp:282-306` 用名字前缀 `inlined_of_` 认出“本遍自己造的辅助图”）。**决策者 `D-1205-073` 驳回“加一位 pass 辅助图标志”**：那记的是“这张图是谁造的”，正是设计原则 9.1 说图上不该有的来历记录（遍的前提只能是图的性质），也是内核加字段。**位 1 继续空着。**

**做法（两条都要）**：
① **遍的内存**：同一次遍里造出的辅助图，由遍自己在**本次运行的局部状态**里记一个集合，处理时跳过它们——不进图、不加字段、不复制到派生身份；
② **让前提成为图的性质**：`inlinedHelpersOf` 的前提应写成它真正要的东西——“**分支臂里还有可内联的调用**”；它的产物**不再有这个性质**，于是以后的运行遇到它**自然什么也不做**，不需要按名字认出它。
③ **删掉名字前缀那一处**（`git grep inlined_of_` 应只剩注释里说明“为什么不再需要”的那一行，或为 0）。

**判据**：
- 新用例“**对同一程序跑两遍等于跑一遍**”：同一输入 + 同一遍跑两次，结果与跑一次**逐字节相同**（stdout 或 GIR 规范化后的文本）；**改前红**（第二遍会重复内联/改变结果或报错），**改后绿**，两次判词原文都贴；
- 点名跑本遍相关计划（`feat/compile/transforms` + `feat/compile/rulesets` + `feat/transforms/nested`），352 条改前/改后逐名同数（唯一红仍是 136 表已知的 `vjp_api.the_transpose_import_is_load_bearing`）；
- `BUILD_EXIT=0`；`check-edge-kind-layer` 不超基线；`guards` 不超基线；`porcelain 0`；
- `git grep -n 'inlined_of_'` 的原文的前后对比。

**边界**：不新增 `GCGraphFlag` 位、不加内核字段、不改 `graph.h` 的那条注释；不借机改别的遍。

## task-738 [C] in_progress

- revision: 2
- ownerId: fdb3d860-bcd9-49ba-ab57-fc793cf66f92
- blockedBy: -
- writeScopes: -
- branch still present: -
- subject: tools: regenerate ast_hashes from this tree's parser (3 stale + 8 missing exemplar records)

决策者 `D-1205-074` ② 认可：`ast_hashes` 记录在尖上已陈旧——**3 条不符**（`benchmarks/rq2/hotspot/hotspot.cml` 记录 `b9d2d938fdba7e59` 现 `8a10bda254d18f32`；`test/cases/modules/autodiff/grad_first_with_parameter.cml` `116b08f68cf7939f` → `20f233d346d6059a`；`test/cases/modules/graph_function/outline.cml` `787e323be4f6bd70` → `bd058a2e30be0cc5`）**+ 8 条缺失**（`test/exemplars/01…08` 的 `program.cml`，记录里整目录没有行）。

**做法**：在现尖上用**本树的解析器**一次重生成（宿主 `-UpdateAstHashes -AstOnly`，wide），把 3 条不符改成实算值、8 条 exemplars 补进记录；**只动 `test/plans/feat/parse/golden/ast_hashes.txt`**，一行不改别的。

**判据**：
- `-Check ast-hashes`（wide）**前后原文**：改前报 3 mismatch + 8 missing；改后 **0**；
- `test/plans/feat/parse/golden/ast_hashes.txt` 的 `git diff --stat`（应只有该文件，行数 = 3 改 + 8 增）；
- 重生成用的一次命令与宿主原文（含 `[SUMMARY]` 若有）；
- `porcelain 0`；`git grep -n 'ast_hashes' scripts test/tools` 不变（不改读取逻辑）。

**说明写法**：提交说明写“**重生成**（regenerate），不是手改数值”——写清 3 条是记录没跟上源、8 条是记录从来没有，并说明用本树解析器一次算出。**不加豁免、不改检查器。**

## task-739 [C] in_progress

- revision: 2
- ownerId: 65fffd01-67f0-4ffd-ba10-5f3e7d13b0a8
- blockedBy: -
- writeScopes: -
- branch still present: -
- subject: tools: internal size guards become fixed caps (85000 lines, 300 files), not a ratchet baseline

决策者 `D-1205-076`：`check-internal-lines`/`check-internal-files` 从“**只降的基线、越界就重测**”改成“**固定上限**”——**不排除记录页**（`internal/` 当初涨到 112 万行正是 history/backlog/报告这些只增的记录堆出来的，排除就等于把闸开回去）。

**要做（一笔提交）**：
① `scripts/guards-baseline.json`：`check-internal-lines` 上限 **85000**（今晚实测 79699，约 7% 余量）、`check-internal-files` 上限 **300**（今晚 243）；
② `scripts/guards.mjs` 的判法从“高于基线”改成“**超过上限**”：读数 ≤ 上限即通过；超过则拒绝并打印“超了多少、到上限时要按留存规则清理（`internal/collab/dead-tree-criteria.md`）”，**不再提供“把基线抬到读数”的路径**；
③ 其余 guard（`check-edge-kind-layer` 等）**保持原判法不变**（它们不是只增的记录面）；
④ 说明里写清：晚近两次 +28、+67 都在上限内、按实测收，**以后不再逐次改基线**；到 85000 时做的是清理（`backlog.md` 完成满 7 天删、已完成事项的 `history.md` 移归档仓库只留指针、按日期的报告满 14 天删），不是上调。

**判据**：
- 在尖上跑 `node scripts/guards.mjs --enforce` → rc=0，原文显示“**上限**”而不是“基线”（贴读数行）；
- 反例：临时把上限调低到 70000（或用手工读数文件）跑一次，必须 rc=1 且打印超出的数与“按留存规则清理”的提示，贴原文，**测完还原**；
- `node scripts/check-internal-size.mjs` 输出与 guard 读数一致（`243 files / 79699 lines` 口径）；
- 只动这两个脚本（+ 必要时 `internal/collab` 里对“基线”的措辞一处），`porcelain 0`；不碰 `dead-tree-criteria.md` 的规则本身。

**边界**：不改其它 guard 的判法、不改 `camel-remote.ps1`、不动 `internal/` 的记录页。

## task-742 [B] in_progress

- revision: 2
- ownerId: b91f277b-dd5d-46fc-be53-447a63bf2822
- blockedBy: -
- writeScopes: -
- branch still present: -
- subject: release-0-3-0: install takes its files from the commit it installs, and checks their bytes

Branch `lane/release-0-3-0-install-taker` from `e3a63dd335c6`. This is one lane's work over two decisions (the three-line fix, then the rest).

One: the three-line fix.
1. install takes the checkout's taker: `taker="$(dirname "$SELF")/host-tokens.sh"` (keep its existing `[ -f "$taker" ] || die`); `taker_path()` stays for the run path only.
2. install's end adds a criterion: the third column of `bin/camel-run.sha` must equal the sha256 of the checkout's `internal/tools/host/host-tokens.sh`; if not, die printing both lines.
3. a test case: checkout taker differs from installed ⇒ `replaced 1 file(s)` and the third column is the checkout taker's sha. This case must be red on the old code.

Two: the rest.
4. install first fetches the commit it is about to install into the host mirror; if the fetch fails, install fails. Files are then taken from that commit (not from the working tree) and their bytes are verified against `git show <commit>:<path>`.
5. `version_check` recomputes the installed file's sha256 and compares it with the file at the recorded commit; it never trusts the sha copied into the record.
6. The running serve's version joins `version_check`: if it differs from the installed file, say so; install's end restarts the serve when no holder has tickets, otherwise prints one line that the serve is still the old version and waits for an idle window.
7. A test for the fetch rule: with the host mirror deliberately stopped at an older commit, install must fail, not silently install an old file.

Acceptance, run locally against a temporary `INSTALL_DIR`/`HOME` where possible (record what was created): install A, change the checkout's taker to B, install again ⇒ `replaced 1 file(s)`, third column B's sha; the same experiment on the old code prints `unchanged` and keeps A; install with the mirror pinned to an older commit fails with the fetch message; a serve left at the old version gets either a restart or the stated line.

Not allowed: hand-editing the host's `~/camel-work/bin/`, hand-running `update-ref` to align the mirror, adding switches that skip the checks.

Handback: `diff --stat`, the readings above (red on old code, green on new, plus the two negative probes), the tool's `node --test`, `check-process-traces`, porcelain 0.

## task-743 [B] in_progress

- revision: 2
- ownerId: fbbd5ca3-067e-414c-96c5-d5283f870f88
- blockedBy: -
- writeScopes: -
- branch still present: -
- subject: release-0-3-0: merge the pool-capacity fix from the host's cores

Merge `lane/host-tokens-pool-cores @ 60a128bdc285` (base `e3a63dd335c6`) into integration: `git checkout -B seat/b62 origin/integration`, `git merge --no-ff 60a128bdc285`, compile once, run the static checks, push, report the new tip.

Batch note: the host pool's capacity comes from the host's core count (`nproc-2`) instead of the pool's own record; `inodes.size` is the pool's record, not the authority. Readings from a scratch pool on a 28-core host: empty pool `show` ⇒ `size=26`, `lock_files=26`, `inodes.size=26`; a second `show` still 26; `camel-run status` without `CAMEL_TOKENS` ⇒ `size=26`, with `CAMEL_TOKENS=4` ⇒ `size=4`; `bash -n` passes both files. Semantic change: the older pool criterion changes from "the stale lock files go away" to "the pool has the size its host implies" (30 files at size 30); the decision-maker has this recorded.

A second branch, `lane/release-0-3-0-install-taker`, will also touch `camel-run.sh` (its install, version_check and serve-version paths) — different hunks; when it lands, keep both sides.

## task-744 [C] in_progress

- revision: 2
- ownerId: 9a270fbb-cd10-42c7-8ea3-b5428fb8cf59
- blockedBy: -
- writeScopes: -
- branch still present: -
- subject: release-0-3-0: the ledger guard goes back to the fast layer, and its baseline tells the truth

Branch `lane/release-0-3-0-ledger-guard-fast` from the current integration tip. Three parts, the decision-maker's ruling on `C-1204-202`.

One: `runtime.graph_draft_ledger.never_rises` goes back to the fast layer — undo the `tier = "slow"` that `19c65dd11e` gave that entry (only that one). Criterion: `test/tools/plan-kinds.mjs` reads it as fast, and `--tier fast` naming it really runs it (paste the verdict line and `[SUMMARY]`).

Two: record the 12 direct `GraphDraft` references into `baseline.json` at their real count, not as zero — nine files, twelve places, each row saying which step introduced it and why the direct connection is there (no dates and no dispatch ids in the baseline comments or the commit message). Criterion: the entry reads `12 entered, 0 left` and passes; paste the before and after lines.

Three: list every other guard-type entry that `19c65dd11e` moved from fast to slow — criterion: the name carries `never_rises`/`ledger`/`guard`/`ratchet`, or the entry only reads sources and never runs a program — and move those back to fast too. The list goes to the decision-maker: name, the layer it sits in now, why it counts as a guard, and its verdict once it runs again.

Not in scope: removing the 12 direct connections (that waits for the third stage, after the graph-editing design; doing it now means changing it twice when the editing interface arrives); changing any other entry's layer.

Handback: `diff --stat`, the three readings above verbatim, `coverage-table --check` identical, `check-process-traces` exit 0, porcelain 0.

## task-745 [C] in_progress

- revision: 2
- ownerId: d161bc59-f353-41de-a201-dbc17a8429c7
- blockedBy: -
- writeScopes: test/tools, test/plans, scripts, test/selection
- branch still present: lane/release-0-3-0-test-tiers-thin
- subject: release-0-3-0: one build field, no flaky, one performance verdict

Branch `lane/release-0-3-0-test-tiers-thin`, one commit per step, in this order. The decision-maker's ruling on the `testing/` audit family.

Step 20 — delete `flaky`. No plan uses it. Remove the field, its parsing, and the rerun logic it drives. Criterion: `git grep -n flaky -- src test scripts docs` returns no mechanism (a mention in prose that is not a field is fine, but `test/plans` must have none), and the fast layer's red/green is identical to before.

Step 19 — cancel the debug tier. The four parallel build fields `tier` / `debug_tier` / `profile_build` / `build` become one: `build`. A debug build is selected the way the release build is — by target and layer, not by a marker. Move the two plans under `test/plans/debug/` back into ordinary plans; an entry that needs the debug build says `build = ["debug"]`. Criterion: `git grep -n 'debug_tier\|profile_build'` zero outside history; `test/plans/debug/` empty or gone; the fourteen plans that used to be reachable only in the debug layer still run under the layer that now names them, and the fast layer's红绿与改前一致.

Step 28 — keep one performance verdict: the ratio gate (a case's time divided by a fixed native reference time measured on the same machine). Delete `perf-gate.mjs`'s median-versus-baseline and the plan field `cpu_budget_ms`. `test/selection/perf-ratios.json` is generated by the first run on the build host through `camel-remote`, and the handback reports the hostname it was measured on; from then on a ratio may only go down. Criterion: `git grep -n 'cpu_budget_ms'` zero; `perf-gate.mjs` no longer reads `test/perf-baseline.json`; the new lens is demonstrated on at least two cases that pass and one that is made to fail by an artificial slowdown.

Handback: `diff --stat` per commit, the three criteria readings verbatim, the fast layer before and after (same entries, same verdicts), `coverage-table --check` identical, `plan-kinds` consistent, `check-process-traces` exit 0, porcelain 0.

## task-746 [C] in_progress

- revision: 2
- ownerId: f0a1ecde-d416-4b89-a7fe-ea6dbb579619
- blockedBy: -
- writeScopes: -
- branch still present: -
- subject: release-0-3-0: who is spending the CPU the ticket count does not see

Read-only measurement on the build host, through `internal/tools/camel-remote.ps1`. No repository writes; the script may live in a temp directory and must be recorded.

Goal: account for CPU that the per-core ticket accounting does not see. After the pool became "one ticket per core (nproc-2)", the host still reaches load 73 against 32 cores.

Measure, in ONE 30-second window, and report:
1. The broker's holders list (`camel-run status` / the broker's holders output; report the exact command and its verbatim output).
2. For each holder: its ticket count, and the **whole process tree's** CPU: sum of user+system time over all descendants (walk ppid, or the run's session/process group), read from `/proc/<pid>/stat` twice 30 s apart, divided by the 30 s elapsed and expressed in cores (percent/100). Report a table: holder run id, tickets, measured cores, ratio.
3. Processes **not** holding a ticket that consume CPU in that window: build jobs (`cmake`/`ninja`/`c++`), anything under a lease, and anything else above 5% of one core. Give pid, ppid, command line (truncated), measured cores, and which tree/run it belongs to.
4. Hostname, `nproc`, load at start and end of the window, and the number of `run-tests.mjs` processes.

Then explain the top three over-ticket items with evidence from the data (not guesses): e.g. a prl case running its own worker threads beyond the job width; a build launched with `-j` that the accounting does not count; a run whose `run.sh` snapshot predates the current accounting.

Handback: the command used, hostname, the three tables/verbatim outputs, and the top-three explanation. Do not change or restart anything; do not kill processes.

## task-747 [C] in_progress

- revision: 2
- ownerId: 65fffd01-67f0-4ffd-ba10-5f3e7d13b0a8
- blockedBy: -
- writeScopes: internal/tools/host/camel-run.sh, internal/tools/host-tokens.sh
- branch still present: -
- subject: release-0-3-0: a run without a lease is refused, and the pool shrinks to the cores actually free

Decision-maker's ruling, implemented in the host tooling (`internal/tools/host/camel-run.sh`, `internal/tools/host-tokens.sh`) and proven on the build host through `internal/tools/camel-remote.ps1`.

1. Refuse runs that hold no lease. `camel-run` must refuse a run that has not joined a lease, and print ONE line saying: which tree, which client version (its sha or md5), and how to align (the exact command or flag that would have joined a lease). Old trees are then stopped by this rule instead of being chased one by one.

2. Capacity is computed at each ticket issuance:
   `available = nproc - 2 - max(0, load1 - poolInUse)`
   floored at 8 cores, capped at `nproc - 2`. It affects only newly issued tickets and never revokes one already issued. Every computation goes to the issuance log, so a reading can show the capacity at that moment.

3. Do not try to reconcile the ~5.8-core gap between ticket accounting and sampling; that is sampling tail.

Probes on the build host via `camel-remote`, reporting hostname:
- (a) fabricate a run that does not join a lease: it must be refused, and the one-line reason must name the tree, the client version and the alignment command (paste the line verbatim and the exit code).
- (b) simulate external load with a CPU burner outside the pool, and show the computed capacity shrinking against the same nproc and poolInUse; paste the issuance-log lines for the quiet and the loaded case with the arithmetic.
- (c) control: a run that DOES join a lease still runs, and its ticket count matches its width.

Constraints: the guest host's other users' processes (sidekiq, someone's train.py, a qemu VM) must not be disturbed; the burner must be stopped after the probe and its pid recorded; nothing is deleted. Every host reading states hostname, nproc, load, and the installed tool's sha.

Handback: diff --stat, the changed files, probe transcripts verbatim, issuance-log excerpts with the arithmetic, and the install step needed (bytes come from the commit; version_check recomputes the installed file's sha).

## task-749 [C] in_progress

- revision: 2
- ownerId: 41063ea3-7175-4141-a440-2fbd61586af2
- blockedBy: -
- writeScopes: -
- branch still present: -
- subject: resource-param-identity：身份按（形参号、类、名）三元组落地（D-1205-065 B，重派已删的 task-718）

重派（原 `task-718` 已被删除，裁决未落地）。依据 `D-1205-065` 末段裁 B：身份一律按（形参号、类、名）三元组，记录侧与检查侧同一套——同一三元组并 mode，不同三元组各记一条（探针已证同一形参确有两种：var 绑定本身与它指向的 Ref）；按 index 合并成 Unknown 的三处与运行期那处都改；签名与类型打印带上类；uses 里同一形参写两次，同三元组并 mode、不同三元组报声明错误。

先读 internal/work/resource-param-identity/history.md 里已有的 11 项改面清单与探针结论，逐项落地。

判据：11 项逐条"改前/改后"代码位置与一行说明；三条三元组读数（①同一形参两种各记一条、mode 各自正确；②两个同号不同类形参打印上分得开，贴签名行原文；③uses 同形参两次同三元组并 mode、不同三元组报声明错误）；受影响计划（feat/parse/*、feat/consistency/*、feat/trans/* 涉及资源/形参的）按同尖基线逐名比不新增红；-AsMerge 枝面读数（fast,slow）；porcelain 0。

边界：不改设计原则文本；不引入第四种记录形状；index 那四处不许留"合并成 Unknown"的兜底；若某处会改变既有输出文本，先报 Lead 再动。

## task-750 [C] in_progress

- revision: 3
- ownerId: 38d13dae-687c-4548-a80f-842cec985a92
- blockedBy: -
- writeScopes: internal/tools
- branch still present: -
- subject: release-0-3-0 push-retry：换底到尖 + 重试行为的测试 + 宿主 ps1 自检（D-1206-38；run.sh 形状测试归 task-752）

`D-1206-38`：`push-retry` 合，但合前要换到现尖、宿主上跑一次 ps1 自检并回报 hostname。

**范围收窄（`D-1206-42` ②）**：「生成的 run.sh 长什么样」那条测试归 `lane-block-hash`（它与生成器"注释拆行"缺陷一起修、一起验），本卡**不再**写那条测试，避免第二份真相；若已写，交回里说明并移交，不推。

做（cwd 用 `D:\Projects\Camel-wt\shape-guard`）：
① `git fetch`；② `git switch lane/release-0-3-0-push-retry`（`23f7bd66bb`，1 笔 `internal/tools/camel-remote.ps1` +36/−11）→ `git rebase origin/integration`（落后 115 笔）；
③ **重试行为**的测试：推送失败一次再试一次；第二次失败时报"是推送本身失败"；不动判据、参数、选择规则；
④ 宿主自检经 `camel-remote`，贴 `hostname` 与原文；
⑤ 交回：rebase 后 sha、`git diff --stat origin/integration..HEAD`、测试 `N checks, 0 failed` 原文、宿主 `hostname` + 自检原文、porcelain 0；做完切回原枝。

边界：只改 `internal/tools/camel-remote.ps1` 与同目录测试。

## task-752 [C] in_progress

- revision: 3
- ownerId: b91f277b-dd5d-46fc-be53-447a63bf2822
- blockedBy: -
- writeScopes: internal/tools
- branch still present: -
- subject: release-0-3-0 读数比字节 + run.sh 注释不拆 + 无票专用退出码（D-1206-41/42/43）

`D-1206-41`（急件）：`camel-run.sh` 读数时的核对改成**比字节**——重算已装文件的 `sha256`，与 install 记录里的 `sha256` 比；不再要求读数树读得到 install 记录的那个提交。install 时对着提交核字节、核过才写记录；之后每趟读数只信"已装字节 = 记录"。

**已完成并在换底后的尖上验过**：`dde25ad65e`（父 `b77375d315`，仅 `internal/tools/host/camel-run.sh` +45/−49），`selftest: 12 checks, 0 failed`，`camel-run.sh` md5 `d71f5ed652f814c864ecc8fd0ff0b13e`。

**追加（`D-1206-42` 后半）**：`run.sh` 生成器把注释拆行（`$(nproc)` 被拆成行首 `proc` ⇒ `proc: command not found`）：修生成器让注释整行不拆；**"生成的 run.sh 长什么样"的测试归这条车道**，测试里加一条"注释含 `$(nproc)`/`${...}`/反引号时生成结果仍是注释"；另起一笔，只动生成器与测试。

**追加（`D-1206-43`）**：要票（`tokensWanted > 0`）却在等待期内一张没拿到 ⇒ **专用的非 0 退出码**（与"用例红"不同，调用者能分清"没跑"与"跑了失败"）；读数头写一行"未运行：等待 N 秒未得票"，并带当时 `pool size/inUse/free`、`load` 与可用核；**不写 `summary.json`**，不让 `camel-remote` 当成"跑了但没回传"。

**合并与验证顺序**：合并位先合 `dde25ad65e` → install → 立刻通知本车道做四项验证：① 落后树 `/home/zjwei/camel-work/tree` 起 run 贴读数头；② 三条 `prl_handoff_functional` 点名重跑贴 `[SUMMARY]`；③ `/tmp` 副本上的字节反例（不碰安装位）；④ install 前后两行 `sha256`。**再加**：⑤ 把池占满后起一趟，必须得到 `D-1206-43` 那个退出码与那一行（探针）。

## task-753 [C] in_progress

- revision: 2
- ownerId: f0a1ecde-d416-4b89-a7fe-ea6dbb579619
- blockedBy: -
- writeScopes: scripts/promotion-record.mjs, test/tools/promotion-record.test.mjs
- branch still present: lane/release-0-3-0-refusal-reason
- subject: release-0-3-0: promotion-record 拒绝原因机读化（D-1206-88①）

D-1206-88 ①。`scripts/promotion-record.mjs` 每类拒绝输出机读原因字段（如 reason:"new-reds-unattributed" 带计数），人读句子自由；`test/tools/promotion-record.test.mjs` 改成断言 status + reason、不再比字面句子，并加“换人读文案仍绿”的夹具；全树列出同类“拿 stdout 子串当判据”的工具测试清单（本批只改这一处）。枝 lane/release-0-3-0-refusal-reason 自当前尖起。判据：promotion-record.test 10/0；新夹具绿；promotion-9 仍被拒且带 reason；check-process-traces 干净；rev-list=1。工作树 D:\Projects\Camel-wt\println-void。

## task-754 [C] in_progress

- revision: 3
- ownerId: b91f277b-dd5d-46fc-be53-447a63bf2822
- blockedBy: -
- writeScopes: scripts/lib/read-record.mjs, internal/tools/camel-remote.ps1
- branch still present: lane/release-0-3-0-record-one-producer
- subject: release-0-3-0: 记录单一产出处，gpu 行进读数（D-1206-88②）

D-1206-88 ②。pump 把 gpu 观测行写进读数 summary.json（宿主侧 internal/tools/camel-remote.ps1）；记录一律由 scripts/lib/read-record.mjs 从读数产出；hook 合成路径改成调用 read-record、删掉自合成。判据：同一份含 6 条按用例 gpu 行的读数经两条路产出逐字段相同记录；promote.test 与 promotion-record.test 全绿；三种夹具（无/6/7 行）的 first_read_reds 与 new_reds 与已交回结果一致；rev-list≤2；camel-remote.ps1 推后立刻在构建机 install 并贴读数。枝 lane/release-0-3-0-record-one-producer 自当前尖起。

写作用域只限 scripts/lib/read-record.mjs 与 internal/tools/camel-remote.ps1；scripts/promotion-record.mjs 归 task-753（lane-misc）写，本任务只在 hook 路径里调用它。


## 已收口事项的存档

`internal/work/` 下这两个目录已删，两个文件的内容收进这一节：一项一节，节首是 `item.toml` 的原文，
随后是 `history.md` 的末条。`history.md` 的其余条目随目录一起删去，仓库里删前的那一版仍可查。

### opt-impl-bodies

```toml
title = "std::opt 交回的程序不带 #impl 体，按需展开在优化之后拿不到体（优先级高）"
owner = "coordinator"
stage = "已完成"
since = "2026-12-04T20:57+08:00"
branches = ["lane/opt-impl-bodies-impl-body-effects", "lane/release-0-3-0-opt-impl-bodies"]
criteria = ["判据一（复现，现尖已取到）：`std::opt test::impl` → `IMPL bodies 0`、`IMPL graph` 只剩 4 行（`__g_87__`/`__g_88__`/`__g_89__`/`__root__`），19 张被丢、四条 `body=yes`（`add`、`str::index_of`、`str::repeat`、`str::split`）全在其中；对照 `test::impl` 与 `std::macro test::impl` 都是 `IMPL bodies 4` + 23 行图（`held graphs 19` 那条旧读数在现尖复现不出来、作废）", "判据二（修点）：`std::opt` 交回程序时保留程序持有的 `#impl` 体，与 SUP-1 收回同一条“持有者”规则（`what the program holds is not this commit's to take`）；修饰读数 = `std::opt test::impl` 的 `IMPL bodies` 不为 0、四条 `body=yes` 图回来、交回的程序仍合法（不引入新红）", "判据三（边界，现尖红、修后必须绿）：`std::macro std::opt test::impl` **要过边界检查且 `IMPL bodies 4`**（现尖是 `error[RuntimeDiag::PassBoundaryResources]: Pass 'std::opt' changed the ambient resources … before console (write), fs (read), after console (write)`）；**修后仍拒收就单独归因是哪张图带走了 `fs(read)`，不许为过检查放宽边界规则**——它多半是同一缺陷在边界上的暴露（`std::opt` 丢了程序持有的图，`fs(read)` 随之从资源集消失），比新写用例更直接", "判据四（行为层用例，必带）：一条 `#impl` + `std::opt` + `jvp`/`pullback` 按需展开的用例，**改前（现尖）红、改后绿**，两条 stdout 原文交回——`test/cases/modules/autodiff/` 下现在没有任何 `.cml` 用 `#impl`，这条用例是“影响真实存在”的唯一证据", "判据五（影响面，已核）：`feat/modules.autodiff` 计划在现尖 **0 红**（`215` 条默认 / 全后端 `214/214`）；`feat/modules` 15 条红里 3 条 `autodiff.*` 全在 `modules.autodiff_library_reverse` 且逐条判“另有原因”（`refuses_nested_grad` 缺判词第二句、`tuple_state_while_write.{nvm,fvm}` 只差浮点末位 …7203/…7204）⇒ 本卡测试层面影响面 = 0，不得靠“修好那几条红”当判据", "判据六（为什么高优先级）：它让“遍可以接着组合”在 `std::opt` 之后断掉（`jvp`/`pullback` 拿不到体），是论文主张的那件事；不并进 autodiff 线", "判据七：`std::macro` 那一笔不改（`#impl` 体要活下来，已由 `test/plans/feat/runtime/held_graphs.plan.toml` 钉住，改前 `IMPL bodies 1`、改后 4）"]
links = []
```

#### history 末条

- 2026-12-05 17:20（协调者） **事项关闭（`D-1205-026 ①`）**：`lane/opt-impl-bodies-keep-held-bodies` 那 2 笔在尖上**已全覆盖**，不重做、不换底。逐处核过：`2914fa014d`（回归用例 `test/cases/runtime/held_graphs/held_graphs_survive_the_commit.cml` 与 `test/plans/feat/runtime/held_graphs.plan.toml`）与 `c9e584599b`（`program.h` 的 `holders()` + `draft_session.cpp:1902/2555` 两处按它走 + `test/plans/feat/opt/impl_bodies_kept.plan.toml` 与 `test/cases/opt/impl_bodies_kept/opt_keeps_the_body_for_a_later_lift.cml`）——**尖上这些文件都在**（`git cat-file -e 618922724127:<path>` 三个全 HAVE），源码侧 `program.h:228` 的 `Program::holders()` 是唯一持有者列表、`draft_session.cpp:1902`（提交带过去）与 `:2555`（撤回）都按它走，与决策者 `D-1205-026 ①` 所述一致。**处置**：先打存档 tag `archive/opt-impl-bodies-keep-held-bodies @ 3bcb2bb994`（本地留档，`铁律 12`），再删枝（已删）；两笔里 `coverage-table.json` 那两大块是生成物，**不摘**（合并时统一重生成，`铁律 31`）。事项 `opt-impl-bodies` 置 `stage = "已完成"`；另两条同名枝相对尖 **ahead=0**（已全落），`docsgen/opt-impl-bodies-holds` 仍是文档生成枝（1 笔，留待文档批）。

### cli-pass-defaults

```toml
title = "命令行调用入口模块自己声明的遍时，省略带默认值的参数报 ParamArgumentMissing"
owner = "coordinator"
stage = "收口（内容已由已落地的 cli-pass-defaults-clean 取代；旧枝冻结后存档删除）"
since = "2026-12-03T05:00+08:00"
branches = ["lane/cli-pass-defaults"]
criteria = [ "cli-pass-defaults：命令行上调用程序自己模块里导出的 Camel 遍、省略带默认值的参数时不再报 `SemanticDiag::ParamArgumentMissing`（对 `p5.cml`：`camel p5.cml p5::myopt std::nvm` 与 `... budget=0 std::nvm` 打印同一个 14）", "cli-pass-defaults：三种调法同答——命令行省略参数、命令行显式给参数、程序内 `(g->myopt)!(2)` 不写参数（都是同一个函数、同一份默认值）；钉成用例", "cli-pass-defaults：修在产出处——命令行与程序内调用共用同一套“实参缺省取声明默认”的规则，不另写一份（`pass.cpp` 把 `key=value` 绑成 `with` 实参那段与入口模块默认值的来源查清后改一处）", "cli-pass-defaults：未限定名字 `myopt` 找不到、而入口模块声明了同名函数时，诊断里提示“写成 `<模块>::myopt` 并 export”", "cli-pass-defaults：库里的 `opt::inline growth_budget`（命令行与程序内都正常）与程序内 `g->myopt` 两种既有调法不回归" ]
links = [ "docs/cli.md" ]
```

#### history 末条

- 2026-12-02 17:30（协调者）**交回摘要**：根因 = 遍的参数声明查表只扫 `ctx->searchPaths()`（模块根），入口程序目录按设计 10.2 不是模块根 ⇒ `findPassDeclaration` 返回 null、回退 `camel_pass.cpp` 注册表的 `PassDescriptor`（`required=true`、默认 `zeroOf(type)`），于是「程序声明的遍」的每个参数都被读成必填。拒绝原文：`SemanticDiag::ParamArgumentMissing: The call gives no value for the parameter 'budget' of 'entry_pass::myopt'`；反证：把入口目录临时加进 `CAMEL_PACKAGES` 后同命令 rc=0。改法（生产者侧一处、判据未动）：声明查找改问 `Context::getModulePath`、`.cmo` 取旁边 `.cml`、根扫描留兜底；新诊断 `RuntimeDiag::PassNameNeedsItsModule`（`0x0001B7`）；新计划 `pass_params_defaults` 在 88 主机 6/6 PASS。枝 `lane/cli-pass-defaults @ cdd2d5406e`（12 文件 +301/−8）。**剩余一步：枝面 `-AsMerge` 读数，已交合并位出**（原车道会话已不在）。
