# C7 格 5：两层 MLP 先 `model` 再 `run`，与形状不符的负例（读数）

**读数属于尖，不属于意图。** 本页每条都带尖、带命令、带分母；凡是"那五个数"的量，都是用例 stdout 的机器原文。

## 尖与树

- **读数尖**：`lane/load-class-classifier @ b5e57cf91e`
  `[provenance] tip b5e57cf91eb712fb717e6fde497797f57fe3c1df | binary built 2026-11-30T04:14:43+08:00 | tree /home/zjwei/camel-work/misc | tier fast | jobs 8`
- **命令**（构建机，经 `internal/tools/camel-remote.ps1`）：
  `camel-remote.ps1 -Path D:\Projects\Camel-wt\misc -Plan test/plans/feat/modules/onnx.plan.toml -Jobs 8`
  同一计划在 `03:47` / `03:57` / `04:14` 各跑了一次，三次都是 `154/148/3` 且两例 PASS；本页的五数取自 `04:14` 那次（run `20261130_041435_57992_z7ko`），用例 stdout 由
  `-FetchFile pass/modules.onnx/model_run_mlp/stdout.txt -FromThisRun` 拉回 —— 日志目录用的是**计划的 `id`（`modules.onnx`，`onnx.plan.toml:1`）**，不是 `[PLAN]` 行里那个 `feat.modules.onnx`。
- **与 integration 同一份**：`git diff b5e57cf91e origin/integration -- src/stdlib/onnx test/plans/feat/modules/onnx.plan.toml test/cases/modules/onnx` 在 `103b1af265`、`16983cd4dc`、`887ea7f867` 三次复核都是**空** ⇒ 本页读数对这三个尖都成立。

## ① 正例：`model` 再 `run`，与直接调用相对 1e-5 内（`model_run_mlp`）

`[PASS] model_run_mlp 425.24 ms`（条目 `test/plans/feat/modules/onnx.plan.toml:3231`，用例 `test/cases/modules/onnx/model_run_mlp.cml`）。

**用例 stdout 原文（43 B，机器读数）**：

```text
-1.65
-1.65
-1.65
0.0
0.0
readings printed
```

五个数依次是 **direct、run、again、|run−direct|、|again−run|**（程序按此序打印，`onnx.plan.toml:3242-3244` 按序读回）。

**分母与口径（verify_script 原文照抄，`onnx.plan.toml:3247-3250`）**：

```js
const scale = Math.max(1, Math.abs(direct))
const relative = Math.abs(runMinusDirect) / scale
assert(relative <= 1e-5, `the run and the direct call differ by ${relative} relative, which is over 1e-5`)
assert(againMinusRun === 0, `two runs of the same model differ by ${againMinusRun}`)
```

⇒ 分母是 **`max(1, |直接调用的输出|)`**，不是逐元素相对误差取最大；`|direct| < 1` 时分母取 1（绝对差口径）。判据 `relative ≤ 1e-5`，另加"同一模型的两次 `run` 逐位相等"。
代入本次五数：`relative = 0.0 / 1.65 = 0.0 ≤ 1e-5` ✓，`againMinusRun = 0.0 === 0` ✓。

## ② 负例：形状不符必须返回错误值（`model_run_wrong_shape`）

`[PASS] model_run_wrong_shape 270.26 ms`（条目 `onnx.plan.toml:3257`，用例 `test/cases/modules/onnx/model_run_wrong_shape.cml`）。

- **判据原文**（`onnx.plan.toml:3266`）：`expect_stdout_contains = ["model input 'input' is f32[1,2], the argument is f32[2]"]`，配 `expect_exit = 0`；`:3264-3265` 的注释写明"钉的是这条消息，不是任意错误"（例如运行时就绪但库缺失的那种错误，过不了这一行）。
- **程序形状**（`model_run_wrong_shape.cml:15-25`）：模型取 `f32[1,2]`，喂 `f32[2]`；`bad->run<model: m>` 落 `case error e =>`，打印该诊断后返回 `'refused as a value'`。
- **"不是静默给数"这件事有断言背书**：若它静默给数，`run` 返回的就不是错误值，程序会走 `case v => 'the wrong shape ran'`，那句 `expect_stdout_contains` 不可能出现 ⇒ 这一行 PASS 本身就证明它给的是错误值。

## ③ 同跑汇总与红

`[SUMMARY] total: 154, pass: 148, fail: 3, known failures: 3`、`RUN_EXIT=1`、`[TREE] clean: … 0 before, 0 after, 988 directories watched`、`[load] 52.7 → 65.04 (1m)`（host 忙，**本格无计时断言**）。

三条红逐名：

| 条目 | 读法 |
|---|---|
| `resnetbn_train_step_export` | `267.15 s cpu of 199.00 s budget`；另两次是 `263.25 s cpu of 199.00 s budget`（load 40）与 `timed out on the first pass, failed again on re-run`（load 68.52）⇒ 按**预算/超时**侧记，不当数值红 |
| `ort_core_slice` | 与旧页同名 |
| `export_loop_for` | 与旧页同名 |

三条与 `lane/onnx-positives @ 6c5b3ba46a` 那页里记录的三条**同名 ⇒ 0 新红**。

## ④ ORT 库

两例都真跑了、不是 SKIP（`skip_unless` 查 `$CAMEL_HOME/lib/*onnxruntime*`，`onnx.plan.toml:3236` / `:3262`）⇒ 库在，**没有 `F=` 行、没有缺库行**。

## ⑤ 另一支枝

`lane/onnx-run-squashed` **不存在**（本地、`refs/heads`、`origin/` 三处 `rev-parse --verify --quiet` 都查过）。替代两条：`lane/onnx-positives @ 6c5b3ba46a`（ahead 3 / behind 293）、`lane/export-model-one-road @ a226622e2e`（ahead 6 / behind 282，`src/stdlib/onnx/passes/export.cpp` **+21/−588**）。

## 一句

**C7 的读数只认两条：1e-5 内的误差、形状不符必须报错。** 本页两条都取到，且都是机器原文（43 B 的五个数 + 一条诊断原文）。