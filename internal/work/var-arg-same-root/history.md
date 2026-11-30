# var-arg-same-root

## 2026-11-30T16:29+08:00 立项（`lane-stdlib-reds` 交回 + 我的裁定）

原则 198（`docs/design-principles.cn.md`）：`var` 形参是"传入值、传回新值"，`f(a[i])` 写回 `a[i]`；**"同一次调用里两个 `var` 实参以同一个名字开头，是编译错误（重复的写回目标；下标运行期才知道，所以按根判）"**。此前**没有实现**：`f(a, a)` 今天编译通过并运行（`lane-stdlib-reds` 手动跑原文，`std::fvm` 打印 `2`）。

**实现**（`builder_call.cpp`，`isVar` 分支，`passArgument` 之前一个集合）：
- 判定键 = **实参路径的根名**：`rootOf` 取路径里第一个程序写的名字（`DREF` 名字截到 `[` 或 `.` 之前），跳过 `__idx__` 这类算子名；
- 重复 ⇒ 报 `SemanticDiag::VarArgumentSameRoot`（`0x000222`、severity **error**、正文照原则 198）+ `throw BuildAbortException()`；
- 诊断条目由 `node scripts/diagnostics-catalog.mjs --write` 生成（手改会被构建判"与 registry 不一致"）；`docs/cli.cn.md` 不改（那张表是效应/流水线的**警告**表）。

**真跑原文**：`combine(xs[0], xs[1])` → `error[SemanticDiag::VarArgumentSameRoot]: This call writes back into 'xs' twice.`；`combine(a, a)` → `… into 'a' twice.`；`combine(a, b)` → 无输出 rc 0。字段路径 `f(v.a, v.b)` 无可靠结构体语法，未实测，按同一根判定覆盖。

**与既有用例的第一次正面冲突**：`test/cases/linear/byref/var_param_reference.cml:119` 的 `both(e, e)` 期望 exit 0 ⇒ 新红 `var_param.default`/`var_param.fvm`。**裁定：改用例、不收窄检查**（原则优先；那行只是顺带用到 `var` 位置）——改成 `both(e, f)` 并在上方注明理由，期望文本一字不动。

**顺带确认**：`test/plans/feat/compile/var.plan.toml:270-291` 的 `var.unused_assigned_value_is_a_dropped_value` 已是"没人读的 `var` 赋值不报 `IgnoredSideEffect`"那条（`expect_output_not_contains`），不需要新写；`IgnoredSideEffect` 的"真触发形状"未找到，记一笔不造。

## 2026-11-30T17:35+08:00 口径定案：`exit-path-crash` 的 20 笔里 18 笔不是本事项的活（选 A）

`lane-stdlib-reds` 交回前自查发现：枝 `lane/exit-path-crash@fd5ed3a8bd` 相对 `86bf37b860` 的 **20 笔里只有 2 笔属于本事项**（`e082f91707` 判定复用、`fd5ed3a8bd` 页面重做），其余 18 笔是**"图编辑 / exit-path"那件事**（`src/kernel`、`src/stdlib`、`test/cases`、`docs/design`、`internal/reports`）。

**我按 subject 逐条核过**：18 笔里 **17 笔的 subject 与 `lane/iv-block-commit@68178d9c7c` 上的完全相同**（`graph: commit_of is gone…`、`graph: exit hands out a node…`、`inline(at, fn, args…) binds an argument list by position` 等），第 18 笔 `50ba6dc15f` 整笔只改 `internal/reports/`，内容已由 `6c377c28fc` 随文档批落进尖。⇒ **18 笔是同一件事的另一份拷贝**，且带记录页提交本来也会被 `merge-batch` 新规①整枝跳。

**定案 A**：`git rebase --onto aaad474430 86bf37b860 lane/exit-path-crash` 只留 2 笔；18 笔落掉不算丢东西。**代价**：`efcfe319b8`（宽 AST 记录）随 18 笔落掉 ⇒ `ast_hashes.txt` 会对被落掉的用例留陈旧行，换底后跑一次 `-Check ast-hashes`（解析层轻量检查，**冻结期允许**）重录到 `0 stale`，只录 `test/` 下的用例。

**同轮只读结论**：`aaad474430` 没动 `src/compile/src/gir`、没动 `src/stdlib/std.cml`，也没动 `var_reference.plan.toml`/`var_param_reference.cml` ⇒ 换底不会动那 30 条派生期望；换底后若 `--changed` 变红，按"别的原因"查，不先怀疑期望。

**教训（r31 的真实样本）**：一条枝上出现"同一件事的另一份拷贝"时，先按 subject/补丁比**另一条枝是否已交付**，再决定"rebase 落掉"还是"压合"——压合会把两件事的说明搅在一起，B 方案就是这么坏的。
