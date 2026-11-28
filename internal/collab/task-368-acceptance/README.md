# C7 的验收用例：写好、未跑、等 `lane/onnx-run` 进尖端

这三份用例是 C7 的验收面（一正两负）。**它们现在是草稿**：`onnx::model` / `onnx::save` /
`onnx::run` 由 `lane/onnx-run` 声明，而那条枝还没进 `origin/integration`（我这条枝的尖端
`89cfe650f5` 上三个名字都还没有导出，探针原文见 `task-368-handover` 交回）。所以：

- **判据挂在 `lane/onnx-run` 入尖端之后的读数上**，不挂在本枝；
- 入尖端时把它们移到 `test/cases/modules/onnx/`，计划条目贴进
  `test/plans/feat/modules/onnx.plan.toml`，再当场取读数。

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