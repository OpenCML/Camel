# 律能不能把答案的形状交给算子

- 时间：2026-11-29
- 缘起：`test/plans/feat/compile/stated_extents.plan.toml#stated_mean_axis_answered_by_the_engine` 的一条红，在尖 `853d4db0ec` 上复现
- 对象：`src/stdlib/rulesets/jvp.cml#jvp_mean_axis`、`src/stdlib/tensor/ops/reduction_ops.cpp#reduceAxisInfer`、`src/stdlib/tensor/signatures/tensor.cml#mean_axis_stated`
- 相关：设计原则 5.4（可从值得到的形状要算出来，不许猜）；`src/stdlib/tensor/ops/reduction_ops.cpp#reduceAxisDef`

一句话：一条律把算子当作切线调过去时，**用不了那位算子"答案形状由实参决定"的能力** —— 因为律的实参是符号的，而那位算子的类型推断只读实参的常量值。这不是声明写错，是"律的写法"与"类型系统能读什么"不匹配。

## ① 现象

```
The value the graph 'split_of_jvp_of_through_library_backward' hands on has type 'float[...]',
and the graph declares 'float'; the value is node 7.
```

求导的出口是 `tensor:mean_axis`（答案 `float`），而它的切向量是同族的 `float[...]`。规则命中的是 `jvp_mean_axis`（匹配层没有错），错的只有切线调用拿到的那条类型。

## ② 三行读数

**读数 1 —— 类型精化读的是实参常量，不是角括号参数。**
`src/stdlib/tensor/ops/reduction_ops.cpp:122-132`：

```cpp
InferFn reduceAxisInfer(k::ReduceOp op) {
    return [op](const InferContext &ctx) -> std::optional<Type *> {
        const TensorFacts in          = ctx.facts(0);
        const bool keepDims           = ctx.has(2) ? ctx.constBool(2).value_or(false) : false;
        std::optional<TypeCode> dtype = reductionDtype(op, in.dtype);
        // Without a constant keepdims flag the rank is only known when it cannot change.
        if (ctx.has(2) && !ctx.constBool(2)) {
            return tensorOf(dtype, std::nullopt);
        }
        return tensorOf(dtype, reduceShape(in.shape, ctx.constInt(1), keepDims));
    };
}
```

`ctx.constInt(1)` / `ctx.constBool(2)` 读的是**第 1、2 个实参的常量值**，与那些参数写在角括号里还是圆括号里无关。

**读数 2 —— 规则层没有按标量值分支的守卫。**
`src/stdlib/rulesets/**` 共 233 条 ` when `，谓词只有 `is_float`、`is_numeric`、`is_same`、`is_constant`、`every`；样本原文 `src/stdlib/rulesets/int8.cml:70`：

```camel
export rule matmul_int8(x: float[...], w: float[...]) when is_constant(w) {
```

没有一条比较标量的值（`axis == 1` 一类一条都没有）。`is_constant(keepdims)` 判的是"是不是常量"，不是"等于什么"。

**读数 3 —— 两侧走同一个函数的两个分支。**
用户调用点写的是字面量（`keepdims = false`）⇒ 走到 `reduceShape(...)` ⇒ 答案精化成 `float`；律体 `src/stdlib/rulesets/jvp.cml:354-356` 里的 `axis`、`keepdims`、`shape(xs)` 都是符号实参 ⇒ 走 `tensorOf(dtype, std::nullopt)` ⇒ `float[...]`。**同一处代码，两边不同分支**。

```camel
export rule jvp_mean_axis::<T>(xs: T[...], axis: int, keepdims: bool) when is_float::<T>() {
    mean<axis, keepdims>(xs) => func (dxs: T[...]) {
        mean_axis_stated(dxs, axis, keepdims, shape(xs))
    }
}
```

## ③ 为什么两处都改不了

**改声明（让 `mean_axis_stated` / `sum_axis_stated` 与 `sum_stated` 同族）：不成立。**
它们在 `src/stdlib/tensor/signatures/tensor.cml:296` 写成 `=> T[...]`，而声明自己的文档（`:288-292`）说得很清楚：答案"是算出来的，不是声明的"，因为形状随值变。要让它按 `keepdims` 分叉，就得让声明能写分支 —— 一条声明写不出分支。

**改角括号（把 `keepdims` 放回 `<>`）：无效，这是最容易重新踩的一脚。**
读数 1 已经说了：精化读的是**实参的常量性**，不是参数所在的语法槽位。把 `keepdims` 挪进角括号，律里的那个实参仍然是符号的，`ctx.constBool(2)` 仍然无值，仍然落到 `T[...]`。

**改律（按 `keepdims` 分两支）：写不出来。**
读数 2 说了：规则层的守卫只有类型谓词与常量性谓词，没有按值比较的谓词。

所以这条红不是"某一处写错了"，而是**律没有办法把"答案的形状已经知道"这件事告诉算子**：算子层唯一的信息源是实参常量，而律的实参恒为符号。

## ④ 三条出路，各要动哪一层（都需要作者裁定）

1. **让算子按答案的 extents 定形。** `extents` 参数已经是那个角色，但律传进去的是 `shape(xs)`，也是符号的 ⇒ 需要"从 primal 节点的类型取 extents"的能力，落在**类型层**。
2. **律展开时把切线调用的答案类型钉成 primal 节点的类型。** 那个类型在图上已经写着（就是报文里的 `float`），但今天没有任何一处把它传给新造出来的调用 ⇒ 落在**类型层与展开层的交界**（`src/stdlib/transforms/rule_expand.cpp` 与 builder）。
3. **让类型推断接受"形状来自另一处已定型节点"的输入。** 这是给推断上下文加一种信息来源，动的是**类型系统本身**的能力边界。

三条都是语义：第一条改算子类型的读取面，第二条改律展开对类型的处置，第三条改类型推断能读什么。按设计原则，这些要由语言作者裁，不是实现里能自选"要求什么"的部分。**在裁定之前，这条红保持红。**

## 答复（决策者，2026-11-29）

现行文档已定，不是新语义。切线的类型由定义给出：`Reinterp<F,H> = (...H.Lift<ParamsOf<F>>) => H.Lift<ResultOf<F>>`（docs/design/program-transforms/README.cn.md 第 88–91 行），`Tangent<float>` 就是 `float`，所以这条红是真缺陷。毛病在产出处：律体拼接时抄的是律体按符号形参推出的类型，没有按拼进来的实参重新推断。

修法：拼进来的算子节点按拼接后的实参，由算子记录上的同一个推断函数（这里是 `reduceAxisInfer`）重新定型；律给的答案仍对不上时，由提交检查"端口与声明的类型一致"拒绝。不取"把类型钉成原式的类型"（律写错时会安静地给错值，违反原则"跑通却给出错值不允许"），也不需要"让推断读别处已定型的节点"。

验收：`stated_extents.plan.toml#stated_mean_axis_answered_by_the_engine` 转绿，计划一个字不改。
