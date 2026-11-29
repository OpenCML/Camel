# 缺陷：生成的逆图声明 `float`、交出 `float[]`（`stated_mean_axis_answered_by_the_engine.nvm`）

**类型**：真缺陷（不是 pin、不是量具）。**状态**：只读定位，未改 `src/`、未改 plan。

## 用例与跑法

- plan：`test/plans/feat/compile/stated_extents.plan.toml:269-280`
  - `name = "stated_mean_axis_answered_by_the_engine"`
  - `kind = "behavior"`、`args = ["${case}", "${backend}"]`、`backends = ["nvm"]`、
    `expect_exit = 0`、`expect_output_contains = ["value=2.5 engine dL/dw=[0.25, 0.25, 0.25, 0.25] library dL/dx=[0.25, 0.25, 0.25, 0.25]"]`
- 用例：`test/cases/compile/transforms/stated_mean_axis_answered_by_the_engine.cml`（51 行），关键三行：

```camel
with <w: float[]>
func stated() => float { return sum(mean_axis_stated(w, 0, true, [4])) }   // :37-40

func through_library(x: float[]) => float { return mean<0, false>(x) }    // :42-44
```

```camel
let (value, pullback) = vjp(through_library)([1.0, 2.0, 3.0, 4.0] as float[])   // :48
```

## 读数（原文）

```
():?:?: [Error]: The value the graph 'split_of_jvp_of_through_library_backward' hands on has type
'float[...]', and the graph declares 'float'; the value is …
(name=RuntimeDiag::ExitTypeMismatch)
```

⇒ **同一张图交出的类型与它声明的类型不一致**：交出 `float[...]`（数组，维度未定），声明 `float`。

## 两个落点（`file:line`）

1. **"声明 `float`"的那一处**：`src/stdlib/transforms/signatures/transforms.cml:70` ——
   `export func split(f: (v: float, d: float) => (float, float)) => (v: float, d: float) => (float, (float, float) => float)`
   即 `split` 的签名把**形状写死成 float 标量对**，返回类型里 `(float, (float, float) => float)` 两个位置都是 `float`。
   这张逆图的声明类型就从这个签名长出来，所以它声明 `float`。
2. **"交出 `float[]`"的那一处**：`src/kernel/execute/pass.cpp:2118-2120` —— 捕获
   `camel::runtime::GraphExitTypeMismatch`（类型定义 `src/kernel/include/camel/runtime/graph_exit_type.h:31`）
   并发出 `RuntimeDiag::ExitTypeMismatch`；报文格式 `src/kernel/diagnostics/registry.tsv:497`
   （`The value the graph '{0}' hands on has type '{1}', and the graph declares '{2}'; the value is {3}.`）。
   实际交出的值由图的出口端口决定，这里读到的是 `float[...]`——即**余切的面**。

## 判类：三选一之外，另写一条

**都不是**"图签名推导漏了数组维度"/"`split` 的返回类型没带元素类型"/"`jvp` 的输出端口类型写死"，而是：

> **生成的 backward 图沿用了原函数声明的返回类型（`float`），而它实际交出的是余切（`float[]`）。**

**为什么是这一类的读数**：报错把两个类型并列（`hands on 'float[...]'` vs `declares 'float'`），
而 `through_library` 的**声明**返回类型正是 `float`（`:42`）、它被 `vjp` 拆出的 backward 半的**产出**是余切
`float[]`（`vjp(f) = transpose(split(jvp(f)))`，`src/stdlib/vjp.cml:7`）；`split` 的签名
（`transforms.cml:70`）只写了 float 标量那一种形状 ⇒ 声明侧取了它、产出侧取了余切 ⇒ 两者不是同一个类型。
**"漏了数组维度"不成立**：`float[...]` 与 `float` 差的不是维度**记法**，是"数组 vs 标量"这一个种类。

## 边界

不改 `src/`、不改 `test/plans/feat/compile/stated_extents.plan.toml`；修哪一层由决策者派活。
本页只给两处 `file:line`、判类与那句读数。