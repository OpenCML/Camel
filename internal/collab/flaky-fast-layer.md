# 那一层抖不抖：先查"跑的是不是同一批计划"，再谈甲

**结论先说：我先前报的"同一份代码两轮 60 → 49、13 个名字是抖的"是错的——那是两轮跑的计划范围不同，不是抖。**
记在这里，免得下一个人按"这一层会抖 13 条"去判读。

## 两轮到底跑了什么

| 轮 | `[provenance] tip` | 计划目标 | `[load]`/jobs | `[SUMMARY]` |
|---|---|---|---|---|
| A | `45f096735c`（+`63845ee572`） | `test/plans/feat/compile` **+** `test/plans/feat/modules` | jobs 1 | `total 4821 / pass 4750 / fail 60 / skip 4 / known 7` |
| B | `a185816a07` | `test/plans/probe/block_edits.plan.toml` **+** `test/plans/feat/modules` | jobs 2 | `total 2094 / pass 2037 / fail 49 / skip 4 / known 4` |
| C | `a41bec0e61` | 同 B（只多了一道闸的提交） | jobs 2 | `total 2094 / pass 2037 / fail 49 / skip 4 / known 4` |

A 比 B 多跑的那 2727 条（`feat/compile`）里就有我列进"丙"的 13 个名字
（`op_stats.table.*`、`passes_never_run_json`、`sync.pure_call_has_no_edge_to_the_statement_beside_it`、
`transpose_loop_escape.*`、`transpose_runs_a_loop_rounds_backwards.nvm` 等）——**它们不是"基线红、现在绿"，
是那一轮根本没跑。**

## 同范围两轮：一名不差

B 与 C 都跑 `feat/modules` + 3 条探针，**49 条红、名字集合完全相同**（`only in B: 空`，`only in C: 空`）。
⇒ **这一层（`feat/modules` fast）在这两轮里没有任何抖动证据**；我先前那 13 个名字是范围差异，
`cml_var_holding_a_lambda`、`region_roots.writing_freedom_of_two_writes`、
`stated_mean_axis_answered_by_the_engine.nvm`、`stream.interval_loop_not_materialised` 同理。

## 口径（照这条判甲）

1. **甲 = 同范围两轮**：先取基线轮的 `[SUMMARY]` 与逐名红单，再取本轮**同一 `-Plan` 目标**的，
   逐名做差；两次 `total` 不同就说明范围不同，**不许相减**。
2. 若要判"这层抖不抖"，就**同代码、同范围、跑两轮**，比名字集合；名字集合一致即无抖动证据。
3. 任何"甲为空"的结论都必须带上两轮的 `[provenance] tip` 与 `total`（本页上表就是格式）。

## 现尖（2026-11-29，`faaedbec4d`；本枝换底后 `2165d1934d`）

上表的 60/49 是**那两个旧尖**（`45f096735c`、`a185816a07`/`a41bec0e61`）的读法，随尖与范围而变，不
跨尖相减。现尖上同一条命令（`test/plans/feat` 快层、`-Jobs 2`）的裸读是
`[SUMMARY] total: 9894, pass: 9705, fail: 127, skip: 26, known failures: 36`；本枝换底后同一命令读
`total: 9894, pass: 9706, fail: 126, skip: 26, known failures: 36`，逐名 `Compare-Object` 两侧：
**新增 0、消失 1（`frontend.ast_record` 转绿）**。