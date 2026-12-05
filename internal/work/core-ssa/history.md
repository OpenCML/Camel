
- 2026-12-03 07:10（协调者） **事项立项（`D-1202-446`）**：决策者的 SSA 子代理已交接、不再开发，尖上 SSA 留下的**慢层红（交接读数 `fast,slow` 438/375/15 红）冻结前清零**。三块分包：
  - **甲（期望钉着已删的算子，按设计改期望）**：`declared_resources`（`resources.plan.toml:258-263` 删 `:var/new`/`:var/get`/`:var/take`/`:op/assn_owned`）、`registry.purity_declared`（`stdlib_registry.plan.toml:55`、`:61`）、`order_graph.before_after`（`var_reference.plan.toml:1160` 改断言 `modify`→读该值的调用）、`an_escaping_var_keeps_its_cell`（`:3260-3276` 翻成"没有 cell"并改名 + tsv 同步）→ `lane-ssa-residue`（`task-691`）。
  - **乙（先对照真实 `std::jgir` 再定）**：`order_direct_user.graph`（缺 `before→modify` 边）、`order_edges_regions.gir`（`BRCH` 上期望序边、得 0）、`new_values.sort_rebinding.graph`（`in-place 4`/`copied 5`，查 `v = v->sort` 对 `var` 形参是否真多拷贝）→ 同卡；**每题二选一、给证据行，不许两种都猜**。
  - **丙**：`agree_with_fvm`、`every_expect_program_links_no_runtime`、`var_pipelines` 先读 fail 全文；`registry.docs_complete` 疑负载余量红、静机复跑。
  - **JIT**：`var_param_jit`（带 `var` 形参的函数现在返回打包值，JIT 不再编成无帧码）**修资格判断、不删期望** → `lane-parked-rebase`，枝 `lane/core-ssa-jit-var`。
  - **打印器**：`std::cml` 不打印 `:op/set_field` ⇒ 补打印，并删 `cellOfValue_`/`emitVariable`/`materialiseRead`/`joinEntryCell`/`writtenCells_` 死代码；修 `print_and_recompile`、`print_then_run_agrees_with_the_origin`、`canonical_document_and_equivalence` → `lane-witness`，枝 `lane/core-ssa-print-setfield`。
## 2026-12-02T11:32+08:00 决策者：阶段
立项，当前阶段：开发。
- 2026-12-03 07:40（协调者） **四车并批按 `D-1202-463` 落地（人工同层判的一次性例外）**：`merged 4`（`seat/pt 7f7351806ffb` = `d0abf49036`、`seat/t2 b8d5a50114f3` = `f6fe3a0a3b`、`seat/gl c32f5dac6520` = `85922e54a2`、`seat/selfrule 0f29f9b53670` = `06070fb75f`；生成物重生成 `645e8e63d3`、`495343a913`）、`builds 207.1 s`、`total 1323.7 s`、`47 plan(s), 35 red, 22 new`、排除清单空、`[CAP]` 无、`[TREE] clean`。
  - **22 条 new 的两分**：**18 条与尖侧存量同红**（`opt.inline loop_wait_after_inline.non_contiguous_loop.refused`；`trans.cpp agree_with_fvm`、`every_expect_program_links_no_runtime`；`trans.canonical_gir canonical_document_and_equivalence`；`trans.cml print_and_recompile`、`print_then_run_agrees_with_the_origin`；`linear.var_reference order_graph.before_after`、`var_param_jit`、`var_param_reference.an_escaping_var_keeps_its_cell`；`linear.captured_writes order_direct_user.graph`；`linear.order_edges_regions order_edges_regions.gir`；`consistency.new_values new_values.sort_rebinding.graph`；`modules.stdlib_registry registry.purity_declared`；`modules.resources declared_resources`；`runtime.graph_draft_ledger runtime.graph_draft_ledger.never_rises`；`tools.debugger debugger.dap_frames`；`tools.member_init tools.member_init.sweep`；`tools.selfchecks selfchecks.selection_ast_scope`）；**4 条 `exemplars` 属基线范围缺口**（`01_scalar_boundary`、`02_branch_shape_contract`、`05_effect_order`、`08_structured_control_flow`——在干净尖 `2ab0d6ac80` 上单跑同红，`total 8 pass 4 fail 4`）。**枝面新增红 0。判词注明"人工同层判、工具判据未覆盖"。**
  - **工具缺口**：`scripts/merge-batch.mjs` 的 `--red-exit` 只处理构建失败、判据只看 `promotion-127` 与 `02-daily` 两张表 ⇒ 这 22 条不在表里便 `pushed no`。**`D-1202-437` 的同层基线表须在下一批之前落进 merge-batch**（派 `lane-backend-speed`，按"本次读数覆盖的计划清单"对齐尖侧基线，范围不一致时显式标"基线范围缺口"）。
  - **`exemplars` 四条**：开缺陷行 `C-1202-94`，归 `core-ssa` 戊组（`lane-ssa-residue`），先查哪笔弄红、逐条判处置，冻结前清。
- 2026-12-03 07:55（协调者） **`var_param_jit` 收口口径（`D-1202-462`）**：选 **B**（保住结果包语义、`down` 的期望由 "frameless" 改为 **framed**；判词"期望错在它钉的是 cell 时代的事实"——`7223b12260`（10-13）立期望时 `var` 是 cell 下降、图里无包；`ad626f3ce3`（12-02 SSA 下降）后值进值出、基底臂必须造 `(0, acc)` 元组，而无帧码不许分配：`x64_backend.cpp:462` 资格阻断、`:1694` 带帧才有助手、`trampoline.cpp:556` 真在堆上 clone、`mir.h:187-189/200-205` 无帧码返回一个 `slot_t`）。
  - **B 落地前先量代价**（决策者硬条件）：profile 构建的 jit 诊断，数论文基准（`benchmarks/rq1/matrix` 12 个程序、B1、MLP、e-size 的 Lang 版）里有多少图因 var 打包从无帧变带帧；jit 列同窗"落前/落后"时长对比。**一个不受影响或差 ≤3% ⇒ 落 B**；明显变慢 ⇒ 报决策者重新权衡。
  - **A 方案（冻结后）**：`C-1202-93`。方向按决策者补充改为**在 JIT 侧对"出口造元组、调用者只拆分量"的情形做标量替换，不动 SSA 出口形态**。
- 2026-12-03 07:55（协调者） **module-cache 第 3 步的接线分类订正**：`builder.cpp:50`（`Builder::ensureRootGraph()`，`__root__` 为程序共用、在进任何单位之前建）**属程序期**，应走 `programGraphIds()`——`lane-block-hash` 的 smoke 里 `prl.runtime` `SIGABRT` 的原文正是 `Context::graphIds()` 的 GUARD（"GraphId asked for outside a unit …"），反证接线已生效；该行由它改（已批），`lane-enter-shape` 换底时以它那行为准。

## 07:43 B 落枝（`lane/core-ssa-jit-var @ eabeb31576`，`lane-parked-rebase`）

- 期望改动：`test/plans/feat/linear/var_reference.plan.toml` 里 `down` 由「frameless」改「framed」（`var_param_jit.cml` 注释块同改），另加 20 行判词注释。
- 判词（协调者收）：**期望错在它钉的是 cell 时代的事实**——`7223b12260`（10-13）立「`down` 无帧」时 `var` 是 cell 下降、图出口不造对象；`ad626f3ce3`（12-02 SSA 下降）之后 **`var` 值进值出，带 `var` 形参的图必须造一个包交出去**（`FunctionType::loweredExitType` 派生、`Builder::packVarResults` 用 `fillStaticValues` 造），GIR 里是 `N0A :op/fill` + `N09 DATA "(0,0)"`；无帧码返回一个 `slot_t` 且不许分配 ⇒ 「无帧」在新 ABI 下不可能。
- 三处行号（写进计划注释供后人）：`x64/x64_backend.cpp:462`（阻断项）、`:1694`（带帧才有 helper）、`jit/runtime/trampoline.cpp:556`（helper 在堆上 clone）、`mir/mir.h:187-189` 与 `:200-205`。
- 读数：`-Tier all` 本计划 `215 total / 205 pass / 3 fail`（三条红是别人的 `order_graph.before_after`、`var_pipelines`、`var_param_reference.an_escaping_var_keeps_its_cell`）；`feat/opt/jit_compile` fast `11/11`；AST 哈希 `45f0ca807a68b96c → 6ac6a18de0ce00c3`（改注释所致，golden 已更新、`7/7`）。
- 影响面：13 个程序里只有 2 个「带 var 包且被 JIT 编译」（a3 `place`、c1 `prelude::upto_round`），两个现在都带帧；其余 22 个带包的图没被 JIT 编译（JIT 只编自递归图）⇒ B 对它们无影响。恢复无帧码的路在 `C-1202-93`（JIT 侧标量替换，不动 SSA 出口形态）。

## 07:55 A 实验失败 ⇒ 协调者改判 A′ 再改判 A″（`lane-editview-commit`）

- A（把 `rt::Cell` 包进参数表，与签名一致）：`total 58, pass 55, fail 3`（基线 56/2），**四个 case 直接调用点编不过**：`bump(rt::call(depth,…), 0)` / `(…,2)` / `(…,10)` / `push_all(…, 50)` ⇒ `no matching function for call to 'bump'`。
- 协调者先判 A′（改调用点按 §5.3 传单元）；车道以三条证据反驳：① **单元已在 IR 类型里**（`cpp_types.cpp:478-481` `tuple->isCell()` ⇒ `rt::Cell<T>`），`function_emitter::Parameter.type` 取 port 的 dataType、与调用点同一套类型，**它俩本就自洽**；② A 那趟实验正是对照（只改参数表 ⇒ 4 个绿的直接调用红掉）；③ 最小且正确的是 **A″**：`cpp_types.cpp` 函数类型打印去掉 var 包裹、直接写 `*pt`（`cpp_types.cpp:951-952` 那句 `!pt->starts_with("rt::Cell<")` 就是"IR 已给单元"的痕迹）。
- **协调者改判 A″**（一行，不碰 `function_emitter`/`cpp_types.h`/用例期望）。判词口径：A″ **不声称** §5.3 与 `design-principles.cn.md:197` 谁对，只让导出器**跟着 IR 的类型走**——"导出器内部自相矛盾，修成一处事实"；语言层的账仍在 `C-1203-1`（冻结后按 B）。

  - 2026-12-04 13:45（协调者） **定版日：本项今晚不排车**。今天 17:00 定版（D-1204-139：16:40 填定版页、16:45 冻结读数、16:50 发布 develop、17:00 定版），车道全部让给定版读数与定版前必须落的车（Tiles 枝、编辑块 A 组、批处理 B1/B3、两处 jvp/macro 缺陷修复、表 3/4 对端移植）。**本项最后一次记录即下次接手的起点**；定版后按该条继续，超期原因不改判（不缩短、不合并）。

- 2026-12-04 21:50（协调者） **催办记录**：插件点名“开发两小时无新提交（已 1d7h）”。实际主人 `lane-ssa-residue` 正在跑多资源签名那一笔（`builder_diagnostics.cpp` 三元组比较 + “规则一致、零行为变化”的读数），**不算无人做**；它交回时本事项一并刷新。若明早前仍无提交，按“没人做”改派或搁置。

- 2026-12-04 22:4x（协调者） **搁置（插件点名“开发两小时无新提交已 1d15h”）**。理由：定版后到 0.3.0 的排期（`release-0-3-0`、排期页 `internal/plans/2026-12-05-to-0-3-0.cn.md` 第 0 段）先修 `std::opt` 交回语义与两张测试卡、再开 `cases-layout`；本项属“七件核心层收敛”一类，**恢复时由决策者子代理在 `dm/` 枝上接着做**，或按本 history 最后一笔的 `A″` 判据继续。主人 `lane-ssa-residue` 眼下在本队做**读数活**（`matmul@1.2` 注册键的 git 考古），不算本项经手。

## 2026-12-06 清理线：阶段由「搁置」改为「等第二阶段」

- 依据：\internal/plans/2026-12-05-to-0-3-0.cn.md\ 主线条 1 / 9 / 11 与「顺序」四阶段——主线条 1 的八件之一；顺序表第二阶段点名 `core-ssa` 打头。
- 搁置的理由（截稿与合并队列没有车道）已经消失；本项属于 0.3.0，不再作为搁置项挂着。