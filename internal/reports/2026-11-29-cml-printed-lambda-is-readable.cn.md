# `std::cml` 打印出来的 lambda：回读得了——这条缺陷的前提不成立

工作树 `D:\Temp\each-fannkuch`，分支 `lane/each-fannkuch-payload`，父提交 `6fa7b9ee4c`
（`origin/develop` = `d01c5769b8`）。这一页是取证记录：**只有读数，没有 src 改动**。

**前提不成立：回读 `rc=0`；真正的不合规是无花括号（文档要求 `{…}`）。**

**一句话结论**：派工时说的“`func (x: int) => int x + 100` 这种写着回读不了（既不是声明也不是 lambda
的合法写法）”，在**我这棵树上不成立**：`std::cml` 打出这段文本，把它原样写回文件再交给编译器，**rc=0**
且打印出与源程序相同的值；六种能打印的 lambda 形状全部如此（§3）。**它确实不是语言文档的写法**——参考
文档要求 lambda 的函数体是花括号块（`docs/design-principles.cn.md:345`、`docs/language/06_expressions.md:608`），
而打印器在函数体是**一条表达式**时省略花括号（`cml.cpp:3709` 用 `blockText(body, body.sync)`，注释在
`:2497-2500`）——但前端的解析器接受这种写法，所以它是“非规范但可读”，不是“不可读”。

取证过程中另外读到一件**真实且可复现**的事，它更容易被看成“打印坏了”，见 §5：`std::cml` 给一个
`void` 的 `main` 加上了 `=> int`，于是同一个程序回读后**多打印一行**（源程序 `101`，回读程序 `101` 两行）。
它是打印端的另一个缺陷，与本条的前提无关，需要单独判。

## 1 取证：两个拼 `func` 的地方

`git grep -n '"func "' -- src/stdlib/std/cml/` 只有一处：`src/stdlib/std/cml/cml.cpp:4854`
（`signature += "func " + writtenName + "(";`，**声明**的头）。真正打出派工消息里那段文本的是另一处：
`:3694` `text += "func (";`（**lambda 表达式**的头，`:3694-3709`）。派工把位置指到了 `:4854`，而那段
文本出自 `:3694` —— 这一条和今晚另外两次一样，是“位置与文本对不上”。

## 2 最小用例与改前打印原文

`test/cases/probe/cml_lambda_min.cml`（探针，未跟踪、不入库）：

```cml
func main() sync {
    let f = func (x: int) => int {
        x + 100
    }
    println(f(1))
}
```

`camel <case> std::cml std::nop`（run `20261129_101854_61780_ib9b`，取回文件
`test/results/fetched/20261129_102325_61936_2mdb/fail/probe.cml_roundtrip/print_and_readback/stdout.txt`）：

```
== origin run rc=0 ==
    O1: '101'
== B printed, rc=0 ==
    P1: 'func main() => int sync {'
    P2: '    let f = func (x: int) => int x + 100'
    P3: '    return println(f(1))'
    P4: '}'
```

第 2 行就是派工消息说的那段写着（`=>` 之后直接一个表达式，没有花括号）。

## 3 改前“被拒诊断”：不存在——同一段文本回读 rc=0

把 P1–P4 原样写进 `printed.cml`，跑 `camel printed.cml`：

```
== C readback: /tmp/tmpjpdw_pfq/printed.cml ==
   readback run rc=0
    C1: '101'
    C2: '101'
```

`rc=0`，没有诊断。`C1/C2` 两行的原因见 §5（不是 lambda 的事）。

再把收窄过的其它形状一起量（run `20261129_102712_18452_oxy2`，取回
`test/results/fetched/20261129_102712_18452_oxy2/fail/probe.cml_unbraced/unbraced_bodies/stdout.txt`）：

| 形状 | 源程序 | 打印出的 lambda | 回读 rc | 回读 stdout |
| --- | --- | --- | --- | --- |
| B2 返回值的 lambda | `func adder(n: int) => (x: int) => int { return func (x: int) => int { x + n } }` | `return func (x: int) => int x + n` | **0** | `7` + `7`（§5） |
| B3 实参里的 lambda，体是一条调用 | `apply(func (x: int) => int { inc(x) }, 1)` | `apply(func (x: int) => int inc(x), 1)` | **0** | `2` + `2`（§5） |
| S4 `->` 右边的 lambda | `5 -> func (y: int) => int { y + 1 }` | `(func (y: int) => int y + 1)(5)` | **0** | `6` + `6`（§5） |
| S1 `let` 里的 lambda | 见 §2 | `func (x: int) => int x + 100` | **0** | `101` + `101`（§5） |
| S2 实参里的 lambda | `apply(func (x: int) => int { x + 100 }, 1)` | `apply(func (x: int) => int x + 100, 1)` | **0** | `101` + `101`（§5） |
| S5 手写的 `main() => int`（对照） | `func main() => int sync { return println(1) }` | `func main() => int sync {` / `return println(1)` | **0** | `1` + `1`（**源程序本来也是两行**） |

**被拒绝的不是这种写法，而是打印器自己的子集**：`map<...>`、`filter<...>` 之类的泛型实例在打印阶段就被
`CmlUnsupportedConstruct` 拒了（`std::cml cannot print prelude::map<int>`，见 run `20261129_102617_58008_97ym`），
所以“函数体表达式撞上 `map<...>` 的 `>`”这种位置**到不了**——打印器根本不打印那样的程序。同理，`->`、
实参、`let`、返回值这几个能打印的位置，回读都是 `rc=0`。

## 4 为什么它读起来像“打印机打错了”

因为**参考文档确实要求花括号**：设计原则 4.4 写“lambda 写成 `func (参数) { … }`……花括号永远是函数体”
（`docs/design-principles.cn.md:345`，同句还有“lambda 不用 `=>` 引出函数体”，`:347`），语言文档 6.9 的
每个例子都是 `func (x: int) => int { x + 1 }`（`docs/language/06_expressions.md:608-618`）。打印器在
`body` 只有一条尾巴表达式时走 `blockText(body,false)` 的早退分支（`cml.cpp:2497-2500`），于是省略花括号。

所以准确的说法是：**打印器打出的是一种文档没有定义、但实现接受的形式**（前端在这个位置对表达式体是宽容
的）。它不违反“可回读”，但违反“打印出来的就是语言能写的写法”这条更强的要求。要不要收紧，需要负责人判：
改法只有一行——`cml.cpp:3709` 的 `blockText(body, body.sync)` 换成强制花括号；代价是所有 `std::cml` 的
lambda 输出改变（我查过：没有任何 plan 或 golden 钉 lambda 的打印文本，`feat/trans/cml.plan.toml` 的契约
比的是图同构与标记词），但这仍是**为了合规而不是为了修一个回读失败**。

## 5 另一件事：打印出的 `main` 被加了 `=> int`，回读后多打印一行

这不是 lambda 的写法造成的，而是 `printFunction` 的签名（`cml.cpp:4867-4873`：`type->hasExitType()` 就
印 `=> 类型`）。读数：

- 源程序 `func main() sync { println(f(1)) }` 跑一次：**`101`**（run `..._102325_61936_2mdb` O1）；
- 打印成 `func main() => int sync { return println(f(1)) }` 后回读运行：**`101` 两行**；
- 对照 S5：手写 `func main() => int sync { return println(1) }` 在**源程序**里就是两行（`1`, `1`）——
  所以多出来的那一行是“非 `void` 的 `main` 的返回值被运行时打印”，不是 `println` 执行了两次。

也就是说：`std::cml` 把一个 `void` 的 `main` 印成了 `=> int`，回读之后程序的行为就变了。这是**真正的
打印保真缺陷**（`print_then_run_agrees_with_the_origin` 那七例没覆盖到“`main` 以一条有值语句结尾”的
情形），与本节无关的 lambda 写法问题要分开判。

## 6 在 develop 上也成立吗

**读数未量（需尖端树）**；材料上同源：本枝与 `origin/develop` 的 `src/stdlib/std/cml/cml.cpp` 只差
12 行（`git diff 6fa7b9ee4c origin/develop -- src/stdlib/std/cml/cml.cpp` 只动 `Each` 分支的注释折行，
lambda 打印那一段一字未动），`src/parse/` 两侧完全相同（`git diff --stat` 无该目录）。所以“打印是无括号
形式、解析器接受”这条在尖端树上应当同样成立，但那个数我没有在尖端树量过。

## 7 改动：零

- `src/`、`test/plans`、`test/cases`、golden 一个字节没动；没有提交。
- 探针（未跟踪、永不入库）：`test/cases/probe/cml_lambda_min.cml`、`cml_roundtrip_probe.py`、
  `cml_shapes_probe.py`、`cml_unbraced_probe.py`、`test/plans/probe/cml_roundtrip.plan.toml`、
  `cml_shapes.plan.toml`、`cml_unbraced.plan.toml`。
- `status` 空（除既有的 stat-dirty `src/stdlib/std/cxx/opt/inline/engine.cpp` 与这些探针）。

**留下两句可复核的**：`cml.cpp:3694` 是打出那段文本的地方（不是 `:4854`）；`cml.cpp:4867` 是给 `main`
加 `=> int` 的地方。

## 8 负责人判（2026-11-29）

- §4/§5 那条“打印改成规范形式（补花括号）”：**不做**——收益是格式合规，代价是把今晚的读数换成一条没人
  要的格式改动。合规缺口另行记账（`blockText(body,false)`，`cml.cpp:2497-2500`/`:3709`，与
  `docs/design-principles.cn.md:345` 的 `func (参数) { … }` 不符），归文档/格式层，待决策者定。
- §5 的 `main() => int`：**是真缺陷，但根不在打印器**——打印器忠实印出了推断类型；错在“`main` 的推断
  类型取了末句 `println` 的返回值”（`println` 在语句位置仍返回值 ⇒ 入口保留它当返回值 ⇒ 多打一行）。
  并入真缺陷账第 8 类（`println` 返回类型 / 入口末句语义），待决策者裁。
- 本页的“前提不成立”：页首那行即结论——回读 `rc=0`，不合规的只是无花括号。