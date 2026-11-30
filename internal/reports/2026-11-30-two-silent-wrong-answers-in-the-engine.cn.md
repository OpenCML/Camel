# 两处静默错数：反向在本该读到参数与规则的地方答了别的数

- 日期：2026-11-30
- 范围：`src/stdlib/transforms/`（反向求导）、`test/cases/modules/autodiff/`（本页只钉读数，不改任何实现或用例）
- 结论一句话：**两处都是"exit 0 + 数字错"** —— 一处是分支的一臂把被求导参数原样交出时反向把该臂的切线读成"类型的零"，另一处是顶层把带 `#vjp(rule)` 的函数按体求导、从不读规则；两处的数都长得像正常结果，只有数值本身说错了。
- 判定状态：**只取证**。两处已由 `dm/autodiff-a7-next` 的修复与它的已知差覆盖（见 §4），**本页不主张修法**，也不登记计划条目。

## 1 读数

尖 `origin/integration = c7c40e7eac`，宿主二进制 `out/latest/bin/camel`，跑的就是 §2、§3 两段代码。

```
=== branch_arm_hands_the_parameter_back
[0.0, 0.0]          ← 应为 [2.0, 4.0]
0                   ← main 的返回值，程序正常结束
exit=0
=== vjp_rule_is_not_read_at_the_top_level
4.0                 ← 应为 3.0
0
exit=0
```

两条都**不报错、不诊断、退出 0**。这正是"静默"的含义：没有任何一层拒绝，只是反向算的不是本页要它算的东西。

## 2 第一处：分支的一臂把参数原样交出，梯度答 0

### 2.1 用例

```camel
/**
 * A branch arm that hands the differentiated parameter back as it came: the engine's gradient is
 * the zero of the type instead of the identity's contribution.
 *
 * `squared` is `sum(t*t)` where `t` is the branch's join. At `w = [1, 2]` the condition takes the
 * arm that yields `w` itself, so `t = w` and the answer must be `2 * w = [2.0, 4.0]`. The engine
 * answers `[0.0, 0.0]`: the arm that yields the input carries no tangent, and the join of the arms'
 * tangents is read as the zero of the type instead of the arm's own.
 *
 * The forward tangent does not miss it -- `jvp` on the same function, and the central difference,
 * both give `2 * w . v` -- so the reading is the reverse mode's alone, and it is silent: the number
 * is well formed and the program exits 0.
 */
import { grad } from autodiff
import { reshape, sum } from tensor

with <w: float[...]>
func squared() => float {
    let t = if w[0] > 0.0 then w else reshape<[2]>([3.0, 4.0])
    return float(sum(t * t))
}

func main() => int sync {
    println(grad(squared)<[1.0, 2.0]>())
    return 0
}
```

### 2.2 为什么这个数只能这么读

`w = [1, 2]` 时 `w[0] = 1 > 0`，条件取"交出 `w` 本身"那一臂，于是 `t = w`、`sum(t*t) = w·w`，对 `w` 的梯度就是 `2w = [2.0, 4.0]`。这一臂的值**就是被求导的参数**，所以它的切线是恒等而不是零 —— 这正是错的那一步：引擎把该臂的切线当成"不依赖输入"的零，再经 join 汇出去。

同一处的**正向**切线没有这个问题（`jvp` 与中心差分都给 `2w·v`），所以这条读数只属于反向模式，靠正向或数值差分看书是看不出来的。

## 3 第二处：顶层把带 `#vjp(rule)` 的函数按体求导

### 3.1 用例

```camel
/**
 * A function that declares `#vjp(rule)`, asked for as the object of differentiation itself: the
 * engine differentiates its body and never reads the rule.
 *
 * `square` declares a rule that is deliberately not its body's derivative -- `3 * dy` against
 * `2 * x * dy` -- so which one answered is on the number. At `x = 2` with the cotangent `1` the
 * rule gives `3.0` and the body gives `4.0`; the engine prints `4.0`. Design principles 9.9 makes
 * `#vjp(rule)` the function's own reverse wherever it is differentiated, so the top level must use
 * it too -- or refuse by name, which is the alternative the page recording this wall names.
 *
 * The reading is silent: the number is well formed, the program exits 0, and only the value says
 * which derivative answered.
 */
import { grad } from autodiff
import { vjp } from prelude

func square_rule(x: float, dy: float) => float {
    return 3.0 * dy
}

#vjp(square_rule)
with <x: float>
func square() => float {
    return x * x
}

func main() => int sync {
    println(grad(square)<2.0>())
    return 0
}
```

### 3.2 为什么这个数只能这么读

规则 `square_rule` 被故意写成**不是体导数**的形状：`3 * dy` 对 `2 * x * dy`。所以在 `x = 2`、余切 `1` 处，"读到规则"给 `3.0`，"读到体"给 `4.0` —— **数字本身就是答案的出处**。设计原则 9.9 说 `#vjp(rule)` 就是这个函数自己的反向，无论在哪里被求导；顶层求导也必须用它（做不到就按名字拒绝，这也是那条墙的记录页写下的两条出路之一）。

这条同样静默：`4.0` 是一个完全正常的梯度值，程序 exit 0，除了数值没有任何一层提示"规则被跳过了"。

## 4 归属：两处都已有主（`dm/autodiff-a7-next`）

- 第二处：`682da2b793`「jvp: a function that declares #vjp(rule) is differentiated by its rule wherever it is asked for」改 `src/stdlib/transforms/jvp.cpp`，并自带 `test/cases/modules/autodiff/vjp_rule_top_level_with.cml`（同一形状：引擎 `4.0`、库 `3.0`）与 `library_vjp_rule_top_level_with.cml`（库这扇门读规则）。
- 第一处：同枝的 `test/cases/modules/autodiff/library_forward_branch_join.cml` 把这条写成已知差 —— 原文：「the engine's gradient is zero for a branch that hands the parameter itself on」，并注明那一行只打印 `engine`、不要求与 `fwd`/`num` 相配。

⇒ **本页只钉读数，不主张修法**；修法归那条枝。

## 5 给未来的人

这两条若要登记成计划条目，`known_fail_owner` 填 **`the autodiff car (dm/autodiff-a7-next)`**，不要填 `unassigned` / `tbd` / `nobody` / `待定` 这类占位词（`docs/test-plans.md` 的 `known_fail_owner` 一节：占位词在加载期被拒）。

## 6 复现

```powershell
# 把 §2.1 / §3.1 的代码各存成一个 .cml，按原样跑即可（不需要任何环境变量）：
out/latest/bin/camel branch_arm_hands_the_parameter_back.cml   # 印 [0.0, 0.0]，exit 0
out/latest/bin/camel vjp_rule_is_not_read_at_the_top_level.cml # 印 4.0，exit 0
```

## 7 边界

- 没有登记任何计划条目，没有 `known_fail` 标记（`known_fail_owner` 是必填且不许占位词，而这两处的主是那条枝）。
- 没有改 `src/stdlib/transforms/`、没有改 `test/cases/modules/autodiff/` 里已有用例。
- 没有新增 `.cml` 进树：新增用例会动 `test/plans/feat/parse/golden/ast_hashes.txt` 与 `test/selection/coverage-table.json` 两个生成物，为一条已有主的缺陷付这份成本不值。
- 探针只落在宿主 `/tmp/kfprobe/`，不在仓库里。