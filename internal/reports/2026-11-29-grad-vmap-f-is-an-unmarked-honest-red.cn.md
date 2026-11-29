# `compositions.grad_vmap_f` 是一条没标记的诚实红，不是缺陷

- 状态：**调查件**。`lead` 派工（2026-11-29），要求三选一：㈠能修 / ㈡该拒但署名不够 / ㈢用例过期。
  结论：**三条都不选**——㈠不成立（有对照探针），㈢不成立，㈡的前提对但缺的不是句子而是**标记**；
  裁决为**保持照实红、不恢复标记**，另一堵墙（`jvp` 对 `array:sum_f`）另开卡。
- 读数：`compositions.plan.toml` 全跑 **`total 26, pass 6, fail 2, known failures 18`**，两条红是
  `grad_vmap_f.nvm` / `.fvm`，同一位置 `grad_vmap_f.cml:24:20`，同一条话。
- 一句话判词：**这条红不是缺陷，是标记缺口；修它的路在 `transforms: jvp` 的 `array:sum_f` 规则，
  不在 `grad_vmap_f` 本身。**

## 1 读数与那句话

`tip b3418eaef9`（`dirty: 0`，`[TREE] clean: 0 before, 0 after`）：

```
[FAIL] compositions.grad_vmap_f.nvm        124.83 ms
[FAIL] compositions.grad_vmap_f.fvm        111.10 ms
[SUMMARY] total: 26, pass: 6, fail: 2, known failures: 18
```

两条后端逐字相同：

```
grad_vmap_f.cml:24:20: [Error]: An error has occurred: autodiff: cannot differentiate through
this call of a function value: which function it calls is not evident where it is called:
the function is computed at run time
```

runner 显示时会截断这条 stderr（`... where it is called: which function it calls i...`），所以整句
是用一个**探针**钉住的：`expect_exit = 1` + `expect_stderr_contains` 两段（整句 + `24:20`），
`[PASS] probe.grad_vmap_f_refusal_words.nvm` / `.fvm`。**绿即逐字**。探针两个文件跑完即删，未进任何提交。

## 2 拒绝点：引擎不读 provenance

`24:20` 是 `sum(vmap(sq)(batch))` 里的 `vmap(sq)(batch)`——**对"函数值调用的结果"再调用**。

判定在 `src/stdlib/autodiff/pullback.cpp#Backward::refusalReason`（`:4100`）：句首是
`"cannot differentiate through this call of a function value: "`（`:4105-4106`），尾句由
`whyNotEvident`（`:4133`）回答；`vmap(sq)` 是算子节点（`GCNodeKind::Oper`），Oper 分支**故意只
`break`**，注释写清了原因（`:4176-4187`）：

> Which operator computed a function value is *provenance*, and a verdict read off provenance is a
> verdict about where the value came from rather than about what it is … the engine does not learn to
> read provenance -- the library's `grad` covers those shapes.

于是落到 `:4204` 的 `"the function is computed at run time"`。**这条话不是猜的、也不是残缺的**：
它说了哪个调用、为何不可解析、以及为什么（运行时才算出来）。

## 3 三选一：逐条

**㈠ 能修？不成立——而且不是"补一条信息"的量。** 我做了对照探针：同一程序只把
`import { grad } from autodiff` 换成 `from vjp`（设计页 `docs/design/program-transforms/m6-combination-numbers.cn.md`
第 2 节说这些数是**库层** `grad`/`vmap`/`jvp`/`vjp` 能跑之前就先钉的，`lib` 层 `grad` 是
`src/stdlib/vjp.cml#grad`，`transpose . split . jvp` 的组合，`:184-192`）。结果它**更早**就拒：

```
READING_REFUSAL {"transform":"jvp","function":"over_batch__first_with_as_param","cause":"rule","uri":"array:sum_f"}
20:12: [Error]: ... transforms: jvp has no forward rule for `array:sum_f`
```

⇒ 两条路由各有一堵墙：引擎一侧是"调用函数值没有规则"，库层一侧是"`jvp` 没有 `array:sum_f` 的
规则"。**没有一条能打出 2、4、6。**"把函数值调用点可解析到具体函数"只松开一半，还得同时给
`array:sum_f` 一条 `jvp` 规则——那是加规则，不是补信息。

**㈢ 用例过期？不成立。** 它 typecheck、一路跑到 autodiff 阶段才被拒；`=>` 形式合法；期望的三数
2.000 / 4.000 / 6.000 与设计页 `m6-combination-numbers.cn.md` §2.1 的表格逐位一致。

**㈡ 该拒但署名不够？"该拒"对，"署名不够"不对。** 见 §2：话已经指名道姓。再往下指名 `vmap`
就是读 provenance，而引擎注释明确说不读——"a sentence such as 'the function is the result of
`transforms:split`' would name a transform this engine knows nothing else about"。

**真正缺的不是句子，是标记。** 见 §4。

## 4 三件原文

### 4.1 它 2026-11-04 起就带着标记（原样）

`git show 9c2652ef02^:test/plans/feat/transforms/compositions.plan.toml`，第 33-37 行：

```toml
known_fail = ["nvm", "fvm"]
known_fail_owner = "unowned (`lane-transforms` wrote this mark and is gone)"
known_fail_reason = "the pullback pass has no rule for a call of a function value: `modules/autodiff/pullback.cpp` refuses with `cannot differentiate through this call of a function value`, so `grad(vmap(f))` cannot be built"
known_fail_msg = "cannot differentiate through this call of a function value"
known_fail_ends_when = "when the pullback pass gets a rule for a call of a function value, this entry prints `2`, `4` and `6`, one number per line at `x = [1, 2, 3]`, and exits 0 -- those three are what its `verify_script` compares against `[2, 4, 6]`, the gradient of `sum_j x_j*x_j`; a refusal of any other shape in their place does not end the mark"
```

`known_fail_msg` 那 6 个词，就是今天 §1 那句话的开头；`known_fail_ends_when` 也把**结束条件**
写死了（"pullback 拿到函数值调用的规则" ⇒ 打出 2、4、6）。注意 `known_fail_reason` 里的路径
`modules/autodiff/pullback.cpp` **今天不存在**（文件在 `src/stdlib/autodiff/pullback.cpp`）——标记本身
也带着一处腐坏，见 §6。

### 4.2 `9c2652ef02`（2026-11-24）删它的裁定（原样）

提交标题：**"test: 12 条没人认领的 known_fail 逐条处理：6 条换角色主人，6 条删掉照实报红"**。
裁定句：

> 裁定：`known_fail_owner` 里写车道名或 `unowned` 的，还有人负责就写真车道名或红表编号，没人负责
> 就删掉标记让它照实报红。**按今天那次读数逐条决定，不按文件名猜**。

删掉的 6 条里包括它，理由那一行是：

> `compositions.grad_vmap_f`、`compositions.grad_vjp_g_zero`（这四条今天已经是红，标记什么也没豁免，
> 只留着一句没人守的说法）

原主人那句也如上一节所引：`unowned (`lane-transforms` wrote this mark and is gone)`——**"没了的车道"
不是一个主人**，所以选择是照实报红，不是换主人。

### 4.3 同族的对照：`compositions.vmap_grad_f` 至今仍带标记

同一笔提交对同族那条的处理正好相反——**给了它一个角色主人**（"哪个部件改了就结束这条标记"）：

> `compositions.vmap_grad_f`（`vmap` 对常量的法则，`modules/transforms/vmap.cpp#liftConstant`）

今天它在 `test/plans/feat/transforms/compositions.plan.toml:49-71`，标记仍在、仍被跳过：

```toml
known_fail = ["nvm", "fvm"]
known_fail_owner = "the batch pass's law for a constant (`modules/transforms/vmap.cpp#liftConstant`)"
known_fail_reason = "the batch pass has no law for a constant: `modules/transforms/vmap.cpp#liftConstant` refuses with `vmap has no rule for a constant`, so `vmap(grad(f))` cannot be built"
```

**这一对照就是"缺口"的证据**：同一份 plan、同一族组合、同一类墙；一条有角色主人所以保留豁免，
另一条主人没了所以照实报红。26 条里 18 条 known、6 条 pass、**唯一没标记的实体红就是这一对**。

## 5 判词

**这条红不是缺陷，是标记缺口；修它的路在 (c)，不在 `grad_vmap_f` 本身。**

- 说它不是缺陷：拒绝是设计内的（§2），用例没过期（§3），数字没错（§3）；它红是因为**没人负责**，
  不是因为实现坏了。
- 说它有价值：一条没标记的红是**永久的读数**——它证明"引擎不读函数值来源"这件事今天仍然成立，
  而一条绿只会把这件事藏起来。恢复标记会把"待修"变成"已接受"（`lead` 的裁决理由），
  所以**保持照实红**。
- 说修的路在别处：要它变绿有两条，都要加规则——(c) 给 `transforms: jvp` 补 `array:sum_f` 的规则
  （库层，`READING_REFUSAL` 那一行就是它的第一堵墙，比 `grad_vmap_f` 这条更本质）；或引擎侧给
  pullback 一条"函数值调用"的规则（`known_fail_ends_when` 原来写的正是这条）。
  **两者都不是 `grad_vmap_f` 这个用例能自己解决的。**

## 6 材料

| 东西 | 在哪 |
|---|---|
| 用例 | `test/cases/transforms/compositions/grad_vmap_f.cml`（`:24` 是 `sum(vmap(sq)(batch))`） |
| 条目 | `test/plans/feat/transforms/compositions.plan.toml:30-47`；同族 `:49-71` |
| 拒绝句 | `src/stdlib/autodiff/pullback.cpp#Backward::refusalReason`（`:4100`）、`#Backward::whyNotEvident`（`:4133`） |
| 不读 provenance 的理由 | 同文件 `:4176-4187` 的注释 |
| 库层 `grad` | `src/stdlib/vjp.cml#grad`（`:184-192`） |
| 设计页 | `docs/design/program-transforms/m6-combination-numbers.cn.md` §2.1 |
| 删标记的提交 | `9c2652ef02`（2026-11-24 18:44:05） |
| 读数日志 | `D:\Temp\r11-grad-vmap-f-final2.txt`（26/6/2/18，`dirty: 0`）、`D:\Temp\r11-probe-library-grad.txt`（库层对照） |

一处要记的腐坏：被删的 `known_fail_reason` 引的是 `modules/autodiff/pullback.cpp`，那个位置今天
没有文件（它在 `src/stdlib/autodiff/pullback.cpp`）。标记删掉了，所以没人会再撞；但同形的旧引仍可能
留在别的 plan 里，下次扫 `internal/` 之外的路径时可以一起看。