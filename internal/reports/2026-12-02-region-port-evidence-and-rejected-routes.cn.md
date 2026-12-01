# 页：`std::opt` 之后 `std::cpp` 拒译——判据原始行与两条被否路线

- 日期：2026-12-02（夜间）
- 车道：`lane/perf-region-port-orphans`，交付提交 `b766c0b834`（`inline: a callee's port of nothing leaves with the call`，1 文件 `+39/−0`）
- 基座：`37cbdc7c0a`（= 当时的 `origin/integration`）
- 量具：宿主构建机单槽，Release，`out/latest`；两棵树同机同参（`-Jobs 6`），读数期间 1m load 18–21
- 性质：**读数页**。只抄原始行，结论另写；两条被否路线的实证一并留在 §2、§3，免得下一个人再走一遍
- 原始日志在宿主 `/tmp/rpo/`（`opt-rpo-base.log`、`opt-rpo37cb.log`、`opt2-rpo37cb.log`、`fast-*.log`、`reds-*.txt`、`fast-reds-*.txt`），**宿主重建即丢**，本页是它们的抄件

---

## ① 判据表的原始行（照抄）

### ①.1 交付版 vs 基座：a4 与 9 行复现的 `std::opt std::cpp std::nop`

```
=== rpo-base  tree=37cbdc7c0a  binary=84949a0e4fff
  repro opt+cpp rc=1 bytes=466
    | error[RuntimeDiag::TranslationRefused]: Translation pass 'std::cpp' refused the graph: a port of an anonymous function has no value.
  repro opt gir PORT=57 nodes=423
  a4 opt+cpp    rc=1 bytes=1719
    | error[RuntimeDiag::TranslationRefused]: Translation pass 'std::cpp' refused the graph: a port of function 'permute' has no value.
  a4 opt gir PORT=485 nodes=17115
=== rpo37cb  tree=37cbdc7c0a  binary=31bed829420b
  repro opt+cpp rc=0 bytes=5326
  repro opt gir PORT=53 nodes=419
  a4 opt+cpp    rc=0 bytes=250715
  a4 opt gir PORT=415 nodes=17054
```

端到端（出的源码用 `clang++ -std=c++20 -I out/latest/include` 编译并运行，对照 `std::fvm`）：

```
  repro 编译 OK
  repro 运行=[16] fvm=[16]
  a4 编译 OK (源码 249415 B)
  a4 运行=[623530] fvm=[623530]
```

### ①.2 不走 `std::opt` 的路：`std::jgir canonical=true` 与基座逐字节

```
  repro 不优化 jgir: 相同 14834 B
  a4 不优化 jgir: 相同 43906 B
```

### ①.3 那个孤儿端口长什么样（拒译点探针，撤探针前留档）

```
[INFO] <Probe> raw region 11 kind 4 parent 10 owner 4294967295 portBegin 0 portCount 0 listed false tableTotal 12
[INFO] <Probe> port 56 no value in an anonymous function: regions 12 rootKind 0 rootPorts 0 region 11 kind 0 parent 10 params 0 graphPorts [] reads 0 nUsers 0 cUsers 0
[INFO] <Probe> raw region 55 kind 4 parent 49 owner 4294967295 portBegin 40 portCount 0 listed false tableTotal 56
[INFO] <Probe> port 503 no value in function 'permute': regions 96 rootKind 0 rootPorts 0 region 55 kind 0 parent 49 params 0 graphPorts [0,] reads 0 nUsers 0 cUsers 0
```

读法：`raw region … kind 4` 是 `GCRegionKind::Inline`（视图层 `gc_graph_view.cpp` 把 `Root/Inline/Block/Dead` 都折成 `Root`，所以 `std::gir` 里看不出它是 `Inline`）；`portBegin 0 / portCount 0` 说明它**不在该区域的形式端口表里**，`graphPorts []` / `[0,]` 说明它也不是图参数；`reads 0 / nUsers 0 / cUsers 0` 说明**无人读**。

### ①.4 `feat/opt --tier all`（两树同机同参）

```
### 基线树（干净 37cbdc7c0a）
[SUMMARY] total: 1665, pass: 996, fail: 0, skip: 669, back end not selected: 669 (jit,nvm,prl), ran as written, outside the back ends asked for: 34 (nvm)
### 交付版树（b766c0b834）
[SUMMARY] total: 1665, pass: 996, fail: 0, skip: 669, back end not selected: 669 (jit,nvm,prl), ran as written, outside the back ends asked for: 34 (nvm)
```

两树同读数、无红可逐名 ⇒ **0 条新红**。

### ①.5 整棵 `test/plans --tier fast`（两树同机同参）

```
### 基线树
[SUMMARY] total: 8579, pass: 5063, fail: 1, skip: 3513, back end not selected: 3485 (inline_jit,inline_jit_hot_threshold0,inline_nvm,jit,jit_hot_threshold0,nvm,prl,prl_no_bytecode), ran as written, outside the back ends asked for: 425 (gir,inline_jit,inline_jit_hot_threshold0,jit,jit_hot_threshold0,nvm,prl,prl_fanout_all,prl_no_bytecode), known failures: 2
### 交付版树
[SUMMARY] total: 8579, pass: 5063, fail: 1, skip: 3513, back end not selected: 3485 (inline_jit,inline_jit_hot_threshold0,inline_nvm,jit,jit_hot_threshold0,nvm,prl,prl_no_bytecode), ran as written, outside the back ends asked for: 425 (gir,inline_jit,inline_jit_hot_threshold0,jit,jit_hot_threshold0,nvm,prl,prl_fanout_all,prl_no_bytecode), known failures: 2
### 两树的红集合（各 1 条，同一条）
  RED [FAIL] transpose_loop_escape.two_values_of_two_kinds.nvm    108.89 ms   （基线树）
  RED [FAIL] transpose_loop_escape.two_values_of_two_kinds.nvm     87.83 ms   （交付版树）
```

那一行时长不同只是计时；句子相同 = 同一条基线红（`internal/collab/references/baseline-reds.md` 在册）。

### ①.6 `frame.h:154` 与改动面

```
 src/kernel/runtime/draft_inline.cpp | 39 +++++++++++++++++++++++++++++++++++++
 1 file changed, 39 insertions(+)
```

diff 里没有任何 `frame.h` —— `frame.h:154` 一个字节未动。

---

## ② 被否路线一：`dce` 侧"无生产者的端口可删"

**改了什么**：在 `src/stdlib/std/cxx/opt/generic/rewrite.cpp#isDeadWhenUnread` 里加一条——`PORT` 既不在图的 `normPorts`/`withPorts`、也不在任何区域的 `regionPortsOf`（helper `namesAPort`），无人读时判死。它同样能让 a4 与复现 `std::opt std::cpp` 出源码（a4 250,715 B，与交付版同量级）。

**为什么被否**（决策者）：**它会把以后同类的内联器缺陷静默吞掉** —— `dce` 是优化器里的一张网，网住了就再没人看见"内联器把端口留错了地方"这件事本身。

**代价的实证**：`feat/opt --tier all` 从 `996/0` 掉到 `994/2`：

```
[SUMMARY] total: 1665, pass: 994, fail: 2, skip: 669, back end not selected: 669 (jit,nvm,prl), ran as written, outside the back ends asked for: 34 (nvm)
```

两条新红是 `progen_check` 与 `progen_seed_4`（计划 `feat.opt.progen`），原文：

```
seed 4 [simplify@nvm]: CRASH: exit code -6;  closureNodes.size()
    Reading    : the callee declares 0 closure node(s), but the closure tuple holds 1: the graph does not describe the call it makes

Stack Trace: (not available on this platform)
seed 4 [opt@nvm]: CRASH: exit code -6;  closureNodes.size()
    Reading    : the callee declares 0 closure node(s), but the closure tuple holds 1: the graph does not describe the call it makes
…
progen check: 1 programs x 41 pipelines = 41 cells (0 located refusals)
4 wrong
FAIL
```

```
seed 1 [simplify@nvm]: CRASH: exit code -6;  closureNodes.size()
    Reading    : the callee declares 0 closure node(s), but the closure tuple holds 2: the graph does not describe the call it makes
```

**`closureNodes` 的解释**：闭包捕获的端口**不在** `normPorts`/`withPorts` 里，而是图的 `closureNodes` 表（`GCGraphNativePayload::closure`）——它声明"这个函数值捕获了几个值"，调用方的闭包元组就是照它配的。`isDeadWhenUnread` 那条规则只问了两张参数表，于是把**没人读的捕获端口**也判死删掉：被调者随后声明 0 个闭包节点，而调用方的闭包元组仍持有 1（`progen_seed_4`）/ 2（`progen_check`）个 ⇒ seal 的 `closureNodes.size()` 直接崩（`exit code -6`）。这正是"一张过宽的网"的形状。

---

## ③ 被否路线二：`dissolveRegionsOf` 拆区域时清端口表

**改了什么**：在 `src/kernel/runtime/draft_regions.cpp#dissolveRegionsOf` 里，拆区域时把该区域的形式端口按"有无读者"分流——无人读的随区域擦掉、有人读的留在已经 `Dead` 的区域里让提交按名拒；并把该区域 `portBegin/portCount` 清零。

**为什么被否**：探针证明**这条路上没有可清的东西**，改完图与基座一字不差 —— 不加用不上的代码。

**探针读数（复现程序，`std::opt std::gir std::nop -vv`）**：

```
[INFO] <Probe> setRegionPorts region 3 kind 2 ports 2
[INFO] <Probe> setRegionPorts region 4 kind 3 ports 2
[INFO] <Probe> dissolveRegionsOf owner 4 regions 5
[INFO] <Probe> dissolve region 1 kind 1 ports 0 read 0
[INFO] <Probe> dissolve region 2 kind 1 ports 0 read 0
```

读法：`dissolveRegionsOf` 确实在跑（拆 `owner 4` 的 region 1、2，kind 1 = `Arm`），但**两个区域的 `ports 0`** —— 端口表是空的；同一轮里被 `setRegionPorts` 装上 2 个端口的是 region 3/4（`kind 2/3` = `LoopCond`/`LoopBody`），那两块是活的、没被拆。

另外两个计数器也是 0：

- `retireRegion` 探针：全程 **0 行**（这条路上没人调用它）；
- 克隆探针（`cloneGraphIntoDraft` 里"源区域是 `Dead` 或越界"的分支）：全程 **0 行**。

**"一字不差"的原文**（`std::opt std::jgir canonical=true`，注意含 `std::opt` 也不变）：

```
  repro jgir rpo-base rc=0 bytes=76778
  repro jgir rpo37cb rc=0 bytes=76778
  a4    jgir rpo-base rc=0 bytes=2129983
  a4    jgir rpo37cb rc=0 bytes=2129983
      jgir-repro: 相同
      jgir-a4: 相同
```

连 `std::opt` 之后的图都逐字节相同 ⇒ 这笔改动在这些形状上是纯 no-op（它本身按决策者"区域被拆时把没有读者的端口一并删掉"的口径不算错，但这条形状的缺陷不在它那儿）。

---

## ④ 判词

**两条被否路线不要再试**：`dce` 侧那条会把闭包捕获端口一起删（`progen` 的 `closureNodes.size()` 崩就是实证），`dissolveRegionsOf` 那条在这两个形状上是纯 no-op（`ports 0`）。缺陷真身是**内联 splice**：`inlineCallableInDraft`（`src/kernel/runtime/draft_inline.cpp`，由 `src/stdlib/std/cxx/opt/inline/engine.cpp:1459` 调用）只擦它认得的形参端口，被调者身上"任何表都不认"的 `PORT` 被原样带进 `Inline` 区域。交付提交 `b766c0b834` 把那条占位清单补全，判据读数见 §①。