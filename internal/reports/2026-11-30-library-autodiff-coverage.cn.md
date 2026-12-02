# 库里的求导能不能顶替引擎的 `with_grad`/`grad`：覆盖读数（2026-11-29 实测）

- 状态：**只读调查**，不改仓库文件、不构建。读数在 docker 容器 `camel-lanes` 里用 `/work/dm/eval/out/latest/bin/camel`
  跑出（构建修订 `ea778b18ec`，develop 尖，`builtAt 2026-11-29T13:27Z`，其 stdlib 的 `rulesets/transpose.cml` 与本树逐行对得上）。
  草稿程序全在 `/work/dm/scratch-libad/`（`libwg.cml` 是我写的库层 `with_grad`，`t*.cml` 是各项探针，`run.sh` 同时跑 nvm 与 fvm）。
- 设计依据：`docs/design/program-transforms/README.cn.md` 4.4、5、6（第 5 步「自动微分全部计划转到新路线，全过后删 `pullback.cpp`」；
  第 3、4 步「直线与调用，再分支，再循环」），`docs/design-principles.cn.md` 9.9，以及 11-25 的盘点
  `docs/design/program-transforms/route5-one-derivative-census.cn.md`。
- 标记：**【实测】** 是我这次跑出来的；**【猜】** 是没有跑过的推断或估算。

## 0. 结论（先说）

1. 库**今天顶替不了**引擎的 `with_grad`。对论文主例（`ort_grad_loop.cml`：带 `with` 结构体权重、尾递归、数据决定轮数、`f32[...]` 开放形状、`v @ m.w` 向量乘矩阵），
   库在 **jvp 阶段就拒绝**（`transforms: jvp has no forward transform for this function`，没有任何构造名），拆掉其他障碍后还会在 **split 阶段**拒绝递归（`split has no rule for this function`）。
2. 比拒绝更糟的是**两处静默给错数**（引擎对）：
   - 向量在左的矩阵乘（`x @ w`，`x` 一维、`w` 方阵），余切不是常数时，`w` 的梯度按行广播错了，**不报错**（§3.3）。`ort_grad_loop` 的 `v @ m.w` 正是这个形状。
   - 把权重以 `with` 值传给被调函数（`iterate<m>(…)`、`forward<m>(x)`、`cube_in<x>()`——整个 `with` 写法的日常形态），库把它当常数，**梯度少掉这条腿**（`outer = k³ + x` 在 2.0 处答 1.0，引擎 13.0；§3.4）。
3. 库**能答**的是：直线标量码、调用（普通参数）、分支（`if`）、固定轮数 `loop … for … in [数组]`（磁带按轮倒走）、`opt::cse` 之后再求导、`has_aux`（只有一种写死的形状）、
   带 `?`/`[3,4]` 形状的单层张量、案例 `examples/case-study/train.cml` 的线性回归。数值与引擎在 nvm、fvm 上逐位相同（见 §2 表）。
4. 让 `with_grad` 搬到库、且论文主例（循环）能过的**最小改动集**与规模估计见 §6：约 **1500–3000 行 C++ 加 100 行 Camel 加测试**【猜】，主体是「递归被调函数的 split/transpose」与「`with` 被调函数的权重方向」。

## 1. 怎么跑的

库层 `with_grad`（引擎是 `import { with_grad } from autodiff`）按 `vjp.cml` 的 `grad` 抄形：

```camel
// /work/dm/scratch-libad/libwg.cml
import rulesets.jvp
import rulesets.transpose
import { first_with_as_param, jvp, split, transpose } from transforms
import { is_function, Tangent, WithOf, ParamsOf, ResultOf, FirstOf } from types
export type ValueAndGradient<F> = <...WithOf<F>>(...ParamsOf<F>) => (ResultOf<F>, Tangent<FirstOf<WithOf<F>>>)
#macro
export func with_grad::<F>(f: F) => ValueAndGradient<F> when is_function::<F>() {
    let forward = split(jvp(first_with_as_param(f)))
    return func <w, ...ws>(...xs) {
        let (value, lin) = forward<...ws>(w, ...xs)     // 一趟前向同时给值与线性半
        let cotangents = transpose(lin)(1.0)
        (value, cotangents.0)
    }
}
```

一个发现（【实测】）：`ValueAndGradient<F>` 在 `src/stdlib/types.cml` 里**没有**（只有 `Gradient<F>`、`Vjp<F>`、`Pullback<F>`、`Jvp<F>`、`Transpose<F>`；它只在引擎的不编译签名页里被引用）。
不写它，`with_grad` 要么报 `ReturnTypeMismatch`（照 `Gradient<F>` 写，答的是对 `(float,float)`），要么报 `LambdaParameterWithoutType`（不写返回类型）。所以库层 `with_grad` 至少要先加这个类型（`with_grad_from_the_library.cml` 的头注也说"库名已删，因为体没写"）。

## 2. 逐项读数

「E」引擎，「L」库（`grad` 或我写的 `with_grad`），容差：标量/f64 取逐位相等，f32 张量取 1e-6（实际全部逐位相同或明显不同，没有擦边的）。nvm 与 fvm 每一行都同答，下表不再分列。

| 项 | 程序 | E | L | 判定 |
|---|---|---|---|---|
| 1 直线 | `with<x> sq() = x*x` at 3 | (9, 6) | (9, 6) | 一致 |
| 1 直线 | `weighted(y)=x*y+x`，x=3,y=2 | (9, 3) | (9, 3) | 一致 |
| 1 调用 | `helper(x)*helper(x+1)`，普通参数的被调，x=2 | (50, 70) | (50, 70) | 一致 |
| 1 分支 | `if x>0 then x³ else -x`，x=2 与 x=-2 | (8,12) (2,-1) | (8,12) (2,-1) | 一致 |
| 2 定轮数循环 | `loop s=0.0 for i in [1,2,3,4] do s+x*x*i`，x=3 | (90, 60) | (90, 60) | 一致 |
| 2 定轮数循环 | `loop s=1.0 for i in [1,2,3] do s*x+i`，x=3 | (45, 35) | (45, 35) | 一致 |
| 2 范围循环 | `loop s=x for i in 0 .. 3 do s*x+1`，x=2 | (23, 37) | **拒绝** | 见 R3 |
| 2 数据决定轮数（while） | `loop s=x while s>1 do s/2+0.01x`，x=16 | (0.81, 0.050625) | **拒绝（内部错）** | 见 R4 |
| 2 数据决定轮数（递归，标量） | `go(i,n,v)` 以 `if i>=n` 终止，n=int(x)，x=3 | (33.5, 30.5) | **拒绝** | 见 R1 |
| 2 论文主例 A/B（`ort_grad_loop`，f32[...]，struct 权重） | n=3，x=[1.7,1.5,-1.3] | 值 -0.2532057，梯度 3×3 | **拒绝** | 见 R2 |
| 2 同上去掉递归（struct 权重，stated 形状，不递归） | `plain` | 同引擎 | **静默错值** | 见 §3.3 |
| 3 线性回归 `examples/case-study/train.cml`（库 `grad`；引擎版把 import 换成 `autodiff`） | 200 步 | loss 3.75 → 0.0000，w=[1.9999925, -0.99998784] | 完全相同 | 一致（该文件本来就用库） |
| 3 MLP 两层 + relu + 偏置，`Mlp` struct，`f32[...]`、`f32[?,?]` | 4×权重 | 有梯度 | **拒绝** `jvp has no forward transform`（`forward<m>` 被调，原因 `cause: body`） | 见 R5 |
| 3 同上 stated 形状 f32 | | | **拒绝** `jvp has no forward rule for tensor:relu (No matching function found … float[...], f32[...], int[], int[])` | 见 R6 |
| 3 同上 stated 形状 f64 | | | **拒绝** `transpose has no transpose … law matmul_stated_t … ranks (0, 2, 1, 1)` | 见 R7 |
| 3 同上换 tanh、两层 | | | 同 R7 | |
| 3 `mean` 配开放形状 `f32[?,?]`（case-study 用 `sum` 绕开了） | `mean(x @ w + b)` | 有梯度 | **拒绝** `TransposeNeedsParameterShape` | 见 R8 |
| 4 `loss->opt::cse` 之后求导 | `w*x + w*x + x*x`，w=2,x=3 | (21, 6)，与不优化相同 | (21, 6)，`grad` 与 `with_grad` 都是 | 一致 |
| 5 二阶 `grad(grad(square))<2.0>()` | `x*x` at 2 | d1=4，d2=**2.0** | d1=4，d2=**拒绝（内部错）** | 见 R9 |
| 5 `has_aux` | `loss(w)=(w*w, w+10)`，w=3 | ((9,13),6) | ((9,13),6) | 一致（但库的 `has_aux` 只有这一种写死的形状） |

## 3. 拒绝与静默错的逐条读数

> **§3.3 的那条静默错值已于 `228b9ad28c`（2026-11-29，"vjp: the cotangent of the other operand of a vector-matrix product is spread along the right axis"）修掉；本节保留为当时的读数。** 当尖复测（`vjp` 库侧 vs `with_grad` 引擎侧）在 float 2×3、f32 3×3、f32 2×3（非方阵）三组上最大绝对差**恰为 0**，非方阵也不再抛 `TensorDimensionMismatch`；该提交同时新增 `test/cases/compile/transforms/matmul_transpose_nonuniform_cotangent.cml`（非均匀余切、四条腿）。
> **§3.4（`with` 传入的值被当常数）在当尖也不复现**：原例 `with <k: float> cube_in()` / `with <x: float> outer()` 的 `cube_in<x>() + x`，`x=2`，引擎 `(10.0, 13.0)`、库 `(10.0, 13.0)` 一致（手算 `3x²+1 = 13`）。本节与 §3.3 一样是当时的读数。

### 3.1 拒绝（给出原文与位置）

标注的位置是**抛出处**的源文件行（本树即构建所用的树）。

- **R1 递归被调函数不能 split。** 标量递归、张量递归（有无 struct 权重、有无数据决定的次数）都一样：
  - stderr：`READING_REFUSAL {"transform":"split","function":"jvp_of_rec_scalar_go","cause":"forward","construct":"a port"}`，然后
    `READING_REFUSAL {"transform":"split","function":"jvp_of_rec_scalar__first_with_as_param","cause":"callee"}`；
  - 用户看到：`error[RuntimeDiag::RuntimeError]: transforms: split has no rule for this function.`，指在库 `split(jvp(...))` 那一行。
  - 抛出：`src/stdlib/transforms/split_internal.h:531-535`（`refuseAt(… "a port", "the port is not a parameter of the graph, so neither half takes it")`），
    句子的统一出口在 `src/stdlib/transforms/split_operator.cpp:135`（`"transforms: split has no rule for this function"`）。
  - 含义：递归被调函数的 `jvp_of_go` 里，递归调用把 `with` 权重（`x`）作为端口再读一遍，`split` 没有它的拷贝（既不是参数也不是捕获）。**这是论文主例要的那堵墙**（论文称「前向是线性递归，返回 (value, pullback)，递归调用的 pullback 被闭包捕获」，库的 `split` 还没有这一形态）。
- **R2 论文主例整体。** 结构体权重 + 递归被调：
  `error[RuntimeDiag::RuntimeError]: transforms: jvp has no forward transform for this function.`（无构造名，无 `READING_REFUSAL` 行），指在库 `jvp(` 一列。
  抛出：`src/stdlib/transforms/jvp_operator.cpp:234`（`refusedOrigin == kInvalidOriginId` 且没有 `refusedConstruct` 时的整句回退）。把 `m` 换成裸 `f32[3,3]` 张量权重后，jvp 通过，变成 R1。
  所以 struct 权重经 `with` 传给递归被调这一步，jvp 就不认（见 §3.4，同源）。
- **R3 范围循环 `for i in 0 .. 3`：**
  `transforms: jvp has no forward transform for this function (a loop the forward lift could not rebuild: the next round's state has no lifted form).`
  抛出：`jvp_operator.cpp:234`，原因句来自 `src/stdlib/transforms/jvp.cpp:3312`、`:3396`（`loopGiveUp = "the next round's state has no lifted form"`）；`jvp.cpp:1648` 对 `LoopKind::While` 直接 `continue`，数组以外的迭代器（`Range` 的 `for` 算子答的是流）没有切线空间。
  对照测试：`test/cases/compile/transforms/jvp_range_loop_names_its_iterable.cml`。
- **R4 `while` 循环：**
  `error[RuntimeDiag::PassInternalError]: Pass 'std::nvm' failed with an internal error: Runtime graph 'jvp_of_w_halve__first_with_as_param' has LOOP node 23: state 0 is a 'float' in the condition and a '(float, float)' in the body.`
  这是**缺陷**（编译器自己造出坏图），不是命名拒绝。位置：校验处 `src/kernel/runtime/loop.cpp:336-346`；成因在 `src/stdlib/transforms/jvp.cpp:3318-3345` 的 `LoopCond` 区域：
  注释写着"条件读到一个对子端口时，要经过对子的值半取出，这个投影没写，所以读到就**按名拒绝**"，实际没拒绝，而是给条件区留了旧类型的端口。引擎对同一程序答 (0.81, 0.050625)，转置侧对 while 其实是认的（`test/cases/compile/transforms/transpose_loop_condition_reads_state.cml`）。
- **R5 `forward<m>(x)`：被调函数以 `with` 值接权重：**
  `READING_REFUSAL {"transform":"jvp","function":"forward","cause":"body"}` + `transforms: jvp has no forward transform for this function.`（`jvp_operator.cpp:234`）。
  `fwd<m>(x)`（只含 `x @ m.w`）同样被拒。
- **R6 `relu` 在 f32 上：**
  `transforms: jvp has no forward rule for `tensor:relu` (No matching function found for argument types: <> (float[...], f32[...], int[], int[]).)`
  抛出：`src/stdlib/transforms/jvp_operator.cpp:253`；根因是规则本身：`src/stdlib/rulesets/jvp.cml:719-721` 的 `jvp_relu` 写成 `mul_stated(where(x > 0.0, 1.0, 0.0), dx, shape(x), shape(x))`，
  `where(…, 1.0, 0.0)` 是 `float[...]`（f64），和 `f32` 的 `dx` 配不上。f64 才过。基准里的 MLP 全是 f32。
- **R7 两个张量参数都在链上的矩阵乘：** `sum((x @ m.w1) @ m.w2)`，stated 形状、f64：
  `transforms: transpose has no transpose for this function: the law `matmul_stated_t` has no cotangent for `tensor:matmul_stated` at operands of rank (0, 2, 1, 1), and no instance of its body applies: No matching function found for argument types: float[...], float[...], float[4, 2], int[]. (node 31).`
  抛出：`src/stdlib/transforms/transpose_operator.cpp:555`；规则在 `src/stdlib/rulesets/transpose.cml` 的 `matmul_stated_t`（约 780 行起）。单层（左边是常量输入）过，两层（左边也带切线）不过。**这意味着库今天对多层网络的权重梯度整个给不出来**。
  （我没追"为什么第一个操作数是 rank 0"，这是读数，不是诊断。）
- **R8 开放形状 + `mean`：** `error[RuntimeDiag::TransposeNeedsParameterShape]: The transpose of 'split_of_jvp_of_f__first_with_as_param_backward' needs the shape of the parameter at position 2, and the type 'f32[?, ?]' does not state it.`
  诊断登记：`src/kernel/core/error/diagnostics/messages/runtime.cpp:257`，示例 `test/cases/modules/autodiff/transpose_needs_parameter_shape.cml`。
  `f32[...]` 上 `x @ w` 也是同一句。引擎对 `f32[...]` 完全能答，论文主例与全部基准都用 `f32[...]`。`case-study` 之所以能过，是因为只用 `sum` 与 `shape(X)[0]`，没碰 `mean`/matmul 的形状。
- **R9 二阶 `grad(grad(f))`：**
  `error[RuntimeDiag::PassInternalError]: … Runtime graph 'jvp_of___g_595____first_with_as_param' breaks its edge invariants (1 violation(s)): … element 1 of a (float, (float) => float pure) is a (float) => float pure, the node is a (float, float) => (float, float) pure.`
  检查在 `src/kernel/runtime/graph_edges.cpp:1004`。**和 `vjp.cml` 注释、计划 `nested.*` 的 known_fail 理由都对不上**（它们写的是 `jvp has no forward transform` 或 `the callee's transpose was built, but the parameter at position 3 …`），说明这堵墙又挪了一步，现在是造图缺陷而不是拒绝。引擎二阶 `grad(grad(square))<2.0>()` = 2.0。

### 3.2 与引擎答案相同的写法（小结）

标量直线、普通参数调用、`if`、数组上的定轮数 `loop`（包括轮间状态相乘）、`opt::cse` 之后、`has_aux` 单一形状、带 `?` 的线性回归。这些**今天就能搬**。

### 3.3 静默给错数（引擎对）

向量左乘矩阵 `x @ w`（`x: f32[3]`、`w: f32[3,3]`），损失 `sum(tanh(x @ w))`，x=[1.7,1.5,-1.3]，`w` 取固定 3×3：

```
引擎 w 梯度:  [[1.5323644, 1.6715907, 1.2031816], [1.3520862, 1.4749329, 1.0616308], [-1.171808, -1.2782751, -0.92008]]
库   w 梯度:  [[1.5323644, 1.5323644, 1.5323644], [1.4749329, 1.4749329, 1.4749329], [-0.92008, -0.92008, -0.92008]]
```

手算 `dW[i][j] = x_i·(1−tanh²(z_j))`，引擎对。库给的是 `x_i·s_i`（余切沿错的轴广播）。再试一例 `sum((x@w) * [1,2,3])`：库给 `[[1.7,1.7,1.7],[3.0,3.0,3.0],[-3.9,…]]`，引擎 `[[1.7,3.4,5.1],…]`。
非方阵 `w: f32[3,2]` 时库不是静默错，而是 `TensorDimensionMismatch: broadcast: cannot broadcast [2] to [2, 3]`，抛在 `src/stdlib/rulesets/transpose.cml:659`（带形状版在 `:764`）。

根因：`transpose.cml` 的 `ct_of_b`（行 655-662）与 `ct_of_b_stated`（行 762-767）对「左操作数是行向量」的外积写成
`transpose(broadcast_like(ct, transpose(b)) * broadcast_like(a, transpose(b)))`：`ct` 的长度是 `b` 的列数，对 `transpose(b)`（`[列, 行]`）按 numpy 末轴对齐就沿着行走了。
**现有测试看不见它，因为 `matmul_transpose_vector_lhs.cml` 的余切全是 1（`sum` 在最外层）**，且方阵里 `ct` 恰好能广播过去。修法很小（外积直接按 `a` 列向量、`ct` 行向量相乘，或 `matmul(reshape(a,[n,1]), reshape(ct,[1,m]))`）【猜】，但要补一条余切非均匀的测试。

### 3.4 静默丢梯度：权重经 `with` 传给被调函数

```camel
with <k: float> func cube_in() => float { return k*k*k }
with <x: float> func outer() => float { return cube_in<x>() + x }
// x = 2：引擎 (10, 13)；库 with_grad (10, 1)
```

库把 `with` 值当常数（`with_value_call_is_not_lifted.cml`、`first_with_as_param_moves_the_weight.cml` 头注：「`with` 值是常数，切线是它的类型的零」）。`first_with_as_param` 只把**入口函数**的权重搬成普通参数；
入口函数里写 `cube_in<x>()` 时，`x` 又落回被调函数的 `with` 位，方向就断了。结果 `d/dx(k³ + x) = 12 + 1` 只剩 1。没有拒绝，没有警告。
`ort_grad_loop`（`iterate<m>`）、基准的 `forward<m>(x)`、`loss<m>` 都是这一形态，所以这不是边角：**整个 `with` 写法对库就是一个洞**。
（R5/R2 里能拒绝的那些，是 jvp 碰巧在别处先停了；这个例子没停。）

## 4. 测试面计数

用 `git grep -l`（只算 `.cml`）：

| 范围 | `from autodiff` | `from vjp` | 两者都有 |
|---|---:|---:|---:|
| `test/` | **326** | **146** | 56 |
| 其中只有一种 | 270（只引擎） | 90（只库） | |
| `benchmarks/ examples/ showcase/ internal/exemplars/` | 56（引擎） | 18（库，示例 `case-study`、`showcase/c3-char-transformer`） | |

只用引擎的目录：`test/cases/modules/autodiff` 120、`modules/onnx` 34（论文的 ONNX 导出全走引擎，`ort_grad_loop` 在这里）、`modules/nn` 19、`modules/tensor` 14、`modules/tiles` 11、`loops` 9、`compile/transforms` 17、
`modules/optim` 4、`perf` 4。库：`compile/transforms` 101、`modules/autodiff` 13、`transforms/nested` 9、`transforms/compositions` 8、`transforms/split` 6、`transforms/transpose` 4。
11-25 盘点的口径是求导家族 517 条用例（引擎入口 246、库入口 220、两条腿 8）。我的数字按文件算，口径不同，量级一致。
所有基准（`mlp`、`gru`、`lenet`、`resnet`、`transformer`、`finetune` 等 16 个以上目录）都 `import { grad, with_grad } from autodiff`。

## 5. 引擎有、库没有的特性

【实测】或【读自盘点】：

1. **`with_grad` 这个名字本身**、`grad(f, has_aux: true)`、`with_grad(f, has_aux: true)` 四个算子（`src/stdlib/autodiff/signatures/autodiff.cml:46-76`）；库有 `vjp`/`grad`/`has_aux` 三个名字，`has_aux` 只写了一种形状（一个 `float` 参数，结果二元组）。库缺 `ValueAndGradient<F>`、`ValueAndGradientAndAux<F>`、`GradientAndAux<F>` 三个类型（`types.cml` 里没有）。
2. **开放形状**：`f32[...]`、`f32[?,?]` 的 `mean`/`matmul`（R8）；论文主例与所有基准都靠它。
3. **递归被调函数、数据决定的递归、数据决定的 `while`**（R1、R4）。
4. **`with` 值传给被调函数时的权重方向**（§3.4）。
5. **二阶**（R9）。
6. **`#vjp(rule)` 用户律**：只有引擎读（`src/stdlib/autodiff/rules.cpp#ruleOf`）；库读的是 `#transpose(rule)`/`#jvp(rule)`。
7. **注册诊断 `SemanticDiag::NotDifferentiable`（0x000150）** 与整段改写建议（`src/stdlib/autodiff/operators.cpp#GradResolver`）；库的拒绝是 20 多句 `transforms: …` 文本，部分无构造名。
8. **规则缺口**（盘点 §6，我没复核）：15 条真缺的律：`nn` 7 个、`math:erf/erfc` 4 个、`pow`、`slice_sub`、`sqrt_d`、`idx_take`；还有 f32 的 `relu`（R6，盘点没记）。
9. **ONNX 导出的求导路径**：`test/cases/modules/onnx/` 的 34 个 `from autodiff` 文件（导出器读引擎产出的图形态，库图是否能导出未测）。

反方向（库有、引擎没有）：非标量结果的 `vjp`/`jvp`、`pullback` 作为一等值、`first_with_as_param`、规则集可换。

## 6. 让 `with_grad` 搬到库、并过论文主例（循环）的最小改动集

目标：`ort_grad_loop.cml` 的 `loss_a`/`loss_b` 经「库层 `with_grad`」得到与引擎相同的 (值, 梯度)（f32 容差 1e-6，nvm 与 fvm），不改该文件的函数体，只把 import 换成 `vjp`。
**规模为我的估计，全是【猜】**；行数取新增加修改的 C++/Camel 代码，不含测试与文档。

| # | 改动 | 文件 | 规模【猜】 | 为什么必需 |
|---|---|---|---|---|
| a | 修向量左乘矩阵的右操作数余切（§3.3）；补一条余切非均匀、非方阵的测试 | `src/stdlib/rulesets/transpose.cml` 655-662、762-767 | ~15 行 Camel + 2 个用例 | 论文例的 `v @ m.w` 不改会给**错梯度**，其余全做对也白做 |
| b | `with` 值传入被调函数时，让权重方向穿过（把被调的 `with` 表提升到值半，或在 `first_with_as_param` 之后对每个以 `with` 值接权重的调用也搬一次）；至少在不递归的被调上先对（`cube_in` 例） | `src/stdlib/transforms/jvp.cpp`（`jvpCalleeSignature` 一带，该路径 11-05 删过一次）、`first_with_as_param_operator.cpp` | 300–600 行 C++ | §3.4 的静默丢腿；`iterate<m>` 就是它 |
| c | **递归被调函数的 `split` 与 `transpose`**：自递归的被调，前向是对 `(value, residuals)` 的线性递归，转置侧沿递归倒走；pullback 作为闭包随残差带回（论文那句话）。含解 R1 的「端口」问题 | `split.cpp`/`split_internal.h`/`split_loop_cut.cpp`、`transpose/` 目录、`transpose_operator.cpp` | 800–1800 行 C++ | 论文主例的主体；不做就是 R1 |
| d | 开放形状 `f32[...]` 的形状作为残差带到线性半（`TransposeNeedsParameterShape` 不再拒）；或先要求主例写 stated 形状（降级，不改文件体的目标就不成立） | `jvp.cml` 的 `*_stated` 家族、`split` 的形状残差、`transpose` 的 `matmul_stated_t`/`mean_stated` 等 | 200–500 行 Camel + 100–300 行 C++ | `ort_grad_loop` 全是 `f32[...]`，R8 |
| e | 修 `matmul_stated_t` 在左操作数带切线（多层）时的拒绝（R7） | `transpose.cml`（`matmul_stated_t` 约 780 行起）、`transpose` 规则展开 | 50–200 行 | 主例里 `tanh(v @ m.w) + v*0.5` 的 `v` 在循环里就是带切线的左操作数 |
| f | `ValueAndGradient<F>`、`ValueAndGradientAndAux<F>`、`GradientAndAux<F>` 三个类型；`vjp.cml` 增 `with_grad`（上面 `libwg.cml` 的 8 行）与 `has_aux` 参数形式 | `src/stdlib/types.cml`、`src/stdlib/vjp.cml` | ~60 行 Camel | 名字与类型本身 |
| g | 以上之后，`ort_grad_loop` 的 `if sum(v) > 0.0 then … else …`（`loss_b`）进递归体里的分支：库对分支已行（§2），递归里的分支要与 c 一起测 | 测试为主 | 含在 c | |
| h | `relu` 的 f32 规则（R6，主例没用 relu，但基准用；做 `with_grad` 全搬必需） | `jvp.cml:719-721` | ~5 行 | |
| i | `while` 循环的条件区重定型（R4）：主例是递归形态，不依赖它，但「循环」整个章节与设计第 3/4 步要它 | `jvp.cpp:3318-3345`、`loop.cpp` 校验 | 100–250 行 C++ | 非主例必需 |

最短路径（只为过主例）：a + b + c + d + e + f，**约 1400–3200 行**【猜，上下界差一倍，因为 c 的难度我无法在不读 `split_loop_cut.cpp`/`transpose/` 全文的情况下收窄】；
其中 c 是单点风险（一件事，建议单开一格，按「瓶颈修复一件一格」处理）；a 和 f 可以今天做，且 a 是**与搬迁无关的正确性缺陷，应当立刻修**，因为它已经能让现有库路线给错数。

建议的验收读数（判据不可放松）：
1. §3.3 的两个程序（方阵、非方阵）库与引擎逐位一致；
2. `cube_in<x>()` 例库 = 13.0；
3. `ort_grad_loop.cml` 把 `with_grad from autodiff` 换成库，A、B 两条在 n=3（`x=[1.7,1.5,-1.3]`）上与引擎在 1e-6 内一致，nvm、fvm 各一遍；
4. 再用 n=1 与 n=5 的 x 各一遍（轮数变，梯度形状不变）。

## 7. 没做的和不确定的

- 我没有跑 `benchmarks/mlp/model.cml` 原文（它依赖 `camel_bench` 与环境变量，且本机少跑重测试）；用等价的小 MLP（两层、relu、偏置、struct 权重）代替，三种类型写法都试过。结论（R5–R8）对原文成立的把握是高的，但不是实测原文。
- `ort_grad_loop.cml` 我也没按原文运行（它读 `w.npy`/`x.npy`，由 `ort_grad_loop.py` 驱动），而是把函数体原样抄进探针、数据改为内联张量，且只有 `with_grad` 那一处换成库层写法。
- R9 的内部错与计划 `nested.*` 的 known_fail 理由对不上，没有追是哪次合入造成的。
- 盘点的 15 条缺律、`#vjp` 读者、`NotDifferentiable` 是读自 11-25 的盘点，没有重跑。
- §6 的行数全是估计。
- 草稿目录 `/work/dm/scratch-libad/`（容器内）可复现全部读数：`t1`（直线/调用/分支）、`t2*`（循环）、`t3*`（论文主例）、`t4*`（struct 与矩阵乘）、`t5-t9`（MLP）、`t10`（opt）、`t11*`（二阶）、`t12`（has_aux）、`t13`（`with` 被调）。
