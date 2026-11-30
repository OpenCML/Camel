# onnx-append-reverse

## 2026-11-30T15:44+08:00 立项（`lane-block-hash` 的证据链，我裁 (C′)）

`lane/mrf-width-reduction` 的 `b791979844 onnx: carry a collecting loop's reverse into a model` 让一条既有断言 `export_collect_reverse_refused_by_name` **在枝上变红**（基线 `40486930f6` 无枝时它是绿的：基线 4 条红 `resnetbn_train_step_export`/`pass_export_equals_export_model`/`ort_core_slice`/`export_loop_for` 里没有它）。裁定：**整笔摘下**（`reset` 到 `40486930f6` 只留 `4f6df52321` autodiff 宽度那笔进车），这笔活移到本事项。

### 刻画（三条可复核证据，`lane-block-hash` 交）

1. 断言要的三句话（`':op/idx_arr'`、"needs a constant index"、"only supported for an array of shapes (an int array)"）**只存在于消失的父枝**：`git grep -n 'needs a constant index' 7a4d69f373` → `src/stdlib/onnx/lowering.cpp:952-960`，原文
   `"'{}': reading an element of '{}' needs a constant index; an index the model input decides is only supported for an array of shapes (an int array)"`。
2. **整合侧有意删掉了它**：`git log -S 'needs a constant index' 85f7d0de21..origin/integration -- src/stdlib/onnx/lowering.cpp` → 唯一一笔 **`cca8341166 onnx: an array element read at a position the model computes is one Gather`**；删后实现（枝尖 `lowering.cpp:945-982`）注释写着"`t[i]` on a tensor of the model is the same node whether `i` is a number of the export or a value the model computes"，只在"没有元素类型 / 位置不是整数标量"时拒绝（`:962-973`）。
3. **还差一步、两棵树都没有**：`git grep '":tangent/' <tree> -- src/stdlib/onnx/lowering.cpp` → 父枝只有 `:tangent/scatter_slice_arr`，枝尖多一个 `:tangent/zeros_arr`；**`:tangent/last_arr` / `:tangent/init_arr`（`append` 的转置对）在任何一棵树里都没有 lowering** ⇒ 本枝读数是能力表通用串
   `operator ':tangent/last_arr' has no ONNX lowering at opset 17 but receives a value that depends on the model input`。

### 要做

① 给 `:tangent/init_arr` / `:tangent/last_arr` 各写一条 ONNX lowering；
② **设计问题（归决策者，车道不自行裁）**：是否重写回"模型决定的位置不可读"的拒绝（即撤回 `cca8341166` 的一半）——那与"为让测试绿而改语义"直接冲突，必须先有设计裁定；
③ 断言一字不改、不加 `known_fail`。
