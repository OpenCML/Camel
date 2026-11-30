# 杂项

## 2026-11-30T14:07+08:00 决策者：阶段

立项，当前阶段：开发。不值得单独立项的小事各追加一条，办完写一句结果。

## 2026-11-30T14:18+08:00 协调者：枝与远端的清理

13 条 `ahead 0` 的枝逐个「打 `archive/lane/<名>-2026-11-30` 标签 → 核树（status 0、树 HEAD=枝尖、无未跟踪）→ `worktree remove`（未用 force）→ `branch -D` → 复核」，释放 10 棵树、跳过 0 条；判断「无活会话」用 `panel.running` + 宿主 `/proc/<pid>/cwd` 三证。远端非 `dm/`、非 `*-dev` 只剩 `main`/`develop`/`integration`（删 27 条，晋级不再往远端推 `record/*`）。

## 2026-11-30T14:36+08:00 协调者：`traces-prose` 换手（上下文耗尽交回）

`lane/traces-prose`（9 笔、落后 122）原经手人 `lane-editview-commit` 因上下文耗尽交回，枝上无未提交改动（`status` 0）；改派 `lane-parked-rebase`（换底机器）换底 + 收尾：`!` 按机械判据（差异只在 `@@` 头/行号 ⇒ 同义重放），枝上跑 `check-process-traces --range` 与 `check-doc-links --citations`（检查器不动），注释行数变化导致 `line/column` 上移就单独一笔、不许改断言数值。
同时让 `lane-editview-commit` 把 `inline-use-gate` 树切到 detached，释放它占着的 `lane/docs-examples-self-contained`（那条枝已由 `cap-probe` 做换底），并交一件单一判据的小活（`node scripts/work.mjs` 核 43 个事项解析 + 我改的 9 项 `stage`/`hands` 有无矛盾）后退场。

## 2026-11-30T14:42+08:00 协调者：`iv-draft-identity` 判「留着」

`lane/iv-draft-identity@fa5ee61c20`（14 笔）与 `lane/exit-path-crash` 比：**前者有 14 笔不在后者里**（`rev-list --count lane/exit-path-crash..lane/iv-draft-identity` = 14，反向 337）⇒ **不是被取代的枝，内容仍独有**，暂不存档删。判法：等 `lane/exit-path-crash` 落地后，再问一轮「它的 14 笔是不是都已被别的枝覆盖」，是则打 `archive/lane/iv-draft-identity-2026-11-30` 后删；不在它落地前删（删了就没有对照物）。

## 2026-11-30T15:05+08:00 协调者：已合并的文档枝回收

`docsgen/*` 里**已完全合进 integration 的 19 条**，删了 15 条（内容都在尖上，删枝不丢东西）；**4 条删不掉、留着**，因为它们还被工作树检出着：`docsgen/test-time-breakdown`（`Camel-wt/effect-audit`）、`docsgen/w11-quant-timing`（`Camel-wt/jgir-accesses`）、`docsgen/iv-record-refresh`（`Temp/lane-each-collect`）、`docsgen/w4-take-and-run`（`Temp/docsgen-w5`，那条是提速车道在用）。等这些树释放再删；**不去动不是自己的树**（铁律 11/12）。
