# 2026-11-30 一类「体挪出类定义」的判据、量具与两次挪动（task-23）

`lane/ssa-residue` 的 `task-23`：**挪一个内联体出类定义之前，先判它在不在执行热路径。热的不挪、记「不值」；不热的照挪；收益按构建自己报的重编单元数报，两次数、同一仪器。** 本页是这条卡的全部读数，含量具本身的口径——因为下一个人要复跑它，必须先知道这台仪器什么时候可信。

## 1. 判据：热 / 不热，凭什么是热的

| 体 | 判断 | 凭什么（调用点 + 所在函数） | 决定 |
|---|---|---|---|
| `Frame::runtimeDataLayout()`（旧走 `runtimeGraph()->runtimeDataType()`） | **热** | 被 `Frame::codeAt`(:97)、`typeAt<T>`(:112,:124) 调；这些在 VM 每条指令上：`frame->get<…>` 全仓 **75 处**（`fvm/fastvm.cpp:164 readCallSlot`、`FastVMSchedPass::runFramedJit`、JIT `trampolineCast` / `trampolineBytecode`（`jit/runtime/trampoline.cpp:453/470`）、`graph_runtime_support.cpp:1050/1053` 条件分支解析、`exec_plan.cpp:2059`） | 不挪（读 `dynamicAreaType_`，不再需要 `runtime/graph.h`） |
| `Frame::staticDataLayout()`（旧走 `staticDataType()`） | **热** | 同 `typeAt<T>`(:124)、`set<T>`(:257)、`FrameView` 构造(:369)、`clearGcSlots` 的 refs 更新(:674) | 不挪（读 `layout_->staticDataType`） |
| `name()` → 今 `Frame::graphName()` | **不热** | `frame.h:187`/`:217` 两行调试日志（`Logger::ShouldEmit(Info,"Frame")` 才走）、`:297` 帧打印、`execute/pass.cpp:2125 reportPassFailure`、`fastvm.cpp:692 push`/`:717 requireNestedCallRoom`/`:1254 raiseJitFault` | 已在 `frame.cpp`（`621ce5a7c4` 落地），复核无异议 |
| `Frame::printSlotsTo()` | **不热** | 只有两个调用点：`fvm/jit/runtime/trampoline.cpp:145`、`:239`（JIT 在故障处转储帧的槽） | **挪出**（`2eabc6c361`） |
| `AssertionFailure::buildMessage()` | **不热** | 只有两处构造 `AssertionFailure`：`src/tools/debugger/main.cpp:102`、`src/tools/debugger/src/worker.cpp:202`（调试器的断言处理器） | **挪出**（`5dbad5c861`） |
| `camel/utils/log.h`（在 `frame.h` 的 include 里） | 热 | `get`/`set` 体内的 `Logger::ShouldEmit` 每读每写都过；Release 被 `EXEC_WHEN_DEBUG` 编掉，Debug 层在热路径上 | 不动（挪它等于给热路径加一次非内联调用） |

## 2. 量具：三条命令，照抄可跑

「重编单元数」= 构建日志里 `Building CXX object` 的行数（含 3 个 `build_stamp.cpp`；不含 `Linking`、`Re-checking globbed directories`）。探针 = 往目标文件里加一行注释，构建一次，数数，再 `git checkout` 复原。

```powershell
# 0) 每次测量前：树必须是「已提交 + 只有探针这一处改动」，且上一次构建是干净的
#    （`Footprint … reused` + 0 个 CXX 单元）。否则数字是整棵树的重建，不是这条边的读者。
# 1) 探针：在被测文件里加一行
Add-Content -Path <被测文件> -Value '// probe: rebuild-unit reading (task-23), reverted afterwards'
# 2) 触发构建（一条最小计划即可；构建本身是读数来源）
& <树>\internal\tools\camel-remote.ps1 -Path <树> -Plan 'test/plans/feat/linear/var_read_before_region.plan.toml' -Tier fast -Jobs 1 -QueueOnTreeLock -NoGpuWatch *> <日志>
# 3) 数数
(Get-Content <日志> | Select-String -Pattern '^\[\d+/\d+\] Building CXX object').Count
# 4) 复原探针
git -C <树> checkout -- <被测文件>
```

**两条容易读错的地方，都在这台仪器上踩过：**

- **`Footprint … stamped` ≠ 整棵树重编**。一次源码内容变化会重开一个 footprint，但 Ninja 只重编**依赖了该文件的那批单元**——所以 `graph.h` 改一行是 303，`frame.h` 是 349，`assert.h` 是 656。看到「stamped」就以为全文重编，会把量具当废铁。
- **但 `stamped` 之后紧接第二次构建没意义**：任何改动都要等一次干净基线（`reused` + 0 单元）再量。我在本轮中途吃过这个：连续加了 4 个头文件探针，第 2~4 次读数全部塌成 659–662（整棵树），加一次「无改动构建」也是 657——那不是这四条边的读者数，是 footprint 连环重开。**结论：一次只量一条边，量完复原、确认干净，再量下一条。**

## 3. 排名：`src/kernel/include` 下最贵的头文件边（同一仪器）

| 头文件 | 传递读者（静态统计，659 个 TU） | 改一行 ⇒ 重编 CXX 单元 | 性质 |
|---|---:|---:|---|
| `camel/utils/assert.h` | 451 | **656**（+3 stamp） | 全树闭包（`GUARD`/`ASSERT` 宏展开在每处） |
| `camel/core/slot.h` | 431 | **659**（+3） | 全树闭包 |
| `camel/core/type/extent.h` | 427 | **659**（+3） | 全树闭包（56 个内联体，编译期类型系统） |
| `camel/core/type/base.h` | 427 | **659**（+3） | 全树闭包 |
| —— 参照 —— | | | |
| `camel/core/context/frame.h` | — | **346**（+3） | 运行时帧，读者是几个 VM 层 |
| `camel/runtime/graph.h` | — | **300**（+3） | 图定义 |
| 一次普通 `.cpp` 改动（干净基线） | — | **1**（+2 stamp） | 地板 |

**读法**：前四条**已经饱和**——排名分不出它们的高下，因为任何一条改一行都触发整棵树；能分的是「饱和 / 未饱和」两类。饱和的四条里只有 `extent.h` 与 `assert.h` 还有真冷体（`slot.h` 11 行、`base.h` 是声明），所以本轮挑的是 `assert.h`。

## 4. 两次挪动与读数

| 体 | 从 | 到 | 改前 | 改后 |
|---|---|---|---:|---:|
| `Frame::printSlotsTo` | `frame.h` 类定义 | `core/context/frame.cpp` | 349（+3 stamp） | **3**（frame.cpp + 2 stamp） |
| `AssertionFailure::buildMessage` | `utils/assert.h` 类定义 | `kernel/utils/assert.cpp` | 659（656 TU + 3 stamp） | **3**（assert.cpp + 2 stamp） |

`2eabc6c361`、`5dbad5c861` 两笔，只动内联体与两行注释：`numstat` 分别是 `16/0` + `7/11`、`7/7` + `14/0`。没有断言、计划、用例被改。

**一处早先的错数已修正**：我最初把「体在头里」读成 394、「挪到 cpp」读成 312（地板 312），那是 footprint 连环重开期间的读数（见第 2 节第二条），与干净基线上重量的 349 / 3 不符。两个提交里的注释已按 349 / 3 改正；394 / 312 作废。

## 5. 两个「246」与「46」：两把尺子，不互相覆盖

| 数字 | 是什么 | 怎么量 |
|---:|---|---|
| **246** | 走 `core/context/frame.h → runtime/graph.h` 这条边的 **TU 数** | include 图的传递读者数（静态口径） |
| **46** | 这条边值多少**重编单元** | 同一仪器两次：`graph.h` 改一行（边已断）300；把这条边临时加回 `frame.h` 再改一次 346（+3）。346−300 = 46 |

两个数**不矛盾，也不是同一个量具**：TU 数是「有多少翻译单元受影响」，单元数是「一次构建真正重编多少」。前者是结构读数、后者是构建读数。任何报告里两者并列给出、各自注明来源命令，不许用一个去覆盖另一个。

## 6. 受影响计划的真读数（`5dbad5c861`，`[load]` 30–65，只取红绿、不引用用时）

```
feat/linear   BUILD_EXIT=0  RUN_EXIT=1  [SUMMARY] total: 311,  pass: 307, fail: 2, skip: 2
   FAIL: var_read_before_region.default / var_read_before_region.nvm
feat/compile  BUILD_EXIT=0  RUN_EXIT=1  [SUMMARY] total: 1915, pass: 1912, fail: 3
   FAIL: stated_mean_axis_answered_by_the_engine.nvm
         transpose_loop_escape.two_values_of_two_kinds.nvm
         transpose_loop_escape.int_is_a_zero_tangent_space.nvm
```

**逐名比 `internal/reports/2026-11-26-promotion-8-reds-raw-layer.tsv`（627 行）：新增 0 条、消失 0 条。** 那 5 条在该表里各有一行（`linear.var_read_before_region` 五行、`stated_extents …`、`transforms transpose_loop_escape …` 六行）；它们是**这条枝带的红**（本枝 32 ahead / 191 behind `origin/develop`，`var_read_before_region` 的修复不在本枝），不是这两笔挪动带来的。

## 7. 没做的事

- **没有把这三条命令脚本化进 `internal/tools`**：元层（工具与量具的落点）归决策者，且新量具默认按需跑、不进频繁流程。要复跑就照第 2 节手跑。
- 没有跑整棵计划树；只跑 `feat/linear` 与 `feat/compile`（这两层覆盖 `src/kernel` 的读者里会红的那部分）。