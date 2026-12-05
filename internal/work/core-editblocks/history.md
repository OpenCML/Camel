# core-editblocks

改图只有 `view`/`edit` 块；句柄出块由类型检查报命名错误、标签不进图；`open`/`commit`/`graph_of`/`abort`/`graphs_of` 公开接口删除；`opt::optimize` 重复到不动点并带参数。主人：决策者（子代理 `dev-editblocks`，枝 `dm/core-editblocks`）。判据原文在 `internal/plans/2026-12-04-freeze-acceptance.cn.md` 第二节。

## 记录

- 2026-12-02 16:40（协调者）立项（`D-1202-164`）。同日 `D-1202-163` 的"第一测"原误挂在 `core-transforms` 下，现归本事项：`dm/core-editblocks@22caf6bc0a`（底 `6c973be4d8`，换底到当尖），`-AsMerge` 合读层全后端 + `feat/opt` 整层、`modules/graph*`、`trans/spelling`；`ast_hashes` 重录 83 行仅本枝文件、4 处期望改动依据设计（块体自身是一张图、`abort` 与二次提交写不出、`edit` 里一步失败是块的错误值而非故障退出）。

## 00:15 批 B 换新尖（决策者 `D-1202-321`）

- 新尖：`dm/core-editblocks@9281210649`——`8bd37efbfd` 合了含 node-kinds 的镜像 `ac2c7bdaf5`，只解 AST 哈希冲突、**重录两行**、`0 stale`。
- 读的口径（新规则）：**默认后端 + 按改动选计划**（`graph*` 十个计划、`feat/opt`、`feat/compile`、`parse`）。
- 另在**干净当尖**上先单跑两条 `feat/opt` 红做对照（作者在兄弟枝的构建上看到）：`inline_rule_tag` 的 `by_cpp`/`by_camel`（**main 14 个节点而非 22，被修饰的被调函数被内联进来**）、`progen_check`（**165 s 后失败**）。**尖上也红 ⇒ 尖端自带；尖上绿 ⇒ 本枝的**。
- 顺序：批 A（`ref-fields`/`release`/`hot-opt`/`attempt-loop` 一次读一次落）在前，批 B 随后（194 文件）。


- 2026-12-03 05:50（协调者） **`dm/core-macro-transforms-2` 归本事项**（决策者 `D-1202-414`：同一作者、叠在 `editblocks-2` 上、改 `std::macro` 与内核提交的引用表）——已从 `core-transforms` 的 `branches` 挪来，并把已送出的 `dm/core-editblocks-2` 一并补进本事项 `branches`。开工次序仍按 `D-1202-405`：等 `dm/core-editblocks-2@aa17e84f86` 那车的内核笔（按存活节点推引用表）加完再送。

- 2026-12-03 06:25（协调者） **批 B 同层否证结论（`dm/core-editblocks-2@aa17e84f86`，判据 `D-1202-434`）**：合并位在**干净当尖 `2f7d339c23`** 上用同一 `-Tier fast,slow` 跑了 76 目标（73 份在尖上存在，3 份是枝上新增文件）：
  **尖上那一趟（第一份干净的尖侧双层基线，留存）**：`[SUMMARY] total 10521, pass 7248, fail 29, skip 3235`；29 条红逐名——`agree_with_fvm`、`canonical_document_and_equivalence`、`debugger.dap_frames`、`declared_resources`、`every_expect_program_links_no_runtime`、`export_loop_for`、`fault_deep.prl_off`、`loop_wait_after_inline.non_contiguous_loop.refused`、`native_state_checkpoints`、`new_values.sort_rebinding.graph`、`order_direct_user.graph`、`order_edges_regions.gir`、`order_graph.before_after`、`ort_core_slice`、`print_and_recompile`、`print_then_run_agrees_with_the_origin`、`registry.docs_complete`、`registry.purity_declared`、`runner.backend_matrix`、`runner.exit_reporting_names_the_signal`、`runtime.graph_draft_ledger.never_rises`、`selfchecks.host_tokens`、`selfchecks.merge_batch`、`selfchecks.selection_ast_scope`、`tools.autodiff_migration_ledger.ratchet`、`tools.member_init.sweep`、`var_param_jit`、`var_param_reference.an_escaping_var_keeps_its_cell`、`var_pipelines`。
  **判词**：16 条新红里 **13 条在尖上同红（属尖侧、known）**；**3 条只有枝面红 ⇒ 属批 B、批 B 不推、退回作者**：`opt.second_pass second_pass.concat_chain`（`ratio=19.42`，读数时 load 63.7 + `[load] WARNING` ⇒ **疑负载红**，待单例复跑）、`tools.selfchecks selfchecks.selection_cases`（`tier-report says 5184 … --list-cases printed 5183` ⇒ 枝上新增用例有一例未被选择规则覆盖）、`docs.links docs.snippets_compile`（`opt.cml:308/755` 的 `PassEffectContainment: call site reaches past the type it declares: node 8 of graph 'opt::merge_rounds<…'` ⇒ pass 语义红，尖上不红）。
  **"昨晚以来新增的慢层红"分不出来**：`2026-12-02-daily-all-feb3fed120a-reds.tsv` 只有 41 行、标题写 `# 39 failed in this layer`（**fast 层**），16 条里 0 条在其中、尖上 29 条也只命中 10 条 ⇒ 慢层红的出现时间无从由该表推出；要能分需把 03:24 整树 fast+slow 登记成基线（`D-1202-403`、`C-1202-78` 同族）。

- 2026-12-03 06:56（协调者） **批 B 重送（`D-1202-441` / `D-1202-443`）**：作者改了两版——`117ab9ba3e`（删掉误加的重复计划 `test/plans/probe/editview_draft_type.plan.toml`、`386233c964` 把 `opt.cml` 的 `merge_round` 改成问 `same_function(made !! f, f)` 且越界检查未动、804 个源码示例 0 失败），再一笔 `3b0757896d`（`attempt.plan.toml` 里两条同名 `attempt.many` 的 prl 那条改名 `attempt.many.prl`）。**最终 sha = `3b0757896d`**，排进 07:15 那批与四车并批（五车、一次 `-Tier fast,slow`）；新红判法两路：`D-1202-437` 的基线表若已落就用它，没落就用干净尖 `2f7d339c23` 的 29 红逐名清单。`concat_chain` 仍 07:15 后单例复跑定性。

  - 2026-12-04 13:45（协调者） **定版日：本项今晚不排车**。今天 17:00 定版（D-1204-139：16:40 填定版页、16:45 冻结读数、16:50 发布 develop、17:00 定版），车道全部让给定版读数与定版前必须落的车（Tiles 枝、编辑块 A 组、批处理 B1/B3、两处 jvp/macro 缺陷修复、表 3/4 对端移植）。**本项最后一次记录即下次接手的起点**；定版后按该条继续，超期原因不改判（不缩短、不合并）。

## 2026-12-04 夜：搁置（决策者 `D-1204-293`）

- 2026-12-04 21:35（协调者） **暂息改判为「搁置」**（决策者原话）：本事项是核心层收敛，归决策者的子代理在 dm/ 枝上做；**今晚排在 opt-impl-bodies、slow-cases、esource-param-identity 之后**，眼下没人在做，阶段写「开发」不真。**不删不取消。**
- 2026-12-04 21:35（协调者） **恢复方式**：截稿后先修 std::opt 交回语义与两张测试卡（slow-cases、esource-param-identity）；恢复时由决策者子代理从
本事项最后那一笔
接着做，并在本 history 写清「从哪接着做」。
- 2026-12-04 21:35（协调者） **枝**：
枝 `dm/core-editblocks`、`dm/core-editblocks-2`、`dm/core-macro-transforms-2`
；清单按实际存在的枝重写（保留 **2** 条
，移除 **1** 条已删/已被取代的（dm/core-editblocks）
）。
- 2026-12-04 22:1x（协调者） 清理 D-1204-301：枝 $branch 已删，存档标签 $tag（@ 58e15d5971）。**删的是枝，不是这件事**：恢复时从标签重开（git switch -c dm/core-editblocks-2 archive/dm-core-editblocks-2）。
- 2026-12-04 22:1x（协调者） 清理 D-1204-301：枝 $branch 已删，存档标签 $tag（@ 8826fca7d5）。**删的是枝，不是这件事**：恢复时从标签重开（git switch -c dm/core-macro-transforms-2 archive/dm-core-macro-transforms-2）。

## 2026-12-06 清理线：阶段由「搁置」改为「等第三阶段」

- 依据：\internal/plans/2026-12-05-to-0-3-0.cn.md\ 主线条 1 / 9 / 11 与「顺序」四阶段——主线条 1 的八件之一；顺序表第三阶段点名「覆盖层草稿与 `core-editblocks`」。
- 搁置的理由（截稿与合并队列没有车道）已经消失；本项属于 0.3.0，不再作为搁置项挂着。