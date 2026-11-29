# 缺陷：`std::cml` 把带注解的 lambda 渲染成不可回读的形式，并给 `main` 补了返回类型（`cml_var_holding_a_lambda`）

**类型**：真缺陷（printer 的渲染与签名推断）。**状态**：只读定位、只读探针取证，未改 `src/`、未改 plan。

## 用例与跑法

- plan：`test/plans/feat/compile/transforms.plan.toml:1795-1803`
  - `name = "cml_var_holding_a_lambda"`、`kind = "behavior"`、
    `args = ["${case}", "std::cml", "std::nop"]`、`expect_exit = 0`、
    `expect_output_contains = ["((x: int): int => x + 100)(1)"]`
- 用例：`test/cases/compile/transforms/cml_var_holding_a_lambda.cml`

```camel
func main() sync {
    let g: (x: int) => int = func (x) { x * 3 }
    var h: (x: int) => int = func (x) { x - 1 }
    h = func (x) { x + 100 }
    println('let', g(14), h(1))        // :22，红就在这一行重写出来的样子
    let add5 = adder(5)
}
```

## 读数（`std::cml` 打印出来的原文，探针取，探针已删）

```
func adder(n: int) => (x: int) => int {
    return func (x: int) => int x + n
}

func main() => (x: int) => int sync {
    let g = func (x: int) => int x * 3
    println('let', g(14), (func (x: int) => int x + 100)(1))
    let add5 = adder(5)
    return add5
}
```

## 判据句

**不是"调用点没把变量与函数等同"**（调用在：`(func … )(1)`），**也不是"降级把 lambda 体丢了"**（体都在），
而是：**printer 把带注解的 lambda 字面量渲染成 `func (x: int) => int x + 100` 这一种形式**
——`=> T` 与体之间没有分隔，**不是可回读的源**（期望的写法是 `(x: int): int => x + 100`），
并且**给 `main` 补了一个推断出来的返回类型 `(x: int) => int` 与一行 `return add5`**（源码 `func main() sync` 没有返回类型）。

## 落点（`file:line`）

- `src/stdlib/std/cml/cml.cpp:4854` —— `signature += "func " + writtenName + "(";`：
  printer 打印**声明**时用的 `func NAME(` 拼法；带注解的 lambda 值走了同一条拼法，
  于是得到 `func (x: int) => int …` 而不是 `(x: int): int => …`。
- 另一处：`src/compile/semantic/queries.cpp:651` —— `return withShownName(d, "func ");`（同一 `func ` 词形的另一条外部打印路径，供对照）。

## 边界与偏差（照实说）

- **偏差**：本条 plan 跑的是 `std::cml std::nop`——**没有执行、也没有图可看**，所以我没给 CALL 节点，给的是 printer 的重写原文；
  要判断"是不是调用点问题"本就不需要图：重写文本里调用是 `(…)(1)`，问题在**它怎么写**，不在**有没有调用**。
- 不改 `src/`、不改 plan；修哪层（printer 的 `func ` 拼法 vs `main` 的返回类型推断）归决策者。