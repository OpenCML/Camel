# 合并前的痕迹表：`lane/*` 逐条跑 `check-process-traces`

> **排一批合并之前，先跑一遍这张表：它说哪条枝带着过程痕迹进来、几处、`文件:行`，以及该谁擦。**

过程痕迹（`refactor stage 2.3`、带日期的裁定、枝名、`task-<n>`、提交 hash、"以前是 X 现在改成 Y"的叙述）在
`scripts/check-process-traces.mjs` 里有确切定义。合并位替人擦痕花的是**排批时才发现**的时间；这张表把它挪到
**排批之前**。

## 做法（只读，不改任何枝）

一条专用工作树，逐条检出待查枝的尖，对**该枝自己的提交**跑 `--list`：

```powershell
$repo = 'D:\Projects\Camel-wt\misc'          # 任一条基于 integration 的工作树
$tmp  = 'D:\Temp\trace-scan'                 # 一次性
git -C $repo worktree add --detach $tmp origin/integration
foreach ($b in (git -C $repo for-each-ref --format='%(refname:short)' refs/heads/lane/*)) {
    if ((git -C $repo rev-list --count "origin/integration..$b") -eq 0) { continue }
    $tip = (git -C $repo rev-parse $b).Trim()
    $mb  = (git -C $repo merge-base origin/integration $tip).Trim()
    git -C $tmp checkout --force --detach $tip
    node "$repo\scripts\check-process-traces.mjs" --root $tmp --range "$mb..$tip" --list
}
git -C $repo worktree remove --force $tmp; git -C $repo worktree prune
```

`--list` 只要求读数、不判红（退出 0），所以整轮不会因为某条枝带痕而中断。

## 口径：主列用 `merge-base..<枝>`，不要用 `origin/integration..<枝>`

`--range a..b` 的语义是**从 `a` 到 `b` 的 diff 里新增的行**。用两点 `origin/integration..<枝>` 时，一条
**落后** integration 的枝会把 integration 自己**删掉**的行读成"新增"：

```
$ git diff origin/integration lane/stale-rows -- test/plans/feat/transforms/compositions.plan.toml
-known_fail_owner = "(nested-b)"
+known_fail_owner = "lane-grad-form"
```

integration 侧已把四行 `lane-grad-form` 换成 `(nested-b)`；老枝的树里还是旧值，于是两点方向成了 "+新增"，
**18 条落后枝各报 4 处假阳性**（同一批四条 `known_fail_owner`）。换成三点口径（`<merge-base>..<tip>`）后这
18 条全是零。

⇒ 规矩：**问"这条枝自己要合进来什么"就用 `merge-base..<tip>`；两点只用来回答"这棵树和 integration 现在差
什么"，而那个问题永远包含"integration 变过什么"**——两个数不是升与降，是两个问题。

## 2026-11-29 夜间这一轮的读数

`lane/*` 共 45 条，其中 26 条有未合提交；按自身提交口径，5 条带痕，21 条零痕。

| 枝 | 笔数 | 痕迹数 | `文件:行` | 谁擦 |
|---|---|---|---|---|
| `lane/canonical-walk-termination` | 1 | 1 | `scripts/collect-out.js:402`（注释里引了提交 hash） | 该枝作者 |
| `lane/jit-compile` | 6 | 1 | `test/plans/feat/opt/jit_compile.plan.toml:5`（`desc` 里写步骤号与带日期的计划页路径） | 该枝作者 |
| `lane/knownfail-vmap-call` | 1 | 3 | `test/plans/feat/transforms/compositions.plan.toml:33`、`:34`、`:38`（日期叙述、提交 hash、`known_fail_owner` 里写枝名） | 该枝作者 |
| `lane/rename-resnapshot` | 1 | 6 | `test/cases/modules/rename/identity.mjs:11`、`:17`、`:18`；`test/plans/feat/modules/rename_identity.plan.toml:20`、`:21`、`:22`（提交 hash、日期、带日期的问题页与行号） | 该枝作者 |
| `lane/ssa-path` | 8 | 1 | `src/compile/src/gir/ssa_lowering.h:30`（`Corrected <date>.`） | 该枝作者 |

零痕（可直接合）：`lane/cc-forward-backward`、`lane/diagnostic-recipe`、`lane/editview-block-b`、
`lane/fact-value-not-data`、`lane/gate-without-a-wait`、`lane/gauge-entry-value`、`lane/hooks-exec-bit`、
`lane/inline-splice-order-edge`、`lane/inliner-copy-inherits-waits`、`lane/json-arg-diagnostic`、
`lane/memory-exhausted-says-reserved`、`lane/onnx-run-squashed`、`lane/oper-no-record`、
`lane/plan-launch-own-root`、`lane/prl-step3`、`lane/process-trace-field-domain`、`lane/run-is-a-pass`、
`lane/scheduler-pass-diagnostic`、`lane/stale-rows`、`lane/stdlib-example-reduce-int`、`lane/tail-let-position`。

## 擦痕时容易踩的四个坑

1. **`known_fail_owner` 不能擦成占位词**：`test/tools/run-tests.mjs` 的 `OWNER_PLACEHOLDERS` 会拒绝
   `unassigned`、`tbd`、`nobody`、`待定` 这些；合法的中性写法是**说明谁负责的那件事**，例如
   `"the \`pullback\` pass's rule for a call of a function value (\`stdlib/autodiff/pullback.cpp\`)"`，
   既不带枝名、也不带日期和页码。
2. **只改注释与描述文本**，别动断言与判定含义；改完再跑一次 `--list` 证明零痕。
3. **提交后再验**：`--range` 读的是范围内**提交的树**，工作区里改完还没提交时，检查器仍在旧内容上报红。
4. **`coverage-table --check` 现在在 integration 上本来就是红的**（`test/selection/coverage-table.json`
   里记的 `files` 输入与现树生成值不一致），所以它红**不能**当作"我擦坏了什么"的证据；该表是否重新生成
   （`node scripts/coverage-table.mjs --tier fast`）由排批的人决定。
## 2026-12-08：一夜两次"枝没错、注释触发钩子"

同一晚两条枝被同一条钩子挡住，**内容都没问题**，只是新加的注释里写了沿革：

| 枝 | 被点 | 原文 | 处置 |
|---|---|---|---|
| `lane/release-0-3-0-build-tree-per-slot-rebased` | `internal/tools/camel-remote-args.test.ps1:392`、`camel-remote.ps1:5347` | 两句 `used to be`（"It used to be exported beside the…" / "It used to be echoed once, here,"） | 改成现在时、**amend 同一笔**，sha `167392c078` → `6544f1b8c3` |
| `lane/prl-each-no-fallback` | `test/cases/para/core/unordered_foreach_timing.cml:8` | `The repetition used to be a call of unordered_foreach; each is the same promise` | 车主改成现在时、amend，合并位重取 |

**两条的代价都不是"改代码"，是"一次排队往返"**——而 `merge-batch` 对这两种情形的报法是同一个 `skipped`，**读起来像"内容有问题"**。

**口径（写给车道，也写给合并位）**：
1. **车道**：注释写**现在是什么**，不写**以前是什么**；交回前跑一次
   `node scripts/check-process-traces.mjs --root . --range <merge-base>..HEAD`，要 `no trace in the lines added`，
   再跑 `check-process-traces-commits.mjs` 要 `0 with traces`。
2. **合并位**：看到 `skipped`、原因是 `its added lines carry process traces`，**默认判"车主改注释"，不判"内容有问题"**；
   **不许绕过钩子、也不许替人改写内容**——一句话把 `文件:行` 原文交给车主。
3. **一句更一般的**：**"沿革叙述"是最容易被写进注释、也最容易被自己忽略的一类痕迹**——它读起来像在解释代码，
   实际上在记录"谁在什么时候改了什么"。
