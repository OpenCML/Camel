# C7 与 `std::run`：2026-11-30 的读数

> 取于尖 `c3f2a3d435`（分支 `docsgen/c7-run-readings`），构建 `binary built 2026-11-30T10:15:57+08:00`，
> `[provenance] tip (dirty: 2 files) | tier fast | jobs 4`（dirty 的两处是本次读数用的临时探针计划，读完已删）。所有读数都经 `internal/tools/camel-remote.ps1 -Tier fast` 在构建机上跑；命令里的 `camel` 参数逐字抄自计划的 `args`。

## 一、C7：在程序里生成 ONNX 模型并交 ORT 执行

C7 是"程序里写 `model`/`run`/`save`"这一格（`internal/plans/2026-11-27-cc-before-deadline.cn.md:18-38`）：`onnx::model(fn, example)` 把函数译成模型值 `Model<F>!`，`x->onnx::run<model: m>` 交 ONNX Runtime 执行，`m->onnx::save<out: p>` 写文件；三者都是登记在 `onnx` 模块里的普通算子，不在程序里找"导出请求"节点；`model` 与阶段形式 `export_model` 共用同一张算子映射表。

判据与今天的读数（计划 `test/plans/feat/modules/onnx_c7_in_program.plan.toml`，`-Jobs 4`）：

```
[PASS] cc_model_run_in_program.nvm                 461.14 ms
[PASS] cc_save_matches_export                      579.39 ms
[PASS] cc_trained_mlp_as_model                     732.54 ms
[PASS] cc_model_refuses_an_unlowered_operator      180.48 ms
[PASS] cc_model_refuses_an_absent_runtime          263.53 ms
```

| # | 判据（原文位置同上） | 今天 | 读数／缺口 |
|---|---|---|---|
| 1 | 主案例前向：`run(model(forward, example), x)` 与直接调用逐值相同 | **拿到** | `cc_model_run_in_program.nvm` 绿；`direct [5.5, -0.25, -1.5, 3.0]` / `via_ort [5.5, -0.25, -1.5, 3.0]`，同序 f64 无容差 |
| 2 | 训练几步的两层 MLP：参数走 initializer，`model` 再 `run` 与直接调用逐值相同 | **拿到** | `cc_trained_mlp_as_model` 绿；`delta 2.220e-16 relative 4.705e-16 within 8 ulp: True`（`tanh` 走 libm，末位不必一致） |
| 3a | 映射表里没有的算子 ⇒ 原有拒绝诊断（负例） | **拿到** | `cc_model_refuses_an_unlowered_operator` 绿；`ExportUnsupported: operator 'nn:softmax_cross_entropy' has no ONNX lowering at opset 17 …` |
| 3b | `run` 在 ORT 不可用时交回错误值（负例） | **没拿到** | 程序文本够不到：不可用的运行时在**建模阶段**被拒（`cc_model_refuses_an_absent_runtime`），`run` 的会话建立分支要 ORT 库本身不在，属宿主环境；卡里已按"建模阶段拒绝"照实钉住，**无人另做**（要做需允许动宿主库） |
| 4 | `save` 写出的文件过 ONNX checker，与原 `export_model` 逐字节相同 | **拿到** | `cc_save_matches_export` 绿：`bytes equal: True`、两份都 `onnx.checker full_check ok` |
| 5 | 迁完后 `git grep` 里不再有 `export_model` 的函数形式调用 | **没拿到** | 函数形式**仍在**：`src/stdlib/onnx.cml:50` 声明 `export func export_model::<F, E>(fn: F, example: E) => void!`；`docs/` 仍有 `export_model<out: …>(fn, example)` 示例（`docs/stdlib-reference.md:9381-9383`、`docs/technical/25_…:50/316`）。在做的是 `export-model-one-road` 车道（backlog `D-1130-141` → `D-1130-137` 已批，"截稿前做"） |

## 二、`std::run`

`std::run` 是"跑这个程序"的调度遍（`docs/cli.cn.md:157`），目标是 `.opencmlrc` 的 `passes.run`，未命名时是 `std::fvm`；目标是**非调度遍**时在任何东西执行之前拒绝。今天的三组读数（计划 `test/plans/feat/compile/run_pass.plan.toml` 的 `run_is_a_pass`，绿，419.82 ms）：

```
[stdout] A fallback: 'run a=25 b=36 sum=61'
[stdout] A std::run: 'run a=25 b=36 sum=61'
[stdout] A std::macro std::opt std::run: 'run a=25 b=36 sum=61'
[stdout] A three pipelines byte-identical: True
[stdout] B same bytes: True                      ← passes.run 指向解释器时与写 std::run 同字节
[stdout] C exit 1, stdout empty True, names passes.run and std::opt
[stdout] C stderr: ():?:?: [Error]: Invalid pass specification 'std::run': `passes.run` names 'std::opt',
         which is not a scheduling pass; `std::run` runs the program, so it can only hand it to a pass that
         runs it. A pass is wrote …（原文如此截断在计划输出里）
```

缺省与显式后端同字节（同一程序 `test/cases/smoke/core/fib10_pipeline.cml`，三条各跑一次，输出逐字相同）：

```
camel fib10_pipeline.cml                     → Start computing fibonacci(10)... / Fibonacci(10) = 55 (computed in 0.0000 seconds)
camel fib10_pipeline.cml std::fvm            → 同上，逐字相同
camel fib10_pipeline.cml std::run            → 同上，逐字相同
```

`std::run` 自己不带参数（参数属于它交付的那个遍），写一个参数就被拒：

```
camel plain.cml std::run flag=true
( pipeline)<pipeline>:1:10: [Error]: 'flag' is not a parameter of 'std::run'. A named argument is written as in
  a struct literal, 'name: value', and must be one of the parameters the callee declares.
  (name=SemanticDiag::Pa…，原文截断)
```

`-Jobs` 是运行器（`internal/tools/camel-remote.ps1`）的并发宽度，**不是 camel 的参数**：同一批读数在 `-Jobs 4` 与 `-Jobs 2` 下结论相同（上面 C7 五行取于 `-Jobs 4`，`std::run` 三行取于 `-Jobs 2`），差别只在墙钟。

## 三、缺口与归属

- C7 判据 3b（`run` 交回 ORT 不可用错误值）**无人开工**：够不到，除非动宿主 ORT 库；卡里写明按"建模阶段拒绝"钉住。
- C7 判据 5（删函数形式 `export_model`）**在做**：`export-model-one-road` 车道（`D-1130-137`），今天的树上函数形式仍在。
- `std::run` 一格**没有实现缺口**：三组读数都成立，与 `internal/plans/2026-11-30-std-run-card.cn.md` 的结论一致。
