# 基准的跨度改由 `time::timed` 计：可比的是非数字部分

**可比的是非数字部分——时钟的数字每次都不一样。** 这是**量具的定义更正**，不是措辞：
把判据写成“输出逐字节相同”是错的，因为一行基准里的数字本来就每跑一次不同。能比、该比的是
**行的骨架**——`[  1] 0.000123 s`（`{:>3}` + `{:.6f}` + `" s"`）与 `jit perf fib(20): 0.0000 +/- 0.0000 ms`
（`{:.4f} +/- {:.4f} ms`）——**只有数字域允许不同**。

## 改动

`src/stdlib/perf.cml` 的 `measure` 从“两次 `now()` 夹一次调用”改成“把这次调用交给 `time::timed`”：

```cml
let call = func (u: int) => void { fn() }
let (_, nanoseconds) = timed(call, 0)
let duration = float(nanoseconds) / 1000000000.0
```

理由有三条，都不是风格问题：

1. **库内只留一条计时通道**。`time::timed` 已经按依赖计量一次调用，整数纳秒，在后端自己的帧上
   （`src/stdlib/time/operators.cpp:75` `invokeFunction(ctx, callee, {}, arguments)`；`steady_clock`
   计跨度；算子声明 `{pure = false, callsGraphs = true}`，`functionOperand = Norm 0`）。`perf` 自己再读
   两次钟，就是算子旁边第二条通道，而且这条通道 `std::opt` 看不见。
2. **跨度不能用两个时刻相减**。`now()` 答的是秒的小数，相减丢掉的正是一个基准要的分辨率；
   `timed` 答的是整数纳秒，因为它本来就存在（`time.cml:30-43` 的注释）。
3. **打印不改**。读者读的是格式，而格式不是这次要改的东西。`timeit`、`perfms`、模块名 `perf` 都没动。

## 读数（一次净窗，两棵树各一跑，各重建一次）

两次构建的二进制不同（时间戳分别为 `01:45:58` 与 `01:50:57`），两棵树之间**只差 `perf.cml` 一个文件**。

**改前（`perf.cml` 未改的树，重建后）**
```
[PASS] reading.shape        118.29 ms
[SUMMARY] total: 2, pass: 1, fail: 1
```
**改后（改动已贴回的树，重建后）**
```
[PASS] reading.shape        132.69 ms
[SUMMARY] total: 2, pass: 1, fail: 1
```
两次都过的就是那条骨架断言：**20 行 `[ … ] … s` + 1 行 `jit perf fib(20): … +/- … ms`**。
现在这条断言在 `test/plans/feat/linear/recursion_and_calls.plan.toml` 的 `perf_helper_smoke.jit` 里
（原先只有 `expect_exit = 0`，没有任何断言钉住这两行文本 ⇒ 加它是补锁，不是加第二把锁）。

## 两条附带读数

- **`timed` 的 `R` 在这里推成 `void`，`(void, int)` 元组照样能解构**：`let (_, nanoseconds)` 通过，
  `std::gir` 里 `time:timed` 节点的属性就是
  `N16 [label="time:timed", type="OPER", ... value_type="(void, int)"]`。
  改之前曾把“解构 `void` 元素”列为可能失败的风险，**这条风险没有发生**。
- **效应读数还缺一段**：`std::gir` 的节点行不带 effect 属性（上面那行没有），`std::argir` 那一次
  按 `time:timed` / `clock` 过滤得到空集，所以“效应集合相同（时钟写 + 被调者的访问）”这句话
  **目前只有声明面与代码面的证据**（`module.cpp:53-68` 的 `declareResources`、`operators.cpp:75` 的调用），
  **没有图上的读数**。要补的话有两条路：`std::argir` 的正确过滤（按 role 图例的写法）或 `feat/modules` 逐名比。

## 提交

- `6d183736e3` `perf: a repetition is timed by `time::timed` and not by two clock reads`
- `6b3c1d483a` `test: the benchmark's printed lines are pinned, and not the numbers in them`

## 这一页的元教训

**“逐字节相同”这种判据要先问量具能不能给出。** 时钟的数字每次都不一样，所以那条判据从一开始
就不可能成立；写成“骨架相同”之后，它既能验、又能钉。判据写错，后面所有读数都会被误读成“又变了”。