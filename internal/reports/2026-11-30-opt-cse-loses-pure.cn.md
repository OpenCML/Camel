# `opt::cse` 把 `pure` 丢了：机制闭合不是原因闭合

**机制闭合不是原因闭合——先证命中路径真的存在，再改命中。**

`benchmarks/cc/hot/a1_fib.cml` 那条 `fib->opt::cse` 的缺陷（`opt::cse` 的实例在 `std::nvm` 上内部错）追到一半，
停下把已经证实的与已经排除的分开记下来，免得下一次再从“一个很像原因”的机制开始改。

## 症状（原文）

```
camel: internal error: the value the graph 'opt::cse<(n: int) => int>' hands on has type
'((n: int) => int)!', and the graph declares '((n: int) => int pure)!'
```

图**名字**里的函数类型不带 `pure`，图**声明的出口**带 `pure`，交回来的**值**不带。
非递归的对照组（同样形状的纯函数走同一遍 `opt::cse`）是绿的。

## 一条排除：值不是 `commit` 造的

在 `graph::commit` 的 `functionOf` 里加了构造处断言：提交时若“打开的函数类型”与“交出去的类型”在资源子句上不一致，
就报 `GraphInvalid`，并说清“这一处是拷贝子句的地方，值不是这里造的”。

**断言没有触发。** ⇒ 值在 `open`→编辑→`commit`→`!!` 这条路**之外**就已经是另一个类型了。
**排除也是读数**：这一条把“commit 丢了子句”整段从候选里划掉。

## 一条排除：不会复用“以未定稿绑定建出来的实例”

候选曾是这个：“实例按内容缓存，早期以未定稿签名建的实例被后来的调用命中复用”。
**不成立。** 证据两行：

- `builder_generics.cpp:2463-2465` 复用命中用 `sameBindings`，其比较是 `bound->equals(type)`（`:2428`）；
- `typeEquals(a, b)` = `sameTypeWith(a, b, sameResources)`（`text.cpp:799`），`sameResources` 是**精确相等**（`:41-43`）；
- 而 `sameTypeWith` 把**同一个比较器一路传到递归**：函数类型分支 `:729-765`，参数与出口进同一工作栈，
  每个函数类型**自己那一层**也用 `:760-763` 的 `resources(lhs->resources(), rhs->resources())`。

⇒ 特化键**含资源分量**，`Generic` 与 `pure` 是**两个键**，不会命中同一个实例。

**这一条排除掉的诱人修法**：“命中时跳过以未定稿绑定建出来的实例”——它需要给实例加一个“建它时是否已定稿”的字段、
需要证明跳过不产生孤儿、需要防同键两张图（`D-1130-013①`）。**整条修法不必写**，因为命中根本不会发生。

## 已读实的两件事（但不是原因）

1. **子句是“体全部建完之后”的一次定点发布**：`builder_resources.cpp:1146-1194`，`walk` 逐体求 `footprintOf` 不动点，
   `:1172-1194` 一次 `graph->setResources(published)`。这正是设计原则 160-161 的“按 SCC 自下而上”。
2. **实例化发生在建体时**（`builder_generics.cpp:2695`，调用点解析时）。

⇒ **时序上必然存在“定稿前的实例化”窗口**。但**“窗口存在”不等于“这一例落在窗口里”**——这就是上面那句元教训。

## 待验的一环（这一版只能到这儿）

`InstantiatingBeforeResourcesAreSettled`（`SemanticDiag`，`0x000222`）落在 `instantiateGeneric` 里、
命中条件是**窄的**：某个类型实参是 `TypeCode::Function`，`asOpen() != nullptr`（`func.h:186-187`：
开放签名从不 interned、不被两个函数共享），且 `resources().mode == Mode::Generic`（`func.h:64`：未设置时为 `Generic`）。

它**只是读数刀**：

- **响了** ⇒ `fib`→`opt::cse` 真的走了“以未定稿绑定实例化”这条路，下一步（把定稿提到实例化之前，
  或定稿后另取一个键）才有据；
- **不响** ⇒ 这条链的最后一环断了，必须回头认“`opt::cse` 的 `pure` 不是从实例化时刻丢的”，重新找值的来源。

`self_call` 从 `internal error` 变成一条有名字的拒绝，**是把病因变成可读诊断，不是修好**。
一条合法的自递归纯函数被拒绝仍然是缺陷。

## 判据

- `cse_recursive.self_call` 与 `cse_recursive.plain`（探针，树外 `D:\Temp\each-fannkuch-probes\t1130\`）；
- `feat/opt` + `feat/compile` **逐名比**：**有一条原本绿的自递归/泛型用例变成这条拒绝就立刻回退**——
  让守卫会响，不等于让它到处响；
- `functionOf` 的构造处断言**仍不触发**（用它证明改的不是 commit 那一段）。

## 分类（这一页的落点）

**`internal error` 是程序员的错还是语言规则缺口，先分清再修。** 这条是后者：
程序的写法（把纯函数传进一个泛型遍）是规则允许的，编译器在实现里答应了两次。

## 读数：A 响了，但刀被回退

`InstantiatingBeforeResourcesAreSettled` 落进 `instantiateGeneric` 之后跑了一次（`-Jobs 2`，
`feat/opt` + `feat/compile` + 探针，共 4281 条）：

```
[FAIL] cse_recursive.self_call
[stderr] (fib).../opt/cse_recursive/fib.cml:197:50: [Error]: 实例化 is_function 时，T 绑定的函数签名
         `(n: int) => int` 还没有资源结论，实例会把这个占位当成承诺
[PASS] cse_recursive.plain
[SUMMARY] total: 4281, pass: 4257, fail: 21, known failures: 3
```

**响了**——所以“定稿前的实例化窗口”是真的。但**响的位置不是我以为的那一处**：第一个在未定稿签名上
实例化的是 **`is_function`**，即 `when is_function::<F>()` 那个类型谓词；它只问形状、不问资源，
在这里拒绝是错的。同一把刀还落在另外至少 **13 例原本绿的用例**上：`onnx` 的 8 个导出用例、
`native.graph_{constant_import,constant_arity,declaration_import}`、`transforms.with_value_call_is_not_lifted`、
`transforms.value_call_with_a_function_parameter`。

⇒ **窄条件不够窄**：它逮住的是“任何把未定稿签名交给类型谓词的地方”，不是“把未定稿签名固化进实例的地方”。
按止损判据**整把刀回退**（`builder_generics.cpp`、`semantic.h`、`semantic.cpp`、`registry.tsv`、
`docs/diagnostics.md` 全部 `git checkout`，树回到 `4772626727`）。**让守卫会响，不等于让它到处响。**

### 这次读数留下的两件事

1. **窗口是真的**：实例化（建体时）确实走在资源定稿之前，而且**第一个撞上它的就是 `is_function` 的类型谓词**。
   所以要修的不是“实例化入口一律等定稿”，而是**只让会固化的那一步等**——类型谓词不固化，它照常实例化。
2. **(B) 是唯一剩下的路**：读 `setResources` 相对父体构建的时机（谁在什么时候把子句写进那个开放签名），
   把定稿提到**固化实例**之前。`instantiateGeneric` 不是它的落点。
## (B) 的时序表：谁先谁后，能提前到哪一步

| 步骤 | 位置 | 相对“体建完” | 说明 |
|---|---|---|---|
| 建体（含**实例化**：`opt::cse<F>`、`is_function<T>` 都在这里） | `program.cpp:1160-1171`（`buildEntryCall` 等） | **之前** | 调用点解析时就实例化，被调者的子句**还没写** |
| 早期发布（能算就写） | `builder.cpp:1898-1915`：`inferredSignatures_.insert(...)`；`footprintOf` 算得出且 `anyOf` 为空才 `graph->setResources(published)` | **之前**（每个体建好时逐个） | 只有**当时就算得出**的体拿到子句；引用了别的体的体拿不到 |
| 定点测量 | `builder_resources.cpp:1146-1164`（`walk` + `unsettled` 反复） | 之后 | 设计原则 160-161 的“自下而上求最小不动点”，但**在全部体建好之后**才做 |
| 一次发布 | `builder_resources.cpp:1172-1194`（`:1190-1192`） | 之后 | 唯一一次把推断集合写进签名 |
| 用测量铺边/定序 | `program.cpp:1188` 起（`layRegionWriteEdges`、`settleEffectfulGraphs` …） | 之后 | 依赖已定稿的测量 |

**结论**：定稿点在所有体建完之后，实例化点在建体当中。
“把定稿提前”若指**提前到调用点实例化之前**，就要求**先建被调者、发布、再建调用者**——
那是**建序的改造**（把 160-161 的自下而上从“事后测”挪成“事前算”），不是局部修补。

### 回答：“提前定稿”会不会让 `is_function` 那类谓词看到不该看到的定稿？

**不会。** `is_function` 只问 `TypeCode::Function`（形状），**不读资源子句**；提前定稿改变的只是签名里写着的子句，
谓词的答案不随它变。反过来说，A 那次读数里 **`is_function` 被拒是错拒**——它正是“只问形状、不固化”的那一类，
应当照常实例化。**真正该等的是“会固化的那一步”**：把某个具体签名写进实例、此后整个程序按它读的地方。

⇒ (B) 的落点是**固化实例的那一步**，不是实例化入口，也不是类型谓词；`instantiateGeneric` 不是落点。

## 附录：复现器原文

复现器不在树里（避免把一条当前红的计划挂进层），但原文在这里，可照抄重建：
`test/cases/opt/cse_recursive/fib.cml`、`test/cases/opt/cse_recursive/plain.cml`、
`test/plans/feat/opt/cse_recursive.plan.toml`。

### `test/cases/opt/cse_recursive/fib.cml`（红：`internal error`）

```cml
// A self-recursive pure function, handed to a pass in the program: `opt::cse` opens its graphs,
// merges what it can and commits. The committed function is the value the call answers, and its
// type is the subject's: `(n: int) => int pure`.
import std
import opt

func fib(n: int) => int {
    return if n < 2 then n else fib(n - 1) + fib(n - 2)
}

func main() => int sync {
    let g = fib->opt::cse !! fib
    println(g(20))
    return 0
}
```

### `test/cases/opt/cse_recursive/plain.cml`（对照，绿）

```cml
// The same program over a function that does not call itself: the shape the reading above is
// compared against, because the same call works there today.
import std
import opt

func twice(x: int) => int pure {
    return x * 2 + x * 2
}

func main() => int sync {
    let g = twice->opt::cse !! twice
    println(g(21))
    return 0
}
```

### `test/plans/feat/opt/cse_recursive.plan.toml`

```toml
id = "opt.cse_recursive"
order = 27
tier = "fast"
tags = ["opt", "function-values"]

[[tests]]
name = "cse_recursive.self_call"
desc = "A self-recursive pure function handed to `opt::cse` in the program: the committed function answers 6765 for 20."
case = "../../../cases/opt/cse_recursive/fib.cml"
args = ["${case}", "std::nvm"]
expect_exit = 0
expect_stdout_exact = "6765\n0\n"

[[tests]]
name = "cse_recursive.plain"
desc = "The same call over a function that does not call itself, which is the reading the one above has to equal."
case = "../../../cases/opt/cse_recursive/plain.cml"
args = ["${case}", "std::nvm"]
expect_exit = 0
expect_stdout_exact = "84\n0\n"
```
