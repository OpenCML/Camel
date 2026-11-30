# 2026-11-30 C2 第 4 步·第三笔：驱动按词分派前的"改前"基线（作业单）

这一页不落代码，只把第三笔**必须先钉住的"改前"三列**写死。因为第三笔的判据是"同一个词、改前改后
**输出逐字相同**"，而这三列只有在**动代码之前**取才有意义；先取下来，第三笔才有可比的另一列。

## 一、今天一个词是怎么走的（`文件:行`）
```
camel-cli/main.cpp:959   applyPassesDetailed(program, Run::resolvedPassList, ctx, os)
  → pass.cpp              applyPassesDetailed 逐词 → applyRegisteredPass
  → pass.cpp:2280         ResolvedPass resolved = resolvePassWithModule(spec, ctx)
  → pass.cpp:897          [noreturn] throwUnresolvedPass(spec, resolved, 0, ctx)   （解析不到时的原文）
  → pass.cpp:2291         constructPass(ctx, spec) → resolved.factory(...)          （造 pass 实例）
  → camel_pass.cpp:198    CamelPass::apply(...)                                    （Camel 遍）
  → pass_spec.cpp:1005    bindArgs(...)                                            （with 参数绑定）
```
同样调用 `applyPassesDetailed` 的还有：`camel-cli/timeit.cpp:558/579/600/614`、`debugger/src/run.cpp:317/331`。
⇒ 第三笔不是只改 `main.cpp` 一处：**凡是把整个词表交出去的地方都要分派**，否则 timeit/debugger 与 CLI 走两条路。

## 二、改前基线三列（第三笔逐条对比，必须逐字相同）
| 列 | 用什么词/用例 | 改前路径 | 判定 |
|---|---|---|---|
| ① Camel 遍 | `opt::cse`（`test/cases/modules/pass_as_value/cse_call.cml`，`pass_as_value` 计划） | `applyRegisteredPass → CamelPass::apply` | 计划 std{out,err} 与 `expect_stdout_exact` 逐字节同 |
| ② 带 `with` 的词 | `std::opt safe_fp=true`（`test/plans/feat/opt` 里的 pass 参数用例）；若要用模块遍，`onnx::export_model out=<临时路径>` | `bindArgs`（`pass_spec.cpp:1005`）→ `CamelParam` 绑 slot | 计划 std{out,err} 与**落盘产物**（导出文件）逐字节同 |
| ③ 解析不到的词 | 未注册的名字（`run_is_a_pass` C 段：`.opencmlrc` 的 `passes.run = "std::opt"` 被拒） | `throwUnresolvedPass`（`pass.cpp:897`） | **诊断原文逐字同**（措辞不许因删 CamelPass 而变） |

## 三、第三笔要改的五处（删）与两处（接）
删：`camel_pass.{h,cpp}`（整个文件）、`pass.cpp:980` 的 `registerCamelPass` 调用、`pass.cpp:354` 过渡读、
`:233`/`:820`/`:854` 字段读、`executor.cpp:36` 的 `installPassKernels` 里那段安装。
接：驱动侧按**解析结果**分派（原生 ⇒ `applyRegisteredPass`；Camel 函数 ⇒ `applyCamelPassLexically`；
解析不到 ⇒ 走上表的 `throwUnresolvedPass` 原文）。
随之改：`facts.cpp:500`、`commit_checks.cpp:851/874`、`broken_boundary.cpp:184`（**保留测试意图**，只换入口）。

## 四、第三笔开工前的一个未决点（需先确认，别猜）
驱动要"按解析结果分派"，就得在驱动侧拿到**解析结果**。今天的解析函数：
- `resolvePassWithModule(spec, ctx)`（`pass.cpp:957`）——它是不是公开声明？若只在 `pass.cpp` 内可见，
  第三笔需要先把它（或一个"这个词解析成什么"的查询）提到公开头 —— 形状与第二笔搬 `camel_pass_tools.h` 同类，
  是**声明搬迁**、不是新功能。开工第一件事就是确认这一点（`git grep 'resolvePassWithModule' -- src/kernel/include`
  无命中即需要提），确认后再动驱动。

## 五、不受这一笔影响的东西
`bypass-hook-diag` 卡（前端诊断 sink）不在本笔；`D-1130-146` 的"Camel 遍不进执行器分区"不变；
`known_fail`/`examples.tsv`/`runner-output.mjs`/`perf-gate.mjs` 不动。