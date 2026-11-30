# 转置成员只对「对所读参数齐次」的体函数存在吗？

**状态**：已答（答复原文见末节；本页已归档到 `internal/questions/reviews/`）

写这页的直接原因：`transpose_loop_escape.two_values_of_two_kinds` 要的数是 **29**，而 29 是 `15 + 7·2x` ——
它是 `x` 的**函数**，不是余切单独的函数，而转置成员的签名里只有余切（`(float) => (float,)`）。
今天引擎在 **law 层**拒了，拒出来的名字是 `law-reads-a-value`；**名字说的是"律读了一个值"，
不是"这个体对所读参数不齐次"**。这页问的就是：后者是不是真正的原因，若是，拒绝该不该按后者命名。

## 1. 读数（原文）

### 1.1 派工单给的运行读数（`lane-block-hash`，枝上 `4b4927f62d`）

```
[FAIL] transpose_loop_escape.two_values_of_two_kinds.nvm   （expected exit 0, got exit 1）
[stderr] LAW_APPLIED {"transform":"transpose","function":"read_outer","law":"mul_t","uri":":op/mul_d"} …
```

真墙不是 `LAW_APPLIED` 那一行，是同一个函数行上的 **`skip=law-reads-a-value`**。

### 1.2 树里能自我核对的两份原文（我这棵树 `4f77c54192`）

- 计划注释 `test/plans/feat/compile/transforms.plan.toml:1109-1111` 逐字：

  > `transpose(read_outer)` stops at `TRANSPOSE function=read_outer skip=law-reads-a-value uri=:op/mul_d
  > position=0 reason=the rule's right side reads a value the caller does not carry`: `k = x * x`'s law
  > reads the other operand's value, `x` is a parameter a cotangent is answered for (so it is no port of
  > the member), and a `float` has no shape carrier to answer it from.

- 同一条目的断言 `test/plans/feat/compile/transforms.plan.toml:1132`：`expect_output_contains = ["29.0"]`。
- 用例 `test/cases/compile/transforms/transpose_loop_escape_reads_outer.cml:12-13` 逐字：
  「`read_outer(x) = let k = x*x; loop s = x for i in 0..3 do 2.0*s + k + x` is `s = 2s + k + x` three
  times, `8x + 7k + 7x = 15x + 7x*x` on paper, so `transpose(read_outer)(1, 1)` answers 15 + 14 = 29」。

### 1.3 为什么 29 不是"缺一条律"能补的

体函数是 `read_outer(x) = 15x + 7x²`，**对 `x` 不齐次**：`f'(x) = 15 + 14x` 依赖 `x` 的值。
转置成员收到的只有余切，没有 `x` ⇒ **29 需要 `x = 1` 这个值**，而这既不是"律"能给的东西，
也不是"再补一条律"能给的。`f'(1) = 15 + 14 = 29` 只有在读到 `x` 之后才是一个数。

## 2. 问题

**转置（以及以它为代表的"只要余切、不要操作数"的成员）是否只对"对所读参数齐次"的体函数存在？**
即：`f(λx) = λf(x)`（等价地：导数是常数）这一类的体，成员的签名足以算出答案；不齐次的体，
成员在**签名层面**就缺一个东西（操作数的值），因此"成员"本身不该存在，而不是"成员存在但今天没实现"。

今天的两条读数把"缺的是什么"指得很清楚：

- 缺的东西是**值**：`reason=the rule's right side reads a value the caller does not carry`；
- 缺的位置在 **member** 而不是在 law：law `mul_t` 一直都在，被拒的是"把它用在只要余切的成员里"。

## 3. 两种结局

### ㈠ 是（齐次才存在）⇒ 正确结局是**具名拒绝**

- 拒绝的名字要说出**原因**：现在的 `skip=law-reads-a-value` 是"哪条律绊住了"，
  而裁定后的名字应说"这个体对所读参数不齐次"（例如 `skip=body-not-homogeneous` 一类），
  并指出那个参数（`position=0` 已经给了位置）。
- 断言的形状要跟着改：`expect_output_contains = ["29.0"]` 换成**要那条拒绝**
  （`expect_exit = 1` + 拒句原文），与同计划里已有的先例同形：
  `transpose_many_parameters`（`test/plans/feat/compile/transforms.plan.toml:1508-1525`）的 desc 开头逐字写着
  「**A refusal, and the refusal is the answer**」，它 pin 的是
  `skip=law-reads-a-value uri=:op/mul_d position=0` 与 `reason=the rule's right side reads a value the caller does not carry`。
  **区别在于**：先例接受的是 law 级名字，本问要求的是**成员级**名字。
- 与 `internal/reviews/2026-11-04-does-a-transposed-member-get-a-port-for-a-parameter-value.cn.md`
  （**待裁**，默认"甲：给律真的读了值的参数留值端口"）的关系：㈠ 采纳 ⇒ 那页的甲案**收窄到齐次体**，
  因为值端口正是为非齐次体准备的；两案的差别是"补端口"还是"按名拒"。

### ㈡ 否（非齐次体也该有成员）⇒ 引擎要有一条非齐次路径

- 那就是 11-04 那页的甲案：成员为"律真的读了值的参数"带一个值端口，
  调用点把该参数的值一起交进来（`Transpose<F>` 的声明已经写成
  `(..ParamsOf<F>, ct: Tangent<ResultOf<F>>) => (..Tangent<ParamsOf<F>>)`）。
- 这条更大：改签名、改调用点、改逃逸/闭包的值来源，还会牵动
  `split(jvp(...))` 那条路（今天它停在 `skip=forward construct=a tangent port`）。

## 4. 我的默认：㈠，具名拒绝

理由一句：**拒绝会喊，错结果不会。** 今晚所有"少节点 / 错结果但闭着嘴"的例子，都比"喊出来的拒绝"危险；
把一个需要操作数之值的成员做成"能算"的形状，任何一个值来源错了都会安静地给出一个数（例如把 `2x`
当常数 2），而具名拒绝错不了。代价是这条用例的断言要按裁定改写，并且 11-04 的甲案要收窄。

## 5. 影响面

- 本问只覆盖 **1 例**：`transpose_loop_escape.two_values_of_two_kinds`（nvm 后端）。
- 同族的 `transpose_loop_escape.{names_the_value_one_read, one_value_read_twice_is_one_capture,
  two_states_before_the_escape, second_state_of_the_same_loop, two_values_of_two_kinds,
  int_is_a_zero_tangent_space}`、`transpose_runs_a_loop_rounds_backwards`、
  `floatgate.f32_loop_state_cotangent_port` **不在本页**：它们今天停在另一堵墙
  （`TRANSPOSE … state=N no-state-port`），修好那一行之后才轮到本问。

## 6. 本页不动的旧钉：位置与形状

派工单说的那条旧钉在 **`test/plans/feat/compile/transforms.plan.toml:1152-1153`** —— 是本用例
`verify_script` 里的两条 `ESCAPE` `pin(...)` 行，逐字写死：

```
const port = pin(stderr, 'ESCAPE target=<> from=<> kindOfFrom=11 kindOfTarget=1 typeOfTarget=float norm=[<>,<>,] with=[<>,<>,]')
const oper = pin(stderr, 'ESCAPE target=<> from=<> kindOfFrom=11 kindOfTarget=11 typeOfTarget=float norm=[<>,<>,] with=[<>,<>,]')
```

即 `norm` 两个位置 + `with` 两个位置（**2+2**）；而实体机器环是 `norm=[7,8,0,0,]`（**4 项**）+ `with` **3 项**。
这条钉**按裁定不动**：它不是缺陷，也不是本页要问的事，它是**下一笔 repin 的依据**。
我先前没定位到它，是因为按「`2+2` vs `4+3`」搜数字，而钉里写的是 `<>` 占位符而不是数；
`git grep -n 'norm=\[<>,<>,' test/plans/feat/compile/transforms.plan.toml` 命中 `:1152`、`:1153`
（另有 `:1054`、`:1091` 两处同形，属别的条目）。

---

# Is a transposed member only for bodies homogeneous in the parameter they read?

**Status**: awaiting the author; our default is §4 (**(i) yes: a named refusal whose name says "not homogeneous"**).

## 1. Readings (verbatim)

- Dispatch run (`lane-block-hash`, branch tip `4b4927f62d`):
  `[FAIL] transpose_loop_escape.two_values_of_two_kinds.nvm (expected exit 0, got exit 1)`, with
  `[stderr] LAW_APPLIED {"transform":"transpose","function":"read_outer","law":"mul_t","uri":":op/mul_d"} …`
  and the real wall `skip=law-reads-a-value`.
- In-tree, `test/plans/feat/compile/transforms.plan.toml:1109-1111` (verbatim): `transpose(read_outer)`
  stops at `TRANSPOSE function=read_outer skip=law-reads-a-value uri=:op/mul_d position=0
  reason=the rule's right side reads a value the caller does not carry`.
- The same entry asserts `expect_output_contains = ["29.0"]` (`:1132`); the case
  (`test/cases/compile/transforms/transpose_loop_escape_reads_outer.cml:12-13`) says on paper:
  `8x + 7k + 7x = 15x + 7x*x`, so `transpose(read_outer)(1, 1)` answers 15 + 14 = 29.

The body is `read_outer(x) = 15x + 7x²`, **not homogeneous in `x`**: `f'(x) = 15 + 14x` depends on the
value of `x`, and the member's type `(float) => (float,)` carries only the cotangent. 29 needs `x = 1`;
no law can supply it, and no further law would.

## 2. The question

Does a transposed member **exist only for bodies homogeneous in the parameters they read**? If the body
is not homogeneous, the member's *signature* is missing the operand's value, so the member does not
exist at all — it is not "exists but unimplemented". Today the refusal happens at the **law** level and
its name (`law-reads-a-value`) says *which law tripped*, not *why the member cannot exist*.

## 3. Two outcomes

- **(i) Yes** ⇒ the correct ending is a **named refusal** whose name says "not homogeneous" (naming the
  parameter, e.g. `skip=body-not-homogeneous`), and the case's assertion changes from `29.0` to that
  refusal — the shape already used by `transpose_many_parameters`
  (`test/plans/feat/compile/transforms.plan.toml:1508-1525`, "**A refusal, and the refusal is the
  answer**"), except that the precedent pins a *law*-level name and this question asks for a
  *member*-level one. It also narrows the default of
  `internal/reviews/2026-11-04-does-a-transposed-member-get-a-port-for-a-parameter-value.cn.md`
  (甲: give a value port to the parameters whose law truly reads the value) to homogeneous bodies only.
- **(ii) No** ⇒ the engine needs a non-homogeneous path — that is 11-04's 甲: a value port on the
  member (`(..ParamsOf<F>, ct: Tangent<ResultOf<F>>) => (..Tangent<ParamsOf<F>>)` is already declared),
  which also moves the `split(jvp(...))` route that today stops at `skip=forward construct=a tangent
  port`. Bigger, and it changes call sites and value provenance.

## 4. Default: (i), a named refusal

**A refusal shouts; a wrong result does not.** Every "fewer nodes / wrong number but silent" example
tonight was more dangerous than a refusal that names its reason. Making this member "computable" means
some value source must be right; if it is wrong the answer is a number (for instance `2x` mistaken for
the constant 2) that no assertion would catch.

## 5. Blast radius

One case: `transpose_loop_escape.two_values_of_two_kinds` (nvm). The rest of the family
(`transpose_loop_escape.*` five other entries, `transpose_runs_a_loop_rounds_backwards`,
`floatgate.f32_loop_state_cotangent_port`) is **not** in scope: they stop earlier, at
`TRANSPOSE … state=N no-state-port`, and this question only arises once that wall is gone.

## 6. An older pin this page does not touch: where it is

The pin lives at **`test/plans/feat/compile/transforms.plan.toml:1152-1153`**: the two `ESCAPE` `pin(...)`
lines of this case's `verify_script`, written with `norm=[<>,<>,]` and `with=[<>,<>,]` — two positions
each (**2+2**) — while the machine loop the case runs has `norm=[7,8,0,0,]` (**4 entries**) and three
`with` entries. By the ruling the pin **stays**: it is not a defect and not this page's question; it is
the **evidence the next repin is made from**. I missed it earlier because I searched for the digits
(`2+2` / `4+3`) while the pin writes `< >` placeholders;
`git grep -n 'norm=\[<>,<>,' test/plans/feat/compile/transforms.plan.toml` hits `:1152` and `:1153`
(with `:1054` and `:1091` the same shape, other entries).

## 答复（决策者，2026-11-29）

答案是 ㈡，与本页默认相反，已有负责人裁定：设计原则"转置要读的值有端口"（负责人 2026-11-25）——`transpose(f)` 为"规则右侧真的读了它的值"的参数留一个值端口；11-04 那页问的正是参与微分的参数，负责人也选了留端口。所以 `x` 既拿余切也拿值端口，`transpose(read_outer)(1, 1) = 29` 是对的期望。

修法：给成员加值端口；`test/plans/feat/compile/transforms.plan.toml` 里"x 不是成员的端口"那句过时注释一并改。验收：`two_values_of_two_kinds` 的 29.0 原样转绿，参数上不再出现 `skip=law-reads-a-value`。
