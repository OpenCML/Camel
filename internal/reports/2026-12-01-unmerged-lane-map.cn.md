# `lane/` 下未合枝：能不能进批二

**所读提交**：`4631530821`（`git fetch` 后的 `origin/integration`），`git status --porcelain -uall` 在工作树 `/home/zjwei/camel-work/cap542` 上 **0 行**。
**性质**：只读清点。没有开枝以外的新枝、没有 rebase、没有构建、没有推送、没有改任何枝；本页是唯一新增。
**范围**：`git for-each-ref --format='%(refname:short)' refs/heads/lane/` 共 **48** 条，其中 `origin/integration..<branch>` 非空（未合）的是 **29** 条。差的那一条是 `lane/commit-check-census`：`ahead=0`，它的读数已经在 integration 里（`git rev-list --count origin/integration..lane/commit-check-census` = `0`）。

**每列确切来源**（都可重跑）：

```
枝 / ahead          git for-each-ref --format='%(refname:short)' refs/heads/lane/
                    git rev-list --count origin/integration..<branch>
末笔               git log -1 --format='%ad | %s' --date=format:'%Y-%m-%d %H:%M' <branch>
归类               git diff --name-only origin/integration...<branch> 的路径集合
疑似副本           git log <each commit> | git patch-id --stable 的集合交集；
                   外加 git diff --name-only 的文件集 Jaccard（>=0.5 才列）
生成物             git diff --name-only origin/integration...<branch> 与
                   scripts/generated-files.json 的 registered 列表 + test/plans/feat/parse/golden/ast_hashes.txt
                   + docs/diagnostics.md（协调者点名的那个）比对
cherry             git cherry origin/integration <branch>，`+` = 未进 integration，`-` = 同 patch 已在 integration
```

**patch-id 全量比对的结果**：29 条枝两两比，**只有一对**有共同 patch —— `lane/ssa-branch-carry-tuple` 与 `lane/ssa-branch-carry-tuple-d`，`shared=3/3`（`-d` 是原枝换底到 `a160d8b60eb7` 的那份，文件集 Jaccard = **1.00**）。其余 28 条之间**没有一笔 commit 是同一 patch**，所以"副本"这个词下面只用"疑似"，并且给出依据。

## 一、表（29 条，按枝名排序）

| 枝 | ahead | 末笔（时间 / 标题） | 动到哪（归类） | 疑似副本 | 生成物 | cherry |
|---|---|---|---|---|---|---|
| `lane/block-identity` | 1 | 2026-11-30 19:57 runtime: a block's identity is its content, and a case says so | **只动 test/**（`test/plans`、`test/cases`、`test/plan-selection.json`；无 src） | — | — | +1/−0 |
| `lane/cc-capture-table` | 9 | 2026-11-30 21:42 benchmarks/rq3/capture: read the episode loop again without the graph break, as a rewritten form | **只动 benchmarks/**（`benchmarks/rq3`，9 文件 +822） | 疑似 `lane/cc-coverage-table` 的同族（都在 `benchmarks/rq3/capture`，但 patch-id 无交集） | — | +9/−0 |
| `lane/cc-coverage-table` | 1 | 2026-12-01 00:16 benchmarks/rq3/capture: read two public programs' run-length loops in the language | 混合：`benchmarks/rq3` + `test/plans`（14 文件 +1102） | 疑似 `lane/cc-capture-table` 的同族（文件集 Jaccard 0.64） | **带生成物 ⇒ 落地前重出**：`ast_hashes.txt` | +1/−0 |
| `lane/cc-eval-readings-c1` | 1 | 2026-11-30 23:15 benchmarks: the C1 reading measured as the H2 row in one window | 混合：`benchmarks/rq2` + `test/plans`（2 文件 +671） | — | — | +1/−0 |
| `lane/devices-warning` | 1 | 2026-11-30 19:32 devices-warning: the device is named by its ordinal, and a run that falls back says so once | 混合：**动 src/**（`src/stdlib`）+ `docs/cli.md`、`docs/cli.cn.md`、`docs/design` + `test/`（11 文件 +363/−10） | — | **带生成物 ⇒ 落地前重出**：`ast_hashes.txt` | +1/−0 |
| `lane/e8-heldgraph` | 1 | 2026-11-30 19:24 w2-e8-commit: benchmarks: the E8 commit section has a program to be timed on | **只动 benchmarks/**（`benchmarks/e8-commit`，2 文件 +235） | — | — | +1/−0 |
| `lane/edit-block-g` | 3 | 2026-11-30 21:04 gct, gir: a headed block's value is marked, and a call's argument declares its type | 混合：**动 src/**（`src/compile`）+ `test/cases`、`test/plans`（13 文件 +234/−6） | — | **带生成物 ⇒ 落地前重出**：`ast_hashes.txt` | +3/−0 |
| `lane/editview-commit` | 2 | 2026-12-01 02:33 graph: a block that edits nothing still answers for the type its position writes | 混合：**动 src/**（`src/kernel`、`src/stdlib`）+ `test/plans`（3 文件 +23/−8） | **已是副本**：两笔与 `lane/editview-c-m1` 同一 patch（见 §三） | — | **+0/−2（全被吃掉）** |
| `lane/exec-plan-counters` | 1 | 2026-11-30 19:51 execute: the plan counters and the record share are read and written by every worker | **只动 src/**（`src/stdlib`，2 文件 +37/−18） | — | — | +1/−0 |
| `lane/export-model-one-road` | 1 | 2026-11-30 22:47 onnx: one road to a model -- the pass translates the function it is handed | 大混合（146 文件 +913/−1548）：`benchmarks/`（15 个目录）、`docs/`（cli、stdlib-reference、technical、test-plans）、`examples/ml`、`internal/exemplars`、`scripts/check-plan-refs.mjs`、**`src/stdlib`**、`test/` | — | **带生成物 ⇒ 落地前重出**：`docs/stdlib-reference.md` + `ast_hashes.txt` | +1/−0 |
| `lane/find-race-lowering` | 1 | 2026-11-30 19:26 each, find and race: the forms are one EACH, joined by First and Fastest | 大混合（48 文件 +850/−47）：**动 src/**（`src/compile`、`src/kernel`、`src/parse`、`src/stdlib`、`src/tools`）+ `docs/language`、`scripts/check-grammar.mjs`、`scripts/context-keywords.mjs`、`test/cases`、`test/passes`、`test/plans` | — | **带生成物 ⇒ 落地前重出**：`ast_hashes.txt` | +1/−0 |
| `lane/misc-cmake-verify-deps` | 1 | 2026-11-30 20:31 cmake: the rewrite module asks the verifier directory for its sources, so a subset build has them | **只动 src/**（`src/stdlib`，2 文件 +19/−6） | — | — | +1/−0 |
| `lane/module-ref` | 1 | 2026-11-30 17:42 test: a module's pass is a value, by its module and its name | **只动 test/**（`test/cases`、`test/plans`，3 文件 +38/−1） | — | **带生成物 ⇒ 落地前重出**：`ast_hashes.txt` | +1/−0 |
| `lane/native-decl-unloaded-badalloc` | 2 | 2026-11-30 19:06 test: taking a pass that states its resources as a value is refused by name | 混合：**动 src/**（`src/compile`、`src/kernel`）+ `docs/diagnostics.md` + `test/`（13 文件 +164/−5） | — | **带生成物 ⇒ 落地前重出**：`docs/diagnostics.md` + `ast_hashes.txt` | +2/−0 |
| `lane/opt-inline-effect-chain` | 1 | 2026-11-30 21:19 opt: the inliner hands the call's chain place to the node the spliced body leaves | **只动 src/**（`src/kernel`，1 文件 +29/−2） | — | — | +1/−0 |
| `lane/opt-inline-vjp-tag` | 1 | 2026-11-30 21:30 opt: both inliners read the same fact and leave a call of a rule-declaring function | 混合：**动 src/**（`src/kernel`、`src/stdlib`）+ `test/`（7 文件 +197/−3） | — | **带生成物 ⇒ 落地前重出**：`ast_hashes.txt` | +1/−0 |
| `lane/pass-as-function-jit-with-arguments` | 1 | 2026-11-30 23:39 jit: a call of a tagged function that binds `with` is compiled, not skipped | 混合：**动 src/**（`src/stdlib`）+ `test/`（7 文件 +145/−21） | — | **带生成物 ⇒ 落地前重出**：`ast_hashes.txt` | +1/−0 |
| `lane/pass-as-function-step4` | 1 | 2026-12-01 00:49 pass: read `std::profile opstats` through the declaration | 混合：**动 src/**（`src/kernel`、`src/tools`）+ `test/plans`（4 文件 +39/−23） | **已是副本**：与 `lane/step4-m1` 同一 patch（见 §三） | — | **+0/−1（全被吃掉）** |
| `lane/pass-as-function-tangent-arr` | 5 | 2026-11-30 20:34 test: the collecting loop's reverse is stopped as a column of arrays | 混合：**动 src/**（`src/kernel`、`src/stdlib`）+ `test/plans`（10 文件 +804/−59） | — | — | +5/−0 |
| `lane/prl-map-fault-order` | 1 | 2026-12-01 01:00 test: pin a prl run's fault to program order, at every width and against a later fault that finishes first | **只动 test/**（`test/cases`、`test/plans`，3 文件 +125/−1） | **已是副本**：与 `lane/prl-map-m1` 同一 patch（见 §三） | **带生成物 ⇒ 落地前重出**：`ast_hashes.txt` | **+0/−1（全被吃掉）** |
| `lane/ssa-branch-carry-tuple` | 3 | 2026-12-01 01:28 test: the two shapes the older branch join pinned, which the landed one does not | 混合：**动 src/**（`src/compile`）+ `test/cases`、`test/plans`（11 文件 +260/−7） | 与 `-d` **同一份**（patch-id 3/3、Jaccard 1.00） | **带生成物 ⇒ 落地前重出**：`ast_hashes.txt` | +3/−0 |
| `lane/ssa-branch-carry-tuple-d` | 3 | 2026-12-01 01:28 test: the two shapes the older branch join pinned, which the landed one does not | 同上（11 文件 +260/−7） | **是本枝的换底副本**（`a160d8b60eb7` 上重放） | 同上：`ast_hashes.txt` | +3/−0 |
| `lane/ssa-loop-carried` | 1 | 2026-11-30 21:27 gir: a loop head carries the value its body reads, and an arm with a loop in it refuses its `var` | 混合：**动 src/**（`src/compile`）+ `test/plans`（7 文件 +210/−27） | — | — | +1/−0 |
| `lane/ssa-residue` | 1 | 2026-11-30 23:26 ssa: the residue readings and the shapes they pin, as one record | 大混合（32 文件 +1697/−124）：**动 src/**（`src/compile`）+ `internal/reports` + `test/` | — | **带生成物 ⇒ 落地前重出**：`ast_hashes.txt` | +1/−0 |
| `lane/tools-bench-selection` | 1 | 2026-12-01 01:49 test: a change under benchmarks/ selects the smoke plan | **只动 test/**（`test/plan-selection.json`，1 文件 +5；改的是选择规则，不是用例） | — | — | +1/−0 |
| `lane/var-paths-field-root` | 1 | 2026-11-30 20:52 gir: the cell a `var` argument stands in is made from the root of the place | **只动 src/**（`src/compile`，1 文件 +11/−3） | — | — | +1/−0 |
| `lane/var-paths-top-level-var` | 4 | 2026-12-01 01:31 tests: four entries pin the rule that made their mechanism unreachable | 大混合（91 文件 +642/−2708）：**动 src/**（`src/compile`、`src/kernel`）+ `benchmarks/parallel`、`benchmarks/rq3`、`docs/diagnostics.md`、`scripts/plan-inventory.mjs`、`test/` | 疑似 `lane/varpaths-m1` 的同源（文件集 Jaccard **0.98**，91/91 同一批文件；patch-id 无交集，内容不同） | **带生成物 ⇒ 落地前重出**：`docs/diagnostics.md` + `ast_hashes.txt` | +4/−0 |
| `lane/varpaths-m1` | 6 | 2026-12-01 02:36 Do not carry the defect record: the box read through a captured handle is still wrong | 大混合（91 文件 +644/−2732）：同上再加 `internal/work` | 疑似 `lane/var-paths-top-level-var` 的同源（Jaccard 0.98） | **带生成物 ⇒ 落地前重出**：`docs/diagnostics.md` + `ast_hashes.txt` | +6/−0 |
| `lane/w7-crosslang` | 6 | 2026-12-01 00:12 benchmarks/rq1/crosslang: the C++ column reads the printed source and nothing else | **只动 benchmarks/**（`benchmarks/rq1`，4 文件 +401） | — | — | +6/−0 |

## 二、结论三句

**① 可进批二的有 6 条**（`+1` 或 `+2`、且**不动 `src/`**）：
`lane/block-identity`、`lane/cc-coverage-table`、`lane/cc-eval-readings-c1`、`lane/e8-heldgraph`、`lane/module-ref`、`lane/tools-bench-selection`。

其中三条带生成物、落地前要重出（不是不能并，是并完要跑一次重出）：
- `lane/cc-coverage-table`、`lane/module-ref` 带 `ast_hashes.txt` ⇒ 按 `scripts/generated-files.json` 的说明，这一份**不在自动重出之列**（要用构建出来的编译器录），所以并进去之后要补一次 `--update-ast-hashes`；
- 另外三条（`block-identity`、`cc-eval-readings-c1`、`e8-heldgraph`、`tools-bench-selection`）不带生成物，可直接并。

另有 **2 条只动 `benchmarks/`、笔数超过 `+2`**：`lane/cc-capture-table`（+9）、`lane/w7-crosslang`（+6）。它们**没有 src、不会红**，如果你的批二口径是"只动 tests/docs/benchmarks"，这两条可以并，只是不是 `+1/+2`；按你给的字面口径我没把它们算进上面 6 条。

**② 必须逐辆看读数的是 17 条**（带 `src/`，按目录分组）：
`src/compile` 一族 —— `lane/edit-block-g`、`lane/ssa-branch-carry-tuple`(与 `-d` 同一份)、`lane/ssa-loop-carried`、`lane/ssa-residue`、`lane/var-paths-field-root`；
`src/kernel` 一族 —— `lane/opt-inline-effect-chain`（1 文件）、`lane/opt-inline-vjp-tag`、`lane/pass-as-function-tangent-arr`、`lane/native-decl-unloaded-badalloc`；
`src/stdlib` 一族 —— `lane/exec-plan-counters`、`lane/misc-cmake-verify-deps`、`lane/pass-as-function-jit-with-arguments`、`lane/devices-warning`；
跨目录的大车 —— `lane/export-model-one-road`（146 文件，含 `src/stdlib` 与 `benchmarks/` 全线重钉）、`lane/find-race-lowering`（48 文件，`src/` 五个目录 + `scripts/`）、`lane/var-paths-top-level-var` 与 `lane/varpaths-m1`（各 91 文件，同源两份，**只能取一份**）。

**③ 疑似副本或已被吃掉的有 5 条**：
- **已被吃掉（`cherry +0`，一笔都不剩）**：`lane/editview-commit`（两笔 = `lane/editview-c-m1` 的 `584f5e6f7d`、`45f3443a63`）、`lane/pass-as-function-step4`（= `lane/step4-m1` 的 `7c720c5c42`）、`lane/prl-map-fault-order`（= `lane/prl-map-m1` 的 `e3463bc713`）⇒ 按你的口径"`-` 多于 `+` 的判存档删"；
- **真副本**：`lane/ssa-branch-carry-tuple-d` 是 `lane/ssa-branch-carry-tuple` 的换底重放（patch-id 3/3 全同）⇒ 两条只留一条（我留下的那份是 `-d`，因为它已经换底到 `a160d8b60eb7`，原枝停在 `558fc4a6e8` 的旧基上）；
- **疑似同源（不是同一 patch，但同一批 91 个文件、内容不同）**：`lane/varpaths-m1` 与 `lane/var-paths-top-level-var` ⇒ 判断题交给你：先看哪一份的读数新，另一份存档。

## 三、那三条"已被吃掉"的证据（逐笔标题对得上）

```
lane/editview-commit
  e24e4b1a  graph: a block that edits nothing still answers for the type its position writes
    upstream 584f5e6f7d  （合并在 c53d54a412 Merge lane/editview-c-m1 into integration）
  e7b9c23c  probe: the block whose type is stated outside it is a criterion, not a marked reading
    upstream 45f3443a63  （同上）
lane/pass-as-function-step4
  d373fbc7  pass: read `std::profile opstats` through the declaration
    upstream 7c720c5c42  （合并在 d8744dd4ea Merge lane/step4-m1 into integration）
lane/prl-map-fault-order
  60dc206d  test: pin a prl run's fault to program order, at every width and against a later fault that finishes first
    upstream e3463bc713  （合并在 886d602435 Merge lane/prl-map-m1 into integration）
```

三条枝的标题与 upstream 的标题**逐字相同**，`git cherry` 也把它们的每一笔都标成 `-`，这与"同一 patch 已经在 integration 里"是同一个结论的两条证据。

## 四、注意事项（不影响上表，落地时会碰到）

1. 本页落在 `internal/reports/` 下，而 `internal/reports/README.md` 是 `scripts/generated-files.json` 登记的生成物（`node scripts/reports-index.mjs --write`）。按"只新增这一页"的边界，**我没有重出索引**；并进 integration 前跑一次那个命令即可。
2. `ast_hashes.txt` 的冲突不能由 `scripts/merge-batch.mjs` 自动解决（它明确不在这张表里），并完要按新树重录：`node scripts/check-ast-hashes.mjs --update`（需要构建好的编译器）。
3. `lane/cc-capture-table` 与 `lane/w7-crosslang` 只动 `benchmarks/`。integration 上的 `test/plan-selection.json` 已经对 `benchmarks/rq1/`、`benchmarks/rq2/`、`benchmarks/rq3/`、`benchmarks/parallel/` 四个子目录有规则（选中 `feat/benchmarks/smoke.plan.toml`），所以这两条**今天就有计划可选**、`-AsMerge` 能出 `.lane`；`lane/tools-bench-selection` 那一笔加的是**更宽的 `benchmarks/`** 规则（整个 `benchmarks/` ⇒ smoke），落它之前其余 `benchmarks/` 子目录的枝没有选择、`-AsMerge` 会拒跑。
4. 表里"末笔"的时间是**commit 作者时间**（`%ad`），不是检入时间；两条枝时间相同但内容不同时，用 `git cherry` 与 patch-id 判断，不用时间。