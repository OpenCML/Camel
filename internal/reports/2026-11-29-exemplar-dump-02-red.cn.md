# `feat.exemplars`：两条 dump golden 按打印器重记，`02_branch_shape_contract` 红在运行面（交接）

车道 `docs-gates-and-goldens`，工作树 `D:\Projects\Camel-wt\backend-speed`，尖 `d01c5769b8`；构建与计划都走 `internal/tools/camel-remote.ps1`（宿主 `[load]` 28–35，本轮读数只用于判绿/红）。

**结论三行**：① `01_scalar_boundary/dump` 与 `05_effect_order/dump` 是 golden 记录落后于打印器（effect 算子多了 `accesses="write ambient console"`、`__g_N__` 重编号），已用**它们自己的生成器**重记，转绿。② `02_branch_shape_contract/dump` **不是记录问题**：它红在 `dump` 运行本身断言 `exit = 0`，而这条程序在 `FLAG` 未设时取的正是该 exemplar 的 false 臂——那个臂本来就是"该失败"的。③ 因此 `feat.exemplars` 现在 6 过 1 红 1 已知失败，剩下的红要动的是 exemplar 计划的 `runs`（元层），不在本次改动内。

## 为什么不是 `--update-golden`

`run-tests.mjs --update-golden` 只重写 `kind = "snapshot"` 的 golden；`feat.exemplars` 的三条是 `kind = "behavior"`、`tool = "node"`，走的是 `internal/exemplars/check.mjs` 自己的比较，所以门里那条正规路对它们不适用。**可核的做法**是用 golden 自己的生成器：

```
node internal/exemplars/check.mjs --update 01_scalar_boundary 02_branch_shape_contract 05_effect_order
```

（`internal/exemplars/check.mjs:28` 的用法行写着 `[--update]`；`--update` 重写 `expected/` 下的 stdout 记录与 `run.log`。跑在三处的宿主树上，产物以 base64 带回本地，未手改任何字节。）

## ① 改前 / 改后的 `[SUMMARY]` 原文

改前（`-Plan test/plans/feat/exemplars.plan.toml -Tier fast -Jobs 4`）：

```
[FAIL] 01_scalar_boundary
    [stdout] FAIL 01_scalar_boundary/dump
    [stdout]      stdout differs from expected/dump.agir.dot at line 46:
    [stdout]        expected: "        N11 [label=\":io/println\", type=\"OPER\", role=\"effect\", origin=<ORIGIN>, ..."
    [stdout]        got:      "        N11 [label=\":io/println\", type=\"OPER\", role=\"effect\", accesses=\"write ambient console\", origin=<ORIGIN>, ..."
[FAIL] 02_branch_shape_contract
    [stdout] FAIL 02_branch_shape_contract/dump
    [stdout]      exit 1, expected 0
[FAIL] 05_effect_order
    [stdout] FAIL 05_effect_order/dump
    [stdout]      stdout differs from expected/simplified.agir.dot at line 5:
    [stdout]        expected: "            label=\"__g_49__\";"
    [stdout]        got:      "            label=\"__g_62__\";"
[SUMMARY] total: 8, pass: 4, fail: 3, known failures: 1
```

改后（同一份树、同一二进制）：

```
[PASS] 01_scalar_boundary
[FAIL] 02_branch_shape_contract
    [INFO] expected exit 0, got exit 1
    [stdout]      exit 1, expected 0
[PASS] 05_effect_order
[XFAIL] 08_structured_control_flow
[SUMMARY] total: 8, pass: 6, fail: 1, known failures: 1
```

golden 侧的改动只有四个文件（两页记录 + 它们各自的 `run.log`）：`01_scalar_boundary/expected/dump.agir.dot`、`01_scalar_boundary/run.log`、`05_effect_order/expected/simplified.agir.dot`、`05_effect_order/run.log`。

## ② `02` 的两条命令原文

```
$ camel internal/exemplars/02_branch_shape_contract/program.cml std::agir
RC=1
  error[RuntimeDiag::TensorDimensionMismatch]: Array shape mismatch in 'matmul':
    matmul inner dimensions differ: 2 vs 3.
     --> internal/exemplars/02_branch_shape_contract/program.cml:18:53

$ camel internal/exemplars/02_branch_shape_contract/program.cml std::agir std::nop
RC=0
```

`std::agir` 是翻译算子，后面还有 `std::run` 兜底（"no pass ... complete without yielding an empty graph" 的那种跑法），所以 `dump` 这条运行**真的执行了程序**；而该 exemplar 的 `runs` 里 `dump` 断言 `exit = 0`，它取的却是 `FLAG` 未设时的 false 臂——正是 `false-arm` 那条用例要断言的失败（`diagnostic_line = 18`、`diagnostic_column = 53`、`matmul inner dimensions differ: 2 vs 3`）。加 `std::nop` 能让命令返回 0，但那是**改测试让它变绿**，不是修记录。

## ③ 判据

**重生成 golden 不可能让 `02` 过——它红的是 `dump` 运行断言 `exit = 0` 而它取的是会失败的那一臂；这是 exemplar 计划的运行面问题，不是 golden 记录问题。**

## ④ 边界

**未改 `test/plans/` 与任何 exemplar 的 `exemplar.toml`／`program.cml`；`02` 的处置不在本改动内，留给决策者定 `runs` 怎么写。** 本轮改动只有：`01` 与 `05` 的四个记录文件（工具重记）、以及这一页。