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
