# 三条红、一笔提交：`2fd6f00a6a` 的三处落点

车 6 的树尖 `bf876c22012d`（`4f665ceda1` 上并入五辆枝）。这一页只放读数与判定：golden 一个字节没改，
用例断言没改，`--update-golden` 没跑。读数出自 `[SUMMARY] total: 98, pass: 90, fail: 2, skip: 6`
（`tip bf876c22012d… | tier fast | jobs 2`，`[TREE] clean 0→0`）。

## 1 结论：三条红是同一笔

`2fd6f00a6a autodiff: record a tensor's gradient at the value's width`（在 `62b526b393 Merge
lane/main-reverse-fields` 里）。它把张量分支的累加包上一层窄化：`src/stdlib/tensor/ops/vjp.cpp:289-294`，
而 `tensorCastTo`（`:259-271`）对数组型操作数**无条件**写 `tensor:cast_like`。于是每一次张量累加都多一个节点：
`fusion_group_none` 的报告里多 9 行（`sum_to` 也是 9 次），派生图里多 2 个设备后端不认的算子。

## 2 `fusion_group.profile.none`：A，两份 golden 过期

`normalize_text` 之后的第一处不同（`-` golden，`+` 这棵树实际打印）：

```
- operators per step 25 (min 25, max 25)
+ operators per step 28 (min 28, max 28)
  cpu tensor:broadcast_like 3 <time> <time> <time> <pct> <time> (<pct>) 3 0 <bytes>
+ cpu tensor:cast_like 9 <time> <time> <time> <pct> <time> (<pct>) 0 0 <bytes>
  cpu tensor:multiply 18 <time> <time> <time> <pct> <time> (<pct>) 18 0 <bytes>
```

JSON 侧第一处：`doc.loops[0].operators_per_round: 25.0 vs 28.0`。失败的是文本与 JSON 两份 golden；
`report=false prints exactly what no pass prints` **没有**坏（`REPORT_FALSE_EQUAL True`）。

**为什么是 A**：新产出是对的，窄化是规则本身，不是多出来的节点。`sum_to::<T>(t: T[...], at: int[]) => T[...]`
（`src/stdlib/tensor.cml:456`）保留**输入**的宽度，而 `tensor:sum` 答 float64（golden 自己的算子行里就有
`cpu tensor:sum 5`）——那个梯度本就是 f64 落在 f32 值上。两份 golden 是 `dd27200dc5`（同枝
`bf876c2201`）用用例自己的 `run`/`normalize_text` 从**不含 `2fd6f00a6a` 的树**上录的：两侧各自绿，
合起来红。修法只有一条——从合并后的树重录这两份 golden；重录要授权（`D-1130-137` 只授权过导出那条的
touched entries），所以这里只写判定。

## 3 `gpu_scope.macro_expansion_publishes_the_derived_graph`：B，真缺陷

```
[INFO] expected exit 0, got exit 1
[INFO] verification output: Error: the scope was refused
[stderr] (grad_expand)test/cases/gpu/nofallback/grad_expand.cml:59:1: [Error]: An error value reached the
exit of 'main' without being handled: GpuScopeUnsupported: `#gpu` scope 'grad(loss)': operators
'tensor:cast_like', 'tensor:cast_like' cannot …
```

**不是"派生图没被摆到设备上"**：作用域被拒，程序在打印 `moved`/`wrong` 之前就以 exit 1 结束，所以那两行
缺失是结果不是原因。`TILES_PLACEMENT` 里 `gpu 0 / gpu_required 11`（`step`）与 `0/37`（`grad(loss)`）是
"被拒所以没摆"的读数；`TILES_RESIDENCY` 那侧仍写 `device:36`——两张表量的不是同一件事，别拿后者当放置证据。
这两张表的关系待 tiles 侧确认；本页只用 `TILES_PLACEMENT` 的 `gpu 0/required 11` 与 `GpuScopeUnsupported` 的原文做判据。

缺的那一侧有四处，全在同一棵树里：

- `src/stdlib/tiles/src/graph_regions.cpp:82-124` 的 `operations()` 能力表（`neg…broadcast_like`、`sum`、`mean`、`zeros_like`、`ones_like`）里**没有** `tensor:cast_like`。
- `src/stdlib/tiles/src/graph_regions.cpp:129-131` 的 `layoutOperator()` 也没有它——它要写元素，不是纯地址。
- `src/stdlib/tiles/notes/core-semantics-map.md:56` 说 `cast_like` 只支持"equal-shape f32 的 identity，其它情形拒绝"。
- `src/stdlib/tiles/src/graph_regions.cpp:44-47` 的 `tensorElement()` 不收 f64，而这两个 cast 的一个操作数就是 f64。

所以这条派生图在设备路径上结构性地跑不了，不是漏了一行表：要补的是"设备后端能读 f64"或"有一个 `cast_like` 的落点"，属于设计裁量。判定 B：断言没错（用例自己的 doc 要求 `grad(loss)` 是 `#gpu` 体、作用域必须编译通过），错的是设备后端跑不了 autodiff 现在合法写出的窄化。

## 4 第三条红：检查里的同一对用例

同一次跑里 `gpu-plans` 检查也红：`red=[grad_expand.scope_sees_the_derived_graph]`，日志原文
`gpu-plans: NOT RECORDED, so this run is red`——它就是 `grad_expand.cml` 的检查副本，与第三节同一原因。
台账因此是**三条**，不是两条；这一条是新的、未记录，不是既有红。

## 5 边界

- 未改：两份 golden、用例断言、`graph_regions.cpp`；未跑 `--update-golden`；未记录任何例外。
- 待裁两项：① 两份 profile golden 是否授权重录（依据是第 2 节的"窄化是规则"）；② 设备后端补 f64/`cast_like`，
  还是让 autodiff 不把 f64 带进派生图（第 3 节四处缺口）。