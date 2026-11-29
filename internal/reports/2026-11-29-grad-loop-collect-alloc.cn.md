# 缺陷：append 型 loop state 每轮分配一次（`loops.grad_loop_collect`）

**类型**：缺功能（不是数值算错）。**状态**：只做读数与判据，未改代码、未改用例。

## 程序（`test/cases/loops/grad_loop_collect.cml` 的那四行）

```camel
println(sum_losses<2.0>(4))                       // 6.0
println(grad(sum_losses)<2.0>(4))                 // 3.0
let before = std::mem::blocks()
let value = sum_losses<2.0>(1000)                 // 1998.0
let after = std::mem::blocks()
println(value)
println(after.allocs - before.allocs)             // 期望 1
```

## 跑法

```
args = ["${case}", "std::macro"]
expect_stdout_exact = "6.0\n3.0\n1998.0\n1\n"
```

## 读数

- 期望（17 字符）：`"6.0\n3.0\n1998.0\n1\n"`
- 实得（20 字符）：`"6.0\n3.0\n1998.0\n1000\n"`
- **差在第 4 行的分配数：`1` vs `1000`**。前三个输出 `6.0` / `3.0` / `1998.0` **逐字一致**（1000 轮那次求值也一致）。

## 判据

**不是算错数值，是"集合输出只花常数个 block"没实现——`1000` 说明每轮一次分配。**

用例自己的注释就是这条判据（`grad_loop_collect.cml:5-7`）：

> `the collection costs a constant number of blocks, not one copy per round (`std::mem::blocks()`, 10.5).`

## 落点未定：先量，别猜

修在哪一层（**append 型 loop state 的块分配** vs **`blocks()` 的度量**）需要先量。
只读探针已做（探针文件跑完即删、**不进树**），同一程序把轮数从 1000 改成 10 / 2：

| 轮数 | 第 4 行输出（分配数） | 完整 stdout |
|---|---|---|
| 1000 | **1000** | `6.0\n3.0\n1998.0\n1000\n`（本轮整层读，`26959749c4`） |
| 10 | **10** | `6.0\n3.0\n18.0\n10\n` |
| 2 | **2** | `6.0\n3.0\n2.0\n2\n` |

⇒ 分配数 **随轮数线性**（2 / 10 / 1000），不是常数 ⇒ 落点在**每轮一次分配**这一侧，
不在 `blocks()` 的度量侧（度量如实反映了实际分配）。**修哪一层仍归决策者派活**。

## 与 `Loop` 交出头携带状态**不同根**（只交叉引用，不并列）

分配数属于 `std::mem::blocks()` 的**度量面**，不是**差分数值面**；
`lane-ssa-residue` 那张卡讲的是 `Loop` 交出头携带的状态、`lb` 打 `-1` 的数值问题。
**若某轮的数值差也出现在同一条 append 型 state 上，再看是否同一机制。**

## 边界

**不改 `test/cases/loops/grad_loop_collect.cml`，也不改 plan 的期望**——用例该不该改归决策者。
本卡只给读数与判据。