# T4 第一步：编译按单位切开——切法、换号与等价条件

T4 的目标是**每单位（或每个导入环一组）一个 builder、单位内分配编号、末尾一个 link 步换成全程序编号**。
本文只写第一步的切法：哪些状态按单位隔离、哪些共享，`Done` 的粒度，不动点怎么按单位收，
以及 link 那一步的换号规则与校验。**这一步不做**缓存、命中、失效、并行与 `payload` 的搬运（见「这一步不做什么」）。

文中的 `file:line` 以 `44144307e4` 为准。

## 一、builder 怎么拆

**共享的一侧已经存在。** `src/compile/src/gir/builder.h:4573-4575` 原文：

```
/// program holds exactly one of these; the units' builders of a compile per unit reach the same
/// one, so what is true of the program is kept in one place and what is true of a unit is kept
/// with the unit.
```

`struct ProgramState`（`src/compile/src/gir/builder.h:4576`）就是"程序级唯一"的那只盒子。

### 必须共享（留在 `ProgramState`）

| 成员 | 定义 | 今天的全部读点 |
|---|---|---|
| `units_` | `builder.h:4583` `std::unordered_map<const camel::core::module::Module *, std::unique_ptr<ModuleUnit>> units_;` | `program.cpp:1369`、`program.cpp:1386`（import 查表） |
| `rootNodeOwners_` | `builder.h:4586` `std::vector<const ModuleUnit *> rootNodeOwners_;` | `program.cpp:274,275,279,280,293,314,320,321,324,325,385` |
| `unitOrder_` | `builder.h:4588` `std::vector<ModuleUnit *> unitOrder_;`（注释 `:4587`「The modules in the order they were declared.」） | `unitIndexOf`（`builder.h:395-400`） |
| `rootGraph_` | `builder.h:4590` | root 图的各个访问点 |
| `rootSubGraphOwners_` | `builder.h:4594` `std::unordered_map<DraftGraphBuilder *, const ModuleUnit *> rootSubGraphOwners_;` | `program.cpp:343,345,417,419,483,485,618(注释),624,626,655,657,1120,1121,1149(注释),1152,1154,1187,1188,1201,1202,1218,1219,1733,1734` |
| `rootSubGraphDeclarers_` | `builder.h:4603`（注释「the file their nodes are written in is the template's」） | 与 `rootSubGraphOwners_` 并列被读 |
| `genericInstanceGraphs_` | `builder.h:4608`（注释：实例属于**请求它的**单位，节点写在模板所在的文件） | `program.cpp:589` 那行的 `generic instances {}` 计数 |

### 必须按单位隔离（每单位一份）

| 状态 | 定义 | 现状一句话 |
|---|---|---|
| `unit_` | `builder.h:368` `ModuleUnit *unit_ = nullptr;`（注释 `:367`「The module being built.」） | 一个 builder 同一时刻只建一个模块 |
| `droppedGraphs_` | `builder.h:795` `std::unordered_set<UnitGraphKey, UnitGraphKeyHash> droppedGraphs_;` | 已按 `UnitGraphKey` 键 |
| `inferredExitGraphs_` | `builder.h:4265` 同类型集合 | 同上，已带单位 |
| `Diagnostics` | `builder.h:1804` `class BodyDiagnostics`；`sinkForTheProgram()`（`builder.h:1858`）、`userSink()`（`builder.h:3249`） | 身体诊断经 `BodyDiagnostics` 切到"当前单位"的 sink |

**图 id 计数器的现状**（`builder.h:371-375` 原文）：

```
/// A graph id comes from one counter per context (`context.graphIds()`), so two units' numbers
/// cannot collide today. A compile per unit gives each unit its own counter (handoff section 6,
/// step 2), and then the unit has to be part of the name or two units' 13 is one 13. Everything
/// in one builder that keys on a graph id is keyed this way instead; the id a loaded program
/// gives the graph is `base + local`, computed when the segments are linked, never here.
```

⇒ `UnitGraphKey`（`builder.h:376-382`，`{ const ModuleUnit *unit; uint32_t local; }`）已经是为这一步备好的名字；
段四的换号表就是它 `unit` 侧的落地。

**这次要动的东西**：`ProgramState` 不动（它本就是共享面）；把 `unit_`、`droppedGraphs_`、`inferredExitGraphs_`、
`BodyDiagnostics` 的 sink 从 `Builder` 提到"每单位一份"的容器里，并让 `Builder::buildFrom`
（`program.cpp:1348`）只建一个单位。

## 二、`Done` 的粒度

**裁定：一个 `Done` + 每单位一张结果表。** 理由不是新增语义，而是今天的代码已经这样：

- `userdef.cpp:239`：`return stage_ == CompileStage::Done;` —— `compileAsLibrary()`（`userdef.cpp:206`）的返回，`Done` 仍是"这个模块被编完"。
- `userdef.cpp:256`：`stage_ = CompileStage::Done;` —— 在 `setProgramGraph` 里设。
- `userdef.cpp:242-253` 已有"这次构建是它自己的程序"的分支：

```
if (buildingAProgramOfItsOwn_) {
    // compileAsProgram() builds a program of its own from this module: its root graph is
    // kept with that program's builder, and the graph this module was loaded as part of
    // (the program that uses it, or the library of compileAsLibrary) stays as it was.
    //
    // The module is not marked built here. What it exports in this program is this
    // program's, and a module is declared once per program: …
    return;
}
```

⇒ `setProgramGraph` 今天就不是"每模块一次"，而是"每程序一次"。`Done` 的读者语义因此保持不动，
每单位的答案另立一张表贴在 `ProgramState`（与 `units_` 同处，`builder.h:4583` 旁），
字段至少 `built / failed / graphKey 区间`。

**唯一调用点** `userdef.cpp:236`：`if (!loader->buildLibrary(*this) || diagnostics_->hasErrors()) { return false; }`
—— 仍以"单位完成 + 该单位诊断无错"为真，语义不变；`compileAsLibrary` 的签名（`userdef.h:139`）不变。

## 三、不动点按单位怎么做

今天整图级的收敛/遍历（`44144307e4` 实测）：

```
builder_atomic.cpp:58        void Builder::settleAtomicBlock(AtomicBlock &block)
builder_diagnostics.cpp:822  void Builder::settleEffectfulGraphs()
builder_generics.cpp:566     void Builder::settleGenericRuleMaker(…)
builder_generics.cpp:649     void Builder::settleRuleMaker(…)
builder_generics.cpp:698     void Builder::settleGenericFactMaker(…)
builder_generics.cpp:2289    void Builder::settleGenericOperatorArguments(…)
captures.cpp:223             void Builder::linkCaptureSites()
```

**必须留到 link 之后做的**：`settleGenericOperatorArguments`（实例可能由**别的**单位请求，
`builder.h:4608` 的注释说实例属于请求它的单位）、`linkCaptureSites`（捕获链跨 body，而 body 的归属可跨单位）。

**可以改成单位内收敛的**：`settleAtomicBlock`、`settleRuleMaker`、`settleGenericRuleMaker`、`settleGenericFactMaker`
（输入只来自本单位已建的 body）。`settleEffectfulGraphs` 介于两者之间：本单位的 effectful 图可单位内收，
**跨单位调用的效果闭合要留到 link**。

**等价条件（裁定接受）**：单位内收敛与今天整图收敛等价，**当且仅当**这次收敛的输入集合里
不含"别的单位尚未建出的 body"与"别的单位尚未登记的泛型实例请求"。

**导入环是唯一例外**：这些输入只经 import 边界进入，而按 import 序构建（`program.cpp:1359-1375`：
「a module after those it imports, except around a cycle of imports, where one of them comes first
(its uses of the others build what it needs of them on demand)」），**唯一绕开这条边界的就是导入环**，
环内各单位按需互建，单位内收敛必须把它们当作一组，这也是 T4 允许"每个导入环一组"的由来。

**这条要配一条能红的读数**：一个成环的 import 图，单位内收敛后 `UnitOwnership` 行的 `cross-unit` 仍为 0
（`program.cpp:587-589` 原文「root nodes {} (unowned {}, no file {}, cross-unit {}); root subgraphs {}
(unowned {}, cross-unit {}, generic instances {}, asked by {})」）。这条读数一旦非 0，说明环内的收敛没有把
跨单位的那一份输入算进去——这正是等价条件失效的形状。

## 四、link 换号表

**裁定：换号序取 `unitOrder_`（声明序），`builder.h:4588`。**

规则：`local` 是单位内 id（来自该单位自己的 `context.graphIds()`）；`base` 按 `unitOrder_` 累加各单位图数；
全程序 id = `base + local`，**只在 link 时算**（`builder.h:374-375` 原话「the id a loaded program gives
the graph is `base + local`, computed when the segments are linked, never here」）。

| 单位（按 `unitOrder_` 序） | 单位内 id | `unitIndexOf` | base | 全程序 id |
|---|---|---|---|---|
| u0 | `local ∈ [0, n0)` | 0 | 0 | `local` |
| u1 | `local ∈ [0, n1)` | 1 | n0 | `n0 + local` |
| u_k | `local ∈ [0, n_k)` | k | Σ_{i<k} n_i | `Σ + local` |

**跨单位引用怎么换**：`program.cpp:589` 的 `payload graph refs {} (cross-segment {})` 就是今天跨段引用的计数器；
换号时把每个 `UnitGraphKey{unit, local}` 的 `unit` 换成它在 `unitOrder_` 的 index、`local` 换成 `base + local`。

**换号后校验什么**：

1. 每个单位内 span 连续（`local < n_k`，无洞）；
2. 全程序 id 无重复、无空洞；
3. `UnitOwnership` 行的 `cross-unit {}` 与 `unowned {}` 仍为 0；
4. **全部 GIR / 金样输出的图 id 与今天一字不差**。声明序若与今天单趟编号不一致、金样会动，
   **不许为它改金样**——停下来报，由决策者定。

## 五、三处不能变

1. **导入出错的级联**（`program.cpp:1380-1400` 原文）：「A module that imports a module in error is not
   built: its errors would only follow from the other one's. It is told so at the import, as when the
   imported module could not be loaded.」+ `unit->diags->of(SemanticDiag::ImportedModuleHasErrors)`
   （`program.cpp:1391`），原样。
2. **诊断的归属与顺序**：仍一模块一份（`program.cpp:1378` `unit->diags && unit->diags->hasErrors()`），
   顺序仍按 import 序（`program.cpp:1364-1375` 的 `visitUnit` 深度优先 + `order.push_back`）。
3. **`--time-phases` 的 gir 行**：从一行变"每单位一行 + 一行合计"，字段照旧，只多单位名。

## 这一步不做什么

缓存、命中、失效、并行，以及 `payload` 的搬运——一律不做。`UnitGraphKey` 只用于 link 换号，
不改缓存键。`builder.h:498-506` 那条"计数为 0"的旧校验**暂不核查**：做 T4 时按当时的现尖另找，
**它已不在那个位置**；找不到就不再把它当作前置条件。

## 风险与回退

最先可能打红全量判词的是**换号错**（图 id 越界、两张图撞号）。判断是不是换号错，看三处：

1. `UnitOwnership` 行（`program.cpp:585-589`）的 `cross-segment` 与 `payload graph refs` 是否从 0 变非 0；
2. 是否有 id 越界的诊断；
3. GIR / 金样里的图 id 是否与今天一字不差（段四第 4 条校验）。

回退：保留"每单位一个 builder"的切分不动，把 link 换号关掉、退回单 builder 编号——今天的行为由
`builder.h:371-373` 保证（一个 context 一个计数器，编号天然不撞）。