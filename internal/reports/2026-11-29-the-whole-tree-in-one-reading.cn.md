# 全树一份读数：`--tier all` 的名字表（2026-11-29）

**这是一份读数，不是晋级、不是验收。** 在 `integration` 尖 `a8d6a3062994` 上跑 `-Plan test/plans -Tier all -Jobs 8`，把每一个计划在它自己的层上跑一遍（`fast`、`milestone`、`slow` 一起），把红的名字与它自己的第一句话记下来。

口径三条，写在最前面：

1. **`[load]` 的 `1m` 远大于 8，所以本页的秒数一律不与安静宿主的读数相比**；负载只用来说明"这些名字是在什么条件下读到的"。
2. **`skip 164` 里有 119 条是 GPU 计划因为八张卡都被别的进程占着而跳过的**（运行输出逐条给出 `no idle CUDA device … the test needs a card of its own`），跳过不是绿，本页不把它们算进任何一边。
3. **跨基比较**：上一份全量读数的尖是 `7c3693ff8e`（2026-11-28，约 27 小时前），与本份的尖 `a8d6a3062994` 之间隔着整整一夜的车道落地，所以"消失的红"多数是**基变化的功劳**，不能记在某一条车道上；只有"新增的红"才是今天新出现的东西。

## ① 五个数（`all` 层）

```
[SUMMARY] total: 16336, pass: 16057, fail: 79, skip: 164, known failures: 36
[tier] all: 481 plan file(s), 16336 declared test entries, 16336 started
by tier: fast 10009 / slow 902 / milestone 5425
red by tier: slow 37 / fast 13 / milestone 29
```

**层名写在这里，别和 fast 层混用**：`all` 层是 16336 例；`fast` 层是 10009 例（今晚晋级读数那个数）。两个数不能放在一个句子里比。

## ② provenance

```
[provenance] revision = a8d6a306299440b979cddbc3f8b8222532cd1327
[provenance] binary = release, built from that commit (dirty: false)
[provenance] tier = all, jobs = 8, targets = ["test/plans"]
[provenance] started_at = 2026-11-29T07:44:25.037Z  (local 2026-11-29 15:44:25)
[provenance] finished = 2026-11-29T08:27:04.588Z  (local 2026-11-29 16:27:04), wall = 2558.8 s
[load] 25.66 35.83 39.55 (1m/5m/15m) before run
[load] 53.80 55.34 50.42 (1m/5m/15m) at the last case (the timeout re-run line)
```

跑完后那行 `[load] … after run` **没有打出来**：本地到宿主的那条流在中途断了，`-FetchFile` 因此没取到 `summary.json`；本页的数字取自宿主运行目录 `…/test/results/log/20261129_154403_43648_9ev0/summary.json`（25 115 546 B），我把它整份拷了回来，没有改动。

## ③ 红名逐条（按计划分组，每条附它自己的第一句话）

红 **79** 条，分布在 **46** 个计划上。逐名表：`2026-11-29-full-layer-a8d6a3062994-reds.tsv`。

### `compile.collections` — 1 条

- `collfuzz.quick`（slow）— expected exit 0, got exit 1

### `compile.diag_fixes` — 1 条

- `fixes_apply`（slow）— expected exit 0, got exit 1

### `compile.region_roots` — 1 条

- `region_roots.writing_freedom_of_two_writes`（fast）— expected exit 0, got exit 1

### `compile.stream` — 1 条

- `stream.interval_loop_not_materialised`（fast）— used 6180 ms of CPU against a 20000 ms timeout, below the 4x margin: the bound is the work's own time, not a bound (rais

### `compile.type_identity` — 1 条

- `type_identity.corpus`（slow）— expected exit 0, got exit 1

### `compositions` — 2 条

- `compositions.grad_vmap_f.fvm`（fast）— expected exit 0, got exit 1 -- (grad_vmap_f)/home/zjwei/camel-work/merge-seat-2/test/cases/transforms/compositions/grad_
- `compositions.grad_vmap_f.nvm`（fast）— expected exit 0, got exit 1 -- (grad_vmap_f)/home/zjwei/camel-work/merge-seat-2/test/cases/transforms/compositions/grad_

### `consistency.runner` — 1 条

- `runner.backend_matrix`（slow）— expected exit 0, got exit 1 -- sweep source: the copy's red does not name the plan file that wrote the case (run exit 0;

### `docs.links` — 1 条

- `docs.snippets_compile`（slow）— expected exit 0, got exit 1

### `feat.tools.exit_reporting` — 1 条

- `runner.exit_reporting_names_the_signal`（slow）— expected exit 0, got exit 1

### `gate.case_ledger` — 1 条

- `gate.case_ledger`（slow）— expected exit 0, got exit 1 -- plan-inventory: test/plans/feat/compile/enum.plan.toml: 1 slow test(s) but the fast layer

### `gate.conformance` — 1 条

- `gate.conformance_matrix`（slow）— expected exit 0, got exit 1

### `gate.plan_inventory` — 1 条

- `gate.plan_inventory`（slow）— expected exit 0, got exit 1 -- plan-inventory: test/plans/feat/compile/enum.plan.toml: 1 slow test(s) but the fast layer

### `linear.backend_differential` — 1 条

- `backend_differential.tree`（slow）— expected exit 0, got exit 1 -- node:path:1223

### `linear.var_reference` — 1 条

- `var_pipelines`（slow）— expected exit 0, got exit 1

### `mm.gc_collections` — 1 条

- `gc.collfuzz`（milestone）— expected exit 0, got exit 1

### `mm.gc_poison_sweep` — 5 条

- `poison:modules.rename_identity:rename.env_graph_identity`（fast）— verification exited 1
- `poison:modules.rename_identity:rename.process_graph_identity`（milestone）— verification exited 1
- `poison:stated_extents:stated_mean_axis_answered_by_the_engine.nvm`（milestone）— expected exit 0, got exit 1 -- ():?:?: [Error]: The value the graph 'split_of_jvp_of_through_library_backward' hands on 
- `poison:transforms:cml_var_holding_a_lambda`（milestone）— output does not contain '((x: int): int => x + 100)(1)'
- `poison:transforms:transpose_loop_escape.int_is_a_zero_tangent_space.nvm`（milestone）— expected exit 0, got exit 1 -- READING_REFUSAL {"transform":"jvp","function":"int_escape","cause":"loop"}

### `modules.checkpoints` — 1 条

- `native_state_checkpoints`（slow）— expected exit 0, got exit 1 -- node:internal/modules/run_main:123

### `modules.onnx` — 4 条

- `export_loop_for`（slow）— expected exit 0, got exit 1 -- camel failed (sweep):
- `ort_core_slice`（slow）— expected exit 0, got exit 1
- `pass_export_equals_export_model`（slow）— expected exit 0, got exit 1 -- export_fold.cml: export_model run failed:
- `resnetbn_train_step_export`（slow）— timed out on the first pass, failed again on re-run (load 53.80 55.34 50.42 (1m/5m/15m))

### `modules.rename_identity` — 2 条

- `rename.env_graph_identity`（fast）— verification exited 1
- `rename.process_graph_identity`（fast）— verification exited 1

### `modules.stdlib_registry` — 1 条

- `registry.docs_complete`（slow）— expected exit 0, got exit 1

### `opt.control` — 1 条

- `control.pipeline_contract`（slow）— expected exit 0, got exit 1 -- Traceback (most recent call last):

### `opt.effects_kept` — 1 条

- `pass_written.inventory.nvm`（slow）— expected exit 0, got exit 1 -- file:///home/zjwei/camel-work/merge-seat-2/test/cases/opt/pass_written/check.mjs:117

### `opt.gate_value` — 2 条

- `covered_value.graph.false`（slow）— verification exited 1
- `covered_value.graph.true`（slow）— verification exited 1

### `opt.inline_use` — 1 条

- `inline_keeps_stdout.drop.nvm`（slow）— expected exit 0, got exit 1 -- ():?:?: [Error]: Pass 'test::inline_use_drop' failed with an internal error: Runtime grap

### `opt.progen` — 1 条

- `progen_check`（milestone）— expected exit 0, got exit 1

### `perf.collections_fuzz` — 4 条

- `collfuzz.gc`（milestone）— expected exit 0, got exit 1
- `collfuzz.gc_large`（milestone）— expected exit 0, got exit 1
- `collfuzz.large`（milestone）— expected exit 0, got exit 1
- `collfuzz.many_small`（milestone）— expected exit 0, got exit 1

### `perf.fib` — 2 条

- `inline_nvm_timeit`（milestone）— used 12.46 s of CPU against a cpu_budget_ms of 9.00 s: the test's own work grew (its wall clock read 14.74 s, which is n
- `nvm_timeit`（milestone）— used 12.10 s of CPU against a cpu_budget_ms of 9.00 s: the test's own work grew (its wall clock read 13.20 s, which is n

### `perf.gc` — 5 条

- `gc_live_gb.generational`（milestone）— used 10.70 s of CPU against a cpu_budget_ms of 9.00 s: the test's own work grew (its wall clock read 10.96 s, which is n
- `gc_soak_long.generational`（milestone）— used 147.83 s of CPU against a cpu_budget_ms of 70.00 s: the test's own work grew (its wall clock read 155.16 s, which i
- `gc_soak_long.mark_sweep`（milestone）— used 212.68 s of CPU against a cpu_budget_ms of 171.00 s: the test's own work grew (its wall clock read 220.74 s, which 
- `gc_timeit_cycles.generational`（milestone）— used 6.88 s of CPU against a cpu_budget_ms of 6.00 s: the test's own work grew (its wall clock read 7.21 s, which is not
- `gc_timeit_cycles.mark_sweep`（milestone）— used 8.44 s of CPU against a cpu_budget_ms of 8.00 s: the test's own work grew (its wall clock read 9.02 s, which is not

### `perf.gc_tools` — 1 条

- `gc_tools.gcbench_workloads`（milestone）— output contains 'FAILED'

### `perf.showcase_c2_mlp_mnist` — 1 条

- `implementations`（milestone）— expected exit 0, got exit 1 -- Pass <std::vjp> not found, available passes are:

### `perf.showcase_c3_char_transformer` — 3 条

- `grow.probe_layer_norm_float`（milestone）— stdout does not contain 'is used as a value here, but it names an operator' -- (probe_layer_norm_float)/home/zjwei/camel
- `probes`（milestone）— expected exit 0, got exit 1
- `train.stops_at_the_wall`（milestone）— stdout does not contain 'c3 config steps=2 mode=train lr=0.0020 seed=7' -- (train)/home/zjwei/camel-work/merge-seat-2/ou

### `perf.showcase_d4_mcts` — 1 条

- `small`（milestone）— used 8.18 s of CPU against a cpu_budget_ms of 6.00 s: the test's own work grew (its wall clock read 6.22 s, which is not

### `perf.startup` — 1 条

- `startup.cost`（milestone）— expected exit 0, got exit 1

### `perf.step_budget` — 1 条

- `step.budget`（milestone）— expected exit 0, got exit 1 -- train_step.cml changed shape: ' if bench && i >= warmup then {\n `naive bench step=${i} m

### `perf.step_counts` — 2 条

- `step.count`（slow）— expected exit 0, got exit 1 -- train_step.cml changed: the timed body is not the expected one
- `step.elementwise`（slow）— expected exit 0, got exit 1

### `perf.training_steps` — 4 条

- `mlp_step.fvm`（milestone）— expected exit 0, got exit 1
- `mlp_step.nvm`（milestone）— expected exit 0, got exit 1
- `transformer_step.nvm`（milestone）— expected exit 0, got exit 1
- `transformer_step.profile`（milestone）— expected exit 0, got exit 1 -- (transformer_step)/home/zjwei/camel-work/merge-seat-2/test/cases/perf/transformer_step.cm

### `probe.editview` — 1 条

- `editview.sec2_log`（fast）— expected exit 0, got exit 1 -- (sec2_log)/home/zjwei/camel-work/merge-seat-2/test/cases/probe/editview/sec2_log.cml:6:23

### `stated_extents` — 1 条

- `stated_mean_axis_answered_by_the_engine.nvm`（fast）— expected exit 0, got exit 1 -- ():?:?: [Error]: The value the graph 'split_of_jvp_of_through_library_backward' hands on 

### `tools.autodiff_migration_ledger` — 1 条

- `tools.autodiff_migration_ledger.ratchet`（slow）— expected exit 0, got exit 1

### `tools.debugger` — 5 条

- `debugger.dap_frames`（slow）— expected exit 0, got exit 1
- `debugger.dap_fusion_group`（slow）— expected exit 0, got exit 1
- `debugger.dap_protocol`（slow）— expected exit 0, got exit 1
- `debugger.dap_session`（slow）— expected exit 0, got exit 1
- `debugger.dap_stepping`（slow）— expected exit 0, got exit 1

### `tools.load_class` — 1 条

- `load_class.tree`（slow）— expected exit 0, got exit 1

### `tools.member_init` — 1 条

- `tools.member_init.sweep`（slow）— expected exit 0, got exit 1

### `trans.cml` — 2 条

- `print_and_recompile`（slow）— expected exit 0, got exit 1 -- Traceback (most recent call last):
- `print_then_run_agrees_with_the_origin`（slow）— expected exit 0, got exit 1

### `trans.cpp` — 3 条

- `agree_with_fvm`（slow）— expected exit 0, got exit 1
- `every_expect_program_links_no_runtime`（slow）— expected exit 0, got exit 1
- `every_fault_program_says_what_fvm_says`（slow）— expected exit 0, got exit 1

### `trans.spelling` — 1 条

- `canonical_pairing`（fast）— expected exit 0, got exit 1

### `transforms` — 3 条

- `cml_var_holding_a_lambda`（fast）— output does not contain '((x: int): int => x + 100)(1)'
- `transpose_loop_escape.int_is_a_zero_tangent_space.nvm`（fast）— expected exit 0, got exit 1 -- READING_REFUSAL {"transform":"jvp","function":"int_escape","cause":"loop"}
- `transpose_loop_escape.two_values_of_two_kinds.nvm`（fast）— expected exit 0, got exit 1 -- LAW_APPLIED {"transform":"transpose","function":"read_outer","law":"add_t","uri":":op/add

## ④ 与上一份全量读数逐名比

上一份：`2026-11-28-daily-all-reds.tsv`，**262 条红**，尖 `7c3693ff8e`，2026-11-28 早（约 27 小时前）。本份：**79 条红**，尖 `a8d6a3062994`，2026-11-29 16:27。

**新增 9 条**（今天新出现在表里的，才叫"甲"）：

- `docs.links/docs.snippets_compile` — expected exit 0, got exit 1
- `linear.backend_differential/backend_differential.tree` — expected exit 0, got exit 1 -- node:path:1223
- `modules.stdlib_registry/registry.docs_complete` — expected exit 0, got exit 1
- `perf.training_steps/mlp_step.fvm` — expected exit 0, got exit 1
- `perf.training_steps/mlp_step.nvm` — expected exit 0, got exit 1
- `perf.training_steps/transformer_step.nvm` — expected exit 0, got exit 1
- `perf.training_steps/transformer_step.profile` — expected exit 0, got exit 1 -- (transformer_step)/home/zjwei/camel-work/merge-seat-2/test/cases/perf/transformer_step.cm
- `tools.autodiff_migration_ledger/tools.autodiff_migration_ledger.ratchet` — expected exit 0, got exit 1
- `trans.cpp/every_expect_program_links_no_runtime` — expected exit 0, got exit 1

**"新出现在表里"不等于"今天新坏的"**：本份跑了 16336 例、上一份 16218 例（`fast 9920 → 10009`、`milestone 5398 → 5425`、`slow 900 → 902`），用例集本身多了 118 例；而且上一份没有逐例清单，只有红表，所以一条名字昨天若是绿或被跳过，今天红的就会落进上面这 9 条里。其中 4 条属于 `perf.training_steps`（milestone 层的 perf），它们的计划文件 2026-10-22 就有了 ⇒ **这 4 条更可能是"昨天没红/没跑到、今天红了"，不是新写的用例**。

**消失 192 条**（上一份有、这一份没有）。**这 192 条逐条查过今天的状态**，不是一句"变好了"：

- **186 条今天真的绿了**（在本份读数里是 pass）；
- **3 条今天带着 known-fail 标记**（标记不是修好）：`compositions/compositions.grad_vjp_g_zero.fvm`、`compositions/compositions.grad_vjp_g_zero.nvm`、`modules.onnx/ort_loop_loaded_weights`；
- **2 条今天被跳过**（跳过不是绿）：`tools.grammar/grammar.files`、`tools.grammar/grammar.tables`；
- **1 条今天不在读数里**（计划里已无这一例）：`modules.onnx/pass_export_refusal_located.request_in_arm_json`。

注意"跨基"：这 186 条变绿的，功劳属于这 27 小时里落地的一批车道，**不能指名到某一条**——除非逐条去查它被哪一笔改过。

逐名全表：

- `compile.chain/sync.pure_call_has_no_edge_to_the_statement_beside_it`
- `compile.diag_catalog/catalog.doc_is_generated`
- `compile.diag_json/passes_never_run_json`
- `compile.unused_values/unused_values.help_let_sync_is_not_a_program`
- `compositions/compositions.grad_vjp_g_zero.fvm`
- `compositions/compositions.grad_vjp_g_zero.nvm`
- `consistency.attempt/attempt.bad_call.argument`
- `consistency.attempt/attempt.bad_calls`
- `consistency.attempt/attempt.not_isolated.fault_in_argument.fvm`
- `consistency.attempt/attempt.not_isolated.fault_in_argument.jit`
- `consistency.attempt/attempt.not_isolated.fault_in_argument.nvm`
- `consistency.attempt/attempt.not_isolated.fault_in_argument.prl`
- `consistency.attempt/attempt.not_isolated.fault_outside.fvm`
- `consistency.attempt/attempt.not_isolated.fault_outside.jit`
- `consistency.attempt/attempt.not_isolated.fault_outside.nvm`
- `consistency.attempt/attempt.not_isolated.fault_outside.prl`
- `consistency.attempt/attempt.refuse.grad`
- `consistency.attempt/attempt.refuse.onnx`
- `consistency.attempt/attempt.resources.fault.fvm`
- `consistency.attempt/attempt.resources.fault.jit`
- `consistency.attempt/attempt.resources.fault.nvm`
- `consistency.attempt/attempt.resources.fault.prl`
- `consistency.attempt/attempt.translate.cpp`
- `consistency.faults_optimized/fault.float_div_zero.fvm`
- `consistency.faults_optimized/fault.float_div_zero.jit`
- `consistency.faults_optimized/fault.float_div_zero.nvm`
- `consistency.faults_optimized/fault.float_div_zero.prl`
- `consistency.faults_optimized/fault.float_nan_to_int.fvm`
- `consistency.faults_optimized/fault.float_nan_to_int.jit`
- `consistency.faults_optimized/fault.float_nan_to_int.nvm`
- `consistency.faults_optimized/fault.float_nan_to_int.prl`
- `consistency.faults_optimized/fault.float_text_overflow.fvm`
- `consistency.faults_optimized/fault.float_text_overflow.jit`
- `consistency.faults_optimized/fault.float_text_overflow.nvm`
- `consistency.faults_optimized/fault.float_text_overflow.prl`
- `consistency.faults_optimized/fault.float_text_underflow.fvm`
- `consistency.faults_optimized/fault.float_text_underflow.jit`
- `consistency.faults_optimized/fault.float_text_underflow.nvm`
- `consistency.faults_optimized/fault.float_text_underflow.prl`
- `consistency.faults_optimized/fault.float_to_int_range.fvm`
- `consistency.faults_optimized/fault.float_to_int_range.jit`
- `consistency.faults_optimized/fault.float_to_int_range.nvm`
- `consistency.faults_optimized/fault.float_to_int_range.prl`
- `consistency.faults_optimized/fault.i32_out_of_range.fvm`
- `consistency.faults_optimized/fault.i32_out_of_range.jit`
- `consistency.faults_optimized/fault.i32_out_of_range.nvm`
- `consistency.faults_optimized/fault.i32_out_of_range.prl`
- `consistency.faults_optimized/fault.in_closure.fvm`
- `consistency.faults_optimized/fault.in_closure.jit`
- `consistency.faults_optimized/fault.in_closure.nvm`
- `consistency.faults_optimized/fault.in_closure.prl`
- `consistency.faults_optimized/fault.index_out_of_range.fvm`
- `consistency.faults_optimized/fault.index_out_of_range.jit`
- `consistency.faults_optimized/fault.index_out_of_range.nvm`
- `consistency.faults_optimized/fault.index_out_of_range.prl`
- `consistency.faults_optimized/fault.int_text_blank.fvm`
- `consistency.faults_optimized/fault.int_text_blank.jit`
- `consistency.faults_optimized/fault.int_text_blank.nvm`
- `consistency.faults_optimized/fault.int_text_blank.prl`
- `consistency.faults_optimized/fault.int_text_out_of_range.fvm`
- `consistency.faults_optimized/fault.int_text_out_of_range.jit`
- `consistency.faults_optimized/fault.int_text_out_of_range.nvm`
- `consistency.faults_optimized/fault.int_text_out_of_range.prl`
- `consistency.faults_optimized/fault.int_text_trailing.fvm`
- `consistency.faults_optimized/fault.int_text_trailing.jit`
- `consistency.faults_optimized/fault.int_text_trailing.nvm`
- `consistency.faults_optimized/fault.int_text_trailing.prl`
- `consistency.faults_optimized/fault.mod_zero_in_function.fvm`
- `consistency.faults_optimized/fault.mod_zero_in_function.jit`
- `consistency.faults_optimized/fault.mod_zero_in_function.nvm`
- `consistency.faults_optimized/fault.mod_zero_in_function.prl`
- `consistency.faults_optimized/fault.negative_index.fvm`
- `consistency.faults_optimized/fault.negative_index.jit`
- `consistency.faults_optimized/fault.negative_index.nvm`
- `consistency.faults_optimized/fault.negative_index.prl`
- `consistency.faults_optimized/fault.slice_negative_bound.fvm`
- `consistency.faults_optimized/fault.slice_negative_bound.jit`
- `consistency.faults_optimized/fault.slice_negative_bound.nvm`
- `consistency.faults_optimized/fault.slice_negative_bound.prl`
- `consistency.faults_optimized/fault.slice_out_of_range.fvm`
- `consistency.faults_optimized/fault.slice_out_of_range.jit`
- `consistency.faults_optimized/fault.slice_out_of_range.nvm`
- `consistency.faults_optimized/fault.slice_out_of_range.prl`
- `consistency.generic_values/generic_values.err_each_waits.nvm`
- `consistency.generic_values/generic_values.err_no_context.nvm`
- `consistency.new_values/new_values.dropped_foreach_lambda`
- `consistency.partial_application/partial_application.err_argument_type.nvm`
- `consistency.partial_application/partial_application.err_configured_twice.nvm`
- `consistency.partial_application/partial_application.err_context_argument_name.nvm`
- `examples/examples.case_study.drop_print.fvm`
- `examples/examples.case_study.drop_print.jit`
- `examples/examples.case_study.drop_print.nvm`
- `examples/examples.case_study.drop_print.prl`
- `exemplars/01_scalar_boundary`
- `exemplars/02_branch_shape_contract`
- `exemplars/05_effect_order`
- `floatgate/floatgate.f32_loop_state_cotangent_port.nvm`
- `linear.loops/loops.grad_loop_collect`
- `linear.loops/loops.native_callback.fault`
- `linear.loops/loops.native_callback.fault.scheduler`
- `linear.loops/loops.open_rank_round_iterate_round`
- `linear.subscript/subscript.step_zero_const`
- `mm.gc_poison_sweep/poison:compile.diag_json:passes_never_run_json`
- `mm.gc_poison_sweep/poison:compile.unused_values:unused_values.help_let_sync_is_not_a_program`
- `mm.gc_poison_sweep/poison:consistency.attempt:attempt.bad_call.argument`
- `mm.gc_poison_sweep/poison:consistency.attempt:attempt.bad_calls`
- `mm.gc_poison_sweep/poison:consistency.attempt:attempt.not_isolated.fault_in_argument.fvm`
- `mm.gc_poison_sweep/poison:consistency.attempt:attempt.not_isolated.fault_in_argument.jit`
- `mm.gc_poison_sweep/poison:consistency.attempt:attempt.not_isolated.fault_in_argument.nvm`
- `mm.gc_poison_sweep/poison:consistency.attempt:attempt.not_isolated.fault_in_argument.prl`
- `mm.gc_poison_sweep/poison:consistency.attempt:attempt.not_isolated.fault_outside.fvm`
- `mm.gc_poison_sweep/poison:consistency.attempt:attempt.not_isolated.fault_outside.jit`
- `mm.gc_poison_sweep/poison:consistency.attempt:attempt.not_isolated.fault_outside.nvm`
- `mm.gc_poison_sweep/poison:consistency.attempt:attempt.not_isolated.fault_outside.prl`
- `mm.gc_poison_sweep/poison:consistency.attempt:attempt.refuse.grad`
- `mm.gc_poison_sweep/poison:consistency.attempt:attempt.refuse.onnx`
- `mm.gc_poison_sweep/poison:consistency.attempt:attempt.translate.cpp`
- `mm.gc_poison_sweep/poison:linear.loops:loops.grad_loop_collect`
- `mm.gc_poison_sweep/poison:linear.loops:loops.open_rank_round_iterate_round`
- `mm.gc_poison_sweep/poison:linear.subscript:subscript.step_zero_const`
- `mm.gc_poison_sweep/poison:modules.graph:constant_folding_makes_a_value`
- `mm.gc_poison_sweep/poison:modules.graph:node_kinds_match_the_graph`
- `mm.gc_poison_sweep/poison:modules.graph:types_and_node_kind`
- `mm.gc_poison_sweep/poison:modules.graph_outline:outline_delivers_a_graph_the_bytecode_vm_can_compile`
- `mm.gc_poison_sweep/poison:modules.graph_outline:outline_delivers_the_graph_it_makes`
- `mm.gc_poison_sweep/poison:modules.rules:rules.alternate_alternates_rounds`
- `mm.gc_poison_sweep/poison:modules.rules:rules.repeat_counts_rounds`
- `mm.gc_poison_sweep/poison:modules.rules:rules.repeat_honours_the_budget`
- `mm.gc_poison_sweep/poison:modules.rules:rules.until_honours_the_budget`
- `mm.gc_poison_sweep/poison:modules.rules:rules.until_reads_the_predicate_before_a_round`
- `mm.gc_poison_sweep/poison:modules.tensor.bounds:slice_runtime`
- `mm.gc_poison_sweep/poison:modules.tensor.dtype:npy_generic_wrapper_mismatch`
- `mm.gc_poison_sweep/poison:modules.tensor.shape_inference:si_as_fails`
- `mm.gc_poison_sweep/poison:modules.tensor.shape_inference:si_as_fails_fvm`
- `mm.gc_poison_sweep/poison:modules.tensor.shape_inference:si_as_fails_jit`
- `mm.gc_poison_sweep/poison:modules.tensor.shape_inference:si_as_fails_prl`
- `mm.gc_poison_sweep/poison:modules.tensor:op_stats.table.fvm`
- `mm.gc_poison_sweep/poison:modules.tensor:op_stats.table.nvm`
- `mm.gc_poison_sweep/poison:transforms:transpose_loop_escape.two_states_before_the_escape.nvm`
- `modules.fusion_group/fusion_group.profile.none`
- `modules.graph/constant_folding_makes_a_value`
- `modules.graph/constant_folding_survives_a_safepoint`
- `modules.graph/node_kinds_match_the_graph`
- `modules.graph/types_and_node_kind`
- `modules.graph_outline/outline_delivers_a_graph_the_bytecode_vm_can_compile`
- `modules.graph_outline/outline_delivers_the_graph_it_makes`
- `modules.import_audit/import.audit`
- `modules.onnx/as_refusal.constant_fails.operator`
- `modules.onnx/as_refusal.constant_fails.pass`
- `modules.onnx/export_impure_op`
- `modules.onnx/export_unsupported_op`
- `modules.onnx/ort_loop_loaded_weights`
- `modules.onnx/pass_export_refusal_located.request_in_arm_json`
- `modules.rules/rules.alternate_alternates_rounds`
- `modules.rules/rules.repeat_counts_rounds`
- `modules.rules/rules.repeat_honours_the_budget`
- `modules.rules/rules.until_honours_the_budget`
- `modules.rules/rules.until_reads_the_predicate_before_a_round`
- `modules.tensor.bounds/slice_runtime`
- `modules.tensor.dtype/npy_generic_wrapper_mismatch`
- `modules.tensor.shape_inference/si_as_fails`
- `modules.tensor.shape_inference/si_as_fails_fvm`
- `modules.tensor.shape_inference/si_as_fails_jit`
- `modules.tensor.shape_inference/si_as_fails_prl`
- `modules.tensor/op_stats.table.fvm`
- `modules.tensor/op_stats.table.nvm`
- `opt.commit_refusal/commit_refusal.loop_body_read`
- `opt.edges/order_edge_on_a_pure_node_is_refused`
- `opt.generic/fold_cast.failing_fails_at_run_time`
- `opt.inline/loop_wait_after_inline.non_contiguous_loop.refused`
- `opt.inline/loop_wait_after_inline.two_loops_interleaved.refused`
- `opt.inline_use/inline_keeps_stdout.inline.nvm`
- `opt.inline_use/inline_keeps_stdout.twice_inline.nvm`
- `opt.inline_use/inline_keeps_stdout.twice_write.nvm`
- `opt.inline_use/inline_keeps_stdout.write.nvm`
- `opt.progen/progen_seed_4`
- `opt.writings/opt.writings.greedy_fusion_reads_no_writing`
- `opt.writings/opt.writings.two_effects_wall_clock`
- `perf.fib/fvm_timeit`
- `perf.fib/inline_fvm_timeit`
- `perf.gc/gc_live_gb.mark_sweep`
- `tools.compile_bench/compile_bench.smoke`
- `tools.grammar/grammar.files`
- `tools.grammar/grammar.tables`
- `trans.effect_trace/macro_body_effect_stage`
- `trans.pass_dump/dump_after_each_pass`
- `trans.source_spelling/every_generator_writes_source_the_parser_reads`
- `transforms/transpose_loop_escape.names_the_value_one_read.nvm`
- `transforms/transpose_loop_escape.one_value_read_twice_is_one_capture.nvm`
- `transforms/transpose_loop_escape.second_state_of_the_same_loop.nvm`
- `transforms/transpose_loop_escape.two_states_before_the_escape.nvm`
- `transforms/transpose_runs_a_loop_rounds_backwards.nvm`

## ⑤ 这份读数能回答什么、不能回答什么

能：**今天这棵树上，哪些例在它自己的层上是红的，名字一条不多一条不少**——包括那些只在 `slow`、`milestone` 层上跑、任何晋级表都不会出现的红（本份 79 条里有 66 条是这两层的）。

不能：**不能回答"哪个变快了/变慢了"**（负载 53.8，秒数不可比），**也不能回答"某条红是谁修好的"**（跨基，除非逐条去查那 27 小时里动了它的车道）。
