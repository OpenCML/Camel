# Debug 账目三格：#3 真修一处，#1 与 #2 当尖复核为绿

2026-12-01。读数的树与提交在每节"出处"里点名。

## 0. 总判

三格里只有 **#3 是真修一处**（提交 `44956e0136`，rebase 之前是 `fed249c7df`）；**#1 与 #2 是"当尖复核为绿、无提交"**。

账目（`internal/work/debug-reds/history.md`）记的 127 条 Debug 红是**串行**读的：36 个计划文件逐个跑，`-Jobs 1`。此后有一次整层 `-Jobs 8` 读数是 97 条（其中 53 条撞 `camel/common/tree.h(66)`），**这一跑不可比，不得当证据**：同一批用例串行单计划全绿；那一跑的日志自己写着

```
[load] WARNING: 1m load 71.28 > 8 -- readings taken now are not comparable to quiet-host readings
[camel-remote] run 44456-20261201132555: … overlapping start [120480-20261201132354:plan, 123424-…:plan]
w9-push-guard exit 1 (transfer 4.7 s, wait 0.0 s, build 17.7 s, plan 895.8 s, load (min 1m) 71.28; total 919 s)
```

口径：**整层 Debug 读数一律串行（`-Jobs 1`）**。Debug 断言与并发放一起，读出来的既不是账目的口径，也不是任何人的口径。

## 1. #3 一处真修：被调值是流时，读它给的 step 签名

### 判据

`autodiff.loop_collect_range.fvm` 与 `autodiff.loop_branch_in_machine.fvm` 在 Debug 由 `SIGABRT` 转 `PASS`；Release 快层无新红。

### 读数原文

改前（树 `4ec44f6d7a`），`test/plans/feat/modules/autodiff_library_reverse.plan.toml`，Debug：

```
[SUMMARY] total: 128, pass: 65, fail: 4, skip: 59, back end not selected: 59 (jit,nvm), killed by a signal: 2
RUN_EXIT=1
```

两条的尸体原文：

```
[INFO] expected exit 0, got signal SIGABRT (rc=134, …)
Camel Debug Assertion Failed:
    Location    : ../src/kernel/include/camel/utils/type.h(45)
    Function    : Target *TypeTraits::as_ptr(Source *) [Target = camel::core::type::FunctionType, Source = camel::core::type::Type]
    Expression  : false
    Suggestion  : Pointer type cast failed: cannot cast from N5camel4core4type4TypeE to N5camel4core4type12FunctionTypeE
```

定位用的探针读数（探针随后撤净，未进提交）：

```
PROBE cast-fail ../src/stdlib/transforms/jvp.cpp:4029 from=N5camel4core4type4TypeE to=N5camel4core4type12FunctionTypeE dynamic=N5camel4core4type10StreamTypeE
```

改后（树 `fed249c7df`）：

```
[SUMMARY] total: 128, pass: 67, fail: 2, skip: 59, back end not selected: 59 (jit,nvm)
RUN_EXIT=1
```

剩下的 2 条是 `autodiff.captured_var_written.fvm` 与 `autodiff.captured_vars_three.fvm`，改前改后同一个形态（effect containment：`'std::fvm' committed a graph that reaches past the effect its own type declares: node 9 of graph 'jvp_of_bump' (state:set)`），不在这一格里。

Release 同一计划：改前 `[SUMMARY] total: 128, pass: 69, fail: 0, skip: 59, back end not selected: 59 (jit,nvm)`、`RUN_EXIT=0`；改后逐字相同。⇒ 新红 0。

同批的另外两条用例（`transpose_loop_escape.int_is_a_zero_tangent_space.nvm`、`transforms.jvp_range_loop_is_lifted.nvm`）在 `4ec44f6d7a` 上**本来就是绿的**（`test/plans/feat/compile/transforms.plan.toml` 改前原文 `[PASS]`）；该计划改前改后都是 `total: 252, pass: 215, fail: 1, skip: 36, back end not selected: 36 (jit,nvm,prl), ran as written, outside the back ends asked for: 129 (nvm)`，唯一的红是 `transpose_loop_escape.two_values_of_two_kinds.nvm`，与本次改动无关。所以"4 条"的准确说法是**2 条由本次转绿 + 2 条本就绿**。

### 命令（逐字）

```
pwsh -NoProfile -File internal/tools/camel-remote.ps1 -Path D:\Projects\Camel-wt\w9-push-guard -Config Debug -Build debug -Tier all -Jobs 6 -Plan test/plans/feat/modules/autodiff_library_reverse.plan.toml
pwsh -NoProfile -File internal/tools/camel-remote.ps1 -Path D:\Projects\Camel-wt\w9-push-guard -Tier all -Jobs 8 -Plan test/plans/feat/modules/autodiff_library_reverse.plan.toml
pwsh -NoProfile -File internal/tools/camel-remote.ps1 -Path D:\Projects\Camel-wt\w9-push-guard -Config Debug -Tier all -Jobs 6 -Plan test/plans/feat/compile/transforms.plan.toml
```

### 出处

- 提交 `44956e0136`（`lane/debug-reds-fixes`，基 `origin/integration` `ad62e8f307`），`git show --stat` ⇒ `src/stdlib/transforms/jvp.cpp | 16 ++++++++++++----`，`1 file changed, 12 insertions(+), 4 deletions(-)`。
- 改动点 `src/stdlib/transforms/jvp.cpp:4026-4040`：被调值节点的 `dataType()` 是 `StreamType` 时，读 `StreamType::stepType()`，其余仍按 `FunctionType` 读；加 `#include "camel/core/type/composite/stream.h"`。
- 规则依据：`src/kernel/include/camel/core/type/composite/stream.h` 的类注释——"`T..` 的值就是一个 step 签名的函数值（`StreamType::stepType`）……流和那个函数值是同一个值"；同一规则在 `src/compile/src/gir/builder_call.cpp:2811-2815` 已经写过（`dataType->code() == TypeCode::Stream ⇒ stepType()`），JVP 这一处漏了。

## 2. #2 复核为绿、无提交

### 判据

`consistency.attempt` 与出错回滚相关的计划在 Debug 全绿；原来那 14 条（`frame.h(597)` 一族）仍绿。

### 读数原文

Debug，`-Tier all -Backends all`，树 `fed249c7df`：

```
test/plans/feat/consistency/attempt.plan.toml ⇒ [SUMMARY] total: 148, pass: 148, fail: 0        RUN_EXIT=0
test/plans/feat/consistency/limits.plan.toml  ⇒ [SUMMARY] total: 141, pass: 141, fail: 0        RUN_EXIT=0
```

点名的那条在其中且绿：`[PASS] attempt.library.inline_opt.prl   284.25 ms`（同计划 `[PASS] attempt.depth.limit.prl   40.89 ms`）。原来那 14 条逐条绿：`[PASS] limit.direct.exceeds.{nvm,fvm,jit,prl}`、`[PASS] limit.direct.after_devirtualize.exceeds.*` 都在。

### 命令（逐字）

```
pwsh -NoProfile -File internal/tools/camel-remote.ps1 -Path D:\Projects\Camel-wt\w9-push-guard -Config Debug -Tier all -Backends all -Jobs 6 -Plan test/plans/feat/consistency/attempt.plan.toml
pwsh -NoProfile -File internal/tools/camel-remote.ps1 -Path D:\Projects\Camel-wt\w9-push-guard -Config Debug -Tier all -Backends all -Jobs 6 -Plan test/plans/feat/consistency/limits.plan.toml
```

### 出处

- 树 `fed249c7df`；`[provenance] tip fed249c7df56f807373e01dfd4ed391580b9db7f | binary built 2026-12-01T13:17:45+08:00`。
- 何时转绿：`git log --oneline 84d6755c0b..origin/integration -- src/kernel/include/camel/core/context/frame.h src/stdlib/std/prl/taskflow_frame_pool.cpp src/stdlib/std/fvm/gotovm.cpp` 在该区间只有一笔 `e3405dfb1a FastVM interpreter: push the caller before the callee's frame is taken, so a recursion limit thrown by push leaves no frame the unwinding path cannot see`。账目那次读数（`ed86f29a63`）之后帧这块没有别的改动，所以"剩余的那条"要么跟着别的落地好了，要么账目那次的判据与本次不同；点名的修复提交**未查**。

## 3. #1 复核为绿、无提交

### 判据

账目记的 54 条 `camel/common/tree.h(66)`（`Node already has a parent`，`AbstractTreeNode<std::shared_ptr<camel::parse::ast::Load>, camel::parse::ast::Node>::operator<<`）在 Debug 转绿。

### 读数原文

把那 53 条（本次读到的条数）名字映射到的**全部 13 个计划文件**，串行逐个跑（`-Config Debug -Tier all -Backends all -Jobs 1`），全部 `fail: 0`：

| 计划文件 | `[SUMMARY]` |
| --- | --- |
| `probe/editview` | `total: 37, pass: 36, fail: 0, known failures: 1` |
| `probe/editview_ast` | `total: 4, pass: 4, fail: 0` |
| `probe/editview_draft_type` | `total: 5, pass: 5, fail: 0` |
| `probe/editview_jgir` | `total: 1, pass: 1, fail: 0` |
| `probe/t345_blocks_passes` | `total: 5, pass: 5, fail: 0` |
| `probe/block_footprint` | `total: 2, pass: 2, fail: 0` |
| `probe/blockscope` | `total: 3, pass: 3, fail: 0` |
| `feat/compile/edit_view` | `total: 4, pass: 4, fail: 0` |
| `feat/compile/match_guard` | `total: 11, pass: 11, fail: 0` |
| `feat/linear/match_patterns` | `total: 18, pass: 18, fail: 0` |
| `feat/parse/constructs` | `total: 20, pass: 20, fail: 0` |
| `feat/opt/analysis` | `total: 10, pass: 10, fail: 0` |
| `feat/modules/graph_pass_function` | `total: 6, pass: 6, fail: 0` |

合计 126 条 entry，0 红；`editview` 那 1 条是 `known failures`（账上登记过的）。

作为对照，不可比的那次整层 `-Jobs 8` 读数是（树 `fed249c7df`，`-Config Debug -Build debug -Tier fast -Jobs 8 -Plan test/plans`）：

```
[SUMMARY] total: 8518, pass: 4955, fail: 97, skip: 3464, back end not selected: 3441 (inline_jit,inline_jit_hot_threshold0,inline_nvm,jit,jit_hot_threshold0,nvm,prl,prl_n…)
```

按断言位点聚类：53 处 `tree.h(66)`、37 处无位点（见第 4 节）、4 处 `draft_session.cpp(1048)`、2 处 `(59)`、1 处 `graph.h(1082)`。

### 命令（逐字）

每个计划文件一次：

```
pwsh -NoProfile -File internal/tools/camel-remote.ps1 -Path D:\Projects\Camel-wt\w9-push-guard -Config Debug -Tier all -Backends all -Jobs 1 -Plan test/plans/probe/editview.plan.toml
pwsh -NoProfile -File internal/tools/camel-remote.ps1 -Path D:\Projects\Camel-wt\w9-push-guard -Config Debug -Tier all -Backends all -Jobs 1 -Plan test/plans/probe/editview_ast.plan.toml
pwsh -NoProfile -File internal/tools/camel-remote.ps1 -Path D:\Projects\Camel-wt\w9-push-guard -Config Debug -Tier all -Backends all -Jobs 1 -Plan test/plans/probe/editview_draft_type.plan.toml
pwsh -NoProfile -File internal/tools/camel-remote.ps1 -Path D:\Projects\Camel-wt\w9-push-guard -Config Debug -Tier all -Backends all -Jobs 1 -Plan test/plans/probe/editview_jgir.plan.toml
pwsh -NoProfile -File internal/tools/camel-remote.ps1 -Path D:\Projects\Camel-wt\w9-push-guard -Config Debug -Tier all -Backends all -Jobs 1 -Plan test/plans/probe/t345_blocks_passes.plan.toml
pwsh -NoProfile -File internal/tools/camel-remote.ps1 -Path D:\Projects\Camel-wt\w9-push-guard -Config Debug -Tier all -Backends all -Jobs 1 -Plan test/plans/probe/block_footprint.plan.toml
pwsh -NoProfile -File internal/tools/camel-remote.ps1 -Path D:\Projects\Camel-wt\w9-push-guard -Config Debug -Tier all -Backends all -Jobs 1 -Plan test/plans/probe/blockscope.plan.toml
pwsh -NoProfile -File internal/tools/camel-remote.ps1 -Path D:\Projects\Camel-wt\w9-push-guard -Config Debug -Tier all -Backends all -Jobs 1 -Plan test/plans/feat/compile/edit_view.plan.toml
pwsh -NoProfile -File internal/tools/camel-remote.ps1 -Path D:\Projects\Camel-wt\w9-push-guard -Config Debug -Tier all -Backends all -Jobs 1 -Plan test/plans/feat/compile/match_guard.plan.toml
pwsh -NoProfile -File internal/tools/camel-remote.ps1 -Path D:\Projects\Camel-wt\w9-push-guard -Config Debug -Tier all -Backends all -Jobs 1 -Plan test/plans/feat/linear/match_patterns.plan.toml
pwsh -NoProfile -File internal/tools/camel-remote.ps1 -Path D:\Projects\Camel-wt\w9-push-guard -Config Debug -Tier all -Backends all -Jobs 1 -Plan test/plans/feat/parse/constructs.plan.toml
pwsh -NoProfile -File internal/tools/camel-remote.ps1 -Path D:\Projects\Camel-wt\w9-push-guard -Config Debug -Tier all -Backends all -Jobs 1 -Plan test/plans/feat/opt/analysis.plan.toml
pwsh -NoProfile -File internal/tools/camel-remote.ps1 -Path D:\Projects\Camel-wt\w9-push-guard -Config Debug -Tier all -Backends all -Jobs 1 -Plan test/plans/feat/modules/graph_pass_function.plan.toml
```

### 出处

- 树 `fed249c7df`。
- `src/kernel/include/camel/common/tree.h` 在 `84d6755c0b..origin/integration` **零改动**（`git log --oneline 84d6755c0b..origin/integration -- src/kernel/include/camel/common/tree.h` 无输出）；`src/compile` 该区间只有一笔 `a356c4f23e 问数组长度之前先确认那个类型是数组`（A 组那条，修的是 `ArrayType` 的强转）。AST 双亲这条**没有一笔点名的修复**，与 #2 同形，**何时转绿未查**。
- `test/plans/feat/compile/edit_view.plan.toml:7,19,31,41` 就是那 4 条用例，`tier = "fast"`，全树只有一个出处（`git grep -n 'name = "compile.edit_view'` 只命中这一个文件），没有重名条目。

## 4. 37 条无断言位点的三类形态

同一个不可比的整层读数里有 37 条失败**没有** `Location` 行，形态分三类，**都不是 Debug 断言**：

- **A 类：21 条 `stdlib.fault.*`（`.fvm`/`.opt` 成对），是"Debug 层跑 Release 口径的计划"的路径问题。** 原句：
  `[INFO] expected diagnostic RuntimeDiag::InvalidArgument in out/latest/stdlib/math.cml: that diagnostic is reported in out/debug/stdlib/math.cml, not in out/latest/...`
  计划把 stdlib 路径写成 `out/latest`，而 Debug 构建的 stdlib 在 `out/debug`。**不是产品缺陷。**
- **B 类：6 条 `rules.*`，未捕获异常。** 原句 `[INFO] expected exit 0, got signal SIGABRT (rc=134, 6.74 s)` + 一串 `[INFO] stdout does not contain 'sampled float_add_neg_zero<…>'`，**没有 `Location` 行**（GUARD 的形式是带 `Location` 的断言失败），是 `std::terminate` 形态。
- **C 类：其余 10 条，输出不符。** `gelu_grad.bits`（`expect_stdout_exact differs: first difference at offset 19`，hash 不同）、`value.deep_json_depth.fvm`、`json.depth_limit.fvm`、`kernels.fvm`、`kernels_expanded.fvm`、`transpose_loop_escape.*`、`commit_checks.*`、`autodiff.captured_*`（2 条，effect containment）。

计数核对：21 + 6 + 10 = 37。

## 5. 路径订正

- `node test/tools/ast-hashes.mjs --check` 在当尖**不存在**：`MODULE_NOT_FOUND`。真名是 `scripts/check-ast-hashes.mjs`，**默认即检查态**，`--update` 才是重录（`--update` 只是把活交给 `python3 test/tools/parsecheck/check.py snapshot --update --only <glob>`，hash 不在这个脚本里算第二遍）。
- 它跑之前要 `python3 test/tools/parsecheck/probes.py`；本机没有 python3（`[check-ast-hashes] python3 test/tools/parsecheck/probes.py failed (9009): Python was not found`），**只能在构建机 88 上跑**。
- 本次没有 AST 改动，41 行 `ast_hashes` **没有重录**，也没有"顺手重录"。