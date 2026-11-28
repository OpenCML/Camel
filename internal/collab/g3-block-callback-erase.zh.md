# 块里回调的一次编辑为什么排在 commit 之后：两个句柄，两个资源键

`D-1128-129`（格 3「edit/view 块写法」）。这一页记的是我这次量的三件事：**"补一条体→commit 的链边"
这个修法（下面叫 B）量下来一条边都没建出来**；**缺的不是链边**；以及**真正缺的是什么**。将来那笔
修复从这一页起。三条读数都在 `D:\Projects\Camel-wt\hdr-channel` 的 `lane/c4-round-source@1611cd0310`
（= `origin/integration@35c115adbd` + 5 笔）上量的，探针已删，命令与原文在本页内可复算。

## 一句现象

把 `examples/case-study/edits.cml` 的 `drop_print` 写成块写法、`erase` 写在回调里：

```cml
export func drop_print::<F>(p: F) => F! sync {
    return edit d = p {
        let prints = draft_nodes(d)->filter<is_print>
        prints->foreach<func (n: Node) => void {
            erase(n)
        }>
    }
}
```

跑 `std::nvm`，`erase` 报的是**草稿已经没了**：

```
edits.cml:121:13: [Error]: An error value reached the exit of 'main' without being handled:
InvalidArgument: Invalid argument of 'graph.erase': the draft was committed or aborted already
```

同一份树、换成块里的一条**直接**语句（`replace`，`edits::break_rate`）就是好的：提交被执行、由校验
按语义拒（`GraphInvalid … passes a Linear as ordinary argument 3 of 'train', which takes a float`）。
⇒ **问题只落在"回调里的编辑"这一类**。

## 一、B 是什么，以及它量下来的结果：一条边都没建出来

B = 让 `commit_of` 依赖**块体执行完成**（exec 节点），而不是依赖"最后一条写着的语句"：

- `src/compile/include/camel/compile/gct/tree.h`：侧表 `chainTailAfterBlocks_` + `setChainTailAfterBlock` / `chainTailAfterBlockOf`
  （块节点是 32 字节，事实放树边，和 `blockHeadModules_`、`whenClauses_` 同一个理由）；
- `src/compile/src/gct/builder_expr.cpp`：块体的 `execNode` 打标；
- `src/compile/src/gir/builder.cpp`：EXEC 处理末尾，打标块的 `res` 成为链尾（下一条语句从块**完成**接上）；
- `src/compile/src/gct/tree.cpp`：`Tree::clone` 把标记带到泛型实例化的副本 —— 第一轮**没带**，`edits::drop_print`
  是 `::<F>` 泛型的，块在实例化时被克隆，按节点指针查的侧表当场丢失，所以第一轮连"有没有效果"
  都测不出来；补上 clone 才是这一节的读数。

读数（`std::gir`，两次都 `BUILD_EXIT=0`，探针 `block_reads_draft.cml` 的块闭包图 `__g_63__`）：

| | 改动前 | 改动后 |
|---|---|---|
| 文件大小 | 11861 B | **11861 B** |
| run | `20261128_151100_81240_l8s0` | `20261128_152009_4056_7ndt` |
| 落盘时间 | 15:11 | 15:20:34 |

**两轮 DOT 没有变化**：文件大小相同（11861 B），`commit_of` 的入边逐条相同。严格的说法是
"**入边没有变化**"，而不是"逐字节 diff 过"——两次 fetch 落在同一个路径
（`test/results/fetched/fail/g3_gir/probe.g3_gir_block/stdout.txt`），前一份被后一份覆盖，
没有留下两份可 diff 的文件；要逐字节判定，下次把两次 fetch 落到不同文件名再比。
`commit_of`（`N10`）的入边改前改后都是：

```
N07 -> N10 [label="2|0", type="NORM"];      // 草稿那一个实参
N06 -> N10 [label="1|1", type="NORM"];      // 头那一个实参
N07 -> N10 [label="0|0", type="CTRL"];
N0D -> N10 [label="ORDER", type="ORDER"];   // 资源走查给体内一条语句的
N07 -> N10 [label="SYNC", type="SYNC"];     // 链边
```

⇒ **不是"边建了被调度忽略"，是 B 一条边都没建出来。**

## 二、为什么 B 必然无效：链边本来就在

同一份 DOT 里 `N07 -> N10 [SYNC]` 就是那条链边：**commit 已经排在它前面那条语句之后**。所以
"commit 抢在块体前面跑"这个假设本身是错的 —— 它没抢。

B 想补的那条边**已经在**，`erase` 却仍旧落在 commit 之后，这说明缺的东西不在"链"这一层。

## 三、缺的是什么：回调里的编辑不在那条链上，而且它是一个**不同的资源键**

回调 `func (n: Node) => void { erase(n) }` 是**另一个图的执行**，不是块体那条语句列表里的一条语句。
它到达草稿是**经节点句柄** `n` 到的；而"这次的草稿"这条资源的键是**句柄值本身**：

`src/kernel/include/camel/core/resource_semantics.h:71-73`（原文）：

```
    /// A value with identity a handle type declares (`#resource type Stream<T>`); the resource's
    /// name is the declaring type's qualified name, and the value node tells one handle from
    /// another (design effects plan 3.2). Two handles of one declaration are two resources.
    Handle,
```

于是：

- `commit_of(draft, over)` 的访问键 = **草稿句柄值**（`d` 这个名字读到的那个 `Graph`）；
- 回调里 `erase(n)` 的访问键 = **节点句柄值**（`n` 这个名字读到的那个 `Node`）。

**两个键，两个资源**，资源走查（`src/compile/src/gir/builder_resources.cpp` 的 `orderEffectsOnOneResource`
那条路）不会给它们之间建边 —— 它不知道这两个键说的是同一次编辑。这就是**整个结论的支点**：
`erase` 落在 commit 之后不是链没接上，而是**没有任何一处知道"它们是一件事"**。

> **更正（`D-1128-145`，2026-11-28，决策者裁）**：上面这一节的支点**读窄了**。
> `resource_semantics.h:71-73`（"Two handles of one declaration are two resources"）说的是
> **`Ref` 类资源句柄**，**不是节点句柄**；而 `D-1128-72` 已经裁过"**从草稿读出的句柄上的读写
> 都是对草稿的访问**" ⇒ **资源是那个草稿，不是句柄的值**。所以上面的"两个键"不是设计给的
> 结论，而是**当前实现的键推导与那条裁决不一致**——它是缺陷，不是语义。修法（`D-1128-145`）：
> 把 **`kDraft` 类访问的键推导改成"这个句柄所属的那个草稿"**。这一节原文保留，因为它记的是
> 我当时的读数；结论以这条更正为准。`resource_semantics.h:71-73` 的文字与 `Ref` 行为**不动**。

## 四、A 是什么（以及为什么车道不实现）

**A** = 给"这一次编辑"一个**资源身份**：经这次编辑的任何句柄（草稿句柄、节点句柄、关系/算子句柄）
到达草稿的访问，都落到**同一个键**上。做到这一点，回调里的 `erase` 与 `commit_of` 自动落在同一条
资源上，走查就会把它们排成"erase 在前、commit 在后"，**不需要**任何一条新链边。

**但这是语义定义**（"什么算同一个资源"），按 `AGENTS.md`「它列为未决的问题归语言作者；不要临时定」
归**语言作者/决策者**，**车道不实现**。B 已回退（补丁留档 `D:\Temp\g3-optionB.patch`，7106 B），
树上不留这半笔。

> **决策已下（`D-1128-145`，2026-11-28）**：A 不是未决问题——`D-1128-72` 已裁"从草稿读出的句柄上
> 的读写都是对草稿的访问"，所以**资源是那个草稿**，当前按句柄值分键是**实现缺陷**。本格
> `task-426` 做的就是把 `kDraft` 类访问的键改成"这个句柄所属的那个草稿"。四条硬边界：
> ① `resource_semantics.h:71-73` 的文字与 `Ref` 行为不动；② 验收含一条"两个 `Ref` 句柄仍是
> 两条资源"的读数；③ 不改 `txn.cpp:334-357` 的两层拒绝；④ 若"哪个草稿"无法从现有句柄推出
> （要句柄携带草稿身份＝类型/图形状改动），停下报决策者，不许自己造身份。

## 五、我自己读错的两条归因（写在这里，因为下一个读的人会重犯）

1. **`the value of the node is still read` 是语义拒绝，不是"顺序正确"的证据。**
   `probe.g3_erase` 那次报这句话，我据此说过"erase 跑在活草稿上" —— 但这条拒绝只说明 **erase
   执行了**（它到达了草稿的存活检查并过了），**不说明它排在 commit 之前**。要区分"活草稿"和
   "commit 之后"，唯一的判据是草稿没了的那句话（`the draft was committed or aborted already`）。
   另外那次探针 `before=3 / after=3` 也不是"删不动"：我要删的 `42.0` 常量在优化里被折叠掉了，
   **根本没有节点可删**，过滤器一个都没命中。
2. **`drop_print` 的拒绝原文从 "committed already" 变成 "anchors its graph"，** **不是 B 的效果。**
   那一次是我把 `examples/case-study/edits.cml` `git checkout` 回了**旧写法**（旧写法是直接
   `erase`，不经回调），删掉的是 exit anchor，于是报的是 anchor 规则。**归因读错，改过来记**：
   验证 B 必须**保持块写法**，否则量的是另一个东西。

## 六、这次量出的口径（21:00 那一格）

- `graphs(d)`：**绿**（`probe.g3_reads_draft` PASS：`nodes={} 3` / `graphs={} 1` / `answer= 1`）。
- `replace`：**绿**（块里 `replace` 把 `x + 1` 的常量换成 `add_constant(d, 7)`，提交后的函数
  `answer= 7`；`edits::break_rate` 也仍以"提交执行、校验按语义拒"通过）。
- `erase`：**红，原因 = A**（回调里的编辑与 `commit_of` 是两个资源键，见第三节）。

## 七、换底后的重测（2026-11-28 15:38，`D-1128-145` 的代价）

`lane/c4-round-source` 从 `14237e2607`（落后 106 笔）换底到 `origin/integration@8510132334`，
换底后 tip `44b2087cf1`，`git rev-list --count HEAD..origin/integration = 0`，`git status --porcelain`
为空。**第一至六节的读数全部是换底前那棵树上的**（保留，作对照）；下面是同一株探针在新树上的
重测，两条关键读数各一行：

| 读数 | 换底前（15:11 / 15:20） | 换底后（15:38） |
|---|---|---|
| `std::gir` 抓取文件大小 | 11861 B | **11861 B** |
| run | `20261128_151100_81240_l8s0` / `20261128_152009_4056_7ndt` | `20261128_153852_41300_b6uh` |
| `commit_of`（`N10`）的入边 | 见第一节五条 | **同五条，逐条相同**：`N07→N10 NORM 2\|0`、`N06→N10 NORM 1\|1`、`N07→N10 CTRL`、`N0D→N10 ORDER`、`N07→N10 SYNC` |
| 块写法 `drop_print` 的拒绝 | `edits.cml:121:13 … the draft was committed or aborted already` | **同一行、同一句**（`probe.r145_drop_print_nvm` FAIL，`edits.cml:121:13`） |

⇒ 换底没有改变这两条读数，第一节的结论在新树上仍然成立。

## 八、`D-1128-145` 的修法（`task-426`）：`kDraft` 类的访问不再按句柄值取键

### 改了什么（一处判定，两个入口）

- `src/compile/src/gir/builder_resources.cpp`：新增 `kDraftResourceName = "graph::draft"` 与
  `Builder::draftKeyOf`；**两处**把 Handle 访问变成键的地方（`readCalleeSignature` 的 `use.name`
  分支、`reachOfOper` 的 `access.resource.name` 分支）改成：**资源名是 `graph::draft` 时问
  `draftKeyOf`，否则仍走 `handleKeyOf`**（原样）。
- `src/compile/src/gir/builder.h`：`draftKeyOf` 的声明与原由。
- `draftKeyOf` 给出的键是**一个**（`"d"`）：一个 body 里所有 `kDraft` 访问读成**同一个**草稿。
  **为什么不用句柄值**：句柄是从草稿上取下来的**节点句柄**，它经过一次回调参数之后，"它属于
  哪个草稿"在编译期不可证（`nodes(d)` 的元素经 `filter`/`foreach` 的参数进来）；把
  `h<句柄值>` 当键正是这次那条红的来源。
- **没有动**：`resource_semantics.h`（`Handle` 类那段文字与 `Ref` 行为）、`txn.cpp:334-348` 的
  两层拒绝（见下"剩余挡板"）、`graph` 模块的资源声明。

### 读数（同一棵树，改前/改后）

| 读数 | 改前 | 改后 |
|---|---|---|
| 块写法 `edits::drop_print`（`train.cml`，`std::nvm`） | `edits.cml:121:13 … InvalidArgument: Invalid argument of 'graph.erase': the draft was committed or aborted already` | `edits.cml:121:13 … Invalid argument of 'graph.erase': the node anchors its graph (an exit, an output, a return or the end of a branch arm)` |

**这就是那条红转绿的那一半**：`erase` 不再撞"草稿已经没了"，它在**活草稿上**执行了，报的是
`txn.cpp` 的 anchor 规则（案例程序的最后一个 `println` 就是 exit anchor）。**这条 anchor 拒绝是既有
红（`D-1128-145` 之前就判过：`drop_print` 在 78 红表里 4 行），本格不动它**，所以
`examples.case_study.drop_print` 仍然红，红的原因换了。**卡上"由红转绿"这一条没拿到，账上照实记。**

### 剩余挡板：`eraseKernel` 的两层拒绝（`src/stdlib/graph/txn.cpp:334-348`，**边界③不许动**）

```cpp
// src/stdlib/graph/txn.cpp:334   /// Removes a node nothing reads the value of.
slot_t eraseKernel(ArgsView &, ArgsView &norm, Context &) {
    auto [transaction, ref] = draftOf(norm.get<Handle *>(0), "graph.erase");
    auto &draft             = transaction.edit();
    if (!camel::passes::generic::isReplaceable(transaction, ref)) {        // :337
        err::throwRuntimeFault(
            err::RuntimeDiag::InvalidArgument,
            "graph.erase",
            "the node anchors its graph (an exit, an output, a return or the end of a branch arm)");  // :341
    }
    if (!draft.normUsersOf(ref).empty() || !draft.withUsersOf(ref).empty()) {   // :343
        err::throwRuntimeFault(
            err::RuntimeDiag::InvalidArgument,
            "graph.erase",
            "the value of the node is still read");                        // :347
    }
```

改后 `drop_print` 撞的是第一层（`:341`），不是"草稿已经没了"。**而第一层挡的正是这条用例的形状**：
`edits.cml` 的 `drop_print` 要删的 `println` 是函数体最后一个语句 ⇒ 它就是 exit anchor ⇒
**这条用例的形状本身决定它不可能绿**（图里没有"既没人读又不是 anchor"的节点；唯一候选是
`add_constant` 造节点，那是 24:00 计划的"不做"项）。**所以本格没有给例子加节点**，这条用例
能不能绿、要不要换形状，归决策者。

### 保守口径：**过近似**，不是"每个草稿一个键"

`draftKeyOf` 把同一 body 的所有 `kDraft` 访问读成**一个**草稿，这是**编译期保守近似**，
**不是语义定义**：

- **方向**：过近似**只多 order 边、不会少**。两条本该有序的访问一定被排上；两条本可并行的
  访问可能被多排一条。
- **代价**：同一 body 里同时开两个草稿（两次 `open`，或一个 `open` 加一个从外面拿进来的草稿）
  会被**串行化**。单草稿 body（本轮全部用例）没有额外代价。
- **为什么只能这样**：节点句柄跨回调参数之后，它属于哪个草稿在编译期不可证；要按草稿分开就
  得让句柄携带草稿身份 = **类型/图形状改动** —— 那是 `D-1128-145` 边界④的"停下报决策者"，
  本格没有造这个身份。若决策者裁"必须按草稿分开"，那时才轮到改类型/形状。

### 边界②的读数：两个 `Ref` 句柄仍是两个资源

探针（已删）：`state::ref(1)`、`state::ref(2)`，各写各读，`std::gir` 的 ORDER 边**只有三条**：

```
N05(state:set a) -> N08(state:get a)   ORDER   同一个 ref：写在前、读在后
N07(state:set b) -> N0A(state:get b)   ORDER
N09(:io/println) -> N0B(:io/println)   ORDER   console
```

**两条 `state:set` 之间没有 ORDER 边**（`N05` 与 `N07` 不相连）⇒ 两个 `Ref` 句柄仍是两个资源；
`std::nvm` 与 `std::fvm` 都 `[PASS]`，输出 `10` / `20`。

### 范围读数：`feat/modules/graph*` + `arrangeable_families`

167 条，`pass: 163, fail: 4`，四条是
`types_and_node_kind`、`node_kinds_match_the_graph`、`outline_delivers_the_graph_it_makes`、
`outline_delivers_a_graph_the_bytecode_vm_can_compile` —— 四条**全部**在
`internal/collab/modules-baseline-before-two-bits.tsv` 里标为基线红（`yes`）⇒ **相对基线没有新增红：基线红 4 条、新增 0（甲 ∅、乙 ∅）**。
## 九、批 21 退回后的重做（2026-11-28 16:2x，换底到 `origin/integration`）

**本页七、八两节的 run id 是换底前的**（`44b2087cf1` / `68e91faf79`，base `8510132334`）。批 21 退回后
本枝换底到 `origin/integration` 尖端（`71d1567483`，八笔全部原样接上，无冲突）⇒ **那些 run id 现在
指不到当前树上**，本节是换底后的读数。

### 批 21 的 12 条 `rules.*` 红：是我第一笔，且只那一笔

逐笔 bisect（`test/plans/feat/modules/rules.plan.toml`，174 条）：

| 树 | `[SUMMARY]` |
|---|---|
| `origin/integration` 底（`71d1567483`） | `total: 174, pass: 174, fail: 0` |
| 只加第一笔 `137cdc510c`（"查询读草稿"） | `total: 174, pass: 162, fail: 12` —— 与批 21 逐名相同的那 12 条 |

⇒ 12 条红由**第一笔**引入，与后面七笔无关。

### 原因（读出来的，不是猜的）

那笔为了"查询不许被 pass 重算/挪走"，把 39 个查询算子从 `{"name", true}` 改成 `false`，而那张表
是**纯度**表：`declare(..., false)` 让 `declaredEffect = Effect::Effectful` ⇒ `effectOf` 答
`Effectful`（临时打印：`Oper graph:constant effect=3`，`Effect=3` 即 `Effectful`）⇒
`SemanticDiag::EffectInRuleCondition` 拒掉一切"条件里读草稿"的规则
（`when_rules::isZeroConst` 的 `constant::<int>(n)`；连带 `rules_quant` 6 条与
`poison:modules.rules_quant:*` 3 条，因为同一个库）。

**修法（第一版错了，决策者驳回，这里是最终版）：不加任何新声明。** 第一版我给这 39 个算子加了一条
`declareUnfoldable`（+48 行）—— 决策者一句话驳回：**"它是第二份真相"**。"遍能不能在遍里先替它算出来"
不是一项新声明，是**已有声明推出来的**：结果只由输入决定才能先算，即纯、不故障、**不读可能被写的资源**
（可摆的第五项）。于是：

| 改哪里 | 改成什么 |
|---|---|
| `graph/module.cpp` | 39 个查询的纯度**恢复 `true`**（与底相同）；`readsDraft` 的 `Read` 声明**原样保留** |
| `operator_table.cpp`（声明自检第 2 条） | "纯 ⇒ 不许写"，不是"纯 ⇒ 不许触及"。读是依赖（149），读只读资源不掉 pure（750），`covers` 早就把纯目标读成"不写"而不是"不命名" |
| `opt/generic/rewrite.cpp` `isPureOper` | 取次序边的节点不许先算/合并/挪走 —— 那条边**就是**编译器给这次读排的位置（第五项）；已提交图的句柄取不到草稿键、图里也没有它的写者 ⇒ 无边 ⇒ 照旧先算 |

`git grep -n declareUnfoldable -- src/stdlib/graph` = **0**。（`-- src test` 不是 0：那条 API 本来就
在 `operator_table.{h,cpp}`，用它是 `rewrite/module.cpp` 与 `tiles/src/module.cpp`，都在我这一笔之前。）

### 换底后的读数

| 计划 | 读数 |
|---|---|
| `feat/modules/rules` | `total: 174, pass: 174, fail: 0`（在整层 2096 条那一轮里逐名核过：`rules.*` 无红） |
| `feat/modules/rules_quant` | 6/6 `[PASS]` |
| `mm/gc_poison_sweep` 里的 `poison:modules.rules_quant:*` | 3/3 `[PASS]` |
| `feat/parse/frontend` 的 `frontend.ast_record` | `[PASS]`（**金标没动**） |
| `feat/modules` 整层 | `total: 2096, pass: 2068, fail: 20, skip: 4, known 4` —— 20 条**全部**在 `internal/collab/modules-baseline-before-two-bits.tsv` 里（逐名核过）⇒ 新增红 0 |
| `feat/examples` | `total: 124, pass: 119, fail: 4, skip: 1`，4 条就是 `case_study.drop_print.{nvm,fvm,jit,prl}`（anchor，等入口降级那张卡），其余无红 |

### 探针没有进仓库

`137cdc510c` 把 5 个探针用例和 2 个探针计划一起提交了，批 21 因此多了 `probe.block_erase`（在
`block_edits` 绿、在 `block_reads_draft` 红，同名两计划矛盾）等条目。**探针不进仓库**：本格的提交里
把它们连同两个计划一起删掉（`3eb562a052`）。
## 探针与复算

探针五个文件（`test/cases/probe/editview/g3_erase.cml`、`g3_replace.cml`、
`test/plans/probe/g3_blocks.plan.toml`、`g3_examples.plan.toml`、`g3_gir.plan.toml`）**已删**，
不进仓库。`D-1128-145` 换底后的重测用 `test/plans/probe/r145_gir.plan.toml` 与
`r145_drop_print.plan.toml`；第八节的两条读数用 `t426_refs.plan.toml` / `t426_refs_gir.plan.toml`
与 `test/cases/probe/t426_two_refs.cml`（**全部已删**）。复算用的命令与上文同形：

```powershell
pwsh -NoProfile -File .\internal\tools\camel-remote.ps1 -Path . -Plan '<plan>' -Tier fast -Jobs 2 `
  -NoGpuWatch -SlotWaitSeconds 900 -QueueOnTreeLock `
  -FetchFile 'fail/g3_gir/probe.g3_gir_block/stdout.txt' -FromThisRun
```

`-FetchFile` 必须与产生该失败的**同一次** `-Plan` 调用一起用 `-FromThisRun`：另起一次调用会得到
`the run did not write …`，白跑一轮（这条已进 `camel-lane` skill）。

### 新增用例：`fold` 不许先把草稿的查询算出来

`test/cases/opt/generic/fold_draft_query.cml`（三条计划项，都在 `feat/opt/generic`）：

| 计划项 | 断言 |
|---|---|
| `fold_draft_query.reference` | 不带遍运行：`before {} after {} 1 2` —— 草稿编辑前后的 `nodes(d)` 不一样 |
| `fold_draft_query.fold` | 同一个程序跑 `std::cxx::fold`，同一份输出（折叠没有替它先算） |
| `fold_draft_query.graph` | `std::jgir` 读图：`graph:nodes` 还在（查询没被答案掉），旁边的 `1 + 2` 已经是 `DATA 3`（**不是把判定整体关掉**） |

那 39 个算子的名字只写在用例的注释里（决策者的原话：要列就列在用例里，不进新表）。
AST 金标**重录**（`-UpdateAstHashes`，4732 个文件、新增 1 行），没有手改。

### 一处改断言文案（元层，已报）：`resources.plan.toml` 的 `pure_touches`

声明自检第 2 条从"纯 ⇒ 不许**触及**"改成"纯 ⇒ 不许**写**"以后，那条**拒绝**还在（它的例子声明的是
`cellWrite`，一次写），只有期望里的规则名字必须跟着规则改：`'a pure operator touches no resource'` →
`'a pure operator writes a resource'`。**拒绝行为未变**：断言的前半段 `startsWith('rejected:')` 原样，
被拒的样例没换、没放宽，`pure_touches_none accepted` 也原样。这一行属元层，已单列报 Lead 记账；
决策者若不同意，回退这一行即可，不牵动任何代码。

## 现尖（2026-11-29，`faaedbec4d`；本枝换底后 `2165d1934d`）

本页里的 `71d1567483`、`total 174`、`total 2096`、`total 124`、`批 21` 这些数是**当时的尖**的读法，
不跨尖沿用。现尖裸读：整层 `feat` 快层 `[SUMMARY] total: 9894, pass: 9705, fail: 127, skip: 26,
known failures: 36`；本枝换底后同命令 `total: 9894, pass: 9706, fail: 126, skip: 26, known 36`，
逐名 `Compare-Object` **新增 0、消失 1（`frontend.ast_record` 转绿）**。`feat/modules/resources`
在现尖裸读与本枝上都是 `total: 6, pass: 6, fail: 0`；`feat/opt/generic` 两侧都是 `total: 121,
pass: 120, fail: 1`，红名同为 `fold_cast.failing_fails_at_run_time`。