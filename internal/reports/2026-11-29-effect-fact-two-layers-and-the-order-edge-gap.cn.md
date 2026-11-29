# 效应事实：两层答的不是同一件事，以及缺的那条顺序边

2026-11-29。车道 `lane/effect-facts-cut-2`，树 `D:\Projects\Camel-wt\effect-facts-cut-2`，起点
`69e7f024837c03db3d2a736bee038b41651f721a`（`git status --porcelain` 空）。

这份页记一次**测到底、判不成立、回滚**的读数，以及由它定出的下一件的规格。它不是提案：
第 1~4 节的每个数都是跑出来的（同一棵树、同一条命令、`tier fast`、`[TREE] clean: 0 before, 0 after`），
第 5 节只写规格，不含实现。

判据来自 `internal/plans/2026-11-29-next-12h.cn.md:24` 第 6 项（**效应事实只有一份**）与
`docs/design-principles.cn.md` 3.3「纯 = 不写；读是依赖，不是效应」。

## 1 缺陷：同一个算子上，两层给相反的答案

`state:get` 是标准库里最干净的例子：它读一个盒子的内容，不写任何东西
（`src/stdlib/state.cml:44`：`get::<T>(r: Ref<T>) => T uses r`，没有 `panic`）。

`camel inspect --ops` 把两层并排打在同一行（`src/kernel/core/module/introspect.cpp:170,248,284`：
`purity` 读表、`clause_pure` 读记录）。改前那一行原文：

```
OPERATOR {"module":"state","name":"get","uri":"state:get","with":0,"norm":1,
"purity":"effectful","signature":"(r: Ref<T>) => T uses r",
"accesses":[{"class":"handle","name":"state::Ref","binding":"norm 0","mode":"read"}],
"accesses_declared":true,"record":true,"uses_stated":true,"clause_pure":true,
"external":false,"may_fault":true,"cost_stated":false,"cost":1,
"semantics":{...,"resources":"read handle state::Ref norm 0 whole; result may_alias 0","algorithm":""}}
```

`"purity":"effectful"` 与 `"clause_pure":true` **同时出现**。两层答的不是同一件事：

| 层 | 判断处 | 这条算子上的答案 | 依据 |
|---|---|---|---|
| 算子表层（`purity`） | `src/kernel/core/operator_semantics.cpp:299-311`（`OperatorSemantics::effect()`），映射在 `src/kernel/core/operator_table.cpp:96-115`（`traitsOf`：`.pure = facts.effect() == Effect::Pure`） | **effectful** | `effect()` 把“纯”读成 `resources->none()`（**什么都不碰**）；`get` 有一条 `Read handle state::Ref` 就不纯。而 `src/stdlib/state/module.cpp:200` 的 `table.declare("state", {…{"get", false}…})` 又把 `declaredEffect` 定成 `Effectful`，`external()` 于是短路为真 |
| 记录层（`clause_pure`） | `src/kernel/ops/include/camel/ops/operator_record.h:481-490`（`Record::pure()` = 声明了、且不写、且没有外部效应/函数值/分配） | **pure** | `.cml` 的 `uses r` 只列了一条读 |

**必须有一层错。** 按 3.3，错的是算子表层：纯是“不写”，不是“不碰”。两层对同一句话给两个答案，
就是 `internal/reports/2026-11-28-refactor-2-one-effect-fact.cn.md` §2.2 说的“两处各自只读自己那份数据的
‘没有写’”——那份页定为 D-1128-265：**两层要读同一句判定**。

## 2 把那一层改成“不写”，50 条绿转红

改了 4 处（diff 135 行，**未提交**，见 §6）：

1. `src/kernel/include/camel/core/resource_semantics.h`：新增 `sem::ResourceSpec::declaresNoWrite()`
   —— 一次判定“不写”：无 `allocates`、无 `externalEffect`、无 `functionOperand`、`accesses` 里没有
   `sem::writes(mode)` 的。与 `none()`（什么都不碰）并列，注释写明两者是不同的问句。
2. `src/kernel/ops/include/camel/ops/operator_record.h:481-490`：`Record::pure()` 改调 `declaresNoWrite()`
   （原来自己把四项写一遍）——**同一句判定**，两层从此不可能互相矛盾。
3. `src/kernel/core/operator_semantics.cpp:299-311`：`effect()` 的纯条件从 `resources->none()`
   改成 `resources->declaresNoWrite()`。
4. `src/stdlib/state/module.cpp`：`get` 移出 `declare` 的纯度表，改 `table.set("state:get",
   {.pure = true, .mayFault = false})`，注释重写为“读不写 ⇒ 纯；顺序是足迹的事；读不会故障（3.9）”。

改后同一行读数（同一条 `inspect --ops`）：

```
"purity":"pure", …, "uses_stated":true, "clause_pure":true, "external":false,
"may_fault":false, …, "faults":[], "resources":"read handle state::Ref norm 0 whole; result may_alias 0"
```

`purity` 从 `effectful` 变 `pure`，`may_fault` 从 `true` 变 `false`，两层首次一致。

**三面逐名差（同树、同命令、`tier fast`，总数与 known 不变：3752 / known 8）**

| 读数 | 命令 | fail | 红名 |
|---|---|---|---|
| 改前 | `feat/compile,feat/linear,feat/trans` −Tier fast −Jobs 8 | **18** | 基线 18 条（`canonical_pairing`、`cml_var_holding_a_lambda`、`dump_after_each_pass`、`every_generator_writes_source_the_parser_reads`、`loops.grad_loop_collect`、`macro_body_effect_stage`、`passes_never_run_json`、`region_roots.writing_freedom_of_two_writes`、`stated_mean_axis_answered_by_the_engine.nvm`、`stream.interval_loop_not_materialised`、`sync.pure_call_has_no_edge_to_the_statement_beside_it`、6×`transpose_loop_escape.*`、`transpose_runs_a_loop_rounds_backwards.nvm`） |
| 改后 | 同上 | **68** | 基线 18 + **新红 50**（下表） |
| 回滚后 | 同上 | **18** | 与改前**逐名相同**（new 0 / gone 0） |

新红 50 条，全是“读与写同一个盒子交错”的程序，全在引用族：

```
ref.one_box_two_names.{nvm,fvm,jit,prl}   ref.one_box_two_names_order
ref.array_element.{default,nvm,fvm,jit,prl}
refwrite.shapes.{default,nvm,fvm,jit,prl}
callback.write_through_parameter.{nvm,fvm,jit,prl}
callback.write_through_parameter_opt.{nvm,fvm,jit,prl}
callback.captured_handle_through_the_optimizer.{nvm,fvm,jit,prl}
captured_write_order.{default,fvm,inline,inline_fvm,jit,macro,macro_fvm,macro_inline,
                     macro_jit,macro_opt,macro_opt_jit,macro_simplify,macro_tf,opt,simplify,
                     simplify_tf,tf}
argument_order.{default,fvm,jit,nvm,opt,opt_jit}
```

注意形状：红的几乎都是**后端**（`.nvm`/`.fvm`/`.jit`/`.prl`）条目，而不是 `.opt` 单独的条目——
这是“**顺序丢了**”（读被搬到写前面，跑出旧值），不是“被折叠合并了”。§3 给出机制。

按车道判据，**绿转红立刻停**：这一改动没有提交，树已回到 `69e7f02483`，探针文件全部删除。

## 3 核心：第五项的正控不成立

`internal/reports/2026-11-28-refactor-2-cut-2-write-set.cn.md` 定的验收是
「有 `set` 不可摆、没有 `set` 可摆」——可摆性的**第五项** `noAccessToWrittenResource`
（`src/kernel/facts/facts.cpp:1443`：`!readKeyIsWrittenInThisValue(view, node, log)`）应当把
“上游有写的读”钉住。

三个只差“写在哪”的程序（`test::facts_compare` 的 `answers_row`，`oper=state:get`）：

| 程序 | 改前 | 改后 | 应该 |
|---|---|---|---|
| `r = ref(1); get(r)`（无任何写） | `free=0 kept=1` | **`free=1 kept=0`** | `free=1` ✅ |
| `r = ref(1); set(r,2); get(r)`（**写在上游**） | `free=0 kept=1` | **`free=1 kept=0`** | **`kept=1`** ❌ |
| `r = ref(1); get(r); set(r,2)`（写在下游） | `free=0 kept=1` | **`free=1 kept=0`** | `free=1` ✅ |

**第二行就是“纯的读 + 可折叠 ⇒ 顺序丢了”的证据**：上游明明有一个写，第五项没有把它钉住。
所以 50 条红不是巧合，也不是“纯度判定了错”，而是**读-写冲突没有一条 ORDER 边**（§5）。

为什么第五项看不见那个写 —— `readKeyIsWrittenInThisValue`（`src/kernel/facts/facts.cpp:1372-1409`）
**扫的是整个值的所有 OPER 节点**（`for slot < view.nodeSlotCount()`，逐个问
`otherRecord->declaresWrite(&access.resource)`），**不是**上游闭包。它在“写在上游”的程序里应当返回 `true`
⇒ 第五项应为 `false` ⇒ `kept`。它没有。这条我**没有查到底**（下一步应当先把它查清：是 `set` 的记录在
那一刻还没有 `uses` 子句，还是 `declaresWrite` 的资源名/类比对不上，还是这条普查走的是另一条路径），
但无论哪一种，**普查读出来的 `free=1` 与 50 条红都指向同一个结论：今天没有别的东西在保这条顺序。**

## 4 副发现：探针面本身也可能在说谎

同一个“写在上游”的程序跑 `camel inspect --fact core.arrangeable`，只落了 **2 条** fact：

```
{"kind":"core.arrangeable","anchors":[{"graph":"root","node":0}],"value":"freely arrangeable",…}
{"kind":"core.arrangeable","anchors":[{"graph":"root","node":1}],
 "value":"not pure, external effect, may fault, may not terminate, reads a resource a write reaches",…}
```

一个 5~6 个节点的程序只有 2 条 fact，而其中一条的 `value` 文本
（`reads a resource a write reaches`）与普查对同一个 `state:get` 给出的 `free=1` **相互矛盾**。
两种可能：fact 只对“被问过”的 anchor 落（`inspect` 打印的是已经存在的，不是重新算的），
或者这条文本不是 `state:get` 节点的。**未查到底，记在这里**：读 `core.arrangeable` 时不能默认
“没有 fact 行 = 没有缺陷”。

## 5 顺序边：现状与规格（只出规格，不实现）

### 5.1 现状：`appendOrderDependency` 没有判据，判据在别处

`GraphDraft::appendOrderDependency`（`src/kernel/runtime/draft.cpp:2310-2321`）是**机械**动作：
去重后 `setOrderInputs(id, inputs + predecessor)`。**它不带任何判据**——问“这两个节点之间要不要一条
ORDER 边”的代码不在它里面。

它的调用点都是“**把已经存在的顺序重新铺一遍**”，不是“按冲突生成”：

| 调用点 | 做什么 |
|---|---|
| `src/kernel/runtime/draft.cpp:1857,1908` | 搬动/拼接节点时把原来的顺序接上 |
| `src/kernel/runtime/draft_inline.cpp:1876,1884,2441` | 内联时把被调者的顺序原样复制 |
| `src/stdlib/std/cxx/opt/generic/generic.cpp:867` | 规则改写的入口/出口 |
| `src/stdlib/tiles/src/region_outline.cpp:216` | 区域的顺序 |
| `src/stdlib/graph/txn.cpp:708` | 模块 API（`order_after` 一类） |
| `test/` 下 `src/stdlib/test/edges.cpp` 等 | 测试直接铺边 |

**建图器不经过它**：`linkNodes(LinkType::Order, from, to)`
（`src/compile/src/gir/builder_support.h:238`）→ `DraftGraphBuilder::link`
（`src/compile/src/gir/draft_graph_builder.cpp:337`）→ `GraphDraft::appendInput(DraftEdgeKind::Order, …)`
（`src/kernel/runtime/draft_construct.cpp:448`，去重后 `appendInputEntry`）。

### 5.2 `analysis.cn.md:79`「顺序边按冲突生成」在代码里的对应处

`docs/design/effects/analysis.cn.md:79`：「**顺序边按冲突生成**：同一资源上至少一方是写才连（原则 3.3）；
读与读不连；读之后的写连一条（现有，保持）；生成处只问分析，不自己判断纯与不纯。」

对应的只有一处：**`Builder::orderEffectsOnOneResource()`**
（`src/compile/src/gir/builder_resources.cpp:1212-1233`，唯一调用点
`src/compile/src/gir/program.cpp:1197`，在 `settleEffectfulGraphs`/`measureInferredResources` 之后、
图被编码之前）。它的实体是 `orderEffectsOnOneResourceIn`（同文件 `:1235-1440`），判据分四步：

1. **入口过滤**（`:1379`）：`if (!isEffectNode(graph, node) || !nodeTakesAnOrder(node)) continue;`
2. **同一资源**：`footprintOf(graph, id, &valueKeys)` → `resourceKeysOf`（`:1383-1417`）；
   句柄按“一个盒子一个键”`h…`，钉不住就 `unnamed`（`:1388-1393`）。
3. **冲突判据**：`sem::commute(previous.modifiers, previous.mode, key.mode)` 两个方向都真才不连
   （`:1327-1332`）——**读-读不连、读-写连、写-写看声明**，正是 79 行那句话，并且已经写好了。
4. **已有的路径不重复**：数据依赖、`orderedAlready`、区域序（`:1352-1360`）。

**缺陷就在第 1 步**：`isEffectNode`（`src/compile/src/gir/builder_diagnostics.cpp:188-252`）对 OPER 节点
答的是 `effectOf(uri) == Effectful || Undeclared`，即“**是不是效应**”，而排序要问的是
“**有没有和谁冲突的访问**”。`state:get` 一旦成为 `Pure`，`isEffectNode` 答 `false` ⇒ 它在 `:1379`
被跳过 ⇒ **读与写之间一条边都不铺** ⇒ 50 条红。而 `nodeTakesAnOrder`
（`src/compile/src/gir/builder_helpers.h:747-770`）这一关反而会通过：它对 OPER 节点问
`!operatorArrangeable(id).all()`，而 `get` 的第五项（`Record::accessesWritableResource()`，
`operator_record.h:499-506`，它问 `OperatorTable::mayBeWritten`，`operator_table.cpp:146-161`：
表里有没有谁写它读的资源——`set` 写 `state::Ref`）为假，
所以 `get` 仍然“不可自由安排” ⇒ **允许挂顺序边**。也就是说：**边是允许挂的，只是没人去挂。**

另一半证据：提交时的检查 **已经按冲突问**。`runtime::orderIncomplete`
（`src/kernel/runtime/resources.cpp:2263-2306`）用 `forEachUnorderedPair` + `NodeAccessTable`，
对“同资源、至少一方写、没有路径”的**任意访问对**（含读）报 `CommitCheck::Order`。
所以**同一个问题今天有两个答案**：检查器答“读与写要有一条路径”，建图器答“纯的读不参与排序”。
前端发布的图因此是“本来就不合检查”的，只是因为 `alreadyUnordered`
（`resources.cpp:2276-2282`：只有本次编辑新造的无序才拒绝）被**祖辈条款**放过——
这解释了为什么 50 条红表现为**运行期错值**，而不是编译期拒绝。

### 5.2.1 两张对照表：同一个问题，两边各怎么问

左表是**检查**（提交时，问“这条顺序缺了吗”），右表是**生成**（建图时，问“这条顺序边要不要铺”）。
中间一列只回答一件事：**同一个情形，两边结论一样吗**。

**左表：`runtime::orderIncomplete`（`resources.cpp:2263-2306`）**

| # | 问什么 | 代码 | 判据 |
|---|---|---|---|
| L1 | 哪些节点进入配对 | `:2169-2173` | 图里每个节点，只要 `table.of(ref).none()` 为假 —— **有访问就进，读也算**（`none()`：无访问、无分配、无外部效应、无函数值） |
| L2 | 在哪个区域配对 | `:2175-2192` | 节点在自己所在的判定区域，并作为“区域拥有者的成员”出现在外层区域；纯注解区域被 `judgedRegionOf` 穿透 |
| L3 | 哪个区域算 | `:2142,2195` | 只看本次提交**触碰过**的区域（`touchedRegions`），范围外的对不判 |
| L4 | 一对算不算 | `:2213` | 至少一边“为本次触碰的节点作答”（owner 也算） |
| L5 | 去重 | `:2225` | owner 与它代表的成员是同一个效应，不配对 |
| L6 | 冲突吗 | `conflictOf` `:1182-1218` | 同一资源（`compatible`）+ **至少一方写** + 别名可达（`mayAlias`/`anyValue`/ambient）+ 区域重叠（`regionsOverlap`） |
| L7 | 声明允许换序吗 | `:2243-2246` | `sem::commute` 双向都真才豁免（`unordered` 只让写换写） |
| L8 | 已经有路径吗 | `:2247-2250` | `orderedBefore`（数据/同步/顺序/门）有路径就豁免 |
| L9 | 祖辈条款 | `:2276-2282` | 编辑前就无序的一对不拒绝 |
| L10 | 结论 | `:2302` | 以上都不豁免 ⇒ `CommitViolation{check=Order}` |

**右表：`Builder::orderEffectsOnOneResourceIn`（`builder_resources.cpp:1235-1440`）**

| # | 问什么 | 代码 | 判据 |
|---|---|---|---|
| R1 | 哪些节点进入配对 | `:1379` | `isEffectNode(graph,node) && nodeTakesAnOrder(node)`；`isEffectNode` 对 OPER 节点 = `effectOf(uri) ∈ {Effectful, Undeclared}`（`builder_diagnostics.cpp:249-251`）——**纯的读不进** |
| R2 | 在哪个块配对 | `:1243,1287-1291,1425-1438` | `controlRegionOf` 的块 + 向外每层区域拥有者（与 L2 同形，连“owner 站在外层”都一样） |
| R3 | 哪个块算 | —— | 全图的块都走：建图时**没有“触碰范围”这个概念**，整张图都是新的 |
| R4 | 一对算不算 | —— | 块内同一资源键的所有先前访问（同键即算，没有 L4 的“谁作答”） |
| R5 | 去重 | `:1294` | `from != stands`（与 L5 同义） |
| R6 | 冲突吗 / 允许换序吗 | `:1327-1332` | 同一资源键上 `sem::commute` 双向都不真 ⇒ 连边（**L6+L7 在这里合成一条，判据同源**） |
| R7 | 已经有路径吗 | `:1352-1360` | 数据依赖、`orderedAlready`、区域序有路径就不连（与 L8 同义） |
| R8 | 祖辈条款 | —— | 无：建图器不认“编辑前” |
| R9 | 结论 | `:1361` | `linkNodes(LinkType::Order, …)` 铺一条 |

**中间列：同一情形，两边结论一致吗**

| 情形 | 左（检查） | 右（生成） | 一致？ |
|---|---|---|---|
| `set(r,2); get(r)`：写、读同一个盒子，写在先 | L1 进（`get` 有访问）、L6 冲突（一方写）、L10 ⇒ **要求一条路径** | R1 **不进**（`get` 纯 ⇒ 不是效应）、R9 ⇒ **不铺边** | **❌ 不一致**——这就是 50 条红的形状 |
| `get(r); set(r,2)`：读在先 | 同上，L6 冲突 ⇒ 要求路径 | 同上，R1 不进 ⇒ 不铺边 | **❌ 不一致**（同一格） |
| `get(r); get(r)`：读读 | L6 不冲突（无写）⇒ 不要求 | R6 `commute` 双向真 ⇒ 不连 | ✅ 一致 |
| `println(1); println(2)`：两个外部写 | L6 冲突（ambient 同资源）⇒ 要求路径 | R1 进（Effectful）、R6 连 | ✅ 一致 |
| 同一 `var` 的两次写 | L6 冲突，但通常由**版本/数据边**满足 L8 ⇒ 通过 | R1 进、R7 见数据路径 ⇒ 不连 | ✅ 一致（两边都靠数据边） |
| 不同分支臂里的两个写（永不同时跑） | 按区域配对，臂内不配对 ⇒ 不要求 | 分块记录 ⇒ 不连 | ✅ 一致 |
| owner 与它区域内节点的同一个效应 | L5 不配对 | R5 `from != stands` 不连 | ✅ 一致 |
| 声明 `unordered` 的两个写 | L7 豁免 | R6 豁免 | ✅ 一致 |
| 编辑前就无序的一对 | L9 放过 | ——（无此概念） | 不适用 |
| 纯算术 / 无任何访问的节点 | L1 不进（`none()`） | R1 不进 | ✅ 一致 |
| `state:set` 自己（写盒子） | L1 进、L6 与读冲突 | R1 进（非纯）、R6 连 | ✅ 一致 |

**结论**：两边的**判据是同源的**（`sem::commute`、资源/别名、区域重叠、`orderedBefore` 一一对应），
所以这不是“两套判据”，是**同一套判据、两个入口，其中一个入口多问了一句“这是不是效应”**。
中间列只有一格是 ❌：**纯的读**。W1 落地后 R1 变成“足迹里有访问”，就等于从左表 L1 借那一句，
两表逐格对齐；届时前端交出的图**第一次**能通过 L10，而不是靠 L9 的祖辈条款被放过。
这也是为什么这件该由决策者裁而不是由实现者裁：**它不是在加判据，是在删一句多问的话。**

### 5.3 规格

**W1（必要，已证）**：把排序的入口判据从“是不是效应”换成“足迹里有没有访问”。

- 改哪一处：`src/compile/src/gir/builder_resources.cpp:1379` 的那一行入口过滤。
- 加什么判据：参与排序 ⟺ `footprintOf(graph, id)` 拿到、且它至少有一条访问（读或写）；
  `Effectful`/`Undeclared`（说不出资源）照旧参与，`unnamed` 照旧保守。
- 不改什么：`isEffectNode` **不动**——它还在 `builder_diagnostics.cpp:296,331,362,1286,1761` 五处
  回答“这个节点是不是效应”（未执行语句的警告、诊断），改它会改那些读数；W1 只在排序这一处换问句。
- 判据不需要新写：`sem::commute`（第 3 步）已经区分读-读/读-写/写-写。

**W2（怀疑，未证）**：`mayBeRecomputed`（`src/kernel/core/operator_table.cpp:364-377`：
`declaredEffect != Undeclared && effect() == Pure && foldable && !macro && …`）在 `effect()` 变纯后
会把 `state:get` 判成“可以提前算/可以合并”。它的读者是 CSE/DCE/fold
（`src/stdlib/std/cxx/opt/generic/rewrite.cpp:83-90`、`screen.cpp:81-84`）、`src/kernel/runtime/graph.cpp:2050`、
`src/stdlib/graph/read.cpp:617`（`may_be_recomputed` 查询）。这一处**也该问第五项**，
否则“纯的读”会被合并/复制。但这次 50 条红的形状（后端条目、`.opt` 单独的条目没红）说明
**主要机制是 W1，不是 CSE**；W2 是真缺陷但不是这次红的直接原因，应该一起定，不要分开做。

**风险**：

- 会**不会再造出 50 条红**：不会以同一方式（那股红的成因正是“边没了”）。但 W1 会让纯读节点进入排序，
  凡是断言“某个纯节点周围没有 ORDER 边”的读数都可能在**新边**上变：已经点名的候选是
  `sync.pure_call_has_no_edge_to_the_statement_beside_it`（基线 18 条红之一，本来红）与
  `argument_order.*` / `captured_write_order.*`（这次的新红，属“该有的边被补上”那一类）。
  兜底：`record()` 在 `:1418-1421` 对“足迹里没有任何访问键”的节点 `continue`，
  纯算术节点不会因此长边。
- 会不会**改语义**：不会。79 行说“读之后的写连一条（现有，保持）”，W1 是把“读在写前”的另一半也铺上，
  两个方向都是 3.3「同一资源自动有序」的现有规定；`nodeTakesAnOrder` 已经允许。
- 会不会**改检查器**：不会。`orderIncomplete` 已经是冲突判据，W1 之后前端交出的图**第一次**能通过它，
  而不是靠 `alreadyUnordered` 的祖辈条款。

**一条能在基上跑的判据（今天就是绿的，且与纯度无关）**：
`test/plans/feat/compile/ref.plan.toml:629` 的 `ref.one_box_two_names_order`。
它跑 `camel inspect --gir`，断言 `read_then_write` 的一段里有一条 `state:get → state:set` 的 ORDER 边、
`write_then_read` 有一段 `state:set → state:get`，而 `param_and_fresh`（盒子里是自造的）**一条都没有**。
这条判据在基上绿、在我的改动下**红**（它在 50 条里），所以它正好是“边还在不在”的那把尺子：
W1 落地后它必须回到绿；`state:get` 变纯这件事落地后它仍必须绿。
配套的语义正控仍是 §3 那张表：只读程序 `free=1`、上游有写的程序 `kept=1`。

## 6 尺子：`ref.write_then_read_is_kept`（已落地，改语义之前先有的那条）

`test/plans/feat/compile/ref.plan.toml` 末尾新增一条 entry：拿
`test/cases/compile/ref/refwrite_dead_arm.cml`（两个函数，各自的盒子都**先写后读**）跑
`test::facts_compare`，断言普查里 `oper=state:get` 那一行 `free === 0`、`kept === nodes`、`nodes >= 2`。
这是 §3 那张表的**答案形式**：某条写在值里，读就不能自由安排。

三次读数（同一棵树、同一条命令 `-Plan test/plans/feat/compile/ref.plan.toml`）：

| 读数 | 该文件 | 本 entry | 本 entry 的失败信息 |
|---|---|---|---|
| 基上（本页 §2 的 4 处改动**不在树里**） | `total 80, pass 80, fail 0`，`RUN_EXIT=0` | `[PASS]` | — |
| 负控（把 §2 那 4 处改动用 `git apply` 贴回树、只跑这一个文件） | `total 80, pass 69, fail 11`，`RUN_EXIT=1` | `[FAIL]` | `no read of a box a write reaches is freely arrangeable: FACTS_COMPARE answers_row node_kind=oper oper=state:get nodes=2 free=2 kept=0 no_fact=0` |
| 回滚 `src/` 后重跑 | `total 80, pass 80, fail 0` | `[PASS]` | — |

所以这把尺子在基上绿、在那条会让顺序丢掉的改动下**红**、回滚后回绿——它量的正是"读还在不在写的前后"。
负控跑完 `git checkout -- src/` 已经还原，树里只剩这条 plan 改动（§2 的 4 处仍然**未提交**）。

§3 那张表的三行里只有第二行（上游有写 ⇒ `kept=1`）在基上是绿的，也只有它能写成断言：

- **上游有写 ⇒ `kept=1`**：绿，能写。上面这条 entry 就是它。
- **只读 ⇒ `free=1`**：基上是 `kept=1`（今天靠"`get` 不纯 + 可能故障"钉住），**这是纯度那件卡的目标态**，
  现在写成断言就是一条必红；所以它留在 §3 的表里当目标，等那件卡落地时才成为断言。
- **下游写 ⇒ `free=1`**：同上，基上是 `kept=1`，同属目标态。

也就是说：**W1 的尺子已经有了，纯度那件的尺子要等纯度那件**。两者不要混在一张 entry 里，
否则第一条语义改动一落地就会把另一条的断言推红。

## 7 材料与口径

- 改动 diff：`D:\Temp\efffact-attempt.diff`（135 行，4 个文件：`resource_semantics.h`、
  `operator_record.h`、`operator_semantics.cpp`、`state/module.cpp`）。**未提交**，也不进树；
  负控用的 LF 版本在 `D:\Temp\efffact-attempt-lf.diff`（`git apply` 需要 LF，`Out-File` 存的是 CRLF）。
- **`(dirty: N files)` 不一定脏**（2026-11-29，给所有读 `[provenance]` 的人）：本树
  `core.autocrlf=true` 且 `.gitattributes` 对 `*.toml` 写 `text=auto eol=lf`。在这种组合下，
  一个**内容完全相同**的文件只要被重写过（例如用 `Add-Content` 追加后行尾变了、或从 blob 逐字节重写），
  索引里的 stat 缓存就过期，`git status` 会报 ` M`、`git diff` 却为空。
  表现就是读数里的 `dirty: 1`：**先跑 `git add -- <path>` 刷新（内容没变则暂存区无差异、HEAD 不动）
  再取读数**，不要因为这一行去回滚源码。今晚合并位那两次 `(dirty: 1 files)` 值得按这条核一遍
  （已知一次是 `.camel-build-ccache.log`，不是源码）。
- 探针（已删，不进树）：`test/cases/probe/efffact_read_only.cml`、`efffact_written.cml`、
  `efffact_written_upstream.cml`、`test/plans/probe/efffact.plan.toml`。
- 读数日志：`D:\Temp\efffacts-base.txt`（18 条基线）、`D:\Temp\efffacts-after1.txt`（68）、
  `D:\Temp\efffacts-rollback-clean.txt`（18，`[TREE] clean: 0 before, 0 after`）、
  `D:\Temp\efffact-ruler-1.txt`（80/80）、`D:\Temp\efffact-ruler-neg.txt`（69/11）、
  `D:\Temp\efffact-ruler-2.txt`（80/80）。
- 口径：`pwsh -NoProfile -File internal/tools/camel-remote.ps1 -Path <tree> -Plan
  'test/plans/feat/compile,test/plans/feat/linear,test/plans/feat/trans' -Tier fast -Jobs 8 -NoGpuWatch
  -QueueOnTreeLock`；每次读数带 `[provenance] tip <sha> | binary built …`；`dirty` 不为 0 的读数不当读数用
  （回滚后第一次读数是 `dirty: 1`（宿主 ccache），重取了一次 `dirty: 0` 的那条才是这里的数）。
- 结论：这件**不推进实现**（决策者裁定 C）；真正要做的下一件是 W1（+W2 一并定），
  它的规格是 §5，验收是 §5.3 的两条判据；其中"边还在不在"那一半可跑，§6 已落地。