# `lift` 该不该保留算子的角度参数（`mean<0,false>` 的 `0` 与 `false`）

**同题页**：`internal/reports/2026-11-29-exit-type-declared-vs-produced.cn.md` —— **同一句红**（`split_of_jvp_of_through_library_backward` / 值 node 7），那页已判「**真缺陷**，落点在同一段 `split` 库代码，`float[...]` 是**秩未知**、不是少轴」。**本页不另立结论**，补的是"为什么秩未知"这一条**机制**；两页若真冲突，**以有实测的那一页为准**，冲突由负责人裁（见末节「与那页的关系」）。

**状态**：已答（决策者）。下面"答复"一节的前提经实测不成立，以"更正"一节为准。

## 更正（决策者，按实测）

实测表明常量没有在提升里丢：`axis`、`keepdims` 原样到了规则拼接处。真正的原因有两处：
- 规则体拼进图时，算子节点沿用的是规则体按符号形参推出的类型 `float[...]`，没有按拼进来的实参重新定型；
- `meanAxisStatedInfer` 在 `extents` 是运行期值（`shape(xs)`）时，即使 `axis`、`keepdims` 是常量，也不按操作数的秩定型。

修法：在规则拼接处，算子节点按拼进来的输入重新定型，只接受更精确的类型；`meanAxisStatedInfer` 在 `axis`、`keepdims` 是常量时，按操作数的秩定型，因为秩与 `extents` 的值无关。两处都在产出类型的地方修，没有放松返回检查，也没有在 `split` 兜底。用例 `stated_mean_axis_answered_by_the_engine` 已转绿，另两条 `stated_mean_axis_*_gradient` 也已转绿，去掉了 known_fail。

下面"答复"一节里"常量要保留、不放松检查"的原则仍然成立，只是这次的红不是它造成的。

## 答复（决策者）

走 (甲)：`lift` 保留算子角度参数里的常量。这不是原则问题，不用等负责人：变换不改语义，原图里是常量的东西，变换之后仍是同一个常量；把它降成运行期值，丢的是类型上本来已知的信息（这里丢掉了秩），后果只能由下游去兜。(乙) 要么放松返回位置的检查，要么在切分处补一次转换，都是在违反 5.1 的地方替上游的信息丢失买单，所以不取。

- **怎么做**：规则右边引用到算子的角度参数时，`lift` 照搬原图里那个节点；它是 DATA 常量，就在提升出的图里放同一个常量，不进参数表。只有原图里它本来就是运行期值时，才作为值传进来；这时定型退到 `T[..]` 是诚实的，退化是自然的，不需要另立不变量。
- **落点**：在 `jvp` 的提升里，即建规则右边、为它取实参的那一处，修一次。`meanAxisStatedInfer` 等定型规则不动，`split` 不兜底。
- **判据**：`stated_mean_axis_answered_by_the_engine` 转绿；库、引擎、中心差分三方一致；`jvp_of_through_library` 里那次 `mean_axis_stated` 的 `axis`、`keepdims` 是 DATA 常量（用 `std::gir` 看）。
- **与同题那页的关系**：那页定的落点"split 造出的后半图自己声明 `float`、交出 `float[...]`"是症状所在。本页这一步是根因：常量保住了，切向根节点自然是 `float`，那页不需要另修。

这条交给正在修四条已知红的子代理，它手上就有这个用例。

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

## 与那页的关系

同一句红有两页，是因为我写这一页之前没有查到那一页（派工时也没查）——**撞题的责任不在读的人**。
两页的分工写在这里，免得后来的人把它们读成两个结论。

**(a) 那页判的是「缺陷 + 落点」，本页补的是「为什么秩未知」。** 那页
（`internal/reports/2026-11-29-exit-type-declared-vs-produced.cn.md`，`lane/order-bearing-terms @ 53c10e9e96`）
把这条红判成**真缺陷**：`split` 造出的后半图自己声明 `float`、自己交出 `float[...]`，两条都在同一段库代码里；
并且写明 `float[...]` 是**秩未知**，不是少了一个轴。本页不重复那个判断，只补它的**上游一步**：
秩为什么未知 —— `meanAxisStatedInfer` 在这次调用上读到 `axis=0 keep=0 ext=0 shape=-1`（三个参数都不是常量），
而原图里 `mean<0,false>` 的 `0`/`false` 是两张 DATA 常量（②③ 有读数）。**常量是在 `lift` 里变成值的。**

**(b) 实测结论：`splitHalvesWith` 两半的类型是对的。** `[lane-dbg] exit=(float, float) result=float
tangent=float params=1` —— `(R, Tangent<R>)` 就是 `(float, float)`。所以"秩未知"**不是切分造成的**：
切分按声明派活，派的是对的；是它拿到的那个切向根节点（`root=6`，`tensor:mean_axis_stated`）已经带了
`float[...]`。这一条也把本页与"改 `split` 的定型"这个方向分开：那 3 行的改动试过、红没动（③）。

**(c) 口径与裁决。** 本页按负责人的口径写：**不另立结论，补的是一条机制**。所以——
- 若两页结论一致（那页说缺陷、落点在 `split`；本页说秩未知源自 `lift` 丢常量，两件事不互斥），
  则**先修 `split` 那一处，`lift` 的常量问题作为第二件事记在这里**；
- 若两页结论真冲突（例如有人认为"缺陷就在 `lift`，不该由 `split` 兜"），**以有实测的那一页为准**，
  同题两页的取舍**由负责人裁**，不由本文或那篇自己定。
- 两页都写清这一条：**同题页存在**是事实，**结论只有一个**也是要求。