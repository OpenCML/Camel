# 凡生成物都要有门：11 类产物、四种层级、6 处缺口

> 只读盘点，2026-11-29，车道 `lane/each-region-live` 尖 `b1d0a7eca3`（前半在 `2026-11-29-which-gate-owns-a-generated-page.cn.md`）。不改脚本、不加门：表给决策者，实施归元层。

## 表的读法：四种层级，按「自动程度」排

1. **fast 层**：`npm run test` 与合并门 `feat/compile -Tier fast` 走的那一层——每次合并都跑；
2. **slow 层**：release gate 的慢层（`scripts/release-gate.mjs:25-28`，按 `scripts/plan-inventory.mjs:72` 的 `SLOW_PLANS` 点名）或 `--tier all`；
3. **静态层**：`scripts/release-gate.mjs:113-160` 的 `STATIC_CHECKS`，与 `internal/tools/camel-remote.ps1:662-786` 的 `$checkers`。后者默认 `-Check` 为空，每次 run 只自动带 `check-doc-links --citations`（`internal/tools/camel-remote.ps1:922-925`），其余要 `-Check all`/点名；
4. **`npm run gates` 十道**（`scripts/gates.mjs`）：`agents/dispatch.md:105` 把「十道闸门」写成合并判据，但这条命令是手敲的，不进上面任何自动层。十道里第 2、10 道（`--citations`、`check-generated`）只在这里跑。

## 全表（按「车道改它的频率」排，缺口在前两类里最重）

| # | 产物 | 生成脚本:行 | 只读 flag | 现在挂在哪 | 缺口 | 改动频率 |
| --- | --- | --- | --- | --- | --- | --- |
| 1 | `internal/reports/README.md` | `scripts/reports-index.mjs:19-20`、`:146` | `--check`（`:20`） | **哪里都没有**：没有计划点它、不在静态层、不在 `$checkers`、不在十道里 | **无门**，且 HEAD 上已红（索引 253 页 vs 目录 256 个 `.cn.md`） | 高：每条写报告页的车道都动 |
| 2 | `docs/diagnostics.md` | `scripts/diagnostics-catalog.mjs:1599-1606`（`emitDoc`） | `--verify-doc`（`:1616-1624`） | slow 计划 `catalog.doc_is_generated`（`test/plans/feat/compile/diag_catalog.plan.toml:33-52`）；十道里没有它；静态层/`$checkers`/构建门只跑 `--check`，不比页（`:1570-1581`） | **只在 slow** | 高：每个动诊断码的车道 |
| 3 | 生成的诊断头与消息表（`src/kernel/include/camel/core/error/diagnostics/messages/<section>.h` 与 `src/kernel/core/error/diagnostics/messages/<section>.cpp`，如 `semantic.h`/`semantic.cpp`） | `scripts/diagnostics-catalog.mjs:1583-1587`（`headerRel`/`tableRel`） | `--check`（`:1570-1581`） | fast `catalog.check`（`diag_catalog.plan.toml:7-16`）＋静态层 `release-gate.mjs:116`＋`$checkers:663`＋`CMakeLists.txt:128` | 无 | 高 |
| 4 | `docs/stdlib-reference.md` | `scripts/stdlib-reference.mjs:3961-3979` | `--verify-doc`（`:7`） | fast `registry.reference_is_generated`（`test/plans/feat/modules/stdlib_registry.plan.toml:425-435`）＋静态层 `release-gate.mjs:115`＋十道 gate 10（`scripts/check-generated.mjs:121-127`） | 无 | 高：每个动算子的车道 |
| 5 | `docs/reference/camel-for-ai.md`、`-diagnostics.md`、`-stdlib-signatures.md` | `scripts/camel-for-ai.mjs:8-10` | `--check` | fast `docs.ai_reference.current`（`test/plans/feat/docs_ai_reference.plan.toml:37-47`）＋`$checkers:664`＋gate 10 | 无 | 高：关键字/诊断/签名的改动都顺带 |
| 6 | `docs/language/08_top_level_and_grammar.md` 语法块、`docs/language/02_lexical.md` §2.4/2.4.1 关键字表（各含 `en/`） | `scripts/check-grammar.mjs:9-12` | `--check`（`:13-24`） | fast `grammar.reference_in_step`（`test/plans/feat/parse/frontend.plan.toml:8-17`）＋`$checkers:671`＋十道 gate 6（`scripts/gates.mjs:108-109`） | 无 | 中 |
| 7 | `test/plans/feat/parse/golden/ast_hashes.txt` | `scripts/check-ast-hashes.mjs`（记录由 `--update`/`-UpdateAstHashes` 重录） | 它自己（`--base` 比较，`:152-157`） | fast `frontend.ast_record`（`parse/frontend.plan.toml:20-29`）＋gate 8（`gates.mjs:116-117`）＋`$checkers:763` | 无 | 高：任何 `.cml` 改动后都要重录 |
| 8 | `test/selection/coverage-table.json` | `scripts/coverage-table.mjs:82`、`:404` | `--check`（`:55`） | **哪里都没有**：没有计划点它、不在静态层、不在 `$checkers`、不在十道里 | **无门** | 低中：改 `test/plan-selection.json` 时 |
| 9 | `benchmarks/resnetbn/model.cml` | `benchmarks/resnetbn/tools/gen_model_cml.py:15-16` | `--check` | 只有 `$checkers:682`（`-Check` 点名才跑） | 只在手敲 `-Check` | 低 |
| 10 | `export_matrix.csv` / `export_matrix.md` | `scripts/gen_export_matrix.py:27-28` | `--check` | 只有 `$checkers:681`；树里不存副本（`--check` 只要求能读三份输入、三份扫描非空） | 只在手敲 `-Check`（风险低） | 极低 |
| 11 | `src/stdlib/str/case_tables.cpp` | `scripts/gen-case-tables.mjs:27` | **没有只读模式**（`:9` 的用法里只有生成） | 哪里都没有 | **无门，且没有可比的方式** | 极低（Unicode 版本才动） |

## 结论一句话

11 类生成产物：**5 类在 fast 层**（其中 4 类另有静态层/十道/`-Check`）、**1 类只在 slow**（`docs/diagnostics.md`）、**3 类完全无门**（`internal/reports/README.md`、`test/selection/coverage-table.json`、`src/stdlib/str/case_tables.cpp`）、**2 类只在手敲 `-Check`**（`benchmarks/resnetbn/model.cml`、`export_matrix.*`）。

## 要拍的：三条一行、一条要小改（成本是本机实测）

1. `internal/reports/README.md`：把 `node scripts/reports-index.mjs --check` 放进 fast 层（一条计划测试即可）——**162 ms**，装得进 2 s 的单测预算；今天它已经红了（253 vs 256）。
2. `docs/diagnostics.md`：把 `node scripts/diagnostics-catalog.mjs --verify-doc` 放进静态层与 `$checkers`（一处一行，不能和 `--check` 合成一次调用：`scripts/diagnostics-catalog.mjs:952` 只取 `flags[0]`）——本机 **2.0 s**、宿主 7–15 s，装不进 fast。
3. `test/selection/coverage-table.json`：把 `node scripts/coverage-table.mjs --check` 放进静态层——**11.3 s**（它要读所有计划数用例），同样不进 fast。
4. 要小改脚本的：`src/stdlib/str/case_tables.cpp` 的生成器没有只读模式；两条路——给它加一个 `--check`，或把它列进 `scripts/check-generated.mjs:121-145` 的 `ARTIFACTS`（那套 shadow 副本机制已经在跑）。另两条只在手敲 `-Check` 的（`model.cml`、`export_matrix.*`）可以进十道或静态层，也可以明说「它们只接受点名」。

## 复现

```powershell
node scripts/reports-index.mjs --check          # 今天 exit 1
node scripts/diagnostics-catalog.mjs --verify-doc
node scripts/coverage-table.mjs --check
node scripts/gates.mjs --list                   # 十道：哪些进自动层、哪些只在这里
node scripts/test.js test\plans\feat\parse\frontend.plan.toml
```