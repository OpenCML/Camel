# 三个名单、两个没人读的检查：生成物的过期由谁喊

> 2026-11-29 的普查。**只读**：没有改 plan、工具、生成物；没有整层跑；每条断言都给 `文件:行`，数字都是当场数出来的。
>
> 这一页回答三件事：生成物与源的每一对，检查住在哪一层、由谁跑；哪一档坏了当场红、哪一档要等一轮、哪一档只能靠人；今晚两次「生成物过期」分别掉在哪一档、为什么会掉。

## 0 结论先给

**缺的不是判据，是「谁会读它」。**

生成物也有 `ends_when` 的等价物。`scripts/check-generated.mjs` 已经把这件事写成了句子——`4 compared, 1 owned by gate 8`（`:22-36`）：每个生成物有且只有一个闸门读它，读了什么、谁读的、能不能读，都写成词，而不是留一个数字让人自己推。**所以判据是齐的**：今晚两次咬人的，都是「判据存在、但默认通道里没有它」。

三条静态名单互不同步，且**都不含 `--verify-doc`**：

| 名单 | 定义处 | 条数 | 谁跑 | 默认吗 |
|---|---|---|---|---|
| `scripts/gates.mjs` | `:22-37`（十条，注释 `:136` 自称 "a change must pass before it is handed over"） | 10 | `npm run gates`（手工，交回前） | 否 |
| `scripts/release-gate.mjs` 的 `STATIC_CHECKS` | `:113-160` | 13 | 晋级门（合并位/晋级那一步） | 否（晋级门跑） |
| `internal/tools/camel-remote.ps1` 的 `-Check` 表 | `:663-829` | 26 个名字（数法：全仓 `git grep -n "= @{ script = " -- internal/tools` 只命中这 26 行；先前的交回里写 28，多出的两个名字找不到出处，按 26） | `camel-remote … -Check <名>`（具名） | 只有 `check-doc-links --citations`（`:922-925`） |
| plan 的两层 | `test/plans/**/*.plan.toml` 的 `tier`；`test/tools/run-tests.mjs#testTier` 决定条目实际跑不跑 | — | 车道的 `-Plan <选中> -Tier fast`、整层、晋级层 | fast 是默认层 |

补两条事实，后面每一档都靠它们：

- **build 只跑两样**：`npm run build` → `scripts/check.js`，实际内容是 `headers --check` 与 `format`（`scripts/check.js:12-48`）；`diagnostics-catalog --check` 由 build 另跑两次（脚本自己的头写得清楚：`:36-43`，"the build, twice … and the compile.diag_catalog plan"）。
- **`-Tier fast` 会选中 plan、跳过 slow 条目**：`tier` 只是条目的默认值（`run-tests.mjs#testTier`），fast 层的 2 s 限额是硬约束（`test/plans/feat/compile/diag_catalog.plan.toml:29-31` 与 `:50-51` 都留着这条注释和实测数）。

**一处自我更正**：上一条交回里我写「15 对，A 6 / B 7 / C 2」，清单实际是 16 对、A 7 / B 7 / C 2 —— 少算的那一对是教程图片（`test/plan-selection.json:648-650`）。本页按 16 对数。

## 1 十六对：生成物 ↔ 源、检查住在哪一层、谁跑

A/B/C 的判据只有一条：**坏了多久才会红**。A = 当场（车道自己那一次 fast 跑或 build 里红）；B = 等一轮（slow 层、晋级门、手工 `npm run gates`、具名 `-Check` 才红）；C = 靠人发现。

### A：当场红（7 对）

| # | 生成物 ↔ 源 | 生成命令 | 检查 | 谁跑 |
|---|---|---|---|---|
| A1 | `src/kernel/diagnostics/messages/*.h`、`*.cpp` ↔ `src/kernel/diagnostics/registry.tsv` | `scripts/diagnostics-catalog.mjs --write` / `--generate`（`:14-16`） | `--check`（`:14`） | **build**（`diagnostics-catalog.mjs:36-43`：`npm run build` 前置 + CMake 依赖）+ fast 条目 `compile.diag_catalog#catalog.check`（`diag_catalog.plan.toml:7-16`）+ 晋级门 `release-gate.mjs:116` + 具名 `-Check diagnostics-catalog`（`camel-remote.ps1:663`） |
| A2 | `docs/reference/camel-for-ai*.md`（三个） ↔ 它们的规范源 | `scripts/camel-for-ai.mjs --write` | `check-generated.mjs`（`:88,112`） | gate 10（`gates.mjs:125-130`）+ **fast 条目** `docs.ai_reference.current`（`docs_ai_reference.plan.toml:3,38`） |
| A3 | 读性文档里的 `camel`/`cml` 代码块 ↔ `test/cases/**` | —（片段来自用例） | `scripts/check-doc-snippets.mjs` | fast 条目 `docs_links` / `docs_ai_reference`（`docs_links.plan.toml:3,180`）+ 晋级门 `release-gate.mjs:134` |
| A4 | `internal/questions/` 的索引 ↔ 页本身 | —（规则是「已答的进 `reviews/`」） | `check-doc-links.mjs --questions-index` | gate 3（`gates.mjs:25`）+ 晋级门 `release-gate.mjs:126` + **fast 条目** `docs.links.questions_index`（`docs_links.plan.toml:77`） |
| A5 | `test/plans/**/golden/*` ↔ 各自的用例 | `--update-golden`（`run-tests.mjs`） | plan 自己的比较 | 每一条 golden 的读法就在它所在的 plan 里，fast 层直接比 |
| A6 | `editors/vscode` 的语法/清单 ↔ `src` 的 grammar | —（清单是手写的镜像） | `editors/vscode/scripts/check-grammar.mjs` | **fast plan** `feat/tools/grammar`（`test/plans/feat/tools/grammar.plan.toml:3`） |
| A7 | `docs/tutorial/images/*.dot` ↔ 画图的工具 | 工具重画（比 DOT，不画图） | 重画后逐字节比 | **fast plan** `docs.tutorial_images`（`test/plan-selection.json:648-650` 明写 "rides the fast layer"） |

### B：等一轮（7 对）

| # | 生成物 ↔ 源 | 生成命令 | 检查 | 谁跑（以及为什么不算 A） |
|---|---|---|---|---|
| B1 | `docs/diagnostics.md` ↔ `registry.tsv` | `diagnostics-catalog.mjs --write` | `--verify-doc` | **只有** `compile.diag_catalog#catalog.doc_is_generated`，而它是 `tier="slow"`（`diag_catalog.plan.toml:34-52`）；见 §2 洞 ① |
| B2 | `src/kernel/diagnostics/examples.tsv` ↔ 用例 | `--pin-examples`（`diagnostics-catalog.mjs:24`） | `--verify-doc` 重生成时会编译示例；`check-doc-snippets.mjs:141` 也把 `docs/diagnostics.md` 的 fence 列进去 | 随 B1 的慢条目 + 晋级门 `:134` |
| B3 | `test/plans/feat/parse/golden/ast_hashes.txt` ↔ 全仓 `.cml` | `check.py snapshot --update` / 宿主 `-UpdateAstHashes` | `scripts/check-ast-hashes.mjs` | gate 8（`gates.mjs:115-119`）+ fast 条目 `parse.frontend#frontend.ast_record`（`frontend.plan.toml:20-29`，提交 `3c8201b8a4` 于 2026-11-25 加）+ 具名 `-Check ast-hashes`（`camel-remote.ps1:763`）；见 §2 洞 ② |
| B4 | `docs/stdlib-reference.md` ↔ 声明与已注册算子 | `stdlib-reference.mjs --write` | `--verify-doc` / `--verify-ops` | 晋级门 `release-gate.mjs:114-115` + gate 10（`:125-130`）+ `stdlib_registry` 的 slow 条目（`test/plans/feat/modules/stdlib_registry.plan.toml:431`） |
| B5 | `stdlib/signatures/<模块>.cml` ↔ 声明（迁移守则） | —（守则是「已迁的保持已迁」） | `stdlib-declarations.mjs --check` | 晋级门 `release-gate.mjs:135` + slow 条目 `stdlib_registry#registry.migrations_stay_migrated`（`:372-382`） |
| B6 | `benchmarks/resnetbn` 生成的模型 `.cml` ↔ 生成器 | `benchmarks/resnetbn/tools/gen_model_cml.py` | `gen_model_cml.py --check` | 只在具名 `-Check model-generators`（`camel-remote.ps1:682`）；不在 gates 十条里 |
| B7 | export matrix ↔ `scripts/gen_export_matrix.py` | 同左 | `--check` | 只在具名 `-Check export-matrix`（`camel-remote.ps1:681`） |

### C：靠人发现（2 对）

| # | 生成物 ↔ 源 | 生成命令 | 检查 | 谁跑 |
|---|---|---|---|---|
| C1 | `internal/reports/README.md` ↔ `internal/reports/` 的页 | `scripts/reports-index.mjs` | `reports-index.mjs --check`（`:20` 自己写着 "write nothing; exit 1 if the page differs"） | **没人**。全仓 `git grep -n 'reports-index'` 只命中脚本自己；`check-doc-links --all` 只查链接，不查过期 |
| C2 | `test/selection/coverage-table.json` ↔ `test/plan-selection.json` | `scripts/coverage-table.mjs` | `coverage-table.mjs --check`（`:55`，"rebuild and compare bytes, write nothing"） | **没人**。同样只在脚本里出现 |

C 档的共同形状：**`--check` 已经写好了，只是没有入口**。这不是「没写检查」，是「写了、没人叫」。

## 2 两个洞的机制（这一页的核心）

### 洞 ①：`--verify-doc` 只活在一个 slow 条目里，而选择注释假装它已经在场上

`docs/diagnostics.md` 的检查是 `diagnostics-catalog.mjs --verify-doc`（`:17`）。**这一个** `--verify-doc` 在全仓可执行入口里只出现一次：

```
test/plans/feat/compile/diag_catalog.plan.toml:39   args = ["${case}", "--verify-doc"]
```

（同一个 flag 名字还属于另一对生成物：`stdlib-reference.mjs --verify-doc` 管 `docs/stdlib-reference.md`，它**在**晋级门里（`release-gate.mjs:115`）。**两个生成物共用一个 flag 名，只有一个在名单上**——这正是 B4 与 B1 差一档的原因，也是「同名不等于同在名单上」的现成例子。）

- `release-gate.mjs:116` 的晋级门条目是 `--check`（registry ↔ 代码表），**不是** `--verify-doc`（页 ↔ registry）。
- `camel-remote.ps1:663` 的具名检查同样是 `--check`。
- `gates.mjs` 十条里根本没有 diagnostics 这一行。

而**选择规则是对的、注释是对的、档位是错的**：

```
test/plan-selection.json:657-660
  "comment": "The generated diagnostics catalog: compile.diag_catalog.catalog.doc_is_generated re-runs --verify-doc."
  "paths": ["docs/diagnostics.md"]
  "plans": ["feat/compile/diag_catalog.plan.toml", "feat/docs_links.plan.toml"]
```

改 `docs/diagnostics.md` 会选中 `compile.diag_catalog` —— 但那条条目是 `tier = "slow"`（`diag_catalog.plan.toml:52`），`-Tier fast` 会**选中 plan、跳过条目、并且报绿**。于是 `95e2fdb8ba` 加了一条诊断码、没有重写页面，984 行漂移在每一次 fast 跑里都是绿的；直到有人跑 slow 层。

选它的理由也写在注释里，而这条理由本身是对的：`--verify-doc` 要 14.95 s（`diag_catalog.plan.toml:50-51` 的实测），fast 层 2 s 的限额装不下它。**所以修法不可能是「把条目挪进 fast 层」**——那只会换来一条被删掉的检查。

### 洞 ②：`ast-hashes` 有三条入口，但选择规则不把这些 `.cml` 指给它

`test/plans/feat/parse/golden/ast_hashes.txt` 覆盖的是**整个仓库**的 `.cml`（`frontend.plan.toml:36` 的 desc 写明 stdlib、benchmarks、exemplars、showcase、tutorial 与别的 plan 的用例都算）。检查也确实存在三条：

1. gate 8：`gates.mjs:115-119`（`check-ast-hashes.mjs`，900 s 时限）；
2. fast 条目：`frontend.plan.toml:20-29`（`frontend.ast_record`，`3c8201b8a4` 于 2026-11-25 加，注释自称 "The record is read by the layer that runs on every change, and by name"）；
3. 具名检查：`camel-remote.ps1:763`。

问题在**第四条事实**：`--changed` 把这些 `.cml` 指给了谁？`feat/parse/frontend` 只被三种改动选中：

```
test/plan-selection.json:38       用例目录 → also: feat/parse/frontend.plan.toml (layer: true)
test/plan-selection.json:299-300  "paths": ["src/parse/"] → … "feat/parse" …
test/plan-selection.json:538-540  grammar 生成器/检查器 → feat/parse/frontend.plan.toml
```

`src/stdlib/*.cml`（`:339`、`:494` 各自指给别的 plan）、`benchmarks/`、`exemplars/`、`docs/` 的 `.cml` **都不在其中**。于是：

- 改了 stdlib/benchmark 的 `.cml`、没重录记录 ⇒ 车道自己的 fast 跑看不到（选择没指过来）；
- 记录的另一半 `frontend.ast_snapshot` 是 slow（`frontend.plan.toml:45-46`，"Slow layer: over the 2 s the fast layer allows — 3.16 s"），它也不是那一层的读法；
- 只剩**整层跑**才会红 —— 今天两次，其中一次退了一整层。

**机制一句话**：检查住在 gate 8 和一条 fast 条目里，但**入口是「选择」而不是「层」**；记录覆盖全仓，选择只覆盖 parse 的地盘。

## 3 四条最小改动（建议；不动手；归元层，归决策者）

| # | 改什么 | 落在哪 | 为什么是这个位置（不是别处） | 成本 | 归谁 |
|---|---|---|---|---|---|
| 1 | `--verify-doc` 进 `STATIC_CHECKS` | `scripts/release-gate.mjs`，在 `:116` 旁边加一条 `{ name: '…', args: ['scripts/diagnostics-catalog.mjs', '--verify-doc'] }` | **一句、不动 plan**。fast 层 2 s 限额是硬的（它要 14.95 s）；slow 条目已经存在且是对的，缺的是晋级门也读它一次 | 一行 + 一次晋级门的 15 s | 元层（决策者） |
| 2 | `reports-index --check` 进 build 的 `--check` | `scripts/check.js`（与 `headers --check`、`:12-48` 同处） | 纯字节比较、零依赖、<1 s，和 headers 同性质；它只读目录与一级标题，不因测试环境变化 | 一行 | 元层（决策者） |
| 3 | `coverage-table --check` 进 `gates.mjs` | `gates.mjs` 的十条后面加一条 | 它读 `test/plan-selection.json` 与计划树，属结构检查；和 gate 5（`check-plan-fields`，`:103-106`）同输入，放一起最省一次读 | 一行 | 元层（决策者） |
| 4 | `src/**/*.cml` 指给 `feat/parse` | `test/plan-selection.json` 加一条路径规则（`"paths": ["src/stdlib/…"]` 之外再有一条 `.cml` 的 general 规则，或直接给 `feat/parse/frontend.plan.toml`） | 洞 ② 的真因是「记录覆盖全仓、选择只覆盖 parse」；加一条规则比加一层检查便宜，而且**不改判据** | 一条规则；每次 `src/*.cml` 改动多跑一条 1.09 s 的条目（`frontend.plan.toml:30-32` 的实测） | 元层（决策者） |

四条都不动生成物、不动既有条目的 `tier`、不加减 fast 层的限额。

## 4 这一页自己的判据

```
$ node scripts/reports-index.mjs --check     # 绿（索引已由生成器重写）
$ node scripts/check-doc-links.mjs --all     # 绿
$ git show --stat                            # 只有 internal/reports/ 两个文件（本页 + README.md）
$ git status --short src scripts test/plans  # 空
```

## 5 一句话

**今晚所有的红，都在同一句的两侧**：一边是判据坏了（`same_graph`、`cml-sweep`、`jgir` v1）；另一边是**判据在睡觉**（`--verify-doc`、`ast-hashes`、两个零调用的 `--check`）。前者修判据，后者**只需要一个人去叫它**——而叫它的人，现在只在 slow 层和手工命令里上班。