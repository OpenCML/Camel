# 一个形参的资源身份：量体按 index 合并、resource_semantics 按三元组认，两套规则要并成一套

## 2026-12-04T21:11+08:00 协调者：阶段

立项，当前阶段：设计。

## 2026-12-04 夜（协调者）

- 2026-12-04 21:35（协调者） **来源**：`lane/cc-eval-readings-multi-resource-signature`（`2f9a9f1010`）补“同一形参两种资源”的诊断时，实测撞到一件事：**前端这条路上“一个形参两种资源”到不了那个诊断**——量体在 `builder_resources.cpp:82 uniteReach` 按 index 合并、类不同并成 `Unknown`；`:241 addParamUse` 也按 index 合并、第二个名字直接丢（`found->name` 只在空时才填）。所以 `measured.params` 里每个形参最多一条。
- 2026-12-04 21:35（协调者） **与此同时 `resource_semantics` 侧按（形参、ResourceClass、资源名）三元组认 `ParamUse`**（`covers`/`paramUseBefore`）⇒ **同一件事两条身份规则并存**，一条按 index、一条按三元组。
- 2026-12-04 21:35（协调者） **决策者裁定（`D-1204-290` ③）**：单开本卡；**不是放宽边界**，是把身份规则并成一套。**第一步必须先答一个问题**：语言里一个形参**能否在不同路径上带两种（类, 名）**——能，量体就按三元组各记一条、同一条内只放宽 mode；不能，就把“一个形参至多一条 use”写成**断言**，`resource_semantics` 那边退回按 index。**两条路只取一条，身份规则全程一份。**
- 2026-12-04 21:35（协调者） **多资源签名那笔按“规则一致、零行为变化”收**（同一裁定）：`builder_diagnostics.cpp:806-812` 一处三元组比较照落，交回里附“今天在 `.cml` 层不可观察”的实测证据（`func f(a: Stream, b: Stream)` 只点一个名是对的；同一形参两种资源名写不出来）。
- 2026-12-04 21:35（协调者） **优先级**：在 `opt-impl-bodies` 之后；开枝前先在 history 写清第一步的问答结论。
- 2026-12-04 21:50（协调者） **等闸位，不派车道**：决策者 `D-286` ② 定“除 `opt-impl-bodies` 那一条，其余新活等 `lane/` 未合回落到 20 以下再开”，现未合 63 条。本卡排在 `opt-impl-bodies` → `slow-cases` 之后，闸位一到就开。
- 2026-12-04 23:1x（协调者） **本轮仍不派车道**：插件提醒“空槽 3 个、这两件事项没人经手”，但**分支闸仍在**（`lane/` 未合 32 条，决策者 `D-286` ② 定“除 `opt-impl-bodies` 一条，其余新活等未合回落到 20 以下”）。所以这两件**继续等闸位**，不占槽；闸位一到先开 `resource-param-identity` 的第一步（先在 history 写清“一个形参能否在不同路径上带两种（类,名）”的结论），再开 `prl-element-grain`（它要先并 `internal/reports/cc-prelim/readings-1204/element-grain/README.cn.md` 那页进 integration）。
