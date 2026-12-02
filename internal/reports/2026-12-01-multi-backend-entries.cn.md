# 哪些计划声明了多后端条目：`-Backends` 生效范围的底账

**所测树**：`origin/integration` = `3f0e2bd2f4`（`docs: the round from 07:40 to 07:50 -- narrowing is not optional`），枝 `docsgen/multi-backend-entries`，工作树 `D:\Projects\Camel-wt\multi-be-entries`。
**性质**：只读。没有改计划、没有改 runner、没有跑闸；本页是这次唯一新增（加 `internal/reports/README` 索引一行）。
**怎么数的**：不在本页手写解析，而是 `import` 被测树自己的 `test/tools/run-tests.mjs`，用它的 `loadPlanEntries(planPath)` 读每份计划、用它的 `testTier(doc, test)` 判层——数的是 runner 的答案，不是第二套解析。走法同 runner 对目录目标的走法：`test/plans` 下递归收集 `*.plan.toml`（526 份），逐条 entry 判层，只数 `fast`。
**口径**：一条 entry 的副本数 = 它的 `backends` 列表长度；没有 `backends` 列表的 entry 是 1 次运行。`单后端（fvm）` 一列 = 每条 entry 读一次；`全部后端` 一列 = 每条 entry 读它声明的每一个后端。

## 一、底账的三个数

| 量 | 数 |
|---|---|
| 计划文件（`test/plans` 下 `.plan.toml`） | 526 |
| fast 层 entry（每条读一次） | 5066 |
| 其中声明 ≥2 个后端的 entry | **991** |
| 这些 entry 的副本数（读全部后端时） | **3408** |
| 整层读全部后端的用例数 | **7483** |
| 多出来的用例（7483 − 5066） | **2417** |
| 声明了多后端 entry 的计划文件 | 158 |

⇒ 只读 fvm 时整层是 **5066** 条，读全部后端时是 **7483** 条（+2417，47.7%）。这就是 `-Backends` 生效范围的底账：**它的效果只落在 991 条多后端 entry 上**（占 entry 的 19.6%），其余 4075 条无论读多少后端都是一次运行。

## 二、后端组合（14 种，按条目数）

| 组合 | 条目 |
|---|---|
| `nvm,fvm,jit,prl` | 668 |
| `nvm,fvm` | 235 |
| `nvm,fvm,jit` | 56 |
| `fvm,prl` | 8 |
| `nvm,fvm,jit,prl,inline_jit` | 7 |
| `jit,inline_jit` | 5 |
| `nvm,fvm,prl` | 4 |
| `nvm,fvm,jit_hot_threshold0,inline_jit_hot_threshold0` | 2 |
| `fvm,jit_hot_threshold0` | 1 |
| `inline_nvm,inline_fvm,inline_jit` | 1 |
| `inline_nvm,inline_fvm,prl_no_bytecode` | 1 |
| `jit_hot_threshold0,inline_jit_hot_threshold0` | 1 |
| `jit_hot_threshold0,inline_jit_hot_threshold0,prl_no_bytecode` | 1 |
| `nvm,inline_nvm,inline_fvm,inline_jit` | 1 |

出现的后端名（10 个）：`fvm`(981)、`nvm`(973)、`jit`(736)、`prl`(687)、`inline_jit`(14)、`jit_hot_threshold0`(5)、`inline_jit_hot_threshold0`(4)、`inline_nvm`(3)、`inline_fvm`(3)、`prl_no_bytecode`(2)。

## 三、按计划聚合（158 份计划有多后端条目，按条目数降序）

| 计划 | 多后端条目 | 副本数 | 若读全部，比读一次多 |
|---|---|---|---|
| `test/plans/feat/modules/autodiff_library_reverse.plan.toml` | 56 | 115 | +59 |
| `test/plans/feat/opt/e9.plan.toml` | 54 | 216 | +162 |
| `test/plans/feat/consistency/faults_optimized.plan.toml` | 41 | 164 | +123 |
| `test/plans/feat/consistency/faults.plan.toml` | 41 | 164 | +123 |
| `test/plans/feat/consistency/values.plan.toml` | 35 | 140 | +105 |
| `test/plans/feat/consistency/limits.plan.toml` | 32 | 111 | +79 |
| `test/plans/feat/linear/loops.plan.toml` | 31 | 118 | +87 |
| `test/plans/feat/compile/transforms.plan.toml` | 29 | 63 | +34 |
| `test/plans/feat/opt/effects_kept.plan.toml` | 27 | 108 | +81 |
| `test/plans/feat/compile/rulesets.plan.toml` | 24 | 62 | +38 |
| `test/plans/feat/modules/autodiff.plan.toml` | 24 | 79 | +55 |
| `test/plans/feat/modules/stdlib_faults.plan.toml` | 24 | 96 | +72 |
| `test/plans/feat/modules/tensor.plan.toml` | 20 | 68 | +48 |
| `test/plans/feat/compile/stream.plan.toml` | 15 | 60 | +45 |
| `test/plans/feat/consistency/entry.plan.toml` | 14 | 56 | +42 |
| `test/plans/feat/compile/effects_syntax.plan.toml` | 13 | 50 | +37 |
| `test/plans/feat/compile/impl.plan.toml` | 13 | 50 | +37 |
| `test/plans/feat/compile/literal_context.plan.toml` | 13 | 52 | +39 |
| `test/plans/feat/compile/ref.plan.toml` | 13 | 52 | +39 |
| `test/plans/feat/compile/collections.plan.toml` | 12 | 48 | +36 |
| `test/plans/feat/consistency/entering.plan.toml` | 12 | 48 | +36 |
| `test/plans/feat/linear/var_path_argument.plan.toml` | 11 | 33 | +22 |
| `test/plans/feat/modules/graph_values.plan.toml` | 11 | 36 | +25 |
| `test/plans/feat/modules/stdlib_reduced.plan.toml` | 11 | 44 | +33 |
| `test/plans/feat/transforms/loop_gradient.plan.toml` | 11 | 22 | +11 |
| `test/plans/feat/modules/tensor/dtype.plan.toml` | 10 | 36 | +26 |
| `test/plans/feat/compile/rules_angle_args.plan.toml` | 9 | 18 | +9 |
| `test/plans/feat/consistency/attempt.plan.toml` | 9 | 36 | +27 |
| `test/plans/feat/consistency/cleanup.plan.toml` | 9 | 36 | +27 |
| `test/plans/feat/modules/rules.plan.toml` | 9 | 22 | +13 |
| `test/plans/feat/modules/stdlib_values.plan.toml` | 9 | 36 | +27 |
| `test/plans/feat/opt/fault_preservation.plan.toml` | 9 | 36 | +27 |
| `test/plans/feat/compile/type_packs.plan.toml` | 8 | 20 | +12 |
| `test/plans/feat/consistency/unwrap.plan.toml` | 8 | 32 | +24 |
| `test/plans/feat/consistency/new_values.plan.toml` | 7 | 26 | +19 |
| `test/plans/feat/modules/ddpm_primitives.plan.toml` | 7 | 21 | +14 |
| `test/plans/feat/opt/algebra.plan.toml` | 7 | 28 | +21 |
| `test/plans/feat/parse/rulings.plan.toml` | 7 | 28 | +21 |
| `test/plans/feat/compile/fstring.plan.toml` | 6 | 24 | +18 |
| `test/plans/feat/compile/ssa_lowering.plan.toml` | 6 | 18 | +12 |
| `test/plans/feat/linear/fvm_nvm_agree.plan.toml` | 6 | 12 | +6 |
| `test/plans/feat/modules/optim.plan.toml` | 6 | 24 | +18 |
| `test/plans/feat/para/handoff.plan.toml` | 6 | 13 | +7 |
| `test/plans/feat/compile/pipe_propagation.plan.toml` | 5 | 10 | +5 |
| `test/plans/feat/compile/region_roots.plan.toml` | 5 | 20 | +15 |
| `test/plans/feat/consistency/operator_overloads.plan.toml` | 5 | 20 | +15 |
| `test/plans/feat/linear/loops_in_arms.plan.toml` | 5 | 16 | +11 |
| `test/plans/feat/linear/subscript.plan.toml` | 5 | 18 | +13 |
| `test/plans/feat/modules/jax_alignment.plan.toml` | 5 | 25 | +20 |
| `test/plans/feat/modules/nn.plan.toml` | 5 | 20 | +15 |
| `test/plans/feat/modules/tensor/named_dims.plan.toml` | 5 | 18 | +13 |
| `test/plans/feat/opt/analysis.plan.toml` | 5 | 10 | +5 |
| `test/plans/feat/transforms/split.plan.toml` | 5 | 12 | +7 |
| `test/plans/feat/compile/extent_expressions.plan.toml` | 4 | 16 | +12 |
| `test/plans/feat/compile/extent_of.plan.toml` | 4 | 8 | +4 |
| `test/plans/feat/compile/match_type_guard.plan.toml` | 4 | 8 | +4 |
| `test/plans/feat/compile/when_overloads.plan.toml` | 4 | 8 | +4 |
| `test/plans/feat/modules/array_kernels.plan.toml` | 4 | 8 | +4 |
| `test/plans/feat/modules/definitions.plan.toml` | 4 | 16 | +12 |
| `test/plans/feat/opt/control_data.plan.toml` | 4 | 16 | +12 |
| `test/plans/feat/opt/equal_branch.plan.toml` | 4 | 16 | +12 |
| `test/plans/feat/opt/gate_value.plan.toml` | 4 | 16 | +12 |
| `test/plans/feat/opt/never_exit.plan.toml` | 4 | 16 | +12 |
| `test/plans/feat/opt/splice_place.plan.toml` | 4 | 16 | +12 |
| `test/plans/feat/opt/unused_value_chain.plan.toml` | 4 | 12 | +8 |
| `test/plans/feat/transforms/compositions.plan.toml` | 4 | 8 | +4 |
| `test/plans/feat/compile/enum.plan.toml` | 3 | 12 | +9 |
| `test/plans/feat/compile/equality.plan.toml` | 3 | 11 | +8 |
| `test/plans/feat/compile/expected_type_through_calls.plan.toml` | 3 | 12 | +9 |
| `test/plans/feat/compile/literals.plan.toml` | 3 | 12 | +9 |
| `test/plans/feat/compile/match_guard.plan.toml` | 3 | 6 | +3 |
| `test/plans/feat/compile/param_defaults.plan.toml` | 3 | 12 | +9 |
| `test/plans/feat/consistency/decorated_overloads_export.plan.toml` | 3 | 12 | +9 |
| `test/plans/feat/consistency/fail_never.plan.toml` | 3 | 12 | +9 |
| `test/plans/feat/consistency/generic_values.plan.toml` | 3 | 12 | +9 |
| `test/plans/feat/consistency/narrowing.plan.toml` | 3 | 12 | +9 |
| `test/plans/feat/consistency/partial_application.plan.toml` | 3 | 12 | +9 |
| `test/plans/feat/linear/var_reference.plan.toml` | 3 | 10 | +7 |
| `test/plans/feat/modules/array_reduction_kernels.plan.toml` | 3 | 12 | +9 |
| `test/plans/feat/modules/autodiff_library_forward.plan.toml` | 3 | 6 | +3 |
| `test/plans/feat/modules/json_value.plan.toml` | 3 | 12 | +9 |
| `test/plans/feat/modules/math_kernels.plan.toml` | 3 | 8 | +5 |
| `test/plans/feat/modules/random.plan.toml` | 3 | 12 | +9 |
| `test/plans/feat/modules/remat.plan.toml` | 3 | 6 | +3 |
| `test/plans/feat/modules/rules_quant.plan.toml` | 3 | 6 | +3 |
| `test/plans/feat/modules/stream_library.plan.toml` | 3 | 8 | +5 |
| `test/plans/feat/modules/tensor_int_division.plan.toml` | 3 | 12 | +9 |
| `test/plans/feat/modules/types_shapes.plan.toml` | 3 | 12 | +9 |
| `test/plans/feat/compile/branch_exit.plan.toml` | 2 | 8 | +6 |
| `test/plans/feat/compile/conversions.plan.toml` | 2 | 4 | +2 |
| `test/plans/feat/compile/decorators.plan.toml` | 2 | 8 | +6 |
| `test/plans/feat/compile/fold_calls.plan.toml` | 2 | 4 | +2 |
| `test/plans/feat/compile/match_type_array.plan.toml` | 2 | 4 | +2 |
| `test/plans/feat/compile/nullable_assign.plan.toml` | 2 | 6 | +4 |
| `test/plans/feat/compile/range_shared_names.plan.toml` | 2 | 4 | +2 |
| `test/plans/feat/compile/refwrite.plan.toml` | 2 | 8 | +6 |
| `test/plans/feat/compile/struct_join.plan.toml` | 2 | 4 | +2 |
| `test/plans/feat/compile/tags.plan.toml` | 2 | 6 | +4 |
| `test/plans/feat/compile/var.plan.toml` | 2 | 8 | +6 |
| `test/plans/feat/compile/when_arity.plan.toml` | 2 | 4 | +2 |
| `test/plans/feat/compile/with_arguments.plan.toml` | 2 | 4 | +2 |
| `test/plans/feat/compile/with_defaults.plan.toml` | 2 | 6 | +4 |
| `test/plans/feat/compile/with_overloads.plan.toml` | 2 | 4 | +2 |
| `test/plans/feat/consistency/comprehension.plan.toml` | 2 | 8 | +6 |
| `test/plans/feat/consistency/if_without_else.plan.toml` | 2 | 8 | +6 |
| `test/plans/feat/consistency/imported_value.plan.toml` | 2 | 8 | +6 |
| `test/plans/feat/consistency/logical_branch.plan.toml` | 2 | 8 | +6 |
| `test/plans/feat/consistency/unused_fallible.plan.toml` | 2 | 8 | +6 |
| `test/plans/feat/linear/loop_collect.plan.toml` | 2 | 8 | +6 |
| `test/plans/feat/modules/autodiff_inspection.plan.toml` | 2 | 6 | +4 |
| `test/plans/feat/modules/fusion_group.plan.toml` | 2 | 4 | +2 |
| `test/plans/feat/modules/graph.plan.toml` | 2 | 8 | +6 |
| `test/plans/feat/modules/json_accessor_error.plan.toml` | 2 | 8 | +6 |
| `test/plans/feat/modules/with_after_norm.plan.toml` | 2 | 8 | +6 |
| `test/plans/feat/opt/inline.plan.toml` | 2 | 8 | +6 |
| `test/plans/feat/opt/sync_chain.plan.toml` | 2 | 6 | +4 |
| `test/plans/feat/compile/array_shape/array_shape.plan.toml` | 1 | 2 | +1 |
| `test/plans/feat/compile/call_syntax.plan.toml` | 1 | 4 | +3 |
| `test/plans/feat/compile/comprehension_context.plan.toml` | 1 | 3 | +2 |
| `test/plans/feat/compile/expected_type_loop.plan.toml` | 1 | 2 | +1 |
| `test/plans/feat/compile/function_value_positions.plan.toml` | 1 | 4 | +3 |
| `test/plans/feat/compile/generic_join.plan.toml` | 1 | 2 | +1 |
| `test/plans/feat/compile/generics.plan.toml` | 1 | 5 | +4 |
| `test/plans/feat/compile/lambda_tuple_param.plan.toml` | 1 | 4 | +3 |
| `test/plans/feat/compile/modules_213.plan.toml` | 1 | 4 | +3 |
| `test/plans/feat/compile/numeric_permissions.plan.toml` | 1 | 4 | +3 |
| `test/plans/feat/compile/overloads.plan.toml` | 1 | 4 | +3 |
| `test/plans/feat/compile/pass_call.plan.toml` | 1 | 3 | +2 |
| `test/plans/feat/compile/range_as_array.plan.toml` | 1 | 4 | +3 |
| `test/plans/feat/compile/recursive_struct.plan.toml` | 1 | 4 | +3 |
| `test/plans/feat/compile/rest_params.plan.toml` | 1 | 4 | +3 |
| `test/plans/feat/compile/static_expansion.plan.toml` | 1 | 4 | +3 |
| `test/plans/feat/compile/struct_entry.plan.toml` | 1 | 2 | +1 |
| `test/plans/feat/compile/tag_permissions.plan.toml` | 1 | 3 | +2 |
| `test/plans/feat/compile/tagged.plan.toml` | 1 | 4 | +3 |
| `test/plans/feat/compile/utf8_strings.plan.toml` | 1 | 4 | +3 |
| `test/plans/feat/compile/when.plan.toml` | 1 | 2 | +1 |
| `test/plans/feat/consistency/declared_type.plan.toml` | 1 | 4 | +3 |
| `test/plans/feat/consistency/print_formats.plan.toml` | 1 | 4 | +3 |
| `test/plans/feat/consistency/snapshot_state.plan.toml` | 1 | 4 | +3 |
| `test/plans/feat/linear/closures_and_state.plan.toml` | 1 | 4 | +3 |
| `test/plans/feat/linear/hof_declared.plan.toml` | 1 | 4 | +3 |
| `test/plans/feat/mm/writings.plan.toml` | 1 | 2 | +1 |
| `test/plans/feat/modules/array_conversion.plan.toml` | 1 | 4 | +3 |
| `test/plans/feat/modules/array_merge_kernels.plan.toml` | 1 | 4 | +3 |
| `test/plans/feat/modules/array_sort_kernels.plan.toml` | 1 | 4 | +3 |
| `test/plans/feat/modules/array_sum_rounding.plan.toml` | 1 | 4 | +3 |
| `test/plans/feat/modules/array_whole.plan.toml` | 1 | 4 | +3 |
| `test/plans/feat/modules/conv2d_shaped_extent.plan.toml` | 1 | 4 | +3 |
| `test/plans/feat/modules/io.plan.toml` | 1 | 4 | +3 |
| `test/plans/feat/modules/json_typed.plan.toml` | 1 | 4 | +3 |
| `test/plans/feat/modules/naive_in_expert_out.plan.toml` | 1 | 3 | +2 |
| `test/plans/feat/modules/random_reference.plan.toml` | 1 | 4 | +3 |
| `test/plans/feat/modules/random_shuffle_kernels.plan.toml` | 1 | 4 | +3 |
| `test/plans/feat/modules/tensor/comparison.plan.toml` | 1 | 2 | +1 |
| `test/plans/feat/modules/tensor/compound_assign.plan.toml` | 1 | 4 | +3 |
| `test/plans/feat/para/core.plan.toml` | 1 | 2 | +1 |
| `test/plans/feat/parse/rules.plan.toml` | 1 | 2 | +1 |

## 四、条目清单（991 条，按计划、再按条目名）

| # | 计划 | 条目 | 声明的后端 | 副本数 |
|---|---|---|---|---|
| 1 | `feat/compile/array_shape/array_shape.plan.toml` | `index_on_a_rank_two_value` | `nvm,fvm` | 2 |
| 2 | `feat/compile/branch_exit.plan.toml` | `unused_arm_exit` | `nvm,fvm,jit,prl` | 4 |
| 3 | `feat/compile/branch_exit.plan.toml` | `used_arm_exit` | `nvm,fvm,jit,prl` | 4 |
| 4 | `feat/compile/call_syntax.plan.toml` | `call_syntax.pipeline_arguments` | `nvm,fvm,jit,prl` | 4 |
| 5 | `feat/compile/collections.plan.toml` | `callform_kept` | `nvm,fvm,jit,prl` | 4 |
| 6 | `feat/compile/collections.plan.toml` | `edges` | `nvm,fvm,jit,prl` | 4 |
| 7 | `feat/compile/collections.plan.toml` | `enum_keys` | `nvm,fvm,jit,prl` | 4 |
| 8 | `feat/compile/collections.plan.toml` | `fault_untyped_array` | `nvm,fvm,jit,prl` | 4 |
| 9 | `feat/compile/collections.plan.toml` | `generics` | `nvm,fvm,jit,prl` | 4 |
| 10 | `feat/compile/collections.plan.toml` | `macro_constant_trees` | `nvm,fvm,jit,prl` | 4 |
| 11 | `feat/compile/collections.plan.toml` | `macro_constants` | `nvm,fvm,jit,prl` | 4 |
| 12 | `feat/compile/collections.plan.toml` | `map_basic` | `nvm,fvm,jit,prl` | 4 |
| 13 | `feat/compile/collections.plan.toml` | `set_basic` | `nvm,fvm,jit,prl` | 4 |
| 14 | `feat/compile/collections.plan.toml` | `tree_paths` | `nvm,fvm,jit,prl` | 4 |
| 15 | `feat/compile/collections.plan.toml` | `tree_paths.flat` | `nvm,fvm,jit,prl` | 4 |
| 16 | `feat/compile/collections.plan.toml` | `user_names` | `nvm,fvm,jit,prl` | 4 |
| 17 | `feat/compile/comprehension_context.plan.toml` | `comprehension_context.annotated` | `nvm,fvm,jit` | 3 |
| 18 | `feat/compile/conversions.plan.toml` | `conversions.array_elementwise` | `nvm,fvm` | 2 |
| 19 | `feat/compile/conversions.plan.toml` | `conversions.type_variable` | `nvm,fvm` | 2 |
| 20 | `feat/compile/decorators.plan.toml` | `blocks` | `nvm,fvm,jit,prl` | 4 |
| 21 | `feat/compile/decorators.plan.toml` | `grants.results` | `nvm,fvm,jit,prl` | 4 |
| 22 | `feat/compile/effects_syntax.plan.toml` | `callback.captured_handle_through_the_optimizer` | `nvm,fvm,jit,prl` | 4 |
| 23 | `feat/compile/effects_syntax.plan.toml` | `callback.overcounted_writer_keeps_the_value` | `nvm,fvm,jit,prl` | 4 |
| 24 | `feat/compile/effects_syntax.plan.toml` | `callback.two_references_write_one_object` | `nvm,fvm,jit,prl` | 4 |
| 25 | `feat/compile/effects_syntax.plan.toml` | `callback.two_references_write_one_object_opt` | `nvm,fvm,jit,prl` | 4 |
| 26 | `feat/compile/effects_syntax.plan.toml` | `callback.two_references_write_one_object_unsynced` | `nvm,fvm,jit,prl` | 4 |
| 27 | `feat/compile/effects_syntax.plan.toml` | `callback.value_made_after_a_call_captures_its_version` | `nvm,fvm,jit,prl` | 4 |
| 28 | `feat/compile/effects_syntax.plan.toml` | `callback.write_through_parameter` | `nvm,fvm,jit,prl` | 4 |
| 29 | `feat/compile/effects_syntax.plan.toml` | `callback.write_through_parameter_opt` | `nvm,fvm,jit,prl` | 4 |
| 30 | `feat/compile/effects_syntax.plan.toml` | `callback.writer_table_through_callee` | `nvm,fvm` | 2 |
| 31 | `feat/compile/effects_syntax.plan.toml` | `clock.clause_promises_the_write` | `nvm,fvm,jit,prl` | 4 |
| 32 | `feat/compile/effects_syntax.plan.toml` | `pure.reads_a_ref` | `nvm,fvm,jit,prl` | 4 |
| 33 | `feat/compile/effects_syntax.plan.toml` | `pure.reads_an_external_resource` | `nvm,fvm,jit,prl` | 4 |
| 34 | `feat/compile/effects_syntax.plan.toml` | `var_parameter.write_outside_sync` | `nvm,fvm,jit,prl` | 4 |
| 35 | `feat/compile/enum.plan.toml` | `cross_module` | `nvm,fvm,jit,prl` | 4 |
| 36 | `feat/compile/enum.plan.toml` | `generic_tree` | `nvm,fvm,jit,prl` | 4 |
| 37 | `feat/compile/enum.plan.toml` | `shapes` | `nvm,fvm,jit,prl` | 4 |
| 38 | `feat/compile/equality.plan.toml` | `equality.collections_compare_by_content` | `nvm,fvm,jit,prl` | 4 |
| 39 | `feat/compile/equality.plan.toml` | `equality.inline` | `inline_nvm,inline_fvm,inline_jit` | 3 |
| 40 | `feat/compile/equality.plan.toml` | `equality.negates_the_whole_comparison` | `nvm,fvm,jit,prl` | 4 |
| 41 | `feat/compile/expected_type_loop.plan.toml` | `expected_type_loop.parts` | `nvm,fvm` | 2 |
| 42 | `feat/compile/expected_type_through_calls.plan.toml` | `expected.parameter_holes` | `nvm,fvm,jit,prl` | 4 |
| 43 | `feat/compile/expected_type_through_calls.plan.toml` | `expected.same_value_in_every_position` | `nvm,fvm,jit,prl` | 4 |
| 44 | `feat/compile/expected_type_through_calls.plan.toml` | `expected.through_the_result_variable` | `nvm,fvm,jit,prl` | 4 |
| 45 | `feat/compile/extent_expressions.plan.toml` | `extent_expressions.call_values` | `nvm,fvm,jit,prl` | 4 |
| 46 | `feat/compile/extent_expressions.plan.toml` | `extent_expressions.conv2d_pipeline` | `nvm,fvm,jit,prl` | 4 |
| 47 | `feat/compile/extent_expressions.plan.toml` | `extent_expressions.conv2d_shape` | `nvm,fvm,jit,prl` | 4 |
| 48 | `feat/compile/extent_expressions.plan.toml` | `extent_expressions.values` | `nvm,fvm,jit,prl` | 4 |
| 49 | `feat/compile/extent_of.plan.toml` | `extent_of.an_array_of_arrays_answers_its_own_extent` | `nvm,fvm` | 2 |
| 50 | `feat/compile/extent_of.plan.toml` | `extent_of.open_rank_numbers` | `nvm,fvm` | 2 |
| 51 | `feat/compile/extent_of.plan.toml` | `extent_of.stated_shape_numbers` | `nvm,fvm` | 2 |
| 52 | `feat/compile/extent_of.plan.toml` | `extent_of.three_nested_dimensions_answers_the_outermost` | `nvm,fvm` | 2 |
| 53 | `feat/compile/fold_calls.plan.toml` | `fold_calls.key` | `nvm,fvm` | 2 |
| 54 | `feat/compile/fold_calls.plan.toml` | `fold_calls.recursive` | `nvm,fvm` | 2 |
| 55 | `feat/compile/fstring.plan.toml` | `fstring_basic` | `nvm,fvm,jit,prl` | 4 |
| 56 | `feat/compile/fstring.plan.toml` | `fstring_comment_then_expression` | `nvm,fvm,jit,prl` | 4 |
| 57 | `feat/compile/fstring.plan.toml` | `fstring_escapes` | `nvm,fvm,jit,prl` | 4 |
| 58 | `feat/compile/fstring.plan.toml` | `fstring_multiline` | `nvm,fvm,jit,prl` | 4 |
| 59 | `feat/compile/fstring.plan.toml` | `fstring_nested` | `nvm,fvm,jit,prl` | 4 |
| 60 | `feat/compile/fstring.plan.toml` | `fstring_spec_matches_format` | `nvm,fvm,jit,prl` | 4 |
| 61 | `feat/compile/function_value_positions.plan.toml` | `value_positions` | `nvm,fvm,jit,prl` | 4 |
| 62 | `feat/compile/generic_join.plan.toml` | `generic_join.named_anonymous` | `nvm,fvm` | 2 |
| 63 | `feat/compile/generics.plan.toml` | `generic_exported` | `nvm,fvm,jit,prl,inline_jit` | 5 |
| 64 | `feat/compile/impl.plan.toml` | `impl.agreement` | `nvm,fvm,jit,prl` | 4 |
| 65 | `feat/compile/impl.plan.toml` | `impl.cross_module.disagreement` | `nvm,fvm,jit,prl` | 4 |
| 66 | `feat/compile/impl.plan.toml` | `impl.cross_module.run` | `nvm,fvm,jit,prl` | 4 |
| 67 | `feat/compile/impl.plan.toml` | `impl.differential` | `nvm,fvm,jit,prl` | 4 |
| 68 | `feat/compile/impl.plan.toml` | `impl.disagreement` | `nvm,fvm,jit,prl` | 4 |
| 69 | `feat/compile/impl.plan.toml` | `impl.generic_executor` | `nvm,fvm,jit,prl` | 4 |
| 70 | `feat/compile/impl.plan.toml` | `impl.grad.body` | `nvm,fvm,jit,prl` | 4 |
| 71 | `feat/compile/impl.plan.toml` | `impl.grad.body.library` | `nvm,fvm` | 2 |
| 72 | `feat/compile/impl.plan.toml` | `impl.kernel_arms` | `nvm,fvm,jit,prl` | 4 |
| 73 | `feat/compile/impl.plan.toml` | `impl.kernel_arms.agreement` | `nvm,fvm,jit,prl` | 4 |
| 74 | `feat/compile/impl.plan.toml` | `impl.kernel_arms.plain` | `nvm,fvm,jit,prl` | 4 |
| 75 | `feat/compile/impl.plan.toml` | `impl.ordinary_run` | `nvm,fvm,jit,prl` | 4 |
| 76 | `feat/compile/impl.plan.toml` | `impl.when_arms_disjoint` | `nvm,fvm,jit,prl` | 4 |
| 77 | `feat/compile/lambda_tuple_param.plan.toml` | `map_tuple_param` | `nvm,fvm,jit,prl` | 4 |
| 78 | `feat/compile/literal_context.plan.toml` | `context.arm_exit` | `nvm,fvm,jit,prl` | 4 |
| 79 | `feat/compile/literal_context.plan.toml` | `context.arm_value` | `nvm,fvm,jit,prl` | 4 |
| 80 | `feat/compile/literal_context.plan.toml` | `context.arrow_receiver` | `nvm,fvm,jit,prl` | 4 |
| 81 | `feat/compile/literal_context.plan.toml` | `context.boxed_position` | `nvm,fvm,jit,prl` | 4 |
| 82 | `feat/compile/literal_context.plan.toml` | `context.composite_argument` | `nvm,fvm,jit,prl` | 4 |
| 83 | `feat/compile/literal_context.plan.toml` | `context.composite_holes` | `nvm,fvm,jit,prl` | 4 |
| 84 | `feat/compile/literal_context.plan.toml` | `context.composite_holes_positions` | `nvm,fvm,jit,prl` | 4 |
| 85 | `feat/compile/literal_context.plan.toml` | `context.composite_rounding` | `nvm,fvm,jit,prl` | 4 |
| 86 | `feat/compile/literal_context.plan.toml` | `context.comprehension_position` | `nvm,fvm,jit,prl` | 4 |
| 87 | `feat/compile/literal_context.plan.toml` | `context.data_literal` | `nvm,fvm,jit,prl` | 4 |
| 88 | `feat/compile/literal_context.plan.toml` | `context.empty_array` | `nvm,fvm,jit,prl` | 4 |
| 89 | `feat/compile/literal_context.plan.toml` | `context.loop_state` | `nvm,fvm,jit,prl` | 4 |
| 90 | `feat/compile/literal_context.plan.toml` | `context.order` | `nvm,fvm,jit,prl` | 4 |
| 91 | `feat/compile/literals.plan.toml` | `literal_conversion.fits` | `nvm,fvm,jit,prl` | 4 |
| 92 | `feat/compile/literals.plan.toml` | `literal_range.limits` | `nvm,fvm,jit,prl` | 4 |
| 93 | `feat/compile/literals.plan.toml` | `number_token_forms` | `nvm,fvm,jit,prl` | 4 |
| 94 | `feat/compile/match_guard.plan.toml` | `match_guard.first_match_wins` | `nvm,fvm` | 2 |
| 95 | `feat/compile/match_guard.plan.toml` | `match_guard.literal_type` | `nvm,fvm` | 2 |
| 96 | `feat/compile/match_guard.plan.toml` | `match_guard.matched_value_evaluated_once` | `nvm,fvm` | 2 |
| 97 | `feat/compile/match_type_array.plan.toml` | `match_type.array_dims` | `nvm,fvm` | 2 |
| 98 | `feat/compile/match_type_array.plan.toml` | `match_type.array_shape` | `nvm,fvm` | 2 |
| 99 | `feat/compile/match_type_guard.plan.toml` | `match_type.guard_cached` | `nvm,fvm` | 2 |
| 100 | `feat/compile/match_type_guard.plan.toml` | `match_type.guard_dispatch` | `nvm,fvm` | 2 |
| 101 | `feat/compile/match_type_guard.plan.toml` | `match_type.guard_same_text` | `nvm,fvm` | 2 |
| 102 | `feat/compile/match_type_guard.plan.toml` | `match_type.shape_of_before` | `nvm,fvm` | 2 |
| 103 | `feat/compile/modules_213.plan.toml` | `modules_213.values_cpp` | `nvm,fvm,jit,prl` | 4 |
| 104 | `feat/compile/nullable_assign.plan.toml` | `nullable_assign.argument_before_a_computed_argument` | `nvm,fvm,jit` | 3 |
| 105 | `feat/compile/nullable_assign.plan.toml` | `nullable_assign.enters` | `nvm,fvm,jit` | 3 |
| 106 | `feat/compile/numeric_permissions.plan.toml` | `results.backends` | `nvm,fvm,jit,prl` | 4 |
| 107 | `feat/compile/overloads.plan.toml` | `decorated_overloads` | `nvm,fvm,jit,prl` | 4 |
| 108 | `feat/compile/param_defaults.plan.toml` | `param_defaults.applied` | `nvm,fvm,jit,prl` | 4 |
| 109 | `feat/compile/param_defaults.plan.toml` | `param_defaults.named_across_overloads` | `nvm,fvm,jit,prl` | 4 |
| 110 | `feat/compile/param_defaults.plan.toml` | `param_defaults.stdlib_named_args` | `nvm,fvm,jit,prl` | 4 |
| 111 | `feat/compile/pass_call.plan.toml` | `cse_on_a_function` | `nvm,fvm,jit` | 3 |
| 112 | `feat/compile/pipe_propagation.plan.toml` | `pipe.call_forms` | `nvm,fvm` | 2 |
| 113 | `feat/compile/pipe_propagation.plan.toml` | `pipe.operator_array_payload` | `nvm,fvm` | 2 |
| 114 | `feat/compile/pipe_propagation.plan.toml` | `pipe.operator_payload` | `nvm,fvm` | 2 |
| 115 | `feat/compile/pipe_propagation.plan.toml` | `pipe.propagate` | `nvm,fvm` | 2 |
| 116 | `feat/compile/pipe_propagation.plan.toml` | `pipe.wrapped_first` | `nvm,fvm` | 2 |
| 117 | `feat/compile/range_as_array.plan.toml` | `range.as_array` | `nvm,fvm,jit,prl` | 4 |
| 118 | `feat/compile/range_shared_names.plan.toml` | `shared_names.array_versions` | `nvm,fvm` | 2 |
| 119 | `feat/compile/range_shared_names.plan.toml` | `shared_names.range_versions` | `nvm,fvm` | 2 |
| 120 | `feat/compile/recursive_struct.plan.toml` | `recursive_struct.array` | `nvm,fvm,jit,prl` | 4 |
| 121 | `feat/compile/ref.plan.toml` | `ref.array_element` | `nvm,fvm,jit,prl` | 4 |
| 122 | `feat/compile/ref.plan.toml` | `ref.closure` | `nvm,fvm,jit,prl` | 4 |
| 123 | `feat/compile/ref.plan.toml` | `ref.closure_capture_control` | `nvm,fvm,jit,prl` | 4 |
| 124 | `feat/compile/ref.plan.toml` | `ref.closure_deep_capture_control` | `nvm,fvm,jit,prl` | 4 |
| 125 | `feat/compile/ref.plan.toml` | `ref.closure_in_container_control` | `nvm,fvm,jit,prl` | 4 |
| 126 | `feat/compile/ref.plan.toml` | `ref.compare_and_set` | `nvm,fvm,jit,prl` | 4 |
| 127 | `feat/compile/ref.plan.toml` | `ref.fetch_add` | `nvm,fvm,jit,prl` | 4 |
| 128 | `feat/compile/ref.plan.toml` | `ref.float` | `nvm,fvm,jit,prl` | 4 |
| 129 | `feat/compile/ref.plan.toml` | `ref.one_box_two_names` | `nvm,fvm,jit,prl` | 4 |
| 130 | `feat/compile/ref.plan.toml` | `ref.set_if_null` | `nvm,fvm,jit,prl` | 4 |
| 131 | `feat/compile/ref.plan.toml` | `ref.struct_control` | `nvm,fvm,jit,prl` | 4 |
| 132 | `feat/compile/ref.plan.toml` | `ref.unrelated_values` | `nvm,fvm,jit,prl` | 4 |
| 133 | `feat/compile/ref.plan.toml` | `ref.update_is_a_function` | `nvm,fvm,jit,prl` | 4 |
| 134 | `feat/compile/refwrite.plan.toml` | `refwrite.dead_arm` | `nvm,fvm,jit,prl` | 4 |
| 135 | `feat/compile/refwrite.plan.toml` | `refwrite.shapes` | `nvm,fvm,jit,prl` | 4 |
| 136 | `feat/compile/region_roots.plan.toml` | `region_roots.branch_statement` | `nvm,fvm,jit,prl` | 4 |
| 137 | `feat/compile/region_roots.plan.toml` | `region_roots.branch_statement_condition` | `nvm,fvm,jit,prl` | 4 |
| 138 | `feat/compile/region_roots.plan.toml` | `region_roots.branch_statement_kinds` | `nvm,fvm,jit,prl` | 4 |
| 139 | `feat/compile/region_roots.plan.toml` | `region_roots.plain_body` | `nvm,fvm,jit,prl` | 4 |
| 140 | `feat/compile/region_roots.plan.toml` | `region_roots.resource_write` | `nvm,fvm,jit,prl` | 4 |
| 141 | `feat/compile/rest_params.plan.toml` | `lambda_rest_empty_pack_forwarded` | `nvm,fvm,jit,prl` | 4 |
| 142 | `feat/compile/rules_angle_args.plan.toml` | `rules_angle_args.log_softmax_axes` | `nvm,fvm` | 2 |
| 143 | `feat/compile/rules_angle_args.plan.toml` | `rules_angle_args.log_softmax_non_uniform_lane` | `nvm,fvm` | 2 |
| 144 | `feat/compile/rules_angle_args.plan.toml` | `rules_angle_args.mean_axis_transpose` | `nvm,fvm` | 2 |
| 145 | `feat/compile/rules_angle_args.plan.toml` | `rules_angle_args.reshape` | `nvm,fvm` | 2 |
| 146 | `feat/compile/rules_angle_args.plan.toml` | `rules_angle_args.reshape_shape` | `nvm,fvm` | 2 |
| 147 | `feat/compile/rules_angle_args.plan.toml` | `rules_angle_args.softmax` | `nvm,fvm` | 2 |
| 148 | `feat/compile/rules_angle_args.plan.toml` | `rules_angle_args.softmax_after_layout` | `nvm,fvm` | 2 |
| 149 | `feat/compile/rules_angle_args.plan.toml` | `rules_angle_args.softmax_axes` | `nvm,fvm` | 2 |
| 150 | `feat/compile/rules_angle_args.plan.toml` | `transpose_needs_parameter_shape` | `nvm,fvm` | 2 |
| 151 | `feat/compile/rulesets.plan.toml` | `remat_keeps_a_captured_value` | `nvm,fvm` | 2 |
| 152 | `feat/compile/rulesets.plan.toml` | `rulesets_arity_keeps_two_primitives_apart` | `nvm,fvm` | 2 |
| 153 | `feat/compile/rulesets.plan.toml` | `rulesets_arity_of_a_call_counts_its_arguments` | `nvm,fvm` | 2 |
| 154 | `feat/compile/rulesets.plan.toml` | `rulesets_keys_are_derived_and_the_exceptions_are_printed` | `nvm,fvm` | 2 |
| 155 | `feat/compile/rulesets.plan.toml` | `rulesets_probe_missing_says_no_rule_for_div` | `nvm,fvm` | 2 |
| 156 | `feat/compile/rulesets.plan.toml` | `rulesets_rule_heads` | `nvm,fvm` | 2 |
| 157 | `feat/compile/rulesets.plan.toml` | `rulesets_two_types_one_spelling_are_two_laws` | `nvm,fvm` | 2 |
| 158 | `feat/compile/rulesets.plan.toml` | `rulesets_vmap_elementwise_keys` | `nvm,fvm` | 2 |
| 159 | `feat/compile/rulesets.plan.toml` | `rulesets.jvp_lift` | `nvm,fvm` | 2 |
| 160 | `feat/compile/rulesets.plan.toml` | `vmap_argmax_shifts_the_axis_and_agrees_with_row_by_row_map` | `nvm,fvm` | 2 |
| 161 | `feat/compile/rulesets.plan.toml` | `vmap_batches_the_element_of_a_row` | `nvm,fvm,jit,prl` | 4 |
| 162 | `feat/compile/rulesets.plan.toml` | `vmap_batches_the_product_of_two_arrays` | `nvm,fvm,jit,prl` | 4 |
| 163 | `feat/compile/rulesets.plan.toml` | `vmap_elementwise_agrees_with_row_by_row_map` | `nvm,fvm,jit,prl` | 4 |
| 164 | `feat/compile/rulesets.plan.toml` | `vmap_layout_ops_are_batched_through_their_written_arguments` | `nvm,fvm,jit,prl` | 4 |
| 165 | `feat/compile/rulesets.plan.toml` | `vmap_matmul_agrees_with_row_by_row_map` | `nvm,fvm` | 2 |
| 166 | `feat/compile/rulesets.plan.toml` | `vmap_reads_a_captured_value` | `nvm,fvm` | 2 |
| 167 | `feat/compile/rulesets.plan.toml` | `vmap_reductions_shift_the_axis_and_agree_with_row_by_row_map` | `nvm,fvm` | 2 |
| 168 | `feat/compile/rulesets.plan.toml` | `vmap_row_max_and_min_are_one_pass` | `nvm,fvm,jit,prl` | 4 |
| 169 | `feat/compile/rulesets.plan.toml` | `vmap_transform_agrees_with_row_by_row_map` | `nvm,fvm,jit,prl` | 4 |
| 170 | `feat/compile/rulesets.plan.toml` | `vmap_transform_refuses_a_call_by_name` | `nvm,fvm` | 2 |
| 171 | `feat/compile/rulesets.plan.toml` | `vmap_where_is_instantiated_on_the_value_arms` | `nvm,fvm,jit,prl` | 4 |
| 172 | `feat/compile/rulesets.plan.toml` | `vmap_whole_argmax_reads_each_row_as_one_line` | `nvm,fvm` | 2 |
| 173 | `feat/compile/rulesets.plan.toml` | `vmap_whole_extrema_keep_the_batch_axis_and_agree_with_row_by_row_map` | `nvm,fvm` | 2 |
| 174 | `feat/compile/rulesets.plan.toml` | `vmap_whole_reduction_keeps_the_batch_axis_and_agrees_with_row_by_row_map` | `nvm,fvm` | 2 |
| 175 | `feat/compile/ssa_lowering.plan.toml` | `ssa_lowering.arm_join.legacy` | `nvm,fvm,jit` | 3 |
| 176 | `feat/compile/ssa_lowering.plan.toml` | `ssa_lowering.arm_join.ssa` | `nvm,fvm,jit` | 3 |
| 177 | `feat/compile/ssa_lowering.plan.toml` | `ssa_lowering.arm_nested.legacy` | `nvm,fvm,jit` | 3 |
| 178 | `feat/compile/ssa_lowering.plan.toml` | `ssa_lowering.arm_nested.ssa` | `nvm,fvm,jit` | 3 |
| 179 | `feat/compile/ssa_lowering.plan.toml` | `ssa_lowering.arm_one_way.legacy` | `nvm,fvm,jit` | 3 |
| 180 | `feat/compile/ssa_lowering.plan.toml` | `ssa_lowering.arm_one_way.ssa` | `nvm,fvm,jit` | 3 |
| 181 | `feat/compile/static_expansion.plan.toml` | `typeof.same_number_in_two_modules` | `nvm,fvm,jit,prl` | 4 |
| 182 | `feat/compile/stream.plan.toml` | `stream.generator` | `nvm,fvm,jit,prl` | 4 |
| 183 | `feat/compile/stream.plan.toml` | `stream.generator_body_fault_ends_stream` | `nvm,fvm,jit,prl` | 4 |
| 184 | `feat/compile/stream.plan.toml` | `stream.generator_cell_across_pulls` | `nvm,fvm,jit,prl` | 4 |
| 185 | `feat/compile/stream.plan.toml` | `stream.generator_early_stop` | `nvm,fvm,jit,prl` | 4 |
| 186 | `feat/compile/stream.plan.toml` | `stream.generator_error_element` | `nvm,fvm,jit,prl` | 4 |
| 187 | `feat/compile/stream.plan.toml` | `stream.generator_for_yield` | `nvm,fvm,jit,prl` | 4 |
| 188 | `feat/compile/stream.plan.toml` | `stream.generator_loop` | `nvm,fvm,jit,prl` | 4 |
| 189 | `feat/compile/stream.plan.toml` | `stream.generator_loop_shared_cell` | `nvm,fvm,jit,prl` | 4 |
| 190 | `feat/compile/stream.plan.toml` | `stream.generator_loop_two_states` | `nvm,fvm,jit,prl` | 4 |
| 191 | `feat/compile/stream.plan.toml` | `stream.generator_sync_order` | `nvm,fvm,jit,prl` | 4 |
| 192 | `feat/compile/stream.plan.toml` | `stream.generator_yield_in_block` | `nvm,fvm,jit,prl` | 4 |
| 193 | `feat/compile/stream.plan.toml` | `stream.generator_yield_multi_value` | `nvm,fvm,jit,prl` | 4 |
| 194 | `feat/compile/stream.plan.toml` | `stream.generators_shapes_consumed` | `nvm,fvm,jit,prl` | 4 |
| 195 | `feat/compile/stream.plan.toml` | `stream.type_function_of_typeof` | `nvm,fvm,jit,prl` | 4 |
| 196 | `feat/compile/stream.plan.toml` | `stream.type_function_of_typeof_nested` | `nvm,fvm,jit,prl` | 4 |
| 197 | `feat/compile/struct_entry.plan.toml` | `struct_entry.concrete_into_open` | `nvm,fvm` | 2 |
| 198 | `feat/compile/struct_join.plan.toml` | `compile.struct_join.arms` | `nvm,fvm` | 2 |
| 199 | `feat/compile/struct_join.plan.toml` | `compile.struct_join.concat_and_equality` | `nvm,fvm` | 2 |
| 200 | `feat/compile/tag_permissions.plan.toml` | `permissions.results` | `nvm,fvm,prl` | 3 |
| 201 | `feat/compile/tagged.plan.toml` | `two_layer` | `nvm,fvm,jit,prl` | 4 |
| 202 | `feat/compile/tags.plan.toml` | `decl.run` | `nvm,fvm,jit,prl` | 4 |
| 203 | `feat/compile/tags.plan.toml` | `graph.run` | `nvm,fvm` | 2 |
| 204 | `feat/compile/transforms.plan.toml` | `broadcast_product_gradient_of_a_stated_shape` | `nvm,fvm` | 2 |
| 205 | `feat/compile/transforms.plan.toml` | `exp_gradient_of_a_stated_shape` | `nvm,fvm` | 2 |
| 206 | `feat/compile/transforms.plan.toml` | `extent_of_a_name_is_a_value_everywhere` | `nvm,fvm` | 2 |
| 207 | `feat/compile/transforms.plan.toml` | `extent_of_answers_a_known_operand` | `nvm,fvm` | 2 |
| 208 | `feat/compile/transforms.plan.toml` | `extent_of_answers_a_parameter_type` | `nvm,fvm` | 2 |
| 209 | `feat/compile/transforms.plan.toml` | `extent_of_answers_the_type` | `nvm,fvm` | 2 |
| 210 | `feat/compile/transforms.plan.toml` | `extent_of_filling_the_named_position_answers` | `nvm,fvm` | 2 |
| 211 | `feat/compile/transforms.plan.toml` | `extent_of_is_not_shape` | `nvm,fvm` | 2 |
| 212 | `feat/compile/transforms.plan.toml` | `f32_elementwise_gradient` | `nvm,fvm` | 2 |
| 213 | `feat/compile/transforms.plan.toml` | `first_with_as_param_moves_the_weight` | `nvm,fvm` | 2 |
| 214 | `feat/compile/transforms.plan.toml` | `layer_norm.jvp_reads_the_lane_and_the_jacobian` | `nvm,fvm` | 2 |
| 215 | `feat/compile/transforms.plan.toml` | `open_shape_f32_gradient` | `nvm,fvm` | 2 |
| 216 | `feat/compile/transforms.plan.toml` | `open_shape_loop_gradient` | `nvm,fvm` | 2 |
| 217 | `feat/compile/transforms.plan.toml` | `open_shape_loop_round_counts` | `nvm,fvm` | 2 |
| 218 | `feat/compile/transforms.plan.toml` | `open_shape_products_gradient` | `nvm,fvm` | 2 |
| 219 | `feat/compile/transforms.plan.toml` | `relu_gradient_of_a_stated_shape` | `nvm,fvm` | 2 |
| 220 | `feat/compile/transforms.plan.toml` | `sigmoid_gradient_of_a_stated_shape` | `nvm,fvm` | 2 |
| 221 | `feat/compile/transforms.plan.toml` | `softmax_gradient_open_shape` | `nvm,fvm` | 2 |
| 222 | `feat/compile/transforms.plan.toml` | `split_node_reads_tangent_then_computed_value` | `nvm,fvm` | 2 |
| 223 | `feat/compile/transforms.plan.toml` | `stated_shape_loop_gradient` | `nvm,fvm` | 2 |
| 224 | `feat/compile/transforms.plan.toml` | `tanh_gradient_of_a_stated_shape` | `nvm,fvm` | 2 |
| 225 | `feat/compile/transforms.plan.toml` | `transforms.gradient_of_array_pow_through_the_library` | `nvm,fvm,jit` | 3 |
| 226 | `feat/compile/transforms.plan.toml` | `transforms.jvp_matmul` | `nvm,fvm` | 2 |
| 227 | `feat/compile/transforms.plan.toml` | `transforms.with_grad_library_matches_engine` | `nvm,fvm` | 2 |
| 228 | `feat/compile/transforms.plan.toml` | `transpose_of_a_sum_over_a_parameter` | `nvm,fvm` | 2 |
| 229 | `feat/compile/transforms.plan.toml` | `transpose_refuses_a_parameter_value_it_cannot_be_handed` | `nvm,fvm` | 2 |
| 230 | `feat/compile/transforms.plan.toml` | `unread_parameter_zero_after_keepdims` | `nvm,fvm` | 2 |
| 231 | `feat/compile/transforms.plan.toml` | `vjp_api.analytic_gradient` | `nvm,fvm,jit,prl` | 4 |
| 232 | `feat/compile/transforms.plan.toml` | `vjp_api.library_grad_carries_the_second_with_value` | `nvm,fvm,jit,prl` | 4 |
| 233 | `feat/compile/type_packs.plan.toml` | `type_packs.function_pack_binding` | `nvm,fvm,jit,prl` | 4 |
| 234 | `feat/compile/type_packs.plan.toml` | `type_packs.function_pack_params` | `nvm,fvm` | 2 |
| 235 | `feat/compile/type_packs.plan.toml` | `type_packs.function_parts` | `nvm,fvm` | 2 |
| 236 | `feat/compile/type_packs.plan.toml` | `type_packs.gradient_type` | `nvm,fvm` | 2 |
| 237 | `feat/compile/type_packs.plan.toml` | `type_packs.rest_function` | `nvm,fvm` | 2 |
| 238 | `feat/compile/type_packs.plan.toml` | `type_packs.taken_apart_in_a_program` | `nvm,fvm` | 2 |
| 239 | `feat/compile/type_packs.plan.toml` | `type_packs.tangent_space` | `nvm,fvm` | 2 |
| 240 | `feat/compile/type_packs.plan.toml` | `type_packs.zip_values` | `nvm,fvm,jit,prl` | 4 |
| 241 | `feat/compile/utf8_strings.plan.toml` | `case_mapping` | `nvm,fvm,jit,prl` | 4 |
| 242 | `feat/compile/var.plan.toml` | `var.arm_declares_the_name_again_and_the_enclosing_value_stays` | `nvm,fvm,jit,prl` | 4 |
| 243 | `feat/compile/var.plan.toml` | `var.loop_state_starts_from_the_last_write` | `nvm,fvm,jit,prl` | 4 |
| 244 | `feat/compile/when_arity.plan.toml` | `when_arity.camel` | `nvm,fvm` | 2 |
| 245 | `feat/compile/when_arity.plan.toml` | `when_arity.native` | `nvm,fvm` | 2 |
| 246 | `feat/compile/when_overloads.plan.toml` | `when_overloads.generic` | `nvm,fvm` | 2 |
| 247 | `feat/compile/when_overloads.plan.toml` | `when_overloads.mixed` | `nvm,fvm` | 2 |
| 248 | `feat/compile/when_overloads.plan.toml` | `when_overloads.unselected_conversion` | `nvm,fvm` | 2 |
| 249 | `feat/compile/when_overloads.plan.toml` | `when_overloads.values` | `nvm,fvm` | 2 |
| 250 | `feat/compile/when.plan.toml` | `when.applied` | `nvm,fvm` | 2 |
| 251 | `feat/compile/with_arguments.plan.toml` | `with_arguments.overloads_by_count` | `nvm,fvm` | 2 |
| 252 | `feat/compile/with_arguments.plan.toml` | `with_arguments.positions` | `nvm,fvm` | 2 |
| 253 | `feat/compile/with_defaults.plan.toml` | `with_defaults.named_across_overloads` | `nvm,fvm,jit,prl` | 4 |
| 254 | `feat/compile/with_defaults.plan.toml` | `with_defaults.overloads` | `nvm,fvm` | 2 |
| 255 | `feat/compile/with_overloads.plan.toml` | `with_overloads.by_count` | `nvm,fvm` | 2 |
| 256 | `feat/compile/with_overloads.plan.toml` | `with_overloads.generic_explicit` | `nvm,fvm` | 2 |
| 257 | `feat/consistency/attempt.plan.toml` | `attempt.depth.limit` | `nvm,fvm,jit,prl` | 4 |
| 258 | `feat/consistency/attempt.plan.toml` | `attempt.kinds` | `nvm,fvm,jit,prl` | 4 |
| 259 | `feat/consistency/attempt.plan.toml` | `attempt.library.inline_opt` | `nvm,fvm,jit,prl` | 4 |
| 260 | `feat/consistency/attempt.plan.toml` | `attempt.lowest_index` | `nvm,fvm,jit,prl` | 4 |
| 261 | `feat/consistency/attempt.plan.toml` | `attempt.macro.ordinary` | `nvm,fvm,jit,prl` | 4 |
| 262 | `feat/consistency/attempt.plan.toml` | `attempt.nested` | `nvm,fvm,jit,prl` | 4 |
| 263 | `feat/consistency/attempt.plan.toml` | `attempt.pipeline.inline` | `nvm,fvm,jit,prl` | 4 |
| 264 | `feat/consistency/attempt.plan.toml` | `attempt.pipeline.none` | `nvm,fvm,jit,prl` | 4 |
| 265 | `feat/consistency/attempt.plan.toml` | `attempt.places` | `nvm,fvm,jit,prl` | 4 |
| 266 | `feat/consistency/cleanup.plan.toml` | `cleanup.exit_in_map` | `nvm,fvm,jit,prl` | 4 |
| 267 | `feat/consistency/cleanup.plan.toml` | `cleanup.exit_zero` | `nvm,fvm,jit,prl` | 4 |
| 268 | `feat/consistency/cleanup.plan.toml` | `cleanup.file_written_before_exit` | `nvm,fvm,jit,prl` | 4 |
| 269 | `feat/consistency/cleanup.plan.toml` | `cleanup.file_written_before_fault` | `nvm,fvm,jit,prl` | 4 |
| 270 | `feat/consistency/cleanup.plan.toml` | `cleanup.python_output_before_exit` | `nvm,fvm,jit,prl` | 4 |
| 271 | `feat/consistency/cleanup.plan.toml` | `cleanup.python_output_before_fault` | `nvm,fvm,jit,prl` | 4 |
| 272 | `feat/consistency/cleanup.plan.toml` | `cleanup.python_output_normal` | `nvm,fvm,jit,prl` | 4 |
| 273 | `feat/consistency/cleanup.plan.toml` | `cleanup.unflushed_print_exit` | `nvm,fvm,jit,prl` | 4 |
| 274 | `feat/consistency/cleanup.plan.toml` | `cleanup.unflushed_print_fault` | `nvm,fvm,jit,prl` | 4 |
| 275 | `feat/consistency/comprehension.plan.toml` | `comprehension.shadowed` | `nvm,fvm,jit,prl` | 4 |
| 276 | `feat/consistency/comprehension.plan.toml` | `comprehension.values` | `nvm,fvm,jit,prl` | 4 |
| 277 | `feat/consistency/declared_type.plan.toml` | `declared_type.same_type` | `nvm,fvm,jit,prl` | 4 |
| 278 | `feat/consistency/decorated_overloads_export.plan.toml` | `decorated_overloads_export.call_through_the_name` | `nvm,fvm,jit,prl` | 4 |
| 279 | `feat/consistency/decorated_overloads_export.plan.toml` | `decorated_overloads_export.decorated_alone` | `nvm,fvm,jit,prl` | 4 |
| 280 | `feat/consistency/decorated_overloads_export.plan.toml` | `decorated_overloads_export.plain_alone` | `nvm,fvm,jit,prl` | 4 |
| 281 | `feat/consistency/entering.plan.toml` | `entering.arm_cell` | `nvm,fvm,jit,prl` | 4 |
| 282 | `feat/consistency/entering.plan.toml` | `entering.arm_cell_void` | `nvm,fvm,jit,prl` | 4 |
| 283 | `feat/consistency/entering.plan.toml` | `entering.arm_cell.opt` | `nvm,fvm,jit,prl` | 4 |
| 284 | `feat/consistency/entering.plan.toml` | `entering.arms_folded.fold` | `nvm,fvm,jit,prl` | 4 |
| 285 | `feat/consistency/entering.plan.toml` | `entering.arms_folded.plain` | `nvm,fvm,jit,prl` | 4 |
| 286 | `feat/consistency/entering.plan.toml` | `entering.assignment` | `nvm,fvm,jit,prl` | 4 |
| 287 | `feat/consistency/entering.plan.toml` | `entering.assignment.opt` | `nvm,fvm,jit,prl` | 4 |
| 288 | `feat/consistency/entering.plan.toml` | `entering.empty_array` | `nvm,fvm,jit,prl` | 4 |
| 289 | `feat/consistency/entering.plan.toml` | `entering.error_arm` | `nvm,fvm,jit,prl` | 4 |
| 290 | `feat/consistency/entering.plan.toml` | `entering.fallback_chain` | `nvm,fvm,jit,prl` | 4 |
| 291 | `feat/consistency/entering.plan.toml` | `entering.positions` | `nvm,fvm,jit,prl` | 4 |
| 292 | `feat/consistency/entering.plan.toml` | `entering.void_arm_and_reversed_slice` | `nvm,fvm,jit,prl` | 4 |
| 293 | `feat/consistency/entry.plan.toml` | `entry.declared_int` | `nvm,fvm,jit,prl` | 4 |
| 294 | `feat/consistency/entry.plan.toml` | `entry.declared_string` | `nvm,fvm,jit,prl` | 4 |
| 295 | `feat/consistency/entry.plan.toml` | `entry.error_from_attempt` | `nvm,fvm,jit,prl` | 4 |
| 296 | `feat/consistency/entry.plan.toml` | `entry.error_from_operator` | `nvm,fvm,jit,prl` | 4 |
| 297 | `feat/consistency/entry.plan.toml` | `entry.error_handled` | `nvm,fvm,jit,prl` | 4 |
| 298 | `feat/consistency/entry.plan.toml` | `entry.error_json` | `nvm,fvm,jit,prl` | 4 |
| 299 | `feat/consistency/entry.plan.toml` | `entry.error_thrown` | `nvm,fvm,jit,prl` | 4 |
| 300 | `feat/consistency/entry.plan.toml` | `entry.exit_after_fault` | `nvm,fvm,jit,prl` | 4 |
| 301 | `feat/consistency/entry.plan.toml` | `entry.exit_call` | `nvm,fvm,jit,prl` | 4 |
| 302 | `feat/consistency/entry.plan.toml` | `entry.exit_stops_program` | `nvm,fvm,jit,prl` | 4 |
| 303 | `feat/consistency/entry.plan.toml` | `entry.fallible_ok` | `nvm,fvm,jit,prl` | 4 |
| 304 | `feat/consistency/entry.plan.toml` | `entry.fallible_ok_string` | `nvm,fvm,jit,prl` | 4 |
| 305 | `feat/consistency/entry.plan.toml` | `entry.undeclared_int` | `nvm,fvm,jit,prl` | 4 |
| 306 | `feat/consistency/entry.plan.toml` | `entry.undeclared_println` | `nvm,fvm,jit,prl` | 4 |
| 307 | `feat/consistency/fail_never.plan.toml` | `fail.kind_message` | `nvm,fvm,jit,prl` | 4 |
| 308 | `feat/consistency/fail_never.plan.toml` | `fail.located` | `nvm,fvm,jit,prl` | 4 |
| 309 | `feat/consistency/fail_never.plan.toml` | `fail.no_message` | `nvm,fvm,jit,prl` | 4 |
| 310 | `feat/consistency/faults_optimized.plan.toml` | `end.error_reaches_main` | `nvm,fvm,jit,prl` | 4 |
| 311 | `feat/consistency/faults_optimized.plan.toml` | `end.exit_code` | `nvm,fvm,jit,prl` | 4 |
| 312 | `feat/consistency/faults_optimized.plan.toml` | `end.main_returns_code` | `nvm,fvm,jit,prl` | 4 |
| 313 | `feat/consistency/faults_optimized.plan.toml` | `fault.after_map_output` | `nvm,fvm,jit,prl` | 4 |
| 314 | `feat/consistency/faults_optimized.plan.toml` | `fault.after_output` | `nvm,fvm,jit,prl` | 4 |
| 315 | `feat/consistency/faults_optimized.plan.toml` | `fault.array_index_constant` | `nvm,fvm,jit,prl` | 4 |
| 316 | `feat/consistency/faults_optimized.plan.toml` | `fault.as_shape` | `nvm,fvm,jit,prl` | 4 |
| 317 | `feat/consistency/faults_optimized.plan.toml` | `fault.div_zero_in_arm` | `nvm,fvm,jit,prl` | 4 |
| 318 | `feat/consistency/faults_optimized.plan.toml` | `fault.div_zero_top` | `nvm,fvm,jit,prl` | 4 |
| 319 | `feat/consistency/faults_optimized.plan.toml` | `fault.element_assigned_out_of_range` | `nvm,fvm,jit,prl` | 4 |
| 320 | `feat/consistency/faults_optimized.plan.toml` | `fault.float_div_zero` | `nvm,fvm,jit,prl` | 4 |
| 321 | `feat/consistency/faults_optimized.plan.toml` | `fault.float_nan_to_int` | `nvm,fvm,jit,prl` | 4 |
| 322 | `feat/consistency/faults_optimized.plan.toml` | `fault.float_text_overflow` | `nvm,fvm,jit,prl` | 4 |
| 323 | `feat/consistency/faults_optimized.plan.toml` | `fault.float_text_underflow` | `nvm,fvm,jit,prl` | 4 |
| 324 | `feat/consistency/faults_optimized.plan.toml` | `fault.float_to_int_range` | `nvm,fvm,jit,prl` | 4 |
| 325 | `feat/consistency/faults_optimized.plan.toml` | `fault.head_empty` | `nvm,fvm,jit,prl` | 4 |
| 326 | `feat/consistency/faults_optimized.plan.toml` | `fault.i32_out_of_range` | `nvm,fvm,jit,prl` | 4 |
| 327 | `feat/consistency/faults_optimized.plan.toml` | `fault.in_closure` | `nvm,fvm,jit,prl` | 4 |
| 328 | `feat/consistency/faults_optimized.plan.toml` | `fault.in_filter` | `nvm,fvm,jit,prl` | 4 |
| 329 | `feat/consistency/faults_optimized.plan.toml` | `fault.in_foreach` | `nvm,fvm,jit,prl` | 4 |
| 330 | `feat/consistency/faults_optimized.plan.toml` | `fault.in_foreach_closure` | `nvm,fvm,jit,prl` | 4 |
| 331 | `feat/consistency/faults_optimized.plan.toml` | `fault.in_map` | `nvm,fvm,jit,prl` | 4 |
| 332 | `feat/consistency/faults_optimized.plan.toml` | `fault.in_map_many` | `nvm,fvm,jit,prl` | 4 |
| 333 | `feat/consistency/faults_optimized.plan.toml` | `fault.in_nested_map` | `nvm,fvm,jit,prl` | 4 |
| 334 | `feat/consistency/faults_optimized.plan.toml` | `fault.in_reduce` | `nvm,fvm,jit,prl` | 4 |
| 335 | `feat/consistency/faults_optimized.plan.toml` | `fault.in_sync_call` | `nvm,fvm,jit,prl` | 4 |
| 336 | `feat/consistency/faults_optimized.plan.toml` | `fault.in_tail_round` | `nvm,fvm,jit,prl` | 4 |
| 337 | `feat/consistency/faults_optimized.plan.toml` | `fault.in_untaken_arm` | `nvm,fvm,jit,prl` | 4 |
| 338 | `feat/consistency/faults_optimized.plan.toml` | `fault.in_unused` | `nvm,fvm,jit,prl` | 4 |
| 339 | `feat/consistency/faults_optimized.plan.toml` | `fault.index_out_of_range` | `nvm,fvm,jit,prl` | 4 |
| 340 | `feat/consistency/faults_optimized.plan.toml` | `fault.int_text_blank` | `nvm,fvm,jit,prl` | 4 |
| 341 | `feat/consistency/faults_optimized.plan.toml` | `fault.int_text_out_of_range` | `nvm,fvm,jit,prl` | 4 |
| 342 | `feat/consistency/faults_optimized.plan.toml` | `fault.int_text_trailing` | `nvm,fvm,jit,prl` | 4 |
| 343 | `feat/consistency/faults_optimized.plan.toml` | `fault.mod_zero_in_function` | `nvm,fvm,jit,prl` | 4 |
| 344 | `feat/consistency/faults_optimized.plan.toml` | `fault.negative_index` | `nvm,fvm,jit,prl` | 4 |
| 345 | `feat/consistency/faults_optimized.plan.toml` | `fault.parallel_lowest_index` | `nvm,fvm,jit,prl` | 4 |
| 346 | `feat/consistency/faults_optimized.plan.toml` | `fault.parse_int` | `nvm,fvm,jit,prl` | 4 |
| 347 | `feat/consistency/faults_optimized.plan.toml` | `fault.slice_negative_bound` | `nvm,fvm,jit,prl` | 4 |
| 348 | `feat/consistency/faults_optimized.plan.toml` | `fault.slice_out_of_range` | `nvm,fvm,jit,prl` | 4 |
| 349 | `feat/consistency/faults_optimized.plan.toml` | `fault.top_level` | `nvm,fvm,jit,prl` | 4 |
| 350 | `feat/consistency/faults_optimized.plan.toml` | `fault.zip_many_lengths` | `nvm,fvm,jit,prl` | 4 |
| 351 | `feat/consistency/faults.plan.toml` | `end.error_reaches_main` | `nvm,fvm,jit,prl` | 4 |
| 352 | `feat/consistency/faults.plan.toml` | `end.exit_code` | `nvm,fvm,jit,prl` | 4 |
| 353 | `feat/consistency/faults.plan.toml` | `end.main_returns_code` | `nvm,fvm,jit,prl` | 4 |
| 354 | `feat/consistency/faults.plan.toml` | `fault.after_map_output` | `nvm,fvm,jit,prl` | 4 |
| 355 | `feat/consistency/faults.plan.toml` | `fault.after_output` | `nvm,fvm,jit,prl` | 4 |
| 356 | `feat/consistency/faults.plan.toml` | `fault.array_index_constant` | `nvm,fvm,jit,prl` | 4 |
| 357 | `feat/consistency/faults.plan.toml` | `fault.as_shape` | `nvm,fvm,jit,prl` | 4 |
| 358 | `feat/consistency/faults.plan.toml` | `fault.div_zero_in_arm` | `nvm,fvm,jit,prl` | 4 |
| 359 | `feat/consistency/faults.plan.toml` | `fault.div_zero_top` | `nvm,fvm,jit,prl` | 4 |
| 360 | `feat/consistency/faults.plan.toml` | `fault.element_assigned_out_of_range` | `nvm,fvm,jit,prl` | 4 |
| 361 | `feat/consistency/faults.plan.toml` | `fault.float_div_zero` | `nvm,fvm,jit,prl` | 4 |
| 362 | `feat/consistency/faults.plan.toml` | `fault.float_nan_to_int` | `nvm,fvm,jit,prl` | 4 |
| 363 | `feat/consistency/faults.plan.toml` | `fault.float_text_overflow` | `nvm,fvm,jit,prl` | 4 |
| 364 | `feat/consistency/faults.plan.toml` | `fault.float_text_underflow` | `nvm,fvm,jit,prl` | 4 |
| 365 | `feat/consistency/faults.plan.toml` | `fault.float_to_int_range` | `nvm,fvm,jit,prl` | 4 |
| 366 | `feat/consistency/faults.plan.toml` | `fault.head_empty` | `nvm,fvm,jit,prl` | 4 |
| 367 | `feat/consistency/faults.plan.toml` | `fault.i32_out_of_range` | `nvm,fvm,jit,prl` | 4 |
| 368 | `feat/consistency/faults.plan.toml` | `fault.in_closure` | `nvm,fvm,jit,prl` | 4 |
| 369 | `feat/consistency/faults.plan.toml` | `fault.in_filter` | `nvm,fvm,jit,prl` | 4 |
| 370 | `feat/consistency/faults.plan.toml` | `fault.in_foreach` | `nvm,fvm,jit,prl` | 4 |
| 371 | `feat/consistency/faults.plan.toml` | `fault.in_foreach_closure` | `nvm,fvm,jit,prl` | 4 |
| 372 | `feat/consistency/faults.plan.toml` | `fault.in_map` | `nvm,fvm,jit,prl` | 4 |
| 373 | `feat/consistency/faults.plan.toml` | `fault.in_map_many` | `nvm,fvm,jit,prl` | 4 |
| 374 | `feat/consistency/faults.plan.toml` | `fault.in_nested_map` | `nvm,fvm,jit,prl` | 4 |
| 375 | `feat/consistency/faults.plan.toml` | `fault.in_reduce` | `nvm,fvm,jit,prl` | 4 |
| 376 | `feat/consistency/faults.plan.toml` | `fault.in_sync_call` | `nvm,fvm,jit,prl` | 4 |
| 377 | `feat/consistency/faults.plan.toml` | `fault.in_tail_round` | `nvm,fvm,jit,prl` | 4 |
| 378 | `feat/consistency/faults.plan.toml` | `fault.in_untaken_arm` | `nvm,fvm,jit,prl` | 4 |
| 379 | `feat/consistency/faults.plan.toml` | `fault.in_unused` | `nvm,fvm,jit,prl` | 4 |
| 380 | `feat/consistency/faults.plan.toml` | `fault.index_out_of_range` | `nvm,fvm,jit,prl` | 4 |
| 381 | `feat/consistency/faults.plan.toml` | `fault.int_text_blank` | `nvm,fvm,jit,prl` | 4 |
| 382 | `feat/consistency/faults.plan.toml` | `fault.int_text_out_of_range` | `nvm,fvm,jit,prl` | 4 |
| 383 | `feat/consistency/faults.plan.toml` | `fault.int_text_trailing` | `nvm,fvm,jit,prl` | 4 |
| 384 | `feat/consistency/faults.plan.toml` | `fault.mod_zero_in_function` | `nvm,fvm,jit,prl` | 4 |
| 385 | `feat/consistency/faults.plan.toml` | `fault.negative_index` | `nvm,fvm,jit,prl` | 4 |
| 386 | `feat/consistency/faults.plan.toml` | `fault.parallel_lowest_index` | `nvm,fvm,jit,prl` | 4 |
| 387 | `feat/consistency/faults.plan.toml` | `fault.parse_int` | `nvm,fvm,jit,prl` | 4 |
| 388 | `feat/consistency/faults.plan.toml` | `fault.slice_negative_bound` | `nvm,fvm,jit,prl` | 4 |
| 389 | `feat/consistency/faults.plan.toml` | `fault.slice_out_of_range` | `nvm,fvm,jit,prl` | 4 |
| 390 | `feat/consistency/faults.plan.toml` | `fault.top_level` | `nvm,fvm,jit,prl` | 4 |
| 391 | `feat/consistency/faults.plan.toml` | `fault.zip_many_lengths` | `nvm,fvm,jit,prl` | 4 |
| 392 | `feat/consistency/generic_values.plan.toml` | `generic_values.candidate_body_fails` | `nvm,fvm,jit,prl` | 4 |
| 393 | `feat/consistency/generic_values.plan.toml` | `generic_values.overloads_to_operators` | `nvm,fvm,jit,prl` | 4 |
| 394 | `feat/consistency/generic_values.plan.toml` | `generic_values.values` | `nvm,fvm,jit,prl` | 4 |
| 395 | `feat/consistency/if_without_else.plan.toml` | `if_without_else.return_null_in_arm` | `nvm,fvm,jit,prl` | 4 |
| 396 | `feat/consistency/if_without_else.plan.toml` | `if_without_else.statement` | `nvm,fvm,jit,prl` | 4 |
| 397 | `feat/consistency/imported_value.plan.toml` | `imported_value.by_module` | `nvm,fvm,jit,prl` | 4 |
| 398 | `feat/consistency/imported_value.plan.toml` | `imported_value.by_name` | `nvm,fvm,jit,prl` | 4 |
| 399 | `feat/consistency/limits.plan.toml` | `limit.10000.exceeds` | `nvm,fvm,jit,prl` | 4 |
| 400 | `feat/consistency/limits.plan.toml` | `limit.10000.fits` | `nvm,fvm,jit,prl,inline_jit` | 5 |
| 401 | `feat/consistency/limits.plan.toml` | `limit.default` | `nvm,fvm,jit,prl` | 4 |
| 402 | `feat/consistency/limits.plan.toml` | `limit.default_exceeded` | `nvm,fvm,jit,prl` | 4 |
| 403 | `feat/consistency/limits.plan.toml` | `limit.default.map` | `nvm,fvm,jit,prl` | 4 |
| 404 | `feat/consistency/limits.plan.toml` | `limit.default.map_exceeded` | `nvm,fvm,jit,prl` | 4 |
| 405 | `feat/consistency/limits.plan.toml` | `limit.default.value` | `nvm,fvm,jit,prl` | 4 |
| 406 | `feat/consistency/limits.plan.toml` | `limit.default.value_exceeded` | `nvm,fvm,jit,prl` | 4 |
| 407 | `feat/consistency/limits.plan.toml` | `limit.direct.after_devirtualize.exceeds` | `nvm,fvm,jit,prl` | 4 |
| 408 | `feat/consistency/limits.plan.toml` | `limit.direct.after_devirtualize.fits` | `nvm,fvm,jit,prl` | 4 |
| 409 | `feat/consistency/limits.plan.toml` | `limit.direct.exceeds` | `nvm,fvm,jit,prl` | 4 |
| 410 | `feat/consistency/limits.plan.toml` | `limit.direct.fits` | `nvm,fvm,jit,prl` | 4 |
| 411 | `feat/consistency/limits.plan.toml` | `limit.macro.option` | `nvm,fvm,jit,prl` | 4 |
| 412 | `feat/consistency/limits.plan.toml` | `limit.map.exceeds` | `nvm,fvm,jit,prl` | 4 |
| 413 | `feat/consistency/limits.plan.toml` | `limit.map.fits` | `nvm,fvm,jit,prl` | 4 |
| 414 | `feat/consistency/limits.plan.toml` | `limit.moved.direct.after_std_opt.runs` | `nvm,fvm,jit` | 3 |
| 415 | `feat/consistency/limits.plan.toml` | `limit.moved.direct.after_std_opt.still_stops` | `nvm,fvm,jit` | 3 |
| 416 | `feat/consistency/limits.plan.toml` | `limit.moved.direct.without_passes.exceeds` | `nvm,fvm,jit` | 3 |
| 417 | `feat/consistency/limits.plan.toml` | `limit.moved.value.after_inline.at_the_doubled_boundary` | `nvm,fvm,jit` | 3 |
| 418 | `feat/consistency/limits.plan.toml` | `limit.moved.value.after_inline.past_it.still_stops` | `nvm,fvm,jit` | 3 |
| 419 | `feat/consistency/limits.plan.toml` | `limit.moved.value.after_inline.runs` | `nvm,fvm,jit` | 3 |
| 420 | `feat/consistency/limits.plan.toml` | `limit.moved.value.after_saturate.still_stops` | `nvm,fvm,jit` | 3 |
| 421 | `feat/consistency/limits.plan.toml` | `limit.moved.value.after_std_opt.past_it.still_stops` | `nvm,fvm,jit` | 3 |
| 422 | `feat/consistency/limits.plan.toml` | `limit.raised.native.no_crash.100000.100000` | `jit,inline_jit` | 2 |
| 423 | `feat/consistency/limits.plan.toml` | `limit.raised.native.no_crash.100000.50000` | `jit,inline_jit` | 2 |
| 424 | `feat/consistency/limits.plan.toml` | `limit.raised.native.no_crash.100000.900000` | `jit,inline_jit` | 2 |
| 425 | `feat/consistency/limits.plan.toml` | `limit.raised.native.no_crash.1000000.50000` | `jit,inline_jit` | 2 |
| 426 | `feat/consistency/limits.plan.toml` | `limit.raised.native.no_crash.1000000.900000` | `jit,inline_jit` | 2 |
| 427 | `feat/consistency/limits.plan.toml` | `limit.raised.option` | `nvm,fvm,jit,prl` | 4 |
| 428 | `feat/consistency/limits.plan.toml` | `limit.tail_calls_not_counted` | `nvm,fvm,jit,prl` | 4 |
| 429 | `feat/consistency/limits.plan.toml` | `limit.value.exceeds` | `nvm,fvm,jit,prl` | 4 |
| 430 | `feat/consistency/limits.plan.toml` | `limit.value.fits` | `nvm,fvm,jit,prl` | 4 |
| 431 | `feat/consistency/logical_branch.plan.toml` | `logical_branch.short_circuit` | `nvm,fvm,jit,prl` | 4 |
| 432 | `feat/consistency/logical_branch.plan.toml` | `logical_branch.values` | `nvm,fvm,jit,prl` | 4 |
| 433 | `feat/consistency/narrowing.plan.toml` | `narrowing.after_narrowing` | `nvm,fvm,jit,prl` | 4 |
| 434 | `feat/consistency/narrowing.plan.toml` | `narrowing.behaviour` | `nvm,fvm,jit,prl` | 4 |
| 435 | `feat/consistency/narrowing.plan.toml` | `narrowing.plain_with_null` | `nvm,fvm,jit,prl` | 4 |
| 436 | `feat/consistency/new_values.plan.toml` | `new_values.append_new` | `nvm,fvm,jit,prl` | 4 |
| 437 | `feat/consistency/new_values.plan.toml` | `new_values.macro_append` | `nvm,fvm` | 2 |
| 438 | `feat/consistency/new_values.plan.toml` | `new_values.peek` | `nvm,fvm,jit,prl` | 4 |
| 439 | `feat/consistency/new_values.plan.toml` | `new_values.peek_loop` | `nvm,fvm,jit,prl` | 4 |
| 440 | `feat/consistency/new_values.plan.toml` | `new_values.rebinding_loop` | `nvm,fvm,jit,prl` | 4 |
| 441 | `feat/consistency/new_values.plan.toml` | `new_values.sort_rebinding` | `nvm,fvm,jit,prl` | 4 |
| 442 | `feat/consistency/new_values.plan.toml` | `new_values.two_names_for_a_struct` | `nvm,fvm,jit,prl` | 4 |
| 443 | `feat/consistency/operator_overloads.plan.toml` | `operator_overloads.basic` | `nvm,fvm,jit,prl` | 4 |
| 444 | `feat/consistency/operator_overloads.plan.toml` | `operator_overloads.entering` | `nvm,fvm,jit,prl` | 4 |
| 445 | `feat/consistency/operator_overloads.plan.toml` | `operator_overloads.generic` | `nvm,fvm,jit,prl` | 4 |
| 446 | `feat/consistency/operator_overloads.plan.toml` | `operator_overloads.import_by_name` | `nvm,fvm,jit,prl` | 4 |
| 447 | `feat/consistency/operator_overloads.plan.toml` | `operator_overloads.struct_equality` | `nvm,fvm,jit,prl` | 4 |
| 448 | `feat/consistency/partial_application.plan.toml` | `partial_application.context_arguments` | `nvm,fvm,jit,prl` | 4 |
| 449 | `feat/consistency/partial_application.plan.toml` | `partial_application.overload_choice` | `nvm,fvm,jit,prl` | 4 |
| 450 | `feat/consistency/partial_application.plan.toml` | `partial_application.values` | `nvm,fvm,jit,prl` | 4 |
| 451 | `feat/consistency/print_formats.plan.toml` | `print_formats.backends` | `nvm,fvm,jit,prl` | 4 |
| 452 | `feat/consistency/snapshot_state.plan.toml` | `snapshot_state.four_back_ends` | `nvm,fvm,jit,prl` | 4 |
| 453 | `feat/consistency/unused_fallible.plan.toml` | `unused_fallible.if_arms` | `nvm,fvm,jit,prl` | 4 |
| 454 | `feat/consistency/unused_fallible.plan.toml` | `unused_fallible.statements` | `nvm,fvm,jit,prl` | 4 |
| 455 | `feat/consistency/unwrap.plan.toml` | `unwrap.take_attempt` | `nvm,fvm,jit,prl` | 4 |
| 456 | `feat/consistency/unwrap.plan.toml` | `unwrap.take_fallible` | `nvm,fvm,jit,prl` | 4 |
| 457 | `feat/consistency/unwrap.plan.toml` | `unwrap.take_layers` | `nvm,fvm,jit,prl` | 4 |
| 458 | `feat/consistency/unwrap.plan.toml` | `unwrap.take_member` | `nvm,fvm,jit,prl` | 4 |
| 459 | `feat/consistency/unwrap.plan.toml` | `unwrap.take_nullable` | `nvm,fvm,jit,prl` | 4 |
| 460 | `feat/consistency/unwrap.plan.toml` | `unwrap.take_postfix` | `nvm,fvm,jit,prl` | 4 |
| 461 | `feat/consistency/unwrap.plan.toml` | `unwrap.take_untaken` | `nvm,fvm,jit,prl` | 4 |
| 462 | `feat/consistency/unwrap.plan.toml` | `unwrap.take_where_text` | `nvm,fvm,jit,prl` | 4 |
| 463 | `feat/consistency/values.plan.toml` | `value.closure_var` | `nvm,fvm,jit,prl` | 4 |
| 464 | `feat/consistency/values.plan.toml` | `value.content_equality` | `nvm,fvm,jit,prl` | 4 |
| 465 | `feat/consistency/values.plan.toml` | `value.content_equality_trees` | `nvm,fvm,jit,prl` | 4 |
| 466 | `feat/consistency/values.plan.toml` | `value.content_equality_trees.small_nodes` | `nvm,fvm,jit,prl` | 4 |
| 467 | `feat/consistency/values.plan.toml` | `value.counter_closure` | `nvm,fvm,jit,prl` | 4 |
| 468 | `feat/consistency/values.plan.toml` | `value.deep_json_depth` | `nvm,fvm,jit,prl` | 4 |
| 469 | `feat/consistency/values.plan.toml` | `value.deep_nested_enum` | `nvm,fvm,jit,prl` | 4 |
| 470 | `feat/consistency/values.plan.toml` | `value.effect_not_used` | `nvm,fvm,jit,prl` | 4 |
| 471 | `feat/consistency/values.plan.toml` | `value.enums` | `nvm,fvm,jit,prl` | 4 |
| 472 | `feat/consistency/values.plan.toml` | `value.float_compare` | `nvm,fvm,jit,prl` | 4 |
| 473 | `feat/consistency/values.plan.toml` | `value.float_special` | `nvm,fvm,jit,prl` | 4 |
| 474 | `feat/consistency/values.plan.toml` | `value.float_to_int` | `nvm,fvm,jit,prl` | 4 |
| 475 | `feat/consistency/values.plan.toml` | `value.function_values` | `nvm,fvm,jit,prl` | 4 |
| 476 | `feat/consistency/values.plan.toml` | `value.higher_order` | `nvm,fvm,jit,prl` | 4 |
| 477 | `feat/consistency/values.plan.toml` | `value.int_compound_wrap` | `nvm,fvm,jit,prl` | 4 |
| 478 | `feat/consistency/values.plan.toml` | `value.int_div_mod_sign` | `nvm,fvm,jit,prl` | 4 |
| 479 | `feat/consistency/values.plan.toml` | `value.int_literal_max` | `nvm,fvm,jit,prl` | 4 |
| 480 | `feat/consistency/values.plan.toml` | `value.int_min_div` | `nvm,fvm,jit,prl` | 4 |
| 481 | `feat/consistency/values.plan.toml` | `value.int_wrap` | `nvm,fvm,jit,prl` | 4 |
| 482 | `feat/consistency/values.plan.toml` | `value.match_values` | `nvm,fvm,jit,prl` | 4 |
| 483 | `feat/consistency/values.plan.toml` | `value.max_min_special` | `nvm,fvm,jit,prl` | 4 |
| 484 | `feat/consistency/values.plan.toml` | `value.non_tail_deep` | `nvm,fvm,jit,prl` | 4 |
| 485 | `feat/consistency/values.plan.toml` | `value.number_fit` | `nvm,fvm,jit,prl` | 4 |
| 486 | `feat/consistency/values.plan.toml` | `value.number_text` | `nvm,fvm,jit,prl` | 4 |
| 487 | `feat/consistency/values.plan.toml` | `value.ref_one_cell_two_holders` | `nvm,fvm,jit,prl` | 4 |
| 488 | `feat/consistency/values.plan.toml` | `value.ref_takes_the_value` | `nvm,fvm,jit,prl` | 4 |
| 489 | `feat/consistency/values.plan.toml` | `value.slice_take_drop` | `nvm,fvm,jit,prl` | 4 |
| 490 | `feat/consistency/values.plan.toml` | `value.strings` | `nvm,fvm,jit,prl` | 4 |
| 491 | `feat/consistency/values.plan.toml` | `value.structs_tuples` | `nvm,fvm,jit,prl` | 4 |
| 492 | `feat/consistency/values.plan.toml` | `value.sync_body_order` | `nvm,fvm,jit,prl` | 4 |
| 493 | `feat/consistency/values.plan.toml` | `value.sync_order` | `nvm,fvm,jit,prl` | 4 |
| 494 | `feat/consistency/values.plan.toml` | `value.tagged_values` | `nvm,fvm,jit,prl` | 4 |
| 495 | `feat/consistency/values.plan.toml` | `value.tail_deep` | `nvm,fvm,jit,prl` | 4 |
| 496 | `feat/consistency/values.plan.toml` | `value.tail_mutual` | `nvm,fvm,jit,prl` | 4 |
| 497 | `feat/consistency/values.plan.toml` | `value.with_params` | `nvm,fvm,jit,prl` | 4 |
| 498 | `feat/linear/closures_and_state.plan.toml` | `decorator_local` | `nvm,fvm,jit,prl` | 4 |
| 499 | `feat/linear/fvm_nvm_agree.plan.toml` | `bubble_passes5` | `nvm,fvm` | 2 |
| 500 | `feat/linear/fvm_nvm_agree.plan.toml` | `effects_in_written_order` | `nvm,fvm` | 2 |
| 501 | `feat/linear/fvm_nvm_agree.plan.toml` | `effects_through_a_call` | `nvm,fvm` | 2 |
| 502 | `feat/linear/fvm_nvm_agree.plan.toml` | `fault_at_the_division` | `nvm,fvm` | 2 |
| 503 | `feat/linear/fvm_nvm_agree.plan.toml` | `fault_in_callee` | `nvm,fvm` | 2 |
| 504 | `feat/linear/fvm_nvm_agree.plan.toml` | `sort_network4` | `nvm,fvm` | 2 |
| 505 | `feat/linear/hof_declared.plan.toml` | `hof.run` | `nvm,fvm,jit,prl` | 4 |
| 506 | `feat/linear/loop_collect.plan.toml` | `loops.collect.in_place` | `nvm,fvm,jit,prl` | 4 |
| 507 | `feat/linear/loop_collect.plan.toml` | `loops.collect.shapes` | `nvm,fvm,jit,prl` | 4 |
| 508 | `feat/linear/loops_in_arms.plan.toml` | `loops_in_arms` | `nvm,fvm,jit,prl` | 4 |
| 509 | `feat/linear/loops_in_arms.plan.toml` | `loops_in_arms.compiled` | `jit_hot_threshold0,inline_jit_hot_threshold0` | 2 |
| 510 | `feat/linear/loops_in_arms.plan.toml` | `loops_in_arms.edges` | `nvm,fvm,jit,prl` | 4 |
| 511 | `feat/linear/loops_in_arms.plan.toml` | `loops_in_arms.edges.compiled` | `jit_hot_threshold0,inline_jit_hot_threshold0,prl_no_bytecode` | 3 |
| 512 | `feat/linear/loops_in_arms.plan.toml` | `loops_in_arms.inline` | `inline_nvm,inline_fvm,prl_no_bytecode` | 3 |
| 513 | `feat/linear/loops.plan.toml` | `loops.captures` | `nvm,fvm,jit,prl` | 4 |
| 514 | `feat/linear/loops.plan.toml` | `loops.collect_multi_state` | `nvm,fvm,jit,prl` | 4 |
| 515 | `feat/linear/loops.plan.toml` | `loops.compiled` | `nvm,fvm,jit_hot_threshold0,inline_jit_hot_threshold0` | 4 |
| 516 | `feat/linear/loops.plan.toml` | `loops.compiled.fault` | `fvm,jit_hot_threshold0` | 2 |
| 517 | `feat/linear/loops.plan.toml` | `loops.compiled.native` | `nvm,fvm,jit_hot_threshold0,inline_jit_hot_threshold0` | 4 |
| 518 | `feat/linear/loops.plan.toml` | `loops.edges` | `nvm,fvm,jit,prl` | 4 |
| 519 | `feat/linear/loops.plan.toml` | `loops.effects` | `nvm,fvm,jit,prl` | 4 |
| 520 | `feat/linear/loops.plan.toml` | `loops.fault` | `nvm,fvm,jit,prl` | 4 |
| 521 | `feat/linear/loops.plan.toml` | `loops.fault_tensor_rank0` | `nvm,fvm` | 2 |
| 522 | `feat/linear/loops.plan.toml` | `loops.hof_compact_element_view` | `nvm,fvm,jit` | 3 |
| 523 | `feat/linear/loops.plan.toml` | `loops.inside_recursion` | `nvm,fvm,jit,prl` | 4 |
| 524 | `feat/linear/loops.plan.toml` | `loops.iterate_empty` | `nvm,fvm,jit,prl` | 4 |
| 525 | `feat/linear/loops.plan.toml` | `loops.iterate_map` | `nvm,fvm,jit,prl` | 4 |
| 526 | `feat/linear/loops.plan.toml` | `loops.iterate_string` | `nvm,fvm,jit,prl` | 4 |
| 527 | `feat/linear/loops.plan.toml` | `loops.iterate_tensor` | `nvm,fvm,jit,prl` | 4 |
| 528 | `feat/linear/loops.plan.toml` | `loops.let_then_statement` | `nvm,fvm,jit,prl` | 4 |
| 529 | `feat/linear/loops.plan.toml` | `loops.not_recursion` | `nvm,fvm,jit,prl` | 4 |
| 530 | `feat/linear/loops.plan.toml` | `loops.open_rank_round_rank1` | `nvm,fvm,jit,prl` | 4 |
| 531 | `feat/linear/loops.plan.toml` | `loops.open_rank_round_rank2` | `nvm,fvm,jit,prl` | 4 |
| 532 | `feat/linear/loops.plan.toml` | `loops.outer_ref` | `nvm,fvm,jit,prl` | 4 |
| 533 | `feat/linear/loops.plan.toml` | `loops.passes.inline` | `nvm,fvm,jit` | 3 |
| 534 | `feat/linear/loops.plan.toml` | `loops.reduce_element_view` | `nvm,fvm,jit,prl` | 4 |
| 535 | `feat/linear/loops.plan.toml` | `loops.second_name_in_round` | `nvm,fvm,jit,prl` | 4 |
| 536 | `feat/linear/loops.plan.toml` | `loops.second_name_in_round_scalar` | `nvm,fvm,jit,prl` | 4 |
| 537 | `feat/linear/loops.plan.toml` | `loops.shapes` | `nvm,fvm,jit,prl` | 4 |
| 538 | `feat/linear/loops.plan.toml` | `loops.state_in_place` | `nvm,fvm,jit,prl` | 4 |
| 539 | `feat/linear/loops.plan.toml` | `loops.state_in_place.block_body` | `nvm,fvm,jit,prl` | 4 |
| 540 | `feat/linear/loops.plan.toml` | `loops.state_in_place.multi` | `nvm,fvm,jit,prl` | 4 |
| 541 | `feat/linear/loops.plan.toml` | `loops.struct_state` | `nvm,fvm,jit,prl` | 4 |
| 542 | `feat/linear/loops.plan.toml` | `loops.tuple_state` | `nvm,fvm,jit,prl` | 4 |
| 543 | `feat/linear/loops.plan.toml` | `loops.zero_leaf_state` | `nvm,fvm,jit,prl` | 4 |
| 544 | `feat/linear/subscript.plan.toml` | `subscript.bytes_slice` | `nvm,fvm,jit,prl` | 4 |
| 545 | `feat/linear/subscript.plan.toml` | `subscript.forms` | `nvm,fvm,jit,prl` | 4 |
| 546 | `feat/linear/subscript.plan.toml` | `subscript.step` | `nvm,fvm,jit,prl` | 4 |
| 547 | `feat/linear/subscript.plan.toml` | `subscript.string_slice` | `nvm,fvm,jit,prl` | 4 |
| 548 | `feat/linear/subscript.plan.toml` | `subscript.take_rows` | `nvm,fvm` | 2 |
| 549 | `feat/linear/var_path_argument.plan.toml` | `field` | `nvm,fvm,jit` | 3 |
| 550 | `feat/linear/var_path_argument.plan.toml` | `field_distinct_roots` | `nvm,fvm,jit` | 3 |
| 551 | `feat/linear/var_path_argument.plan.toml` | `field_of_element` | `nvm,fvm,jit` | 3 |
| 552 | `feat/linear/var_path_argument.plan.toml` | `index` | `nvm,fvm,jit` | 3 |
| 553 | `feat/linear/var_path_argument.plan.toml` | `index_evaluated_once` | `nvm,fvm,jit` | 3 |
| 554 | `feat/linear/var_path_argument.plan.toml` | `index_fixed_at_the_call` | `nvm,fvm,jit` | 3 |
| 555 | `feat/linear/var_path_argument.plan.toml` | `nested_index` | `nvm,fvm,jit` | 3 |
| 556 | `feat/linear/var_path_argument.plan.toml` | `pipe_receiver` | `nvm,fvm,jit` | 3 |
| 557 | `feat/linear/var_path_argument.plan.toml` | `value_semantics` | `nvm,fvm,jit` | 3 |
| 558 | `feat/linear/var_path_argument.plan.toml` | `with_argument` | `nvm,fvm,jit` | 3 |
| 559 | `feat/linear/var_path_argument.plan.toml` | `written_many_times` | `nvm,fvm,jit` | 3 |
| 560 | `feat/linear/var_reference.plan.toml` | `path_assigned.allocs` | `nvm,fvm,jit,prl` | 4 |
| 561 | `feat/linear/var_reference.plan.toml` | `var_array_append.macro` | `nvm,fvm` | 2 |
| 562 | `feat/linear/var_reference.plan.toml` | `var_param_slot_array` | `nvm,fvm,jit,prl` | 4 |
| 563 | `feat/mm/writings.plan.toml` | `saturate.default` | `nvm,fvm` | 2 |
| 564 | `feat/modules/array_conversion.plan.toml` | `array_conversion.no_import` | `nvm,fvm,jit,prl` | 4 |
| 565 | `feat/modules/array_kernels.plan.toml` | `array_kernels.argsort` | `nvm,fvm` | 2 |
| 566 | `feat/modules/array_kernels.plan.toml` | `array_kernels.axis` | `nvm,fvm` | 2 |
| 567 | `feat/modules/array_kernels.plan.toml` | `array_kernels.enumerate` | `nvm,fvm` | 2 |
| 568 | `feat/modules/array_kernels.plan.toml` | `array_kernels.layout` | `nvm,fvm` | 2 |
| 569 | `feat/modules/array_merge_kernels.plan.toml` | `array_merge_kernels` | `nvm,fvm,jit,prl` | 4 |
| 570 | `feat/modules/array_reduction_kernels.plan.toml` | `array_reduction_arms` | `nvm,fvm,jit,prl` | 4 |
| 571 | `feat/modules/array_reduction_kernels.plan.toml` | `array_reduction_complex_reduce` | `nvm,fvm,jit,prl` | 4 |
| 572 | `feat/modules/array_reduction_kernels.plan.toml` | `array_reduction_kernels` | `nvm,fvm,jit,prl` | 4 |
| 573 | `feat/modules/array_sort_kernels.plan.toml` | `array_sort_kernels` | `nvm,fvm,jit,prl` | 4 |
| 574 | `feat/modules/array_sum_rounding.plan.toml` | `array_sum_rounding` | `nvm,fvm,jit,prl` | 4 |
| 575 | `feat/modules/array_whole.plan.toml` | `array_whole` | `nvm,fvm,jit,prl` | 4 |
| 576 | `feat/modules/autodiff_inspection.plan.toml` | `autodiff.random_input.macro.results` | `nvm,fvm,jit,prl` | 4 |
| 577 | `feat/modules/autodiff_inspection.plan.toml` | `autodiff.reshape_adjoint.numbers_are_the_forward_jacobian` | `nvm,fvm` | 2 |
| 578 | `feat/modules/autodiff_library_forward.plan.toml` | `autodiff.flat_read_through_a_call` | `nvm,fvm` | 2 |
| 579 | `feat/modules/autodiff_library_forward.plan.toml` | `autodiff.forward_through_a_branch_join` | `nvm,fvm` | 2 |
| 580 | `feat/modules/autodiff_library_forward.plan.toml` | `autodiff.library_forward_rules_group_a` | `nvm,fvm` | 2 |
| 581 | `feat/modules/autodiff_library_reverse.plan.toml` | `autodiff.append_both_legs` | `nvm,fvm` | 2 |
| 582 | `feat/modules/autodiff_library_reverse.plan.toml` | `autodiff.axis_reduction_flag_omitted` | `nvm,fvm` | 2 |
| 583 | `feat/modules/autodiff_library_reverse.plan.toml` | `autodiff.branch_chain` | `nvm,fvm` | 2 |
| 584 | `feat/modules/autodiff_library_reverse.plan.toml` | `autodiff.branch_residual` | `nvm,fvm` | 2 |
| 585 | `feat/modules/autodiff_library_reverse.plan.toml` | `autodiff.branch_tuple` | `nvm,fvm` | 2 |
| 586 | `feat/modules/autodiff_library_reverse.plan.toml` | `autodiff.captured_var_written` | `nvm,fvm` | 2 |
| 587 | `feat/modules/autodiff_library_reverse.plan.toml` | `autodiff.captured_vars_three` | `nvm,fvm` | 2 |
| 588 | `feat/modules/autodiff_library_reverse.plan.toml` | `autodiff.concat_squared_seed` | `nvm,fvm` | 2 |
| 589 | `feat/modules/autodiff_library_reverse.plan.toml` | `autodiff.constant_operators_both_legs` | `nvm,fvm` | 2 |
| 590 | `feat/modules/autodiff_library_reverse.plan.toml` | `autodiff.conv2d_both_legs` | `nvm,fvm` | 2 |
| 591 | `feat/modules/autodiff_library_reverse.plan.toml` | `autodiff.data_dependent_loop` | `nvm,fvm` | 2 |
| 592 | `feat/modules/autodiff_library_reverse.plan.toml` | `autodiff.data_parameter` | `nvm,fvm` | 2 |
| 593 | `feat/modules/autodiff_library_reverse.plan.toml` | `autodiff.discrete_result` | `nvm,fvm` | 2 |
| 594 | `feat/modules/autodiff_library_reverse.plan.toml` | `autodiff.effect_in_callee_of_looped_body` | `nvm,fvm` | 2 |
| 595 | `feat/modules/autodiff_library_reverse.plan.toml` | `autodiff.effect_runs_once` | `nvm,fvm` | 2 |
| 596 | `feat/modules/autodiff_library_reverse.plan.toml` | `autodiff.effect_runs_once_with_a_loop` | `nvm,fvm` | 2 |
| 597 | `feat/modules/autodiff_library_reverse.plan.toml` | `autodiff.elementwise_forward_both_legs` | `nvm,fvm` | 2 |
| 598 | `feat/modules/autodiff_library_reverse.plan.toml` | `autodiff.erf_widths_both_legs` | `nvm,fvm` | 2 |
| 599 | `feat/modules/autodiff_library_reverse.plan.toml` | `autodiff.gelu_both_legs` | `nvm,fvm` | 2 |
| 600 | `feat/modules/autodiff_library_reverse.plan.toml` | `autodiff.grad_after_inline` | `nvm,fvm,jit` | 3 |
| 601 | `feat/modules/autodiff_library_reverse.plan.toml` | `autodiff.grad_after_inline_bytecode` | `nvm,fvm,jit` | 3 |
| 602 | `feat/modules/autodiff_library_reverse.plan.toml` | `autodiff.grad_after_inline_pass` | `nvm,fvm,jit` | 3 |
| 603 | `feat/modules/autodiff_library_reverse.plan.toml` | `autodiff.helper_call_in_recursion` | `nvm,fvm` | 2 |
| 604 | `feat/modules/autodiff_library_reverse.plan.toml` | `autodiff.layer_norm_both_legs` | `nvm,fvm` | 2 |
| 605 | `feat/modules/autodiff_library_reverse.plan.toml` | `autodiff.library_member_read_under_macro` | `nvm,fvm` | 2 |
| 606 | `feat/modules/autodiff_library_reverse.plan.toml` | `autodiff.library_scalar_width` | `nvm,fvm` | 2 |
| 607 | `feat/modules/autodiff_library_reverse.plan.toml` | `autodiff.library_square_under_macro` | `nvm,fvm` | 2 |
| 608 | `feat/modules/autodiff_library_reverse.plan.toml` | `autodiff.literal_both_legs` | `nvm,fvm` | 2 |
| 609 | `feat/modules/autodiff_library_reverse.plan.toml` | `autodiff.loop_branch` | `nvm,fvm` | 2 |
| 610 | `feat/modules/autodiff_library_reverse.plan.toml` | `autodiff.loop_branch_in_machine` | `nvm,fvm` | 2 |
| 611 | `feat/modules/autodiff_library_reverse.plan.toml` | `autodiff.loop_collect_grad` | `nvm,fvm` | 2 |
| 612 | `feat/modules/autodiff_library_reverse.plan.toml` | `autodiff.loop_collect_range` | `nvm,fvm` | 2 |
| 613 | `feat/modules/autodiff_library_reverse.plan.toml` | `autodiff.loop_collect_tangent` | `nvm,fvm` | 2 |
| 614 | `feat/modules/autodiff_library_reverse.plan.toml` | `autodiff.loop_element_tangent` | `nvm,fvm` | 2 |
| 615 | `feat/modules/autodiff_library_reverse.plan.toml` | `autodiff.loop_in_place` | `nvm,fvm` | 2 |
| 616 | `feat/modules/autodiff_library_reverse.plan.toml` | `autodiff.loop_output_times_weight` | `nvm,fvm` | 2 |
| 617 | `feat/modules/autodiff_library_reverse.plan.toml` | `autodiff.mixed_parameter` | `nvm,fvm` | 2 |
| 618 | `feat/modules/autodiff_library_reverse.plan.toml` | `autodiff.nested_model` | `nvm,fvm` | 2 |
| 619 | `feat/modules/autodiff_library_reverse.plan.toml` | `autodiff.nn_reverse_laws` | `nvm,fvm` | 2 |
| 620 | `feat/modules/autodiff_library_reverse.plan.toml` | `autodiff.or_in_stop_condition` | `nvm,fvm` | 2 |
| 621 | `feat/modules/autodiff_library_reverse.plan.toml` | `autodiff.pool_both_legs` | `nvm,fvm` | 2 |
| 622 | `feat/modules/autodiff_library_reverse.plan.toml` | `autodiff.record_array` | `nvm,fvm` | 2 |
| 623 | `feat/modules/autodiff_library_reverse.plan.toml` | `autodiff.reshape_both_legs` | `nvm,fvm` | 2 |
| 624 | `feat/modules/autodiff_library_reverse.plan.toml` | `autodiff.scalar_weight_in_tensor_loop` | `nvm,fvm` | 2 |
| 625 | `feat/modules/autodiff_library_reverse.plan.toml` | `autodiff.slice_and_take_both_legs` | `nvm,fvm` | 2 |
| 626 | `feat/modules/autodiff_library_reverse.plan.toml` | `autodiff.softmax_layer_norm_pow_reverse_laws` | `nvm,fvm` | 2 |
| 627 | `feat/modules/autodiff_library_reverse.plan.toml` | `autodiff.struct_discrete_member` | `nvm,fvm` | 2 |
| 628 | `feat/modules/autodiff_library_reverse.plan.toml` | `autodiff.struct_loop_state` | `nvm,fvm` | 2 |
| 629 | `feat/modules/autodiff_library_reverse.plan.toml` | `autodiff.struct_whole_and_member_both_legs` | `nvm,fvm` | 2 |
| 630 | `feat/modules/autodiff_library_reverse.plan.toml` | `autodiff.sum_to_reverse_laws` | `nvm,fvm` | 2 |
| 631 | `feat/modules/autodiff_library_reverse.plan.toml` | `autodiff.tuple_state_while_write` | `nvm,fvm` | 2 |
| 632 | `feat/modules/autodiff_library_reverse.plan.toml` | `autodiff.two_loops` | `nvm,fvm` | 2 |
| 633 | `feat/modules/autodiff_library_reverse.plan.toml` | `autodiff.unread_member` | `nvm,fvm` | 2 |
| 634 | `feat/modules/autodiff_library_reverse.plan.toml` | `autodiff.vjp_rule_called_in_a_loop_body` | `nvm,fvm` | 2 |
| 635 | `feat/modules/autodiff_library_reverse.plan.toml` | `autodiff.vjp_rule_closes_over_a_constant` | `nvm,fvm` | 2 |
| 636 | `feat/modules/autodiff_library_reverse.plan.toml` | `autodiff.vjp_rule_library_engine_central` | `nvm,fvm` | 2 |
| 637 | `feat/modules/autodiff.plan.toml` | `discrete_zero` | `nvm,fvm` | 2 |
| 638 | `feat/modules/autodiff.plan.toml` | `flat_element_pullback_reaches_every_element` | `nvm,fvm,jit,prl` | 4 |
| 639 | `feat/modules/autodiff.plan.toml` | `grad_int_zero` | `nvm,fvm,jit,prl` | 4 |
| 640 | `feat/modules/autodiff.plan.toml` | `grad_module_var_sync` | `nvm,fvm,jit,prl` | 4 |
| 641 | `feat/modules/autodiff.plan.toml` | `grad_module_var_sync.opt` | `nvm,fvm,jit,prl` | 4 |
| 642 | `feat/modules/autodiff.plan.toml` | `grad_struct_all_discrete` | `nvm,fvm,jit,prl` | 4 |
| 643 | `feat/modules/autodiff.plan.toml` | `grad_tuple_discrete_member` | `nvm,fvm,jit,prl` | 4 |
| 644 | `feat/modules/autodiff.plan.toml` | `has_aux.engine` | `nvm,fvm,jit` | 3 |
| 645 | `feat/modules/autodiff.plan.toml` | `has_aux.engine.macro` | `nvm,fvm` | 2 |
| 646 | `feat/modules/autodiff.plan.toml` | `has_aux.engine.plain` | `nvm,fvm` | 2 |
| 647 | `feat/modules/autodiff.plan.toml` | `has_aux.library` | `nvm,fvm` | 2 |
| 648 | `feat/modules/autodiff.plan.toml` | `has_aux.library.composition` | `nvm,fvm` | 2 |
| 649 | `feat/modules/autodiff.plan.toml` | `literal_pullback_reads_every_computed_element` | `nvm,fvm` | 2 |
| 650 | `feat/modules/autodiff.plan.toml` | `loop_grad_closure_in_body` | `nvm,fvm,jit,prl` | 4 |
| 651 | `feat/modules/autodiff.plan.toml` | `loop_grad_composite_read` | `nvm,fvm` | 2 |
| 652 | `feat/modules/autodiff.plan.toml` | `loop_grad_in_place` | `nvm,fvm,jit,prl` | 4 |
| 653 | `feat/modules/autodiff.plan.toml` | `loop_grad_nested` | `nvm,fvm,jit,prl` | 4 |
| 654 | `feat/modules/autodiff.plan.toml` | `loop_grad_struct_state` | `nvm,fvm,jit,prl` | 4 |
| 655 | `feat/modules/autodiff.plan.toml` | `loop_grad_sum` | `nvm,fvm,jit,prl` | 4 |
| 656 | `feat/modules/autodiff.plan.toml` | `struct_member_read_grad.macro` | `nvm,fvm,jit,prl` | 4 |
| 657 | `feat/modules/autodiff.plan.toml` | `struct_member_read_grad.runtime` | `nvm,fvm` | 2 |
| 658 | `feat/modules/autodiff.plan.toml` | `whole_extrema_pullback` | `nvm,fvm,jit,prl` | 4 |
| 659 | `feat/modules/autodiff.plan.toml` | `whole_extrema_pullback_feeds_both_tied_elements` | `nvm,fvm,jit,prl` | 4 |
| 660 | `feat/modules/autodiff.plan.toml` | `whole_extrema_pullback_on_a_tie` | `nvm,fvm,jit,prl` | 4 |
| 661 | `feat/modules/conv2d_shaped_extent.plan.toml` | `conv2d_shaped.plain_spellings_keep_their_operand_extents` | `nvm,fvm,jit,prl` | 4 |
| 662 | `feat/modules/ddpm_primitives.plan.toml` | `fs.binary_roundtrip` | `nvm,fvm,jit` | 3 |
| 663 | `feat/modules/ddpm_primitives.plan.toml` | `math.sqrt.macro` | `nvm,fvm,jit` | 3 |
| 664 | `feat/modules/ddpm_primitives.plan.toml` | `math.sqrt.runtime` | `nvm,fvm,jit` | 3 |
| 665 | `feat/modules/ddpm_primitives.plan.toml` | `tiles.batch_matmul.source` | `nvm,fvm,jit` | 3 |
| 666 | `feat/modules/ddpm_primitives.plan.toml` | `tiles.layout_grad.source` | `nvm,fvm,jit` | 3 |
| 667 | `feat/modules/ddpm_primitives.plan.toml` | `tiles.mean_grad.source` | `nvm,fvm,jit` | 3 |
| 668 | `feat/modules/ddpm_primitives.plan.toml` | `tiles.mixed_matmul.source` | `nvm,fvm,jit` | 3 |
| 669 | `feat/modules/definitions.plan.toml` | `kernels` | `nvm,fvm,jit,prl` | 4 |
| 670 | `feat/modules/definitions.plan.toml` | `kernels_expanded` | `nvm,fvm,jit,prl` | 4 |
| 671 | `feat/modules/definitions.plan.toml` | `mean_empty_fault` | `nvm,fvm,jit,prl` | 4 |
| 672 | `feat/modules/definitions.plan.toml` | `mean_empty_fault_expanded` | `nvm,fvm,jit,prl` | 4 |
| 673 | `feat/modules/fusion_group.plan.toml` | `fusion_group.bits` | `nvm,fvm` | 2 |
| 674 | `feat/modules/fusion_group.plan.toml` | `fusion_group.mul_neg.bits` | `nvm,fvm` | 2 |
| 675 | `feat/modules/graph_values.plan.toml` | `attempt_leaves_the_function` | `nvm,fvm` | 2 |
| 676 | `feat/modules/graph_values.plan.toml` | `cloned_graph_is_read_in_its_own_program` | `nvm,fvm,jit,prl` | 4 |
| 677 | `feat/modules/graph_values.plan.toml` | `discarded_rewrite_does_not_reach_the_run` | `nvm,fvm,jit` | 3 |
| 678 | `feat/modules/graph_values.plan.toml` | `function_txn_leaves_the_original` | `nvm,fvm,jit` | 3 |
| 679 | `feat/modules/graph_values.plan.toml` | `grad_leaves_loss_and_its_callers` | `nvm,fvm,jit` | 3 |
| 680 | `feat/modules/graph_values.plan.toml` | `pipeline_rewrites_its_only_holder` | `nvm,inline_nvm,inline_fvm,inline_jit` | 4 |
| 681 | `feat/modules/graph_values.plan.toml` | `program_txn_leaves_the_program_and_the_running_code` | `nvm,fvm,jit` | 3 |
| 682 | `feat/modules/graph_values.plan.toml` | `reinterpretation_copies_the_body_into_its_own_program` | `nvm,fvm,jit,prl` | 4 |
| 683 | `feat/modules/graph_values.plan.toml` | `rewrite_callee_runs_the_graph_it_shows` | `nvm,fvm,jit` | 3 |
| 684 | `feat/modules/graph_values.plan.toml` | `rewrite_leaves_the_program_and_the_running_code` | `nvm,fvm,jit` | 3 |
| 685 | `feat/modules/graph_values.plan.toml` | `rewritten_callee_reads_the_same_on_every_back_end` | `nvm,fvm,jit,prl` | 4 |
| 686 | `feat/modules/graph.plan.toml` | `function_rewritten_in_place` | `nvm,fvm,jit,prl` | 4 |
| 687 | `feat/modules/graph.plan.toml` | `handles_compare_by_reference` | `nvm,fvm,jit,prl` | 4 |
| 688 | `feat/modules/io.plan.toml` | `eprintln_without_import` | `nvm,fvm,jit,prl` | 4 |
| 689 | `feat/modules/jax_alignment.plan.toml` | `batching.axis0` | `nvm,fvm,jit,prl,inline_jit` | 5 |
| 690 | `feat/modules/jax_alignment.plan.toml` | `batching.tensor` | `nvm,fvm,jit,prl,inline_jit` | 5 |
| 691 | `feat/modules/jax_alignment.plan.toml` | `batching.vmap` | `nvm,fvm,jit,prl,inline_jit` | 5 |
| 692 | `feat/modules/jax_alignment.plan.toml` | `derivatives.has_aux` | `nvm,fvm,jit,prl,inline_jit` | 5 |
| 693 | `feat/modules/jax_alignment.plan.toml` | `derivatives.value_and_grad` | `nvm,fvm,jit,prl,inline_jit` | 5 |
| 694 | `feat/modules/json_accessor_error.plan.toml` | `json.accessor_error` | `nvm,fvm,jit,prl` | 4 |
| 695 | `feat/modules/json_accessor_error.plan.toml` | `json.depth_limit` | `nvm,fvm,jit,prl` | 4 |
| 696 | `feat/modules/json_typed.plan.toml` | `json.decode_as` | `nvm,fvm,jit,prl` | 4 |
| 697 | `feat/modules/json_value.plan.toml` | `json.decode_as.no_document` | `nvm,fvm,jit,prl` | 4 |
| 698 | `feat/modules/json_value.plan.toml` | `json.encode.no_document` | `nvm,fvm,jit,prl` | 4 |
| 699 | `feat/modules/json_value.plan.toml` | `json.kind.no_document` | `nvm,fvm,jit,prl` | 4 |
| 700 | `feat/modules/math_kernels.plan.toml` | `math_kernels.erf` | `nvm,fvm,jit,prl` | 4 |
| 701 | `feat/modules/math_kernels.plan.toml` | `math_kernels.kernel_calls_values` | `nvm,fvm` | 2 |
| 702 | `feat/modules/math_kernels.plan.toml` | `math_kernels.values` | `nvm,fvm` | 2 |
| 703 | `feat/modules/naive_in_expert_out.plan.toml` | `train_step.loss` | `nvm,fvm,jit` | 3 |
| 704 | `feat/modules/nn.plan.toml` | `adam_update_bits` | `nvm,fvm,jit,prl` | 4 |
| 705 | `feat/modules/nn.plan.toml` | `conv2d_window` | `nvm,fvm,jit,prl` | 4 |
| 706 | `feat/modules/nn.plan.toml` | `sgd_leaves_its_argument` | `nvm,fvm,jit,prl` | 4 |
| 707 | `feat/modules/nn.plan.toml` | `softmax_cross_entropy_labels` | `nvm,fvm,jit,prl` | 4 |
| 708 | `feat/modules/nn.plan.toml` | `softmax_cross_entropy_labels_out_of_range` | `nvm,fvm,jit,prl` | 4 |
| 709 | `feat/modules/optim.plan.toml` | `optim.f64_leaf_keeps_its_element_type` | `nvm,fvm,jit,prl` | 4 |
| 710 | `feat/modules/optim.plan.toml` | `optim.named_argument_crosses_the_overloads` | `nvm,fvm,jit,prl` | 4 |
| 711 | `feat/modules/optim.plan.toml` | `optim.native_tensor_leaf_keeps_its_element_type` | `nvm,fvm,jit,prl` | 4 |
| 712 | `feat/modules/optim.plan.toml` | `optim.training_loop_matches_native` | `nvm,fvm,jit,prl` | 4 |
| 713 | `feat/modules/optim.plan.toml` | `optim.trajectory_matches_native` | `nvm,fvm,jit,prl` | 4 |
| 714 | `feat/modules/optim.plan.toml` | `optim.written_dtype_leaves_agree_with_native` | `nvm,fvm,jit,prl` | 4 |
| 715 | `feat/modules/random_reference.plan.toml` | `reference.philox_values` | `nvm,fvm,jit,prl` | 4 |
| 716 | `feat/modules/random_shuffle_kernels.plan.toml` | `random_shuffle_kernels` | `nvm,fvm,jit,prl` | 4 |
| 717 | `feat/modules/random.plan.toml` | `keyed_random.four_schedulers` | `nvm,fvm,jit,prl` | 4 |
| 718 | `feat/modules/random.plan.toml` | `keyed_random.leaves_generator_alone` | `nvm,fvm,jit,prl` | 4 |
| 719 | `feat/modules/random.plan.toml` | `keyed_random.permutation_non_positive` | `nvm,fvm,jit,prl` | 4 |
| 720 | `feat/modules/remat.plan.toml` | `remat.attribute` | `nvm,fvm` | 2 |
| 721 | `feat/modules/remat.plan.toml` | `remat.identity` | `nvm,fvm` | 2 |
| 722 | `feat/modules/remat.plan.toml` | `remat.split` | `nvm,fvm` | 2 |
| 723 | `feat/modules/rules_quant.plan.toml` | `rules.quant_int8_needs_the_precision_permission` | `nvm,fvm` | 2 |
| 724 | `feat/modules/rules_quant.plan.toml` | `rules.quant_int8_tolerance_is_compared` | `nvm,fvm` | 2 |
| 725 | `feat/modules/rules_quant.plan.toml` | `rules.quant_int8_weight_round_trip` | `nvm,fvm` | 2 |
| 726 | `feat/modules/rules.plan.toml` | `opt_saturate_loop_with_an_unread_state` | `nvm,fvm` | 2 |
| 727 | `feat/modules/rules.plan.toml` | `rules.fact_query_that_finds_nothing_leaves_the_rule_out` | `nvm,fvm` | 2 |
| 728 | `feat/modules/rules.plan.toml` | `rules.float_permissions_on_every_backend` | `fvm,prl` | 2 |
| 729 | `feat/modules/rules.plan.toml` | `rules.node_of_reaches_a_const_parameter_on_every_backend` | `nvm,fvm,prl` | 3 |
| 730 | `feat/modules/rules.plan.toml` | `rules.rewrite_pass_on_every_backend` | `fvm,prl` | 2 |
| 731 | `feat/modules/rules.plan.toml` | `rules.tensor_laws_execute` | `nvm,fvm,prl` | 3 |
| 732 | `feat/modules/rules.plan.toml` | `rules.typed_boundaries_not_crossed` | `nvm,fvm` | 2 |
| 733 | `feat/modules/rules.plan.toml` | `rules.when_on_every_backend` | `nvm,fvm,jit,prl` | 4 |
| 734 | `feat/modules/rules.plan.toml` | `saturate_rhs_from_an_enclosing_region` | `nvm,fvm` | 2 |
| 735 | `feat/modules/stdlib_faults.plan.toml` | `stdlib.fault.argmax_empty` | `nvm,fvm,jit,prl` | 4 |
| 736 | `feat/modules/stdlib_faults.plan.toml` | `stdlib.fault.argmin_empty` | `nvm,fvm,jit,prl` | 4 |
| 737 | `feat/modules/stdlib_faults.plan.toml` | `stdlib.fault.chunks_zero` | `nvm,fvm,jit,prl` | 4 |
| 738 | `feat/modules/stdlib_faults.plan.toml` | `stdlib.fault.clamp_bounds` | `nvm,fvm,jit,prl` | 4 |
| 739 | `feat/modules/stdlib_faults.plan.toml` | `stdlib.fault.clamp_nan` | `nvm,fvm,jit,prl` | 4 |
| 740 | `feat/modules/stdlib_faults.plan.toml` | `stdlib.fault.gcd_overflow` | `nvm,fvm,jit,prl` | 4 |
| 741 | `feat/modules/stdlib_faults.plan.toml` | `stdlib.fault.index` | `nvm,fvm,jit,prl` | 4 |
| 742 | `feat/modules/stdlib_faults.plan.toml` | `stdlib.fault.index_char` | `nvm,fvm,jit,prl` | 4 |
| 743 | `feat/modules/stdlib_faults.plan.toml` | `stdlib.fault.index_empty` | `nvm,fvm,jit,prl` | 4 |
| 744 | `feat/modules/stdlib_faults.plan.toml` | `stdlib.fault.index_negative` | `nvm,fvm,jit,prl` | 4 |
| 745 | `feat/modules/stdlib_faults.plan.toml` | `stdlib.fault.lcm_overflow` | `nvm,fvm,jit,prl` | 4 |
| 746 | `feat/modules/stdlib_faults.plan.toml` | `stdlib.fault.max_empty` | `nvm,fvm,jit,prl` | 4 |
| 747 | `feat/modules/stdlib_faults.plan.toml` | `stdlib.fault.mean_empty` | `nvm,fvm,jit,prl` | 4 |
| 748 | `feat/modules/stdlib_faults.plan.toml` | `stdlib.fault.median_empty` | `nvm,fvm,jit,prl` | 4 |
| 749 | `feat/modules/stdlib_faults.plan.toml` | `stdlib.fault.min_empty` | `nvm,fvm,jit,prl` | 4 |
| 750 | `feat/modules/stdlib_faults.plan.toml` | `stdlib.fault.min_empty_string` | `nvm,fvm,jit,prl` | 4 |
| 751 | `feat/modules/stdlib_faults.plan.toml` | `stdlib.fault.quantile_range` | `nvm,fvm,jit,prl` | 4 |
| 752 | `feat/modules/stdlib_faults.plan.toml` | `stdlib.fault.repeat_huge` | `nvm,fvm,jit,prl` | 4 |
| 753 | `feat/modules/stdlib_faults.plan.toml` | `stdlib.fault.shl_i32` | `nvm,fvm,jit,prl` | 4 |
| 754 | `feat/modules/stdlib_faults.plan.toml` | `stdlib.fault.shl_width` | `nvm,fvm,jit,prl` | 4 |
| 755 | `feat/modules/stdlib_faults.plan.toml` | `stdlib.fault.shr_negative` | `nvm,fvm,jit,prl` | 4 |
| 756 | `feat/modules/stdlib_faults.plan.toml` | `stdlib.fault.stdev_short` | `nvm,fvm,jit,prl` | 4 |
| 757 | `feat/modules/stdlib_faults.plan.toml` | `stdlib.fault.variance_short` | `nvm,fvm,jit,prl` | 4 |
| 758 | `feat/modules/stdlib_faults.plan.toml` | `stdlib.fault.zip_with` | `nvm,fvm,jit,prl` | 4 |
| 759 | `feat/modules/stdlib_reduced.plan.toml` | `reduced_compound_assign` | `nvm,fvm,jit,prl` | 4 |
| 760 | `feat/modules/stdlib_reduced.plan.toml` | `reduced_minmax` | `nvm,fvm,jit,prl` | 4 |
| 761 | `feat/modules/stdlib_reduced.plan.toml` | `reduced_negate` | `nvm,fvm,jit,prl` | 4 |
| 762 | `feat/modules/stdlib_reduced.plan.toml` | `reduced_neq_is_the_negated_eq` | `nvm,fvm,jit,prl` | 4 |
| 763 | `feat/modules/stdlib_reduced.plan.toml` | `reduced_pow` | `nvm,fvm,jit,prl` | 4 |
| 764 | `feat/modules/stdlib_reduced.plan.toml` | `reduced_predicates` | `nvm,fvm,jit,prl` | 4 |
| 765 | `feat/modules/stdlib_reduced.plan.toml` | `reduced_reduction_bytes` | `nvm,fvm,jit,prl` | 4 |
| 766 | `feat/modules/stdlib_reduced.plan.toml` | `reduced_scalar` | `nvm,fvm,jit,prl` | 4 |
| 767 | `feat/modules/stdlib_reduced.plan.toml` | `reduced_subtraction` | `nvm,fvm,jit,prl` | 4 |
| 768 | `feat/modules/stdlib_reduced.plan.toml` | `reduced_sum_refused` | `nvm,fvm,jit,prl` | 4 |
| 769 | `feat/modules/stdlib_reduced.plan.toml` | `reduced_widen` | `nvm,fvm,jit,prl` | 4 |
| 770 | `feat/modules/stdlib_values.plan.toml` | `stdlib.array_basic` | `nvm,fvm,jit,prl` | 4 |
| 771 | `feat/modules/stdlib_values.plan.toml` | `stdlib.array_hof` | `nvm,fvm,jit,prl` | 4 |
| 772 | `feat/modules/stdlib_values.plan.toml` | `stdlib.math_bits` | `nvm,fvm,jit,prl` | 4 |
| 773 | `feat/modules/stdlib_values.plan.toml` | `stdlib.math_functions` | `nvm,fvm,jit,prl` | 4 |
| 774 | `feat/modules/stdlib_values.plan.toml` | `stdlib.math_numbers` | `nvm,fvm,jit,prl` | 4 |
| 775 | `feat/modules/stdlib_values.plan.toml` | `stdlib.stats_quantiles` | `nvm,fvm,jit,prl` | 4 |
| 776 | `feat/modules/stdlib_values.plan.toml` | `stdlib.str_chars` | `nvm,fvm,jit,prl` | 4 |
| 777 | `feat/modules/stdlib_values.plan.toml` | `stdlib.str_unicode` | `nvm,fvm,jit,prl` | 4 |
| 778 | `feat/modules/stdlib_values.plan.toml` | `stdlib.utf8_string` | `nvm,fvm,jit,prl` | 4 |
| 779 | `feat/modules/stream_library.plan.toml` | `stream_library.prelude_zip_still_takes_arrays` | `nvm,fvm` | 2 |
| 780 | `feat/modules/stream_library.plan.toml` | `stream_library.values` | `nvm,fvm,jit,prl` | 4 |
| 781 | `feat/modules/stream_library.plan.toml` | `stream_library.zip_takes_streams_unqualified` | `nvm,fvm` | 2 |
| 782 | `feat/modules/tensor_int_division.plan.toml` | `int_division.by_zero` | `nvm,fvm,jit,prl` | 4 |
| 783 | `feat/modules/tensor_int_division.plan.toml` | `int_division.remainder_by_zero` | `nvm,fvm,jit,prl` | 4 |
| 784 | `feat/modules/tensor_int_division.plan.toml` | `int_division.values` | `nvm,fvm,jit,prl` | 4 |
| 785 | `feat/modules/tensor.plan.toml` | `argmax_ieee` | `nvm,fvm` | 2 |
| 786 | `feat/modules/tensor.plan.toml` | `grad.f64.width` | `nvm,fvm` | 2 |
| 787 | `feat/modules/tensor.plan.toml` | `int64_sum_exact` | `nvm,fvm` | 2 |
| 788 | `feat/modules/tensor.plan.toml` | `mean_axis_elements` | `nvm,fvm,jit,prl` | 4 |
| 789 | `feat/modules/tensor.plan.toml` | `mean_axis_narrow` | `nvm,fvm,jit,prl` | 4 |
| 790 | `feat/modules/tensor.plan.toml` | `not_mask` | `nvm,fvm` | 2 |
| 791 | `feat/modules/tensor.plan.toml` | `numeric_contract` | `nvm,fvm,jit,prl` | 4 |
| 792 | `feat/modules/tensor.plan.toml` | `one_hot_label_out_of_range` | `nvm,fvm,jit,prl` | 4 |
| 793 | `feat/modules/tensor.plan.toml` | `one_hot_rows_are_f32` | `nvm,fvm,jit,prl` | 4 |
| 794 | `feat/modules/tensor.plan.toml` | `op_stats.off_by_default` | `nvm,fvm` | 2 |
| 795 | `feat/modules/tensor.plan.toml` | `op_stats.table` | `nvm,fvm` | 2 |
| 796 | `feat/modules/tensor.plan.toml` | `print_value` | `nvm,fvm,jit,prl` | 4 |
| 797 | `feat/modules/tensor.plan.toml` | `sum_to_answers_a_leading_axis_reduction` | `nvm,fvm,jit,prl` | 4 |
| 798 | `feat/modules/tensor.plan.toml` | `take_one_hot` | `nvm,fvm,jit,prl` | 4 |
| 799 | `feat/modules/tensor.plan.toml` | `take_runtime_out_of_range` | `nvm,fvm,jit,prl` | 4 |
| 800 | `feat/modules/tensor.plan.toml` | `whole_extrema_fault_stops_the_program` | `nvm,fvm,jit,prl` | 4 |
| 801 | `feat/modules/tensor.plan.toml` | `whole_extrema_of_an_empty_tensor_is_invalid_argument` | `nvm,fvm,jit,prl` | 4 |
| 802 | `feat/modules/tensor.plan.toml` | `whole_extrema_read_every_element` | `nvm,fvm,jit,prl` | 4 |
| 803 | `feat/modules/tensor.plan.toml` | `whole_reduction_element_type` | `nvm,fvm,jit,prl` | 4 |
| 804 | `feat/modules/tensor.plan.toml` | `whole_reduction_rounding` | `nvm,fvm,jit,prl` | 4 |
| 805 | `feat/modules/tensor/comparison.plan.toml` | `tensor.comparison` | `nvm,fvm` | 2 |
| 806 | `feat/modules/tensor/compound_assign.plan.toml` | `tensor.compound_assign` | `nvm,fvm,jit,prl` | 4 |
| 807 | `feat/modules/tensor/dtype.plan.toml` | `bf16_cast_boundaries` | `nvm,fvm,jit,prl` | 4 |
| 808 | `feat/modules/tensor/dtype.plan.toml` | `bf16_cast_no_permission` | `nvm,fvm,jit,prl` | 4 |
| 809 | `feat/modules/tensor/dtype.plan.toml` | `bf16_cast_under_strict` | `nvm,fvm,jit,prl` | 4 |
| 810 | `feat/modules/tensor/dtype.plan.toml` | `bf16_modulo` | `nvm,fvm,jit,prl` | 4 |
| 811 | `feat/modules/tensor/dtype.plan.toml` | `bf16_storage` | `nvm,fvm,jit,prl` | 4 |
| 812 | `feat/modules/tensor/dtype.plan.toml` | `f32_broadcast_grad` | `nvm,fvm` | 2 |
| 813 | `feat/modules/tensor/dtype.plan.toml` | `f32_works` | `nvm,fvm,jit,prl` | 4 |
| 814 | `feat/modules/tensor/dtype.plan.toml` | `f64_exact` | `nvm,fvm,jit,prl` | 4 |
| 815 | `feat/modules/tensor/dtype.plan.toml` | `gather_grad_f64` | `nvm,fvm` | 2 |
| 816 | `feat/modules/tensor/dtype.plan.toml` | `i32_exact` | `nvm,fvm,jit,prl` | 4 |
| 817 | `feat/modules/tensor/named_dims.plan.toml` | `bind_and_reuse` | `nvm,fvm,jit,prl` | 4 |
| 818 | `feat/modules/tensor/named_dims.plan.toml` | `linear_forms` | `nvm,fvm,jit,prl` | 4 |
| 819 | `feat/modules/tensor/named_dims.plan.toml` | `nonlinear_unknown` | `nvm,fvm,jit,prl` | 4 |
| 820 | `feat/modules/tensor/named_dims.plan.toml` | `unknown_extent_checked` | `nvm,fvm,jit,prl` | 4 |
| 821 | `feat/modules/tensor/named_dims.plan.toml` | `with_param` | `nvm,fvm` | 2 |
| 822 | `feat/modules/types_shapes.plan.toml` | `types_shapes.type_functions` | `nvm,fvm,jit,prl` | 4 |
| 823 | `feat/modules/types_shapes.plan.toml` | `types_shapes.user_type_functions` | `nvm,fvm,jit,prl` | 4 |
| 824 | `feat/modules/types_shapes.plan.toml` | `types_shapes.values` | `nvm,fvm,jit,prl` | 4 |
| 825 | `feat/modules/with_after_norm.plan.toml` | `creation.element_from_call` | `nvm,fvm,jit,prl` | 4 |
| 826 | `feat/modules/with_after_norm.plan.toml` | `with_after_norm.computed_input` | `nvm,fvm,jit,prl` | 4 |
| 827 | `feat/opt/algebra.plan.toml` | `boundary32.1.401298464324817e-45.false` | `nvm,fvm,jit,prl` | 4 |
| 828 | `feat/opt/algebra.plan.toml` | `boundary64.5e-324.algebra` | `nvm,fvm,jit,prl` | 4 |
| 829 | `feat/opt/algebra.plan.toml` | `boundary64.5e-324.safe` | `nvm,fvm,jit,prl` | 4 |
| 830 | `feat/opt/algebra.plan.toml` | `library.laws.execution` | `nvm,fvm,jit,prl` | 4 |
| 831 | `feat/opt/algebra.plan.toml` | `order.execution` | `nvm,fvm,jit,prl` | 4 |
| 832 | `feat/opt/algebra.plan.toml` | `wrapping.7` | `nvm,fvm,jit,prl` | 4 |
| 833 | `feat/opt/algebra.plan.toml` | `wrapping.9223372036854775807` | `nvm,fvm,jit,prl` | 4 |
| 834 | `feat/opt/analysis.plan.toml` | `analysis.hot_functions` | `nvm,fvm` | 2 |
| 835 | `feat/opt/analysis.plan.toml` | `analysis.hot_only_example` | `nvm,fvm` | 2 |
| 836 | `feat/opt/analysis.plan.toml` | `analysis.hot_only_example_unoptimised` | `nvm,fvm` | 2 |
| 837 | `feat/opt/analysis.plan.toml` | `analysis.hot_profile_file` | `nvm,fvm` | 2 |
| 838 | `feat/opt/analysis.plan.toml` | `analysis.parallelism` | `nvm,fvm` | 2 |
| 839 | `feat/opt/control_data.plan.toml` | `control_data.macro.left` | `nvm,fvm,jit,prl` | 4 |
| 840 | `feat/opt/control_data.plan.toml` | `control_data.macro.right` | `nvm,fvm,jit,prl` | 4 |
| 841 | `feat/opt/control_data.plan.toml` | `control_data.unused_argument.opt` | `nvm,fvm,jit,prl` | 4 |
| 842 | `feat/opt/control_data.plan.toml` | `control_data.unused_argument.opt_twice` | `nvm,fvm,jit,prl` | 4 |
| 843 | `feat/opt/e9.plan.toml` | `rc00_seed27.opt` | `nvm,fvm,jit,prl` | 4 |
| 844 | `feat/opt/e9.plan.toml` | `rc00_seed27.without_the_pass` | `nvm,fvm,jit,prl` | 4 |
| 845 | `feat/opt/e9.plan.toml` | `rc00_seed30.opt` | `nvm,fvm,jit,prl` | 4 |
| 846 | `feat/opt/e9.plan.toml` | `rc00_seed30.without_the_pass` | `nvm,fvm,jit,prl` | 4 |
| 847 | `feat/opt/e9.plan.toml` | `rc01_seed47.opt` | `nvm,fvm,jit,prl` | 4 |
| 848 | `feat/opt/e9.plan.toml` | `rc01_seed47.without_the_pass` | `nvm,fvm,jit,prl` | 4 |
| 849 | `feat/opt/e9.plan.toml` | `rc02_seed6.opt` | `nvm,fvm,jit,prl` | 4 |
| 850 | `feat/opt/e9.plan.toml` | `rc02_seed6.without_the_pass` | `nvm,fvm,jit,prl` | 4 |
| 851 | `feat/opt/e9.plan.toml` | `rc02_seed9.specialize_inline_fold` | `nvm,fvm,jit,prl` | 4 |
| 852 | `feat/opt/e9.plan.toml` | `rc02_seed9.without_the_pass` | `nvm,fvm,jit,prl` | 4 |
| 853 | `feat/opt/e9.plan.toml` | `rc03_seed30.opt` | `nvm,fvm,jit,prl` | 4 |
| 854 | `feat/opt/e9.plan.toml` | `rc03_seed30.without_the_pass` | `nvm,fvm,jit,prl` | 4 |
| 855 | `feat/opt/e9.plan.toml` | `rc03_seed56.opt` | `nvm,fvm,jit,prl` | 4 |
| 856 | `feat/opt/e9.plan.toml` | `rc03_seed56.without_the_pass` | `nvm,fvm,jit,prl` | 4 |
| 857 | `feat/opt/e9.plan.toml` | `rc04_seed251.inline` | `nvm,fvm,jit,prl` | 4 |
| 858 | `feat/opt/e9.plan.toml` | `rc04_seed251.without_the_pass` | `nvm,fvm,jit,prl` | 4 |
| 859 | `feat/opt/e9.plan.toml` | `rc05_seed256.opt` | `nvm,fvm,jit,prl` | 4 |
| 860 | `feat/opt/e9.plan.toml` | `rc05_seed256.without_the_pass` | `nvm,fvm,jit,prl` | 4 |
| 861 | `feat/opt/e9.plan.toml` | `rc07_seed140.inline_dce` | `nvm,fvm,jit,prl` | 4 |
| 862 | `feat/opt/e9.plan.toml` | `rc07_seed140.without_the_pass` | `nvm,fvm,jit,prl` | 4 |
| 863 | `feat/opt/e9.plan.toml` | `rc09_seed15.inline_fold` | `nvm,fvm,jit,prl` | 4 |
| 864 | `feat/opt/e9.plan.toml` | `rc09_seed15.without_the_pass` | `nvm,fvm,jit,prl` | 4 |
| 865 | `feat/opt/e9.plan.toml` | `rc12_seed165.opt` | `nvm,fvm,jit,prl` | 4 |
| 866 | `feat/opt/e9.plan.toml` | `rc12_seed165.without_the_pass` | `nvm,fvm,jit,prl` | 4 |
| 867 | `feat/opt/e9.plan.toml` | `rc13_seed202.opt` | `nvm,fvm,jit,prl` | 4 |
| 868 | `feat/opt/e9.plan.toml` | `rc13_seed202.without_the_pass` | `nvm,fvm,jit,prl` | 4 |
| 869 | `feat/opt/e9.plan.toml` | `rc14_seed176.opt` | `nvm,fvm,jit,prl` | 4 |
| 870 | `feat/opt/e9.plan.toml` | `rc14_seed176.without_the_pass` | `nvm,fvm,jit,prl` | 4 |
| 871 | `feat/opt/e9.plan.toml` | `rc15_seed52.opt` | `nvm,fvm,jit,prl` | 4 |
| 872 | `feat/opt/e9.plan.toml` | `rc15_seed52.without_the_pass` | `nvm,fvm,jit,prl` | 4 |
| 873 | `feat/opt/e9.plan.toml` | `rc17_seed193.runs` | `nvm,fvm,jit,prl` | 4 |
| 874 | `feat/opt/e9.plan.toml` | `rc18_seed429.runs` | `nvm,fvm,jit,prl` | 4 |
| 875 | `feat/opt/e9.plan.toml` | `rc19_seed70.specialize` | `nvm,fvm,jit,prl` | 4 |
| 876 | `feat/opt/e9.plan.toml` | `rc19_seed70.without_the_pass` | `nvm,fvm,jit,prl` | 4 |
| 877 | `feat/opt/e9.plan.toml` | `rc20_seed262.without_the_pass` | `nvm,fvm,jit,prl` | 4 |
| 878 | `feat/opt/e9.plan.toml` | `rc20_seed5_arm_decl.opt` | `nvm,fvm,jit,prl` | 4 |
| 879 | `feat/opt/e9.plan.toml` | `rc20_seed5_arm_decl.without_the_pass` | `nvm,fvm,jit,prl` | 4 |
| 880 | `feat/opt/e9.plan.toml` | `rc21_seed429.runs` | `nvm,fvm,jit,prl` | 4 |
| 881 | `feat/opt/e9.plan.toml` | `rc22_flat_if_var.runs` | `nvm,fvm,jit,prl` | 4 |
| 882 | `feat/opt/e9.plan.toml` | `rc23_seed429_sync_arm.runs` | `nvm,fvm,jit,prl` | 4 |
| 883 | `feat/opt/e9.plan.toml` | `rc24_seed131.devirtualize_inline_fold` | `nvm,fvm,jit,prl` | 4 |
| 884 | `feat/opt/e9.plan.toml` | `rc24_seed131.without_the_pass` | `nvm,fvm,jit,prl` | 4 |
| 885 | `feat/opt/e9.plan.toml` | `rc25_seed141.inline_fold` | `nvm,fvm,jit,prl` | 4 |
| 886 | `feat/opt/e9.plan.toml` | `rc25_seed141.without_the_pass` | `nvm,fvm,jit,prl` | 4 |
| 887 | `feat/opt/e9.plan.toml` | `rc26_seed417.inline_fold` | `nvm,fvm,jit,prl` | 4 |
| 888 | `feat/opt/e9.plan.toml` | `rc26_seed417.without_the_pass` | `nvm,fvm,jit,prl` | 4 |
| 889 | `feat/opt/e9.plan.toml` | `rc27_seed419.inline_cse` | `nvm,fvm,jit,prl` | 4 |
| 890 | `feat/opt/e9.plan.toml` | `rc27_seed419.without_the_pass` | `nvm,fvm,jit,prl` | 4 |
| 891 | `feat/opt/e9.plan.toml` | `rc28_seed484.inline_fold` | `nvm,fvm,jit,prl` | 4 |
| 892 | `feat/opt/e9.plan.toml` | `rc28_seed484.without_the_pass` | `nvm,fvm,jit,prl` | 4 |
| 893 | `feat/opt/e9.plan.toml` | `rc29_seed311.macro_inline` | `nvm,fvm,jit,prl` | 4 |
| 894 | `feat/opt/e9.plan.toml` | `rc29_seed311.without_the_pass` | `nvm,fvm,jit,prl` | 4 |
| 895 | `feat/opt/e9.plan.toml` | `x2_no_lambda_seed27.opt` | `nvm,fvm,jit,prl` | 4 |
| 896 | `feat/opt/e9.plan.toml` | `x2_no_lambda_seed27.without_the_pass` | `nvm,fvm,jit,prl` | 4 |
| 897 | `feat/opt/effects_kept.plan.toml` | `branch_keeps_outer_effect.fold_after_inline` | `nvm,fvm,jit,prl` | 4 |
| 898 | `feat/opt/effects_kept.plan.toml` | `branch_keeps_outer_effect.reference` | `nvm,fvm,jit,prl` | 4 |
| 899 | `feat/opt/effects_kept.plan.toml` | `dce_effect_under_pure_arithmetic.dce` | `nvm,fvm,jit,prl` | 4 |
| 900 | `feat/opt/effects_kept.plan.toml` | `dce_effect_under_pure_arithmetic.reference` | `nvm,fvm,jit,prl` | 4 |
| 901 | `feat/opt/effects_kept.plan.toml` | `dead_write_held_by_program.reference` | `nvm,fvm,jit,prl` | 4 |
| 902 | `feat/opt/effects_kept.plan.toml` | `dead_write_rooted_closure.opt` | `nvm,fvm,jit,prl` | 4 |
| 903 | `feat/opt/effects_kept.plan.toml` | `dead_write_rooted_closure.reference` | `nvm,fvm,jit,prl` | 4 |
| 904 | `feat/opt/effects_kept.plan.toml` | `dropped_value_statement.keeps_its_prints.opt` | `nvm,fvm,jit,prl` | 4 |
| 905 | `feat/opt/effects_kept.plan.toml` | `dropped_value_statement.keeps_its_prints.without_the_pass` | `nvm,fvm,jit,prl` | 4 |
| 906 | `feat/opt/effects_kept.plan.toml` | `fold_keeps_arm_effect_chain.inline_fold` | `nvm,fvm,jit,prl` | 4 |
| 907 | `feat/opt/effects_kept.plan.toml` | `fold_keeps_arm_effect_chain.reference` | `nvm,fvm,jit,prl` | 4 |
| 908 | `feat/opt/effects_kept.plan.toml` | `fold_keeps_arm_effect.fold_after_inline` | `nvm,fvm,jit,prl` | 4 |
| 909 | `feat/opt/effects_kept.plan.toml` | `fold_keeps_arm_effect.reference` | `nvm,fvm,jit,prl` | 4 |
| 910 | `feat/opt/effects_kept.plan.toml` | `fold_keeps_inner_fault.fold` | `nvm,fvm,jit,prl` | 4 |
| 911 | `feat/opt/effects_kept.plan.toml` | `fold_keeps_inner_fault.reference` | `nvm,fvm,jit,prl` | 4 |
| 912 | `feat/opt/effects_kept.plan.toml` | `fold_keeps_nested_arm_effect.fold` | `nvm,fvm,jit,prl` | 4 |
| 913 | `feat/opt/effects_kept.plan.toml` | `fold_keeps_nested_arm_effect.reference` | `nvm,fvm,jit,prl` | 4 |
| 914 | `feat/opt/effects_kept.plan.toml` | `fold_keeps_recursion_arm_effect.opt` | `nvm,fvm,jit,prl` | 4 |
| 915 | `feat/opt/effects_kept.plan.toml` | `fold_keeps_recursion_arm_effect.reference` | `nvm,fvm,jit,prl` | 4 |
| 916 | `feat/opt/effects_kept.plan.toml` | `fold_keeps_taken_arm_only.fold` | `nvm,fvm,jit,prl` | 4 |
| 917 | `feat/opt/effects_kept.plan.toml` | `fold_keeps_taken_arm_only.reference` | `nvm,fvm,jit,prl` | 4 |
| 918 | `feat/opt/effects_kept.plan.toml` | `fold_leaves_no_control_edge.fold` | `nvm,fvm,jit,prl` | 4 |
| 919 | `feat/opt/effects_kept.plan.toml` | `fold_leaves_no_control_edge.reference` | `nvm,fvm,jit,prl` | 4 |
| 920 | `feat/opt/effects_kept.plan.toml` | `inline_argument_effect.inline` | `nvm,fvm,jit,prl` | 4 |
| 921 | `feat/opt/effects_kept.plan.toml` | `inline_argument_effect.reference` | `nvm,fvm,jit,prl` | 4 |
| 922 | `feat/opt/effects_kept.plan.toml` | `inline_reduce_in_folded_arm.inline_fold` | `nvm,fvm,jit,prl` | 4 |
| 923 | `feat/opt/effects_kept.plan.toml` | `inline_reduce_in_folded_arm.reference` | `nvm,fvm,jit,prl` | 4 |
| 924 | `feat/opt/equal_branch.plan.toml` | `equal_branch.fold.left` | `nvm,fvm,jit,prl` | 4 |
| 925 | `feat/opt/equal_branch.plan.toml` | `equal_branch.fold.right` | `nvm,fvm,jit,prl` | 4 |
| 926 | `feat/opt/equal_branch.plan.toml` | `equal_branch.reference.left` | `nvm,fvm,jit,prl` | 4 |
| 927 | `feat/opt/equal_branch.plan.toml` | `equal_branch.reference.right` | `nvm,fvm,jit,prl` | 4 |
| 928 | `feat/opt/fault_preservation.plan.toml` | `chained_cast.dce` | `nvm,fvm,jit,prl` | 4 |
| 929 | `feat/opt/fault_preservation.plan.toml` | `chained_cast.reference` | `nvm,fvm,jit,prl` | 4 |
| 930 | `feat/opt/fault_preservation.plan.toml` | `dce_chained_division.dce` | `nvm,fvm,jit,prl` | 4 |
| 931 | `feat/opt/fault_preservation.plan.toml` | `dce_chained_division.opt` | `nvm,fvm,jit,prl` | 4 |
| 932 | `feat/opt/fault_preservation.plan.toml` | `inline_faulting_callee_order.opt` | `nvm,fvm,jit,prl` | 4 |
| 933 | `feat/opt/fault_preservation.plan.toml` | `one_hot_oob.camel_dce` | `nvm,fvm,jit,prl` | 4 |
| 934 | `feat/opt/fault_preservation.plan.toml` | `one_hot_oob.dce` | `nvm,fvm,jit,prl` | 4 |
| 935 | `feat/opt/fault_preservation.plan.toml` | `rules_drop_division.algebra` | `nvm,fvm,jit,prl` | 4 |
| 936 | `feat/opt/fault_preservation.plan.toml` | `rules_drop_division.opt` | `nvm,fvm,jit,prl` | 4 |
| 937 | `feat/opt/gate_value.plan.toml` | `branch.42.inline_dce` | `nvm,fvm,jit,prl` | 4 |
| 938 | `feat/opt/gate_value.plan.toml` | `branch.42.reference` | `nvm,fvm,jit,prl` | 4 |
| 939 | `feat/opt/gate_value.plan.toml` | `ordering.dce` | `nvm,fvm,jit,prl` | 4 |
| 940 | `feat/opt/gate_value.plan.toml` | `ordering.reference` | `nvm,fvm,jit,prl` | 4 |
| 941 | `feat/opt/inline.plan.toml` | `body_chain_verbatim.inline.runs` | `nvm,fvm,jit,prl` | 4 |
| 942 | `feat/opt/inline.plan.toml` | `loop_wait_after_inline.inline.runs` | `nvm,fvm,jit,prl` | 4 |
| 943 | `feat/opt/never_exit.plan.toml` | `exit_last.algebra` | `nvm,fvm,jit,prl` | 4 |
| 944 | `feat/opt/never_exit.plan.toml` | `exit_last.dce` | `nvm,fvm,jit,prl` | 4 |
| 945 | `feat/opt/never_exit.plan.toml` | `fail_last.algebra` | `nvm,fvm,jit,prl` | 4 |
| 946 | `feat/opt/never_exit.plan.toml` | `fail_last.dce` | `nvm,fvm,jit,prl` | 4 |
| 947 | `feat/opt/splice_place.plan.toml` | `tee_result_is_tuple.opt` | `nvm,fvm,jit,prl` | 4 |
| 948 | `feat/opt/splice_place.plan.toml` | `tee_result_is_tuple.reference` | `nvm,fvm,jit,prl` | 4 |
| 949 | `feat/opt/splice_place.plan.toml` | `var_parameter.opt` | `nvm,fvm,jit,prl` | 4 |
| 950 | `feat/opt/splice_place.plan.toml` | `var_parameter.reference` | `nvm,fvm,jit,prl` | 4 |
| 951 | `feat/opt/sync_chain.plan.toml` | `static_tuple_indices.opt` | `nvm,fvm,jit` | 3 |
| 952 | `feat/opt/sync_chain.plan.toml` | `static_tuple_indices.reference` | `nvm,fvm,jit` | 3 |
| 953 | `feat/opt/unused_value_chain.plan.toml` | `unused_effect_chain_param.dce` | `nvm,fvm,jit` | 3 |
| 954 | `feat/opt/unused_value_chain.plan.toml` | `unused_effect_chain_param.reference` | `nvm,fvm,jit` | 3 |
| 955 | `feat/opt/unused_value_chain.plan.toml` | `unused_effect_chain.dce` | `nvm,fvm,jit` | 3 |
| 956 | `feat/opt/unused_value_chain.plan.toml` | `unused_effect_chain.reference` | `nvm,fvm,jit` | 3 |
| 957 | `feat/para/core.plan.toml` | `recursion_too_deep` | `fvm,prl` | 2 |
| 958 | `feat/para/handoff.plan.toml` | `fault_after_caught` | `nvm,fvm,prl` | 3 |
| 959 | `feat/para/handoff.plan.toml` | `fault_after_caught.width_1` | `fvm,prl` | 2 |
| 960 | `feat/para/handoff.plan.toml` | `fault_after_caught.width_2` | `fvm,prl` | 2 |
| 961 | `feat/para/handoff.plan.toml` | `fault_after_caught.width_8` | `fvm,prl` | 2 |
| 962 | `feat/para/handoff.plan.toml` | `fault_slow_earliest` | `fvm,prl` | 2 |
| 963 | `feat/para/handoff.plan.toml` | `fault_slow_earliest.width_1` | `fvm,prl` | 2 |
| 964 | `feat/parse/rules.plan.toml` | `rules.values` | `nvm,fvm` | 2 |
| 965 | `feat/parse/rulings.plan.toml` | `rulings.count_until_by_while` | `nvm,fvm,jit,prl` | 4 |
| 966 | `feat/parse/rulings.plan.toml` | `rulings.dotdot_precedence` | `nvm,fvm,jit,prl` | 4 |
| 967 | `feat/parse/rulings.plan.toml` | `rulings.eager_and_or` | `nvm,fvm,jit,prl` | 4 |
| 968 | `feat/parse/rulings.plan.toml` | `rulings.import_rename` | `nvm,fvm,jit,prl` | 4 |
| 969 | `feat/parse/rulings.plan.toml` | `rulings.minus_by_precedence` | `nvm,fvm,jit,prl` | 4 |
| 970 | `feat/parse/rulings.plan.toml` | `rulings.not_by_precedence` | `nvm,fvm,jit,prl` | 4 |
| 971 | `feat/parse/rulings.plan.toml` | `rulings.power` | `nvm,fvm,jit,prl` | 4 |
| 972 | `feat/transforms/compositions.plan.toml` | `compositions.grad_vmap_f` | `nvm,fvm` | 2 |
| 973 | `feat/transforms/compositions.plan.toml` | `compositions.pullback_of_a_sum_of_squares` | `nvm,fvm` | 2 |
| 974 | `feat/transforms/compositions.plan.toml` | `compositions.pullback_read_at_a_cotangent` | `nvm,fvm` | 2 |
| 975 | `feat/transforms/compositions.plan.toml` | `compositions.vjp_single` | `nvm,fvm` | 2 |
| 976 | `feat/transforms/loop_gradient.plan.toml` | `loop_gradient.for_while` | `nvm,fvm` | 2 |
| 977 | `feat/transforms/loop_gradient.plan.toml` | `loop_gradient.recursion_mutual` | `nvm,fvm` | 2 |
| 978 | `feat/transforms/loop_gradient.plan.toml` | `loop_gradient.recursion_not_in_tail_position` | `nvm,fvm` | 2 |
| 979 | `feat/transforms/loop_gradient.plan.toml` | `loop_gradient.recursion_two_calls` | `nvm,fvm` | 2 |
| 980 | `feat/transforms/loop_gradient.plan.toml` | `loop_gradient.struct_weight` | `nvm,fvm` | 2 |
| 981 | `feat/transforms/loop_gradient.plan.toml` | `loop_gradient.tail_recursion_branch` | `nvm,fvm` | 2 |
| 982 | `feat/transforms/loop_gradient.plan.toml` | `loop_gradient.tail_recursion_scalar` | `nvm,fvm` | 2 |
| 983 | `feat/transforms/loop_gradient.plan.toml` | `loop_gradient.tail_recursion_tensor` | `nvm,fvm` | 2 |
| 984 | `feat/transforms/loop_gradient.plan.toml` | `loop_gradient.two_states` | `nvm,fvm` | 2 |
| 985 | `feat/transforms/loop_gradient.plan.toml` | `loop_gradient.two_tangent_states` | `nvm,fvm` | 2 |
| 986 | `feat/transforms/loop_gradient.plan.toml` | `loop_gradient.while_condition` | `nvm,fvm` | 2 |
| 987 | `feat/transforms/split.plan.toml` | `split_branch_arms` | `nvm,fvm` | 2 |
| 988 | `feat/transforms/split.plan.toml` | `split_branch_author` | `nvm,fvm` | 2 |
| 989 | `feat/transforms/split.plan.toml` | `split_branch_author_vjp` | `nvm,fvm,jit,prl` | 4 |
| 990 | `feat/transforms/split.plan.toml` | `split_call_one` | `nvm,fvm` | 2 |
| 991 | `feat/transforms/split.plan.toml` | `split_int_parameter_slot` | `nvm,fvm` | 2 |

## 五、一处实测对照（与四条后端读数的关系）

同一天在 `feat/modules` 上量到：只 fvm **1277** 条，`-Backends nvm,fvm,jit,prl` **1857** 条（+580）。

按本页的底账口径，这一族的 `test/plans/feat/modules/*.plan.toml` 有 **263** 条多后端 entry、**841** 个副本；若整层读全部后端，用例数应是从 1277 走到 `1277 − 263 + 841 = 1855`。**实测 1857，比底账多 2 条**——这 2 条我没有在底账里定位（可能是 entry 的 `backends` 列表里重复的名字被 runner 读成两份，或 sink 层另有展开），**不把它抹平**：这是本页三张表与那次读数之间唯一没对齐的地方，读数原文在 `lane/promote-reads-all-backends` 的交回里，定位需要在下一次读数时逐条比对用例名。

