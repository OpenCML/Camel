# 训练步导出的图今天无法被观察

一句话：`dump` 与 `trace` 是**命令行 pass** 的参数，而训练步导出走的是**库函数的调用**；库函数的 `with` 列表里没有这两个名字，所以这张图今天打不出来。

被量的东西：`benchmarks/resnetbn/model.cml` 的训练步导出（`export_step` → `export_model<out: path>(step, (m, bench_input(), s))`），产出 6205 个节点的 ONNX。本文只写**今天不能观察**这件事，以及**要观察需要什么**；链条本身（5153 个 `Add` 从哪来）另有读数，附在末尾免得下一个人重查。

---

## 一、症状：编译器在语义检查就拒绝

把调用点改成 `export_model<out: path, dump: true>(step, ...)`（`benchmarks/resnetbn/model.cml:278`）后，**编译期**（不是运行期）就停：

```
error[SemanticDiag::WithArgumentUnknown]: 'dump' is not a 'with' parameter of
  '<out: string, dynamic_axes: int[], target: string> (fn: F, example: E) => void! uses var fs'.
    --> benchmarks/resnetbn/model.cml:279:43
     |
 279 |     let r = export_model<out: path, dump: true>(step, (m, bench_input(), s))
     |                                           ^^^^
help: A name in a 'with' argument is written as in a struct literal, 'name: value',
      and must be one of the callee's 'with' parameters.
```

读出来的三件事：

1. 库函数 `export_model` 的 `with` 参数**只有三个**：`out: string`、`dynamic_axes: int[]`、`target: string`；
2. `dump` 不在其中 ⇒ 它是**别的层**的名字；
3. 拒绝发生在**语义检查**，所以连一张"能跑但没 dump"的图都不会产出来——这条路不是"打开了没用"，是**根本打不开**。

## 二、`dump`/`trace` 属于哪一层

`docs/cli.md:303` 把 `onnx::export_model` 的参数列成：

> `out: string = ""`（the model file；见下文）、`trace: bool = false`（print every lowered call with the facts of its arguments to standard error）、`dump: bool = false`（print the simplified graph that is translated, as `std::rgir` does）、`prep_stats: bool = false`（print the size of the function when the export receives it and after the export's own simplification）

这是**命令行上的 pass 参数**（`camel file.cml onnx::export_model out=m.onnx dump=true` 那一形），由 pass 的注册机制读进导出器的 `options_`；而 `benchmarks/resnetbn/model.cml:278` 用的是**函数调用**形式，参数只能走 `with` 列表。**同一个导出器，两种入口，可观察性不一样**：pass 入口有 `dump`/`trace`，函数入口没有。

## 三、要观察需要什么（按代价从小到大）

1. **给库函数补 `with` 参数**：把 `dump`/`trace` 加进 `export_model` 的 `with` 列表，下传到 `options_`。改动面小，但**它改的是标准库的公开签名**（`export_model` 的 with 列表是语言层面的约定），需要一次设计决定，不是探针能顺手做的。
2. **给驱动加只读开关**：在调用点旁边按环境变量决定传不传，等价于临时改一行驱动。**只在探针枝可做**，不能进主线（它把 benchmark 的代码变成"可调试版本"）。
3. **用 pass 形式**：`camel ... onnx::export_model out=... dump=true`。**不能替代**：pass 导出的是程序的入口值，不是这里的 `step` 函数（训练步要带 `(m, bench_input(), s)` 这个示例三元组），两者不是同一张图。

⇒ 结论：**今晚没有第三条便宜的路**；要观察训练步的图，得先做 1 或 2，其中 1 是唯一能进主线的形态。

## 四、`dump` 看不到，但图侧就看得出来：**80 个空贡献**

导出的图不用 dump 也能量——ONNX 文件本身就是图。把每个 `Add` 按"两侧输入是谁"分开，再沿第一输入回溯成链，按根去重（`/tmp/probe_b.onnx`，6205 节点，tip `0c46e32704`）：

```
39 条链
  len=81  zero_terms=80 : 16 条    ← 每条链的 81 个加项里，80 个是空贡献
  len=39  zero_terms=38 :  1 条
  len=2   zero_terms=2  :  8 条
  其余 len=3/4/5/6 …
链尾唯一标量常量：0.009999999776482582（= 0.01，benchmarks/resnetbn/model.cml:272 的学习率）
```

最深的实物：**81 个 `Add` 的 81 个加项里，80 个是 `Expand(全零标量 → (64,3,3,3))`，1 个是真贡献（`Transpose`）**，链尾 `Mul` 乘 `0.01`。

⇒ 这一节把"训练步的图看不到"的遗憾补上了：**5.5× 的真身是"每个参数的更新里 80/81 个加项是空贡献"**。
不是折叠方式（`src/stdlib/autodiff/pullback.cpp:3465` 全场只发约 210 个 `Add`），不是某个轴求和（链尾没有任何 `1/n`），
也不是 `zeros_like` 的产出点（它只按形状造零）。**空贡献被逐个发出来，再加进去**——这就是这个模型 1125 → 6205 的那一段。

## 五、附：这条线上已经有的读数（免得重查）

- **`dump` 之前的一次性替代读数**：加探针在 ONNX emitter 的 `Add` 发射点（`tmp-contrib-probe`，未进主线）打印 uri，得到 **8535 次 Add 发射 = 5153 个新节点 + 3562 次结构键复用**，**uri 只有 `tensor:add`**（零链上的 4898 个 `Add` 也全是它）⇒ 链**不跨算子**，是源码级 `+` 逐项 lowering 出来的。
- **链的形状**：39 条去重链，深度直方图 `{80: 17, 1: 8, 3: 6, 4: 3, 5: 3, 2: 1, 38: 1}`；链尾唯一标量常量是 `0.009999999776482582`（= `0.01`，`benchmarks/resnetbn/model.cml:272` 的 `sgd(m, vg.1, 0.01)`），**17 条 80 步链正好 17 条带 `*0.01`**。
- **最深一条链的构成**：81 个 `Add`，其 81 个加项里 **80 个是 `Expand(全零标量 → 该参数的形状)`**（形状 `(64,3,3,3)` 等），**1 个是真贡献**（`Transpose`）。
- **一行结论**：**17 条 80 步链 = 每个参数的更新被写成"80 项逐项相加、再乘学习率"**；与 autodiff 的折叠（`pullback.cpp:3465`，全场只发约 210 个 `Add`）无关，与 `zeros_like` 的产出点也无关。
- **权重作图为输入是约定，不是缺陷**：`benchmarks/train.py:519-521`（*the step is a function of the parameters and the input*，每步把更新后的参数喂回去）+ `src/stdlib/onnx/exporter.cpp:5084`（参数绑为图输入、形状照示例）；123 个图输入 = 82 个 `Resnet` 字段 + 40 个 `BnStats` 字段 + 1 个 `bench_input()`，47 个 initializer 全是形状与常量。
- **跨版本语料不能当控制变量**：10-24 与 11-26 的 `model.cml` 都编译不过——`conv2d` 的参数已从括号改为角括号（`error[SemanticDiag::NoMatchingFunction] … 'conv2d' takes 'c1w, c1b, 1, 1' in angle brackets`）。

## 六、未证

- **80 的来源**：读不出来。`benchmarks/resnetbn/model.cml` 与 `benchmarks/common/camel_bench.cml` 里没有字面量 `80`；`bench_input()` 是 `load_npy`（`camel_bench.cml:21-23`），这次的输入批维是 16；模型里没有逐样本循环（`step` 是整批张量运算，`model.cml:269-273`）。**"80 是谁写的"标未知**，别猜。