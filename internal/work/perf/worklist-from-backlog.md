# 从 backlog 移入的工作清单

`internal/backlog.md` 里日期早于 2026-12-07、状态不是完成且判为「真还没做」的卡，移入性能判据。
每张保留原卡号、原日期、原车道、来源、内容与判据；进来后的状态是 `待做`。原行里的后续备注一并保留。

## C-1204-225

- 原日期：2026-12-06
- 原状态：`todo`
- 原车道：`perf`
- 现状态：`待做`

**来源**

**比值闸门只留一个判据：退休 `cpu_budget_ms`、退役 `test/perf-baseline.json`、生成首代 `perf-ratios.json`（step 28）**

**内容与判据**

材料已由前一条车道交齐：① 比值闸门已在树上——`scripts/perf-run.mjs`（166 行，`--update-baseline` 写 `test/selection/perf-ratios.json`，锚点 `test/tools/perf-ratio/anchor.c`）+ 算术 `scripts/lib/perf-ratio.mjs`（116 行）+ 自检 `test/tools/perf-ratio.test.mjs`（`16 checks, 0 failed`，已在 selfchecks）；**缺的只有基线表本身**（`git cat-file -e HEAD:test/selection/perf-ratios.json` 失败）。② `loadClassOf` 在 `test/tools/load-comparable.mjs:53`，调用点 `run-tests.mjs:37/1047/4183/7208`、`release-gate.mjs:400`、`perf-run.mjs:37/133`、`selfchecks.plan.toml:45`、`load-comparable.test.mjs`；`D-1206-36` ② 的落点：给 `loadClassOf({load1,nproc,availableCores,anchorDrift})` 加 `reason`（`load`/`anchorDrift`，两者都坏按固定次序），把 `perf-ratio.mjs:83` 的 `incomparable = drift > driftLimit` 与 `perf-run.mjs:136/156/162` 的 `INCOMPARABLE`/exit 3 全改成“问 `loadClassOf`”，`summary.json` 的 `load` 块带 `reason`，两个自检加三种输入。③ `perf-gate.mjs` 删 `DEFAULT_BASELINE`/`BASELINE_SCHEMA`/`readBaseline`/`--update`/`--threshold`/`--baseline` 与判红段（`scripts/perf-gate.mjs:67,68,709,714-722,737,741` 起），`--list` 分类保留；`perf-run.mjs` 只量、只写表、不判红。④ `test/perf-baseline.json` 退役（`.github/workflows/perf-baseline.yml` 7 处、`docs/test-plans.md` 3、`docs/performance/graph-store-baseline.md` 4、`docsgen/backend-speed-readings/README.cn.md` 4、`scripts/{check-doc-links,check-references,coverage-table}.mjs` 各 1、`test/tools/check-plan-fields.mjs`、`test/tools/selftest/run.mjs` 的文件规则）。⑤ `cpu_budget_ms` 46 文件：`run-tests.mjs` 28 处、`promote.mjs` 2、`promote.test.mjs` 2、`plan-kinds.mjs` 2、`diff-compare.mjs` 1、`check-plan-fields.mjs` 1、`child-cpu.mjs`/`have-child-cpu.mjs`、`selftest/{cpu-budget/* 5 文件, strict/cpu_budget_no_timeout.plan.toml, load-class/run.mjs 3, run.mjs 1, verify_payload.mjs 2}`、31 个 plan（`perf/mm/gc_collections` 最密 36 条）、docs 13 处。**要**：删完重生成 `coverage-table.json`、跑 `plan-kinds`/`plan-fields`/`selfchecks`/`perf-ratio` 自检，逐条写“原来靠什么判、现在靠什么”；首代 `perf-ratios.json` 在宿主 `load1 < 32` 时生成（表头记 hostname/load/sha），并演示“两条通过 + 一条人为放慢变红”。**边界**：不碰 `-Entry`/`-Tier` 选择规则（`task-751` 的地盘）；`run-tests.mjs` 那面等 `task-751` 落尖后再动（同文件冲突）。

**原备注**

派新车道（分支闸 19/20，允许开）
