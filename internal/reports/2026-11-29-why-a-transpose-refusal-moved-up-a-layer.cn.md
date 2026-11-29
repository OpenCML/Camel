# 拒绝上移一层：法则答得了，卡住的是算子承诺

**类型**：判据页（一堵墙换了层 + 三处 pin 的原文对照）。**两条判据**：① 法则侧不再拒绝、成员在读数里
**建成**（`ports=2`）；② 同一形状仍在调用点被拒、`exit 1` 不变，且拒绝改由一个**自己的名字**说出来
（`cause=parameter-value-not-promised`）。
**对象**：反向 `transpose` 对「法则右侧读了一个形参自己的值」的拒绝——它的位置从**法则层**上移到
**承诺层**。**读数**：`run 20261129_141042_63280_l6r1`，`tip 28625c5584`，`tier fast, jobs 1`，
`[TREE] clean: 0 before, 0 after`，`[SUMMARY] total: 301, pass: 270, fail: 5, known failures: 26`。

## 0 一句话

**这条拒绝没有消失，它上移了一层**：法则答得了（成员建成 `(float, float) => (float,)`，`ports=2`），
卡住的是**算子承诺**（`transpose(f)` 的类型只从 `FunctionType` 写、看不见身体，`promised=1`）。
所以 `transpose_loop_escape.two_values_of_two_kinds` 仍红在 `29.0`——**但"为什么还红"从一个说不出名字的
缺口，变成了一个能被点名的原因**。答案是这一层：**值找得到（它就是一个形参），许诺写不出
（`Transpose<F>` 里没有它的位置）**。

## ① 旧句子：三处原文，以及它在哪种形状上是假话

改前三处说的是同一条规则，逐字如下（`f0688723d8`）：

1. `src/stdlib/transforms/transpose.h`，`transposeSignature` 的文档：
   > Every parameter of `f` is a linear input, so no parameter is a value the call passes; a value
   > the body needs is captured by the function that is transposed.
2. `src/stdlib/transforms/transpose/signature.cpp`，同函数的注释：
   > The law: `transpose(g)` treats **every parameter of `g` as a linear input** and answers
   > `(y-bar) => (one cotangent per parameter)`. So no parameter of `g` that takes a cotangent is a
   > value its caller passes … A fixed value a body needs is not a parameter: it is captured by the
   > function that is transposed -- `transpose((dx) => f_lin(x, dx))(y-bar)` -- and that is the
   > caller's spelling.
3. `src/stdlib/transforms/transpose_operator.cpp`，`transposeOperatorSignature` 的文档：
   > … every parameter is a linear input, so the transposed function takes nothing else and a value
   > the body needs is captured by the function that is transposed.

**它错在哪一句**：两半都假设「值 ≠ 形参」——「没有形参是调用要传的值」和「身体需要的值由闭包捕获」。
`read_outer(x) = let k = x * x; loop s = x for i in 0..3 do 2.0*s + k + x` 里，`mul_t` 的右侧读的是
另一个操作数的**值**，而那个操作数**就是 `x`**：一个形参。于是这个值既不在闭包里（没人为它捕获），
也不是"调用不该传的"（调用正是传了它）。旧规则对这种形状只有一个回答：整次拒绝。

**9.9 条说的是反面**（`docs/design-principles.cn.md:723`，负责人 2026-11-25）：

> **转置要读的值有端口**：`transpose(f)` 造出的函数，除了余切，还为那些"规则右侧真的读了它的值"的
> 参数留一个值端口（如 `x*y` 对 `x` 转置时读 `y`）；规则没读到值的参数不留……不留端口就只能整次拒绝，
> 让调用处把值写进闭包在这种形状上不成立。

而**声明文件自己早已把这条话说了一半**（`src/stdlib/types.cml`，`Transpose` 的注释）：它说
「没有切空间的参数（`int`、`bool`、字符串）是**唯一**一处别名与构建结果不一致的地方」，并把通用形状写成
`(...ValueParamsOf<F>, ct: Tangent<ResultOf<F>>) => (...Tangent<ParamsOf<F>>)`「if the splice could
state it」——即：**别名今天写不出这个值端口**。本次改动让那"唯一一处"变成两处：第二处是
**值被法则读到的形参**，它同时站在两半里——**余切之前一个端口，答案里一个余切**。

## ② 新因与它的读数

法则侧不再拒，构建照实报出"端口比许诺多一个"，并由此起了一个自己的名字
（`src/stdlib/transforms/transpose.h`，词表在 `walk.cpp`）：`parameter-value-not-promised`。

`transpose_loop_escape.two_values_of_two_kinds` 的 stderr 逐字（`run 20261129_141042_63280_l6r1`）：

```
TRANSPOSE function=read_outer carried=2 node=35 origin=0 captures=2 answer=per-target
ESCAPE target=0 from=29 kindOfFrom=11 kindOfTarget=1 typeOfTarget=float norm=[6,7,0,] with=[33,13,36,] inside=[15,16,17,18,19,22,23,25,27,28,29,32,33,34,]
ESCAPE target=1 from=28 kindOfFrom=11 kindOfTarget=11 typeOfTarget=float norm=[6,7,0,] with=[33,13,36,] inside=[15,16,17,18,19,22,23,25,27,28,29,32,33,34,]
TRANSPOSE function=read_outer graph=322 type=(float, float) => (float,) nodes=39 arms=0 rhs=add_t,mul_t
TRANSPOSE function=read_outer ports=2 promised=1 cause=parameter-value-not-promised param=0 param-type=float
```

用户可见的那一句（同一个文件，`transpose_loop_escape_reads_outer.cml:24:16`，逐字）：

> transforms: transpose has no transpose for this function: the body reads the value of the parameter
> at position 1, so its transpose takes that value as a port -- and the operator's type, written from
> the function's type and no body, has no parameter for it: take the cotangent through `vjp`, whose
> cut carries the value in its backward half's closure.

三件事一起读：**成员是 `(float, float) => (float,)`**（`x` 的值是第 0 个端口，`param=0`；句子里按
1 起算写 `position 1`，这是 `position` 的既有渲染口径）；**法则全部被施加**
（`LAW_APPLIED` 的 `add_t`/`mul_t` 六行，`rhs=add_t,mul_t`）；**拒绝只发生在"许诺"这一层**。
`skip=law-reads-a-value` 在整个用例里**不再出现**。用例仍 `exit 1`。

## ③ pin 从法则层搬到调用点：原文对照

`transpose_many_parameters`（`mt(x, w, dx, dw) = mul_tangent(x, w, dx, dw)`，
`main` 里 `lin = (dx, dw) => mt(3.0, 2.0, dx, dw)`）pin 的是**拒绝那句话**。pin 改前：

```
skip=law-reads-a-value uri=:op/mul_d position=0
reason=the rule's right side reads a value the caller does not carry
TRANSPOSE function=mt skip=call-no-transpose node=
```

改后（实测两行，见 `run 20261129_135336_86820_pexk` 的 `[stderr]`）：

```
TRANSPOSE function=mt skip=call-value-missing param=3 node=4 arg=3
TRANSPOSE function=__g_592__ skip=call-no-transpose node=4 callee=mt
```

同一形状、同一 `exit 1`，**位置换了**：法则不再拒（`mul_tangent` 的成员把四个值都收成端口），
拒的是**调用**——`dx`/`dw` 是 `lin` 自己的形参，`lin` 的转置答的是它们的余切，没有值可填给
`mt` 的端口，走到 `dw`（第 3 个实参）时报告。这不是放宽，三条一起看：

- `exit 1` 不变，用例仍是 negative（"这条形状该被拒"）；
- pin 仍钉死**哪个形状、第几个参数、第几个实参**（`param=3 node=4 arg=3`），只是坐标从法则的
  `position=0` 换成了**调用点的参数位与实参位**——后者更具体，不是更含糊；
- 旧那句话钉的是**法则**，而 9.9 条说这个法则答得了；把它留在 pin 里，等于把"拒绝的理由"记在
  一个已经不该拒绝的地方。

## ④ 还留着什么

- **`29.0` 仍不出现**，`two_values_of_two_kinds` 仍是红。两条出路都不在这张卡里：
  **㈠** 让 `Transpose<F>` 为每个形参都写一个值端口（`(..ParamsOf<F>, ct) => …`）——`test/cases`
  全树 `transpose(` 调用点 **170 处**的形状都要变；**㈡** 在**算子解析期**就把成员建出来，让算子
  的返回类型与身体一起算（评审 `2026-11-04-…-parameter-value` 记的"账要在算子返回类型之前算出来"）。
- 该用例 `verify_script` 的三处 pin **仍不 repin**：`norm` pin 两项、实体三项（`norm=[6,7,0,]`）；
  `with` pin 两项、实体三项（`with=[33,13,36,]`）；实体还多出一整个 `inside=[15,…,34,]`，pin 里没有。
  这三处与本次改动**逐字无关**（跳数与输入集在法则步之前就已打印），单独 repin 仍红在 `29.0`，
  留给走完 ④ 两条出路的那一次。
- 一处 `[KNOWN]` **不是**这一笔的：`transforms.with_grad_from_the_library: passes`（known_fail 记的是
  `with_grad` 缺席，与端口无关），归 `with_grad` 那张卡摘标记。

## ⑤ 怎么复核

```
# 两个读数（同一棵树、同一次构建）
internal/tools/camel-remote.ps1 -Path <worktree> -Plan test/plans/feat/compile/transforms.plan.toml,test/plans/feat/transforms -Tier fast -Jobs 1 -QueueOnTreeLock
# 拒绝的四处一致（词表 / 句子 / 站点 / 头文件）
node scripts/test.js test/plans/feat/compile/transforms.plan.toml   # 条目 transpose_refusal_is_one_cause_in_four_places 必须 PASS
# 引文
node scripts/check-doc-links.mjs --citations                          # 1283 of 1283 symbol citation(s) verified
```

本次读数：`[SUMMARY] total: 301, pass: 270, fail: 5, known failures: 26`；`feat/compile/transforms`
225 / 3 / 1，`feat/transforms` 45 / 2 / 25，五条红依次为 `transpose_loop_escape.two_values_of_two_kinds`、
`transpose_loop_escape.int_is_a_zero_tangent_space`（另一张卡）、`cml_var_holding_a_lambda`、
`compositions.grad_vmap_f.nvm` / `.fvm`（改前已红的诚实红）。