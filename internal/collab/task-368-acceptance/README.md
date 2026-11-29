# C7 的验收用例：写好、未跑，而 `lane/onnx-run` 的那三个名字今天已经在尖端

这三份用例是 C7 的验收面（一正两负）。**它们现在是草稿，但它们等的东西已经到位**：`onnx::model` /
`onnx::save` / `onnx::run` 今天由 `src/stdlib/onnx.cml:82`（`save`）、`:100`（`model`）、`:117`（`run`）
导出，引入它们的那一笔是 `44daab0065`（2026-11-28，"C7 -- the migration to `Model<F>`, in one commit"）——
不是当时那条 `lane/onnx-run`：那条枝的两批在 `504d8fbc46`（薄壳）与 `601873fa3d`（动态轴）合进来，
前者被 `9c6f270c87`（2026-11-28）撤回；而 `lane/onnx-run` 这个 ref 今天**已不在本仓的 refs 里**
（2026-11-29 核于 `ddb4fb24db`：`git log lane/onnx-run` = `unknown revision`，只剩
`backup/onnx-run-pre-rebase-20261128` 与标签）。所以：

- 判据当年挂在"那条枝入尖端之后的读数上"；**条件已满足**，挂的对象改成上面三个导出行；
- 剩下的一步是照着原计划把它们移到 `test/cases/modules/onnx/`、条目贴进
  `test/plans/feat/modules/onnx.plan.toml`，再当场取读数——**这一步还没有人做**。

## 一正

`model_mlp_run.cml`：两层 MLP，权重是**捕获**的（`with <p: Mlp>` 的聚合），不是形参；
`let m = onnx::model(f, ex)` 把函数译成模型值；`x->onnx::run<model: m>` 交 ORT 跑；
`direct` 与 `viaRuntime` 两个值逐值相同、且两个数都打到 stdout。

计划条目（入尖端后按这条结构写）：

```toml
[[tests]]
name = "model_mlp_run"
kind = "behavior"
case = "../../../cases/modules/onnx/model_mlp_run.cml"
backends = false
args = ["${case}"]
expect_exit = 0
expect_stdout_contains = ["same"]
```

## 两负

- `model_refuses_unmapped_op.cml`：函数体里有一个没有 ONNX 降级的节点 ⇒ `model` 走**原有**
  拒绝诊断（与 `export_model` 同一张表、同一句），位置在**函数体**那个节点上，不在 `model(`
  调用处。入尖端后把拒绝原文写进 `expect_stderr_contains`（照 `export_unsupported` 条目）。
- `run_without_ort.cml`：ORT 不可用 ⇒ `run` 交回**错误值**，程序不崩、不写错答案。
  计划条目用一个 `envs` 把加载路径指到不存在的文件（名字以 `lane/onnx-run` 读的那个
  环境变量为准：读 `src/stdlib/onnx/ort_library.h`）。

## 为什么没直接放进 `test/cases/`

放进去而没有实现 ⇒ 这两条恒红；按车道规矩不许用 `known_fail` 盖住，所以留在
`internal/collab/` 当草稿，入尖端时机械搬过去。