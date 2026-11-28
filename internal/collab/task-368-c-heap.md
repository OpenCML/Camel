# C 堆清单：第 1 批里**不能**忠实迁到遍形式的条目（等 `onnx-run` 合入后按 in-program `model` 重写）

判据（lead 升格）：
> 遍形式（命令行上的 `onnx::export_model`）只能忠实迁 **单输入、无打印、case 独占**的程序；
> 靠例子定形状、靠返回值打印、讲算子形式本身的，**都不迁** —— 能保住题的才迁，保不住的等 `model`。

测得依据：`main` 一刀改成"程序的函数"、`f32[...]` 留在形参上时，遍拒绝
`'m_w1' of parameter 'm' of 'main' is declared 'f32[...]', …`（`TranslationRefused`）——
遍**没有例子**，形参的通配形状无从定下来，所以"参数即模型输入"的题只有 `model(fn, ex)`（仍收例子）能保住。

范围：`test/plans/feat/modules/onnx.plan.toml` 里**仍在用算子形式**（`envs = ["ONNX_OUT=…"]`）的
**45 条条目 / 38 个 case 文件**，全部属于本车道；另 6 个文件（`export_unsupported`、
`export_var_local`、`export_float_array`、`export_var_compound`、`export_ctrl_effect`、
`export_ctrl_effect_callee`）已由 `lane/onnx-run` 动过，不在本清单。

## 一、靠例子定形状：多参数 / 通配类型的程序（17 条 / 12 文件）
`export_train_step_adam`、`export_train_step_bn`、`export_train_step_branch`、
`export_train_step_branch_disjoint`、`export_train_step_branch_scalar`、
`export_train_step_branch_tensor`（+`.macro_simplify`、`.macro_opt_fold` 共 3 条）、
`export_train_step_conv`、`export_train_step_dynamic`、`export_train_step_dynamic_mean`、
`export_train_step_frozen`、`export_train_step_vjp`、`export_train_step`（+`.fuse`、
`.fuse_simplify`、`.fuse.fvm` 共 4 条）
**为什么必须等 `model`**：这些题的题目就是"step 的参数是模型的输入与输出"（io 断言逐名钉
`w1,b1,w2,b2,…,input1`；`export_gated_gru_step` 还明写 `weights must be inputs, not initializers`）。
`model(fn, ex)` 仍收例子 ⇒ 参数照旧是图的输入；遍形式只能把权重变成 initializer ⇒ **换题**。

## 二、程序打印它所观测到的（9 条 / 9 文件）
`export_branch`（`camel gate=…`）、`export_loop`、`export_slice_loop`、`export_loop_values_array`、
`export_loop_tuple_argument`、`export_loop_carried_array`、`export_loop_carried_array_field`、
`export_dynamic`（`exported supported={n}`）、`export_unclassified_attribute_refused`
**为什么必须等 `model`**：遍形式下 `main` 只被翻译、不被执行 ⇒ 那些打印与返回值观测消失；
而 `model` 是在**语言里**调用，程序照旧跑、照旧打印。

## 三、梯度 / 门控家族（5 条 / 5 文件）
`export_gated_gru_forward`、`export_gated_gru_step`、`export_grad_matmul_batched`、
`export_grad_matmul_vector`、`export_grad_mean`
理由同一：多参数 + 打印（`println` 逐值）。

## 四、讲算子形式本身（2 条 / 2 文件）
`export_import_order`（测 import 面：先 `import onnx` 再 `import tensor` 只有一份 tensor 模块）、
`export_refusal_is_visible`（测"算子返回的错误值不能被丢掉"）
**为什么必须等 `model`**：题就是算子形式的性质，迁走就把被测的东西迁没了。

## 五、一个程序里多次请求（4 条 / 3 文件）
`export_index_axis`（两次请求，两个文件）、`export_capability`（两次请求）、
`export_fused_linear` + `.nofuse`（同一 case 两条条目）
**为什么必须等 `model`**：遍形式一个通道写一个文件；要两个模型就是两次 `model`+`save`。

## 六、`ort_core_slice` 家族（3 条 / 3 文件）
`export_core_slice`、`export_core_slice_grad`、`export_slice_grad_stride`
（case 文件名为 `ort_core_slice.cml` / `ort_core_slice_grad.cml` / `ort_slice_grad_stride.cml`——
**同名文件也被 `ort_*` 阶段形式的条目借着**，`ort_core_slice.cml` 里就有 17 个 `export_model` 调用）
**为什么必须等 `model`**：这些 case 是 MODE 驱动的多模型导出，一边要被阶段形式借、一边要自证，
只能等 in-program 路线定了再拆。

## 七、不在此清单、也不迁的
`refusals/` 下"**请求本身不合法**"的 20 条（`bad_axis`/`bad_output`/`bad_path`/`bad_target`/
`no_out`/`two_calls`/`request_in_arm*`/`no_request` 等）：拒绝位置在**请求点**上，遍形式下请求
写在命令行、错误落不到源码位置 ⇒ 同样等 `model`（或随算子形式退役）。

## 已经迁完的（对照用，共 9 条）
`export_minimal`、`export_take`、`export_fold`、`export_member_read_by_name`、
`export_dynamic_recursion`、`export_with_after_norm`、`export_nontail_recursion`、
`export_tree_recursion`、`export_impure`（后 3 条是"节点翻不动"类拒绝）。
## 慢层红（不进晋级）：5 条"表外红"的定性
判词：**快层外 ⇒ 不影响晋级，只记缺陷**（"不在快层的红不是甲，但必须被记成'慢层的红'"）。

同一尖端 `94250f0eec` 上、跑 `test/plans/feat/modules -Tier fast`（2091 条）的读数：
`[SUMMARY] total: 2091, pass: 2055, fail: 28, skip: 4, known failures: 4` ——
下表 5 条**一条都没有 `[PASS]`/`[FAIL]`/`[SKIP]` 行**，即**未被选中**：它们不在快层里。

| 条目 | 计划里的 tier 原文 | 快层里的行 | 整计划跑（含慢层） |
|---|---|---|---|
| `resnetbn_train_step_export` | `tier = "slow"` | 无（未选中） | `[FAIL]` |
| `pass_export_equals_export_model` | `tier = "slow"` | 无（未选中） | `[FAIL]` |
| `export_loop_for` | `tier = "slow"` | 无（未选中） | `[FAIL]` |
| `ort_loop_loaded_weights` | `tier = "slow"` | 无（未选中） | `[FAIL]`（另带 `known_fail_owner`：loop 动态 trip count 的 shape 过 ONNX 导出） |
| `ort_core_slice` | `tier = "slow"` | 无（未选中） | `[FAIL]`（`ort core slice: 5 failing`，用例自身错误值纪律） |

对照：`export_core_slice`（不同条目，`tier` 无字段 ⇒ 默认 fast）在 promote 日志里是 `[PASS]`，
所以名字形近的那条不是这 5 条之一。
⇒ 这 5 条是**慢层的红**，不是晋级的甲；本车道只把它记成缺陷，不在 C7 的账上。