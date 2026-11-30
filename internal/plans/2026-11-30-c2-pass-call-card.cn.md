# 2026-11-30 C2 可派工卡：第 3 步（遍即函数：调用）与第 5 步（调度遍）

**卡**：`task-205` 的后两步；出处 `internal/plans/2026-11-26-pass-as-function.cn.md` §3、§5。
**验收口径**（决策者 2026-11-30 改写，取代 jgir 版）：同一程序的两条路（命令行 / 程序内）在每个后端上
给出的**规范文本逐字节相同**——`subject\n\n\n:op/add_l\n:op/mul_l\n:op/add_l\n`（40 字节，
sha256 `1ddaf228626433d051a59ae0e4f8601759e360a50f6b7d4f3d95910a4e64a6bc`），nvm/fvm/jit 各一次。
**行号全部按 `origin/integration = 4f665ceda1` 核过。**

## 一、第 3 步：遍内核收进"它所属模块的 Executor"，删掉遍内核表

**一句话目标**：每个 C++ 遍在它所属模块的执行器里是一条 `operator_t`（收函数值、交回新函数值，
内部用该遍的工厂），命令行驱动 `applyRegisteredPass` 调的就是这条算子；`applyRegisteredPass` 不再查
`PassImplementationRegistry`，那张按 `OperId` 索引的遍内核表删除。

**落点（file: 函数 / 行）**

| 位置 | 今天是什么 | 要变成什么 |
|---|---|---|
| `src/kernel/execute/pass.cpp:220` `registerModulePass`、`:245` `table.recordPassKernel(...)` | 模块遍登记进 `PassImplementationRegistry` | 登记进模块 Executor 的 URI→`operator_t` 表 |
| `src/kernel/execute/pass.cpp:258` `passKernelOf`、`:296` `findImplementation`、`:760`/`:794` 两处查表 | 遍内核表的读者 | 全删；读者改问算子表 |
| `src/kernel/execute/pass.cpp:2216` `applyRegisteredPass` | 命令行驱动入口，按 `OperId` 查内核 | 调运行期那条算子（与程序里 `f(subject)` 同一入口） |
| `src/kernel/execute/registration.cpp:13/20/27` 三个 `registerPassKernel` 重载 | 内核登记接口 | 收敛成 Executor 里的 `operator_t` 一条 |
| 各模块：`src/stdlib/rewrite/module.cpp:1895`、`tensor/passes/fuse.cpp:271,284,287`、`tiles/src/census.cpp:97`、`tiles/src/region_pass.cpp:87`、`tiles/src/region_test_pass.cpp:434,436`、`onnx/passes/export.cpp:875`、`graph/probe.cpp:81` | 各自的遍内核登记 | 各自 Executor 的 `operator_t`（形状照 `src/stdlib/std/builtin/executors/std_pass_call.cpp:158` 的 `{"cxx::cse", __pass_cse__}`） |

**判据命令与期望读数**

```powershell
# 1) 表已收敛：0 处
git grep -n 'PassImplementationRegistry\|passKernelOf\|registerModulePass' -- src
#    期望：0 行
# 2) 程序侧与命令行侧仍是同一份 40 字节，三后端（pass_as_value 的既有条目）
pwsh -NoProfile -File internal/tools/camel-remote.ps1 -Path <树> `
  -Plan 'test/plans/feat/modules/pass_as_value.plan.toml' -Jobs 2 -NoGpuWatch -QueueOnTreeLock -SlotWaitSeconds 1800
#    期望：[SUMMARY] total: 7, pass: 7, fail: 0（今天 7/7，见 internal/reports/2026-11-30-c1-pass-value-acceptance.cn.md）
# 3) 全层不新增红
-Plan 'test/plans/feat/opt' 与 'test/plans/feat/modules'：fail 0；对 pg94 逐名比新增红 0
# 4) 两个静态检查
node scripts/stdlib-reference.mjs --verify-ops ；node scripts/coverage-table.mjs --check
#    期望：两者 rc 0（覆盖表 sha256 会变，按规矩重写生成物，不手改行）
```

**同形读数**："命令行与程序内给出同一 40 字节"就是今天已经成立的那条（六条 `expect_stdout_exact` 全过）；
第 3 步落完必须是**同一条**仍然成立，而不是换一条新的。

## 二、第 5 步：不重装旧诊断，先取读数再钉住树的事实

**事实（必须先读）**：计划原文要的那条诊断 `semantic SchedulingPassCalled 0x000113`（"The pass '{0}' is a
step of the pipeline, not a function a program calls."）**已被 `741bf4b7f5` 删除**，理由在该笔提交里：
它读的是当时被写错的 `scheduling` 第四参（那一位实为 `readsTags`），于是把 `std::opt` 误判成调度遍；
"程序能不能命名一个调度遍"是**流水线的问题**（设计原则 9.1），不是对一个名字的检查。

**因此第 5 步今天没有代码要写**，可派的是"取读数 + 钉住"：

```powershell
# 先在尖上取：程序里写一个调度遍，今天是什么行为（拒绝 / 接受）
camel <case 写 let f = std::nvm 的探针>.cml std::nvm        # 期望：给出读数原文（拒绝码或运行结果）
```

- 若**接受**（按 `741bf4b7f5` 的读法）：钉一条正例，注释里引 `741bf4b7f5`，说明"程序命名调度遍是许可的，
  该不该在流水线外跑由流水线判"。
- 若**拒绝**：钉住拒绝原文与它命中的那条规则（像 `WhenConditionUnmet` 0x030001AC 那样逐字贴）。
- 无论哪边，**今天已有的负例**必须保持绿：`test/plans/feat/compile/run_pass.plan.toml:11` 的
  `run_is_a_pass`，其 C 段（`test/cases/compile/run_pass/run_is_a_pass.py:88-97`）钉的是
  `.opencmlrc` 的 `passes.run` 写了非调度遍（`std::opt`）⇒ 拒绝、stdout 空、stderr 含 `passes.run` 与 `std::opt`。
  这就是"调度遍只在流水线上用"今天唯一有代码支撑的那一面。

**禁止**：为了让第 5 步有东西可钉而把 `0x000113` 装回来（那是回退一个已判的决定）。

## 三、与 `lane/editview-commit` 的 E8（`heldGraph` 身份扫描）写域

- E8 的面：`src/kernel/include/camel/runtime/program.h:324 heldGraph(...)`（两条读者 `:102`、`:107`）。
- 第 3 步的面：`src/kernel/execute/pass.cpp`、`src/kernel/execute/registration.cpp`、
  `src/stdlib/*/module.cpp`、`src/stdlib/std/builtin/executors/std_pass_call.cpp`（可能 `src/compile/src/gir/builder_expr.cpp`）。
- **文件零重叠**，只在目录层 `src/kernel/` 重叠（advisory）⇒ 可并行，不存在"谁阻塞谁"。
- 先后：**E8 先落、第 3 步 rebase**（E8 是 edit/view 那条链的上级、改动小且已在飞）；若第 3 步先合，
  E8 也只需在 `program.h` 上重解一次。两边都落地前，任一方不得改对方的文件。

## 四、风险一行

不碰 `std.cml`（程序侧执行器 `std_pass_call.cpp` 已在，第 3 步只挪内核登记）；不碰判据（`known_fail`、
`timeout_ms`、断言原文）；会动**生成的表**：`test/selection/coverage-table.json`（`coverage-table --write`
后随提交），不改 `docs/**` 生成物；`internal/plans/2026-11-26-pass-as-function.cn.md` §3/§5 的旧验收句
（jgir 版）应由派工者一并标注为被本卡取代。