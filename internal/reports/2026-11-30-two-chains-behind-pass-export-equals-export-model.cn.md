# 两条链：`pass_export_equals_export_model` 的 known_fail 为何"变心"

- 日期：2026-11-30
- 范围：`test/plans/feat/modules/onnx.plan.toml`（`pass_export_equals_export_model` 的已知失败标记）、`test/cases/modules/onnx/export_branch.cml`（本页只读，未改）、`test/cases/modules/onnx/pass_export.py`（该条目的程序表与门）
- 结论一句话：**标记没有变心，是被一条更早的失败挡住了。** 现在这条用例红在**树自己的原因**上：`export_branch.cml` 的 `main` 里写了不纯算子 `onnx:save`，而这条条目用的门是**整程序**翻译 `std::macro std::opt onnx::export_model`，于是它在程序表第 3 项就被 `TranslationRefused` 拒掉，永远走不到第 7 项（标记所指的宿主 `ConvTranspose` 缺内核）那一步。
- 判定状态：**取证完成**（标记原句在今天的尖上**仍然复现**）；**修法未动**（`known_fail` 与用例都没有改）。

## 1 症状

被 `lane-parked-rebase` 报成 `expected exit 0, got exit 1`，而条目的

```
known_fail_msg = "Could not find an implementation for ConvTranspose"
```

匹配不上任何实际输出 —— runner 于是报

```
known failure changed its mind: expected "<known_fail_msg>", got "<实际首行>"
```

（`test/tools/run-tests.mjs`，`known failure changed its mind` 一行。）

"标记与现状不符"本身就是读数：要么标记陈旧，要么这条用例现在因为别的原因失败。**本页的结论是后者。**

## 2 读数

### 2.1 单跑该条目（`origin/integration = c7c40e7eac`）

为该条目临时放了一个只含它的计划文件（跑完即删，`status` 回到 0）：

```
[FAIL] probe.onnx_export_equiv.pass_export_equals_export_model 1.99 s
[INFO] expected exit 0, got exit 1
[INFO] stdout does not contain 'onnx::export_model equiv: PASS'
[SUMMARY] total: 1, pass: 0, fail: 1
```

### 2.2 现在失败在哪（stderr 全文）

```
export_branch.cml: pipeline failed:

(export_branch)test/cases/modules/onnx/export_branch.cml:26:16: [Error]: Translation pass
'onnx::export_model' refused the graph: impure operator 'onnx:save' cannot be exported
(the program is translated as a whole: its parameters are the model's inputs, its result the
outputs; a program that does more than compute exports one of its functions with
onnx.export_model instead). A translation pass only translates the graph the preceding passes
left. Run the passes named in the message before it, or remove the construct it cannot express.
(name=RuntimeDiag::TranslationRefused, code=0x0400000B)
```

同一次运行的 stdout 证明它是**顺序跑、死在第三个程序**：`export_fold.cml` 与 `export_train_step.cml` 两段全是 `onnx.checker full_check ok` 与 `array_equal True`，之后没有任何 `onnx::export_model equiv: PASS`。

拒绝点落在树里：`src/stdlib/onnx/exporter.cpp`（可达性判定处，报文 `impure operator '{}' cannot be exported`）。**与宿主无关：这一步连模型文件都没写出来。**

### 2.3 标记原句与写入时间

```
commit 46fb704e46  2026-11-29 15:06:49
plan: name the two host kernel gaps behind pass_export_equals_export_model

known_fail_owner = "the host's onnxruntime (its CPU execution provider's kernel table: no tree change adds a kernel)"
known_fail_reason = "`NOT_IMPLEMENTED: Could not find an implementation for ConvTranspose(11)` from the ONNX Runtime this entry opens the exported models on"
known_fail_msg = "Could not find an implementation for ConvTranspose"
known_fail_ends_when = { prints = "onnx::export_model equiv: PASS" }
```

标记的注释本身写着"pin 到第一个 kernel，ConvTranspose 到了就变 MaxUnpool、pin 失配就红" —— 它没料到 pin 会因为**别的**原因先失配。

### 2.4 变心从哪来（时间与祖孙关系都查过）

```
7766327e48  2026-11-29 23:12:06
tests(onnx): two call sites now write their model through save -- and write the same bytes they wrote before

46fb704e46 是 7766327e48 的祖先   （git merge-base --is-ancestor 返回真）
```

那次提交对 `test/cases/modules/onnx/export_branch.cml` 的改动：

```
-import { export_model } from onnx
+import { model, save } from onnx
-    return match export_model<out: get_env('ONNX_OUT') ?? ''>(func (t: f32[...]) => f32[...] {
+    return match model(func (t: f32[...]) => f32[...] {
         gate(t)
-    }, x) {
+    }, x)->save<out: get_env('ONNX_OUT') ?? ''> {
```

⇒ 标记写完**八小时后**，`export_branch.cml`（`pass_export.py` 的 `PROGRAMS` 第 3 项）被改成把 `save`（不纯算子）写进 `main`；而这条条目 `equiv` 用的正是**整程序**门，于是它在第 3 项就被翻译拒绝，永远到不了第 7 项 `export_train_step_bn.cml`。

### 2.5 标记所指的宿主缺口，在今天这个尖上**仍然成立**

单独验过（不是照抄标记）：用 pass 门导出 `export_train_step_bn.cml`

```
camel test/cases/modules/onnx/export_train_step_bn.cml std::macro std::opt \
      onnx::export_model out=/tmp/kfprobe/bn.onnx std::nop
onnx::export_model: wrote /tmp/kfprobe/bn.onnx        （10 668 字节）
```

再用宿主的 ONNX Runtime 打开它：

```
checker ok; ops: [..., 'Conv', 'ConvTranspose', ...]
SESSION FAILED: NotImplemented [ONNXRuntimeError] : 9 : NOT_IMPLEMENTED :
  Could not find an implementation for ConvTranspose(11) node with name 'n_ConvTranspose'
```

⇒ `known_fail_msg` 那句话**今天依然为真**，只是**排在链 B 后面**。

## 3 两条链

```
链 B（现在先发生，树的原因）
  export_branch.cml#26  main 里 model(...)->save<out: ...>   ← 不纯算子进入程序
      → 整程序 pass onnx::export_model 拒绝
        TranslationRefused(0x0400000B) @ export_branch.cml:26:16
      → python 脚本 exit 1 → 用例 exit 1，stdout 无 "onnx::export_model equiv: PASS"
      → known_fail_msg 匹配不上 → runner 报 "changed its mind"（红）

链 A（标记写的，宿主的原因）
  若链 B 不存在 → 程序表走到 export_train_step_bn.cml（#7）
      → pass 门导出成功
      → 宿主 ORT 建会话 NOT_IMPLEMENTED: ConvTranspose(11) → 同样 exit≠0
```

**谁在前谁在后**：链 B 在前（第 3 项），链 A 在后（第 7 项）。链 B 一存在，链 A 就再也量不到 —— 这正是"标记看起来变心"的全部原因。

## 4 判词

**先修用例那条腿，不要改标记。**

- 让 `export_branch.cml` 在 `equiv` 的程序表里恢复成"可整程序导出"的形状，或按同文件 `SAVED_DOORS` 的做法把它交给伴随 case 走 operator 门；修好后这条条目会自己回落到链 A，标记重新对得上。
- 把 `known_fail_msg` 改成 `impure operator ...` 等于**把树的问题记成宿主的**，不可取。
- 这条腿属于导出车（`lane-enter-shape`）的范围。

## 5 本页没做的事（边界）

- 没有改 `known_fail` 的任何字段，没有改 `test/plans/feat/modules/onnx.plan.toml`，没有改 `export_branch.cml`。
- 临时单跑计划文件跑完即删；`git status` 0 行。
- 宿主上的探针文件写在 `/tmp/kfprobe/`，不在仓库里。

## 6 复现

```
# 单跑这条条目（在其计划文件里只留这一条，或按名字选中）：
node scripts/test.js test/plans/feat/modules/onnx.plan.toml --jobs 1
#   期望看到：[FAIL] pass_export_equals_export_model，stderr 里是 TranslationRefused 与第 26 行

# 单独复验链 A（宿主缺口）：
camel test/cases/modules/onnx/export_train_step_bn.cml std::macro std::opt \
      onnx::export_model out=<某个可写路径> std::nop
python -c "import onnxruntime as ort; ort.InferenceSession('<那个路径>', providers=['CPUExecutionProvider'])"
#   期望：NotImplemented ... Could not find an implementation for ConvTranspose(11)
```