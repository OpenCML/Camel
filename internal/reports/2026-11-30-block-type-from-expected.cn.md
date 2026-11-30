# `edit` 块的值类型为什么还是 `f` 的类型：编译器没有「期望类型向下传」这条机制

2026-11-30。`probe.editview` 的 `editview.sec2_log` 是 pg91 的四条已知红之一，红法是一条**类型**诊断：

```
Return type '((x: float) => float)!' does not match the function's declared return type
'((x: float) => float uses var console)!'.
```

设计页 `docs/design/graph-editing/README.cn.md:57` 写的是：

> `edit d = f { … }` 的值类型是 `G!`：`G` 由块外的期望类型给出（`let` 标注、函数的返回类型、实参位置），
> 没有期望类型时就是 `f` 的类型。

也就是说：**设计页是对的，实现没照做**——块的值类型取了 `f` 的类型，而不是块外的期望类型。这一页量的是
「为什么不是一处取值就能改对」。

## 1. 现在的链条（三处，逐处读过）

1. **值从哪来**：`edit d = f { … }` 的低级形式是 `graph::commit_of(d, f)`，声明在
   `src/stdlib/graph.cml:571`：

   ```camel
   export func commit_of::<F>(d: Draft<F>, f: F) => F! when is_function::<F>()
   ```

   `F` 由 `open(f)` 的 `Draft<F>` 与见证 `f` 实例化，而 `f` 是**块的参数**——它的类型是参数声明里写的那个
   （`(x: float) => float`），**不可能带上体里 splice 进来的 `println` 的效应**。
2. **块怎么建**：GCT 把块做成一个**开函数**，类型由
   `FunctionTypeFactory factory; … FunctionType *type = factory.buildOpen();`
   （`src/compile/src/gct/builder_expr.cpp:308-316`）给出，体是 `open(f)` → 体语句 → `commit_of`（同文件 261-302）。
   开函数**没有声明出口类型**，所以块的值类型就是体内最后那个调用的类型，即上一条的 `F!`。
3. **红在哪**：`Builder::checkDeclaredReturn`（`src/compile/src/gir/builder_diagnostics.cpp:3007-3032`）用
   `acceptsAsResult(declared, resultType)` 比块的值类型与函数声明的返回类型；差的正好是那个 `uses var console`。

## 2. 缺的是「机制」，证据

设计页要的「`G` 由块外的期望类型给出」= **期望类型向下传**（类型系统里的 bidirectional checking）。这个编译器
没有它：`gir` 与 `gct` 里都查不到承载期望类型的成员或参数

```
git grep -n 'expectedType\|ExpectedType\|declaredReturn\|currentFunc' -- src/compile
   （无输出）
```

定型是**自下而上**的：一个表达式的类型只由它自己和它的孩子决定。唯一手里有「期望类型」的地方是
`checkDeclaredReturn`——而那里值已经定型了。

## 3. 三条路，与为什么选 (iii)

- **(i) 在返回处把块的值类型赋成声明的返回类型。** 改动最小（认出被返回的值是 headed block，把它的值类型设成
  `declared`），`sec2_log` 会绿。**但它是把 `ReturnTypeMismatch` 对这个形状变成恒真**：块的类型被定义成「声明
  的返回类型」之后，这条返回**本来就没有可比的差**，于是「块里真的交回一个错类型的函数」这一类也一起被吞掉。
  **按定义成立 ≠ 查出来成立**——这是决定者不落它的理由。
- **(ii) 真做期望类型向下传。** `return` / `let` 标注 / 实参位置三处把期望类型带进
  `gct::Builder::visitBlockHeaded`（`builder_expr.cpp:206`），让块的开函数类型直接建成 `() => G!`，并让
  `commit_of::<F>` 的 `F` 与 `G` 统一。这是能力，不是补丁；要动类型推断（GIR 的 `Builder` 没有任何期望类型
  栈），风险与工时都远超一格。
- **(iii) 记卡 + 保留红。** `sec2_log` 作为「设计页正确、实现缺机制」的读数留在 `probe.editview`（pg91 已知红），
  不挂 `flaky`、不进 `known_fail`。

## 4. 卡的判据（记在 `internal/backlog.md`，编号由协调者给）

修好之后必须**同时**成立：

1. `probe.editview` 的 `editview.sec2_log` **由红转绿**（贴 stdout 与 `exit 0`）；
2. **一条「块里真的交回错类型的函数」的负例仍被 `ReturnTypeMismatch` 拒**——即这一步不能靠「块的值类型就是声明
   的返回类型」把检查变成恒真。这条负例是这张卡的**判据的一半**，没有它不算修好。

## 5. 这一卡顺带补的两条读数

- `git grep -n 'inline(' -- docs src/stdlib`：11 处（设计页 6 处、`docs/stdlib-reference.md` 1 处、
  `src/stdlib/graph.cml` 3 处文档、`src/stdlib/graph/txn.cpp` 4 处注释），**全部仍成立**——新签名的
  `inline(at, fn, args…)` 与其中每一处的写法相容（`inline(at, fn)`、`inline(at, fn, x)`、`inline(n, func () { 0 })`）。
- `G` 与 `F` 的差在哪一行：就是 `uses var console` 这一个效应。`F` 是**参数**的类型，`G` 是**答案**的类型；
  体里 splice 进来的 `println` 属于后者，不属于前者。这不是「效应推不出来」，是「推出来了也没有地方放」。
