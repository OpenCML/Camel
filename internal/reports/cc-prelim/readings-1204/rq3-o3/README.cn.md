# `RQ3-O3` · `test/cases/opt` 上"两套实现"的同构计数（**不是 N3**，初读，构建机）

**改挂说明（重要）**：本表原先挂在 `RQ2-7` 名下，**挂错了**。它比的是**两套实现**——C++ 侧的 `std::cxx::fold/cse/dce` 与 Lang 侧的 `opt::fold/cse/dce`——而规格里 `RQ2-7` 的 `Not` 明写**不是 N3**（N3 是"同一遍、两处读"：命令行一侧与程序内一侧）。所以本页改挂 **`RQ3-O3`**，数与结论一字不改；N3 的新表在 `../rq2-7-n3/`，两张表**不拼一张**。

**一句话（本页 = O3）**：`test/cases/opt` 下 **275** 个 `.cml` 程序，三个改写规则各比一次（C++ 侧遍 vs Lang 侧遍，同一份图的 DOT 用仓里自己的同构比较器比），**268 个程序三条全 `exit 0`**，其中 **159 个三条全同构**；逐格 **663/804 同构**。

## 计数

| 规则 | 同构 | 不同构 | 未跑（程序本身不 `exit 0`） |
|---|---|---|---|
| `std::cxx::fold` vs `opt::fold` | 179 | 89 | 7 |
| `std::cxx::cse` vs `opt::cse` | 216 | 52 | 7 |
| `std::cxx::dce` vs `opt::dce` | **268** | **0** | 7 |
| 合计（格） | **663** | 141 | 21 |

- 程序层面：**275 个里 268 个三条全 `exit 0`**，其中 **159 个（59%）三条全同构**；其余 109 个至少一条不同构。
- 逐程序明细（含每条的 `fold/cse/dce` 三格与退出码）在 `n3-opt-cases.csv`。

## 比的是什么

对每个程序、每个规则：`camel <prog> <C++侧遍> std::gir std::nop` 与 `camel <prog> <Lang侧遍> std::gir std::nop`，两份 DOT 交给仓里的 `test/tools/gir-dot.mjs#compareGirDotIsomorphic`（节点签名 + 边签名；**同构，不是逐字节相等**）。规则对：

```
fold : std::cxx::fold  vs  opt::fold
cse  : std::cxx::cse   vs  opt::cse
dce  : std::cxx::dce   vs  opt::dce
```

## 未计的程序（照实列，7 个）

这 7 个程序在 `std::cxx::cse` 这一步就 `exit 1`，两侧一致；它们本身就是**诊断用例**，`exit 1` 是设计，不是比对失败：

| 程序 | 原因（stderr 原文首行） |
|---|---|
| `test/cases/opt/adb67e081/rc04_seed72.cml` | `error[SemanticDiag::ClosureAssignsCapturedName]: 'v16' is assigned inside a closure…` |
| `test/cases/opt/e9/rc04_seed72.cml` | `error[SemanticDiag::ClosureAssignsCapturedName]: 'v16' …` |
| `test/cases/opt/camel_inline/capture_write.cml` | `error[SemanticDiag::TopLevelVarMutable]: A 'var' at the top level of a module has nothing to rebind…` |
| `test/cases/opt/effects/dead_write_dropped_closure.cml` | `error[SemanticDiag::CapturedVarWrittenAfterTheClosure]: 'c' is assigned after the closure 'h' was made…` |
| `test/cases/opt/inline_cycle/seed23_fold_inline.cml` | `error[SemanticDiag::ClosureAssignsCapturedName]: 'v37' …` |
| `test/cases/opt/generic/specialize_element_type_nest.cml` | `warning[SemanticDiag::DimensionNameUsedOnce]…`（其后仍 `exit 1`，两侧一致） |
| `test/cases/opt/pass_op_lookup/test.cml` | `error[SemanticDiag::NativeDeclarationNotLoaded]: The declaration 'alias' names the operator 'test:declared', which no loaded module implements.` |

## 与 N3 的分界

- 本页每一格是**两个不同的实现**（`std::cxx::*` 对 `opt::*`），两条都在命令行上跑。
- N3 是**同一个实现**在两处读：命令行对整程序施加一遍，与程序内对一个函数施加同一遍——见 `../rq2-7-n3/README.cn.md`。
- 两页数字不可相加、不可当同一根证据链；O3 说"两套实现同不同构"，N3 说"两处读出来的是不是同一张图"。

## 口径与限制（重要）

- **用的是仓里现成的两件东西**：`camel`（两侧各跑一次）与 `test/tools/gir-dot.mjs` 的同构比较器。**没有把新脚本写进仓**——批处理循环只在构建机的 `/tmp` 里，原文命令见 `n3-opt-cases.meta.json` 的 `method_note`。
- **`internal/reports/cc-prelim/optimizer/n3b.ps1` 点不到这张清单**：它的程序路径、安装路径、输出路径都是 `n3_many.cml` 的字面量，且它经 `isomorphic.mjs` 比较，而那个文件的 import 是 Windows 绝对路径（在宿主上 `ERR_MODULE_NOT_FOUND`）。要按它原样跑这批，缺的是一个**把 n3b 参数化成"给定程序清单"的驱动器**——这不在本页，本页用的是同一比较器、同一两侧遍、整图为单位。
- **单位是整图，不是函数簇**：`n3b` 之所以按簇切，是因为 `n3_many.cml` 有 14 个函数；`opt` 用例基本是单目的程序，所以这里整图对整图。要按函数簇复算，需要上一条里那个驱动器。
- `不同构` 只说明两份图在节点或边签名上不同，**不判哪一侧对**；判对错要逐节点 diff，本页没读。
- 初读：共享构建机、不计时、每格一次；读数树 `camel-work/merge-seat-1` `23a9ca7c9c`（Release、`dirty=false`），取值时尖 `0a00617d73`、该树是祖先差 56 笔。