# `NoCostModel` 是个错标签：真因是抽取时 run 了正在被抽取的图

一份车道读数与判读，用来把 `C-1210-681`（`rules.differential_every_law_keeps_its_value` 红）从
“两条分布律缺成本模型”改成它实际是什么。**没有改代码**：下面两句建议改法属于引擎层。

## 结论

`NoCostModel` 是 `extract` 的**外层标签**，不是“某条律没登记成本模型”。库里没有 per-law 成本模型这种东西：
`extract<代价>` 的代价是一个**函数值**（`rules::nodes`），它是被**调用**的，而这次调用落在
`RunPrograms::begin` 上，`begin` 的守卫拒绝了“还带多种写法的图”。也就是说：抽取为了算代价去
**run 那个正在被抽取的程序**，守卫正确地拒了它，然后错误被包成 `NoCostModel` 报出来。

## 最小复现

一个 `.cml`（一条双向律、一个长式 witness、一次 `saturate` + `extract`）：

```cml
import { Rule, saturate, extract } from rewrite
import { int_distribute } from rules
import { nodes as node_cost } from rules

func w_int(a: int, b: int, c: int) => int {
    return a * b + a * c
}

with <rules: Rule[]>
func probe(f: (a: int, b: int, c: int) => int) => string {
    return match f->saturate<rules, rounds: 6> {
        case error e => `saturate kind=${e.kind} msg=${e.message}`
        case tabled => match tabled->extract<node_cost> {
            case error e => `extract kind=${e.kind} msg=${e.message}`
            case g => `ok value=${g(2, 3, 4)}`
        }
    }
}

func main() sync {
    println(probe<[int_distribute]>(w_int))
}
```

一条命令：`camel <file>.cml std::nvm`（本页的读数是从 plan runner 以同样两个参数
`["${case}", "std::nvm"]` 跑出来的，`kind = "behavior"`，`expect_exit = 0`）。

`with <rules: Rule[]> ... probe<[int_distribute]>(w_int)` 这个形状是必需的：`Rule[]` 是值不是常量，
写成 `with` 的默认值会被前端拒（`test/cases/compile/with_defaults/rule_value.cml` 就是钉这件事的）。

## 读数原文

```text
saturate 成功，红在 extract：
extract kind=NoCostModel msg=Graph 'w_int' has values with several writings and cannot be run; extract first.
```

差分条目里只看到标签，看不到这句话（verify 脚本打的是 `e.kind`）：

```text
[FAIL] rules.differential_every_law_keeps_its_value         304.78 ms
    [INFO] verification output: ... the engine reported NoCostModel for int_distribute/int
    [stdout] error int_distribute/int NoCostModel
    [stdout] error array_distribute/int NoCostModel
```

## 三条事实

1. **标签在哪儿生成**：`src/stdlib/rewrite/module.cpp#extractKernel` 的
   `catch (const std::logic_error &e) { return makeError("NoCostModel", e.what(), "<rewrite::extract>"); }`
   —— `NoCostModel` 的正文就是 `e.what()`，所以标签本身不含任何“缺登记”的意思。
2. **被包住的是哪一句**：`src/stdlib/std/exec/graph_runtime_support.cpp#RunPrograms::begin` 的守卫
   `if (!graph->executable()) throw std::logic_error("Graph '<name>' has values with several writings "
   "and cannot be run; extract first.")`。
3. **代价确实走了一次 run**：`src/stdlib/rewrite/module.cpp#CamelCostModel::nodeCost` 用
   `vm_->callFunction(cost_, args)` 调代价函数；`src/stdlib/std/nvm/nodevm.cpp#NodeVMSchedPass::callFunction`
   → `#NodeVMSchedPass::callGraph` → `camel::execute::RunScope runScope(programs_, *context_, program)`
   ⇒ `RunPrograms::begin`。代价函数是被**运行**的，不是被静态求值的。

## 两句建议改法（各写代价）

1. **`extract` 用不 run 的求值路径**：给代价函数一条“只读这台 VM 的帧、不进 `RunPrograms`”的求值入口
   （或让 `CamelCostModel` 自己持一个只供代价用的调度器，`begin` 的目标是代价函数自己的程序而不经
   被抽取的程序的作用域）。代价：要在 `nodevm` 里开一条与 pass 运行分离的入口，边界（safepoint、
   根、异常转换）要重新说清，改的是运行时核心，回归面覆盖 `rewrite::extract` 的全部调用者与
   `extract cost=...` 的 pass 形态。
2. **`CamelCostModel` 的 run 作用域隔离**：抽取期间把“当前 run 的主角程序”换成代价函数的程序
   （或临时把被抽取程序的图标记为只读），让 `RunPrograms::begin` 不再以被抽取的程序为准。代价：
   作用域是全局状态（`RunPrograms::main_`、`context.enterRun()`、`rootProgramForRun`），嵌套 run
   的语义要一并写清，否则会把别处的“run 期间不许改程序”守卫一起放松。

两条都不是车道能顺手改的：它们动的是“抽取能不能 run”这条语义边界。

## 已经能证的事实（卡名该按这条定）

- **红与 `int` 这个元素类型无关**，只与**双向律 + `extract`** 有关：`int_distribute` 与
  `array_distribute` 是 `src/stdlib/rules.cml` 里**仅有的两条 `<=>` 律**，也是这个差分 case 里
  仅有的两个走 `saturate` + `extract` 的实例；`int` 只是这两条 witness 的写法定型。
- 另外 32 条律的单向实例走 `run`，不触发这条路径，所以它们全绿 —— 这也解释了为什么红名单里
  恰好只有这两条。