# 设计与实现的审计：总表

方法与分工见 `internal/plans/2026-12-02-design-audit.cn.md`。本页先写决策者自己核的核心部分（图模型与变量），其余各组的车道页交上来、逐条复核后并入。代码证据取 integration `01c1c86ca5`。

## 一、核心：图模型（核心抽象第 1、2 节，负责人 2026-11-22 定；目标节点集 2026-10-24 定）

总的判断：核心抽象第 1、2 节定下的图模型，目前只做到了重构总方案的**阶段 2（接口先行）**：一层只读视图（`GraphView`）按新模型回答问题，底下仍是旧表示。**阶段 3（在接口下面换实现）没有开工**。`abstractions.cn.md` 第 1 节自己写着"这条决定已经做了，没有施工"。SSA 卡在分支上，是这一缺口露在外面的一个症状。

| 规定（出处） | 现状 | 证据 | 差距 |
|---|---|---|---|
| 节点收为九种：`DATA`、`PORT`、`OPER`、`FUNC`、`CALL`、`BIND`、`BRCH`、`LOOP`、`GATE`；`CAST`/`FILL`/`ACCS` 并入 `OPER`，`JOIN` 并入 `BRCH`，`COPY`、`SYNC` 删除，`DREF` 移出图模型（abstractions §1；graph-model 3.4.1） | 有两套：视图是九种（另有 `EACH`），存储仍是旧的十余种 | 存储 `GCNodeKind`（`runtime/node_kind.h:40`）：`Fill`、`Accs`、`Brch`、`Join`、`Bind`（保留未实现）、`Dref`（建图期）仍在；`CAST`、`COPY`、`SYNC` 已删。视图 `NodeKind`（`graph/graph_view.h:150`）由适配器把 `Fill`/`Accs` 读成 `Oper`、`Join` 读成 `Brch`（`graph/gc_graph_view.cpp:95-125`）。代码里直接用旧种类的：`Join` 55 个文件 144 处、`Fill` 32/61、`Accs` 27/42、`Dref` 25/59 | 存储层的种类没收；`BIND` 未实现，闭包仍由 `FILL` 构造 |
| 结构节点拥有区域（RVSDG 的 γ、θ）；区域只有一种形态 | 部分：`LOOP`、`EACH` 拥有区域；`BRCH` 的臂有"子图"与"区域"两种形态，汇合仍靠独立的 `JOIN` 节点，只有一个值槽 | `GCRegionKind`（`runtime/graph.h:607-615`）有 `Arm`、`LoopCond`、`LoopBody`、`EachBody`；前端为每条臂建子图，内联后才变成 `BRCH` 与 `JOIN` 之间的一段（graph-model 第 9 节 Q2 记的现状） | 分支带出多个值只能拼元组过 `JOIN` 的一个槽；SSA 在分支上撞的就是这里 |
| 边只有三种：数据、同步、顺序；旧的控制边删除（abstractions §1；原则 3.1） | 有两套：视图有 `EdgeKind`，存储仍有控制输入组 | `ctrlInputsOf` 等 215 处 | 控制边没删 |
| 端口按名字分组，不按位置（abstractions §1） | 未核 | — | 车道页补 |
| 不存能推出的东西（写掩码、切向位置、提升来历、门消解标志）（abstractions §1） | 未核 | — | 车道页补 |
| 冻结的图与编辑中的图对外同一个只读视图（abstractions §2） | 已实现（适配器形式） | `graph/graph_view.h`；`NodeKind::` 的使用 2347 处 | 底下两种表示仍在，阶段 3 换掉后适配器连同删除 |
| 草稿 = 基版本 + 覆盖层，不整张解码；提交只编码改过的部分（abstractions §2） | 未实现 | `GraphDraft::decode(program, graph)`（`runtime/draft.h:452`）整张解码 | 增量编辑没做 |
| `GraphId` 不再是核心概念（abstractions §2） | 与规定相反 | `GraphId` 610 处 | — |
| 没有单独的"程序"层，程序就是函数值（abstractions §2，负责人 11-18） | 与规定相反 | `Program` 在 `src/kernel` 的 74 个文件里 | — |
| 图参与 GC、不移动、标记清除（abstractions §2） | 已实现 | 图空间回收：分配器安全点 → `markPhase` → `sweepMarked`（`program.cpp:505-539`），今天的版本回收读数 | 有一条死入口 `collect()`/`collectIfGrown()`（冻结后删） |

## 二、核心：变量（设计原则 3.5："`var` 化成 SSA、值不可变"；负责人 11-15："没有可变变量实体"）

| 规定 | 现状 | 证据 | 差距 |
|---|---|---|---|
| `var` 只是写法，图里没有可变实体，按 SSA 表示 | 有两套，默认是旧的 | `LoweringMode` 默认 `Legacy`：每个 `var` 建一个 `cell`（`compile/src/gir/lowering_mode.h`）；全语料 3168 个 `cell` 节点（`ea062afec2`）；SSA 只是 `--lowering ssa` 选项，仍点名拒绝若干类（`ssa_lowering.h:36` 的 `LoweringClass`） | 臂内绑定写进外层表（`ssa_env.cpp:138`）是首要缺陷；分支多值汇合受上一节 `JOIN` 一个槽的限制 |

## 三、其余各组

车道页交上来、复核后并入。
