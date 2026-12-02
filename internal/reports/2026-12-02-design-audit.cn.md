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

## 三、论文陈述了、复核成立的差距

来源：三组审计的原稿与复核表在 `internal/reports/2026-12-02-design-audit/`（原则与架构、库与运行时与工具两组已交，图模型与效应与重写一组在做），复核表逐行读代码。下表只列论文（CC 稿）陈述了、复核判为成立或部分成立的条目，以及它们现在的去向。三组都已复核（复核表第三节为图模型、效应与重写）。

| # | 规定与论文的说法 | 实现 | 证据 | 去向 |
|---|---|---|---|---|
| 1 | `var` 化成 SSA（CC 03-design:28） | 默认建 cell，SSA 是选项且拒 9 类 | `camel-cli/config.h:24`；`ssa_lowering.h:36` | 开发中，`dm/core-ssa`，冻结前 |
| 2 | `jvp(f) = reinterp<jvp>(f)`，三个图算子之上的库（CC 05-libraries:25-36，fig-arch、fig-vjp） | `reinterp` 是演示遍；`jvp`（5363 行）、`vmap`（854 行）各自走图 | `transforms/jvp.cpp`、`vmap.cpp`、`transforms/module.cpp:5-24` | 开发中，`dm/core-transforms`，冻结前 |
| 3 | 求导是 Lang 库（CC 05-libraries:27-31） | 两套并存：C++ 引擎 `autodiff/`（5791 行）与 `vjp.cml` 同名导出；用例多数走旧引擎（test 406、benchmarks 39、showcase 20 个文件） | `autodiff/pullback.cpp`；`vjp.cml:198,218` | 开发中，同上；新路全过后删引擎 |
| 4 | 边只有三种（CC 03-design） | 语义层三种，存储里同步边与控制输入两套并存 | `ctrlInputsOf` 等 215 处 | 开发中，`dm/core-edges`，冻结前 |
| 5 | 节点九种、`BRCH` 拥有区域（核心抽象 §1） | 存储仍有 FILL/ACCS/JOIN/DREF | `runtime/node_kind.h:40` | 开发中，`dm/core-node-kinds`、`dm/core-brch-regions`，冻结前 |
| 6 | 静态求值"在参考执行器上运行已建好的图，按调用图强连通分量自底向上"（CC 03-design:10） | 类型函数与 `when` 条件在语法树上的独立求值器里算，不建图、不走执行器；建图期求值器另有一份 | `compile/src/gir/builder_when.cpp:203` `GctConstantEvaluator`；`literal.cpp` | 不做：负责人 12-02 定编译器是黑盒、只要求产出标准的图，论文那句放宽 |
| 7 | 推导式降成 `EACH` 节点（CC） | 默认降成 `filter`+`map` 两次调用，`EACH` 只在 `--comprehension each` 下走；`each` 单线程仍比 `map` 慢 16–24% | `core/context/context.h:82-107`；`camel-cli/main.cpp:354-356` | **未开工**，待负责人定 |
| 8 | `std::prl` 评估（CC 05-evaluation） | 两条执行路径：4290 行的逐节点解释器与只接串行图的字节码交接 | `std/prl/taskflow.cpp`；`std/prl/handoff.cpp:790-796` | **未开工**，待负责人定 |
| 9 | 没有单独的程序层（CC 03-design:21）；函数值经环境表按名字调用（只在 `fig-source-graphs.tex:4` 的源注释里） | 函数值是 `{Program*, GraphId, 闭包}`，没有环境表；`GraphId` 109 个文件 678 处，`Program` 在 74 个内核文件里 | `core/rtdata/func.h:21-51`；`runtime/program.h:39` | 排队第 7 件 |
| 10 | 显式声明的不确定性（CC 03-design:41） | `nondeterministic` 标签存在但标准库无人使用；没有常开的重复运行比对；`first_of`、流的 `merge` 不存在 | `kernel/core/tags.cpp:107` | 冻结后 |
| 11 | `onnx::model`/`run` 是现有功能（CC 04-implementation:64） | 已实现；过期的是 `roadmap.cn.md:25` | — | 文档修正，协调者 |
| 12 | `std::cpp` 的完整比较（CC 表） | 12 行期望经运行时桥，独立部署覆盖不全 | 见复核表 | 读数照实标注 |
| 13 | `std::opt` 是 Lang 库（CC 05-libraries:16） | 默认仍是 C++ 流水线，`std.cml:210` 无体 | `std/cxx/opt/opt/opt.cpp:44-54` | 排队第 4 件 |
| 14 | 编辑写成 `view`/`edit` 块，`cse` 是块形（CC 04-implementation:33、fig-cse-full）；句柄出不了块（ECOOP rewriting.tex:35-39） | 旧接口 `open`/`commit`/`graph_of` 仍导出，`opt.cml` 全用旧接口（块写法 0 处），53 个用例用旧接口；句柄类型没有块作用域标签，类型检查器接受逃逸 | `graph.cml:45-58,78,83,511,669`；`opt.cml:32,289,365,474` | 排队第 3 件 |
| 15 | 规则两侧可带访问、以共有语句作锚点（ECOOP rewriting.tex:67-76） | 规则只能匹配算子、常量、形参组成的树，带 `with`、控制输入、同步前驱的一律拒绝 | `kernel/runtime/rules.cpp:138-146,156-157` | 排队第 6 件 |
| 16 | 规则集作为库的单位（CC 05-libraries） | 规则集按模块名认族 | `transforms/forward.cpp:165-167` | 随 `dm/core-transforms` |

复核判为不成立的两条（报告读错，论文与代码相符）：`std::run` 的默认目标可配置（`std.cml:456-460`、`opencmlrc.cpp:165`）；Perceus 的引用计数兜底已实现（`array.cpp:985,1052,1097`）。

## 四、其余差距（论文没陈述）

数量大，按组记在原稿里（原则与架构：部分实现 203、未实现 81、相反 28、两套 20；库与运行时与工具：部分 95、未实现 105、相反 29、两套 7）。要紧的几类：派生信息仍存在图里（`liftedFrom`、`tangentArgs`、写掩码）；草稿整张解码而非增量；层次不由构建强制（`CAMEL_LAYOUT_TRANSITIONAL` 默认开，64 条向上引用）；诊断开关不止 `CAMEL_PROFILE` 一个（`NDEBUG` 80 处、若干 `CAMEL_*` 环境变量）；`println` 交回实参而非 `void`；原子块、`exclusive`、`cancellable` 未实现；Tiles 与 GPU、流、标准库布局的大量未实现项。逐条去向在负责人过目后定，默认冻结后。
