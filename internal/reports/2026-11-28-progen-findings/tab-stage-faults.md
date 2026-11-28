# `tab:stage-faults` 需要的五样：检查同一性、2 个程序与 14 个红格、四后端读数、生成器版本、根因表

给论文会话直接渲染 `tab:stage-faults` 用。**怎么量的**：③ 的数是在构建主机上跑的（`generate.VERSION` 9，
二进制建于 2026-11-28 16:56:41，机器负载 28 → 44（1m）——**不是安静机器上的读数**，量的是格数与通过/失败类别，
不是时间）；生成器与 `test/**` 一行未改，只写本页。数据来源是同目录的三份记录
（[`README.md`](README.md)、[`seed39-cycle.md`](seed39-cycle.md)、[`seed71-branch-arm.md`](seed71-branch-arm.md)），
本文只补它们没有回答的四件事与一张表；**不重复记录里的诊断原文与程序原文**。

---

## ① 拒收这两张图的检查，与"阶段图提交时"的检查是**同一个例程**（不是两份）

**判定：同一个。** 两处调用点调用的是同一对函数，判据是同一份代码：

| 层 | 函数 | 定义 | 它再调用 |
|---|---|---|---|
| 载荷/引用面 | `validateRuntimeGraphPayload` | `src/kernel/runtime/graph.cpp:2948` | `validateRuntimeGraphPayloadImpl`（`:658`）、`validateRuntimeBranchArms`（`:2951`）、`validateRuntimeGraphTypes`（`:2952`） |
| 边/调用面 | `validateRuntimeGraphCalls` | `src/kernel/runtime/graph.cpp:2955` | `validateRuntimeGraphEdges`（`:2959`）→ `EdgeChecker`（`src/kernel/runtime/graph_edges.cpp:96`）→ `findCycle`（`:800`，报告点 `:811`，消息 `:1004`） |

两处调用点：

| 何时 | 调用点 | 调的是 |
|---|---|---|
| **前端/阶段建完图，编码成运行时图之后**（阶段自己那一遍） | `src/compile/src/gir/graph_encode.cpp:880`（`validateRuntimeGraphPayload(program_, prepared.runtime)`），同文件 `:310`（`validateRuntimeGraphCalls(program_, prepared.runtime)`） | 上表两个函数 |
| **草稿提交时**（一个 `GraphDraftGroup` 编码并发布） | `src/kernel/runtime/draft_session.cpp:2282`（`validateRuntimeGraphPayload`）、`:2285`（`validateRuntimeGraphCalls`），都在 `GraphDraftGroup::encode()`（`:2253`）里 | 上表两个函数 |

⇒ 所以 `seed 39` 的环与 `seed 71` 的分支臂，**都是被"提交时那道检查"拒收的**，而那道检查`就是`阶段建完图时
跑的那一道 —— **不存在"建图之后还有一道不同的检查"**。论文可以写：

> **前端建出的图被提交检查拒收**：两处用的是同一例程（`validateRuntimeGraphPayload` /
> `validateRuntimeGraphCalls`），一次在阶段把图编码成运行时图之后（`graph_encode.cpp:880`/`:310`），
> 一次在草稿提交时（`draft_session.cpp:2282`/`:2285`）。

（另有一处**不同**、不影响这条结论：`graph_encode.cpp:312` 起还有一段"草稿视图与冻结图两侧读一遍要给出同一个答案"
的对照检查 —— 它是**同一次编码内部的两种读法互相校对**，不是第二套规则。本页只记录它的存在与位置，不展开。）

## ② `std::nvm` 上跑不了的 2 个程序，就是 14 个红格对应的那 2 个

| 程序 | 种子 | 前缀矩阵里的红格 |
|---|---|---|
| 环（`seed39-cycle.md`） | **39** | **7**（7 个阶段前缀，每个前缀都红） |
| 分支臂（`seed71-branch-arm.md`） | **71** | **7** |
| 合计 | **2 个程序** | **14 格 = 2 × 7** |

对应关系是**一对一**：每个程序在**每一个**阶段前缀下都同样失败（`RUN_ERROR`），所以 14 = 2×7，
不是"14 个不同程序"也不是"2 个程序里的偶发格"。记录里的原句：两处都是 "`RUN_ERROR` on **every** one of
the seven stage prefixes measured"，且 `n=100` 首跑是 **98 / 100** 通过 ⇒ 差的正是这两个。

## ③ 四后端读数（`std::nvm` / `std::fvm` / `std::prl` / `std::jit`）

**读数（`generate.VERSION` 9，`n=100`，四后端，每后端 6 个阶段前缀，600 格/后端，合计 2,400 格）。
四份原文一字不改：**

```
[nvm]  programs: 100   cells per program: 6   cells: 600
       outcome              cells
         OK                 586
         RUN_ERROR          12
         REFUSED_UNLOCATED  2
       RUN_ERROR:InternalDiag::UnknownInternalError: 12 cells in 2 programs
       REFUSED_UNLOCATED:RuntimeDiag::PassInternalError: 2 cells in 2 programs

[fvm]  programs: 100   cells per program: 6   cells: 600
       outcome              cells
         OK                 586
         RUN_ERROR          12
         REFUSED_UNLOCATED  2
       RUN_ERROR:InternalDiag::UnknownInternalError: 12 cells in 2 programs
       REFUSED_UNLOCATED:RuntimeDiag::PassInternalError: 2 cells in 2 programs

[jit]  programs: 100   cells per program: 6   cells: 600
       outcome              cells
         OK                 586
         RUN_ERROR          12
         REFUSED_UNLOCATED  2
       RUN_ERROR:InternalDiag::UnknownInternalError: 12 cells in 2 programs
       REFUSED_UNLOCATED:RuntimeDiag::PassInternalError: 2 cells in 2 programs

[prl]  programs: 100   cells per program: 6   cells: 600
       outcome              cells
         OK                 586
         RUN_ERROR          12
         REFUSED_UNLOCATED  2
       RUN_ERROR:InternalDiag::UnknownInternalError: 12 cells in 2 programs
       REFUSED_UNLOCATED:RuntimeDiag::PassInternalError: 2 cells in 2 programs
```

| 后端 | 格数 | 通过 | 红格 | 红格是什么 |
|---|---|---|---|---|
| `std::nvm` | 600 | **586** | 14 | `RUN_ERROR` 12（seed 39、71 × 6 前缀）+ `REFUSED_UNLOCATED` 2（seed 48、94，都只在 `fold`） |
| `std::fvm` | 600 | **586** | 14 | 同上 |
| `std::jit` | 600 | **586** | 14 | 同上 |
| `std::prl` | 600 | **586** | 14 | 同上 |
| **合计** | **2,400** | **2,344** | **56** | `RUN_ERROR` 48 + `REFUSED_UNLOCATED` 8 |

**为什么要在这里写清"7 前缀"只做到 6 个**：记录里的七个阶段前缀是 `none, macro, inline, fold, cse, algebra, dce`
（都收在 `std::nvm` 上），而 `test/tools/progen` 的矩阵里**没有 `algebra` 这一格**（它的 25 条改写序列里
`std::cxx::algebra` 不存在，见 `runner.py` 的 `REWRITES`）。⇒

- 能跑的：**6 前缀 × 4 后端 × 100 = 2,400 格**（上表，已跑完、已取回）；
- 跑不了的：**`algebra` 那 100 × 4 = 400 格**，工具里没有这格，**据实写"没跑"，不算成通过**；
- **缺口（一句话）**：**`REWRITES` 里没有 `algebra` 这一格 ⇒ "7 前缀 × 4 后端 = 2,800"这个设想不成立，
  实际 **2,400**；缺的是工具覆盖面，不是程序失败。**
- 所以 2,800 这个目标数**没有达到**，达到的是 2,400；缺的 400 格是"工具没有这一格"，不是"跑了不通过"。

**一条与记录不一致、要当面说的读数**：`README.md` 写的是"prefix matrix 686 / 700"，即七个前缀里只有
14 格红（2 程序 × 7 前缀）。这次在 6 前缀 × 4 后端上量到的是 **56 格红**（每后端 14：12 + 2），
其中 **8 格是 `README.md` 没记的**：seed **48** 与 seed **94** 在 **`fold`** 这一前缀上
`REFUSED_UNLOCATED:RuntimeDiag::PassInternalError`（四个后端各 2 格）。**`README.md` 未记这两条**：
那 8 格**留在分母里**（2,400 格是全部格，红的 56 格不剔除），只是记录页少写了它们；已转给缺陷 owner。
两种可能之一：要么那次读数的前缀集/树与本次不同，要么 `fold` 上这两个程序的问题是这次才有的 ——
**本条只报读数与差异，判定留给 owner**。

（附：另跑过一次工具自己的 `--matrix full`（25 条改写序列 × 4 后端 = 101 格/程序 × 100 程序 = 10,100 格），
跑完 208 s，但那份摘要的头部没有取回，**本页不引用它的数**；需要时重跑或从 `test/results/log/` 取。）

## ④ 生成器版本：现在 **`generate.VERSION` = 9**，终稿要 **10**

- 本页现在全部读数（含 ③）用的是 **`VERSION 9`**（`test/tools/progen/generate.py:66`），即 `task-437` 把生成器
  拉回语言之后的那一版。
- **终稿的 `n=100` 要用 `VERSION 10` 的生成器**（`Ref` 版计数器，`task-444A`，由 `lane-misc` 在做）。
- ⇒ **`VERSION 10` 回来之前，本文任何数都不得标"终稿"**；标题与各节都按"读数"写，不写"最终"。
  它回来之后要重跑同一套读数（100 × 7 × 4）才可改口径。

## ⑤ 根因表

| 在哪 | 症状 | 一句白话原因 | 最小程序行数 |
|---|---|---|---|
| 前端建图 → `main` 的运行时图（GIR 建图/编码这一段，具体落在 `src/compile/src/gir/` 哪一步**未定**，见记录"不主张"一节） | 提交**拒收**（`RUN_ERROR`，`InternalDiag::UnknownInternalError at 1:1`） | 图上有一条 `sync`/顺序边绕回自己（`7(11) <- 27(8) <- 25(4) <- 19(10) <- …`），**一个节点的输入经一圈变回它自己的输入**，这样的图排不出执行顺序 | **21 行**（`seed39-cycle.md` 里 reducer 的输出） |
| 前端建图 → `main` 的运行时图 | 提交**拒收**（同上） | 一个 `:op/copy` 落在 `BRCH` 与 `JOIN` 之间，检查算出它"两条臂都算" ⇒ 违反"节点属于且只属于一条臂" | **11 行**（`seed71-branch-arm.md`） |
| 不是缺陷、但要让论文知道的一条：生成器覆盖面 | —（拒收发生在前端，`SemanticDiag::ClosureAssignsCapturedName`） | 生成器过去写的"闭包改外层 `var`、跨调用保留"这一形状，语言现在拒收；生成器因此不再产出它 ⇒ **覆盖面诚实损失**，不是语言变了 | 不适用（生成器侧） |

**表里"最小程序行数"的口径**：行数指记录里 reducer 输出的程序行数（`seed39` 21 行、`seed71` 11 行），
不是"触发所需的最少概念行数"。