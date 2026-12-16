# 从 backlog 移入的工作清单

`internal/backlog.md` 里日期早于 2026-12-07、状态不是完成且判为「真还没做」的卡，移入0.3.0 发布。
每张保留原卡号、原日期、原车道、来源、内容与判据；进来后的状态是 `待做`。原行里的后续备注一并保留。

## C-1204-178

- 原日期：2026-12-06
- 原状态：`todo`
- 原车道：`release-0-3-0`
- 现状态：`待做`

**来源**

`seat-merge-2` 晋级实测（12-06 03:04）

**内容与判据**

**从非座位树起晋级会被拒**：`promote.mjs` 报 `the orchestrating tree … is not at the measured commit … test/tools/run-tests.mjs differs` —— 根因是 `camel-gate.local.json` 的 `mergeWorktree` 默认指 `D:\Projects\Camel`（负责人主检出），而座位树被租给别的车道后不能当测量树。当日处置：改从专用测量树 `D:\Temp\camel-gate-state\promotion\tree`（`checkout --detach <tip>`）起，并**显式**给 `--publish-worktree D:\Projects\Camel-wt\publish`。**归决策者（元层）**：要么让“测量树”与“publish 树”在配置里各有一项且都可缺省，要么在 `promote.mjs` 的报错里点名缺的那一项。判据：从任意干净测量树起晋级、不给 `--publish-worktree` 也能跑到出账（默认值指向 publish 树而非主检出），且主检出仍不可写。

**原备注**

seat-merge-2
