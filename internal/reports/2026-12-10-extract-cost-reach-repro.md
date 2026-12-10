# 抽取的代价调用与多写法图：最小复现（`C-1210-802` 的附件）

这组文件钉的是**一条分层事实**，不是缺陷：`rewrite::extract` 交给代价函数的那份程序里，`probe::g` 的 `executable()` **已经是 1**（在 `checkRunnable` 里加临时探针，35 行输出中**没有一条** `executable=0`）⇒ 守卫在判的时候，那张图本来就可执行。

读这组文件之前要知道两件事，否则会被两条假读数骗：

1. **`reachable` 那条期望红而实际绿**（`exit 0`、stdout `3.0`）——所以它**不能进树**，进树就是一条假红。当初之所以以为"拒了"，是因为那次拒的真因是编译错误 `UnresolvedReference: 'g'`（少了 `import`），不是守卫。
2. **`-RunCamel` 不送未跟踪文件、也不带 `envs`**；只有 `-Plan` 才把 `CAMEL_PACKAGES` 带进槽。`ModuleNotFound: Module 'probe' not found` 就是这么来的。

`cost=` 必须是一个**可加载的库**里的函数（否则 `error[RuntimeDiag::InvalidPassParameter]: … its library cannot be loaded: Module 'a' not found`），所以代价函数放在模块 `probe` 里。

## `test/cases/rewrite/extract_cost_reach/reach/prog.cml`

```camel
import { g } from probe

func f(x: f32) => f32 { return x * 1.0 }
func main() => f32 { return f(2.0) + g(1.0) }
```

## `test/cases/rewrite/extract_cost_reach/reach/probe.cml`

```camel
import { Node } from graph

export func g(x: f32) => f32 { return x * 1.0 }
export func cost(n: Node, inputs: float[]) => float { let witness = g(1.0); return 1.0 }
```

## `test/cases/rewrite/extract_cost_reach/unreachable/prog.cml`

与 `reach` 的 `prog.cml` **逐字相同**。

## `test/cases/rewrite/extract_cost_reach/unreachable/probe.cml`

与 `reach` 的 `probe.cml` **只差一行**：

```diff
-export func cost(n: Node, inputs: float[]) => float { let witness = g(1.0); return 1.0 }
+export func cost(n: Node, inputs: float[]) => float { return 1.0 }
```

## `test/plans/feat/rewrite/extract_cost_reach.plan.toml`

```toml
# Extraction runs its cost function, and that function is a value of the caller program: a graph it
# calls which the saturation left with several writings refuses the run there, and a graph of the
# same program it does not call is data to the cost function, not code it runs.
#
# The cost comes from a module and not from the program being rewritten: `cost=probe::cost` is read
# as a library name and refused otherwise (`InvalidPassParameter ... its library cannot be loaded`),
# so the module exists to be loadable and to call the graph in question.
tier = "fast"

[[tests]]
name = "extract_cost_reach.reachable_graph_refuses"
case = "../../../cases/rewrite/extract_cost_reach/reach/prog.cml"
args = ["${case}", "std::cxx::saturate", "rewrite::extract cost=probe::cost", "std::nvm"]
envs = ["CAMEL_PACKAGES=../../../cases/rewrite/extract_cost_reach/reach"]
expect_exit = 1

[[tests]]
name = "extract_cost_reach.unreachable_graph_is_data"
case = "../../../cases/rewrite/extract_cost_reach/unreachable/prog.cml"
args = ["${case}", "std::cxx::saturate", "rewrite::extract cost=probe::cost", "std::nvm"]
envs = ["CAMEL_PACKAGES=../../../cases/rewrite/extract_cost_reach/unreachable"]
expect_exit = 0
```

## 与它配套的那一对读数（`C-1210-802` 之外，属于守卫改动本身）

同一棵树、同一程序、只差守卫一处：

```
旧判法（逐张 program.graphs()）  [FAIL] rules.differential_every_law_keeps_its_value
   [stderr] Graph 'w_int_distribute' has values with several writings and cannot be run; extract first.
新判法（从入口沿调用可达）      [PASS] rules.differential_every_law_keeps_its_value
```

⇒ **不可达的多写法图只是数据**：那次运行的入口 `__root__` 的闭包里没有 `w_int_distribute`，而整程序里有它且带多写法。