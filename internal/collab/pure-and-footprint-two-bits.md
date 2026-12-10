> 本页并入旧页 `feat-opt-four-reds-delivered.md`（旧名保留，供检索）。

**原文页与行数**：`collab/pure-and-footprint-two-bits.md`（131 行，其中正文 130 行） + `collab/feat-opt-four-reds-delivered.md`（90 行，其中正文 89 行） = 221 行；本页 230 行 = 各旧页正文照搬 219 行 + 结构 11 行（页头、标题、行数对照、每节的节标题与导语、空行）。

# 一位拆两位：`pure`（承诺）与 footprint（足迹）


> 决策者 `D-1128-120`：这是 **CC 主线**，排在所有非 CC 活前面；CC 稿 `02-overview.tex:29` 讲的就是 view/edit 块，"块体读不到草稿"这件事不成立稿子就不成立。
> 本页是**三个车道共用的契约**：改之前先读这一页，改完对着"四类读者"一节核自己有没有读错位。

## 0 一句话

**`pure` 是一位、被四类读者用，而它们要两个不同的答案。** 所以拆成两位，**每一位只有一个出处**：

| 位 | 名字 | 回答什么 | 出处（唯一） |
|---|---|---|---|
| ① | **承诺** `pure` | "这个算子的子句**声明了**它不写任何资源、也不碰程序外" | `src/kernel/ops/include/camel/ops/operator_record.h:482` 的 `pure()` —— **按 `D-1128-111` 改**：由 `uses.stated() && uses.value.none()`（"没有任何访问"）改成 `uses.stated()` **且下面四条同时成立**：<br>(a) **没有一条 `mode != Read` 的访问**（不写）；<br>(b) **每一条访问的资源都是程序内的**：`ResourceClass::Handle` 的资源，或那两类只读资源 `graph`、`spelling`；<br>(c) **不分配**（`uses.value.allocates` 为假）；<br>(d) **不依赖程序外**（`uses.value.externalEffect` 为假、`uses.value.functionOperand` 为假 —— 跑一个函数值等于跑它没说的访问）。<br>**只看 (a) 是不够的**：读文件、读控制台**也是 `mode Read`**，"没有写"会把它们判成纯。`none()` 与"没有写"**不是一回事**：读只读资源的算子今天被 `none()` 判成不纯，这正是要拆掉的那一位；而"读到程序外"按 (b)**仍然不是纯** |
| ② | **足迹** `accessesWritableResource` | "这次调用访问的资源里，**有没有一个资源会被写**" | 新读法，两半各一个出处：<br>(a) **哪些资源**：算子自己声明的 accesses（`Record::uses` 的每一条 `ResourceAccess`）<br>(b) **那个资源会不会被写**：`mayBeWritten(Resource)` —— 由**所有**声明里 `mode != Read` 的 access 算出来的一个全局答案，**不是按类硬编码**（不许写死 `graph` / `spelling`） |

**关键区分（这是全部症结）**：`graph`、`spelling` 这类**只读资源永远不会被写** ⇒ 读它们的节点**仍然可摆**。读草稿（一个**可写**的 `Handle`）的节点不可摆，但**仍可丢弃、仍可重算**。`ResourceClass::Handle` 同时覆盖草稿与只读 handle，**所以"可写"不能从类上静态得出**，只能从"谁声明了写它"得出 —— 这就是 ②(b) 必须是一个全局扫描、而不是一句 `cls == Handle` 的原因。

## 0b 一处必须跟着动的旧检查（否则新形状自相矛盾）

`src/compile/src/gct/builder.cpp:1218` 今天是：

```cpp
if (clause->pure() && !clause->uses().empty())   // 声明写了 pure，却带了 accesses ⇒ 诊断 + throw
```

这条的前提是"纯 = 没有任何访问"。按新的 ①（纯 = **没有写**），"声明了 `pure` 且只读一个永远不被写的资源"是**合法且正是我们要的**，所以这条检查要改成**只拒绝"声明了不写、却声明了写"**（按新定义这类子句自相矛盾），而"读只读资源"**必须放行**。同一段的 `UsesPromiseViolated`（`:1260-1276`，查 var 参数）照旧保留。

改完 `pure` 的承诺由两处共同保证：**声明面**（本条检查）与**实现面**（`UsesPromiseViolated`）。**不许**为了让它绿把 `pure` 收回去。

## 1 四类读者，各读该读的那一位

| # | 读者 | 今天读什么 | 应当读 | 落点 |
|---|---|---|---|---|
| 1 | **声明语言的承诺**（规则库里"纯调用能否出现在条件里"） | `pure()` | **① 不变** | `src/compile/src/gir/builder.cpp:1214-1231`（`PureAndUses`，`:1218-1219`）；诊断 `builder_diagnostics.cpp:1799` / `:1884`，字串 `messages/semantic.cpp:1188` |
| 2 | **效应摘要 / `is_pure` 查询** | `pure()` | **① 不变** | `operator_record.h:479` 的 `effect()`、`:482`；查询侧 `src/kernel/graph/read.cpp:577-594` |
| 3 | **`Arrangeable` 可摆性** | `pure()`（当第五项用） | **② 新读法** | `src/kernel/facts/include/camel/facts/arrangeable.h:60-82`（第五项 `noAccessToWrittenResource`）＋ `src/kernel/facts/facts.cpp:1018-1055`（`terms.pure` 保持 `record->pure()`、**新项**填 ②）、判定 `facts.cpp:1333`；消费者 `builder_helpers.h:749-795`、`builder_resources.cpp:1343`/`:1376`、运行期 `graph.cpp:231` |
| 4 | **签名发布**（`pure` 的调用发布**空签名**，读根本不进节点） | `pure()` 当"能不能省掉签名" | **① 判"它不是 effectful"，但签名要照 footprint 里声明的 accesses 发** —— **不许再因为 `pure` 就发空签名把读丢掉** | `src/compile/src/gct/builder.cpp:1218-1231`（`pure` 发布空资源集那段）、`builder_resources.cpp` |

**第 4 类是本轮真正要动的地方**：它今天用"纯"当"没有资源可写"的代理，于是**纯算子读资源这件事在节点 footprint 里消失了**，顺序边因此建不起来。改成"按声明的 accesses 发布"，读才进节点，块体里的读才看得见。

## 2 判据（三格接力，今天不收口也要今天开足）

- **① 的定义按第 0 节改**（`D-1128-111` 的四条：不写、资源是程序内的、不分配、不依赖程序外），**改完之后不再重开**。
- **① 的反例判据（各一条，缺一条不算做完）**：
  - **`pure` 而声明了写一个资源 ⇒ 被拒**（`builder.cpp:1218` 那段收窄后的检查，报 `PureAndUses`）；
  - **`pure` 而读一个程序外的资源 ⇒ 被拒**（读文件 / 读控制台，`mode` 是 `Read` 也不算纯 —— 这是"只看 `mode != Read` 不够"的那条反例）。
- **② 的判据**：`mayBeWritten(Resource)` 与 `accessesWritableResource()` 各**只有一个出处**；`git grep` 证明没有第二处在推导同一件事（列清单：找到的每一处，要么收进、要么写明为什么不是同一件事）；块体三例（`edit d = f { … }` 里读得到值）转绿；**"pure 但读一个只读资源"的节点仍可摆**要一条读数；**"pure 但读一个可写资源"的节点不可摆**也要一条读数。
- **甲/乙/丙**：按 `feat/modules` 层基线（`fail 29 / known 1`）＋ **75 表 141 名**逐名判；**每条甲写一句"为什么被 pure 变意思打到"**；**旧法期望的改用例，真回归的修实现，不许为让它绿改语义**。
- `lane-editview-a` 手上那两笔（`63845ee572` 读声明 + `45f096735c` 体-序）**保留、但不宣称修好块体**。

**② 的两条读数（第五项接线后，在 `lane/arrangeable-two-bits@85101c529b` 上取；底 `origin/integration@97755d51e8`）**

**现场（承诺真、足迹假、仍可重算）**：`test/cases/loops/edges.cml` 的 node 13
```
FACT {"library":"facts","kind":"core.arrangeable",...,"anchors":[{"graph":"root","node":13}],"value":"reads a resource a write reaches",...}
```
理由串**只有**这一项 —— 若 ① 承诺为假，`toString` 会先打 `not pure`（逐个列出不成立者），所以这一行同时是"`pure` 仍为真"的读数；同一用例四个后端全绿（`loops.edges.nvm/.fvm/.jit/.prl` PASS）⇒ **"不可摆"不妨碍它被丢弃、被重算**。

**读只读资源仍可摆：语料里无实例；一条临时探针给出答案后已撤，不进仓库。** 探针读数（模型格，临时声明 `graph:probe_reads_graph` / `graph:probe_reads_draft`，跑完即撤）：
```
PROBE graph:probe_reads_graph pure=true  awr=false writes=false outside=false n=1 accesses=[ambient/graph read]
PROBE graph:probe_reads_draft pure=true  awr=true  writes=false outside=false n=1 accesses=[handle/graph::draft read]
```
⇒ **同一类资源的两个实例给出不同答案**（`awr=false` vs `awr=true`），答案来自**声明**（`mayBeWritten`）而不是资源类。

**以下是"语料里为什么没有实例"的现场（扫过一遍，成立）**：把 `test/cases` 全 4200 个 `.cml` 用 `camel inspect --fact core.arrangeable` 扫过，只得到上一条"仅第五项不成立"的节点；`camel inspect --ops` 显示**当前标准库被声明的可写资源只有 `graph::draft`（`class: handle`，`mode: rmw`：`graph::erase`/`add_constant`/`add_param`/`commit`）与 `profiler`（`class: ambient`）**，语料里**没有"读一个没人写的 `handle` / `graph` / `spelling`"的算子**（`src/stdlib/graph.cml:72 resource spelling readonly` 这类只读资源**有声明、没有算子读它**）。⇒ 第五项**目前只会因为"读草稿"而为假**；"读只读资源仍可摆"这条**等有人写出那样的算子**，取第一例的现成命令：
```
camel inspect --fact core.arrangeable <case>
```
（事实转储在 `inspect` 子命令下；`camel --fact …` 在 run 语法里是 unknown option。）**不为了凑读数造临时用例** —— 那是第二份真相。

**代价（消费者一侧，已另派一格）**：`test/cases/modules/tiles/resident_cpu_block.cml` 变红（`GpuScopeUnsupported: '#gpu' scope 'step'`），走 `src/stdlib/tiles/src/region_outline.cpp:155-167` 的 `keepsOrder` —— **"要保顺序"被当成了"留在 `#gpu` 作用域里"**，而这是两个问题。判定 **真回归、不是旧法期望**，**修在消费者**（`lane/gpu-scope-placement`），不在事实层。

## 3 不归这条线的一格

**编 stdlib 库时 prelude 的导出表整个为空（连 `map` 都取不到）** —— `rules` 那 5 条与 `schedulers` 编不过的根，**单开一格修**，不要并进这条主线。

## 4 台账

三版读数与四类读者的行号见 `internal/collab/pure-one-bit-four-readers.md`（含 `Compare-Object` 少 `-IncludeEqual` 时"丙恒为 0"那条教训）。

`2026-11-28` **第五项接线**（`lane/arrangeable-two-bits@85101c529b`，底 `origin/integration@97755d51e8`，两笔：`c8ae83150f` 模型格 cherry-pick + `85101c529b` 第五项）：`arrangeable.h` 五项齐全（`noAccessToWrittenResource`），`facts.cpp` 的 `terms.pure = record->pure()` **原样未动**、新增 `terms.noAccessToWrittenResource = !record->accessesWritableResource()`，`andTerms` 跟着加、`toString` 打 `reads a resource a write reaches`。`BUILD_EXIT=0`、`dirty 0`；capacity 18/18、compile 2734/2718/13、modules 2093/2057/**28**（基线 27，+1）。对 75 表 141 名：**甲 1 / 丙 40 / 乙 0 / 未跑 101**，覆盖 4845 条（`feat/compile` 114 计划 + `feat/modules` 85 计划 + `feat/mm/capacity`）。**甲那 1 条 = `resident_cpu_block`，真回归，修在消费者**（见 §2 末）。

`2026-11-28` **一条通用的读数规则（`D-1128-132`，不针对某一族）**：**一张红表只是同一选法的基线**。晋级表是"全快层"那个选法（含计划自己声明的风险抽样）；**点名计划文件**会把那份计划**整份跑**（`--tier` 不参与），`-Tier all` 与 `daily-all` 那张表是整份跑的选法 ⇒ **选法不同就不能相比**。**比红之前先确认两边选法相同**：同层同目标对晋级表，点名计划文件对 `daily-all` 表或同树基线。已写进 lane skill 的读数那节。apply 到现场：`mm.gc_poison_sweep` 在晋级表里 3 条红（抽样）、整份跑 42 条（`57838d1f3c`），两个数并存不矛盾；"多出来的 35/38 条"因此不是新红。

## 5. `pure()` 的读者全量清点（2026-11-28，`4d6bad8d80` 基准）

宽匹配 127 处、真 `.pure()` 调用 **30 处**。按"它问的是承诺还是足迹"分四类。

### 5.1 问"设备/作用域能不能跑"的那一族：7 处，**全部读承诺**（第五个读者）

| 位置 | 写法 | 后果 |
|---|---|---|
| `tiles/src/graph_regions.cpp:332-342` | `touchesNothing(oper) = record->pure() && !record->external()` | 一族的总闸 |
| `tiles/src/graph_regions.cpp:166` | `regionRoots` 里 `!touchesNothing` | 区域根随承诺变 |
| `tiles/src/graph_regions.cpp:371-372` | `deviceCapable = operations().count(oper) && touchesNothing` | 设备能力随承诺变 |
| `tiles/src/graph_regions.cpp:384` | `gpuRefusal` 里 `!touchesNothing ⇒ 忽略` | 拒绝理由随承诺变 |
| `tiles/src/census.cpp:61` | `operatorSurface`：`!touchesNothing ⇒ gap` | **`resident_cpu_block` 印的就是这个** |
| `tiles/src/region_outline.cpp:586` | host 边界判定 `!touchesNothing` | 段划分随承诺变 |
| `tiles/src/region_outline.cpp:155-174` | `keepsOrder`：`nodeIsFreelyArrangeable ⇒ 丢顺序边`（经 `facts.cpp:1333` 的 `all()`，pure 项 = `facts.cpp:1032`） | 顺序边随承诺变 |

病根：`facts.cpp:1032` `terms.pure = record->pure()` —— **承诺被"可摆性"直接当答案用**。

⇒ 只改 `touchesNothing` 一处不够：它上面 5 个调用点，下面还有 `census.cpp:61` 与 `region_outline.cpp:586` 两个直接消费者。**"改完还有任何一处由 `record->pure()` 决定设备/域"就是堵了一个洞、开着六个。**

**2026-11-28 进展（`lane/gpu-scope-placement@9c5fce1323`）**：`touchesNothing` 已改成读足迹 —— `!record->external() && record->uses.value.none()`。两个边界被独立推过（只读核对，没起构建）：

- **未声明子句的算子**：`Record::external()`（`src/kernel/ops/operator_registry.cpp:86-91`）先用 `!uses.stated()` 返 `true` ⇒ `touchesNothing` 仍 `false`，**保守留在 host** —— 没有因为不再读 `pure` 而变宽。
- **声明了读、读程序内资源**：`external()` false、`uses.value.none()` false ⇒ `touchesNothing` false ⇒ 不进设备侧。**"读一个资源也是设备没有的地方"**，这个答案正是 `census.cpp:61` / `deviceCapable` 那几条红要的。

⇒ 上表七行里**前六行已随 `touchesNothing` 一处一起改到足迹**（它们都经它），**只剩最后一行 `keepsOrder` 仍经 `Arrangeable.all()` 的 `pure` 项（`facts.cpp:1032`）**，那一项归 405 的第五项。**所以"第五个读者"现在只有一个入口，而它要的本来就是"没读到写得到的资源"，不是"没写"。**

### 5.2 混合：拿"有没有 accesses"核对"纯不纯"的 4 处（第三处出处的候选）

`pure` 一旦是"不写"，**声明了读的纯算子会被判矛盾或被拒**：

- `compile/src/gir/builder.cpp:1218` `pure && !uses.empty()` ⇒ `PureAndUses`
- `compile/src/gir/builder_modules.cpp:558` `written.pure() == (declared 空)`
- `kernel/core/operator_table.cpp:1022-1024` `traits->pure && !r.accesses.empty()` ⇒ "a pure operator touches no resource"
- `compile/src/gir/builder_when.cpp:2291` `!resources.pure()` ⇒ 拒绝折叠

### 5.3 问承诺但**决定发布**：改读足迹会变答案

`builder.cpp:1222`、`builder.cpp:1415`（`pure` ⇒ 发布空签名）。

### 5.4 纯承诺、改读足迹也不会变

`builder_diagnostics.cpp:242/284/1075/2147`、`introspect.cpp:284`、`resource_semantics.cpp:802`、`text.cpp:104/318/321`、`graph/read.cpp:587/595`、`pass.cpp:1131`、`cml.cpp:1429/1434`、`tiles/compiler.cpp:461`。

### 5.5 代码里已有的两处"不写"范本（第四条口径不该是第三套说法）

`sem::covers`（`resource_semantics.cpp:614-620`）已经在做"承诺 = 不写 ⇒ 只问 source 写不写"；`runtime::Effects::pure()`（`runtime/effects.h:40`）= `!external && !writesVariables`。**共享判定函数复用这两处的形式。**

## 交付：`feat/opt` 的四条红——**三种不同的"旧"**，加一处新的登记 —— 旧页 `collab/feat-opt-four-reds-delivered.md`（90 行，下文原文照搬）
同一机制的落地记录：`pure` 位从“看节点”变成“问事实”之后，`feat/opt` 的四条红分三类处置；第四条缺的是登记，不是断言。


一句话：四条红**没有一条是代码坏了**。三条是用例停在一个已经不存在的前提上（库搬了家、语法换了写法、
钉子停在旧行号），一条是判据从"看节点"变成"问事实"之后**负例必须先把图登记进事实存储**。

读数：`feat/opt` 由 `1501/1497/4` 变为 **`1501/1501/0`**（同一 1501 个名字，零新增、零转新红）；
`feat/compile -Tier fast` 保持 **`2763/2744/13`**（13 条逐名相同）。

## 一、四条红分三类，改法各不相同

| 用例 | 改前读数（原文） | 旧在哪一类 | 改法 | 改后 |
|---|---|---|---|---|
| `opt.writings.greedy_fusion_reads_no_writing` | `[stderr] no stdlib/std.cml or lib/std/std.cml above …/test/cases/opt/writings`，`stdout` 为空 | **从来没跑起来**：`repository_root` 的标记停在库搬进 `src/stdlib` 之前 | 标记加 `src/stdlib/std.cml`；随后又露出三层：`.in` 的签名写法、`std::jgir` 之后缺 `std::nop`、读数被入口函数的值污染 | 2/2 |
| `opt.writings.two_effects_wall_clock` | 同上（同一处 `repository_root`） | 同上 | 同上；`print`→`println`、读数取程序第一行 | 2/2 |
| `fold_cast.failing_fails_at_run_time` | `[INFO] expected diagnostic RuntimeDiag::RuntimeError, line 13, column 13`；实际 `fold_cast_fails.cml:15:13: [Error]: … conversion to 'f32[3, 2]' failed: the array has shape [2, 3]` | **旧期望从未成立**：pin 设于转换还在第 13 行时，`weights()` 拆成三行后转换落到 15 行，pin 没跟 | `expect_diagnostic_line` 13→15，用例注释 "(line 14)"→"(line 15)" | 121/121 |
| `order_edge_on_a_pure_node_is_refused` | `EDGES accepted`（期望 `EDGES refused` + `is on a pure node`） | **判据变成事实**：`nodeTakesNoOrder` 问的是 `facts::nodeIsFreelyArrangeable`，而事实只对有 store 的图作答；负例的图是现焊的、没告诉过任何 store ⇒ 检查从沉默里读出"这节点要顺序" | 把 `bad` 图按改写的登记方式登记一次，再交给封存检查 | 19/19 |

前三条是"旧"：旧布局、旧写法、旧行号——旧期望**从来没有在新树上成立过**，所以它们既不是回归，也不该按
"它以前绿过"去找那一笔。第四条不同：**断言一个字都不用改**，它要的事实是真的（`nodeIsFreelyArrangeable`
对纯节点为真），缺的是把被检查的图**放进能回答这张图的那一层**。

## 二、第四条的机制（为什么"登记"是修法，不是绕检查）

- 判据在 `src/kernel/runtime/graph_edges.cpp#checkOrderEdges`：`nodeTakesNoOrder(graph_, edge.user)` 为真即拒。
- `nodeTakesNoOrder` 读的是事实：`src/kernel/runtime/graph_edges.cpp#nodeTakesNoOrder` 调
  `camel::facts::nodeIsFreelyArrangeable`。
- 事实只对有 store 的图作答：`src/kernel/facts/facts.cpp#storeHolding`，冻结图不在任何 store 里时就 `nullptr`，
  于是 `nodeIsFreelyArrangeable` 一律答 false（"不可自由安排"⇒"它要顺序"）。
- 冻结图永远拿不到"草稿式"的 store：`graphIsDraft` 是 `dynamic_cast<GraphDraft>` 判的
  （`src/kernel/runtime/graph.cpp#graphIsDraft`），一张 `GCGraph` 不可能被认成草稿。
- 改写的编码图**绑进程序之前**就是这么登记的（`src/kernel/runtime/draft_session.cpp` 里对
  `Context::noteUnboundRuntimeGraph` 的调用），理由与这里相同：后面的读图者会问它的事实。
  负例的图走同一个入口，一行：`src/stdlib/test/edges.cpp#EdgesOrderPureTestPass` 里
  `context_->noteUnboundRuntimeGraph(bad);`。

## 三、它现在**真的在拒**（复核，不是重复贴上一次的结论）

1. **发射点唯一**：`is on a pure node, which nothing orders` 在 `src/`、`test/` 里只有一处——封存检查那一句
   （`src/kernel/runtime/graph_edges.cpp#checkOrderEdges`）。计划里的同名串是判据本体，不是第二处发射。
2. **逐字读数**（`tip ca6762f283`，干净树，`binary built 2026-11-29T08:23:55+08:00`）：
   ```
   ORDER wrote=1
   ORDER frozen_edges=0
   EDGES refused: Runtime graph 'test$order_pure' breaks its edge invariants (1 violation(s)):
     graph 'test$order_pure': order edge 1 -> 0 is on a pure node, which nothing orders
   ```
   `1 -> 0` 是 `pred=1, user=0`：被排的是那个常量的 `Data` 节点，正是规则要拒的那一端。
3. **去掉那一行就变回接受**（同一棵树、同一颗二进制口径下的改前读数）：`ab3e4ee260` 上同一用例打印
   `EDGES accepted`。这条配对是"检查真的被走通了"的证明——不是断言放宽，也不是消息凑巧出现。
4. **`ORDER wrote=1` / `ORDER frozen_edges=0` 一个字没改**：编码器仍然丢掉这条边，负例的另一半还钉着。

## 四、台账：一张卡关闭

**"`feat/opt` 无活读数"关闭。** 原先记的是：这条负例是唯一一条证明"封存检查会拒纯节点上的顺序边"的读数，
它哑了 ⇒ 该规则没有活读数。现在它以 `EDGES refused … is on a pure node` 活着，`edges.plan.toml` 19/19。
往后比这条规则时，按"它有没有打印这句拒绝"比，不按"计划整体绿不绿"比。

## 五、边界

- **内核零改动**：`graph_edges.cpp`、`facts.cpp`、`graph.cpp` 一行未动。唯一落在 `src/` 下的是测试支撑 pass
  `src/stdlib/test/edges.cpp#EdgesOrderPureTestPass`（`test::` 名字空间的遍，编进 stdlib 模块）。
- 这类边界按**是否改内核语义**判，不按目录判；交回里点名文件与函数，并写明内核零改动。
- 用例侧没有放宽任何一条断言：三处改期望都带语义迁移依据（布局迁移、`=>` 写法迁移、pin 的过期行号），
  第四处连期望都没动。

## 六、提交与读数

```
01c02c51cb  test(opt): the two writings cases run again, on the tree as it is laid out today
8772a76dd0  test(opt): the failing conversion's pin follows the conversion to line 15
ca6762f283  test(opt): the pure-node case announces its bad graph, and the seal check refuses it again
```

```
feat/opt                    total 1501, pass 1501, fail 0        （改前 1501/1497/4）
feat/compile -Tier fast     total 2763, pass 2744, fail 13       （与基线逐名相同，含 6 条 known）
edges.plan.toml 19/19    generic.plan.toml 121/121    writings.plan.toml 2/2
```

`feat/opt` 那一格是在四笔改动全部落地后的尖端上量的（`731dba61c4`；本页的提交在它之后，只增删这一页，不碰测试与源码）：

```
[provenance] tip 731dba61c49455c0b57eb0f509206a92853114cd | binary built 2026-11-29T08:25:50+08:00
             | tree /home/zjwei/camel-work/effect-facts-cut-2 | tier fast | jobs 16
[TREE] clean: the run left nothing under the checkout (git status --porcelain -u normal: 0 before, 0 after)
```

同一命令末尾自动追加的 `check-doc-links` 在本树上是**既存红**：`benchmarks/rq1/mandelbrot/README.cn.md`
的两条引用把行号当引用（`fs.cml` 与 `prelude.cml` 各一条），这两笔检查与这四笔无关——四笔在 `benchmarks/`
下零改动，这一页也没有引入任何行号引用。读到 `exit 1` 时按"计划 `RUN_EXIT=0` + checks 里那一条"分开看。

