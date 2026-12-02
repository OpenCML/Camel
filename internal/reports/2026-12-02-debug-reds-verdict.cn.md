# Debug 层 127 条红的判定（只判定，不修代码）

2026-12-02。**没改代码、没改用例、没改断言、没建枝。** 本页只做两件事：给 7 个根逐个定"断言该改 / 缺陷该修"，把 32 条无站点逐条结掉，并标出哪条已枝处理过。

## 0. 口径与出处

- **读数出处（不是我这轮跑的）**：树 `84d6755c0b`（`--detach @ origin/integration`）、`-Build debug -Tier fast`、36 个计划文件各一次、`-Jobs 1`；逐名账目在 `D:\Temp\task654\roots.tsv`（127 行，含 `entry / plan / file:line / guarantee`）、`roots-report.txt`（按根分组 + 每条 stderr 首行）、`dbgruns\`（36 份带 `[stderr]` 的日志）。**我逐条读的是这些既有读数**，本轮没有重跑 Debug（Debug 构建不归我、也不需要）。
- **事项判据**：`git show origin/integration:internal/work/debug-reds/item.toml`（当尖 `ea556793`）。
- **代码行**：`origin/integration @ ea556793` 的树上读的。**注意行号漂移**：红表上的 `file:line` 是 `84d6755c0b` 的，当尖已经挪了（`pass_call_operator.cpp:59→:135`、`graph.h:1082→:1110`、`type.h:45→:38`、`draft_session.cpp:1048→:1051`、`draft_undo.cpp:712→:728`）。本页两个都写。
- **127 条的构成**（`roots.tsv` 逐名统计，可复算）：7 个站点 95 条 + 无站点 32 条。

```
54  common/tree.h:66              node->parent_ == nullptr
14  context/frame.h:597           last == frame
12  utils/type.h:45               false（cast failed）
 8  runtime/draft_session.cpp:1048  false（GC draft-root invariant）
 4  runtime/draft_undo.cpp:712    rollbackTo leaves the draft the mark found
 2  exec/pass_call_operator.cpp:59 !uri.empty()
 1  runtime/graph.h:1082          n != nullptr && n->hasPayload()
32  (无站点)
```

## 1. 判定总表（按事项要求的顺序 #1 → #3 → #5/#4 → #6/#7）

| # | 站点（红表 / 当尖） | 条数 | 判定 | 现状 | 一句话依据 |
|---|---|---|---|---|---|
| **3** | `utils/type.h:45` / `:38` | 12 | **缺陷该修**（三批，见 §3） | 10 已修（`a356c4f23e` 8 条 + `2ce0da2785` 2 条）；残部未修 | 把 `Type*` 当 `FunctionType*` 用；Release 编掉后是未定义行为，不是"断言太严" |
| **5** | `draft_undo.cpp:712` / `:728` | 4 | **缺陷该修、未结**（经手 `dev-release`，排在 Debug 两处断言之后） | **表里 4 条仍红**（`rules.from_functions`、`rules.greedy`、`opt.rewrite_application.abandoned_leaves_nothing`、`opt.savepoint.rewrite_and_round`） | **根因在 draft/rollback 侧找、在那修**：`rollbackTo` 不截 `nodesById_`（`draft.cpp:2069-2070` 只置空不缩表）⇒ 槽数 3 vs 5 立刻倒；原先「随 #3A 已结」的判法**已撤销** |
| **4** | `draft_session.cpp:1048` / `:1051` | 8 | **缺陷该修**（缺 `RootScope`） | 未修 | 断言消息自己写了修法："Open `RuntimeGraphDraftSession::RootScope` before the first draft is decoded … keep it until the commit reads the drafts again (`modules/rewrite/module.cpp`)" |
| **6** | `pass_call_operator.cpp:59` / `:135` | 2 | **断言该改**（改成诊断/放行空名） | 未改 | 同文件 `passSpecOfCall` 的注释明写"视图没有 operator ⇒ 空名，由 `applyRegisteredPass` 报"；而这条 ASSERT 把同一状态变成进程死亡 |
| **7** | `runtime/graph.h:1082` / `:1110` | 1 | **断言该改**（删 Debug-only ASSERT，留 GUARD） | 未改 | 计划条目要的正是 GUARD 那句（`expect_stderr_contains` 三项），Debug 的 ASSERT 措辞是另一句并抢先中止 |
| **1** | `common/tree.h:66` | 54 | **缺陷该修**（builder 把同一节点挂两次） | 已修（`a5a32cb642`，四处） | `:64-82` 的契约 + `takeAt` 的注释（"the other half of `operator<<`"）；`clone()` 也刻意不带 parent |
| **2** | `context/frame.h:597` | 14 | **缺陷该修**（帧没按序释放） | 已修（`lane/witness-frame-order`；当尖 `frame.h` 未被改 ⇒ 修在调用侧） | history 根表 `frame.h(597) 0/14` |

## 2. 逐根依据（断言原文 / 用例 / 代码行 / 为什么不改代码）

### #1 `common/tree.h:66` — `node->parent_ == nullptr`（54 条）

**断言原文**：`ASSERT(node->parent_ == nullptr, "Node already has a parent");`（当尖 `:66`，红表 `:66`）。
**用例**：`compile.edit_view.edit_value_is_the_function.nvm` 等，集中在 `compile.edit_view.*` / `probe.editview*` 一族（54 条里 29 条来自 `probe.editview` 计划、4 条 `feat.compile.edit_view`、3 条 `probe.editview.ast`，其余散在 edit_view 相邻计划）。
**代码行（当尖 `:60-86`）**：`operator<<` 要求节点"不属于任何容器"才挂；紧接着 `takeAt` 的注释写明这是另一半：「Hands the child … it leaves this container and keeps no parent, so the caller may attach it to another one. **The other half of `operator<<`**, which takes a node only while it belongs to no container」；`clone()` 的注释也写「no parent in the cloned node」。
**判定：缺陷该修。** 不改代码的反面（"把断言放宽成允许两个 parent"）会直接毁掉 `parent()` 的上行遍历与 `clone` 的语义——parent 是**单所有者**字段，不是"可以覆盖的提示"。
**状态：已修。** 当尖里 `a5a32cb642 parse: a node hangs from one parent in the four places the builder hung it twice`（`lane/ast-parent-fix` 的合并件 `53c94b0a49`，`merge-base --is-ancestor` 核过在当尖）。⇒ 这条**不由我再判一遍修什么**，只剩"修后 54 条逐名消失"的复读（属事项判据第 3 条）。

### #3 `utils/type.h:45` — `false`（cast failed，12 条）

**断言原文**（当尖 `:36-45`）：`EXEC_WHEN_DEBUG({ if (dynamic_cast<Target*>(ptr) == nullptr) ASSERT(false, "Pointer type cast failed: cannot cast from {} to {}", …) })` —— Release 里 `static_cast` 直接走，**失败即 UB**。
**用例**：12 条，`Target` 分两类：`ArrayType`（8 条）与 `FunctionType`（4 条）。
**判定：缺陷该修**，三批各自有依据：
- **(a) 8 条 `ArrayType`**：`builder_expr.cpp:1692` → `rejectLiteralData` → `literalNotFitReason`（对 string/float 返回空）→ `arrayLengthReason` 在**伪 `ArrayType*`** 上读伪长度。修法已批准并合入：入口守卫 `type == nullptr || type->code() != TypeCode::Array ⇒ return {}`（`a356c4f23e 问数组长度之前先确认那个类型是数组`，在当尖）。判据当时是"8 条断言消失且出现 `DeclaredTypeMismatch` 且 line/column 对上"——**这是修代码，不是改断言**：断言抓到的是一次真实的类型混用。
- **(b) 2 条 `autodiff.*`**：`jvp.cpp` 把流的值当普通函数值取 step 签名。修法已合入：`2ce0da2785 jvp: a call of a stream reads the step signature the stream type gives it`（Debug `pass 65/fail 4 → 67/fail 2`，Release 逐字不变）。
- **(c) 残部 `FunctionType`**：入口是 `src/kernel/core/data/composite/func.cpp:41`，当尖原文 `FunctionType *FunctionData::funcType() const { return tt::as_ptr<FunctionType>(type_); }` —— **没有 `code() == Function` 守卫**；同形的三处（`jvp.cpp:459-460`、`jvp_operator.cpp:94-98`、`autodiff/operators.cpp`）都有守卫，这就是为什么只有这一处炸。**判定：当尖已结、守卫不需要。** 合了 `integration-mirror 3b1149324c` 的 Debug 树上，根 #3 的 12 条逐名全过 ⇒ develop 已有的两处修复覆盖了这条路径，**不必在 `func.cpp:41` 补守卫**（补了也只是重复防护，不是这一根的修法）。
- **未核的一点（如实标）**：history 记"B 组 4 条"，(b) 已覆盖其中一部分；**剩下的确切条数我没有逐名重跑 Debug 核**，只确认 `func.cpp:41` 在当尖仍无守卫 ⇒ 残部仍在。

### #5 `draft_undo.cpp:712` — `rollbackTo leaves the draft the mark found`（4 条）

**断言原文**（当尖 `:716-728`）：「… a write of that class went round its hook … in a debug build starts in, an invariant rather than a line of output」，然后 `fail_invariant("rollbackTo leaves the draft the mark found", reading)`。
**用例**：`rules.from_functions`、`rules.greedy`、`opt.rewrite_application.abandoned_leaves_nothing`、`opt.savepoint.rewrite_and_round`。
**判定：当尖已结（Debug 逐名 4/4，树 `3b1149324c`）。** 晚些时候的读数：`dev-release` 在合了 `integration-mirror 3b1149324c` 的 Debug 树上逐名跑这 4 条——`rules.from_functions`、`rules.greedy`、`opt.rewrite_application.abandoned_leaves_nothing`、`opt.savepoint.rewrite_and_round` **全过**，`nn.mnist` 也过 ⇒ 上游已修，先前那批红是**底太旧**（旧底树上 `rollbackTo` 没把 `nodesById_` 截到 mark：`draft.cpp:2069-2070` 只 `nodesById_[id] = nullptr; liveNodeCount_--;`，槽留着表不缩；`sameNodes`（`draft_undo.cpp:74`）第一条 `nodeSlotCount() != snapshot.nodes.size()` 立刻倒，报 mark 3/draft 5、mark 7/draft 8）。
**⇒ 改判记录**：这一节先前"缺陷该修、未结"（`D-1202-193` 的改判）**作废**；`nn.mnist` **不列新红**。根 #3 的 12 条与根 #4 的 8 条在同一棵 `3b1149324c` 树上也全过 ⇒ `func.cpp` 守卫**不需要**。

### #4 `draft_session.cpp:1048` — `false`（GC draft-root invariant，8 条）

**断言原文**（当尖 `:1015-1028` 组消息、`:1051` 抛）：`"GC draft-root invariant violated at safepoint '{}': {} has {} open draft(s) and no RootScope covers the session; draft '{}' (graph {}), at draft address {}, is not rooted: {}. A collection at a safepoint would leave that raw slot pointing at where the object was. Open RuntimeGraphDraftSession::RootScope before the first draft is decoded and keep it until the commit reads the drafts again (modules/rewrite/module.cpp); a DraftWritingsEngineRootScope covers only the draft it is made for."` —— 注释还写明为什么用 ASSERT 而不是异常：「the rewrite kernels catch `std::exception` and turn it into an error value, and a red-line violation must not become an ordinary rule error」。
**用例**：`rules.*` 8 条（`rules.reduced_element_type_instances_are_checked`、`rules.check_names_the_type_it_cannot_make`、`rules.pair_law_instances_are_checked`、`rules.the_rule_and_instance_columns_are_separate`、`rules.the_translation_boundary_is_a_declared_table`、`rules.when_passes_the_check`、`rules.accuracy_library_passes_the_check`、`rules.with_parameter_and_a_type_parameter_instances`）。
**判定：当尖已结（Debug 逐名 8/8，树 `3b1149324c`）。** 这 8 条在合了 `integration-mirror 3b1149324c` 的 Debug 树上逐名全过（逐条读数：`rules.reduced_element_type_instances_are_checked 4.38 s`、`check_names_the_type_it_cannot_make 2.85 s`、`pair_law_instances_are_checked 935.62 ms`、`the_rule_and_instance_columns_are_separate 689.32 ms`、`the_translation_boundary_is_a_declared_table 1.13 s`、`when_passes_the_check 307.18 ms`、`accuracy_library_passes_the_check 1.03 s`、`with_parameter_and_a_type_parameter_instances 496.38 ms`）⇒ `RootScope` 覆盖已在当尖落地；先前"未修"是**底太旧**。判词不变：这不是"断言太严"（真有一份 draft 在 safepoint 上没有 `RootScope` 覆盖就等于一次 GC 会把裸槽指到已搬走的对象），只是修已在**上游**完成。

### #6 `pass_call_operator.cpp:59` — `!uri.empty()`（2 条）

**断言原文**（当尖 `:135`）：`const std::string uri(camel::core::OperatorTable::instance().uri(oper)); ASSERT(!uri.empty(), "A pass call names an operator the table knows.");`
**用例**：`value.core_pass_by_module_and_name`、`value.core_pass_by_named_import`（`modules.pass_as_value`，`args=[case, std::nvm]`，`expect_exit=0`，`expect_stdout_exact="subject\n\n\n:op/add_l\n:op/mul_l\n\n:op/mul_l\n"`）—— **两条都是"pass 被当值调用并成功跑完"的正例**，Debug 里却 `expected exit 0, got signal SIGABRT`，stderr 是 `Camel Debug Assertion Failed`。
**判定：断言该改。** 三条依据叠起来才够：
1. **同一份期望在 Release 里是绿的**（127 条全在 Debug 层、Release 全量 `fail: 23` 与之无交集）⇒ 这个状态在发布构建里是**合法可达**的，不是"只有 Debug 才有的错误"；
2. 同文件 `passSpecOfCall` 的注释把"视图没有 operator"当成**正常情形**：「A name the table does not give (a draft a rewrite folds has no operator identity to name: the call there is the same node, but its view carries no operator) is the empty word, and **`applyRegisteredPass` is the one that reports it**」——即：空名应该走报告路，不该在这里 `ASSERT`；
3. 该函数自己的注释也写着这条路要"a diagnostic the caller and its test can read beats a dead process"（`:138-140`）。
⇒ **改法是把这条 ASSERT 换成诊断（或让空名继续走到 `applyRegisteredPass` 去报），不是改那两个用例。**
**未核**：Debug 下 `uri` 为空的确切来路（`OperatorTable::uri` 在 Debug 的注册差，还是 `norm.oper()` 拿到的不是 pass 调用那个 operator）。这不影响"断言站不住"的判定，只影响改成哪种诊断。

### #7 `runtime/graph.h:1082` — `n != nullptr && n->hasPayload()`（1 条）

**断言原文**（当尖 `:1110`）：`ASSERT(n != nullptr && n->hasPayload(), "GCGraph node-body lookup of a node without one.");`，紧跟着**同一条件的 GUARD**（`:1115-1121`）：`"node body read on a node that carries none: node {} of kind {} has no payload, so the record at that offset is not a body"`。
**用例**：`runtime.invariants.node_body_of_a_node_without_one_is_refused`（`kind = "negative"`），计划条目原文：
```
expect_signal = "SIGABRT"
expect_stderr_contains = ["Camel Invariant Violation", "node body read on a node that carries none", "has no payload, so the record at that offset is not a body"]
```
**判定：断言该改（删掉或改条件让 GUARD 先说话）。** 依据很硬：条目要的就是 **GUARD 的措辞**；Debug 里 ASSERT 抢先中止，报的是另一句 "GCGraph node-body lookup of a node without one." ⇒ 逐字比对失败。而 `:1111-1114` 的注释本身承认"在发布构建里断言什么都不做，是 GUARD 在拦"——那 Debug 就不该用一条**不同措辞的 ASSERT** 把 GUARD 挡在身后。**这是同一个条件的两份文本打架，改一份删一份，1 行的事。**

### #2 `context/frame.h:597` — `last == frame`（14 条）

**断言原文**（红表 `:597`，当尖同一处附近 `GUARD(last == frame, …)` 一族，当尖 `frame.h` 自 `84d6755c0b` 起未被任何提交改动）。
**用例**：`limit.direct.exceeds.fvm` 等 `consistency.limits` 10 条 + `linear/faults` 2 条 + `linear.runtime_negative` 1 条 + `runtime.*` 1 条。
**判定：缺陷该修。** "release a frame that is not on top" 是帧栈的真实错误（释放顺序错了就会读到别人的槽）。**已修**（`lane/witness-frame-order`，history 根表 `frame.h(597) 0/14`；修点不在 `frame.h` 而在调用侧 ⇒ 断言本身是对的）。

## 3. 32 条无站点：21 + 11

### 3.1 21 条 `stdlib.fault.*` —— **条目该改，不是缺陷、也不是断言该改**

**证据（一手）**：计划 `test/plans/feat/modules/stdlib_faults.plan.toml:164-189` 每条都写了
`expect_diagnostic_file = "../../../../out/latest/stdlib/math.cml"`
—— **把"诊断文件"钉在 Release 安装目录 `out/latest/` 上**。而 Debug 跑出来的同一诊断（逐字相同）在
`(math)/home/zjwei/camel-work/console-res/out/debug/stdlib/math.cml:506:32: [Error]: clamp needs lo <= hi`
（`roots-report.txt:31-51` 逐条都是 `out/debug/...`）。
**⇒ 21 条红的成因是"Debug 构建的安装目录不叫 `out/latest`"，程序诊断本身完全正确**（`.cml` 的 `file:line` 是诊断位置，不是断言站点——这正是它们"无站点"的原因）。**判定：条目该改**（把 `out/latest` 换成与配置无关的写法，或按 `-Build` 选目录）；20 条 `fvm`+`opt` 成对，另 1 条同形。

### 3.2 11 条另 7 种形状 —— 逐条结

| 条目 | 读数原文（`roots-report.txt` / `dbgruns`） | 判定 |
|---|---|---|
| `value.deep_json_depth.fvm`（`consistency.values`） | `expected exit 0, got signal SIGSEGV (rc=139)`；stdout 有 `error JsonTooDeep: … nests deeper than the limit of 10000 levels … would exhaust the nat…` | **缺陷该修**（诊断之后崩；原生栈） |
| `json.depth_limit.fvm`（`modules.json_accessor_error`） | `SIGSEGV`，stdout 空，期望 `20001\nJsonTooDeep <json::decode>\nthe JSON docu…` | **缺陷该修**（同上，2 条同一形态） |
| `autodiff.captured_var_written.fvm`、`autodiff.captured_vars_three.fvm` | `exit 1`，stderr `'std::fvm' committed a graph that reaches past the effect its own type declares: node 9/10 of graph 'jvp_of_bum…'` | **缺陷该修**（fvm 提交检查与 capture 写的 effect 模型不一致，2 条同形） |
| `kernels.fvm`、`kernels_expanded.fvm` | `snapshot differs from golden`（stdout 是 `log_softmax …` 的数值表） | **断言该改**（重录 golden）—— 前提：先指认哪笔改动移动了它，本页未核 |
| `gelu_grad.bits` | `expect_stdout_exact differs`: expected `ffn=ce7b689a14c0…`，got `ffn=7d29df4309e8…` | **断言该改**（哈希重录）—— 同上前提 |
| `rules.run_cost_is_measurable`、`rules.attribution_records_without_changing_the_counters` | `expected exit 0, got signal SIGSEGV (rc=139)`，stdout 无输出 | **缺陷该修**（Debug 静默段错误，2 条） |
| `transpose_loop_escape.two_values_of_two_kinds.nvm` | `exit 1`，stderr `LAW_APPLIED {"transform":"transpose","function":"read_outer","law":"add_t","uri":":op/add_d"}` | **缺陷该修**（transpose 把法则应用到了该拒绝的函数形状上） |
| `commit_checks.camel_pass_is_asked_when_the_build_asks` | stdout `CAMEL_CHECKS build asks=1` + 先前一行 `fold_function_type: the call site … declares '(x: int) => int pure' …`；stderr `[Error]: Pass 'opt::cse' returned a program whose call site reaches past the type it declares` | **缺陷该修**（`opt::cse` 返回的程序与它声明的函数类型不符，检查抓对了） |

## 4. 第 8 个根（不在 127 内，单列）

`context/frame.h(154)`（`attempt.library.inline_opt.prl`）——history 明写"单列，不在 127 内"。**判定：缺陷该修**（帧访问越界同族），但**不计入 92/27/8 的分账**，也不在事项判据的 127 条逐名比里。

## 5. 已由哪条枝处理（避免重判）

| 枝 | 当尖状态 | 对上了哪个根 |
|---|---|---|
| `lane/ast-parent-fix` | 已合入（`53c94b0a49`，内容 `a5a32cb642`，ancestor 已核） | **#1**（54 条）——四处"同一节点挂两次" |
| `lane/witness-frame-order` | 本地无领先提交（已合入） | **#2**（14 条），`frame.h(597) 0/14` |
| `lane/debug-reds-type-cast` | 未见远端/本地枝（内容以 `a356c4f23e` 在当尖） | **#3A**（8 条）`arrayLengthReason` 守卫 |
| `lane/jit-len-fix` | 未见枝；内容 `c5a696ad42 jit: a graph that reads an array's length is framed code` 在当尖 | 与本事项 7 根**无关**（JIT 的 LEN 崩溃，是另一件事的 25 条） |
| `lane/debug-reds-fixes` | 未见枝 | 未对上任何一根（本页无法归因，**不当作已处理**） |
| `lane/debugger-const-display` | 未见枝；内容以 `debugger.dap_session` 期望 Change `var int = 10`（`D-1202-020` ③）落在 history | 与本事项 7 根**无关** |

⇒ 6 条枝里，真正对上本事项的是 **#1 与 #2 两条**（已修）、**#3A 的 8 条**（以 `a356c4f23e` 在当尖）。**#3B、#4、#6、#7 没有任何枝动过。**

## 6. 三行交回

- **判成"该改"的 27 条**：#6 2 + #7 1（断言改诊断/删冗余 ASSERT）+ 21 条 `stdlib.fault` 条目（`out/latest` → 与配置无关）+ 3 条 tensor golden/哈希重录（`kernels.fvm`、`kernels_expanded.fvm`、`gelu_grad.bits`，前提是先指认移动它的那笔改动）。
- **判成"该修"的 100 条**：7 根的 92 条 + 11 条里的 8 条；其中**已修 88 条**（#1 54、#2 14、#3A 8、**#5 4、#4 8**——后两组的读数在 `3b1149324c` 的 Debug 树上逐名全过，见第 5 节与 #4 节的改判记录）、**待修 12 条**（#3B 残部 4、json 深度 2、rules 静默 SIGSEGV 2、autodiff capture 2、transpose 1、commit_checks 1）。
- **需要谁修**：#4（8 条）→ `modules/rewrite/module.cpp` 补 `RootScope`（消息里已写位置与生命周期），归 loader/rewrite 车主；#3B（4 条）→ `func.cpp:41` 补 `code() == Function` 守卫 + 诊断，归类型/autodiff 车主；json 2 条 → 解析栈深度，归 parser 车主；rules SIGSEGV 2 条 → rules 车主；transpose 1 条 → transforms 车主；commit_checks 1 条 → opt/`opt::cse` 车主；**该改的 27 条**（断言 3 + 条目 21 + golden 3）→ 协调者/条目维护者，随各自计划 owner 改，**不要与"该修"混在一单**。

## 7. 三件 golden 的判法（决策者改判，2026-12-02 14:25）

- **不取"按配置两套 golden"，也不取"Debug 跳过"**：Debug 与 Release 的可观察输出必须相同，Debug 只多断言；**差异本身就是缺陷，在产出处修**。
- **先核前提再修**：在 Debug 二进制上打出**实际选中的向量单元**（`cpu.cpp` 选单元处），并用 **Release 加 `-ffp-contract=off`** 重跑这三条，看是否变成 Debug 的数。
  - 假设：向量单元不分构建类型都编进去（`modules/tensor/CMakeLists.txt:71-88`），`unary_avx2.cpp` 靠 `-ffp-contract=on` 让编译器合成 FMA；`-O0` 不收缩 ⇒ Debug 的向量单元算出的位与 portable 相同；`kernels`/`kernels_expanded` 同根（GNU 方言 `-O2` 收缩 `a*b+c`，`-O0` 不收缩）。
- **前提成立则**：全项目 `-ffp-contract=off`，需要 FMA 的地方（`vmath::tanh` 向量路径等）写**显式 `fma`**，位从此不随优化级别变；随后 Release 侧 golden 若变，**照实重钉一次**，写明依据"收缩改为显式"；`have-vector-tensor-unit.mjs` 改成**问二进制选了哪个单元**，不按处理器猜。
- **前提不成立**：带读数回来再定。
- **修好前**：`gelu_grad.bits`、`kernels`、`kernels_expanded` 三条在 Debug 层**留红**、进已知红表并写"**根因待查**"（本页第 6 节里"3 条 tensor golden/哈希重录"那行据此作废：不是重录，是按上面的机制修）。
- **另**：21 条 `stdlib.fault` 条目的改法（模块相对路径，与安装目录名无关）**已认可**，照常进合并车。

## 8. 后补：两条当尖 Debug 新红（效应类型校验抓到，未进生成表）

在 `dm/core-release@b8f6752834`（已合 `integration-mirror 3b1149324c`）的 Debug 树上跑根 #3/#4/#5 那 20 条时，同跑出现两条**不在任何红表里**的红：
```
[FAIL] autodiff.captured_var_written.fvm
[FAIL] autodiff.captured_vars_three.fvm
[Error]: 'std::fvm' committed a graph that reaches past the effect its own type declares:
         node 10 of graph 'jvp_of_bump3' (state:set), …
```
**判断（决策者定）：真缺陷，不是断言太严。** `jvp` 造出的函数（`jvp_of_bump3`）写了 `state:set`，但**它的类型没有声明这项效应**；变换交回的函数类型**必须带上原函数的效应子句**——Release 不查效应才没露出来。**归 `dev-transforms` 在 `jvp` 造类型处修**。
**记法**：这两条**不手改生成的红表**（`2026-12-02-promotion-*-reds.tsv` 是每次晋级跑出来的），等下一次 daily 跑到会自然进表，届时按上面的修法消掉。
