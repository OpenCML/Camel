# 打印器的覆盖率缺口：按“形状规则”算，不按“算子清单”算

**只读盘点**（2026-11-29，`lane/editview-block` @ `a545e7df9d` 的树）。起因是一张被撤销的卡：让
`test/cases/trans/cml/nullable_null.cml` 打印得出来。查下去发现它不是“补一个算子名”，而是**一族
没有源码形式的内部算子**，且那条用例是**故意钉住拒绝的否测**。这一页是规模账，不是施工稿。

## ① 设计文档里的形状规则（`docs/design/graph-store/plan.cn.md:186-200`）

| 形状（图上是什么） | 文档行 | 今天打印机怎么处理 |
| --- | --- | --- |
| `OPER :op/tag_is_null`（`+ :op/tag_null_value`）作为 `BRCH` 选择子 → 写成 `x ?? b` 或 `match x { case null => …; case v => … }` | `:196`（`??` 用规范形式）；`:186` 列为“不以表直接打印”的内部算子 | **拒绝**（实测，见下） |
| `:enum/tag`、`:enum/field` | `:186`；`:184`（`ACCS` → `expr.field`） | **拒绝**：`cml.cpp` 里 `enum/tag`、`enum/field` **0 处** |
| `:var/new` / `:var/get` / `:var/peek` → `var x: T = init` / `x` | `:189` | **已实现**（`cml.cpp` 里 `var/new` 7 处；`:var/get` 走变量读） |
| 赋值、复合赋值（`:op/assn`、`:op/assn_owned`）→ `x = v` / `x += v` | `:189`；`cml.cpp:3296` | **已实现**（`assn_owned` 1 处，注为“both are `=`”） |
| `:struct/append_arr_in_place` → `append` | `:186` | **拒绝**：`append_arr_in_place` **0 处**（`append` 只作为打印器自己的 `appendLines()`） |
| `:op/cast` → `expr as T`；`:op/copy` → 直接写输入表达式 | `:184` | **已实现**（`cml.cpp:3761`、`:1595`） |
| 循环收集（`collectionCount > 0`）→ 拒绝 `CmlLoopCollects`，源码形式未定 | `:201` | **拒绝**（不是覆盖缺口，是**源码形式未定**） |
| 同一 lambda 图被多个 `FILL` 使用 → 拒绝 `CmlSharedClosure` | `:208` | **拒绝**（同上，记为缺口但形式未定） |

实测的拒绝原文（`std::cml std::nop` 打印含 `int?` 的程序，`internal/reports/2026-11-29-cml-cannot-print-a-range.cn.md`
里也引过同一族）：

```
[Error]: std::cml cannot print prelude::to_array: the operator ':op/tag_is_null'.
This version prints expressions, `let` and `var`, branches, loops, closures, `with` and `var`
parameters, `sync` blocks, and one `type` statement for each named struct type the program names.
Tags, generic instances and the other region kinds are refused.
(name=SemanticDiag::CmlUnsupportedConstruct, code=0x030001A5)
```

拒绝点只有一处（`src/stdlib/std/cml/cml.cpp:4364-4367`）：`operatorSymbolOf(group)` 返回空即拒。
`operatorSymbolOf`（`src/kernel/core/operator_names.cpp:177-196`）**只由可重载形式建表**
（`kForms` / `kCompound`），所以**在表里加名字等于在打印机里自造语法**——这条路本身是错的。

## ② 语料读数（交叉核对）

已知读数（`docs/design/graph-store/plan-roundtrip.cn.md`，不必重跑）：

- `:737`：`test/cases/**/*.cml` 共 **2387** 个文件；`std::cml` 打印 **348** 个，以
  `CmlUnsupportedConstruct`/`CmlBigConstant` 拒绝 **1338** 个，其余 701 个本来就编译不过。
- `:739`：拒绝理由归并后 **131 类**，最多的是“**算子没有源码形式 463 个**”，其次“参数的类型打不出来 273 个”。
- `:733`：被打印机点名、**确实没有任何声明**的算子 **143 个、12520 个节点**；前 12 里
  `:op/tag_is_null` **689 个节点**（第 5）。

**这两个数是两件事**（容易混，写在这里免得下一个人混）：

| 读数 | 它答的问题 | 归谁 |
| --- | --- | --- |
| 463 / 1338 | 拒绝理由里“算子没有源码形式”的**条数** | 打印器（**形状规则**：这些算子由产生它们的构造打印） |
| 143 / 12520 | **没有任何声明**的算子及其节点数（含 `:str/format` 1019、`tensor:sum` 934…） | 声明/注册侧（**不是形状规则能补的**：这些其实有源码写法，缺的是声明） |

**形状规则覆盖了 463 条里的多少：已量（2026-11-29 补）。** 每个形状先跑 `std::nop` 判“编译得过”，
**分母是编译过的例**（编译不过的不进分母），分子是**拒绝原因点名该 URI 的例**：

| 形状 | 源码含该构造 | 编译过 | 编译不过 | 拒绝点名该 URI |
| --- | --- | --- | --- | --- |
| `??`（`:op/tag_is_null` + `:op/tag_null_value`） | 242 | 219 | 23 | **50** |
| `!!`（`:op/tag_is_error` 臂） | 146 | 131 | 15 | **0** |
| `->append`（`:struct/append_arr_in_place`） | 72 | 64 | 8 | **0** |
| `enum`（`:enum/tag`、`:enum/field`） | 46 | 26 | 20 | **0** |

下面两个 0 是**真的 0**（分母已经筛过）：它们编译得过，但打印机不因为那两个 URI 拒绝——
要么打印成功，要么在更早的形状上被拒。`:op/tag_is_null` 的 50 例是最广的一格，也是
`to_array` 拖住所有用 `..` 的程序的那一条（`2026-11-29-cml-cannot-print-a-range.cn.md`）。

## ③ 将来落地“形状规则”时要翻的否测（全量）

`git grep -n 'CmlUnsupportedConstruct' test/plans` 全部命中（**2 条否测 + 1 处描述**）：

| plan 文件 | 行 | 用例 | 钉住什么 |
| --- | --- | --- | --- |
| `test/plans/feat/compile/stream.plan.toml` | `:456`（诊断名 `:462`） | `stream.nullable_null_cml` | `expect_exit = 1` + `CmlUnsupportedConstruct` + 输出含 `':op/tag_is_null'` |
| 同上 | `:479`（诊断名 `:485`） | `stream.interval_loop_cml` | `expect_exit = 1` + 同一诊断 + 输出含 `'prelude::operator for'`、`'int..'` |
| `test/plans/feat/trans/cml.plan.toml` | `:8` | —（`desc` 里提到该诊断名，不是断言） | 只说明这个 plan 在测什么 |

⇒ 形状规则一落地，上面**两条否测必须同时改成“能打印 + 打印体与源逐字一致”**；这是**断言变更**，
得由协调者/决策者批，不能在打印机车道里顺手改。**两条不是同一形状**：`nullable_null` 是 `??`/`match`
形状，`interval_loop` 是 `prelude::operator for`（范围循环）——后者今天另一张卡
（`2026-11-29-cml-cannot-print-a-range.cn.md`）已经在等决策。

## ④ 判断：按“一条形状规则”做，不按“143 个算子的清单”做

三句理由：

1. **143 条的多数不是形状问题**：`tensor:sum`、`:str/format`、`tensor:reshape` 这些**语言本来就有写法**
   （`xs->sum()`、`format(...)`、`reshape`），打印机拒它们是因为**它们没有声明/注册**，补的是声明表，
   不是打印器的一条规则；把 143 条当成“打印器要做 143 个”会把两种缺陷混成一件活。
2. **形状规则一次关掉一片**：`tag_is_null` 一条规则同时解掉 `??`、`match` 两种写法与 `to_array`
   （`..` 也走它），量级是**一类构造**而不是一个算子；而每加一个算子名都要证明“语言真的写得出这个符号”，
   143 次都要证一次。
3. **可验收的口径只有形状**：形状规则的判据是“打印体重跑与源逐字一致”（`nullable_null` 这类），
   一个算子名的判据只能是“不再报这个 URI”——**后者会让“打印得出来但语义不对”通过**。

**建议顺序**（不是派工，是给协调者的排序依据）：`??`/`match null`（现有否测 1 条、`:op/tag_is_null`
689 节点）→ 范围循环（否测 1 条，等决策者定源码形式）→ `:enum/tag`、`:enum/field`（未量）→
`:struct/append_arr_in_place`（未量）。**每一条都要先量它在语料里的条数**，否则“覆盖了几个算子”
不是读数。

## 附：这一页为什么该存在

一张卡被撤销了（“让 `nullable_null` 打印得出来”），撤销的原因是：① 那条用例是**故意钉住拒绝的
否测**，改它就是改断言；② `tag_is_null` 是**一族**，不是一条表项。撤销之后如果不留这一页，
下一个人会再走一遍同样的路——所以这里只留三样东西：**形状清单、语料读数、要翻的否测清单**。