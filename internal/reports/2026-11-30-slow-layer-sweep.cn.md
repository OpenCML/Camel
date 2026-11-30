# 慢层与记录面的系统清查：快层绿的时候，慢层红着几处

**一句判据**：`npm run test`（fast 层）只跑 `tier = "fast"` 的用例；**记录面的检查一个都不在这一层里**（`tier = "slow"`、或只挂在 `-Check` 交接层、或**根本没有读者**）⇒ "快层绿"对记录面没有说法。

## 一、量的是什么

| 项 | 值 |
|---|---|
| 清查的尖 | `2653a3f1d7`（第一次读数，`-Check all`）→ 本枝尖 `130ee8d7ef`（改完两笔之后） |
| 集成侧对照尖 | `origin/integration = 3be99e1463`（只做"名字级"读数，不检出、不构建） |
| 量具 1 | `internal/tools/camel-remote.ps1 -Check all`：23 个 checker，398 s，`checks: 23 run, 4 failed` |
| 量具 2 | 21 个带慢层校验行的计划文件，一次跑：`[SUMMARY] total: 499, pass: 477, fail: 7, skip: 14, known failures: 1` |
| 量具 3 | 无编译器的 node / python 只读检查（`coverage-table`、`reports-index`、`process-traces --range`、`gen_model_cml.py --check`） |
| `[load]` | 前 `40.68`（1m）→ 后 `70.6`。宿主忙：静态读数是静态的，用例读数按"忙机读数"读，脚本自己也打了 `WARNING: 1m load … > 8` |

## 二、表：项 × 快层跑不跑它 × 本次读数 × 红属哪类

「快层跑不跑」按树里写的那一行算（`tier` 字段 / 有没有挂在 `-Check` 或计划上），不是按描述算。

| 项 | 快层跑不跑 | 本次只读结果 | 红属哪类 |
|---|---|---|---|
| `frontend.ast_record`（`check-ast-hashes.mjs`） | **不跑**（`tier = "slow"`，plan 第 21 行） | 集成尖 `3be99e1463` 上 **11 个 `.cml` 无记录行**；本枝重录后绿（10/10） | 记录过时 |
| `frontend.ast_snapshot`（`check.py snapshot`） | **不跑**（`tier = "slow"`） | 同一批 11 个"not in the snapshot yet"；本枝重录后绿 | 记录过时（同一因） |
| `coverage-table --check` | **不跑，且无读者**（无计划、无 `-Check` 名、无 gate） | **红**：`test/selection/coverage-table.json is not what this tree generates` | 记录过时 **＋ 机制洞（无读者）** |
| `reports-index --check` | **不跑，且无读者**（脚本头自述 no gate/merge/promotion step calls it） | **红**：`internal/reports/README.md: the page is not what the generator writes` | 记录过时 **＋ 机制洞（无读者）** |
| `stdlib-reference --verify-ops` | 不跑（`-Check` 层） | 绿 `exit 0`（声明参数类型 572 条吻合、29 条读不了；返回类型 555 条吻合、46 条读不了） | — |
| `camel-for-ai --check` | 不跑（`-Check` 层） | 绿 `exit 0` | — |
| `examples.tsv`（`src/kernel/diagnostics/examples.tsv`，328 行） | 不跑（`-Check` / `docs_ai_reference` 计划） | 绿 `exit 0`（`diagnostics registry: 335 codes`） | — |
| `doc-links --citations` | 不跑（`-Check` 层） | 绿 `exit 0`（`1289 of 1289 symbol citation(s) verified`） | — |
| `doc-links --source-line-citations` | 不跑；**`-Check all` 也不跑它**，只有 release gate 跑 | **红**：2 处 | 记录过时 **＋ 机制洞（同名两个量具）** |
| `check-generated` / `model-generators` | 不跑（`-Check` 层，生成物逐字节比对） | **红**：`benchmarks/resnetbn/model.cml is not what this generator produces` | 记录过时 |
| `process-traces`（整树模式） | 不跑（`-Check` 层） | **红 475**（6726 files / 181906 comment lines）——**旧账** | 旧账（不是新洞）；判新增行的量具是 `--range` |
| `process-traces --range`（判新增行） | — | 集成侧 `60a8942595..origin/integration`：`rc=0`；本枝 `60a8942595..HEAD`：先 `rc=1`（3 处，我的），改后 `rc=0` | 我的自伤，已修 |
| `conformance`（`-Check` 层 + `gate.conformance_matrix`，slow） | 不跑（`gate/conformance.plan.toml` 第 6 行 `tier = "slow"`） | **红 `exit 1`**：`2 of 3 columns red`，4 用例 × 4 后端 | **已知红**（基线 `full-layer-9ac.tsv` 有 `gate.conformance / gate.conformance_matrix`） |
| `gate-static`（`release-gate --only static`） | 不跑 | **红** `11/13`：failed `citations: no source cited by line outside internal`、`conformance` | 合成项（上面两项之和） |
| `registry.docs_complete`（`stdlib_registry`，slow） | 不跑 | **红**：`every declared name has a description and an @example` 不成立 | **已知红**（基线有） |
| `tools.autodiff_migration_ledger.ratchet`（slow） | 不跑 | **红**：`[LEDGER-CHECK] ok` 没出现 | **已知红**（基线有） |
| `transforms.transpose_loop_escape.two_values_of_two_kinds.nvm`（slow） | 不跑 | **红**：`output does not contain '29.0'` | **已知红**（基线有） |
| `transforms.transpose_loop_escape.int_is_a_zero_tangent_space.nvm`（slow） | 不跑 | **红**：`output does not contain '(1.0)'` `'(5.0)'` | **已知红**（基线有） |
| `diagnostics-catalog --check` | 不跑 | 绿 `exit 0` | — |
| `headers --check` | 不跑 | 绿 `exit 0`（`1866 member files`） | — |
| `check-grammar --check` | **跑**（`feat/tools/grammar.plan.toml` 是 fast 计划，读同一套表） | 绿 `exit 0`（`129 productions`） | — |
| `plan-fields` | 不跑（`plan_fields` 计划是 slow） | 绿 `exit 0`（`fields=31 findings=0`） | — |
| `plan-dir-markers` | 不跑 | 绿 `exit 0`（`2 of 3 … 0 unmarked`） | — |
| `export-matrix` / `rule-proofs` / `clang-syntax` / `build-stamp` / `ast-hashes` | 不跑 | 绿 `exit 0`（`ast-hashes` 在重录后：`0 stale`） | — |
| 只报告的六项 | 不跑 | `program-holders` 0、`edge-kind-layer` 0、`operator-uri-literals` 0（5638 findings，报告）、`effect-facts` 2、`capture-census` 2、`operator-uses` 3（`1 operator(s) with no effect statement`）——**报告不决定退出码** | 报告项 |

## 三、每一红的原文、分类、修法、归属（都不修）

### ① `frontend.ast_record` / `frontend.ast_snapshot`：11 个用例没有记录行

```
missing  test/cases/compile/transforms/loop_struct_weight_gradient.cml   recorded -   now dae5312dd8965776 ok
ast hashes: 4813 file(s) read, 1 stale (1 mismatch, 0 missing, 0 gone)
```

集成尖上的名字级读数（不编译）：**4276 个 `.cml`、4800 条记录行、11 个没有行**；本枝尖：**4278 个 `.cml`、4813 条行、0 个没有行**。

- **类**：记录过时（A5 批带进 11 个用例，没重录）。
- **修法**：`-UpdateAstHashes -AstOnly <那 11 个路径>`；`bd16aced5a` 已经这么做了。
- **归属**：`lane/ast-hashes @ bd16aced5a`（在 `batch109` 的车上）；我枝 `b2551260f4` 是**同一份内容**——合并时只留一份，不许删行。

### ② `coverage-table --check`

```
coverage-table: test/selection/coverage-table.json is not what this tree generates
coverage-table: first difference at line 5
coverage-table:   recorded:     "inputs": {"selection":"sha256:890c206…","files":"sha256:06e4511…"
coverage-table:   now:          "inputs": {"selection":"sha256:890c206…","files":"sha256:2d111e0…"
coverage-table: regenerate with `node scripts/coverage-table.mjs --tier fast`
```

- **类**：记录过时。**这一处是本枝自己弄红的**：`f835f88ba8`（今天重录过这张表）之后，本枝唯一新增的 `test/**` 文件就是我那两个负例；集成侧 `f835f88ba8..3be99e1463` 新增 `.cml`/计划 = 0。
- **机制洞**：这张表**没有任何读者**——不在 `-Check` 的 23 个名字里、不在任何计划里、不在 gate 里。
- **修法**：加用例的车上重生成一次（一行命令）；或把它接进 `-Check`（要决策者定，因为接进去会让"加用例"变成必须重生成）。
- **归属**：我这条枝（`lane/nullable-not-implicit`）；接线的卡需要新开。

### ③ `reports-index --check`

```
internal/reports/README.md: the page is not what the generator writes
```

- **类**：记录过时；**集成侧也红**——`03e4086d2c`（今晚重录过索引）之后集成又进了 8 个页；实测索引 489 页里 2 页没提到（`2026-11-30-ast-record-two-roads.cn.md`、`2026-11-30-opt-cse-loses-pure.cn.md`，都是今晚的）。
- **机制洞**：脚本自己写着 "It is a generator and not a check: no gate, merge step or promotion step calls it."
- **修法**：`node scripts/reports-index.mjs`（写）或把 `--check` 接进 `-Check`。
- **归属**：记录面卡（每批报告页都在加，越晚补越多）。

### ④ `doc-links --source-line-citations`（只有 release gate 跑的那一个）

```
docs/reading-discipline.cn.md:45: `test/plans/feat/linear/loops.plan.toml:34` cites a source by line; name the symbol instead (file#Symbol)
docs/reading-discipline.cn.md:46: `test/plans/feat/linear/loops.plan.toml:45` cites a source by line; name the symbol instead (file#Symbol)
2 source citation(s) outside internal give a line number, which moves with every edit
```

- **类**：记录过时（文档按行引用）。**机制洞**：同一个脚本两个量具——`-Check`/`gates.mjs` 跑 `--citations`（绿），release gate 跑 `--source-line-citations`（红），两边都叫"citations"。
- **修法**：把那两处改成符号引用（`loops.plan.toml#<test name>`）。
- **归属**：`docs/reading-discipline.cn.md` 的作者（`1cd61702ed`）；规则本身来自 `0406458262`（2026-11-03）。

### ⑤ `model-generators`：生成物过期

```
model.cml is not what this generator produces; run `python tools/gen_model_cml.py > ../model.cml`
--- ../model.cml
+++ generated
@@ -7,192 +7,98 @@
```

- **类**：记录过时（生成器改了、产物没重生成；`benchmarks/resnetbn/model.cml` 最后动于 `ee550f53dc` 2026-11-28）。
- **修法**：`python tools/gen_model_cml.py > ../model.cml`。
- **归属**：基准/生成物卡（谁改了发射的格式谁重生成）。

### ⑥ `process-traces` 整树模式：475 条旧账

```
process traces in comments: 475 (scanned 6726 files, 181906 comment lines)
```

- **类**：旧账，**不算"本次的新痕迹"**。判新增行要用 `--range`：集成侧 `rc=0`，本枝 `rc=0`（见 ⑦）。
- **机制洞**：`-Check process-traces` 是整树模式，它的红读起来像"这次又写了痕迹"，而 gate 用的是 `--range`——**同一个检查的两个模式，红的意思不一样**。
- **归属**：不需要修；写进页里让人别把 475 当新红。

### ⑦ 我自己弄出来的两笔（如实记）

`process-traces --range 60a8942595..HEAD` 先报 3 处：

```
test\cases\compile\tagged\err_nullable_argument_shaped.cml:15: // the two roads judging a declared signature answer the same thing (D-1130-034).
test\plans\feat\compile\tagged.plan.toml:1536: # pair is what keeps them doing so (D-1130-034): the same call, once on a declaration whose
test\plans\feat\compile\tagged.plan.toml:1543: desc = "… (design principles 3.8; ruling 2026-10-11)."
```

删掉工作项编号与裁定的日期（`76890fdaf9`）之后：`rc=0`，`no trace in the lines added by 60a8942595..HEAD`。

**删注释本身又把记录弄脏了**：AST 哈希覆盖注释（"a `//` comment moves it: the hash covers each node's token range and origin"，`frontend.plan.toml` 的 desc 原话）⇒

```
mismatch test/cases/compile/tagged/err_nullable_argument_shaped.cml  recorded 55a7005cb7f20099 ok  now be576fb90ec8587d ok
ast hashes: 4813 file(s) read, 1 stale (1 mismatch, 0 missing, 0 gone)
```

用工具重录一行（`130ee8d7ef`，`+1/-1`），`frontend.plan.toml` 从 `fail 2` 回到 `[SUMMARY] total: 10, pass: 10, fail: 0`。

**这就是本页说的现象自己发生一遍**：同一棵树上，装着这两个负例的 `tagged` 计划 `71/71` 全绿，而 `frontend.ast_record`/`frontend.ast_snapshot` 同时红着——快层绿不覆盖记录面，只差一次"改一行注释"。

## 四、机制洞（不是"记录过时"的那几处，单独列）

1. **没有读者的记录**：`coverage-table`、`reports-index`。生成器在、`--check` 在、**读者不在**——它们红了没人知道，绿了也没人受益。今晚两者都红。
2. **一份判据两个量具**：`doc-links` 的 `--citations`（绿）与 `--source-line-citations`（红）；`gates.mjs` 的 gate 2 与 release gate 的 static 各跑一个。
3. **模式与判据不一致**：`process-traces` 的整树模式（红 475，旧账）与 `--range`（判新增行）。
4. **文与机制不一致**：`frontend.ast_record` 的 `tier = "slow"`（plan 第 21 行）与它的 desc/提交主题 `3c8201b8a4` "the AST record is read in the fast layer"、以及紧贴其上的注释 "Fast layer, and it has to stay there"——树里的实际状态是**快层不读它**，`promote.mjs:805` 那个常量的同族。

## 五、结论

- **"快层绿、慢层红" 还有 5 处（6 个用例行）不在基线上**：`frontend.ast_record`、`frontend.ast_snapshot`、`coverage-table`、`reports-index`、`doc-links --source-line-citations`、`model-generators`。另有 **5 行已知红**（`gate.conformance_matrix`、`registry.docs_complete`、`autodiff_migration_ledger.ratchet`、两条 `transpose_loop_escape`）和 **475 条旧账**（`process-traces` 整树），这两类不算新洞。
- **风险最高：`frontend.ast_record` / `frontend.ast_snapshot`**。理由三条，都是读数：① 任何 `.cml` 的新增**或注释编辑**都会让它变味（本页 ⑦ 是实测）；② 快层读不到（`tier = "slow"`）；③ 唯一会看见它的是晋级/全层读数——今晚已为它付过两次（11 行缺失、`bd16aced5a` 与我枝各补一次）。下一批只要再带一个 `.cml`，同样的事情会第三次发生。
- **次高：`reports-index`**（读者看的页面索引，已落后 2 页且无读者）与 **`doc-links --source-line-citations`**（只在 release gate 里，红着会拦发布）。
- 本页不修清查发现的任何一处（`coverage-table` 重生成/接线、`reports-index` 重生成、2 处符号引用、`model.cml` 重生成）都写成卡，等决策者建；我自己枝上弄出的痕迹与记录已在本枝修完（⑦）。