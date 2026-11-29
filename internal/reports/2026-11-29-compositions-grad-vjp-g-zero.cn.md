# `compositions.grad_vjp_g_zero` 的定性：记录红，不是树红

**类型**：只读定性（**不改 `src/`、不改用例、不改 plan**）。本页只回答"这条红是什么"，
不开修、不接线、不动断言。树 `lane/order-bearing-terms @ 35544d6c17`，构建与运行都在
宿主（`internal/tools/camel-remote.ps1`）。

**一句话**：这条红是**记录红**——期望 `[0, 0, 0, 0]` 属于页面写的**二阶**组合
`grad(vjp(g))`，而用例写出来的是**一阶**组合（它的头注释自己承认这一点）；同时用例头说
"the entry is marked `known_fail`"，而 plan 条目的 `known_fail` **不在**。树的行为是**设计里
钉过的拒绝**（`second_order_refused_vjp` / `second_order_refused_vjp_func` 两条 entry 钉着同一句），
不是树的错。

## ① 它要求什么（plan 原文 + 用例片段）

`test/plans/feat/transforms/compositions.plan.toml:97-114` 原文（节选字段）：

```
[[tests]]
name = "compositions.grad_vjp_g_zero"
desc = "grad(vjp(g)) with g(v) = sum(v*v) at v = [1, 2, 3, 4] must be all zeros: the pullback is linear in v, so its derivative is a constant and the gradient of a constant is 0. This is the one check the three combinations cannot make."
kind = "behavior"
case = "../../../cases/transforms/compositions/grad_vjp_g_zero.cml"
args = ["${case}", "${backend}"]
backends = ["nvm", "fvm"]
backends_agree = ["exit_code", "stdout_normalized"]
expect_exit = 0
verify_script = """
({ input, assert }) => {
const got = input.normalized.stdout.trim().split('\n').map((s) => Number(s.trim()))
const want = [0, 0, 0, 0]
...
"""
```

该条目**没有 `known_fail`、没有 `known_fail_owner`、没有 `known_fail_ends_when`**（同文件里
`compositions.vmap_grad_f:49`、`jvp_vjp_f:73`、`nested_grad_min:149`、`nested_grad_through_a_binding:165`、
`hessian_of_a_quadratic:181` 六条都有，逐条对照读的）。

用例 `test/cases/transforms/compositions/grad_vjp_g_zero.cml` 里**产生形状的那几句**：

```camel
func g(v: f32[4]) => f32 {                       // :31-33
    return v[0] * v[0] + v[1] * v[1] + v[2] * v[2] + v[3] * v[3]
}

func main() sync {
    let vs: f32[4] = [1.0, 2.0, 3.0, 4.0]
    let f = func <w: f32[4]>() => f32 {           // :39-41  ← 形状在这里
        sum(vjp(g)(w).1(1.0).0)                   // :40    ← 报错点（列 16）
    }
    let zero = grad(f)<vs>()                      // :42
    println(zero[0]) ... println(zero[3])         // :43-46
}
```

也就是说：被求导的函数里**先把 `vjp(g)(w)` 交回的 pullback 从二元组里读出来（`.1`）再调用它**
（`(1.0)`），这一次调用是形状的全部。用例自己的头注释（`:19-24` 原文）：

> The numbers below are the page's, and the reading this program would reach is not them: with the
> cotangent at 1, the body sums `2w`, whose gradient against `w` is 2 per entry. The zeros belong
> to a second derivative, which needs a second `grad` this composition does not write. The
> expectation is left as the page has it -- a wrong number is a defect to be read, not a number to
> be adjusted -- and the entry is marked `known_fail` on the refusal the composition meets, so the
> day it runs the zeros are what it is held to.

## ② 实际是什么（单跑它所在的 plan 的原文）

命令（run id `pwsh-afa1d7d1700d45f4`）：

```
pwsh -NoProfile -File internal\tools\camel-remote.ps1 -Path D:\Projects\Camel-wt\jgir-accesses -Plan test/plans/feat/transforms/compositions.plan.toml -Tier fast -Jobs 1 -NoGpuWatch -NoBuild
```

`[SUMMARY]` 原文：

```
[SUMMARY] total: 26, pass: 6, fail: 4, known failures: 16
```

两条红的行（`.nvm` / `.fvm` 各一条，另两条红是 `compositions.grad_vmap_f.nvm` / `.fvm`）：

```
[FAIL] compositions.grad_vjp_g_zero.nvm                     214.55 ms
[FAIL] compositions.grad_vjp_g_zero.fvm                     217.47 ms
```

捕获的 `stderr.txt` 原文（nvm 那侧；fvm 逐字相同）：

```
(grad_vjp_g_zero)/home/zjwei/camel-work/jgir-accesses/test/cases/transforms/compositions/grad_vjp_g_zero.cml:40:16: [Error]: An error has occurred: autodiff: cannot differentiate through this call of a function value: which function it calls is not evident where it is called: the function is the result of a call of 'vjp::vjp<(v: f32[4]) => f32 pure>', and what that returns is not a function that is named or built in it. A call of a function value is differentiated when the function is named, or built by a lambda, in the function being differentiated or in a function it calls, and gets from there to the call by being bound, captured, passed as an argument or returned. [the function value is chosen here at 40:13] The runtime has no diagnostic of its own for this fault: every fault falls back to this code, so the message is all there is. (name=RuntimeDiag::RuntimeError, code=0x04000000)
```

`stdout.txt` **空**（0 字节）；`meta.json` 的 `exit_code` = **1**（两侧同），`failures` 原文含
`"expected exit 0, got exit 1"` 与 `"verification output: Error: expected 4 values, got [0]"`。

**所以它是拒绝，不是错数**：程序没走到打印，一行输出都没有。

## ③ 设计原则怎么说（引原文 + 所在符号）

`docs/design-principles.cn.md` 里与"梯度为零 / 退化形状 / 拒绝"直接相关的三条，原文：

- **§9.9 自动微分，第 1 条**（该节第一条，符号：`### 9.9 自动微分` 之后第一条）：

  > **自动微分是建立在遍机制之上的库，不是语言核心。** 它作用于交给它的图，不要求流水线里先有
  > `std::macro`；遇到它处理不了的结构（例如尚未展开的编译期构造）时，在那个位置带诊断拒绝。
  > 这些是库的前提条件，不是语言核心的约束。

- **§9.9，`数组的切向量是"元素的切向量组成的数组"` 那一条**：

  > …任何依赖被求导参数、却没有梯度通道的**连续**值，都不得悄悄丢掉梯度，一律带位置拒绝。
  > **离散的值**（整数、布尔）对参数的导数按定义为零：由参数算出的整数或布尔再转回浮点，
  > 梯度为零而不是拒绝（与 JAX 相同）。

- **§9.9，`缺规则必须拒绝` 那一条**：

  > 对一个运算，要么给出正确的导数，要么在编译期拒绝并点名这个运算；跑通却给出错值不允许。
  > …每个不能求导的调用各报一条诊断，位置就在那个调用上，函数值是在哪里选出来的作为关联位置
  > 附上；`std::macro` 在编译期展开 `grad` 时收集全部拒绝，运行期才建导数图时在第一处停下。

**原则没有逐字覆盖这条退化形状**：`docs/design-principles.cn.md` 通篇没有"`grad(vjp(g))` 必须全零"
或"vjp 的二阶/空森林"的段落（全文 grep `森林` 0 命中、`梯度为零` 只在上面第二条里出现，且说的是
**离散值**）。这条形状的两处原文在**机制文档**里：

- 数值期望的出处 `docs/design/program-transforms/m6-combination-numbers.cn.md:72`（§2.4 末）：

  > 附带一条一眼判死的：`grad(vjp(g))(M, v)` 必须是**全 0**（`vjp` 对 `M` 线性，二阶导为 0）。
  > 这条抓的是"把 `vjp` 的余切又当成变量求了一次导"。

- 为什么今天做不到 `docs/design/program-transforms/nested-transforms.cn.md:17`（§1，设计稿）：

  > **外层看不懂内层**：导数函数的图里没有"导数怎么算"，只有"调用时先造一个函数、再调用它"。
  > 外层变换遇到的是运行时才算出来的函数，问不出调用的是谁，只能拒绝
  > （`test/cases/modules/autodiff/second_order_refused_vjp.cml` 钉的就是这句）。

  同页 `:101`（"附录 A.2 的运行时分派"做不做）：`负责人 2026-11-18 批准第 2 节开工、附录 A.2 暂不做`。

**这条拒绝是树里钉过的**：`test/cases/modules/autodiff/second_order_refused_vjp.cml` 的头注释（`:1-40`）
把同一句话写成"钉的是拒绝，不是数字"，并写明"Reading the pullback out of the pair and calling that
stops at the second half of the same wall"；plan 里 `feat/modules/autodiff.plan.toml:456` 与 `:473`
两条 entry 各钉一种措辞。本用例做的正是"把 pullback 从二元组里读出来再调用"。

## ④ 判定与支持它的读数

**判定：记录红**（期望写错 + `known_fail` 漏标）。**不是树红**，也**不是"原则未覆盖归决策者"**——
拒绝本身有设计原文与已钉的 entry，而记录的不一致是两侧原文直接比出来的。

支持它的三条读数（宿主 `out/latest`，探针 `D:\Temp\rq2\zv_probe.cml`、宿主 `/tmp/zv_probe.cml`，
**不在树里**；nvm 与 fvm 逐字相同）：

| 读数 | 命令 | 输出 |
| --- | --- | --- |
| `grad(g)` 在该点（页面 §2.4 的一阶数） | `camel /tmp/zv_probe.cml std::nvm` | `2.0\|4.0\|6.0\|8.0` |
| `vjp(g)(vs).1(1.0).0`（pullback 在余切 1 处，一阶） | 同上 | `2.0\|4.0\|6.0\|8.0` |
| 用例那个**一阶**组合的等价体 `grad(w ↦ 2*sum(w))` | 同上 | `2.0\|2.0\|2.0\|2.0` |

第三行就是用例头注释说的 "the reading this program would reach … 2 per entry"：**零不是这个程序的数**。
第一行说明一阶自动微分与页面一致（2,4,6,8），所以"树在数字上没坏"这一半也是量过的。

**记录不一致的两侧原文**（这就是"记录红"的直接证据）：

- 用例 `:22-24`："… and the entry is marked `known_fail` on the refusal the composition meets, so the
  day it runs the zeros are what it is held to."
- plan `:97-114`：**没有 `known_fail`**（同文件六条别的 entry 有；逐条对照见 ①）。

**要有读数才算数的缺口**：本页没量"二阶组合 `grad(vjp(g))` 写成程序会得到什么"——那正是
`nested-transforms` 里"暂不做"的 A.2 面；本页只量了它**今天被拒绝**（②）。

## ⑤ 记录已改对（`dac8e13838`，只改 plan 那一条 entry）

**`known_fail` 是记录该拒绝已被别处钉住，不是把红藏起来**——同一句拒绝另有两条 entry 在钉：
`test/plans/feat/modules/autodiff.plan.toml:456`（`second_order_refused_vjp`）与 `:473`
（`second_order_refused_vjp_func`）。本 entry 的 mark 也照这个形状：`known_fail = ["nvm", "fvm"]`、
`known_fail_msg = "is not a function that is named or built in it"`（**今天**实际打印的那半句）、
`known_fail_ends_when = { prints = "the function is read from a tuple, a struct or an array" }`
（用例头 `:33-34` 点名的**同一面墙的另一半**）。

改法：`kind` 从 `behavior` 改成 `negative`，`expect_exit` 从 `0` 改成 `1`，`verify_script`（那四行
`[0, 0, 0, 0]`）**整段去掉**——不是改成 `2/2/2/2`：这程序今天**被拒绝**，它的读数不是数，是诊断。
`backends` 与后端一致性没动。`expect_output_contains` 写的是拒绝前半句 + 那另一半墙的句子。

**读数（同一 plan，改前 / 改后）**：

```
改前： [SUMMARY] total: 26, pass: 6, fail: 4, known failures: 16
改后： [SUMMARY] total: 26, pass: 6, fail: 2, known failures: 18
```

改后的两条行：`[XFAIL] compositions.grad_vjp_g_zero.nvm` / `.fvm`（`[INFO] known_fail_owner (hold/vjpgrad)`），
`[KNOWN]` 行原文：`compositions/compositions.grad_vjp_g_zero.nvm: prints "the function is read from a tuple, a struct or an array"`（fvm 同）。

**钉住那个拒绝的两条 entry 的状态**（`feat/modules/autodiff.plan.toml` 整层，`-Tier fast`）：

```
[SUMMARY] total: 294, pass: 293, fail: 0, known failures: 1
[XFAIL] second_order_refused_vjp                            234.79 ms
[PASS] second_order_refused_vjp_func                        215.41 ms
[KNOWN] modules.autodiff/second_order_refused_vjp: prints "which function it calls is not evident where it is called: the function is computed at run time"
```

`second_order_refused_vjp_func`（钉今天那半句的）**PASS**；`second_order_refused_vjp` 是 **XFAIL**——
那是它本来的状态（`:465` 的 mark 在我这轮之前就在，我没动那个文件），不是这轮改出来的红。

## 边界与 provenance

- ①–④ 是只读（`src/`、用例、plan 一字未改；探针在 `D:\Temp\rq2` 与宿主 `/tmp`，不在树里）。
  ⑤ 起按授权只改 `test/plans/feat/transforms/compositions.plan.toml` **那一条 entry**（提交
  `dac8e13838`，`git show --stat`：**1 file changed, 11 insertions(+), 11 deletions(-)**）；`src/` 与用例仍未改。
- 树状态：`git status --porcelain=v1 -uall` = 0 行（提交本页前），提交后仍 0 行。
- 读数命令：见 ②（plan）与 ④（探针）；结果目录
  `test/results/log/20261129_104012_39452_2ajz/fail/compositions/`（宿主）。
- 判定用到的对照：`feat/modules/autodiff.plan.toml:456`、`:473`（已钉的拒绝）、
  `docs/design/program-transforms/m6-combination-numbers.cn.md:72`、
  `docs/design/program-transforms/nested-transforms.cn.md:17`、`:101`。