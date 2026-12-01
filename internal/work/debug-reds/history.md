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
| 5 | `camel/runtime/draft_undo.cpp(712)` | `Guarantee : rollbackTo leaves the draft the mark found`（`the nodes did not come back … a write of that class went round its hook`） | **4** | `rules.from_functions`、`rules.greedy`、`opt.rewrite_application.abandoned_leaves_nothing` |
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

**⇒ 根表**：`tree.h(66)` 54/54、`frame.h(597)` 0/14、`type.h(45)` 4/12、`draft_session.cpp(1048)` 8/8、~~`draft_undo.cpp(712)`~~ 4/0（并入 `type.h(45)`）、`pass_call_operator.cpp(59)` 2/2、`graph.h(1082)` 1/1、无站点 32/32；合计 127 → **101**。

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
