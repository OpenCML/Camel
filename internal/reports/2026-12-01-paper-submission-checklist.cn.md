# 提交前检查清单（论文 12-04 20:00 那一刻用）

**这一页是给"按下提交"那一刻的人用的**：每条 = 一条能直接粘的命令 + 判绿要看到的那行字 + 谁负责 + 今天（12-01 04:5x）跑出来的 rc。**今天的读数贴在每一行上**，不是"应当"。读数取自当尖的树（`git rev-parse --short HEAD` = `5f0009e7bb`；宿主构建戳 `7437bc1610`，16 jobs，load 12–24）。

## 0 三条纪律（先读，再往下抄命令）

1. **判据在"期望读数"那一格**。读数不符就是红；**不许把期望值改小、也不许为了绿去放宽检查**。任何"改验收口径"的提议都要先写进 `internal/reports/` 的页，再由决策者裁。
2. **红的先看"谁负责 / 处理"那一栏**：有的红是历史欠账（只当读数），有的红是今天必须消的（冻结前），有的红是已知红（论文避开引用即可）。**清单里没有"红也可以提交"这种默认**。
3. **每条都在当尖上跑一次**；`git rev-parse --short HEAD` 与本页顶上的不一致时，整页重跑（读数属于那棵树）。

## 1 静态闸（不需要构建，秒级；1–4、7、9 必须全绿）

| # | 检查 | 命令（照抄） | 期望读数 | 今天 rc | 谁负责 | 今天的状态 / 处理 |
|---|---|---|---|---|---|---|
| 1 | 报告索引 | `node scripts/reports-index.mjs --check` | `... as the page says`，rc=0 | **0** | 加页的人 | 绿（`580 page(s) = 440 .cn.md（435 in the index，5 in the format section）+ 140 other-named`） |
| 2 | 文档链接·全树 | `node scripts/check-doc-links.mjs --all` | `no broken links in <N> document(s)`，rc=0 | **0** | 改页的人 | 绿（`no broken links in 1783 document(s)`） |
| 3 | 文档链接·引用 | `node scripts/check-doc-links.mjs --citations` | `no unverified citation: 1298 of 1298 …`，rc=0 | **0** | 同上 | 绿（`1298 of 1298 symbol citation(s) verified, 2862 path citation(s) across 7828 file(s)`） |
| 4 | 过程痕迹·本枝新增 | `node scripts/check-process-traces.mjs --root . --range origin/integration..HEAD` | `scanned <n> files, <m> comment lines, no trace in the lines added`，rc=0 | **0** | 每条车道自己 | 绿（`scanned 0 files, 0 comment lines, no trace in the lines added`；本枝只加 md ⇒ 这条**没有证据力**，见 §4） |
| 5 | 过程痕迹·全树（欠账读数，**不是门**） | `node scripts/check-process-traces.mjs --root .` | 今天 **459 处**（7282 文件 / 190499 注释行） | **1** | 历史欠账，冻结前不清 | **红（已知·不阻提交）**：459 处都是今天之前落地的；**冻结前没人有权清这 459 处**，只把它当读数记录 |
| 6 | 覆盖表 | `node scripts/coverage-table.mjs --check` | `test/selection/coverage-table.json is what this tree generates`，rc=0 | **1** | **最近改过 `test/plans/` 的人** | **红（今天）**：`388f9b95dd`（fannkuch n=2/3/4 三条条目）之后表没重生成；**修法**：`node scripts/coverage-table.mjs --tier fast`，把重生成的 `test/selection/coverage-table.json` 一起提交（first difference at line 5，`inputs.selection`/`inputs.files` 两个 sha 变了） |
| 7 | 诊断目录·注册表 | `node scripts/diagnostics-catalog.mjs --check` | `diagnostics registry: 340 codes, every one with a name…`，rc=0 | **0** | 碰 `src/kernel/diagnostics/registry.tsv` 的人 | 绿（340 codes，无重号，emitted headers 一致） |
| 8 | 诊断目录·文档 | `node scripts/diagnostics-catalog.mjs --verify-doc` | `docs/diagnostics.md is what src/kernel/diagnostics/registry.tsv produces`，rc=0 | **1** | `17059b116b`（a pass that states what it touches…）那条车道 | **红（今天）**：`docs/diagnostics.md` 落后于 registry（1 problem）；**修法**：`node scripts/diagnostics-catalog.mjs --write` 后提交 `docs/diagnostics.md` |
| 9 | 计划字段棘轮 | `node test/tools/check-plan-fields.mjs` | `plan-fields baseline=0 delta=+0 ratchet=ok`，rc=0 | **0** | 改 `test/plans/` 的人 | 绿 |

## 2 构建闸（走宿主；每条一次，读数按当次记）

| # | 检查 | 命令（照抄） | 期望读数 | 今天 rc | 谁负责 | 今天的状态 / 处理 |
|---|---|---|---|---|---|---|
| 10 | 快层（整棵 `test/plans`） | `pwsh -NoProfile -File internal/tools/camel-remote.ps1 -Path <树> -Plan test/plans -Tier fast -Backends all` | `[SUMMARY] total: 8520, pass: 5048, fail: 1, skip: 3468, back end not selected: 3447, known failures: 2`——**fail 只许是基线那 1 条** | **1** | 合并位 | **红（今天，2 条 fail）**：① 基线 `transforms/transpose_loop_escape.two_values_of_two_kinds.nvm`（`2026-12-01-promotion-104-reds.tsv` 里唯一那条，允许）；② **新红** `modules.onnx/export_tangent_last_arr`：`An error value reached the exit of 'main' without being handled: ExportUnsupported: ':op/gt_d' at node ''`（`:23:26`）——**碰 onnx export 的车道修，或进基线后单独记；论文不得引用这条** |
| 11 | 文档示例（slow，**已知红**） | `pwsh -NoProfile -File internal/tools/camel-remote.ps1 -Path <树> -Plan test/plans/perf/docs_links.plan.toml -Tier slow` | `[PASS] docs.snippets_compile` + stdout 含 `no stale snippet in`，rc=0 | **1** | docs / 示例车道 | **红（已知·不阻提交）**：`[FAIL] docs.snippets_compile 51.26 s cpu of 120.00 s budget`；`2 stale snippet problem(s) in 203 reader-facing document(s) (358 snippet(s) checked)`——`docs/language/06_expressions.md:639` 与 `docs/language/en/06_expressions.md:639` 的 PENDING（key `d68dc5ecd20aa709`，条目在 `scripts/check-doc-snippets.mjs:213/218`）已过期：snippet 现在能编译，条目该删。**另** `:602` 的 loop-head 与 `17_teaching_a_law.{cn,en}.md` 两条是**带理由的豁免**（`is exempted:`），不是红；**修法**：删那两条 PENDING；**论文不得引用这两页的该示例** |

## 3 论文数字表（论文正文的每个数都从这里抄）

- 表：`internal/reports/2026-12-01-paper-numbers-copyable.cn.md`（26 行 = 审计页 24 行 + 晋级 104 + 闸门整树快层；每行五格：怎么引、数、出处、重跑命令、状态）。
- **三档口径**（照表抄，不许自己换词）：
  - `可重跑·对过` —— 照第 4 格跑得到同一结论（构建机可核，**可以**在正文引数）；
  - `可重跑·不可比` —— 能跑，但秒数只在工作站窗口里算数；正文引用必须带"工作站窗口内"，**构建机的秒数不许进正文**；
  - `缺脚本` —— 量具或产物不在尖上（表里括注缺哪件）；正文引用必须写"数出自某页、今天无法复跑"；
  - `不做` —— **不要引数字**（W11 前提已证伪；W5/W7 没做；§3-3 是修前读数）。
- 判据：论文里每一个数字必须能在表里找到**一行**；找不到 = 不许写；与表不一致 = 以表为准（表只抄页、不重算）。
- 提交那一刻只做两件事：① `(Select-String -Path <表> -Pattern '^\| (W|§|晋级|闸门)').Count` 应为 **26**；② 论文里引的每个数在表里 grep 得到。

## 4 跑的顺序（一屏照抄；红在哪条停在哪条）

```powershell
# 0) 记下树与当尖
git rev-parse --short HEAD; git rev-parse --short origin/integration

# 1) 静态闸（全绿才往下）
node scripts/reports-index.mjs --check
node scripts/check-doc-links.mjs --all
node scripts/check-doc-links.mjs --citations
node scripts/check-process-traces.mjs --root . --range origin/integration..HEAD
node scripts/coverage-table.mjs --check
node scripts/diagnostics-catalog.mjs --check
node scripts/diagnostics-catalog.mjs --verify-doc
node test/tools/check-plan-fields.mjs

# 2) 欠账读数（只记录，不当门）
node scripts/check-process-traces.mjs --root .

# 3) 构建闸（宿主；各自一次）
pwsh -NoProfile -File internal/tools/camel-remote.ps1 -Path <树> -Plan test/plans -Tier fast -Backends all
pwsh -NoProfile -File internal/tools/camel-remote.ps1 -Path <树> -Plan test/plans/perf/docs_links.plan.toml -Tier slow

# 4) 论文数字表
(Select-String -Path internal/reports/2026-12-01-paper-numbers-copyable.cn.md -Pattern '^\| (W|§|晋级|闸门)').Count   # 应为 26
```

**什么结果才敢提交**：

- **停**：`reports-index --check`、`check-doc-links --all`、`--citations`、`trace --range`、`diagnostics --check`、`check-plan-fields` 任一 rc≠0；快层 fail 出现**基线之外**的红。
- **先修再提交**：§1 的 6（覆盖表）与 8（`docs/diagnostics.md`）——各一条重生成命令，冻结前必须消。
- **可以带说明提交**：§1 的 5（459 处历史欠账，只当读数）、§2 的 11（`docs.snippets_compile` 已知红，论文不引该页示例）。

## 5 页尾

- 本页的 rc 都是 2026-12-01 当天在这个树上跑出来的；红的三处（5、6、8、10 的新红、11）各自写了原因与修法，没有一处被写小。
- 本页只加 md：`--range` 那条 trace 读数是 `scanned 0 files, 0 comment lines`，**它证明的是"本枝没加注释"，不是"全树干净"**——全树的 459 处见 §1 第 5 行。
- 没有人因为这一页放宽过任何检查；要改判据，先写页、再请决策者裁。
## 2026-12-01 口径更正：整层命令必须带 `-Backends all`（本页命令已改）

`test/tools/run-tests.mjs:1242` 的默认是 `backends: ['fvm']`，`internal/tools/camel-remote.ps1:2532` 不给 `-Backends` 就**一个字都不传**（`:2540` 也只在给了才打印），两者都是 **2026-11-29 `95054b67a7`** 一起落地的。⇒ **本页那些"整棵 `test/plans`"的命令原来漏了它，今天照抄只会跑 `fvm` 一套**：`[SUMMARY]` 会出现 `back end not selected: 3447`，`total` 停在 8520 而不是 16276 量级，与 `internal/reports/red-baseline.tsv` 的基线**不可直接比**。

已做的更正：`camel-remote` 形态加 `-Backends all`，本地 `scripts/test.js` / `run-tests.mjs` 形态加 `--backends all`（两者都接受 `--backends <list>|all`，`--help` 原文可查）。

**本页记录的历史读数是在没有该参数的口径下读的**（`5053 / 5049 / 5048`、`8520/5048/1` 那一族）：它们仍然是真实读数，但**是 fvm-only 层**；要得到与基线可比的总数，用更正后的命令重跑，并核对 `total` 与 `back end not selected` 两个数。
