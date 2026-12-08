# `array_reduction_kernels` 的 50 / 1：测的是什么，删 `:mark/*_arr` 之后从哪读

只读提案，不删任何东西。对象：`test/plans/feat/modules/array_reduction_kernels.plan.toml:66`（`assert(calls[':mark/reduce_arr'] === 50)`）与 `:138`（`=== 1`）。

## ① 现在这两个数字在测什么

`std::profile` 的 `operator_rows` 是**按算子 URI 一行一计数**（`src/kernel/profile/profile.cpp:1440-1452`：`{uri, device, calls, ns, alloc_ns, alloc_calls, alloc_blocks, alloc_bytes}`；`calls` 是执行次数）。两条断言读的是同一个量：**"这一处 reduce 走的是核（kernel）还是体（body）"**。

- **`:138`，`=== 1`**（`array_reduction_arms.paths`，用例三次 `sum`：i32 / float / complex）：i32 与 float 各有自己的核，`array:sum_i`、`array:sum_d` 各跑 1 次；complex **没有核**，只能走 `array` 模块的 Camel 体，体里的 reduce 就是 `:mark/reduce_arr`，跑 **1** 次。它与上面 `sumRows === ['array:sum_d','array:sum_i']` 成对：**核的行恰好两个、体的计数恰好一** ⇒ "一个执行器在内部按元素类型切换"的写法会在这里露馅。
- **`:66`，`=== 50`**（`array_reduction_kernels.paths`）：同一个量在更大的用例上——六行核计数（`array:sum_i:1`、`sum_l:2`、`sum_f:4`、`sum_d:1`、`min_f:3`、`max_f:3`）之外，**体路径**（用例写出的折叠、f32/f64 逐级累加、加宽 map、以及没有任何调用到达的 `#impl` 体）合计执行 **50** 次。

所以两个数都**不是**"`reduce` 这个词出现了几次"，而是"**体路径被执行了几次**"；它的意义来自能和核的行**分开**读。

## ② 删掉 `:mark/*_arr` 之后，同一件事还能从别处读到吗

三个候选来源，逐条判：

| 来源 | 能不能读到 | 依据 |
|---|---|---|
| `std::profile` 的 `operator_rows` | **能——当且仅当**"体路径的 reduce"仍是一个有自己 URI 的算子 | 计数机制是"每个 URI 一行、`calls` 为执行次数"（`profile.cpp:1440-1452`），与 URI 的拼写无关；`:138` 的注释原文就是"The complex call has no kernel: it runs the body, whose reduce is the only `sum` path left" |
| `std::profile` 的 `loops[]` | **只能部分读到**：给的是按结点 `origin` 的轮数 | `loopRound(origin)`（`profile.cpp:660-681`，调用点 `std/exec/include/camel/execute/loop_frame.h:538/:570`）；`origin` 是结点下标，跨图编辑不稳定，同一条用例里多个循环混在一张表，**选不出"这一处"** |
| `test::region_effects` 的 `overlap=` / `conflict=` | **不能** | 它回答"这些轮次能不能重叠"（`test/passes/test/region_effects.cpp:64-67`），不是执行计数 |

`callsGraphs` 算子表（`builtin_semantics.cpp`）只声明"这个算子会调用子图"，**不计数**，因此不是来源。

## ③ 结论与依据

**结论：走第一条——④b 删算子时，给"体路径的 reduce"保留一个自己的算子 URI（拼写可以换，如 `:op/reduce` 或新的标记族），两条断言只换键、不换数字（`=== 50`、`=== 1` 照旧）。**

依据三条：

1. **判别力来自成对读数。** 核的行与体的计数必须同时在场，才能说清"一条调用走的是核而不是体"。只有 per-URI 计数同时给两侧；改用 `loops[].rounds` 会丢掉"哪一处"，判别力下降，而这两条断言的整个价值就在判别（条目 `desc` 已写明它排除的三种写法）。
2. **机制不依赖拼写。** `operator_rows` 按字符串分组，"删 `:mark/reduce_arr` 这个拼写"与"保留体路径是一个可数的算子"不矛盾——删的是名字，留的是事实。
3. **若 ④b 最终让体路径不再是算子**（纯图结构、没有 URI），那这两条读数**不该由这个用例负责**：该用例的主题是"核的值 = 体的值 + 一次舍入"（已由 `desc` 与 `expect_stdout_exact` 单独钉住），"走核还是走体"是**执行器选择**的性质，应移到 `array_sum_kernel_overlap` 那类钉"声明与 `when` 互斥"的用例，或在执行计划侧加一条"选中哪个执行器"的读数。这时删掉 50/1 是**职责归位、不是丢读数**，但必须在条目里写明读数搬去哪，不能无声消失。

## 给 ④b 的一个前置问题（一句话）

动 `:mark/*_arr` 之前先定 A 还是 B：

- **A：体路径保留独立 URI** ⇒ 两条断言换键，数字与判别力不变（推荐，改动最小、不丢读数）；
- **B：体路径不再是算子** ⇒ 先写出"执行器选择"的读数位，再把 50/1 从本 plan 删掉并在条目里注明去向。

无论哪条，`array_reduction_arms.cml` 里"complex 没有核"这条**行为**事实（`expect_stdout_exact` 的 `reduce {} 4+6i`）都不受影响，受影响的只有"从计数上看走的是哪条路"。