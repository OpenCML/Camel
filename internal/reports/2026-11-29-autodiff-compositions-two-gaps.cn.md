# `compositions` 那 4 条红：两个缺口，不是“有意边界”

一句话：分诊里编成同一组（丙2）的这 4 条红**不是“有意边界”**——`autodiff.plan.toml` 里被钉成应有行为的是“**没有规则时必须拒绝**”（`docs/design-principles.cn.md:731`），而这里的红是“**规则还没写**”；树自己的记录把它们写成缺口（被删掉的 `known_fail` 带着 `ends_when`），不是边界。

## ① 哪 4 条，各是缺口还是缺口加一处期望错

| 红 | 条目 | 缺什么 |
| --- | --- | --- |
| `compositions.grad_vmap_f.nvm`、`compositions.grad_vmap_f.fvm` | `test/plans/feat/transforms/compositions.plan.toml:30-47`：`kind = "behavior"`、`expect_exit = 0`，`[2, 4, 6]` 在 `verify_script`（`:39-46`）里逐位比 | **缺功能**：缺“对函数值调用求导”这条规则。被微分的体在 `test/cases/transforms/compositions/grad_vmap_f.cml:24:20` 调用 `vmap(sq)`；库里的 `vmap` 是普通函数，返回的那个闭包把 `f` 捕获在自己的体里（`src/stdlib/array.cml:419-423`），所以调用点的被调者是运行期的值，不是一张跑之前就存在的图 |
| `compositions.grad_vjp_g_zero.nvm`、`compositions.grad_vjp_g_zero.fvm` | 同一计划 `:97-114`：`expect_exit = 0`，四个 0 在 `verify_script`（`:106-112`）里比 | **缺功能 + 一处用例期望错**：体的写法 `sum(vjp(g)(w).1(1.0).0)`（`test/cases/transforms/compositions/grad_vjp_g_zero.cml:39-41`，拒绝位置 `:40:16`）与 `test/cases/modules/autodiff/second_order_refused_vjp.cml:5-17` 那句被钉住的拒绝是**同一形状**；而它期望的四个 0 是**二阶导**的数、程序只写了一次 `grad`——用例自己写着可达读数是 `2.0 2.0 2.0 2.0`（`grad_vjp_g_zero.cml:19-24`） |

`grad_vmap_f` 的数是对的：`d/dx_i Σ_j x_j² = 2x_i` 给 2、4、6（`docs/design/program-transforms/m6-combination-numbers.cn.md:22-30`，用例 `grad_vmap_f.cml:10-11` 引的是同一个数）。所以它红**不是**“期望值超出边界”，是规则没写。

## ② 为什么“拒绝”本身是对的

`docs/design-principles.cn.md:731`：**缺规则必须拒绝**——对一个运算，要么给出正确的导数，要么在编译期拒绝并点名这个运算；跑通却给出错值不允许。所以 `test/plans/feat/modules/autodiff.plan.toml:472-482`（`second_order_refused_vjp_func`，`kind = "negative"`、`expect_exit = 1`）把这句话当作**正确行为**钉住；同族还有 `:444-453`（函数值是微分函数的参数或捕获）与 `:455-470`（那条 `known_fail` 记的是今天读到另一条尾巴的读数）。

句子在哪：句头 `src/stdlib/autodiff/pullback.cpp:4115-4146`（`head` 在 `:4120-4121`），尾巴按值的种类分几支——Port `:4160-4183`、Join `:4185-4186`、Oper `:4187-4202`、Func `:4203-4208`，落底句“the function is computed at run time”在 `:4219`。拒绝站得住的理由写在用例自己身上：变换的答案**在跑之前不是一张图**，所以那次调用的导数计划不出来（`second_order_refused_vjp.cml:30-34`）；而变换的规则属于库，不属于引擎（同文件 `:36-40`）。这条拒绝落在库的体里：`src/stdlib/vjp.cml:131` 的 `split(jvp(f))`。

## ③ 最硬的判据：“有意边界”不会有 `ends_when`

`9c2652ef02`（“12 条没人认领的 `known_fail` 逐条处理：6 条换角色主人，6 条删掉照实报红”）删掉的正是这两条的标记，删掉的文本自己写明这是缺口：

> `grad_vmap_f` 的 `known_fail_ends_when` 原文：
> when the pullback pass gets a rule for a call of a function value, this entry prints `2`, `4` and `6`, one number per line at `x = [1, 2, 3]`, and exits 0 -- those three are what its `verify_script` compares against `[2, 4, 6]` …
>
> 同一段里的 `known_fail_reason` 开头是：the pullback pass has no rule for a call of a function value … so `grad(vmap(f))` cannot be built

> `grad_vjp_g_zero` 的 `known_fail_ends_when` 原文：
> when `grad` can differentiate a call of the function value `vjp` answers, this entry prints the four zeros `0`, `0`, `0`, `0`, one per line, and exits 0 -- the expectation stays at the page's zeros and not at the `2.0 2.0 2.0 2.0` its flat twin answers …

“会有一条读法来结束它”这句话本身就是“缺口”的定义；**边界没有 `ends_when`**。同一笔提交里 `compositions.vmap_grad_f` 的标记没有删、只把主人从“没了的车道”换成角色（今天在 `compositions.plan.toml:52-56`），也说明这条线处理的是“缺口要有人认领”，不是“边界就该留着”。

而这两条被删的理由是主人那一行写着 `unowned (lane-transforms wrote this mark and is gone)`，提交说明的裁定是“**没人负责就删掉标记让它照实报红**” ⇒ 这 4 条红是**照实报出来的缺口**，不是“有意边界”。

## ④ 两条缺的是**两侧不同**的规则，别合成一条

- `grad_vmap_f` 缺的是**求导这一侧**的规则：被删的 `known_fail_reason` 写的是“the pullback pass has no rule for a call of a function value …”，拒绝今天就写在 `src/stdlib/autodiff/pullback.cpp:4115-4146`。
- 镜像条目 `compositions.vmap_grad_f` 缺的是**批处理这一侧**的法则：`compositions.plan.toml:53-55` 写着“the batch pass has no law for a constant”，点名的落点是 `src/stdlib/transforms/vmap.cpp:323` 的 `liftConstant`（它的拒绝分支在 `:328-330` 与 `:336-338`）；那条标记今天仍在，`known_fail_ends_when = { passes = "compositions.vmap_grad_f" }`（`:56`）。
- 两条缺的口子不在同一个文件、不在同一个组件 ⇒ **修好一条不等于另一条也好了**；合成一条会丢掉“缺的是哪一侧”这个信息。

## 边界：这张卡不动任何东西

- `test/plans/feat/transforms/compositions.plan.toml` 一个字没改，`test/cases/transforms/compositions/` 也没改——改用例、改期望归决策者。
- 这张卡只断言**这些红是哪一类**：`grad_vmap_f.{nvm,fvm}` = 缺功能；`grad_vjp_g_zero.{nvm,fvm}` = 缺功能 + 一处用例期望错（四个零属于二阶导，程序只写一次 `grad`）。它不给出修法，也不给新的期望值。
- 读数来源：快层在基线 `13f3d6356a` 上的四条 `[FAIL]`，`[stderr]` 指向 `grad_vmap_f.cml:24:20` 与 `grad_vjp_g_zero.cml:40:16`，正文以 `autodiff: cannot differentiate through this call of a function value: which function it calls is not evident where it is called` 开头（同一句话的尾巴见②的分支表）。

【交接】下一手若处理这组：先决定“这 4 条要不要各自留一条标记、主人写谁”；`grad_vjp_g_zero` 的期望值不是新数字的问题，它写的程序算不出那四个零（`grad_vjp_g_zero.cml:19-24`），先把“这条用例到底要钉哪个组合”定下来，再谈标记。