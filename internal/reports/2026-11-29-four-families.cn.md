# 剩余面四条（`si_as_fails`、`compositions`、`drop_print`、`rename` 取证项）

**性质**：只读读数，未改 `src/`、未改 plan；探针计划已删。

## 1. `si_as_fails` 一族（4 条）：转换失败没有被诊断

- **plan**：`test/plans/feat/modules/tensor/shape_inference.plan.toml:274`（`si_as_fails`）、`:285`（`_fvm`）、`:296`（`_jit`）、`:307`（`_prl`）；
  `args = ["${case}"]`（另两个是 `${case} std::fvm` 等），`expect_exit = 1`、
  `expect_output_contains = ["ran", "conversion to 'f32[4]' failed: the array has shape [6]", "as_fails.cml:8:15"]`。
- **实得（探针原文，两个后端一样）**：
  ```
  [stdout] ran
  ```
  只有 `ran` 一行——**转换处既没有那条句子，也没有位置，且 exit 不是 1**（否则会先报 exit）。
- **判类**：**缺功能**（缺一条具名诊断）。期望的三段（类型 `f32[4]`、实有形状 `[6]`、位置 `8:15`）一项都没有，
  而程序**跑过了**转换 ⇒ 不是记录红、不是量具、不是坏门。
- **`file:line`**：期望句在 `shape_inference.plan.toml:280`；现有最接近的诊断句在
  `src/kernel/core/type/base.cpp:348`（数组转换的句子在那里拼），**但它是"转换"的句子，不是"失败"的诊断**——
  差的正是"这条转换失败时要发一条具名诊断、并在 `as_fails.cml:8:15` 处定位"。
- **在 develop 上也成立吗**：**未量**。
- **会不会自己消失**：**不会**——要有人给转换失败加诊断。

## 2. `compositions` 那 4 条：判"缺功能 + 一处用例期望错"，**错的那一句是这句**

- **那条例望错的**：`test/cases/compile/transforms/grad_vjp_g_zero.cml:19-24` 附近写的是
  **四个零**（`0.0 0.0 0.0 0.0`）作为二阶导的答案，而**可达的答案是 `2.0 2.0 2.0 2.0`**
  （二阶导在 `x=1` 处的值是 2，不是 0）。**这一句要改**，其余三条（`grad_vmap_f.nvm/.fvm`）是**缺规则**。
- **plan 的依据**：`test/plans/feat/compile/autodiff.plan.toml:472-482` 是这四条的条目；
  `:451` / `:462` / `:479` 是 `expect_exit = 1` + `kind = "negative"` 的**另一组**，**不可与这四条混读**。
- **判类**：**缺功能（+ 一处用例期望错）**——`grad_vmap_f` 缺规则（sites `src/stdlib/autodiff/pullback.cpp`、`modules/transforms/vmap.cpp#liftConstant`），
  `grad_vjp_g_zero` 缺规则**且**用例期望写成四个零。按 `docs/design-principles.cn.md:731`，**拒绝是对的**，所以不是边界。
- **在 develop 上也成立吗**：**未量**。
- **会不会自己消失**：**不会**——一条要补规则，一条要改用例期望。

## 3. `drop_print` 那 4 条：`graph.erase` 的锚点规则

- **plan**：`test/plans/feat/examples.plan.toml:292`（`examples.case_study.drop_print`）、`args = ["${case}", "edits::drop_print", "${backend}"]`、
  `golden = "golden/examples/case_study_drop_print.txt"`。
- **实得（探针原文）**：`[stdout] (empty)` —— **0 字符**。而该 pass 的说明（同文件 `:268`）是
  `edits::drop_print  Erases every printing call. ACCEPTED: the commit takes the graph (exit 0) and …`
- **判类**：**缺功能（`edits::drop_print` 未把 graph 交出去/输出为空）**——不是记录红：空输出与 golden 不是"差几个字符"，
  是**一条都没打**；也不是量具（49 ms）。
- **`file:line`**：`test/plans/feat/examples.plan.toml:292`（与 `:268` 的语义说明）。
- **在 develop 上也成立吗**：**未量**。
- **会不会自己消失**：**不会**。

## 4. `rename_identity` 的 `message` 正文：**取证项保留**

`identity.mjs:44` 是 `throw new Error(message)`，**不是消息文本**；下一层取证要**完整的 `verification output`**
（现在只截到文件路径那一行），那里才是调用处传入的 message 正文。**本页不猜正文。**

## 小结

| # | 红 | 判类 | 会不会自己消失 |
|---|---|---|---|
| 1 | `si_as_fails`×4 | 缺功能（缺具名诊断） | **不会** |
| 2 | `compositions`×4 | 缺功能 + 一处用例期望错 | **不会** |
| 3 | `drop_print`×4 | 缺功能（输出为空） | **不会** |
| 4 | `rename_identity` message | 取证项（下一层） | — |