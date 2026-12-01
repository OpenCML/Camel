# `prl` 的 `call` 档：判据线要不要保留？

## 问句

计划页第 `一` 节序 4 的判据是"三档在 `-t 8` 下都不低于纯算术档的一半"。`mod`、`if`、`monte_carlo` 三档已达标（4.64× / 5.01× / 4.70×，判据线 2.32×），**`call` 档只有 0.55×（为 `mod` 的 11.9%）**，而它的根**不在**计数、预留或线程局部 —— 在"被调图带循环就不能被 host 成 bytecode"。请定：**判据线按实状改写（`call` 档结案、冻结后修），还是这一项也要在 12-03 18:00 前达标？**

## 让它是问句的读数

同一台机器、同一棵树（`91a9e315ed` 上的 `333096c058`），3 次中位，`std::prl`，`-t 1` / `-t 8`：

| 程序 | t1 | t8 | 加速比 | 对判据线 2.32× |
|---|---|---|---|---|
| `mod`（纯算术） | 0.177 s | 0.038 s | 4.64× | —（线本身） |
| `if`（每轮一支） | 0.615 s | 0.123 s | 5.01× | 达标 |
| `monte_carlo`（真用例） | 0.369 s | 0.079 s | 4.70× | 达标 |
| `mc_pi` | 0.208 s | 0.053 s | 3.91× | 达标 |
| **`call`（每轮一次调用）** | 0.140 s | 0.253 s | **0.55×** | **不达标（11.9%）** |

两个对照读数把根因钉死（同一批、同 320000 次调用）：

1. **把分叉 offer 整个拿掉**（`takeCallForFork` 在 `workers<=1` 检查后直接 `return nullptr`，临时改动、已回滚）：`call` 仍 `-t 1 0.106 / -t 2 0.167 / -t 8 0.275 s` = **0.39×**。连一次 `forksInFlight_` 的 RMW 都不做（原设计每次调用 2 次、共 64 万次）也不达标 ⇒ **限位不在分叉预留**，分片无收益。
2. **同样 320000 次调用、只把被调图换成不带循环的**（`one(x) = x + 1`）：`-t 1 0.045 → -t 8 0.016 s` = **2.79×**，过线；原 `one`（1 轮循环）是 `0.119 → 0.129 s` = 0.92×。唯一差别是被调图带不带循环。

`diag=true` 判词原文：

```
call:       [taskflow] graph 'one' is evaluated node by node: it has a loop
            [taskflow] graph '__g_63__' stays on the scheduler: it calls a graph that is not serial
callserial: [taskflow] graph 'one' is serial: runs as bytecode
            [taskflow] graph 'body' is one sequential run: runs as bytecode (it has a loop and nothing to fork)
```

⇒ 限位 = **"被调图带循环 ⇒ 不能被 host 成 bytecode"**，每轮那次调用整个走一遍按节点执行的调度器；`if` 档每轮没有调用、留在同一个解释器里，所以 5.0×。这属于"哪些图能被 host 成 bytecode"的调度策略，落在 `handoff.cpp:542-641`（serial 障碍 + 直接调用的闭包 + 循环图回退三段）。

## 三条路与代价

**甲（默认建议）**：`call` 档按"定位结论 + 冻结后修"结案；论文写"三档中两档达标，`call` 档定位到 bytecode host 策略"，附上面三条读数。代价：计划页序 4 的判据线要按实状改写一句（**这条要您点头，因为它改的是判据**）；风险最低，不碰 P0 语义。
**乙**：放行改"带循环的被调图能否 host 成 bytecode"，赶 12-03 18:00。代价：动 `handoff.cpp` 的 serial 障碍判定，**P0 的 14400 次 poison 语义要全部重取**；这是今晚唯一一条"改了会动到已交付根因"的活，我建议不在冻结前做。
**丙**：把序 4 的判据线改成"`monte_carlo` 档达标即可"。代价：判据被削一项，论文里少一格"调用密集循环体"的证据。

## 我按哪条开工

**甲**：`call` 档已在交回里按"结案 + 冻结后第一件"写好材料（判词、计数 `rounds/calls/branches/safepoints/threads=9`、两个对照、判据线），**不再动 `handoff.cpp` 的分叉与 host 策略**；计划页序 4 我先按"已达标的三档"推进报点，`call` 档在报点里单列一行"未达标 + 根因"，等您定甲/乙/丙后再改那一句。