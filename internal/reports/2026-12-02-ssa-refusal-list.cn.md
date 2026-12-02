# `--lowering ssa` 的拒绝名单（12-02）

**决策者 `D-1202-053` ①要的三张名单，逐条。只读语料：没有改代码、用例、设计文档，也没有新造进仓库的量具。**

## 〇、读数与出处

- **树**：`probe/ssa-refusal-list @ 5a63602624`，基于 `origin/integration 6ca5daa225`。枝上只多两个探针文件（`test/cases/probe/ssa_refusal_list.mjs`、`test/plans/probe/ssa_refusal_list.plan.toml`），都不是 `.cml`，不进语料。**枝保留、未合**，为这次读数的可复现。
- **bin**：跑的就是这棵树的 `out/latest`，本次由 `camel-remote.ps1` stamp。日志原文：`[provenance] tip 5a63602624905d76793c1a13644e18752ec350dd | binary built 2026-12-02T11:42:00+08:00 | artefact camel mtime 2026-12-02T11:42:00+08:00 sha256 bbe90e8d731d`；`[STEP] Stamped out/latest/build-info.json: 5a63602624 (clean), 1414 source files, fingerprint d16f2669e8a2`。
- **命令**：每例一跑 `camel --lowering ssa <绝对路径> std::nop`，`cwd` = 仓库根，`jobs=8`，每例 60 s 超时。取 stderr 里**第一条** `does not handle …` 诊断（编译器在第一条拒绝处 `throw BuildAbortException`，一例至多一条）。
- **语料**：`git ls-files -z -- test/cases benchmarks src/stdlib` 过滤 `.cml` = **4669** 个程序。
- **过程**：`camel-remote.ps1 -Plan test/plans/probe/ssa_refusal_list.plan.toml -Tier slow`，build 15.0 s + test 25.6 s（8 并）。11:41 起跑、11:42 结束，没占 12:10 之后的机位。

## 一、自洽总数（一行）

`4669 = 4473 通 + 196 拒`；`196 = VarArgument 90 + Captured 52 + ArmCrossingValue 23 + Flat 21 + Arm 7 + ArmValueType 2 + LoopCarried 1`；`Flat 21 = 只写类型的 var 19 + 具名 var 2`（后两条是 `test/cases/linear/match/let_multi_binding.cml`、`test/cases/tools/grammar/types.cml`）。本页三张名单合计 `81 = 52 + 19 + (7 + 2 + 1)`。

## 二、`Captured` 52 例

| 用例路径 | 类 | 诊断首句（原文） | 首个诊断位置 |
|---|---|---|---|
| ``test/cases/compile/array_shape/rank_zero_slot_var.cml`` | Captured | ``--lowering ssa does not handle a captured `var` yet: the `var` written.`` | ``test/cases/compile/array_shape/rank_zero_slot_var.cml:11:9`` |
| ``test/cases/compile/array_shape/rank_zero_var_slot.cml`` | Captured | ``--lowering ssa does not handle a captured `var` yet: the `var` value.`` | ``test/cases/compile/array_shape/rank_zero_var_slot.cml:10:9`` |
| ``test/cases/compile/decorators/blocks.cml`` | Captured | ``--lowering ssa does not handle a captured `var` yet: the `var` v.`` | ``test/cases/compile/decorators/blocks.cml:94:9`` |
| ``test/cases/compile/function_values/nested_function_value.cml`` | Captured | ``--lowering ssa does not handle a captured `var` yet: the `var` c.`` | ``test/cases/compile/function_values/nested_function_value.cml:39:9`` |
| ``test/cases/compile/module_load/recursive_late_local_var.cml`` | Captured | ``--lowering ssa does not handle a captured `var` yet: the `var` count.`` | ``test/cases/compile/module_load/recursive_late_local_var.cml:9:9`` |
| ``test/cases/compile/state_escape/err_escape_array.cml`` | Captured | ``--lowering ssa does not handle a captured `var` yet: the `var` acc.`` | ``test/cases/compile/state_escape/err_escape_array.cml:13:9`` |
| ``test/cases/compile/state_escape/err_escape_field.cml`` | Captured | ``--lowering ssa does not handle a captured `var` yet: the `var` acc.`` | ``test/cases/compile/state_escape/err_escape_field.cml:15:9`` |
| ``test/cases/compile/state_escape/err_escape_into_closure.cml`` | Captured | ``--lowering ssa does not handle a captured `var` yet: the `var` acc.`` | ``test/cases/compile/state_escape/err_escape_into_closure.cml:13:9`` |
| ``test/cases/compile/state_escape/err_escape_return.cml`` | Captured | ``--lowering ssa does not handle a captured `var` yet: the `var` acc.`` | ``test/cases/compile/state_escape/err_escape_return.cml:15:9`` |
| ``test/cases/compile/state_escape/err_escape_stored_by_callee.cml`` | Captured | ``--lowering ssa does not handle a captured `var` yet: the `var` acc.`` | ``test/cases/compile/state_escape/err_escape_stored_by_callee.cml:17:9`` |
| ``test/cases/compile/state_escape/ok_read_escape_array.cml`` | Captured | ``--lowering ssa does not handle a captured `var` yet: the `var` acc.`` | ``test/cases/compile/state_escape/ok_read_escape_array.cml:14:9`` |
| ``test/cases/compile/state_escape/ok_read_escape_field.cml`` | Captured | ``--lowering ssa does not handle a captured `var` yet: the `var` acc.`` | ``test/cases/compile/state_escape/ok_read_escape_field.cml:18:9`` |
| ``test/cases/compile/state_escape/ok_read_escape_into_closure.cml`` | Captured | ``--lowering ssa does not handle a captured `var` yet: the `var` acc.`` | ``test/cases/compile/state_escape/ok_read_escape_into_closure.cml:16:9`` |
| ``test/cases/compile/state_escape/ok_read_escape_return.cml`` | Captured | ``--lowering ssa does not handle a captured `var` yet: the `var` acc.`` | ``test/cases/compile/state_escape/ok_read_escape_return.cml:24:9`` |
| ``test/cases/compile/state_escape/ok_read_escape_stored_by_callee.cml`` | Captured | ``--lowering ssa does not handle a captured `var` yet: the `var` acc.`` | ``test/cases/compile/state_escape/ok_read_escape_stored_by_callee.cml:24:9`` |
| ``test/cases/compile/static_expansion/fields_and_access.cml`` | Captured | ``--lowering ssa does not handle a captured `var` yet: the `var` count.`` | ``test/cases/compile/static_expansion/fields_and_access.cml:40:9`` |
| ``test/cases/compile/static_expansion/indices.cml`` | Captured | ``--lowering ssa does not handle a captured `var` yet: the `var` sum.`` | ``test/cases/compile/static_expansion/indices.cml:31:9`` |
| ``test/cases/compile/static_expansion/static_access_not_constant_var.cml`` | Captured | ``--lowering ssa does not handle a captured `var` yet: the `var` k.`` | ``test/cases/compile/static_expansion/static_access_not_constant_var.cml:7:9`` |
| ``test/cases/compile/static_expansion/static_access_shadowed_key.cml`` | Captured | ``--lowering ssa does not handle a captured `var` yet: the `var` n.`` | ``test/cases/compile/static_expansion/static_access_shadowed_key.cml:3:13`` |
| ``test/cases/compile/static_expansion/static_loop.cml`` | Captured | ``--lowering ssa does not handle a captured `var` yet: the `var` sum.`` | ``test/cases/compile/static_expansion/static_loop.cml:31:9`` |
| ``test/cases/compile/static_expansion/type_position_empty_tuple.cml`` | Captured | ``--lowering ssa does not handle a captured `var` yet: the `var` rounds.`` | ``test/cases/compile/static_expansion/type_position_empty_tuple.cml:28:9`` |
| ``test/cases/compile/tags/graph.cml`` | Captured | ``--lowering ssa does not handle a captured `var` yet: the `var` a.`` | ``test/cases/compile/tags/graph.cml:20:9`` |
| ``test/cases/compile/var_closure/err_a_captured_nullable_var_is_not_narrowed.cml`` | Captured | ``--lowering ssa does not handle a captured `var` yet: the `var` o.`` | ``test/cases/compile/var_closure/err_a_captured_nullable_var_is_not_narrowed.cml:16:9`` |
| ``test/cases/compile/var_closure/err_captured_name_handed_to_var_parameter_in_a_closure.cml`` | Captured | ``--lowering ssa does not handle a captured `var` yet: the `var` x.`` | ``test/cases/compile/var_closure/err_captured_name_handed_to_var_parameter_in_a_closure.cml:18:9`` |
| ``test/cases/compile/var_closure/err_captured_var_handed_to_var_parameter.cml`` | Captured | ``--lowering ssa does not handle a captured `var` yet: the `var` x.`` | ``test/cases/compile/var_closure/err_captured_var_handed_to_var_parameter.cml:17:9`` |
| ``test/cases/compile/var_closure/err_captured_var_put_into_an_array.cml`` | Captured | ``--lowering ssa does not handle a captured `var` yet: the `var` c.`` | ``test/cases/compile/var_closure/err_captured_var_put_into_an_array.cml:19:9`` |
| ``test/cases/compile/var_closure/err_captured_var_written_after_the_closure.cml`` | Captured | ``--lowering ssa does not handle a captured `var` yet: the `var` x.`` | ``test/cases/compile/var_closure/err_captured_var_written_after_the_closure.cml:12:9`` |
| ``test/cases/compile/var_closure/err_closure_assigns_captured.cml`` | Captured | ``--lowering ssa does not handle a captured `var` yet: the `var` total.`` | ``test/cases/compile/var_closure/err_closure_assigns_captured.cml:13:9`` |
| ``test/cases/compile/var_closure/err_discarded_result_of_a_captured_name.cml`` | Captured | ``--lowering ssa does not handle a captured `var` yet: the `var` xs.`` | ``test/cases/compile/var_closure/err_discarded_result_of_a_captured_name.cml:13:9`` |
| ``test/cases/compile/var_closure/err_in_place_operator_on_a_captured_array.cml`` | Captured | ``--lowering ssa does not handle a captured `var` yet: the `var` xs.`` | ``test/cases/compile/var_closure/err_in_place_operator_on_a_captured_array.cml:15:9`` |
| ``test/cases/compile/var_closure/ok_closure_in_loop_body.cml`` | Captured | ``--lowering ssa does not handle a captured `var` yet: the `var` step.`` | ``test/cases/compile/var_closure/ok_closure_in_loop_body.cml:12:13`` |
| ``test/cases/compile/var/closure_read.cml`` | Captured | ``--lowering ssa does not handle a captured `var` yet: the `var` x.`` | ``test/cases/compile/var/closure_read.cml:18:9`` |
| ``test/cases/consistency/new_values/dropped_foreach_lambda.cml`` | Captured | ``--lowering ssa does not handle a captured `var` yet: the `var` out.`` | ``test/cases/consistency/new_values/dropped_foreach_lambda.cml:8:9`` |
| ``test/cases/consistency/new_values/dropped_nested_block.cml`` | Captured | ``--lowering ssa does not handle a captured `var` yet: the `var` out.`` | ``test/cases/consistency/new_values/dropped_nested_block.cml:7:9`` |
| ``test/cases/consistency/new_values/unused_in_lambda.cml`` | Captured | ``--lowering ssa does not handle a captured `var` yet: the `var` out.`` | ``test/cases/consistency/new_values/unused_in_lambda.cml:7:9`` |
| ``test/cases/effects/err_capture_escapes.cml`` | Captured | ``--lowering ssa does not handle a captured `var` yet: the `var` acc.`` | ``test/cases/effects/err_capture_escapes.cml:14:9`` |
| ``test/cases/effects/ok_capture_local_var_as_value.cml`` | Captured | ``--lowering ssa does not handle a captured `var` yet: the `var` acc.`` | ``test/cases/effects/ok_capture_local_var_as_value.cml:13:9`` |
| ``test/cases/effects/ok_capture_local_var.cml`` | Captured | ``--lowering ssa does not handle a captured `var` yet: the `var` acc.`` | ``test/cases/effects/ok_capture_local_var.cml:16:9`` |
| ``test/cases/effects/var_parameter_write_outside_sync.cml`` | Captured | ``--lowering ssa does not handle a captured `var` yet: the `var` x.`` | ``test/cases/effects/var_parameter_write_outside_sync.cml:21:9`` |
| ``test/cases/linear/byref/var_capture_reference.cml`` | Captured | ``--lowering ssa does not handle a captured `var` yet: the `var` v.`` | ``test/cases/linear/byref/var_capture_reference.cml:32:9`` |
| ``test/cases/linear/runtime/var_between_statements.cml`` | Captured | ``--lowering ssa does not handle a captured `var` yet: the `var` a.`` | ``test/cases/linear/runtime/var_between_statements.cml:40:9`` |
| ``test/cases/modules/onnx/refusals/var_outer.cml`` | Captured | ``--lowering ssa does not handle a captured `var` yet: the `var` state.`` | ``test/cases/modules/onnx/refusals/var_outer.cml:10:9`` |
| ``test/cases/modules/selected_protection/dead_write.cml`` | Captured | ``--lowering ssa does not handle a captured `var` yet: the `var` c.`` | ``test/cases/modules/selected_protection/dead_write.cml:13:9`` |
| ``test/cases/modules/tiles/resident_cpu_block.cml`` | Captured | ``--lowering ssa does not handle a captured `var` yet: the `var` out.`` | ``test/cases/modules/tiles/resident_cpu_block.cml:15:9`` |
| ``test/cases/opt/adb67e081/rc04_seed72_within_call.cml`` | Captured | ``--lowering ssa does not handle a captured `var` yet: the `var` v16.`` | ``test/cases/opt/adb67e081/rc04_seed72_within_call.cml:30:9`` |
| ``test/cases/opt/adb67e081/rc04_seed72.cml`` | Captured | ``--lowering ssa does not handle a captured `var` yet: the `var` v16.`` | ``test/cases/opt/adb67e081/rc04_seed72.cml:6:9`` |
| ``test/cases/opt/e9/rc04_seed72.cml`` | Captured | ``--lowering ssa does not handle a captured `var` yet: the `var` v16.`` | ``test/cases/opt/e9/rc04_seed72.cml:6:9`` |
| ``test/cases/opt/effects/dead_write_dropped_closure.cml`` | Captured | ``--lowering ssa does not handle a captured `var` yet: the `var` c.`` | ``test/cases/opt/effects/dead_write_dropped_closure.cml:12:9`` |
| ``test/cases/opt/effects/dead_write_rooted_closure.cml`` | Captured | ``--lowering ssa does not handle a captured `var` yet: the `var` c.`` | ``test/cases/opt/effects/dead_write_rooted_closure.cml:14:9`` |
| ``test/cases/opt/inline_cycle/seed23_fold_inline_within_call.cml`` | Captured | ``--lowering ssa does not handle a captured `var` yet: the `var` v37.`` | ``test/cases/opt/inline_cycle/seed23_fold_inline_within_call.cml:124:9`` |
| ``test/cases/opt/inline_cycle/seed23_fold_inline.cml`` | Captured | ``--lowering ssa does not handle a captured `var` yet: the `var` v37.`` | ``test/cases/opt/inline_cycle/seed23_fold_inline.cml:98:9`` |
| ``test/cases/parse/rulings/static_for_head_names.cml`` | Captured | ``--lowering ssa does not handle a captured `var` yet: the `var` sum.`` | ``test/cases/parse/rulings/static_for_head_names.cml:24:9`` |


## 三、只写类型的 `var` 19 例（`Flat` 族里的那一支）

| 用例路径 | 类 | 诊断首句（原文） | 首个诊断位置 |
|---|---|---|---|
| ``test/cases/compile/stream/generators_body_fault.cml`` | Flat（只写类型的 var） | ``--lowering ssa does not handle flat (sequence, `var` read and written, arithmetic, call) yet: the `var` a `var` declared with only its type.`` | ``test/cases/compile/stream/generators_body_fault.cml:1:1`` |
| ``test/cases/compile/stream/generators_cell_retype.cml`` | Flat（只写类型的 var） | ``--lowering ssa does not handle flat (sequence, `var` read and written, arithmetic, call) yet: the `var` a `var` declared with only its type.`` | ``test/cases/compile/stream/generators_cell_retype.cml:1:1`` |
| ``test/cases/compile/stream/generators_cell_type.cml`` | Flat（只写类型的 var） | ``--lowering ssa does not handle flat (sequence, `var` read and written, arithmetic, call) yet: the `var` a `var` declared with only its type.`` | ``test/cases/compile/stream/generators_cell_type.cml:1:1`` |
| ``test/cases/compile/stream/generators_destructured_local.cml`` | Flat（只写类型的 var） | ``--lowering ssa does not handle flat (sequence, `var` read and written, arithmetic, call) yet: the `var` a `var` declared with only its type.`` | ``test/cases/compile/stream/generators_destructured_local.cml:1:1`` |
| ``test/cases/compile/stream/generators_error_binding_across_yield.cml`` | Flat（只写类型的 var） | ``--lowering ssa does not handle flat (sequence, `var` read and written, arithmetic, call) yet: the `var` a `var` declared with only its type.`` | ``test/cases/compile/stream/generators_error_binding_across_yield.cml:1:1`` |
| ``test/cases/compile/stream/generators_for_yield.cml`` | Flat（只写类型的 var） | ``--lowering ssa does not handle flat (sequence, `var` read and written, arithmetic, call) yet: the `var` a `var` declared with only its type.`` | ``test/cases/compile/stream/generators_for_yield.cml:1:1`` |
| ``test/cases/compile/stream/generators_local_across_yield.cml`` | Flat（只写类型的 var） | ``--lowering ssa does not handle flat (sequence, `var` read and written, arithmetic, call) yet: the `var` a `var` declared with only its type.`` | ``test/cases/compile/stream/generators_local_across_yield.cml:1:1`` |
| ``test/cases/compile/stream/generators_loop_computed_initialiser.cml`` | Flat（只写类型的 var） | ``--lowering ssa does not handle flat (sequence, `var` read and written, arithmetic, call) yet: the `var` a `var` declared with only its type.`` | ``test/cases/compile/stream/generators_loop_computed_initialiser.cml:1:1`` |
| ``test/cases/compile/stream/generators_loop_shared_cell.cml`` | Flat（只写类型的 var） | ``--lowering ssa does not handle flat (sequence, `var` read and written, arithmetic, call) yet: the `var` a `var` declared with only its type.`` | ``test/cases/compile/stream/generators_loop_shared_cell.cml:1:1`` |
| ``test/cases/compile/stream/generators_loop_two_states.cml`` | Flat（只写类型的 var） | ``--lowering ssa does not handle flat (sequence, `var` read and written, arithmetic, call) yet: the `var` a `var` declared with only its type.`` | ``test/cases/compile/stream/generators_loop_two_states.cml:1:1`` |
| ``test/cases/compile/stream/generators_loop.cml`` | Flat（只写类型的 var） | ``--lowering ssa does not handle flat (sequence, `var` read and written, arithmetic, call) yet: the `var` a `var` declared with only its type.`` | ``test/cases/compile/stream/generators_loop.cml:1:1`` |
| ``test/cases/compile/stream/generators_match_binding_across_yield.cml`` | Flat（只写类型的 var） | ``--lowering ssa does not handle flat (sequence, `var` read and written, arithmetic, call) yet: the `var` a `var` declared with only its type.`` | ``test/cases/compile/stream/generators_match_binding_across_yield.cml:1:1`` |
| ``test/cases/compile/stream/generators_match.cml`` | Flat（只写类型的 var） | ``--lowering ssa does not handle flat (sequence, `var` read and written, arithmetic, call) yet: the `var` a `var` declared with only its type.`` | ``test/cases/compile/stream/generators_match.cml:1:1`` |
| ``test/cases/compile/stream/generators_no_sync.cml`` | Flat（只写类型的 var） | ``--lowering ssa does not handle flat (sequence, `var` read and written, arithmetic, call) yet: the `var` a `var` declared with only its type.`` | ``test/cases/compile/stream/generators_no_sync.cml:1:1`` |
| ``test/cases/compile/stream/generators_shapes_consumed.cml`` | Flat（只写类型的 var） | ``--lowering ssa does not handle flat (sequence, `var` read and written, arithmetic, call) yet: the `var` a `var` declared with only its type.`` | ``test/cases/compile/stream/generators_shapes_consumed.cml:1:1`` |
| ``test/cases/compile/stream/generators.cml`` | Flat（只写类型的 var） | ``--lowering ssa does not handle flat (sequence, `var` read and written, arithmetic, call) yet: the `var` a `var` declared with only its type.`` | ``test/cases/compile/stream/generators.cml:1:1`` |
| ``test/cases/compile/stream/yield_formatting.cml`` | Flat（只写类型的 var） | ``--lowering ssa does not handle flat (sequence, `var` read and written, arithmetic, call) yet: the `var` a `var` declared with only its type.`` | ``test/cases/compile/stream/yield_formatting.cml:1:1`` |
| ``test/cases/compile/stream/yield_statement.cml`` | Flat（只写类型的 var） | ``--lowering ssa does not handle flat (sequence, `var` read and written, arithmetic, call) yet: the `var` a `var` declared with only its type.`` | ``test/cases/compile/stream/yield_statement.cml:1:1`` |
| ``test/cases/compile/var_closure/ok_generator_body_is_not_a_program_closure.cml`` | Flat（只写类型的 var） | ``--lowering ssa does not handle flat (sequence, `var` read and written, arithmetic, call) yet: the `var` a `var` declared with only its type.`` | ``test/cases/compile/var_closure/ok_generator_body_is_not_a_program_closure.cml:1:1`` |


## 四、Arm 家族 10 例（Arm 7 + ArmValueType 2 + LoopCarried 1）

| 用例路径 | 类 | 诊断首句（原文） | 首个诊断位置 |
|---|---|---|---|
| ``benchmarks/rq3/capture/lang/mingpt_generate.cml`` | Arm | ``--lowering ssa does not handle a branch arm yet: the `var` best_logit.`` | ``benchmarks/rq3/capture/lang/mingpt_generate.cml:46:9`` |
| ``test/cases/compile/stream/generators_early_stop.cml`` | Arm | ``--lowering ssa does not handle a branch arm yet: the `var` __gen_pc__.`` | ``test/cases/compile/stream/generators_early_stop.cml:1:1`` |
| ``test/cases/compile/stream/generators_error_element.cml`` | Arm | ``--lowering ssa does not handle a branch arm yet: the `var` __gen_pc__.`` | ``test/cases/compile/stream/generators_error_element.cml:1:1`` |
| ``test/cases/compile/stream/generators_sync_order.cml`` | Arm | ``--lowering ssa does not handle a branch arm yet: the `var` __gen_pc__.`` | ``test/cases/compile/stream/generators_sync_order.cml:1:1`` |
| ``test/cases/compile/stream/yield_multi_value.cml`` | Arm | ``--lowering ssa does not handle a branch arm yet: the `var` __gen_pc__.`` | ``test/cases/compile/stream/yield_multi_value.cml:1:1`` |
| ``test/cases/feat/mm/capacity/perm_query_types.cml`` | Arm | ``--lowering ssa does not handle a branch arm yet: the `var` v41.`` | ``test/cases/feat/mm/capacity/perm_query_types.cml:108:9`` |
| ``test/cases/trans/cml/arm_read.cml`` | Arm | ``--lowering ssa does not handle a branch arm yet: the `var` t.`` | ``test/cases/trans/cml/arm_read.cml:28:9`` |
| ``benchmarks/rq1/matrix/b4_sieve.cml`` | ArmValueType | ``--lowering ssa does not handle a branch arm whose value does not fit the JOIN's type yet: the `if` written here.`` | ``benchmarks/rq1/matrix/b4_sieve.cml:11:9`` |
| ``test/cases/probe/inplace_append/arm_last_use.cml`` | ArmValueType | ``--lowering ssa does not handle a branch arm whose value does not fit the JOIN's type yet: the `if` written here.`` | ``test/cases/probe/inplace_append/arm_last_use.cml:4:9`` |
| ``test/cases/compile/stream/generators_yield_in_block.cml`` | LoopCarried | ``--lowering ssa does not handle a loop-carried `var` yet: the `var` __gen_pc__.`` | ``test/cases/compile/stream/generators_yield_in_block.cml:1:1`` |


## 五、计数对账：旧报告 54/55 与这次 52

- **`54 / 55` 是什么**：旧页 `internal/reports/2026-12-01-ssa-corpus-shapes.cn.md:202` 的第二张表两列是「按首条归类 **54**」与「任意出现 **55**」——**同一批用例的两个口径**，不是两次不同的测量；一例报了不止一条 `does not handle` 才有 55。本页按「每例第一条」，与那 54 同口径。
- **那 54 的树是 `ed86f29a6357`**（旧页 §口径对账 的当尖），这次是 `6ca5daa225`。两次之间语料**只删了一个 `.cml`**（`test/cases/para/core/filter_keeps_all.cml`，不是捕获形状），**新增 57 个**；这次 52 条里**只有 1 条**在 `ed86f29a6357` 上还不存在（`test/cases/compile/module_load/recursive_late_local_var.cml`）。
- 于是 `54 − 3 + 1 = 52` 与「降级在这两个提交之间多答上了 3 例捕获形状」相容——但**这不是证明**：旧页没留 54 条的全名单，我也没有复跑旧树（12:10 后机位不归我）。**54→52 的逐例去向：未核。** 能核的是上面三条（删 1、增 57、52 里 1 条是新增）。
- 另外 `ExportedValue` 那一档在旧页是 60 例，这次 **0 例**：模块顶层 `var` 现在不再被拒（`loweringClassName` 的 `ExportedValue` 仍在本树 `src/compile/src/gir/ssa_lowering.cpp:18`，但语料里已无程序撞上）。`ArmCrossingValue`（23 例）与 `ArmValueType`（2 例）是旧页之后才拆出来的具名档（提交 `247605e849`、`9b8af031a0`）。

## 六、位置读数的一条说明

位置列是编译器打印那一行原文里的位置（原文形如 `(模块)/绝对路径:行:列: [Error]: --lowering ssa does not handle …`；这里去掉绝对前缀、留 `仓库相对路径:行:列`）。**81 条里有 24 条打印 `文件:1:1`**，集中在 `test/cases/compile/stream/generators*` 与 `yield_*` 一族——那是编译器给的声明位置，不是抽取时的默认值；为什么落在 `1:1`（合成声明的 origin）**未核**，没有读那一条构造。
