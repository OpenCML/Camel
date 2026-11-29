# `lift` 该不该保留算子的角度参数（`mean<0,false>` 的 `0` 与 `false`）

**状态**：等负责人回答（两条路在 ④，本页不替它选）

一件事：`grad`/`vjp` 走的是 jvp 规则加一次切分。规则右边写的是 `mean_axis_stated(dxs, axis, keepdims, shape(xs))`，
其中 `axis` 与 `keepdims` 是规则**从算子的角度参数**接过来的。原图里它们明明是 `0` 和 `false` 两个常量，
**`lift`（jvp）之后它们成了运行期值** —— 于是这条切向调用只能定型成未知秩的数组，而被切函数的声明说 `float`，
切分出来的图在执行时被自己的返回类型拒绝。这是"红的原因是上游某一层的未定决定"的第 8 例：本页不问怎么补，
只问那一层该保留常量，还是不该。

## ① 现象与红句逐字

```
$ pwsh -NoProfile -File internal\tools\camel-remote.ps1 -Path D:\Projects\Camel-wt\stdlib-reds `
    -Plan test/plans/feat/compile/stated_extents.plan.toml -Tier fast -Jobs 1 -NoGpuWatch
[FAIL] stated_mean_axis_answered_by_the_engine.nvm          216.40 ms
[SUMMARY] total: 23, pass: 20, fail: 1, known failures: 2
```

```
():?:?: [Error]: The value the graph 'split_of_jvp_of_through_library_backward' hands on has type
'float[...]', and the graph declares 'float'; the value is node 7. A return is a position with an
expected type: what a function hands on is of the type the function declares, and nothing is
converted on the way (design principles 5.1) -- an int is not read as a float, and a float[] is not
read as a float. …
(name=RuntimeDiag::ExitTypeMismatch, code=0x040001AE)
```

- 条目：`test/plans/feat/compile/stated_extents.plan.toml#stated_mean_axis_answered_by_the_engine`（`:269`，**没有 `known_fail`**）
- 用例：`test/cases/compile/transforms/stated_mean_axis_answered_by_the_engine.cml`，失败的是它**库那一半**：
  `vjp(through_library)`，`through_library(x: float[]) = mean<0, false>(x)`（值 2.5，余切每个位置四分之一）
- 诊断来源：`src/kernel/execute/pass.cpp:2118`（`GraphExitTypeMismatch`），检查在图的 seal：
  `graph_edges.cpp#checkReturnValueType`
- 复现：`camel <case> std::nvm`，`rc=1`，`stdout` 空

## ② 三层读数（插桩是临时的：读数已取，插桩已删，树已还原）

**第一层，切出来的两半类型是对的**（`transforms/split.cpp#splitHalvesWith`，临时打印）：

```
[lane-dbg] exit=(float, float) result=float tangent=float params=1
```

`(float, float)` 就是 `(R, Tangent<R>)`：结果 `float`，它的切向也是 `float`。**`split` 没有算错。**

**第二层，出事的是被切的那张源图**（同一处临时打印，切向根节点）：

```
[lane-dbg2] split=jvp_of_through_library root=6 type=float[...] kind=11 uri=tensor:mean_axis_stated
```

被切的是 `jvp_of_through_library` —— **jvp lift 建出来的那张图**。它的切向根节点就是这个
`mean_axis_stated`，节点类型 **rank-1 开放数组**，而图声明的是 `float`。

**第三层，为什么那个节点是数组**（`tensor/ops/reduction_ops.cpp#meanAxisStatedInfer`，临时打印）：

```
[lane-dbg3] axis=0 keep=0 ext=0 shape=-1
```

三个参数**都没有常量**（`axis`、`keepdims`、`extents` 全非常量；操作数的形状也不可知）⇒ 按这个算子的定型，
答案只能是 `T[..]`。它没有说谎：在那个图上，这三样确实都是值。

## ③ 关键对照：原图里是常量，`lift` 之后是值

同一段程序，**原图**里这三次调用是常量（`camel <case> std::gir std::nop`）：

```
N01 [label="0", type="DATA", origin=9076, value_type="int"];
N02 [label="false", type="DATA", origin=9077, value_type="bool"];
N03 [label="tensor:mean_axis", type="OPER", origin=9078, value_type="float"];
```

`mean<0, false>(x)` 的 `0` 与 `false` 是 DATA 常量，`mean` 的答案定型成 `float`（秩 0）。

**`lift` 之后它们进了参数表**：`jvp_of_through_library` 里那次 `mean_axis_stated` 拿到的是运行期的
`axis`/`keepdims`，于是定型退到"秩未知"。同一个算子、同一组值，**一次 lift 之间从常量变成了值** ——
这是本页的对照点。

**试过的那 3 行，以及为什么不够**：把 `meanAxisStatedInfer` 改成"`axis`/`keepdims` 是常量、只有
`extents` 是值"时按 `reduceAxisInfer` 的规则从操作数类型读秩（`rank = reduceShape(in.shape, axis, keepDims)`）。
用户级调用确实好了：

```
$ camel <probe>.cml std::gir std::nop        # with <x: float[]>, mean_axis_stated(x, 0, false, shape(x))
G: N04 [label="tensor:mean_axis_stated", … => value_type: float
```

**但红没动**：`[SUMMARY]` 仍 `23 = 20 / 1 / 2`，红句逐字相同。原因就是 ② 的第三层 ——
`lift` 里 `axis`/`keepdims` **已经不是常量**，那次调用走的是"三个都不是常量"的分支，读秩那 3 行根本不进。
⇒ 这**不是**"改 `split` 的 rank-0 定型一处"能补的洞；改的那 3 行已还原。

## ④ 两条路

**(甲) `lift` 保留或折叠算子的常量角度参数。** 即 `jvp_of_through_library` 里那次 `mean_axis_stated`
仍拿到 `0`/`false` 两个常量（原样搬过来，或在 lift 里折一次）。则 `meanAxisStatedInfer` 能定型 `float`，
切向根节点的类型就是 `float`，这张图自己就不会被自己的返回类型拒绝 —— **红自然消失，且不需要动任何定型规则**。
**代价**：lift 得知道"哪些参数属于算子的角度参数、并且是常量"，于是"规则右边引用的是原图的哪些节点"
这件事要在变换层被当成不变量维护；常量一旦真来自运行期，这条不变量要能正确退化。

**(乙) 不保留。** 那么 rank-0 的切向在类型上就只能说 `T[..]`（这是诚实的：那个图上它确实是值），
而 `split` 给切向根节点用的 `float` 声明要另外想办法 —— 要么切分接受"声明比值宽"（等于放松
`checkReturnValueType`），要么在切分处按声明做一次转换（`T[..]` 到 `T` 的转换在秩 0 上没有内容，
但要把"内容为空"和"rank-0 数组"这一对讲清楚）。
**代价**：它把一次定型问题搬到了切分或 seal 上，而 seal 的规则是 5.1（不做隐式转换）；
放松它比在 lift 里保留常量影响的面大得多。

## ⑤ 出处与边界

- **设计原则里没有关于"lift 如何处理角度参数"的条文**。查过：
  - `docs/design-principles.cn.md` 全文搜 `lift` / `角度参数` / `angle` —— 只有两处提到提升（`:722`
    "求导由局部规则与三个通用的图算子组成"、`:724` "**线性与提升不进类型系统**"），都不说参数怎么传；
  - `docs/` 全树搜 `角度参数` / `angle parameter`：**一处也没有**；
  - `docs/design/` 下与提升有关的文档（`architecture/abstractions.cn.md`、`graph-model/README.cn.md` 等）
    讲的是分层与图表示，不讲规则右边怎么接原图的常量。
  ⇒ 所以这是给负责人的问题，不是我自己能拍的。
- `stated_extents.plan.toml:55` / `:82` 的 `known_fail_ends_when` 属于**另外两条**
  （`:40 stated_mean_axis_gradient`、`:67 stated_mean_axis_element_gradient`），**红的那条（`:269`）没有
  `known_fail`** ⇒ **本页不涉及改任何标记**，也不涉及改期望字符串。
- 相关但不同的一件事：`internal/reviews/2026-11-04-a-rank-zero-cotangent-is-read-as-a-pointer.cn.md`
  （秩 0 余切被当成指针读）讲的是**转置端口**那一侧，已裁（端口按实写 `T[..]`，转换在一处做）。
  本页是**切向（jvp）那一侧**，而且争点不是端口类型，是常量在 `lift` 里还在不在。
- 读数出处：单跑 `test/plans/feat/compile/stated_extents.plan.toml`，`-Tier fast -Jobs 1`，
  run `20261129_183405_74980_sb07`（基上）、`20261129_183734_35732_43jm`（那 3 行改动之后，结论未变）；
  树 `lane/stdlib-example-reduce-int @ 995101081c`。