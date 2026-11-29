# 承诺不是别名：改 `Transpose<F>` 那一处，`promised` 不会跟着变

**状态**：读数与结论（本页未改语义、未改用例、未动 pin、未加任何 `known_fail`）。这是
`transpose_loop_escape.two_values_of_two_kinds` 那一笔"9.9 甲路后半截"的开工读数：卡上写的
①（在 `src/stdlib/types.cml` 里把值端口拼进去）**做不到**，而且原因不是"拼接丢重数"——**承诺根本不在别名里**。
所以同卡 ②（"`promised` 随①成立"）也不会成立。

读数取自尖 `a8d6a306299440b979cddbc3f8b8222532cd1327`（`git ls-remote origin integration` 复核同一 sha），
`-Jobs 1` 整份 `test/plans/feat/compile/transforms.plan.toml`，
`[provenance] tip a8d6a30629… | binary built 2026-11-29T15:27:22+08:00 | tree /home/zjwei/camel-work/misc | tier fast | jobs 1`。

## 1. 读数（原文）

```
[FAIL] transpose_loop_escape.two_values_of_two_kinds.nvm    510.77 ms
    [INFO] expected exit 0, got exit 1
    [INFO] output does not contain '29.0'
    [stderr] TRANSPOSE function=read_outer graph=322 type=(float, float) => (float,) nodes=39 arms=0 rhs=add_t,mul_t
    [stderr] TRANSPOSE function=read_outer ports=2 promised=1 cause=parameter-value-not-promised param=0 param-type=float
    [stderr] …/transpose_loop_escape_reads_outer.cml:24:16: [Error]: … transforms: transpose has no transpose for this function: the body reads the value of the parameter at position 1, so its transpose takes that value as a port -- and the operator's type, written from the function's type and no body, has no parameter for it: take the cotangent through `vjp`, whose cut carries the value in its backward half's closure.
```

`[SUMMARY] total: 229, pass: 225, fail: 3, known failures: 1`（另两红：`int_is_a_zero_tangent_space`、
`cml_var_holding_a_lambda`）。

注意 `type=(float, float) => (float,)` 与 `promised=1` 同时出现：**成员**已经按甲造出值端口（走的是
`transpose/walk.cpp`），**承诺**还是一个端口（走的是类型）。

## 2. 为什么改 `types.cml` 不会让 `promised` 变

四处，各带原文：

1. **`promised` 是 C++ 里从类型重算的，不读 `types.cml`。** `src/stdlib/transforms/transpose/entry.cpp:76-79`：

   ```cpp
   FunctionType *const promised =
       function->funcType() != nullptr ? transposeSignature(function->funcType()) : nullptr;
   const size_t promisedPorts = promised != nullptr ? promised->normTypesCount() : 0;
   ```

   `transposeSignature` 的声明在 `src/stdlib/transforms/transpose.h:345-348`。别名那一格不在这一条链上。

2. **类型层有两处写法，都是"只给类型"的函数**：C++ 解析器 `src/stdlib/transforms/transpose_operator.cpp:50-63`
   （`transposeOperatorSignature(FunctionType *function)`）；Camel 宏声明
   `src/stdlib/transforms/signatures/transforms.cml:98-99`
   （`export func transpose::<F>(f: F) => Transpose<F> when is_function::<F>()`）。计划里 `same=yes`
   （`transforms.plan.toml:848`）钉的就是"两处给同一个形状"，所以只改一处只会让两处打架。

3. **别名按位置取参数，没有"按 body 选参数"的运算。** `src/stdlib/types.cml:110-147` 的
   `ParamsOf`/`WithOf`/`FirstOf`/`HeadOf`/`RestOf` 全是位置、头、尾；`types.cml:268` 里写的
   `(...ValueParamsOf<F>, ct: …)` 是**没有实现的形状**，而且即使写出来，它要的
   `ValueParamsOf<F>` 也必须是一个"类型 → 类型"的函数——"哪些参数的值被律读了"不是类型的函数，
   是 body 的函数。

4. **这句话代码里已经写了三遍**：
   - `src/stdlib/transforms/transpose/signature.cpp:91-92`："Which parameters those are is a fact of the body,
     read below from the function rather than from its type: `captures` is the list the body's asks name."
   - `src/stdlib/transforms/transpose.h:359-366`："The `transpose` operator's call site is typed from
     `transposeSignature` **before any body is read**."
   - `src/stdlib/transforms/walk.cpp:267-270`："the set has to be in hand before the signature is written,
     not after the build that reads it. The probe above is the one that found it" —— 而那个 probe 本身是一次
    试探性 build（`walk.cpp:222-261`，scratch group、最多 8 轮）。

⇒ 要让 `promised` 变，只能让**定型期拿到 body 的事实**，或者让调用点的检查挪到建图之后。
改 `types.cml` 一格都不会改变 `promised`。

（顺带：`types.cml:240-245` 说 `Jvp<F>` 差的是"type-bundle splice 的丢重数 / 缺 interleave `(...A, ...B)`"——
那是**另一处**缺口。拿它当本处的理由是错的，会指向一个修好也不解决问题的修法。）

## 3. 到"绿"之间还有两道，都是已有页、都还没裁

- **顺序：可以解，已实测。** `internal/reviews/2026-11-04-how-is-a-two-port-transposed-value-called.cn.md`
  第 1 节第 1 条：`TransposeResolver::resolveWith` 拿得到 `normStatics[0].value`（`StaticFunction`，
  带本程序的 compile 图），`encodeToRuntimeProgram` + `buildTransposeMember` 的 probe 能在**写返回类型之前**
  给出账（实测 `needs=1 0` 对 `read_outer`，`needs=0` 对同类型的 `read_one`）。今天这一格是空的：
  `transpose_operator.cpp:86-89` 的 `explainRejection` 把 `normStatics` 丢掉了（`(void)normStatics`），
  `resolve` 也没有 `resolveWith` 的覆盖。
- **调用：下一道墙，另一页的读数。** 同页第 1 节第 2 条、第 2 节：两端口的值一旦被调用，建图在
  `src/compile/gir/builder_operators.cpp(3923)` 的 `Builder::visitLinkNode` 中止——
  `Camel Invariant Violation: … Target node of LINK must be a function or operator node`，因为算子节点的类型
  取了 `exitType()->exitType()`（答案元组）而不是 `exitType()`（成员）。那一页默认"承诺先留 1 端口"，
  并把修法 A（改节点类型）/ B（走间接调用）留给作者裁。**本条读数不是我在这个尖上重取的**，它来自
  `1c36c282e` 那棵树，本页只转抄并标注。
- **语义：一个还没裁的问题页，且它的默认与本卡相反。**
  `internal/questions/2026-11-29-is-a-transpose-member-only-for-homogeneous-bodies.cn.md`（**待裁**）
  默认 **㈠ 具名拒绝**："转置成员只对'对所读参数齐次'的体函数存在"，并明确写它与甲案是二选一
  （"补端口"还是"按名拒"）。它若被采纳，这条用例的正确结局是 `expect_exit = 1` + 拒句，**不是 `29.0`**。

⇒ 于是"判据 ①：这一条绿"在语义页裁定之前**不是一个可以开工的目标**：两条路分别通往"绿"与"改成拒句"。

## 4. 若仍要往下走：三条路与代价（本页不动）

| 路 | 做法 | 代价 / 风险 |
| --- | --- | --- |
| 甲一：`resolveWith` 期算账 | 覆盖 `TransposeResolver::resolveWith`，用 `normStatics` 里的 `StaticFunction` 编码出程序、跑 probe 得到 `needs`，再让 `transposeSignature` 读它 | 已在 11-04 那页实测过可行；风险是 probe 是一次 build，解析期递归与耗时都要量 |
| 甲二：全参数留端口 | 把承诺写成"每个参数都留"（`...ParamsOf<F>`） | 今天量到的面：`test/cases/**/*.cml` 里含 `transpose(` 的行 **165**、`src/stdlib` 里 **31**、计划里 `type=(float) => (float,)` 的 pin **6**；且给没被读的参数白送端口，违背 9.9:723 的"只给读到的留" |
| 甲三：调用点按成员校验 | 承诺保持窄，把 `transpose(f)` 结果的调用 arity 检查挪到建图期（成员已存在） | `types.cml:252` 明说"this declaration is the contract"；等于把静态 arity 换成建图期检查，要作者裁 |

## 5. 同一行红上欠着、与本页无关的三笔（等裁，本页不动）

- 用例 `test/cases/compile/transforms/transpose_loop_escape_reads_outer.cml:25` 的 `back(1.0)`；甲落地后
  它应当是 `back(1.0, 1.0)`（它自己注释第 13 行写的就是 `transpose(read_outer)(1, 1)`）。
- **pin 的列表长度**：`test/plans/feat/compile/transforms.plan.toml:1197` 要求 `norm=[<>,<>,] with=[<>,<>,]`
  （各 2 项），实测本轮是 `norm=[6,7,0,] with=[33,13,36,]`（各 3 项，`carried=2` 三状态）。
  另一页在 `4f77c54192` 上读到 `norm=[7,8,0,0,]`（4 项）——**两份读数不同**，repin 时必须按当时那一遍重取，
  不要抄任何一个。
- **账目两处**：`transforms.plan.toml:148` 与 `:1147` 写 "is marked known_fail"，但本计划唯一的
  `known_fail = true` 是 `with_grad` 那行（`git log -S'known_fail = true' -- 本计划` = `7a240b2507` 一次加入）。

## 6. 要裁的一句

**「9.9 甲路按哪条走：先在 `TransposeResolver::resolveWith` 里把账算出来、让 `promised` 读它，
再修 `builder_operators.cpp#visitLinkNode` 的节点类型；还是按 2026-11-29 那页收窄成'齐次体才有成员 +
具名拒绝'、这条用例改 pin 成拒句？」**

裁定之前，这一笔**没有可以开工的语义改动**；可先落的只有第 5 节那三笔账（各自独立、都不动语义）。