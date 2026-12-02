# 账：一个离散值的切量被当成 `()` 交进要 `int[...]` 的形参

**性质**：只读账、不改代码；归「程序变换子代理 · 通用走图」，本页只给事实（复现、原文、不变量、路径、范围）。**不许据此改语义**，修法归那一路。


只读账，不改代码。归「程序变换子代理 · 通用走图」，我这份只负责给事实。

## 1 基上复现（未改动的 `a6c9c51903`）

- 树：`D:\Projects\Camel-wt\rules-transpose`，`git checkout a6c9c51903`（detached，`git status --porcelain` 只有一条 untracked 的探针计划）
- 命令（原样）：

```
& "<wt>\internal\tools\camel-remote.ps1" -Path "<wt>" `
    -Plan 'test/plans/feat/modules/probe_discrete.plan.toml' `
    -Tier all -Jobs 2 -NoGpuWatch -QueueOnTreeLock -SlotWaitSeconds 7200
```

- 探针计划只有一条：`case = "../../../cases/modules/autodiff/discrete_zero.cml"`，`args = ["${case}", "${run_nvm}"]`，`expect_exit = 0`
- 结果 `[FAIL] probe_discrete.runtime.nvm 591.40 ms`，exit 1
- stderr 原文（用 `-FetchFile fail/probe_discrete/probe_discrete.runtime.nvm/stderr.txt -FromThisRun` 拉回，非摘要截断版）：

```
():?:?: [Error]: Pass 'std::nvm' failed with an internal error: Runtime graph
'jvp_of_one_hot_loss__first_with_as_param' breaks its edge invariants (1 violation(s)):
graph 'jvp_of_one_hot_loss__first_with_as_param' node 6 (10): passes a () as ordinary
argument 2 of 'jvp_of_label_rows', which takes a int[...]. The pass gave up without a
diagnostic of its own: it built or was given a graph it cannot handle, which is a defect
of the compiler rather than of the program. Try the pipeline without this pass or with
the passes in another order, and report the program together with the pass list.
(name=RuntimeDiag::PassInternalError, code=0x0400000C)
```

同一段 stderr 在我后续三处法则改动（`idx_take` 开rank、`pow` 广播系数、`log_softmax` 缺轴、`zeros_like` 转置）之后一字不差地复现 ⇒ 与该改动无关。

## 2 被破坏的不变量（原句与位置）

- 不变量原句（`src/kernel/runtime/graph_edges.cpp` 文件头注释，出处 `docs/design/graph-store 5.4`）：

  > the types agree along the edges: what a node produces has the type its readers need

- 打出这句话的两处：
  - `src/kernel/runtime/graph_edges.cpp:1061` — `"passes a {} as {} argument {} of '{}', which takes a {}"`
  - `src/kernel/runtime/graph_edges.cpp:1130` — `"Runtime graph '{}' breaks its edge invariants ({} violation(s)):"`
- 诊断名与词条：`RuntimeDiag::PassInternalError`（`src/kernel/diagnostics/registry.tsv:495`），词条原话：

  > The pass gave up without a diagnostic of its own: it built or was given a graph it cannot handle, which is a defect of the compiler rather than of the program.

- 换句话说：**不是程序写错**，是变换自己建出了一张自己的边检查都不认的图。

## 3 哪条路径、哪个函数

- 提交这张图的 pass：`std::nvm`（后端的图提交点），不是在 `split`/`transpose` 里当场抛的。
- 图名：`jvp_of_one_hot_loss__first_with_as_param`；违规节点 `node 6 (10)`。
- 出事的调用：节点 6 调 `jvp_of_label_rows`（被变换过的 callee），**普通参数 2** 被交进去的值是 `()`（空元组），而这个形参的类型是 `int[...]`。
- 被调的函数（用例原文 `test/cases/modules/autodiff/discrete_zero.cml`）：

```
with <m: Model>
func label_rows(labels: i64[...]) => float {
    let oh = one_hot(labels, 3)
    return float(sum(m.weights * oh))
}
```

  调用方是 `one_hot_loss`：`label_rows<m>(m.labels)`，`m.labels` 是 `with` 参数上的 `i64[...]`，处在被微分的区域里。
- 形状结论：一个**没有切空间的离散值**（`i64[...]`）在走图里被提升成了一套「值 + 切量」的签名，切量位却被填成 `()`，而位子的类型是原值自己的类型 `int[...]` ⇒ 边检查判类型不一致。
- 与设计原则的关系：9.9「离散值的导数为零是定义」。这里不是"零没算对"，是**零没被建成那个类型的值**（`()` 不是 `int[...]` 的零）。

## 4 出现在哪些用例

- `discrete_zero.runtime.nvm`（基上与当前树都复现，见 §1）。
- `discrete_zero.macro.nvm` **不是**这一条：那条先撞 `tensor:where` 的形态问题（`READING_REFUSAL … uri":"tensor:where"`），还没走到这里。
- 其余用例**未测**：凡"`i64[...]` 的 `with` 参数经过一个 callee 进入 `with_grad` 区域"的程序应同形，但我只读到了这一条，不猜别的名字。

## 5 我不做的事

- 不修。修法在「通用走图」里（提升签名不该给无切空间的值留切量位，或者调用点该交那个类型的零而不是 `()`），属该子代理的账；我这份只给复现与定位。