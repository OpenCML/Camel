
## 2026-12-01T09:10+08:00 `coverage-table` 不可重生成：修在产出处（`lane/misc-coverage-rule-reason@859ca74ae3`）
**根因（产出处，精确）**：`test/runner.mjs` 里 every-file 规则的理由只写"种类 + 计划"（`every-file rule -> feat/parse/frontend.plan.toml`），`scripts/coverage-table.mjs:314-320` 读不到规则路径就 `die`。**不是覆盖面脚本挑食**。
**修法（检查一行未改）**：理由改成与按路径命中同一种格式，把**标识它的后缀**放最前：`rule .cml -> feat/parse/frontend.plan.toml (every file of that kind)`；新增 `everywhereMatches(file)`，`everywherePlans` 的名字列表对外行为不变。
**读数**：尖上重生成 `rc 0`（2162 行 / 9578 文件 / 7440 用例）、`--check` `identical sha256:fdbfb019…`；**自测红/绿两次**（改前 `4 checks, 2 failed` → 改后 `0 failed`）；`check-plan-fields` `delta=+0`；`plan-inventory` 6→5；`-AsMerge` `5/5 fail 0`、`[TREE] clean`、`.lane` 371 B。
**口径**：表从 2189 行变 2162 行**不是放宽**——是把原先画不出的行按 (目录, `.cml`) 画出来；检查仍是"没有规则路径就死"。
**生成物纪律**：`coverage-table.json` 是生成物，装车不采用枝上那份，按合并那一刻重生成。