# 红表剩余面：四条（一批）

**性质**：只读定性，未改 `src/`、未改 plan。**读数为 `26959749c4` 整层（run `20261129_083708_71748_hzn5`）**。
"在 develop 上也成立吗"逐条作答；本轮**不跑新读数**（分支闸破线），需要量的写成"下一层取证"。

## 1. `compile.diag_json.passes_never_run_json`

- **plan**：`test/plans/feat/compile/diag_json.plan.toml:370`，`kind = "behavior"`、`args = ["--diag-format", "json", "${case}", "std::rgir", "std::nvm"]`、`expect_exit = 0`，`verify_script` 第一句 `assert(input.stdout.startsWith('digraph GraphIR'), 'stdout is the graph dump')`。
- **期望**：JSON 诊断 + 图 dump，验证脚本逐条断言。
- **实得**：`"verification exited 1"`、`"verification output: Error: the program is not executed\n    at assert (file:///tmp/camel-test-verify-…/verify-inline.mjs:6:27)"`。
- **判类**：**真缺陷**——`args` 里最后一个是 `std::nvm`（会执行程序），而判据器看到的是"程序未执行" ⇒ 同一轮里**诊断 JSON 的"是否执行"与事实不符**。不是量具（其它断言都过了），也不是记录红（没有 pin 波动）。
- **`file:line`**：`test/plans/feat/compile/diag_json.plan.toml:370`（plan 与它内嵌的 `verify_script`）。
- **在 develop 上也成立吗**：**未量**。下一层取证：跑同一条 plan，把 `--diag-format json` 的 stderr 原文取出来看"执行"字段由谁写（`src/compile` 的诊断汇报处），再对照 `std::nvm` 是否真的执行。

## 2. `probe.editview.sec2_log`

- **plan**：`test/plans/feat/probe/editview.plan.toml:137`，`args = ["check", "${case}"]`、`expect_exit = 0`；用例 `test/cases/probe/editview/sec2_log.cml:6`：
  `let w = inline(out, func (y: float) sync { println(...); y }, out)` —— 设计文档 section 2 example 2 的逐字抄写。
- **实得**：`sec2_log.cml:6:23: [Error]: No matching function found for argument types: <> (name=SemanticDiag::NoMatchingFunction)`，`expected exit 0, got exit 1`。
- **判类**：**真缺陷**（重载解析把一次三参数的 `inline(...)` 报成"实参类型 `<>`"——空实参列表与源码不符），**不是记录红**：期望只是 exit 0，没有 pin；**也不是坏门**：用例与判据器都正常，是产品给了错诊断。
- **`file:line`**：`test/plans/feat/probe/editview.plan.toml:137`（plan）+ `sec2_log.cml:6`（报错位置，已由诊断给出）。
- **在 develop 上也成立吗**：**未量**。下一层取证：这条用例的 `inline` 调用是否落在设计文档已实现的范围内（`docs/design/graph-editing/README.cn.md` 第 2 节 example 2），若该函数族尚未实现 ⇒ 改判**缺功能**；实现状态要读文档与 `src/stdlib` 才知道。

## 3. `modules.onnx.as_refusal.constant_fails.pass`

- **plan**：`test/plans/feat/modules/onnx.plan.toml:2720`，`kind = "negative"`、`args = ["${case}", "std::macro", "std::opt", "onnx::export_model", "std::nop"]`、`expect_exit = 1`、`expect_diagnostic_name = "RuntimeDiag::TranslationRefused"`、`expect_diagnostic_code = "0x0400000B"`。
- **实得**：`expected diagnostic RuntimeDiag::TranslationRefused, 0x0400000B, line 15, column 13`；而实际 `diagnostics` 是 **[`ConstantExpressionFaults`, `TranslationRefused`]** —— 期望的那条**在**，只是**排在第二条**。
- **判类**：**记录红（pin 未跟新 Warn）**——多出来的第一条 `ConstantExpressionFaults` 是新的"常量表达式会失败、不折叠"警告（与那 60 条 `faults_optimized` 同一条 Warn）；判据器取第一条诊断比对，于是"期望的诊断"没中。**不是真缺陷**：诊断本身按设计发出（`.operator` 那条同理，期望 `UnhandledError 0x04000051`）。
- **`file:line`**：`test/plans/feat/modules/onnx.plan.toml:2720` 与 `:2790`（`.operator`，同 plan）。
- **在 develop 上也成立吗**：**成立的概率高**——这条新 Warn 与 `f4afd6a2ff` 重钉的那 60 条同源，属于"换了 pin 就消失"的一类；仍需一次 develop 读数确认。

## 4. `linear.subscript.step_zero_const`

- **plan**：`test/plans/feat/linear/subscript.plan.toml:104`，`kind = "negative"`、`args = ["${case}"]`、`expect_diagnostic_name = "SemanticDiag::SliceStepZero"`、`expect_diagnostic_code = "0x030001E9"`、`expect_diagnostic_line = 8`、`expect_diagnostic_column = 20`。
- **实得**：`expected diagnostic SemanticDiag::SliceStepZero, 0x030001E9, line 8, column 20`；实际 `line 8, column 28`。
- **判类**：**记录红（列号 pin 过期）**——诊断名与码都对、行号都对，只有列差 8；产品行为正确。
- **`file:line`**：`test/plans/feat/linear/subscript.plan.toml:104`。
- **在 develop 上也成立吗**：**不成立的概率高**（列号 pin 是随用例文本变的），但**未量**；下一层取证：一次 develop 读数即可判定。

## 小结

| # | 红 | 判类 | 依据 |
|---|---|---|---|
| 1 | `compile.diag_json.passes_never_run_json` | **真缺陷** | `std::nvm` 执行了，诊断 JSON 说"程序未执行" |
| 2 | `probe.editview.sec2_log` | **真缺陷**（或越界即缺功能） | 三参数 `inline(...)` 被报成实参 `<>` |
| 3 | `onnx.as_refusal.constant_fails.pass` | **记录红** | 期望的诊断在，但新 `ConstantExpressionFaults` Warn 排在它前面 |
| 4 | `subscript.step_zero_const` | **记录红** | 名/码/行都对，列 `20` vs `28` |

四条都写了"在 develop 上也成立吗"与"下一层取证要什么"；**未猜**任何一条。