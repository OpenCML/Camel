# 2026-12-01 不收窄的臂写会破导出：`-d` 那辆车为什么不进队列

本页记一件**判据型**的事：队列里那辆 `lane/ssa-branch-carry-tuple-d`（下称 `-d`）换底到当尖之后，
把一条当尖上本来是绿的用例弄红了。这条红不是期望写错，是**实现退化的实证**。它决定了 `-d`
不进队列，也顺带把「臂写要不要收窄」这个问题从"可以商量"变成了"用例要求"。

## 一、两组读数并排（同一份计划、同一后端集合）

两条读数用的是**同一份** `test/plans/feat/modules/onnx.plan.toml`、**同一** `-Backends nvm,fvm,jit,prl`、
同一 fast 层、`jobs 4`。区别只有树。

| 树 | sha | `[SUMMARY]` |
|---|---|---|
| 当尖（`origin/integration`） | `7437bc1610` | `total: 123, pass: 123, fail: 0` |
| 本枝 `-d` 换底后 | `5222ae945f` | `total: 123, pass: 122, fail: 1` |

⇒ 当尖绿、本枝红。这一格的红**不是**基线红：`2026-12-01-promotion-105` 的红表只有
`transforms / transpose_loop_escape.two_values_of_two_kinds.nvm` 一行，`export_var_append` 不在里面。

## 二、失败原文

```
export_var_append.cml:13:26: [Error]: An error value reached the exit of 'main' without being
handled: ExportUnsupported: this exporter does not yet lower a collecti…
```

用例本身（`test/cases/modules/onnx/export_var_append.cml`）要的是一个**特定**的结果：一个用
`acc = acc->append<v>` 增长数组变量的函数，`export_model` 应当在 append 那一处**拒绝**并指名它
（`ExportUnsupported` 作为 `export_model` 调用的错误值，没人接住，于是退出码把它报成 append 处的
未处理错误）。在当尖上，这条正好这样发生；在本枝上，错误原样漏到了 `main` 的出口。

## 三、机制：无条件写臂的 `output/value/type` ⇒ 导出路径上的错误值没人收窄

`-d` 这一枝做的事，是**退回不收窄**的写法：一个臂结束之后，臂的结果**无条件**写进
`output/value/type`（`src/compile/src/gir/builder_control.cpp`，`buildBranch` 里那七行）。它的本意是
让"臂写了、JOIN 有一个值槽"这件事最简单地对上——不必判断"这次写到底在不在臂外"。

代价落在导出路径上：导出器在 append 那一处产出的**错误值**，本来应当在那一段被拦下、变成
`export_model` 的返回值；臂的 `output/value/type` 无条件接收之后，这个错误值被当成一个普通值往下带，
一直带到 `main` 的出口，于是报成"一个错误值到达出口而没人处理"。

一句话：**`-d` 的无条件写，把本该就地收窄的错误值放行了。**

## 四、判词：收窄不是可选，是这条用例要求的东西

`export_var_append` 这条用例与设计原则 11.3（就地 `:op/assn_owned`）是**相互印证**的一格：

- 语言侧要求：`acc = acc->append<v>` 是就地增长，导出器不支持这种形状时应当在**它发生的地方**拒绝；
- 用例侧要求：那个拒绝必须以 `ExportUnsupported` 的形态出现在 append 那一处，而不是漏到出口。

`-d` 的写法让第二条不成立 ⇒ **"收窄"不是一件可以做也可以不做的优化，而是这条用例直接要求的行为**。
所以这一格**不能靠改期望让它绿**：把 `export_var_append` 的期望改成"错误漏到出口"，等于承认导出器
在错误的层次上失败，而这正是设计原则不许的那种"改语义让测试通过"。

## 五、退场方式：被取代，不是因为落后

按铁律 25 记：`-d` 退场的理由是**被取代**——它要交付的形状（臂写不收窄）已被 `export_var_append`
判为不可接受，不是因为它落后当尖。它换来的能力是零：收窄这件事在另一条枝
（`lane/ssa-loop-carried`，那个 `writesInAnArm` / `LoopInArm` 的答案）里已经按名拒绝，而 `-d` 想省的
正是那个判断。

于是队列里只留 `lane/ssa-loop-carried`；`-d` 的树保持 `5222ae945f` 原样，不取读数、不进队列。