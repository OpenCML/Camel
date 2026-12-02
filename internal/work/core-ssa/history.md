
- 2026-12-03 07:10（协调者） **事项立项（`D-1202-446`）**：决策者的 SSA 子代理已交接、不再开发，尖上 SSA 留下的**慢层红（交接读数 `fast,slow` 438/375/15 红）冻结前清零**。三块分包：
  - **甲（期望钉着已删的算子，按设计改期望）**：`declared_resources`（`resources.plan.toml:258-263` 删 `:var/new`/`:var/get`/`:var/take`/`:op/assn_owned`）、`registry.purity_declared`（`stdlib_registry.plan.toml:55`、`:61`）、`order_graph.before_after`（`var_reference.plan.toml:1160` 改断言 `modify`→读该值的调用）、`an_escaping_var_keeps_its_cell`（`:3260-3276` 翻成"没有 cell"并改名 + tsv 同步）→ `lane-ssa-residue`（`task-691`）。
  - **乙（先对照真实 `std::jgir` 再定）**：`order_direct_user.graph`（缺 `before→modify` 边）、`order_edges_regions.gir`（`BRCH` 上期望序边、得 0）、`new_values.sort_rebinding.graph`（`in-place 4`/`copied 5`，查 `v = v->sort` 对 `var` 形参是否真多拷贝）→ 同卡；**每题二选一、给证据行，不许两种都猜**。
  - **丙**：`agree_with_fvm`、`every_expect_program_links_no_runtime`、`var_pipelines` 先读 fail 全文；`registry.docs_complete` 疑负载余量红、静机复跑。
  - **JIT**：`var_param_jit`（带 `var` 形参的函数现在返回打包值，JIT 不再编成无帧码）**修资格判断、不删期望** → `lane-parked-rebase`，枝 `lane/core-ssa-jit-var`。
  - **打印器**：`std::cml` 不打印 `:op/set_field` ⇒ 补打印，并删 `cellOfValue_`/`emitVariable`/`materialiseRead`/`joinEntryCell`/`writtenCells_` 死代码；修 `print_and_recompile`、`print_then_run_agrees_with_the_origin`、`canonical_document_and_equivalence` → `lane-witness`，枝 `lane/core-ssa-print-setfield`。
