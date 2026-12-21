# Debug 层的 127 条红：7 个断言根、32 条无站点

## 2026-12-01T20:15:00+08:00 协调者：立项（`task-654` 交回，`D-1201-077 ⑦` 的读数）

**读数可信的前提（三项都读到）**：树 `--detach @ origin/integration = 84d6755c0b`、`git status --porcelain -uall` **0 行**；入口 `-Build debug -Tier fast`、**36 个计划文件各跑一次**（`-Plan` 一次只收一个路径）、全部 `-Jobs 1 -QueueOnTreeLock`；**`summary.json` 里 `build: debug`、`tier: fast`**（20 份聚合，无例外）；运行器原文 `[INFO] camel executable (debug): …/out/debug/bin/camel`。**产物形态 `options` 未读到**（`out/debug/build-info.json` 的 `options` 没被任何一行打印）⇒ 单列，不预设。

**127 条 ⇒ 7 个根**（95 条入根，32 条无断言站点）

| # | `file:line` | guarantee / expression | 条数 | 代表 |
|---|---|---|---|---|
| 1 | `camel/common/tree.h(66)` | `Expression : node->parent_ == nullptr`（`Node already has a parent`） | **54** | `compile.edit_view.edit_value_is_the_function.nvm`、`…_twin.nvm`、`compile.edit_view.view_is_its_own_statements` |
| 2 | `camel/core/context/frame.h(597)` | `Guarantee : last == frame`（`release a frame that is not on top`） | **14** | `limit.direct.exceeds.fvm`、`limit.direct.after_devirtualize.exceeds.fvm`、`limit.moved.direct.without_passes.exceeds.fvm` |
| 3 | `camel/utils/type.h(45)` | `Expression : false`（`cannot cast from core::type::Type to core::type::FunctionType`） | **12** | `autodiff.loop_collect_range.fvm`、`autodiff.loop_branch_in_machine.fvm`、`body_literal` |
| 4 | `camel/runtime/draft_session.cpp(1048)` | `Expression : false`（`GC draft-root invariant violated at safepoint 'nodevm graph boundary'`） | **8** | `rules.reduced_element_type_instances_are_checked`、`rules.check_names_the_type_it_cannot_make`、`rules.pair_law_instances_are_checked` |
| 5 | `camel/runtime/draft_undo.cpp(712)` | `Guarantee : rollbackTo leaves the draft the mark found`（`the nodes did not come back … a write of that class went round its hook`） | **4** | `rules.from_functions`、`rules.greedy`、`opt.rewrite_application.abandoned_leaves_nothing` |（C-314 D 12-21 补名：`rules/static_operator_fault_rolls_back_the_application`、`rewrite_function.ordered_explain`）
| 6 | `camel/stdlib/std/exec/pass_call_operator.cpp(59)` | `Expression : !uri.empty()`（`A pass call names an operator the table knows`） | **2** | `value.core_pass_by_module_and_name`、`value.core_pass_by_named_import` |
| 7 | `camel/runtime/graph.h(1082)` | `Expression : n != nullptr && n->hasPayload()`（`node-body lookup of a node without one`） | **1** | `runtime.invariants.node_body_of_a_node_without_one_is_refused` |

**32 条无断言站点的分法**：`stdlib.fault.*` **21**（stderr 是程序自己抛的运行时诊断，`.cml` 的 `file:line` 是诊断位置不是站点）；`autodiff.*` **2** + `commit_checks` **1**（效果校验诊断，无站点）；stderr **空** **3**；stdout-only **5**。

**判断（调度用）**
- **最像"断言本身写错"**：#7（用例名 `node_body_of_a_node_without_one_is_refused` 要的是"被拒绝并给诊断"，断言却先炸）与 #6（`!uri.empty()` 是入口校验，本该给诊断）。
- **最像真缺陷**：#3（`Type` 强转 `FunctionType` 失败 ⇒ 类型混用；**Release 编掉后是未定义行为，正是"静默错"的形状**）与 #5（`rollbackTo` 没把节点还回来，注释自己写"a write of that class went round its hook"）。
- **面最大的**：#1 一处不变量 54 条（42.5%），集中在 `compile.edit_view.*` 一族。
- **审序建议**：先判 #1 与 #3（一个面最大、一个是类型安全），再 #5/#4（GC 草根与撤销钩子），最后 #6/#7（断言该不该炸）。

**为什么没在冻结前修**：127 条红**全在 Debug 层**，Release 全量 `fail: 23` 与之无交集；改断言或改装载代码都动语义 ⇒ **冻结后做**，且先在 `84d6755c0b` 上按根分四张打卡。

**证据**：`D:\Temp\task654\{roots.mjs,roots.tsv,roots-report.txt,reds-from-log.tsv,plan-files.txt}` + `dbgruns\` 36 份带 `[stderr]` 的日志。**未改源码/用例/计划、未 `-Generate`、未 `--update`、未推、未开新枝**；`out/debug` 产物留在宿主可复用。

## 2026-12-01 结论：#3 的 12 条不是一处，A 组 8 条定到一行（`(a)` 少一个检查），B 组 4 条未定

**判据（命令 + 树）**：`-Build debug -Tier fast`、单跑 12 条、`-Jobs 1`、树 `84d6755c0b`；读数 `D:\Temp\task654\dbgruns\`（36 份）。

**分组**：A 组 `Target = ArrayType` **8 条**（`body_literal`、`context.{tuple_argument,argument_field,return_field}_text`、`literal_conversion.float_to_int`、`typeof_inside_tuple_is_refused`、`typeof.declaration_type`、`type_identity.void_member`）；B 组 `Target = FunctionType` **4 条**（`autodiff.loop_collect_range.fvm`、`autodiff.loop_branch_in_machine.fvm`、`transpose_loop_escape.int_is_a_zero_tangent_space.nvm`、`transforms.jvp_range_loop_is_lifted.nvm`）。

**根因（A 组，已定到一行）**：`builder_expr.cpp:1692` → `rejectLiteralData`（`builder_diagnostics.cpp:2849`）→ `literalNotFitReason`（`primary.h:245`，对 string/float 返回空）→ `arrayLengthReason`（`builder_diagnostics.cpp:2829-2830`）。`:2830` 只判 `type != nullptr`、**未判 `code() == TypeCode::Array`**，把声明位的目标类型（`float`/`int`/`void`）强转成 `ArrayType*`。**Release 的 `as_ptr` 是 `static_cast`** ⇒ 伪 `ArrayType*`，`:2835` 读 `stated->extents()`（非虚、按成员偏移）⇒ **UB**；本机恰好读出"不是常量 extent"、`return {}`，于是落到 `:2868` 发出用例期待的 `DeclaredTypeMismatch`——**Debug 真炸、Release 靠运气跑对**。判定 **(a) 少一个检查**（不是判断写反：`:2832` 已用 `stated == nullptr` 表示"不是数组长度问题"）。

**修法（已批准动手）**：`arrayLengthReason` 入口加守卫 `type == nullptr || type->code() != TypeCode::Array ⇒ return {}`（6 行内）。判据：8 条断言消失且出现 `DeclaredTypeMismatch`（line/column 对上）、Release `feat/compile` 与 `feat/autodiff` 改前/改后新红 0、**B 组 4 条仍炸且与本次改动无关**。

**B 组（冻结后）**：候选排除 `jvp.cpp:459-460`、`jvp_operator.cpp:94-98`、`autodiff/operators.cpp`（都已有 `code() == Function` 守卫）；剩下同形面 `src/kernel/core/data/composite/func.cpp:41`（`FunctionData::funcType()` 无条件 `as_ptr<FunctionType>`）与 `transpose/walk.cpp:5043/5075`。**拿不到栈**：`-Config Debug -StackTrace` 仍打 `Stack Trace: (not available on this platform)`（`D:\Temp\task654\stacktrace-run.log`）⇒ 冻结后要么 gdb backtrace，要么加一次临时打印。

## 2026-12-01 结论：#2 `frame.h(597)` 是"先取帧、后记账"的空窗，一处换序（Debug 10 红转绿，Release 不变）

**根因（一处）**：`src/stdlib/std/fvm/gotovm.cpp:638` `acquireFrameForCall` 在 `:652 push` **之前**；而 `push` 的第一件事就是上限判定并抛（`fastvm.cpp:742-745`，`kEntryCalls = 1`，`limits.h:41`）。抛的那一刻**池里多了一帧、`stackDepth_` 还没 +1、`frameStack_` 那条没写** ⇒ 展开路径（`gotovm.cpp:1089` 起）按调用栈从 `currFrame` 归还，**第一次 `release` 就不是池顶**（`frame.h:589-597`）。
**判定**：**(a) 异常路径漏了"登记"这一半**；观测形态是 (b)（LIFO 违例），但归还循环本身序是对的；**(c) 排除**（复用路没参与，`stackDepth_` 记账自洽，不一致的是"池里的帧"与"栈里的记录"）。

**关键对照（比"全部转绿"更能证明因果）**：`limit.value.exceeds` 绿 / `limit.direct.exceeds` 红——`label_CALL` 是**先判上限再取帧**（`:583`→`:584`），值调用没有空窗；`limit.moved.value.after_inline.*` 红是因为 inline 后变成直接调用；`after_saturate.*` 绿是因为 saturate 不产生直接调用。

**改动**：`lane/witness-frame-order @ e3405dfb1a`（父 `ea062afec2`，+6/−1，两条语句换序 + 一段注释），**只换序、不加 `requireNestedCallRoom`**（判词字节不变，最小改动）。

**判据（命令 + 读数）**：Debug × `consistency.limits` × `-Tier all`，两边各自 tip 新构建：改前 `total 141 / pass 43 / fail 10 / skip 88` `RUN_EXIT=1` → 改后 **`total 141 / pass 53 / fail 0 / skip 88` `RUN_EXIT=0`**；同一计划 `-Tier fast`：`129/31/10/88` → `129/41/0/88`；**Release `129/41/0/88` 前后逐字相同**（Release 静默越过是因为整段守卫在 `EXEC_WHEN_DEBUG` 里，`release` 只把 `top_` 往回拨）。

**两条未做（记录在案）**
1. **同形第二处 `gotovm.cpp:730/741`**（无 JIT 编译分支，`acquire` 在 `push` 之前）——按"≤1 处"这轮不碰；且 `ENABLE_FASTVM_JIT=OFF` 的构建今天连 `nojit-compile` 都过不了 ⇒ 与 `tools` 事项的 `nojit-build-jitrefusal` 一起做（冻结后）。
2. **"14 条"对不上**：根表在 `84d6755c0b` 上是 14 条，`ea062afec2` 上两种 tier 都是 **10 条**（名字集相同）⇒ 差集 4 个名字与"被哪一笔改掉/改名"必须能指到提交，**否则论文里的 14 是没树的数**；已派原车道补这条对账。

**未测（明说）**：Debug **整层**没跑（只跑该计划）；`nvm/jit/prl` 后端未测（计划只选 `fvm`，`back end not selected: 88`）。冻结夜整层跑一次补齐。

## 2026-12-01 结论：#3 A 组 8 条修好（`arrayLengthReason` 入口守卫，6 行），B 组 4 条留冻结后

**改动**：`lane/debug-reds-type-cast @ a356c4f23e`（父 = 当尖，`src/compile/src/gir/builder_diagnostics.cpp`，**+6/−1**）：`arrayLengthReason` 入口加守卫 `type == nullptr || type->code() != TypeCode::Array ⇒ return {}` —— 把"不是数组"归到 `:2832` 已经在用的 `stated == nullptr` 语义（"不是这条问题"），调用方接着问下一个问题。

**判据（命令 + 读数）**：Debug 层 `-Tier fast -Build debug -Jobs 1`（读数前 `-Config Debug -Build debug` 重建，日志带 `[camel executable (debug)]`）：A 组 8 条（`context.{tuple_argument,argument_field,return_field}_text`、`literal_conversion.float_to_int`、`body_literal`、`typeof_inside_tuple_is_refused`、`typeof.declaration_type`、`type_identity.void_member`）逐条 `SIGABRT(type.h(45), Target=ArrayType)` → **`[PASS]`**；用例自己的 `verify_*` 逐项对上（`SemanticDiag::DeclaredTypeMismatch, line 15, column 29` + `This value has type 'string', which is not the declared type 'float'`）；五个计划 Debug `fail` `3/1/1/2/1` → **`0/0/0/0/0`**（`literal_context 95/56/0/39`、`literals 30/21/0/9`、`generics 55/51/0/4`、`static_expansion 88/85/0/3`、`type_identity 9/9/0`）。

**Release 不变差**：`feat/compile` `2545/1936/1/608` 改前改后逐字相同（唯一红 `transpose_loop_escape.two_values_of_two_kinds.nvm` 本来就在）；`feat/modules/autodiff_library_reverse.plan.toml` `128/69/0/59` 相同；**新红 0**。

**B 组 4 条（冻结后）**：改后**仍然炸**，`Target = FunctionType`，与本次改动无关——`autodiff_library_reverse` fail=4、`compile/transforms` fail=3 逐名不变。入口：`src/kernel/core/data/composite/func.cpp:41`（`FunctionData::funcType()` 无条件 `as_ptr<FunctionType>(type_)`）与 `src/stdlib/transforms/transpose/walk.cpp:5043/5075`；已排除 `jvp.cpp:459-460`、`jvp_operator.cpp:94-98`、`autodiff/operators.cpp`（都有 `code() == Function` 守卫）。栈拿不到（`assert.cpp:106-123` 只在 `_WIN32` 取 `std::stacktrace`）⇒ 冻结后 gdb 或一次性打印。

**证据**：`D:\Temp\task654\fix\`（`before-release-*`、`after-release-*`、`after-debug-*`）、`D:\Temp\task654\dbgruns\`（改前 Debug 36 份）。

## 2026-12-01 更正：#2 的 14 条 = 10 条 `limit.*` + 4 条跨目录（不是 14 条 `limit.*`）

**读数（`D:\Temp\task654\dbgruns\` 的 36 份日志，逐条把 `frame.h(597)` 命中行与其前面最近的 `[FAIL]` 配对）**
- `feat/consistency/limits` **10 条**：`limit.direct.exceeds.fvm`、`limit.direct.after_devirtualize.exceeds.fvm`、`limit.moved.direct.without_passes.exceeds.fvm`、`limit.moved.direct.after_std_opt.still_stops.fvm`、`limit.moved.value.after_inline.past_it.still_stops.fvm`、`limit.moved.value.after_std_opt.past_it.still_stops.fvm`、`limit.map.exceeds.fvm`、`limit.default_exceeded.fvm`、`limit.default.map_exceeded.fvm`、`limit.10000.exceeds.fvm`（该日志里 `limit.10000.exceeds.fvm` 命中两次、只有一个用例 ⇒ 11 命中 = 10 用例）；
- `feat/linear/faults` **2 条**：`recursion_depth_hot.fvm`、`recursion_depth_hot.inline_fvm`；
- `feat/linear/runtime_negative` **1 条**：`recursion_depth_limit.fvm`；
- `feat/consistency/attempt` **1 条**：`attempt.depth.limit.fvm`（`attempt.depth.limit.{nvm,jit,prl}` 不踩这处帧池 ⇒ 本来不红）。

**为什么值得记**：只按 `^\[FAIL\] limit\.` 数会得到 10，**误以为"14 指不到出处"**；`84d6755c0b` → `ea062afec2` 期间 `test/plans/feat/consistency` 与 `test/cases/consistency` **0 笔改动**（`git diff --stat` 与 `git log` 均 0 行），所以"树没变"≠"14 不在那棵树上"——**14 跨了四个计划目录**。换序修的判据因此是 **这 14 条全消失**（不是 10 条）。

**同日新量到第 8 个根候选（未派，冻结后）**：`attempt.library.inline_opt.prl` 撞 `src/kernel/include/camel/core/context/frame.h:154` `Guarantee: dynamicArea_[idx] != mm::kDebugUninitializedSlot && dynamicArea_[idx] != DeadSlot`，`Reading: Accessing uninitialized slot: idx = 10`，**仅 `.prl` 一条**；日志 `test/results/log/20261201_120511_87552_m59n/fail/consistency.attempt/attempt.library.inline_opt.prl/`。与 #2 的 `frame.h:597` 不同守卫、不同后端。

## 127 条红的分账（2026-12-01，冻结前定位的最后一格）

**结论：`127 = 95（落在 7 个不变量位点）+ 21（条目钉住 Release 安装目录的跑法缺口）+ 11（另有 7 种形状）`。论文不得写成"127 条都是缺陷"或"127 条分 7 个根"。**

**那 32 条"无位点"分完了：`a=0 / b=32（8 组）/ c=0`，且没有一条是 `SIGABRT`**——形态是诊断 25 + `SIGSEGV` 4 + golden 3。所以"无位点"的真因不是"abort 没打位置"，是**这批红根本不是不变量 abort**。

| 组 | 条数 | 判据原文关键段 |
|---|---:|---|
| A 条目钉 `out/latest`、Debug 报 `out/debug` | **21** | `expected diagnostic … in out/latest/stdlib/math.cml: that diagnostic is reported in out/debug/stdlib/math.cml, not in the file the entry requires` |
| B 深 JSON 耗尽原生栈 | 2 | `JsonTooDeep … nests deeper than the limit of 10000 levels … would exhaust the native stack` + `SIGSEGV` |
| C autodiff capture 写的 effect containment | 2 | `'std::fvm' committed a graph that reaches past the effect its own type declares … (state:set)` |
| D tensor golden 快照漂移 | 2 | `snapshot differs from golden`，`log_softmax specials [… nan …]` 参与比较 |
| E rules 静默 `SIGSEGV` | 2 | `expected exit 0, got signal SIGSEGV (rc=139)` + `[output] both empty` |
| F tensor golden 哈希漂移 | 1 | `expect_stdout_exact differs at offset 19`（`ffn=` 期望 `ce7b689a…` 实际 `7d29df43…`） |
| G 改写 pass 上的 effect containment | 1 | `Pass 'opt::cse' returned a program whose call site reaches past the type it declares` |
| H transpose 拒绝函数形状 | 1 | `cause=parameter-value-not-promised` + `transpose has no transpose for this function` |

**A 组 21 条是跑法缺口，不是产品缺陷**（两侧都有读数）：`test/plans/feat/modules/stdlib_faults.plan.toml` 里 `expect_diagnostic_file = "../../../../out/latest/stdlib/…"` 的条目**正好 21 行**（`math` 8、`statistics` 8、`array` 5）；同计划里 2 条写相对路径 `stdlib/array.cml` 的**没红**；用 Release 产物跑同一计划 **21/21 PASS**（`total 112 / pass 40 / fail 0`，Debug 那次 `pass 19 + fail 21 = 40` 刚好补上）。计划与 stdlib 内容两 tip 间可比（该计划 sha256 相同、`math/statistics/array.cml` 未变）。
**C 与 G 分开计**（同一诊断、不同主语：调度 pass vs 改写 pass）⇒ 论文写"effect containment 共 3 条、两个主语"。
**第 8 个根 `frame.h(154)`（`attempt.library.inline_opt.prl`）在 127 之外，单列一行。**
*待决策者裁定*：那 21 个条目是否改成相对路径（测试计划归决策者）；协调者默认冻结后改。

## 2026-12-01 决策者 `D-1201-082 ①`：21 条条目的处置与论文写法

- **冻结后**把 `test/plans/feat/modules/stdlib_faults.plan.toml` 里那 21 个 `expect_diagnostic_file = "../../../../out/latest/stdlib/…"` 改成相对路径（同计划里 2 条写 `stdlib/array.cml` 的已经绿），改后重跑 Debug 整层取新红数。
- **论文写法（已定）**：`Debug 127 条红 = 95 条落在 7 个不变量位点 + 21 条条目钉了 Release 安装目录 + 11 条另 7 种形状`；**第 8 个根 `frame.h(154)` 单列，不在 127 内**。
- 那 11 条另 7 种形状：`JsonTooDeep` 耗尽原生栈(2)、autodiff capture 写的 effect containment(2)、tensor golden 快照/哈希漂移(3)、rules 静默 SIGSEGV(2)、改写 pass 上的 effect containment(1)、transpose 拒绝函数形状(1)。
- 重算读数（`ed86f29a63`，Debug 整层 36 计划）：`127 → 101`，`disappeared 26 = 22（本次两个修）+ 4（`draft_undo.cpp:712`，待指认那一笔）`，`new 0`。

## 2026-12-01 根表更正：**7 个根 → 6 个独立根**（`draft_undo.cpp(712)` 是下游症状）

**取证（只读，`D:\Temp\task653\mid\`）**
- `git log --oneline 84d6755c0b..ed86f29a63 -- src/kernel/runtime/draft_undo.cpp` ⇒ **空**（区间 49 笔提交）；
- 硬证：两端**同一 blob** —— `84d6755c0b:draft_undo.cpp` 与 `ed86f29a63:draft_undo.cpp` 都是 `debd93496939`；
- 该文件最后一次被改是 `e3cee818e2`，`merge-base --is-ancestor e3cee818e2 84d6755c0b` = true ⇒ 在基线之前；
- **中间尖实验**（`a356c4f23e` = 基线 + `arrayLengthReason` 守卫）：`mm/writings`、`opt/rewrite_application`、`opt/savepoint` 三个计划 `rc=0` ⇒ 那 4 条**在中间尖就转绿**；而帧序 14 条（`limits` 10 + `linear/faults` 2 + `runtime_negative` 1 + `consistency/attempt` 1）**仍红**，到本尖才消失。

**归因（两段分开）**
- **22 条** = A 组 8（`type.h:45`/`ArrayType`）+ 帧序 14（`frame.h:597`）；
- **4 条**（`rules.from_functions`、`rules.greedy`、`opt.rewrite_application.abandoned_leaves_nothing`、`opt.savepoint.rewrite_and_round`）= **同一个 `arrayLengthReason` 守卫的下游症状**，无独立提交。
- **机制一句话**：伪 `ArrayType*` 上读出的伪长度让 `rejectLiteralData` 在错误位置抛 `BuildAbortException`，draft 没走正常回滚就被判"没回到 mark"；守卫补上后诊断走正路，回滚不再被冤枉。

**⇒ 根表**：`tree.h(66)` 54/54、`frame.h(597)` 0/14、`type.h(45)` 4/12、`draft_session.cpp(1048)` 8/8、`draft_undo.cpp(712)` **4/4（未结，独立根：`rollbackTo` 不截 `nodesById_`；`D-1202-193` 改判、经手 dev-release）**、`pass_call_operator.cpp(59)` 2/2、`graph.h(1082)` 1/1、无站点 32/32；合计 127 → **101**。

**论文口径（最终）**：`127 = 95 条落在 6 个独立断言位点 + 21 条条目钉 Release 安装目录 + 11 条另 7 种形状`；95 的构成 = `54+14+12+8+2+1 = 91` 直接 + **4 条下游**。消失的 26 = **22 条来自本次两个修 + 4 条同一守卫的下游**；第 8 个根 `frame.h(154)` 在 127 之外单列。

**给下一个用 Debug 的车道的提醒**：中间尖实验建过 `a356c4f23e` 的 Debug 产物 ⇒ 下一次要 Debug 读数**先 `-Config Debug -Build debug` 重建**。

## 2026-12-01 `boxOf` 的 `__root__` 释放点（判据 1 命中）

`.macro`（绿）与 `.macro.opt`（红）的 `.macro` 行级 trace 对照：**两个形状都错，绿的那个错在最后**。`.macro` 在 `__root__` 的 `pos 6` 就把两个模块盒 give 到 `holders=0 / disposed=1`（后续没有读者，所以不炸）；`.macro.opt` 把调用链内联成 214 个位置，同一条 give 落在 `pos 20`，程序后面还要再读一次 ⇒ SIGABRT。

被调图名与计划：`__root__` 里两个 CALL 是 `autodiff:with_grad`（line 30）与 `autodiff:grad`（line 35）；红形状的 8 条行级 trace（`dbg=1/2` 两个盒）`graph=` 全是 `__root__`，**没有任何别的图的行命名这两个盒** ⇒ 判据 1 命中：问题在 `__root__` 自己的 plan。

`__root__` tail 链：`produced 19 / copies 7 / give-backs 21 / kept 1 / packed 4 / tail 33`，两盒 `kept 0`、只有 `packed`；`at 8 value 14 kind 8`（CALL）是中间那条边，而 `keptByProgram` 的传播（`exec_plan.cpp:1487-1501`）**只跟 `packersOf`、不跟 Call 边** ⇒ 修法：把 **tail 链上的 Call 边**纳入 `keptByProgram` 传播（"被调用者接手即 kept"），并必须钉住绿形状不变。

第二个候选（"模块静态区接管 ⇒ kept"）被读数否掉：`planValueUses` 里加 `dataIndex < 0` 一类后，`__root__` 的 `produced 19 / copies 7 / give-backs 21 / kept 1 / packed 4` **逐字未变** ⇒ 模块级 `state::ref` 节点的 `dataIndex` 不是负的，该类在这张图里不存在。

## 2026-12-01 `known_fail` 名单普查（25 条，不是 42）

**真正的 `known_fail` 标记 25 条**（先前"42"里有 17 行是注释/散文/`[defaults]` 里提到该词）。判据：`known_fail = true` 或 `known_fail = [..]` 才算条目。

- **drift = 13 / 25**（该条的计划或 case 文件在 2026-11-29 之后被改过）。
- **"判词变了但没人注意"的候选 = 4 条（5 行）**：`autodiff::second_order_refused_vjp`（**已实测：pin 逐字 same，保留**）、`onnx::pass_export_equals_export_model`×2、`onnx::ort_loop_values_dynamic`、`onnx::ort_loop_loaded_weights`（后三者**依赖宿主 onnxruntime CPU kernel，未跑，保留，冻结夜抽跑**）。
- `nested.*`（7 条）与 `editview::generic_block` 虽 drift 但**没钉字符串** ⇒ 保留 + 冻结夜抽跑。
- 其余 13 条结构完整（有结束条件、有主）⇒ 保留。

**`autodiff::second_order_refused_vjp` 当尖原文**（`std::nvm`/`std::fvm` 同，`rc=1`）：`error[RuntimeDiag::RuntimeError]: … and what that returns is not a function that is named or built in it. …`；pin 的 34 字符整段出现 ⇒ **same**。红的原因与 pin 写的一致，`known_fail_ends_when` 仍未到。

## 2026-12-01 合入 integration（`c6a1e7a525`）

Debug `#3` 的真修（`src/stdlib/transforms/jvp.cpp` +12/−4：`StreamType` 的值**就是**它的 step 函数，设计原则 5.4）合入：Debug `pass 65/fail 4 → 67/fail 2`，Release 不变；枝面 `1 plan(s), 0 red, 0 new`；宿主真建 25.7 s。

## 2026-12-01 夜：修槽车落尖、SSA 卡降级、另捞到一个 P1 栈溢出

**① 未初始化槽（`prl` 帧）：已落尖**（`lane/prl-slot-init`，合并 `3ff9fd5017`）。病根：块帧有 4 个槽在 [7,11) 是循环自己的 cond/body 槽（块开始时 UNINIT），且 **`stateSlot`(8) 不是任何节点的边** ⇒ 任何"按边收块输入"的做法都必须显式加上它（去掉它会在后面的轮次里失败，不在 fan-out 处）。修法：块帧只拷 ① 循环自己的节点的**外部**输入（去重）② `loop.stateSlot`。随后补一笔把注释里的 `frame.h:154` 改成符号引用 `camel/core/context/frame.h#Frame::get`——**注释里写行号会被 `check-doc-links --citations` 拒，而它红 ⇒ 任何整次运行 exit 1（`pass 35/fail 0` 也一样）**；今天同型两次（`e9.plan.toml:1461`、`taskflow.cpp:2070`）。

**② `arm_crossing.ssa` 的 SSA 卡：降级**。`uncaught_exceptions()` 全 0、同源重建 rc=1（3/3）、加一行 `fprintf` 就把 139 变成 1 ⇒ "异常展开期重入"**撤回**；改判 **codegen 敏感的崩溃（UB 疑似）、`#0` 未符号化**。`--lowering ssa` 3174/3170；V3 现在 rc=0/`[1]` 与默认 lowering 一致 ⇒ **`arm_crossing.ssa` 的期望过时**（归决策者）。`yieldArm` 的下一步已读到接口级：值形下整名赋值走 `visitAssignNode` → `ssaAssignmentOf`（`ssa_.rebind(..., armWritesHere())` `:644`、`noteLoopStateWrite` `:658`），**臂的记录与循环状态登记两条路本来就在**；缺的是 `yieldArm` 拿返回值当 GATE 的 Ctrl/Sync 输入（`:456-457`），那是**数据节点不是"这一臂的写"**。改动面 1–2 文件、10–20 行；**最大不成立点**：若 `:766` 的 `loopStateAssignmentOf` 已返回真节点，则 GATE 20→17 的原因另在别处。

**③ 新卡 P1：长表达式栈溢出**（页面 `D:\Temp\2026-12-01-card-long-expression-stack-overflow.cn.md`）。变量链 `f(x) = x + 1 + … + N`：Linux **N=600 绿、N=700 起崩**；纯字面量链 **N≈4585 崩且边界抖动**（4584 三次崩两次）；Windows 同形态 3000 / 20001 崩。退出码 `0xC00000FD`（STACK_OVERFLOW，Linux `-11`）、**无 stderr**、`--time-phases` 不生成。**不是 parse**：两形状阈值差 ~5 倍，且 N=900 带 `std::gir` **零行 DOT**、N=600 正常 2423 行 ⇒ 崩在 **parse 之后、pass 之前**（图/类型侧逐层递归；字面量那条另在前端精确值求值）。**危害 P1**：700 项就崩、且时绿时红会污染全量层/门禁。派枝第一步：`gdb -batch -ex run -ex "bt 40"` + `ulimit -s 65536` 验"阈值按比例抬升"（确认栈深度、排除算法性死循环）。

## 2026-12-01 夜（补）：`pass-entry-from-tip` 的根因 —— FastVM 的 `apply` 不可重入

换底到 `3ff9fd5017` 后读数 `4/5`：`run_in_program` **PASS 29.49 ms**、`nvm_in_program` **PASS 31.08**、`run_after_opt` **PASS 107.64**、负例 `non_executing_pass_in_program` **PASS 38.17**、`fvm_in_program` **FAIL（SIGSEGV rc=139）**。

**根因（设计层）**：`FastVMSchedPass::apply` **不可重入**——一进来就 `precompile(*program, runtimeRoot)` 并 `stackDepth_ = 0; nestedCalls_ = 0;`，而外层 `main` 的解释循环还在跑、还在读那张字节码表 ⇒ 子执行"成功返回"之后外层帧被写坏。探针时序原文：`FVMD precompile start/done` → `call start` → `applyFrom set` → 子 `precompile start/done` → `call start` → **`call done 7`** → `apply end` → **SIGSEGV**。

**证据链（排除三种误判）**：同一二进制里 `run_in_program`/`nvm_in_program` 绿而 `fvm` 崩（不是"从程序里调执行遍"这条路普遍不通，`std::run` 也绿）；`fastvm.cpp`/`context.cpp` 自旧底上游 **0 笔**（不是 rebase 弄坏的）；换底零冲突。`std::run`/`nvm` 不崩，是因为它们走 `applyFrom` 里 `call(graph, frame)` 这个**重入专用入口**。

**正确入口找到了但不够**：`invoke(ctx, program, graph, …)`（树上**零调用者**，注释写 "a caller that holds a graph"）——实测**不崩但丢效应**（`println(42)` 没落到 stdout，`[stdout] ok`、`2/5`）⇒ 换入口要连**效应刷新/控制台边界**一起动，估 2–3 小时，**排冻结后**。

**卡**：`D:\Temp\2026-12-01-card-fastvm-subexec-reentrancy.cn.md`（含落点表：`pass.cpp applyRegisteredPass`、`pass/base.h PassRunResult.executedTheProgram`、`pass/sched.h applyFrom` 默认 `apply`、`pass_call_operator.cpp` 取 `entry`、`nodevm.cpp` 走 `call(graph, rootFrame)`、`fastvm.cpp applyFrom` 缺陷所在；规模 22 文件 `+264/−148`）。

**不许做的三件**：① 不许为"可重入"去动 `apply` 的 `precompile` 语义；② 不许把 `fvm_in_program` 移出计划或标 `known_fail`（那是改测试迁就红）；③ 不许拿 `applyRegisteredPass` 的签名绕过。**枝停 `1bc790cb09`，不落、不推；冻结后由专用车道修。**

## 2026-12-01 夜（P1 栈溢出卡追到底）两个独立递归点、都是深递归不是死循环

构建机直跑（ssh `88zjwei`，树 `review-1127 @ 2571f508f1` 的 Release 产物）；卡追加到 `D:\Temp\2026-12-01-card-long-expression-stack-overflow.cn.md`（114 → 195 行）。

**判词一：是深递归用光栈，不是算法性死循环。** 同一程序两种栈上限：
```
default 8192 KB : var N=600 exit=0 | var N=700 exit=139 | var N=3000 exit=139
64 MB (65536)   : var N=700 exit=0 | var N=3000 exit=0 | N=4000/4500/5000 exit=0 | N=5600/6400 exit=139
```
⇒ **8× 栈把阈值从 ~600–700 抬到 ~5000–5600（同比例）**。旁证 `lit N=4585` 8 MB 平跑 3/3 崩、64 MB 全绿（gdb 下曾一次正常退出 ⇒ 卡上"边界抖动"= ASLR）。

**判词二：两个形状死在两个不同递归点、每操作数栈耗差 7.3×。**
- **变量链**（N=700，`bt` 总帧数 **2533**，栈顶 `camel::core::module::compileForLoad` ⇒ **模块编译期、不是 pass 期**）：`gir::Builder::visitOperand` → `visit` → `dispatch` → `visitLinkNode`（**4 帧/操作数、13.4 KB/操作数**，同级帧 `$sp` 差 `0x3440`），最深处再进 `foldLiteralCall` → `foldedLiteralValue` → `isFoldedOperator`，`#0` 是栈耗尽时正在算 `std::string` 哈希。**为什么按长度递归**：`visitLinkNode` 每个操作数调 `visitOperand`，而左结合链的**左操作数就是剩下整条链**，`visitOperand` 对非名字 operand 走 `visit(expr)` 回到 `visitLinkNode` ⇒ 深度 = `+` 的个数。
- **字面量链**（N=5000）：回溯是**另一个点**——`gct::Builder::visitData` ↔ `visitBinaryExpr`（**2 帧/操作数、1.8 KB/操作数**，`$sp` 差 `0x720`，≥4000 帧）⇒ **GCT（AST→GCT）阶段**，不是 GIR 折叠；`4585 × 1.8 KB ≈ 8.4 MB` 与"4585 崩 / 4000 绿"吻合。

**判词三：卡上那条"阈值差 5 倍 ⇒ 不是 parse"的推断只对一半。** 5× 的真来源是**两个形状死在不同递归点、每操作数栈耗差 7.3×**（13.1 KB vs 1.8 KB），可达 N 比 ~6.5× 由此而来；旁证 `var N=600 → 2423 行 DOT`、`lit N=4000 → 13 行 DOT` ⇒ 字面量链到 GIR 之前已被折成一个常量，所以撞不到 GIR 那条重递归。

**⇒ 冻结后两条独立车道**：GIR 的 `visitOperand`/`visitLinkNode`（`src/compile/src/gir/builder_calls.cpp`）、GCT 的 `visitData`/`visitBinaryExpr`。**回归用例别按固定 N**（边界随 ASLR 抖动）：按栈深度判，或用例侧显式给大栈。

## 2026-12-01 23:00–23:30 尖上 10 条真新红：定位到 `#6` 并撤销
- 整层 `-Tier all -Backends all`（尖 `e1886afacb`）：`total 16559 / pass 16329 / fail 27 / skip 166 / known 37 / killed 1`。**10 条同一族**：`ref.foreach_gives_back` ×4、`closure_capture_gives_its_box_back` ×4、`ref_handle_capture.runs`、`plan_refs.closure_holder`；失败原文 `the table gives back three references at the operator: … gives 2`。
- **A 侧对照**（`7b9eca0a16^`=`4b363795dc`，4 份 slow 计划）**57/57 PASS** ⇒ 不是红表漏记，是今晚真新红；二分第一盏坏灯 = `7b9eca0a16`。
- **处置**：revert -m 1 → `ca1cfa8c8a`；重做车 `lane/autodiff-return-sink-narrow`（两处收窄）交回全绿。详见 `internal/work/autodiff/history.md` 同日条目。
- **纪律升级（第二次撞到）**：**交回的五条判据没覆盖到的行为面，不能因为"全绿"就宣布没变**——"窄读证不了语义"（`opt-cse-map` 那次），"窄读也证不了 slow 层的引用计数"（这次）。

## 2026-12-02（报点 10:00 前）

- **JIT 的 LEN 崩溃（25 条 SIGSEGV）根因与修法**：`2b789d691c` 把数组长度读升成一条 `LEN` 指令，而 `src/stdlib/std/fvm/jit/backend/x64/x64_backend.cpp` 的 `collectRuntimeConstructs`（`:390`，**唯一决定 framed/frameless 的表**）**漏了 `LEN`**；`:1693` 把 LEN 编成 `emitCallHelper(pc, helperBytecode)`（helper 在 `trampoline.cpp:708`，需要帧与 safepoint）⇒ 只含 LEN 的图（`if i >= len(xs) then …`）被判 frameless、却发出 helper 调用 ⇒ 无 calling convention ⇒ rc=139。修法 8 行：补 `case OpCode::LEN: add(pc, "LEN", fallback + " contains LEN"); break;`。**lowering、regalloc、ABI、解释器一字未动**。
- 读数：`feat/compile/generics` jit 65/62/0、`feat/linear/jit_framed` jit 57/31/0、`feat/mm/gc_poison_sweep` jit 5704/4190/0（11 条 poison 镜像逐名 PASS）、`-AsMerge` 848/549/0、解释器侧 65/62/0 不回归。**晋级 115：整层 420 plan、total 7546 / pass 7519 / fail 1（唯一红是基线 `transpose_loop_escape…nvm`）、new_reds 0 —— 25 条在整层里消失**；**没有动用 `revert -m 1`**。`lane/jit-array-inline`（`88949010c6`）是对的，缺的只是这 8 行。
- 口诀：**改 `.cml` 的任何注释/文本 ⇒ 该文件的 AST 行必须重录，且新语法只有宿主构建能录**（本地 `camel-parsecheck` 是 12-01 的构建，会写假 `no`）；`-d` 对**没有 upstream** 的枝拿 HEAD 判，所以"存档 ref 永远先打"。
- **`debugger.dap_session` 期望按批准改为 `var int = 10`（12-02）**：观测原文 `expected "var int = <not evaluated>" / actual "var int = 10" / 1 of 106 checks failed`；依据 `D-1202-020` ③——**常量在图里是现成的值、不需要求值**，`copyNodeOf` 去掉后名字直接绑在常量上，显示它的值是对的；停点仍在 `:18` 写之前，`table`/`later` 仍未求值。枝 `lane/debugger-const-display @ 299d0992f9`（1 文件 `+8/−5`，基 `914d83b0c2`），plan 14/14 PASS、`-AsMerge 33/33`、`--stat` 1 文件。同族排查：`debugger.plan.toml` 全 14 条只此一条红。
- 慢层复跑（8 plan、`-Tier all`）里这条曾记"新语义红"，**结账为"已批准、待改期望"**，不是回归。

## 2026-12-02 12:58（协调者，只读判定交回）

- 页：`D:\Temp\task-dd-member\debug-reds-verdict.cn.md`（106 行；只读，未改代码/用例/断言、未建枝）。逐名账目用既有读数 `D:\Temp\task654\{roots.tsv(127 行), roots-report.txt, dbgruns\36 份日志}`（树 `84d6755c0b`、`-Build debug -Tier fast`、`-Jobs 1`）；代码行读自当尖 `ea556793`，**行号已漂移并两处都记**（`pass_call_operator:59→135`、`graph.h:1082→1110`、`type.h:45→38`、`draft_session:1048→1051`、`draft_undo:712→728`）。
- **7 根判定**：#1 `common/tree.h:66`（54 条，builder 同一节点挂两次）**缺陷该修、已修** `a5a32cb642`；#2 `context/frame.h:597`（14 条，帧没按序释放）**缺陷该修、已修**（`lane/witness-frame-order`，修在调用侧，当尖 `frame.h` 未改）；#3 `utils/type.h:45`（12 条）**缺陷该修**，已修 10（8 条 `a356c4f23e` + 2 条 `2ce0da2785`），残部 `func.cpp:41` 仍无 `code()==Function` 守卫；#5 `draft_undo.cpp:712`（4 条）**缺陷该修**、已随 #3A 结掉（#3 的下游）；#4 `draft_session.cpp:1048`（8 条，缺 `RootScope`）**缺陷该修、未修**；#6 `pass_call_operator.cpp:59`（2 条）**断言该改**；#7 `graph.h:1082`（1 条）**断言该改**（同一条件两份文本打架：计划要的 GUARD 措辞 vs Debug-only 的 "GCGraph node-body lookup…"）。
- **21 条 `stdlib.fault`**：红因是**安装目录不叫 `out/latest`**（Debug 跑出 `(math)/home/.../out/debug/stdlib/math.cml:506:32: [Error]: clamp needs lo <= hi`），程序诊断完全正确 ⇒ **条目该改**（与 `-Build` 配置无关的写法），不是缺陷。
- **11 条另 7 种形状**：该修 8（json 深度 2 条 SIGSEGV、autodiff capture 2、rules 静默 SIGSEGV 2、transpose 1 `LAW_APPLIED add_t/:op/add_d`、commit_checks 1）；该改 3（`kernels.fvm`/`kernels_expanded.fvm` golden、`gelu_grad.bits` 哈希 `ce7b689a14c0…`→`7d29df4309e8…`，**前提是指认哪笔改动移动了它，未核**）。
- **分账（复算过）**：**该改 27** = #6 2 + #7 1 + 21 条条目 + 3 条 golden/哈希（前提未核）；**该修 100** = 7 根 92 + 11 条里的 8，其中**已修 80**、**待修 20**（#3B 残部 4、#4 8、json 2、rules SIGSEGV 2、autodiff 2、transpose 1、commit_checks 1）。27+100=127。
- **枝归因**：`lane/ast-parent-fix`（`a5a32cb642`）→ #1；`lane/witness-frame-order` → #2；`#3A` 内容 `a356c4f23e` 在当尖。`lane/debug-reds-type-cast`/`lane/debug-reds-fixes`/`lane/jit-len-fix`/`lane/debugger-const-display` **本地与远端都查不到** ⇒ **#3B、#4、#6、#7 没有任何枝动过**。
- **未核（如实标）**：① #3B 确切剩余条数（未逐名重跑 Debug）；② 3 条 tensor golden 被哪笔移动；③ #6 里 `uri` 为空的确切来路（不影响"断言站不住"）。第 8 个根 `frame.h(154)` 单列、不计入 127。
- **谁修**（交回原文）：#4 → `modules/rewrite/module.cpp` 补 `RootScope`（消息已给位置与生命周期）；#3B → `func.cpp:41` 补 `code()==Function` 守卫 + 诊断；json 2 → parser；rules SIGSEGV 2 → rules；transpose 1 → transforms；commit_checks 1 → `opt::cse`；**该改 27 条与"该修"分开开票**。

## 2026-12-02 16:05（协调者）

- `lane/debug-reds-fixes` 已落车（`7920517b21`，两笔：`d613c9c8f1` tensor 收缩位与两单元同值、`ac9bc5dc35` #7 的 Debug-only 断言删掉）。
- **Debug 已知红表改版依据**：树 `84d6755c0b` 的 127 条红 → `4991794e56` + 本枝两笔上的 **13 条红**（`[SUMMARY] total 8612 / pass 5086 / fail 13 / skip 3511`）。
  - 114 条不再红：**77 条真转绿**（本枝 4 条 = `gelu_grad.bits`、`kernels`、`kernels_expanded`、`runtime.invariants.node_body_of_a_node_without_one_is_refused`；其余 73 条由 `lane/debug-reds-entries` 的 21 条 `stdlib.fault`、原 #4 的 8 条 `rules`、#1/#2/#3A/#5 各批修掉），**40 条是探针计划整份删除**（单列、不计修复）。
  - 13 条逐名定性：10 条仍红各有去向（2 autodiff→引擎删除线、2 json→`D-1202-097` 冻结后修、2 rules→`bench` pass 词待 `-StackTrace`、2 pass_as_value→#6 冻结前不动、1 commit_checks→`opt::cse` 越界检查抓对了、1 transpose→决策者子代理）；3 条新红均非本枝（`runtime.pass_call.run_after_opt`=#6 同一断言、故 #6 验收按 3 条；`compile.long_expression.var_chain_200`=编译器栈 `7711/8188 KiB`；`registry.verify_ops`=注册表待重生成）。
- 本枝对红表的唯一两处作用：tensor 三条的位不再随构建/单元变（Debug 与 Release 同一份金标准、同一串 digest，逐字节相同）；#7 由 GUARD 作唯一说法。
- 读数页（未进仓）：`D:\Temp\task-dd-member\debug-reds-after-diff.cn.md`（三列表）、`debug-reds-fixes-handback.cn.md`（含 §9 结论）。

## 2026-12-02 19:20（协调者）三个根改判"当尖已结"

- **读数**：`dev-release` 在合了 `integration-mirror 3b1149324c` 的 **Debug** 树上逐名跑：**根 #5 的 4 条**（`rules.from_functions`、`rules.greedy`、`opt.rewrite_application.abandoned_leaves_nothing`、`opt.savepoint.rewrite_and_round`）**全过**，`nn.mnist` 也过；**根 #3 的 12 条**与**根 #4 的 8 条 `rules.*`** 同树全过（#4 逐条耗时 4.38 s / 2.85 s / 935.62 ms / 689.32 ms / 1.13 s / 307.18 ms / 1.03 s / 496.38 ms）。
- **改判**：判定页 `internal/reports/2026-12-02-debug-reds-verdict.cn.md` 里 `#5` 与 `#4` 改"**当尖已结**"、`#3` 残部改"当尖已结、`func.cpp` 守卫不需要"；`nn.mnist` **不列新红**；`D-1202-193` 里"#5 未结"的改判**作废**（旧底树上的红是**底太旧**）。
- **总数**：判成"该修"的 100 条里 **已修 88 / 待修 12**（#3B 残部 4、json 深度 2、rules 静默 SIGSEGV 2、autodiff capture 2、transpose 1、commit_checks 1）。

## 2026-12-11 12:43–12:47（协调者摘要）`895` 结案：两条取数口径

- **口径一（怎么数"消失"）**：按 `origin` id 取差集，名字只作显示。两张图各取 `std::jgir` 的 `origin` 字段（`src/stdlib/std/gir/json/gir.cpp:494-509`，与调试器 `SourceLoc` 同一套 id），差集就是"消失"。**不能用 `std::jgir canonical=true`**：那是另一份文档（`gir.cpp:164-171` `dumpCanonicalRuntimeGraph`），一个 `origin` 都没有（实测 `"origin"` 命中 0）——它的用途是"两张图逐字节比"（如 `952` 的模块缓存判据）。**同一个开关在两个活里用途相反**，别混。`-RunCamel` 是只读取数面（一次一个调用，必带 `-Build release`）。
- **口径二（组 1 的等式）**：`消失 67（程序侧 57 / 库侧 10）/ 本趟读数为空 / 未取到 67 / 无声 未定`。程序 `test/cases/opt/inline_cycle/seed23_fold_inline_within_call.cml`，`std::jgir` 前 557 个 `origin`、后 490 个、`kept 490`、`born 0`；库侧 10 个都是 `prelude.cml` 的 `:1365/:1374/:1409/:1435`（本来就不该出现在用户程序的调试视角里，故分列报）。**"读数为空"的原因是对象不存在，不是量出来的 0。**
- **"无声未定"的原因**：**pass 的接口里没有"给我一条记录"这个位**（不是"生成了没人读"）。`src/stdlib/rewrite/module.cpp:1189` 的 `applyRewrite(..., RewriteRecord *record = nullptr, ...)`，`:1196` 是唯一把 `record->steps` 接成 `RewriteLog` 的地方，而 `applyRewrite` 只有 `:1294`/`:1356` 两个调用点；Camel 的 `opt::*` 只是转发链（`src/stdlib/opt.cml:723`：`inline -> fold -> cse -> rewrite_rules<rules: laws, strict: safe_fp> -> dce`，参数里没有 `explain`）；C++ 遍侧 `RewriteRecord`/`RewriteLog` 0 命中（`src/kernel/include/camel/passes`、`src/passes`）。调试器只从帧里的 `rewrite::Proof` 值读记录（`src/tools/debugger/src/core/explain.cpp` 的 `proofOf`），程序没跑 `rewrite::run(..., explain: true)` 就没有；`draft_edit` 的编辑记录调试器根本不认识（`git grep 'edit|Edit' -- src/tools/debugger` 0 命中）⇒ **产品缺陷"跑优化的人看不到改写记录"，落点是接口**（`passes/` + `rewrite` + `draft` + 调试器四处），归 `C-1210-894`（该卡的说法是"编辑接口在替换/合并/复制/删除时总是记下改写"，且不靠 `explain: true` 这个可选出参），**不是 `895` 的一笔**。
- **前 3 条"本组无消失来源"是复现，不是判断**：`test/plans/feat/opt/inline_cycle.plan.toml` 的 `reference/fold_then_inline/splice_place` 用 `seed23_fold_inline.cml`，前端 `error[SemanticDiag::ClosureAssignsCapturedName] 0x03000213` 拒在 `:100:9`（`'v37' is assigned inside a closure`），一个遍没跑、图没建；计划作者自己在 `:83-93` 写过同一句话——这里是"复现了作者写下的"，不是"读出来的"。
- **读数凭证**：`-RunCamel` 四趟（`seed23_fold_inline.cml std::gir`、`within_call` 显示形态 before/after、`canonical` before/after 两趟作废），`BUILD_EXIT=0`、`BUILD_SECONDS=15.1`、`TREE_STATE=clean` 前后、**无 `restored … discarding` 行**；`load1` 31（>8）⇒ 时长不参与比较，只作"这趟跑了"的凭证。
- **组 2（`defun` 25 条）不铺**：`std::defunctionalize` 走同一处接口、同一缺口，铺了会是 25 个"对象不存在"。`895` 排在 `894` 之后，判据仍用三组读数。