# 两条未定性的读数：`trans.pass_dump` 与 `trans.effect_trace`

**性质**：只读探针（一次 run 两个 test），未改 `src/`、未改 plan；探针计划已删。

## 1. `trans.pass_dump / dump_after_each_pass`：**记录红（行号 pin）**

- **plan**：`test/plans/feat/trans/pass_dump.plan.toml:7`，`tool = "python"`、`args = ["${case}", "--camel", "${camel}"]`、`expect_stdout_contains = ["pass dump: PASS"]`。
- **实得（探针原文，节选）**：
  ```
  [stdout] ok: camel exit code 0 (got 0)
  [stdout] ok: program output unchanged (42)
  [stdout] ok: snapshot files ['00_input.gir.dot', '00_input.stats.json', '01_std.macro.gir.dot', …]
  [stdout] ok: 00_input/01_std.macro/02_std.cxx.inline: stats JSON has a node count
  [stdout] ok: graph-diff exit code 1 when the graphs differ
  [stdout] ok: removed is the macro call (got [('FUNC', 'add_one')])
  [stdout] ok: added is the materialized constant (got [('DATA', '42')])
  [stdout] FAIL: the removed call is located at its call site, line 10 (got …/test/cases/trans/macro/basic.cml:11:17)
  [stdout] pass dump: FAIL
  ```
- **判类**：**记录红（行号 pin 过期）**——前面 8 条断言全 `ok`，唯一失败是"位置行号 `10` vs `11:17`"。
- **会不会自己消失**：**不会**（要么改用例、要么改脚本的期望行号）。
- **`file:line`**：`test/plans/feat/trans/pass_dump.plan.toml:7` + `test/cases/trans/pass_dump/pass_dump.py`（断言处）。

## 2. `trans.effect_trace / macro_body_effect_stage`：**要什么读数：完整 stdout**

- **plan**：`test/plans/feat/trans/effect_trace.plan.toml:20`，`tool = "python"`、`args = ["${case}", "stage", "--camel", "${camel}"]`。
- **实得（截到这里）**：`expected exit 0, got exit 1`，`[stdout] ok: both pipelines exit 0`、`[stdout] ok: both pipelines print the same two lines`，**之后的行被截断**。
- **判类**：**不下来**——前两条断言 `ok`，失败在第 3 条或之后；**必须取完整 stdout**（`FAIL:` 行才是判据）。**不猜**。