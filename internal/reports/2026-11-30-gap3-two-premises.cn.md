# 格 3 的两处前提：一处已经在，一处已经不存在

这一页记一件"查完之后发现不用做"的活。格 3 名义上有两件事：让 `fvm` 的帧持有执行计划、把版本缓存的清理改成摊还。只读定位之后，两件都不成立——**一件早就是事实，另一件的机制在某个更早的提交里已经消失**。

## ① 结论

| 前提 | 判读 | 证据 |
|---|---|---|
| 帧持有执行计划 | **已经是事实**，无残留 | `src/kernel/include/camel/core/context/frame.h:55-56` |
| 版本缓存清理改摊还 | **尖上没有那张表**，无可摊还 | `src/stdlib/std/fvm/version_state.cpp:35-38` |

**帧那一处**，注释说得很直白（`frame.h:55-56` 原文）：

> borrows the version's execution plan from it, so no operator call takes a count of its own;
> `planOf` (camel/execute/operator_call.h) is the reader.

三件读数把它坐实：

- `camel::execute::planOf`（`src/stdlib/std/exec/include/camel/execute/operator_call.h:97`）返回 `const camel::runtime::ExecPlan &`——**引用，不拷贝**；
- FVM 侧六处全用它：`src/stdlib/std/fvm/fastvm.cpp:1581`、`:1620`，`src/stdlib/std/fvm/gotovm.cpp:362`、`:531`、`:559`、`:604`；
- 唯一按值返回 `std::vector<ExecNode>` 的 `ExecPlan::nodesOfTopo()`（`src/kernel/include/camel/runtime/exec_plan.h:201`）只被 **nvm** 用：`src/stdlib/std/nvm/nodevm.cpp:357`、`:678`。**FVM 一次也不调**。

⇒ 判据"每帧构造时调用一次且无拷贝"成立：帧从版本的 `FrameLayout` 借计划，读者是 `planOf` 返回的 `const&`，**没有每帧重建**。

**版本缓存那一处**，实现自己说了（`version_state.cpp:35-38` 原文）：

> This is the whole lifetime story, and it is why there is no table here any more. A version that
> dies takes its state with it, and the state is what owns the bytecode range and the JIT entry
> made for that version; the range goes back to the code space and the entry is cleared when the
> state dies, which is the moment the version dies. Nothing has to be swept, no key can survive its
> version to be met again under a reused address, and the answer for a version is reached from the
> version itself in two loads.

`fastVmStateOf`（`version_state.cpp:49`）自始至终没有遍历：两次原子 `load`（命中就返回）加一次加锁填充（未命中时造一份挂在 `FrameLayout::engineStateOwner` 上）。**没有循环可摊还**，加预算是给不存在的循环加护栏。

## ② 做了什么

只改注释。`src/stdlib/std/fvm/version_state.h:11-19` 那段文件头仍写着旧设计——"进程一张表、一个 mutex、条目持弱引用、下次有人问时才丢弃过期条目"——与上面 `.cpp` 的原文相反。改法是把描述改成实现的形状：每版本持有、首次问时造、随版本死、无表无扫，并把 `.cpp` 那句 `no table here any more … Nothing has to be swept` 原文引进去当证据。

```
枝：lane/fvm-speed，基 38ac791c52，提交 11/8  src/stdlib/std/fvm/version_state.h
判据：feat/linear + feat/compile  2240 total / 2236 pass / fail 2 / skip 2
      两条红 transpose_loop_escape.two_values_of_two_kinds.nvm、
             transpose_loop_escape.int_is_a_zero_tangent_space.nvm —— pg94 红表里已有的两条
      --changed（基 38ac791c52，1 文件选 8 个计划）  482 / 480 / fail 0 / skip 2
```

**零行为变化**：改动是纯注释，二进制与改前等价；两条红在本笔之前就存在，不是它带来的。

## ③ 为什么不做"换一个热点"（乙）

没有"fvm 变慢"的具体现象——没有哪个基准、没有慢多少、没有"哪个提交之后慢"。在这种状态下挑一个热点去改，**等于替语义选了一个面**：热点是被现象指认的，不是被读代码猜出来的。所以不选。

## ④ 给后来人一句话

**注释描述了一个已经消失的机制，比不存在更危险——它会让下一个人去找那张表。**

那份表是真的存在过（`.h` 的描述就是它的形状：进程一张表、一个 mutex、弱引用键、过期条目下次丢弃）。它被换成"状态跟着版本走"之后，`.cpp` 改了，`.h` 没改；于是这一格的两处前提里，一处被人当作"待做的新活"，另一处被人当作"可优化的清扫循环"——两个都指向一段已经不存在的代码。**这页的用处不是记录"什么都没做"，是记录"你以为要做的东西上一次重构已经拿走了"。**