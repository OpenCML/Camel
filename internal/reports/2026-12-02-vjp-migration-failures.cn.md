# 把语料导到 `vjp` 库：机械改导入 + 五项检查的失败清单

> 读数枝 `verify/core-transforms-vjp @ a6c9c51903`（base `origin/integration @ d5f7d1788b`；枝已推 GitHub `origin/verify/core-transforms-vjp`，不合入）。
> 二进制：`out/latest/bin/camel`，`sha256=739242c2c5cd`，建于 `2026-12-02T12:09:20+08:00`；`src/` 未动，`-NoBuild` 合法（`[provenance] tip a6c9c51903 …`）。
> 构建机负载 21–28（1m），读数只做相对比较；本轮不读性能。

## 一、改了什么

- `test/cases` + `benchmarks` + `showcase` 里 `import { grad, with_grad, vjp } from autodiff` → `from vjp`：**403 个 `.cml`、405 条 import 行**，一笔提交 `a6c9c51903`（消息写明“机械改导入”）。
- 另有 1 个生成器模板同步改：`benchmarks/resnetbn/tools/gen_model_cml.py`（它写出的 `model.cml` 就是本枝迁移后的形状）。`test/cases/perf/*.py` 里的 `import {{ grad }} from autodiff` 是 Python 模板串，未改。
- **刻意保留 `from autodiff` 的 56 个 `.cml`**，分两组，都不在失败清单里：
  1. **49 个 engine↔library 对照用例**（`*_both_legs`、`with_grad_from_the_library`、`library_*` 等）：同名符号（`grad as engine_grad` 之类）同时来自两个模块，机械改会把“两条腿”并成同一条，断言变成库和库自己比。
  2. **7 个用旧 `has_aux:` 参数的文件**（下一节）。

## 二、`has_aux: bool` 旧重载：单独一张表（16 个调用点 / 7 个文件）

库 `src/stdlib/vjp.cml` 只有 `has_aux(f)`（`= with_grad 在 pair seed 上的组合`，答 `((value, aux), gradient)`），**没有** `grad(f, has_aux: true)` / `with_grad(f, has_aux: true)`。

| 文件 | 原来怎么写 | 库里的对应物 / 改成什么 | 本轮 |
|---|---|---|---|
| `test/cases/modules/autodiff/has_aux_engine.cml` | `grad(loss, has_aux: true)<3.0>()`；`with_grad(loss, has_aux: true)<3.0>()`；`frozen` 两条 | 精确映射：`with_grad(f, has_aux: true)` → `has_aux(f)`；`grad(f, has_aux: true)`（答 `(gradient, aux)`）→ `let w = has_aux(f)<…>(); let pair = (w.1, w.0.1)`（顺序相反，必须投影） | 未改（见下） |
| `test/cases/modules/autodiff/has_aux_library.cml` | `with_grad(loss, has_aux: true)<3.0>()`（engine 腿）＋ 库腿 `vjp` 手算 | 同左第 1 行；但该用例正是 engine 腿与 library 腿对照，改了就只剩一条腿 | 未改 |
| `test/cases/modules/autodiff/has_aux_library_composition.cml` | `with_grad(…, has_aux: true)` ×4（与 `has_aux(…)` 并排比） | `has_aux(f)`（4 处均可精确替换）—但对照关系随之消失 | 未改 |
| `test/cases/modules/autodiff/has_aux_refused_shapes.cml` | `grad(…, has_aux: true)` ×3，钉三条拒绝文本 | 库侧的拒绝文本完全不同（`has_aux` 不再是参数），要重钉期望 | 未改 |
| `test/cases/modules/autodiff/jax_has_aux.cml` | `grad(loss, has_aux: true)`、`with_grad(loss, …)`、`grad(report, …)` | 已试改：`has_aux(loss)<2.0>()` + `(whole.1, whole.0.1)`，输出 `(4.0, 6.0)` / `((4.0, 6.0), 4.0)` / `(4.0, 7)` 与原期望逐字相同 | **试改后撤回**：它属于 `feat/modules/jax_alignment`（不在本轮五个计划里），且 `test/plans/feat/parse/golden/ast_hashes.txt` 钉着它的 AST 哈希 |
| `test/cases/modules/autodiff/jax_names/has_aux_false.cml` | `grad(loss, has_aux: false)`（钉“必须为常数 true”的拒绝） | 库无此参数 ⇒ 拒绝原因与文本都变 | 未改 |
| `test/cases/modules/autodiff/jax_names/has_aux_plain.cml` | 只在注释里提到 `grad(f, has_aux: true)` | — | 未改 |

**为什么不机械替换**：`grad(f, has_aux: true)` 与库的 `has_aux(f)` 答案顺序相反（`(gradient, aux)` vs `((value, aux), gradient)`），替换必须改程序形状；三个拒绝用例钉的是旧重载的拒绝文本；五个用例本身在测 engine 腿或 engine 与 library 的对照。这些是“改语义”，超出“机械改导入”，留给决策者定映射。



## 四、失败清单

### 4.1 autodiff* 五个计划：145 条

归因口径：**缺规则** = 该算子在 `rulesets.jvp` 没有前向法则（`cause":"rule"`）；**缺形状** = 库的组合 `split(jvp(f))→transpose` 走不过该程序形状（细分为 调用 / 调用体 / 递归 / split 正向半边 / 循环）；**数值不一致** = 程序跑通但数字不符；**断言** = 行为变了、用例钉的文本/图结构/诊断名不符；**其他** = 基准脚本与 torch 比对等环境项。

#### 缺规则（13）

| 用例 | case 文件 | 失败原文首句 |
|---|---|---|
| tensor_grad_check.macro.nvm | test/cases/modules/autodiff/tensor_grad_check.cml | expected exit 0, got exit 1 |
| tensor_grad_check.simplified.nvm | test/cases/modules/autodiff/tensor_grad_check.cml | expected exit 0, got exit 1 |
| tensor_grad_check.macro.fvm | test/cases/modules/autodiff/tensor_grad_check.cml | expected exit 0, got exit 1 |
| tensor_grad_check.simplify.fvm | test/cases/modules/autodiff/tensor_grad_check.cml | expected exit 0, got exit 1 |
| tensor_grad_check.simplify.jit | test/cases/modules/autodiff/tensor_grad_check.cml | expected exit 0, got exit 1 |
| tensor_grad_check.macro.jit | test/cases/modules/autodiff/tensor_grad_check.cml | expected exit 0, got exit 1 |
| resnetbn_gradient_smooth_vs_torch64 | benchmarks/tools/grad_referee.py | expected exit 0, got exit 1 |
| resnetbn_gradient_relu_kinks_vs_torch64 | benchmarks/tools/grad_referee.py | expected exit 0, got exit 1 |
| discrete_zero.macro.nvm | test/cases/modules/autodiff/discrete_zero.cml | expected exit 0, got exit 1 |
| refuse_container_reshape | test/cases/modules/autodiff/refuse_container_reshape.cml | output does not contain 'cannot differentiate operator 'tensor:reshape'' |
| refuse_container_concat | test/cases/modules/autodiff/refuse_container_concat.cml | output does not contain 'cannot differentiate operator 'tensor:concat'' |
| gather_discrete_index_zero.runtime.nvm | test/cases/modules/autodiff/gather_discrete_index_zero.cml | expected exit 0, got exit 1 |
| gather_discrete_index_zero.macro.fvm | test/cases/modules/autodiff/gather_discrete_index_zero.cml | expected exit 0, got exit 1 |

#### 缺形状·调用（36）

| 用例 | case 文件 | 失败原文首句 |
|---|---|---|
| top_level_uses_the_rule.runtime.nvm | test/cases/modules/autodiff/top_level_uses_the_rule.cml | expected exit 0, got exit 1 |
| top_level_uses_the_rule.macro.nvm | test/cases/modules/autodiff/top_level_uses_the_rule.cml | expected exit 0, got exit 1 |
| second_order.nvm | test/cases/modules/autodiff/second_order.cml | expected exit 0, got exit 1 |
| second_order.simplified | test/cases/modules/autodiff/second_order.cml | expected exit 0, got exit 1 |
| second_order_nest.nvm | test/cases/modules/autodiff/second_order_nest.cml | expected exit 0, got exit 1 |
| second_order_nest.simplified | test/cases/modules/autodiff/second_order_nest.cml | expected exit 0, got exit 1 |
| second_order_refused_captured | test/cases/modules/autodiff/second_order_refused_captured.cml | output does not contain 'cannot differentiate through this call of a function value' |
| second_order_refused_vjp | test/cases/modules/autodiff/second_order_refused_vjp.cml | known_fail_owner (hold/vjpgrad) |
| second_order_refused_vjp_func | test/cases/modules/autodiff/second_order_refused_vjp.cml | output does not contain 'cannot differentiate through this call of a function value' |
| second_order.runtime.fvm | test/cases/modules/autodiff/second_order.cml | expected exit 0, got exit 1 |
| second_order.simplify.fvm | test/cases/modules/autodiff/second_order.cml | expected exit 0, got exit 1 |
| second_order.simplify.jit | test/cases/modules/autodiff/second_order.cml | expected exit 0, got exit 1 |
| second_order.runtime.jit | test/cases/modules/autodiff/second_order.cml | expected exit 0, got exit 1 |
| grad_closure.default | test/cases/modules/autodiff/grad_closure.cml | expected exit 0, got exit 1 |
| grad_closure.macro | test/cases/modules/autodiff/grad_closure.cml | expected exit 0, got exit 1 |
| grad_closure.macro.fvm | test/cases/modules/autodiff/grad_closure.cml | expected exit 0, got exit 1 |
| grad_closure.simplify.macro | test/cases/modules/autodiff/grad_closure.cml | expected exit 0, got exit 1 |
| grad_function_values.default | test/cases/modules/autodiff/grad_function_values.cml | expected exit 0, got exit 1 |
| grad_function_values.macro | test/cases/modules/autodiff/grad_function_values.cml | expected exit 0, got exit 1 |
| grad_function_values.macro.simplify | test/cases/modules/autodiff/grad_function_values.cml | expected exit 0, got exit 1 |
| grad_function_values.macro.fvm | test/cases/modules/autodiff/grad_function_values.cml | expected exit 0, got exit 1 |
| grad_function_values_effects.macro | test/cases/modules/autodiff/grad_function_values_effects.cml | expected exit 0, got exit 1 |
| grad_function_values_effects.macro.simplify | test/cases/modules/autodiff/grad_function_values_effects.cml | expected exit 0, got exit 1 |
| grad_function_values_effects.macro.fvm | test/cases/modules/autodiff/grad_function_values_effects.cml | expected exit 0, got exit 1 |
| grad_function_values_arms.default | test/cases/modules/autodiff/grad_function_values_arms.cml | expected exit 0, got exit 1 |
| grad_function_values_arms.macro | test/cases/modules/autodiff/grad_function_values_arms.cml | expected exit 0, got exit 1 |
| grad_function_values_arms.macro.simplify | test/cases/modules/autodiff/grad_function_values_arms.cml | expected exit 0, got exit 1 |
| grad_function_values_arms.macro.fvm | test/cases/modules/autodiff/grad_function_values_arms.cml | expected exit 0, got exit 1 |
| benchmark_gradients_vs_torch | benchmarks/train.py | expected exit 0, got exit 1 |
| refuse_gradient_element_type_rule | test/cases/modules/autodiff/refuse_gradient_element_type_rule.cml | output does not contain 'of type 'float[]'' |
| second_order_array_add.runtime.nvm | test/cases/modules/autodiff/second_order_array_add.cml | expected exit 0, got exit 1 |
| second_order_array_zeros.runtime.nvm | test/cases/modules/autodiff/second_order_array_zeros.cml | expected exit 0, got exit 1 |
| second_order_array_scatter.runtime.nvm | test/cases/modules/autodiff/second_order_array_scatter.cml | expected exit 0, got exit 1 |
| second_order_array_slice.runtime.nvm | test/cases/modules/autodiff/second_order_array_slice.cml | expected exit 0, got exit 1 |
| second_order_array_append_init_blocked | test/cases/modules/autodiff/second_order_array_append_init_blocked.cml | output does not contain 'no derivative rule for operator ':tangent/init_arr'' |
| loop_grad_closure_in_body.fvm | （plan 内联 / 无 case） | expected exit 0, got exit 1 |

#### 缺形状·调用体（8）

| 用例 | case 文件 | 失败原文首句 |
|---|---|---|
| grad_captured_var_written.macro.opt | test/cases/modules/autodiff/grad_captured_var_written.cml | expected exit 0, got exit 1 |
| grad_through_as.runtime.nvm | test/cases/modules/autodiff/grad_through_as.cml | expected exit 0, got exit 1 |
| grad_through_as.macro.nvm | test/cases/modules/autodiff/grad_through_as.cml | expected exit 0, got exit 1 |
| grad_through_as.simplified.nvm | test/cases/modules/autodiff/grad_through_as.cml | expected exit 0, got exit 1 |
| discrete_zero_refuse_map | test/cases/modules/autodiff/discrete_zero_refuse.cml | output does not contain 'is put into a Map or a Set 'Map<int, float>'' |
| array_take_grad.macro.fvm | test/cases/modules/autodiff/array_take_grad.cml | expected exit 0, got exit 1 |
| array_take_grad.runtime.nvm | test/cases/modules/autodiff/array_take_grad.cml | expected exit 0, got exit 1 |
| value_with.refused_named | test/cases/modules/autodiff/value_with_refusal.cml | output does not contain '' takes a differentiable value through its with parameter ' |

#### 缺形状·递归（20）

| 用例 | case 文件 | 失败原文首句 |
|---|---|---|
| control_flow_grad.runtime.nvm | test/cases/modules/autodiff/control_flow_grad.cml | expected exit 0, got exit 1 |
| control_flow_grad.macro.nvm | test/cases/modules/autodiff/control_flow_grad.cml | expected exit 0, got exit 1 |
| control_flow_grad.simplified.nvm | test/cases/modules/autodiff/control_flow_grad.cml | expected exit 0, got exit 1 |
| control_flow_grad.macro.fvm | test/cases/modules/autodiff/control_flow_grad.cml | expected exit 0, got exit 1 |
| control_flow_grad.macro.jit | test/cases/modules/autodiff/control_flow_grad.cml | expected exit 0, got exit 1 |
| control_flow_grad.runtime.fvm | test/cases/modules/autodiff/control_flow_grad.cml | expected exit 0, got exit 1 |
| control_flow_grad.simplify.fvm | test/cases/modules/autodiff/control_flow_grad.cml | expected exit 0, got exit 1 |
| control_flow_grad.simplify.jit | test/cases/modules/autodiff/control_flow_grad.cml | expected exit 0, got exit 1 |
| control_flow_grad.runtime.jit | test/cases/modules/autodiff/control_flow_grad.cml | expected exit 0, got exit 1 |
| control_flow_grad.inline.nvm | test/cases/modules/autodiff/control_flow_grad.cml | expected exit 0, got exit 1 |
| control_flow_grad.inline_macro.nvm | test/cases/modules/autodiff/control_flow_grad.cml | expected exit 0, got exit 1 |
| control_flow_grad.simplify_only.nvm | test/cases/modules/autodiff/control_flow_grad.cml | expected exit 0, got exit 1 |
| control_flow_grad.inline.fvm | test/cases/modules/autodiff/control_flow_grad.cml | expected exit 0, got exit 1 |
| grad_unexpanded_inline.reference | test/cases/modules/autodiff/grad_unexpanded_inline.cml | expected exit 0, got exit 1 |
| grad_unexpanded_inline.macro.nvm | test/cases/modules/autodiff/grad_unexpanded_inline.cml | expected exit 0, got exit 1 |
| grad_unexpanded_inline.inline.nvm | test/cases/modules/autodiff/grad_unexpanded_inline.cml | expected exit 0, got exit 1 |
| grad_unexpanded_inline.inline_small.nvm | test/cases/modules/autodiff/grad_unexpanded_inline.cml | expected exit 0, got exit 1 |
| grad_unexpanded_inline.macro_inline.nvm | test/cases/modules/autodiff/grad_unexpanded_inline.cml | expected exit 0, got exit 1 |
| grad_unexpanded_inline.simplify.fvm | test/cases/modules/autodiff/grad_unexpanded_inline.cml | expected exit 0, got exit 1 |
| grad_unexpanded_inline.opt.jit | test/cases/modules/autodiff/grad_unexpanded_inline.cml | expected exit 0, got exit 1 |

#### 缺形状·split 正向半边（9）

| 用例 | case 文件 | 失败原文首句 |
|---|---|---|
| grad_specialized_callee.specialize.nvm | test/cases/modules/autodiff/grad_specialized_callee.cml | expected exit 0, got exit 1 |
| grad_unexpanded_specialize.reference | test/cases/modules/autodiff/grad_unexpanded_specialize.cml | expected exit 0, got exit 1 |
| grad_unexpanded_specialize.macro_simplify.nvm | test/cases/modules/autodiff/grad_unexpanded_specialize.cml | expected exit 0, got exit 1 |
| loop_grad_struct_state.fvm | （plan 内联 / 无 case） | expected exit 0, got exit 1 |
| loop_grad_capture_active | test/cases/modules/autodiff/loop_grad_refuse_capture.cml | expected exit 0, got exit 1 |
| loop_grad_capture_active.macro | test/cases/modules/autodiff/loop_grad_refuse_capture.cml | expected exit 0, got exit 1 |
| grad_function_value_container.default | test/cases/modules/autodiff/grad_function_value_container.cml | verification exited 1 |
| grad_function_value_container.macro | test/cases/modules/autodiff/grad_function_value_container.cml | verification exited 1 |
| loop_grad_composite_read.fvm | （plan 内联 / 无 case） | expected exit 0, got exit 1 |

#### 缺形状·循环（1）

| 用例 | case 文件 | 失败原文首句 |
|---|---|---|
| loop_grad_nested.fvm | （plan 内联 / 无 case） | expected exit 0, got exit 1 |

#### 数值不一致（7）

| 用例 | case 文件 | 失败原文首句 |
|---|---|---|
| loop_grad_tensor_iterable.runtime.nvm | test/cases/modules/autodiff/loop_grad_tensor_iterable.cml | expected exit 0, got exit 1 |
| loop_grad_tensor_iterable.macro.fvm | test/cases/modules/autodiff/loop_grad_tensor_iterable.cml | expected exit 0, got exit 1 |
| loop_grad_tensor_iterable.macro.jit | test/cases/modules/autodiff/loop_grad_tensor_iterable.cml | expected exit 0, got exit 1 |
| grad_struct_all_discrete.fvm | （plan 内联 / 无 case） | expected exit 0, got exit 1 |
| grad_scalar_width.runtime.nvm | test/cases/modules/autodiff/grad_scalar_width.cml | expected exit 0, got exit 1 |
| grad_scalar_width.macro.fvm | test/cases/modules/autodiff/grad_scalar_width.cml | expected exit 0, got exit 1 |
| flat_element_pullback_reaches_every_element.fvm | （plan 内联 / 无 case） | expected exit 0, got exit 1 |

#### 验证脚本断言（34）

| 用例 | case 文件 | 失败原文首句 |
|---|---|---|
| autodiff.open_input.macro | test/cases/modules/autodiff/collapse_runtime.cml | verification exited 1 |
| autodiff.open_input.opt | test/cases/modules/autodiff/collapse_runtime.cml | verification exited 1 |
| autodiff.random_input.macro.graph | test/cases/modules/autodiff/collapse_random.cml | verification exited 1 |
| autodiff.random_input.opt.graph | test/cases/modules/autodiff/collapse_random.cml | verification exited 1 |
| autodiff.reshape_adjoint.is_shaped_like_its_input | test/cases/modules/autodiff/reshape_adjoint_shape.cml | verification exited 1 |
| branch_arm.hands_the_parameter.runtime.nvm | test/cases/modules/autodiff/branch_arm_hands_the_parameter_out.cml | expected exit 0, got exit 1 |
| branch_arm.hands_the_parameter.macro.nvm | test/cases/modules/autodiff/branch_arm_hands_the_parameter_out.cml | expected exit 0, got exit 1 |
| custom_rule.simplified.nvm | test/cases/modules/autodiff/custom_rule.cml | expected exit 0, got exit 1 |
| collapse.simplified.rgir | test/cases/modules/autodiff/collapse.cml | verification exited 1 |
| collapse.stats | test/cases/modules/autodiff/collapse.cml | verification exited 1 |
| tensor_grad_check.runtime.fvm | test/cases/modules/autodiff/tensor_grad_check.cml | expected exit 0, got exit 1 |
| custom_rule.simplify.fvm | test/cases/modules/autodiff/custom_rule.cml | expected exit 0, got exit 1 |
| custom_rule.simplify.jit | test/cases/modules/autodiff/custom_rule.cml | expected exit 0, got exit 1 |
| tensor_grad_check.runtime.jit | test/cases/modules/autodiff/tensor_grad_check.cml | expected exit 0, got exit 1 |
| grad_specialized_callee.specialize_fold.nvm | test/cases/modules/autodiff/grad_specialized_callee.cml | expected exit 0, got exit 1 |
| grad_specialized_callee.specialize_fold.fvm | test/cases/modules/autodiff/grad_specialized_callee.cml | expected exit 0, got exit 1 |
| grad_unexpanded_specialize.specialize_inline.nvm | test/cases/modules/autodiff/grad_unexpanded_specialize.cml | expected exit 0, got exit 1 |
| grad_unexpanded_specialize.opt.nvm | test/cases/modules/autodiff/grad_unexpanded_specialize.cml | expected exit 0, got exit 1 |
| grad_unexpanded_specialize.opt.fvm | test/cases/modules/autodiff/grad_unexpanded_specialize.cml | expected exit 0, got exit 1 |
| grad_unexpanded_specialize.simplify.jit | test/cases/modules/autodiff/grad_unexpanded_specialize.cml | expected exit 0, got exit 1 |
| loop_grad_literal_array.shape | test/cases/modules/autodiff/loop_grad_literal_array.cml | verification exited 1 |
| loop_grad_parameter_array.shape | test/cases/modules/autodiff/loop_grad_parameter_array.cml | verification exited 1 |
| grad_function_values_effects.default | test/cases/modules/autodiff/grad_function_values_effects.cml | expected exit 0, got exit 1 |
| grad_function_value_branch.default | test/cases/modules/autodiff/grad_function_value_branch.cml | expected exit 1, got exit 0 |
| grad_function_value_branch.macro | test/cases/modules/autodiff/grad_function_value_branch.cml | verification exited 1 |
| grad_function_value_static_branch.default | test/cases/modules/autodiff/grad_function_value_static_branch.cml | expected exit 1, got exit 0 |
| grad_function_value_static_branch.macro | test/cases/modules/autodiff/grad_function_value_static_branch.cml | verification exited 1 |
| grad_function_value_recursion.default | test/cases/modules/autodiff/grad_function_value_recursion.cml | verification exited 1 |
| grad_function_value_recursion.macro | test/cases/modules/autodiff/grad_function_value_recursion.cml | verification exited 1 |
| grad_function_value_passed.default | test/cases/modules/autodiff/grad_function_value_passed.cml | verification exited 1 |
| grad_function_value_passed.macro | test/cases/modules/autodiff/grad_function_value_passed.cml | verification exited 1 |
| vjp.cross_module.simplified.fvm | test/cases/modules/autodiff/vjp_cross_module.cml | expected exit 0, got exit 1 |
| loop_residual_grad.runtime.nvm | test/cases/modules/autodiff/loop_residual_grad.cml | expected exit 0, got exit 1 |
| loop_residual_grad.macro.nvm | test/cases/modules/autodiff/loop_residual_grad.cml | expected exit 0, got exit 1 |

#### 诊断文本不符（6）

| 用例 | case 文件 | 失败原文首句 |
|---|---|---|
| loop_grad_refuse_no_element_tangent | test/cases/modules/autodiff/loop_grad_refuse_no_element_tangent.cml | expected exit 1, got exit 0 |
| grad_refuse_no_with | test/cases/modules/autodiff/grad_refuse_no_with.cml | output does not contain 'SemanticDiag::NotDifferentiable' |
| grad_refuse_var | test/cases/modules/autodiff/grad_refuse_var.cml | output does not contain 'SemanticDiag::NotDifferentiable' |
| grad_refuse_tuple | test/cases/modules/autodiff/grad_refuse_tuple.cml | output does not contain 'SemanticDiag::NotDifferentiable' |
| grad_refuse_return | test/cases/modules/autodiff/grad_refuse_return.cml | output does not contain 'SemanticDiag::NotDifferentiable' |
| value_with.reduce_initial | test/cases/modules/autodiff/value_with_reduce.cml | expected exit 1, got exit 0 |

#### 编译器内部错误（5）

| 用例 | case 文件 | 失败原文首句 |
|---|---|---|
| loop_grad_refuse_slice_iterable.runtime.nvm | test/cases/modules/autodiff/loop_grad_refuse_slice_iterable.cml | output does not contain 'a 'loop' iterates over an array of type '' |
| grad_refuse_string | test/cases/modules/autodiff/grad_refuse_string.cml | output does not contain 'SemanticDiag::NotDifferentiable' |
| grad_refuse_function | test/cases/modules/autodiff/grad_refuse_function.cml | output does not contain 'SemanticDiag::NotDifferentiable' |
| grad_refuse_struct | test/cases/modules/autodiff/grad_refuse_struct.cml | output does not contain 'SemanticDiag::NotDifferentiable' |
| discrete_zero.fvm | （plan 内联 / 无 case） | expected exit 0, got exit 1 |

#### 其他（基准/环境）（6）

| 用例 | case 文件 | 失败原文首句 |
|---|---|---|
| pb_statics_gc.runtime.nvm | test/cases/modules/autodiff/pb_statics_gc.cml | expected exit 0, got exit 1 |
| pb_statics_gc.runtime.fvm | test/cases/modules/autodiff/pb_statics_gc.cml | expected exit 0, got exit 1 |
| grad_function_values.reference | test/cases/modules/autodiff/grad_function_values_reference.py | expected exit 0, got exit 1 |
| resnet_gradient_smooth_vs_torch64 | benchmarks/tools/grad_referee.py | expected exit 0, got exit 1 |
| resnet_gradient_relu_kinks_vs_torch64 | benchmarks/tools/grad_referee.py | expected exit 0, got exit 1 |
| loop_residual_grad.tape | test/cases/modules/autodiff/loop_residual_grad.cml | expected exit 0, got exit 1 |

### 4.2 feat/trans：2 条

| 用例 | case 文件 | 失败原文首句 | 归因 |
|---|---|---|---|
| failed_no_rule.error | test/cases/trans/macro/failed_no_rule.cml | verification: error missing: READING_REFUSAL {"transform":"jvp","function":"f__first_with_as_param","cause":"rule","uri":"math:sin_d"}；stderr 给的是 `vjp::grad<…> could not be evaluated by std::macro`，用例钉的 `RuntimeDiag::MacroEvaluationFailed` 没出现 | 诊断文本不符（拒绝从“宏展开失败”变成库的“无前向法则”） |
| grad_wrapper_graph | test/cases/trans/macro/grad_wrapper_graph.cml | verification: the gradient wrapper is a macro graph: GRAPH_STATS {"graphs":149,…}；程序输出 5.0 正确 | 结构断言（图数 149：库的组合把 rulesets 的图带进 wrapper） |


## 五、归因计数（一页看）

| 主类 | 计数 | 细分 |
|---|---|---|
| 缺规则 | 13 | 全部 `READING_REFUSAL … "cause":"rule"`；主要 `nn:*`、`math:sin_d`、`where` 等 |
| 缺形状 | 74 | 调用 36 / 递归 20 / split 正向半边 9 / 调用体 8 / 循环 1 |
| 数值不一致 | 7 | 程序跑通、数字不符（含 `grad_scalar_width`、`custom_rule`） |
| 断言不符 | 45 | 验证脚本 34 / 诊断文本 6 / 编译器内部错误 5（`trans` 另有 2 条，见 4.2） |
| 其他（基准/环境） | 6 | `grad_referee.py` 的 torch 比对 4 条、`pb_statics_gc` 2 条 |
| **合计** | **145（+2）** | autodiff* 五个计划 479 次执行、pass 191；trans 124 次执行、pass 122，两处合计 **147** |

## 六、判断（给决策者）

1. **这 147 条红全部落在被改导入的用例上**：145 条里能对上 case 文件的 138 条**没有一条**仍 `import … from autodiff`（逐条核对，0 条），其余 7 条无 `case` 字段（多后端别名）；保留 `from autodiff` 的 56 个文件（49 对照 + 7 has_aux）**一条没红**。所以红的来源是“换了库”，不是“改坏了导入”。
2. **主力是库的组合比引擎窄**：缺规则 13 + 缺形状 74 = 87 条，全是 `READING_REFUSAL`（`jvp`/`split`/`transpose` 在库的组合里拒绝）。这与今天另一件（`D-1202-062` 的 `transpose … cause=parameter-value-not-promised`）是同一条边界：引擎能建的形状，库的 `split(jvp(f))`→`transpose` 组合还建不出来。
3. **45 条“断言不符”不是新缺陷，是读数被换了皮**：拒绝现在由库给出（`Invalid call to jvp`、`READING_REFUSAL`），不再是引擎的 `SemanticDiag::NotDifferentiable` / `MacroEvaluationFailed`；`GRAPH_STATS graphs` 从 1 变 149（库组合把 ruleset 的图带进来）。这些要迁移必须重钉期望文本/图数——那是改基线，不该由这条验证枝做。
4. **值不值得迁**：13 条缺规则最便宜（往 `rulesets.jvp` 补法则）；74 条缺形状是主工程量（引擎里已有对应规则，属移植）；45+2 条断言类需要决策者批准重钉；7 条数值与 6 条环境另计。

## 七、未核与边界

- **没在 `origin/integration` 上跑同样五个计划做对照**：换 commit 构建被禁止（增量构建会栽在 `find_package(fmt)`），所以“新红”靠构造判断（第 6 节第 1 条），不是对照读数。仓库里也没有覆盖这些 `all` 层用例的现成红表（`internal/collab/references/baseline-reds.md` 的基线是 fast 层 4 条）。
- **前三条工具的 headline 数字没抓到**：runner 不打印 PASS 用例的 stdout（我试了两次：`--quiet` 直接传给 node 会被当成 node 选项；包装脚本的 stdout 也没留下）。三条都是 **exit 0**，但计数**未核**。
- **`feat/modules/jax_alignment`、`feat/parse` 未跑**：我一度把 `jax_has_aux.cml` 改成库的 `has_aux(f)`（输出逐字相同），但它属 `jax_alignment`（不在派工单的五个计划里）且 `test/plans/feat/parse/golden/ast_hashes.txt` 钉着它的 AST 哈希，所以**撤回**，该文件与本枝外一致。
- 边界：没改 `src/stdlib`、没改用例期望值、没进 `internal/work/`、没推没合；读数页不进枝（本文件在 `D:\Temp\`，枝上只有那一笔提交 + 未跟踪的 `probe-core-vjp/`）。


