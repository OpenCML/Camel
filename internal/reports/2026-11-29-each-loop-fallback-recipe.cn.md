# 收集式 LOOP 的配方：把一次「推导式冲突」的回落写成可交付的步骤

**类型**：实现配方（不改语义，只记录第二笔要动的 API、顺序与两个已知的坑）。枝
`lane/process-trace-field-domain @ 209b19b480`（基 `2a0696d8ac`）。第一笔（kernel 判定）已落、构建
`BUILD_EXIT=0`；本页是第二笔施工前的地图，**判据一条都还没验**。

**结论（一句）**：**回落不是把 EACH 节点换一种画法，而是「扔掉一次草稿、按收集的形状另造一个
LOOP」**——扔的部分（`eraseNode` + `retireRegion`）与造的部分（端口、初值、append、区结果、
`attachLoopParts`）各有现成的 API，但**没有任何一条 API 允许把 `EachBody` 区改成 `LoopBody`
区**（`setRegionKind` 全树 0 命中），所以旧区只能标 `Dead`、新区另起。

## 0 判定与施工的分界

- **判定**（第一笔，已落）：`roundsConflictWithItself(AccessMode)` 一行是判据；kernel 的
  `roundsConflict(program, graph, owner)` 供提交期使用；编译侧在建图期拿 `footprintOf` +
  `resourceKeysOf` 取同一批访问、调**同一个** `roundConflictsWithItself`。
- **施工**（第二笔）：`visitEachNode` 建完两臂后（`builder_control.cpp:2987` 之后、`addRegionEachNode`
  之前）取一次判定，冲突则走本页的步骤。

## 1 判定落在哪一行（编译侧取访问的形状）

`resources.cpp` 的 kernel 函数吃的是冻结图；编译侧手里只有 draft，**没有 `GCGraph`**。所以编译侧不调
`roundsConflict`，而是自己 supply 访问：

- 遍历 `[first, draft.nodeSlotCount())`，`first = min(体臂 firstNode, 条件臂 firstNode)`（**绝不能取 0**：
  0 会把整张图扫进来，一切皆冲突）；
- 每个节点 `footprintOf(currGraph_.get(), id, &valueKeys)`：`nullopt` ⇒ **算冲突**（不可放置）；
  `ResourceKeys::unnamed` ⇒ **算冲突**（`anyOf`，保守，不报错）；
- 每个 `ResourceKey`：`roundConflictsWithItself(key.mode)`。

实测（`--comprehension each`，nvm，探针挂在 2988 处）：
`[inc(x) for x in [1,2,3]]` ⇒ `writes=0`（保 EACH）；`[shout(x) for x in [7]]` ⇒
`[25:kind10:aconsole:1]`（Func 节点上的非读访问，**判得出**）；`[bump(v) …]` ⇒ `writes=0`
（写外层 `var` 是数据边，不是资源访问，**看不出来**——归 W6）。

## 2 扔的部分（顺序不能换）

```cpp
auto &draft = currGraph_->transaction().edit();
for (draft_node_ref_t id : made) {                 // made = 判定时收集的区间内节点
    if (draft.containsNode(id)) draft.eraseNode(id);   // 先扔节点：它们还指着旧区
}
draft.retireRegion(condPart->region);              // 条件区先，体区后（内外关系）
draft.retireRegion(bodyPart->region);              // 下标 kind 变 Dead、残留节点交给外区
```

- `retireRegion(id, keepRegion=false)`（`draft.h:1217`）：**结束这个区**并把仍在其中的节点交给外区。
  两个旧区一个都不能省：条件区和体区是**两个**区（`visitEachNode` 分别 `setRegionOwner(…, 0)` 与
  `(…, 1)`）。
- 先 `eraseNode` 再 `retireRegion`：`eraseNode` 会重新挂接区（`draft.h:352,885,1033`），顺序反了会留下
  指向已结束区的节点。
- **断言只写能拿到的事实**：`旧区 kind == Dead`、`新区 kind == LoopBody`、旧区节点不再被引用。
  **不要**断言 `nodeSlotCount` 回到标记值、**不要**断言区 id 连续（`rollbackTo` 不回收区 id、
  `nextBodyId_` 也不回收，断言它会把正确实现判错）。

## 3 造的部分（收集式 LOOP 的最小形状）

1. **值类型**：`Type *valueType = ArrayType::create(resultType)`（`resultType` = `bodyPart->exitType()`，
   与 EACH 的值同一类型）。
2. **初值**（空数组的形状照 `loop_driver.h:183` 的 `::Array::create(space, arrayType, 0)`，
   数组类型就是第 1 步的 `valueType`）：
   ```cpp
   const slot_t empty = camel::core::rtdata::toSlot(
       ::Array::create(camel::core::mm::autoSpace(), tt::as_ptr<ArrayType>(valueType), 0));
   node_handle_t initial = currGraph_->view().ref(
       currGraph_->edit().materializeStaticValue(empty, valueType));
   ```
   （写静态值是 **edit**，读回节点是 **view**，两步分开是 `:2840` 的注释说的。）
3. **节点**：`node_handle_t loopNode = currGraph_->addRegionLoopNode(camel::core::LoopKind::For, valueType);`
   （`LoopKind::For` 有 iterable、无条件：`loopHasIterable(kind) == (kind != While)`、
   `loopHasCondition(kind) == (kind != For)`，`loop_kind.h:26-35`。）
4. **体臂**：`buildArm(gct->eachBody(), {}, GCRegionKind::LoopBody, declare)`，`declare` 里按**固定顺序**
   声明两个端口 `[元素 (elementType, gct->eachElementName()), 状态 (valueType, "$out")]`
   （`declarePorts(part, withElement=true, …)` 的约定：`[element, state…]`，`builder_control.cpp:3604-3628`），
   用 `setRegionPorts` + `setRegionParams(FunctionTypeFactory: addNormArg×2, setExitType(Void))`。
5. **轮的下一个状态**（append）：
   ```cpp
   node_handle_t appended = currGraph_->addOperNode(appendArrayOper(), valueType);
   linkNodes(LinkType::Norm, statePort, appended);   // norm 输入 = 状态端口，且只有它
   linkNodes(LinkType::With, loopBody->output, appended);  // with 输入 = 这一轮的值
   draft.setNodeRegion(nodeIdOf(appended), loopBody->region);
   draft.setRegionResult(loopBody->region, nodeIdOf(appended));   // 区的结果 = append
   loopBody->output = appended;
   ```
   这个形状正是 `collectLoopAppends`（`:4920-5035`）认的形状：**norm 输入 1 个 = 状态端口，
   with 输入 1 个 = 追加的元素**。`portBase = loopHasIterable(kind) ? 1 : 0`（`:4932`）对 `For` 是 1。
6. **接线**：`linkNodes(Norm, sequence, loopNode)`（区间空间再补两个界），`linkNodes(Norm, initial, loopNode)`，
   然后 `attachLoopParts(loopNode, loopBody, nullptr, gct)`（`:2801-2823`：With 输入 = 各区结果 + 计数端口，
   设 owner/index/区结果，挂语句）。
7. **交值**：`node_handle_t value = attachVisibleLoopState(loopNode, {valueType}, 0, gct);`
   （单状态时它的值就是它自己；多状态才拼 FILL），`LEAVE("LOOP")`，`return value;`。

## 4 两个坑

**坑一：匿名 namespace 的链接错。** `resources.cpp` 的匿名 namespace 从 `:1834` 开到 `:2406`；第一笔
第一版把两个函数写在它**里面** ⇒ 内部链接 ⇒ `libcamel.so: undefined reference to
camel::runtime::roundConflictsWithItself`，`camel-cli` 与所有 tools 链接失败（编译期一切正常）。
**新函数一律放 `:2406` 之后**。

**坑二：`markLoopStateInPlace` 读 `loop->loopKind()`。** 它的第三个参数是 GCT 的 loop 节点
（`GCT::node_ptr_t loop`），而回落的输入是 **EACH 的 GCT 节点**（`gct` 是 `Each`，没有 `loopKind()`）。
`visitLoopNode:4146` 用它是为了把 `xs->append<v>` 改写成原地追加（design principles 10.5，节省一次拷贝）。
**决定：第二笔先不做这一步**，理由是它只影响「是否省一次拷贝」，不影响值；**用两条用例判它是否必需**：
`[shout(x) for x in [7]]`（值同）与 `values.cml`（不冲突者在字节级不变）。若值不同或运行期报出
所有权问题，再回来补这一步（补法：给 body 臂的状态端口做 `markLoopStateInPlaceOne` 的等价处理，或
把 append 直接建成 `oper::AppendOwned`）。

## 5 交回时要贴的读数

`git diff --stat`；`inc` 保 EACH 的 `std::gir` 与基尖 `cmp` 的 rc 与字节数；`shout` 那条的
stdout/exit（与顺序写法逐值同）；`values.cml` 两处（`values` 与 `values.each`）的红绿；
`opt.each_node`、`feat/linear`、`feat/trans`、`feat/para` 的**逐名红表**（不是总数）；旧区/新区的
kind 读数（`Dead` / `LoopBody`）。
## 6 Keep（条件臂）按同一形状落地

`[e for x in xs if c]` 冲突时，LOOP 的体不是单个 append，而是一棵分支：

- 条件先读一次（在体区里，用元素端口），再 `buildBranch`；
- then 臂 = `append($out, 轮值)`（`buildArm` 的 `body` 回调里 `visit` 体表达式再 append）；
- else 臂 = 状态端口本身（`buildArm(nullptr, [&]{ return statePort; })`，不 visit 任何东西）；
- 体的下一个状态 = JOIN 的值。

**为什么不用 `Select`/三元**：它们两侧都求值，`[shout(x) for x in [1,2,3] if x > 1]` 会对 `x = 1` 也打印一行——值对、副作用错，比错值更难看见。**为什么臂可以在 `beginBranch()` 之前建**：`buildBranch` 的窗口开在臂建完之后（`builder_control.cpp:2285`），`:2276-2280` 的墓碑注释记的是**臂里写外层 `var`** 的情形；这里的两个臂不写任何外层变量、只读状态端口与轮值，所以没有“读到分支前的版本”的问题。

判据：条件假 ⇒ 少一个元素且**不求值**（期望输出里只有 `element 2`、`element 3`），两种降级逐字节同；`comprehension` 22/22、`opt.each_node` 3/3、`feat/trans` 107/107、`feat/para` 108/108。

## 7 怎么跑（两个跑法上的坑）

- **先构建重打戳，再跑计划**：提交钩子（clang-format）改过 `.cpp` 之后，`camel-remote.ps1 -Plan … -NoBuild`
  会以 `exit 4` 拒绝运行——它发现 `changed since the build: 1 source file`，说“这是旧二进制、旧
  `out/latest/stdlib`”。**正确顺序**：先 `camel-remote.ps1 -Path <worktree>` 跑一次构建（重打戳），
  再用 `-Plan … -NoBuild` 跑计划；读数才是这棵树自己的。
- **同一工作树的第二次远程跑会撞锁**：`state=noslot … another run holds its lock`。加
  `-QueueOnTreeLock` 排队即可，不要以为构建/计划失败了。

## 8 加固那一笔做到哪（未核部分，交回用）

**已做**：`roundsConflict` 与 `eachBodyWrite` 现在都读被调图的足迹——节点自身访问为空且是 Func 时，
用同文件的 `FootprintWalk::run(callee)`（`footprintWrites`：访问里任一写、或 `anyOf`、或 `external`）。
`values.cml` 的读数仍 **11 EACH + 1 LOOP**（加固没有把不冲突的变成 LOOP）；`each_node` 3/3、
`comprehension` 22/22、`para` 108/108、`trans` 107/107。

**未核**：判据 ①（`test::each` 造“体里调一个写控制台的函数”的 EACH ⇒ 判成冲突）**没有跑出来**。
在 `src/stdlib/test/each.cpp` 的 `apply` 里加第三阶段时，探针显示：

```
EACH_CALLEE_SCAN graphs=3 [__root__ acc=1 ext=1] [report acc=1 ext=1] [main acc=1 ext=1]
```

即三张图的足迹都写着“写到外部/有写访问”，候选是找得到的；但第三阶段的两行输出
（`EACH_CALLEE call=…` 与 `EACH_CALLEE_REFUSED …`）都**没打印**，也没有打印
`EACH_CALLEE skip=…` 或 `no-body-region-in-the-published-graph` ⇒ 第三阶段在找到候选之后、
打印之前就返回了。

**下一步（精确）**：在 `EachNodeTestPass::apply` 的第三阶段里，按顺序把每个提前返回都换成带标记的输出
（`eachBodyRegionOf(draft) == kNoRegion` 那一步最可疑：这个 case 的 `main` 在第一阶段被改过，
published 图里的 EACH 体区可能不在 `eachBodyRegionOf` 找的位置），确认是哪一步、再决定是换
`test::each` 另一个入口还是直接用一个更小的 case。找到之后判据 ① 的两行就能贴出来：
修前 `EACH_CALLEE_ACCEPTED`、修后 `EACH_CALLEE_REFUSED`（后者要靠把内核那 40 行临时拿掉再跑一次，
`git checkout -- src/kernel/runtime/resources.cpp` 之外别动工作树）。

## 9 判据 ① 的结果：**否证**（反例不区分修前修后）

把内核那 40 行临时撤掉（`git checkout ba4290de39~1 -- src/kernel/runtime/resources.cpp`）后重跑，
`test::each_node` 第三阶段**仍然**拒绝，且文案就是 `eachBodyWrite` 那一句
（`…, in the body of an EACH …, writes (write console): the rounds of an EACH have no order against
each other …`）⇒ **修前 `eachBodyWrite` 就看得见被调函数的写**。

原因：`NodeAccessTable::of(ref)` 对 **Func 节点**不是空的——它顺着函数值把被调图的声明/足迹算进来
（`resources.cpp:1590` 起的 Func/Call 分支）。所谓"看不到"只可能发生在**Call 穿过值**的节点上
（那时只有签名、没有图），而这个 case 是直接 `Func`，所以从来不是假绿。

⇒ 结论：`ba4290de39` 那 40 行**不改变任何可观测行为**（两处入口本来就同答），它是"第二个读法也同意"
的加固，不是修一个缺陷。第三阶段这个测试**保留有意义**（它钉住"被调函数的写必须被拒"，并钉住两个
入口同答），但**不能作为"修前/修后"的判据**——判据 ① 的"修前判非冲突"这句在事实面前不成立。

**要你裁**：(甲) 保留这 40 行 + 这个测试（一致性护栏）；(乙) 撤掉那 40 行、只留测试；(丙) 全撤。
我倾向 (甲)：读法一致本身有价值，且它现在不改变任何读数（`values.cml` 11 EACH + 1 LOOP、四层全绿）。

## 10 W5 "回落可读" 做到哪一步（未完成，交回用）

要做的是：EACH 判成不能并行、回落到 LOOP 时，把这个决定的原因写在图上（哪一条判据拦下的），
`std::gir` 能读到。做法与读数：

1. 编译器侧：`eachRoundsConflict` 从 `bool` 改成 `std::string`（空＝不冲突），返回
   `"unplaced"` / `"unnamed"` / `"writes.<资源名>"`；`buildCollectedLoop` 收下这个原因，用
   `draft.setNodeAttrs` 把它写成 LOOP 节点的一条属性（`gir.each.fallback.<原因>`，Unit 值）。
   编译通过，行为不变（该回落的仍回落，`values.cml` 的 LOOP 数不变）。
2. **读不出来，这是卡点**：`std::gir` 的 DOT 里那条 `attrs="…"` 一直不出现——未注册的键试过，
   用 `attr::registerKey(…, {.kind = ValueKind::Unit})` 预注册也试过，两种情况 DOT 都没有
   `attrs=`。同一个节点上 `stampPermissions` 写下的权限**能**打成 `numeric="…"`，所以节点就是被
   打印的那一个，问题出在 `nodeAttrs` 这一路（发布/合并那一步把它丢了，或者 `attr` 的集在被某处
   规范化时按"无 spec/无规则"丢掉）。下一步应当先定位丢在哪一步（draft→publish 的哪次合并），
   或者换一个确定会打印的出口（`std::stats` 的 `GRAPH_STATS` JSON 加一项），再谈 ②③。
3. 判据现状（都以现尖为准）：① `values.cml` 仍 1 LOOP + 11 EACH（行为未变）；② LOOP 的原因
   **拿不到原文**（上面第 2 点）；③ "写冲突回落"与"未知函数值回落"两个样本**行为**都对
   （`fallback_reason_unnamed.cml`：`round 1/2/3`、`[2, 3, 4]`，一次一次按序），但原因码同样读不出。
4. 已回滚代码实验，只留下一个新 case 和一条**行为**断言（现尖通过）；原因码那一半没做完，
   **不要**按"已可读"记。

### 换底到 `ea81e14852` 后的重取（`db0042b96e` 起算）

`opt.each_node` 4/4、`comprehension` 22/22、`trans` 107/107、新 case 1/1；
`feat/para` **100/108**，红的是 `concurrent_readers_of_a_call_box` 与
`closure_capture_gives_its_box_back` 各四个后端。这不是本枝带进来的：本枝相对基只多两个文件
（`test/cases/consistency/comprehension/fallback_reason_unnamed.cml` 与
`test/plans/feat/consistency/comprehension_fallback_reason.plan.toml`），而 integration 这 39 个
提交里有 `6c5e9533f5`（引用的原子读改写、`update` 写）与 `e8237116d9`（`fetch_add`、
`set_if_null`、`compare_and_set`），动的正是 call box / closure 这两块；这两条也没进
`known_fail`/`baseline.json`（那两处按规矩没动）。合并位需要把它记成 integration 的红，不是我这条枝的。

### 11 计数这一步的取数尝试（未取到，原因原文）

想 pin 住 `values.cml` 的 11 EACH + 1 LOOP：加了 `region.effects.values_cml_counts` 条目
（`test::region_effects`，`--comprehension each`），跑出 `[FAIL]`（故意的 PROBE 期望），三次取
stdout 都失败：

1. `-FetchFile 'fail/region.effects.each/region.effects.values_cml_counts.nvm/stdout.txt'`
   → `FETCH_MISSING`，`nothing was fetched`。
2. `-FetchFile 'fail/feat.compile.region_effects_each/.../stdout.txt'`（把计划的 id 当目录名）
   → 同样 `FETCH_MISSING`。
3. `-FetchFile 'rerun/first/fail/region.effects.each/region.effects.values_cml_counts.nvm/stdout.txt'`
   → 没有任何 fetch 结果行，`test/results/fetched/` 里最新的文件仍是 22:11 那一份。

取不到，条目已撤（枝上没有红、没有半成品）。这个计数最后一次可信的读数是 **`200fec68f2`：11 EACH
+ 1 LOOP**；`9b32f66eab` 上没有重取——要补就补一次能取 stdout 的运行（或给一个 `-FetchFile` 还认的
路径形状）。`test::region_effects` 只打 `REGION-FX …` 逐行、没有汇总计数行，所以不取 stdout 就没法在
计划里断 11/1；`expect_stdout_matches`/`verify_js` 这两个字段在本仓计划里都还没有用例，我没拿它当试验田。

### 属性读不出来的定位（这一轮读到哪）

发布路径**不是**丢点：`src/kernel/runtime/graph.cpp:1419` 把
`payload.attrs[planned.ref] = draft.nodeAttrs(planned.draftId)` 逐节点抄进发布图，
`src/kernel/runtime/definitions.cpp:599` 在合并重复节点时 `attr::unite` 两个集合——
没有"非系统键过滤"这一句。所以 `attrs=` 不出现只剩两个可疑处，都还没量：

1. **打标签的节点不是被发布的那个**：`buildCollectedLoop` 在 `currGraph_`（可能是被调图）里给
   `loopNode` 设属性，而区域节点（LOOP 的 body/cond）在发布/建区时可能按 `planned.ref` 重造，
   属性落在草稿的另一个 id 上。
2. **`single()`/`unite()` 对只有 `{.kind = ValueKind::Unit}` 的键**：`KeySpec` 的 `combine`/`merge`
   缺省语义（"null: the inner value" / "equal values only"）在这个集合上是不是把值丢掉了。

Lead 要求的"同一节点并列一个系统已注册键"的最小对比**这一轮没做成**：要在同一节点上放系统键，
得先找到一个确实进 `attrs=` 的系统 tag 键（`role` 是单独一列、`numeric` 是权限路径），查它要再读
`declareNodeTag` 的调用表，我这轮余量不够，没做完就不编结论。下一格从上面 1/2 里挑一条量。

### 11 EACH + 1 LOOP：放弃 pin（按 Lead 的口径）

`test::region_effects` **不打汇总行**，只逐区域打 `REGION-FX …`；逐行 pin 需要先看到那 12 行原文，
而三次取 stdout 都 `FETCH_MISSING`（原文见上一节）。所以这个计数**不 pin**：它的最后一次可信读数是
**`200fec68f2`：11 EACH + 1 LOOP**，现尖未重取。没有为此新增任何判据字段。

### 发布那一刻的探针读数（临时打印，已删；`git diff` 0 行）

在 `src/kernel/runtime/graph.cpp:1419` 后按 Lead 的口径加临时打印（`planned.ref`、`planned.draftId`、
`draft.nodeAttrs(...)` 的条数、是否有 `gir.each.fallback.*`），跑
`values.cml --comprehension each test::region_effects std::gir std::nop`。

**读数：一条 `PROBE-ATTR` 都没打出来。** 探针的打印条件是 `nodeAttrs != 0`（有属性才打），所以：

- 至少可以确定：**被发布的那些草稿节点里，一个带属性的都没有**（否则会有一行）。
- 但"没打出来"分不清两件事：(1) 发布循环里根本没有节点带属性；(2) 这段发布路径没走到（别的
  发布函数负责这张图）。探针没在"每节点无条件打印 + 打 kind"那一版改造，所以这一格**不能**按
  Lead 的二分法直接落到 (a)/(b)。

倾向 (a) 的旁证：`eachRoundsConflict` 的原因确实算出来了（`values.cml` 里那一个 LOOP 就是它导致
的），而属性是在 `buildCollectedLoop` 里设到 `currGraph_` 的 `loopNode` 上的；如果区域节点走
"先记定义、发布时按定义重造"的路（`definitions.cpp:599` 那一支就是合并重造节点时 unite 属性），
后设的属性就落在一个不会被发布重建的 id 上。要把它钉死，下一格应当把探针改成**无条件逐节点打印
kind 与条数**（只在这个 case 上跑），那一版能一眼看出 LOOP 节点的 `draftId` 与它到底有没有属性。

### 无条件逐节点探针（`values.cml`，`git diff` 已回 0 行）

探针改成无条件打印：`PROBE-ATTR ref=… draft=… kind=<int> count=<属性条数> fallback=<0|1>`，
`--update-golden` 把它写成 golden 再读回（这是今晚唯一能拿到 stdout 的路子：golden 落在工作树里，
`-FetchFile` 三条路都取不到）。这张表 **176 行**，属性条数 **全是 0**——包括所有节点，没有一行
`count=[1-9]`，也没有一行 `fallback=1`。

kind 直方图：`kind=0: 63`、`kind=1: 42`、`kind=4: 3`、`kind=6: 1`、`kind=7: 1`、`kind=8: 16`、
`kind=10: 13`、`kind=11: 36`、`kind=13: 1`。

**这张表不能当 (a)/(b) 的结论，原因写在读数里**：`GCNodeKind` 里 `Loop = 15`、`Each = 16`
（`src/kernel/include/camel/runtime/node_kind.h:68`、`:75` 起），而表里**没有 15、也没有 16**——
可 `std::gir` 明明打出了 EACH/LOOP。所以探针打的那个 `record.kind` 不是发布后的最终 kind
（或者这段循环发布的不是承载 EACH/LOOP 的那张图）。结论：
1. 可确定：**被这段循环发布的 176 个节点，一个带属性的都没有**；
2. 不可确定：这段循环是不是发布 EACH/LOOP 的那条路 —— **"零行/零属性" 依然不能直接读成 (a)**，
   这和昨晚"读不到 ≠ 没变化"是同一类现场，第三次。

下一步（下一格）：先确认 EACH/LOOP 是从哪个发布路径进图的（`std::gir` 读的那张 `GCGraph` 由谁写），
再把探针放到**那条**路径的复制处，用 `kind` 与 `attrs` 同表；否则每次都会得到"没有 LOOP 节点"的表。

<details><summary>176 行原表</summary>

```
PROBE-ATTR ref=0 draft=10 kind=0 count=0 fallback=0
PROBE-ATTR ref=1 draft=11 kind=8 count=0 fallback=0
PROBE-ATTR ref=0 draft=0 kind=1 count=0 fallback=0
PROBE-ATTR ref=1 draft=1 kind=1 count=0 fallback=0
PROBE-ATTR ref=2 draft=2 kind=8 count=0 fallback=0
PROBE-ATTR ref=3 draft=3 kind=8 count=0 fallback=0
PROBE-ATTR ref=0 draft=1 kind=0 count=0 fallback=0
PROBE-ATTR ref=0 draft=0 kind=1 count=0 fallback=0
PROBE-ATTR ref=0 draft=3 kind=0 count=0 fallback=0
PROBE-ATTR ref=1 draft=4 kind=0 count=0 fallback=0
PROBE-ATTR ref=2 draft=5 kind=10 count=0 fallback=0
PROBE-ATTR ref=3 draft=8 kind=0 count=0 fallback=0
PROBE-ATTR ref=4 draft=9 kind=0 count=0 fallback=0
PROBE-ATTR ref=5 draft=10 kind=10 count=0 fallback=0
PROBE-ATTR ref=6 draft=13 kind=0 count=0 fallback=0
PROBE-ATTR ref=7 draft=14 kind=0 count=0 fallback=0
PROBE-ATTR ref=8 draft=15 kind=10 count=0 fallback=0
PROBE-ATTR ref=9 draft=18 kind=0 count=0 fallback=0
PROBE-ATTR ref=10 draft=19 kind=0 count=0 fallback=0
PROBE-ATTR ref=11 draft=20 kind=10 count=0 fallback=0
PROBE-ATTR ref=12 draft=21 kind=11 count=0 fallback=0
PROBE-ATTR ref=13 draft=26 kind=0 count=0 fallback=0
PROBE-ATTR ref=14 draft=27 kind=0 count=0 fallback=0
PROBE-ATTR ref=15 draft=28 kind=0 count=0 fallback=0
PROBE-ATTR ref=16 draft=29 kind=10 count=0 fallback=0
PROBE-ATTR ref=17 draft=33 kind=0 count=0 fallback=0
PROBE-ATTR ref=18 draft=34 kind=0 count=0 fallback=0
PROBE-ATTR ref=19 draft=35 kind=0 count=0 fallback=0
PROBE-ATTR ref=20 draft=36 kind=10 count=0 fallback=0
PROBE-ATTR ref=21 draft=40 kind=0 count=0 fallback=0
PROBE-ATTR ref=22 draft=41 kind=0 count=0 fallback=0
PROBE-ATTR ref=23 draft=42 kind=0 count=0 fallback=0
PROBE-ATTR ref=24 draft=43 kind=10 count=0 fallback=0
PROBE-ATTR ref=25 draft=44 kind=11 count=0 fallback=0
PROBE-ATTR ref=26 draft=48 kind=0 count=0 fallback=0
PROBE-ATTR ref=27 draft=49 kind=0 count=0 fallback=0
PROBE-ATTR ref=28 draft=50 kind=10 count=0 fallback=0
PROBE-ATTR ref=29 draft=51 kind=11 count=0 fallback=0
PROBE-ATTR ref=30 draft=52 kind=0 count=0 fallback=0
PROBE-ATTR ref=31 draft=56 kind=0 count=0 fallback=0
PROBE-ATTR ref=32 draft=57 kind=11 count=0 fallback=0
PROBE-ATTR ref=33 draft=60 kind=0 count=0 fallback=0
PROBE-ATTR ref=34 draft=61 kind=11 count=0 fallback=0
PROBE-ATTR ref=35 draft=64 kind=0 count=0 fallback=0
PROBE-ATTR ref=36 draft=65 kind=0 count=0 fallback=0
PROBE-ATTR ref=37 draft=66 kind=11 count=0 fallback=0
PROBE-ATTR ref=38 draft=69 kind=0 count=0 fallback=0
PROBE-ATTR ref=39 draft=70 kind=0 count=0 fallback=0
PROBE-ATTR ref=40 draft=71 kind=11 count=0 fallback=0
PROBE-ATTR ref=41 draft=72 kind=11 count=0 fallback=0
PROBE-ATTR ref=42 draft=76 kind=0 count=0 fallback=0
PROBE-ATTR ref=43 draft=77 kind=0 count=0 fallback=0
PROBE-ATTR ref=44 draft=78 kind=0 count=0 fallback=0
PROBE-ATTR ref=45 draft=79 kind=11 count=0 fallback=0
PROBE-ATTR ref=46 draft=82 kind=0 count=0 fallback=0
PROBE-ATTR ref=47 draft=83 kind=0 count=0 fallback=0
PROBE-ATTR ref=48 draft=84 kind=0 count=0 fallback=0
PROBE-ATTR ref=49 draft=85 kind=11 count=0 fallback=0
PROBE-ATTR ref=50 draft=88 kind=0 count=0 fallback=0
PROBE-ATTR ref=51 draft=89 kind=0 count=0 fallback=0
PROBE-ATTR ref=52 draft=90 kind=0 count=0 fallback=0
PROBE-ATTR ref=53 draft=91 kind=11 count=0 fallback=0
PROBE-ATTR ref=54 draft=92 kind=11 count=0 fallback=0
PROBE-ATTR ref=55 draft=96 kind=0 count=0 fallback=0
PROBE-ATTR ref=56 draft=97 kind=0 count=0 fallback=0
PROBE-ATTR ref=57 draft=98 kind=11 count=0 fallback=0
PROBE-ATTR ref=58 draft=99 kind=11 count=0 fallback=0
PROBE-ATTR ref=59 draft=102 kind=0 count=0 fallback=0
PROBE-ATTR ref=60 draft=104 kind=0 count=0 fallback=0
PROBE-ATTR ref=61 draft=105 kind=10 count=0 fallback=0
PROBE-ATTR ref=62 draft=107 kind=0 count=0 fallback=0
PROBE-ATTR ref=63 draft=109 kind=0 count=0 fallback=0
PROBE-ATTR ref=64 draft=110 kind=10 count=0 fallback=0
PROBE-ATTR ref=65 draft=111 kind=11 count=0 fallback=0
PROBE-ATTR ref=66 draft=113 kind=0 count=0 fallback=0
PROBE-ATTR ref=67 draft=115 kind=0 count=0 fallback=0
PROBE-ATTR ref=68 draft=117 kind=0 count=0 fallback=0
PROBE-ATTR ref=69 draft=118 kind=8 count=0 fallback=0
PROBE-ATTR ref=70 draft=119 kind=0 count=0 fallback=0
PROBE-ATTR ref=71 draft=120 kind=8 count=0 fallback=0
PROBE-ATTR ref=72 draft=122 kind=10 count=0 fallback=0
PROBE-ATTR ref=73 draft=123 kind=0 count=0 fallback=0
PROBE-ATTR ref=74 draft=124 kind=8 count=0 fallback=0
PROBE-ATTR ref=75 draft=125 kind=11 count=0 fallback=0
PROBE-ATTR ref=76 draft=128 kind=0 count=0 fallback=0
PROBE-ATTR ref=77 draft=129 kind=0 count=0 fallback=0
PROBE-ATTR ref=78 draft=130 kind=10 count=0 fallback=0
PROBE-ATTR ref=79 draft=131 kind=11 count=0 fallback=0
PROBE-ATTR ref=80 draft=133 kind=0 count=0 fallback=0
PROBE-ATTR ref=81 draft=134 kind=0 count=0 fallback=0
PROBE-ATTR ref=82 draft=135 kind=10 count=0 fallback=0
PROBE-ATTR ref=83 draft=136 kind=11 count=0 fallback=0
PROBE-ATTR ref=84 draft=137 kind=11 count=0 fallback=0
PROBE-ATTR ref=85 draft=138 kind=13 count=0 fallback=0
PROBE-ATTR ref=0 draft=0 kind=1 count=0 fallback=0
PROBE-ATTR ref=0 draft=0 kind=1 count=0 fallback=0
PROBE-ATTR ref=1 draft=1 kind=1 count=0 fallback=0
PROBE-ATTR ref=2 draft=2 kind=8 count=0 fallback=0
PROBE-ATTR ref=0 draft=0 kind=1 count=0 fallback=0
PROBE-ATTR ref=1 draft=1 kind=1 count=0 fallback=0
PROBE-ATTR ref=2 draft=2 kind=8 count=0 fallback=0
PROBE-ATTR ref=0 draft=0 kind=1 count=0 fallback=0
PROBE-ATTR ref=1 draft=1 kind=0 count=0 fallback=0
PROBE-ATTR ref=2 draft=2 kind=4 count=0 fallback=0
PROBE-ATTR ref=0 draft=0 kind=1 count=0 fallback=0
PROBE-ATTR ref=1 draft=1 kind=1 count=0 fallback=0
PROBE-ATTR ref=2 draft=2 kind=8 count=0 fallback=0
PROBE-ATTR ref=0 draft=0 kind=1 count=0 fallback=0
PROBE-ATTR ref=1 draft=2 kind=0 count=0 fallback=0
PROBE-ATTR ref=2 draft=3 kind=11 count=0 fallback=0
PROBE-ATTR ref=0 draft=0 kind=1 count=0 fallback=0
PROBE-ATTR ref=1 draft=1 kind=1 count=0 fallback=0
PROBE-ATTR ref=2 draft=2 kind=8 count=0 fallback=0
PROBE-ATTR ref=0 draft=0 kind=1 count=0 fallback=0
PROBE-ATTR ref=1 draft=1 kind=0 count=0 fallback=0
PROBE-ATTR ref=2 draft=2 kind=11 count=0 fallback=0
PROBE-ATTR ref=0 draft=0 kind=1 count=0 fallback=0
PROBE-ATTR ref=1 draft=1 kind=1 count=0 fallback=0
PROBE-ATTR ref=2 draft=2 kind=1 count=0 fallback=0
PROBE-ATTR ref=3 draft=3 kind=8 count=0 fallback=0
PROBE-ATTR ref=4 draft=4 kind=8 count=0 fallback=0
PROBE-ATTR ref=0 draft=0 kind=1 count=0 fallback=0
PROBE-ATTR ref=0 draft=0 kind=1 count=0 fallback=0
PROBE-ATTR ref=1 draft=1 kind=1 count=0 fallback=0
PROBE-ATTR ref=2 draft=2 kind=1 count=0 fallback=0
PROBE-ATTR ref=3 draft=3 kind=8 count=0 fallback=0
PROBE-ATTR ref=4 draft=4 kind=8 count=0 fallback=0
PROBE-ATTR ref=0 draft=0 kind=1 count=0 fallback=0
PROBE-ATTR ref=1 draft=2 kind=0 count=0 fallback=0
PROBE-ATTR ref=2 draft=3 kind=11 count=0 fallback=0
PROBE-ATTR ref=0 draft=0 kind=1 count=0 fallback=0
PROBE-ATTR ref=1 draft=1 kind=0 count=0 fallback=0
PROBE-ATTR ref=2 draft=2 kind=4 count=0 fallback=0
PROBE-ATTR ref=0 draft=0 kind=1 count=0 fallback=0
PROBE-ATTR ref=1 draft=1 kind=1 count=0 fallback=0
PROBE-ATTR ref=2 draft=2 kind=1 count=0 fallback=0
PROBE-ATTR ref=3 draft=3 kind=8 count=0 fallback=0
PROBE-ATTR ref=4 draft=4 kind=8 count=0 fallback=0
PROBE-ATTR ref=0 draft=0 kind=1 count=0 fallback=0
PROBE-ATTR ref=1 draft=4 kind=11 count=0 fallback=0
PROBE-ATTR ref=2 draft=5 kind=0 count=0 fallback=0
PROBE-ATTR ref=3 draft=6 kind=11 count=0 fallback=0
PROBE-ATTR ref=4 draft=7 kind=0 count=0 fallback=0
PROBE-ATTR ref=5 draft=8 kind=0 count=0 fallback=0
PROBE-ATTR ref=6 draft=9 kind=11 count=0 fallback=0
PROBE-ATTR ref=7 draft=11 kind=11 count=0 fallback=0
PROBE-ATTR ref=0 draft=0 kind=1 count=0 fallback=0
PROBE-ATTR ref=1 draft=1 kind=1 count=0 fallback=0
PROBE-ATTR ref=2 draft=3 kind=11 count=0 fallback=0
PROBE-ATTR ref=0 draft=0 kind=1 count=0 fallback=0
PROBE-ATTR ref=1 draft=1 kind=1 count=0 fallback=0
PROBE-ATTR ref=2 draft=3 kind=11 count=0 fallback=0
PROBE-ATTR ref=0 draft=0 kind=1 count=0 fallback=0
PROBE-ATTR ref=1 draft=1 kind=1 count=0 fallback=0
PROBE-ATTR ref=2 draft=3 kind=0 count=0 fallback=0
PROBE-ATTR ref=3 draft=4 kind=4 count=0 fallback=0
PROBE-ATTR ref=4 draft=5 kind=11 count=0 fallback=0
PROBE-ATTR ref=0 draft=0 kind=1 count=0 fallback=0
PROBE-ATTR ref=1 draft=3 kind=11 count=0 fallback=0
PROBE-ATTR ref=2 draft=4 kind=0 count=0 fallback=0
PROBE-ATTR ref=3 draft=5 kind=11 count=0 fallback=0
PROBE-ATTR ref=0 draft=0 kind=1 count=0 fallback=0
PROBE-ATTR ref=1 draft=1 kind=1 count=0 fallback=0
PROBE-ATTR ref=2 draft=3 kind=11 count=0 fallback=0
PROBE-ATTR ref=0 draft=0 kind=1 count=0 fallback=0
PROBE-ATTR ref=1 draft=1 kind=1 count=0 fallback=0
PROBE-ATTR ref=2 draft=3 kind=11 count=0 fallback=0
PROBE-ATTR ref=0 draft=0 kind=1 count=0 fallback=0
PROBE-ATTR ref=1 draft=2 kind=0 count=0 fallback=0
PROBE-ATTR ref=2 draft=3 kind=11 count=0 fallback=0
PROBE-ATTR ref=0 draft=0 kind=1 count=0 fallback=0
PROBE-ATTR ref=1 draft=1 kind=1 count=0 fallback=0
PROBE-ATTR ref=2 draft=3 kind=11 count=0 fallback=0
PROBE-ATTR ref=3 draft=5 kind=11 count=0 fallback=0
PROBE-ATTR ref=4 draft=6 kind=7 count=0 fallback=0
PROBE-ATTR ref=5 draft=7 kind=6 count=0 fallback=0

```
</details>

### 复制点清单 + 每个点一条探针（`path=` 列），`values.cml` 一次跑出

`grep -rn "payload\.attrs\[" src/` 与 `grep -rn "nodeAttrs(" src/` 之后，草稿→`GCGraph` 的**复制点**：

| 点 | 位置（文件:行 / 函数） | 性质 |
|---|---|---|
| P0-encode | `src/compile/src/gir/graph_encode.cpp:446` 的 `for (sourceId : prepared.liveNodes)`（"Prepare compile graph"） | 编译侧把草稿编成 `GCGraph` 的那一段 |
| P1-publish | `src/kernel/runtime/graph.cpp:1419`（`payload.attrs[planned.ref] = draft.nodeAttrs(...)`） | 运行时发布 |
| P2-graph2draft | `src/kernel/runtime/draft.cpp:904`（`draftNode->header.attrs = graph->nodeAttrs(sourceRef)`） | 图→草稿（重造） |
| P3-clone | `src/kernel/runtime/draft_clone.cpp:412`（`DraftNodeInit{.attrs = …}`） | 草稿克隆 |
| P4-definition | `src/kernel/runtime/definitions.cpp:599`（`setNodeAttrs(id, unite(...))`） | 按定义重造并 unite |

每个点各放一条 `PROBE path=… ref=… kind=… count=… fallback=…`：

- **P0 176 行、P1 176 行**，两张直方图**完全相同**：`kind=0:63`、`1:42`、`4:3`、`6:1`、`7:1`、
  `8:16`、`10:13`、`11:36`、`13:1`。
- **P2/P3/P4 一次都没打**（这个程序没走这三条路）。
- **`kind=15`/`kind=16` 一行都没有**；**`count=[1-9]` 一行都没有**（属性处处为 0）。

**结论（按 Lead 新加的判据）**：`std::gir` 打得出 EACH/LOOP，而连**编译侧编码器**（P0）都看不到
`kind=15/16` ⇒ **探针仍未落在承载 EACH/LOOP 的那条路上**；那张图是在 P0 之后（或另一条路径）生成
的。所以 "属性处处为 0" **仍然不能读成 (a)**。这已经是同一件"读不到 ≠ 没变化"的第四次现场。

### 新判据（以后每个做这类探针的人先过这句）

> 探针的 `kind` 直方图里**必须出现 15（Loop）或 16（Each）**；没有，就说明探针没落在承载
> EACH/LOOP 的那条发布路径上，这一轮的任何"没有属性/没有变化"都不能当结论。

下一步只有一条：先找到 `std::gir` 读的那张 `GCGraph` 是谁写的（P0 之后还有谁在造图——`std::gir`
拿到的是 `Program` 里的图，先确认 `Program` 的图与 P0 产出的是不是同一批），再在**那条**路径上探。

### 两头夹：入口 0 行、出口 0 行（都是一次性打印，已删，`git diff` 0 行）

① **入口**：在 `buildCollectedLoop` 里 `registerNodeOrigin` 之后打 `PROBE-ENTRY loopNode=<id>`
（无条件）。跑 `values.cml --comprehension each test::region_effects std::gir std::nop`：
**一行都没有** ⇒ **这个程序根本没进 `buildCollectedLoop`**。

  这跟"我一直在给一条这条程序不用的路径写属性"完全吻合：`values.cml:30` 那个 LOOP 不是这个函数
  建的。调用点只有一处（`builder_control.cpp:3008`，在 `visitEachNode` 的"判成冲突就回落"分支），
  说明这个程序连那个分支都没走 —— 它的 LOOP 是**别的降级**给的（下一步要查
  `values.cml` 那条 `[.. for ..]` 在 `visitEachNode` 之前/之外是怎么被降成 `for` 的）。

② **出口**：在 `std::gir` 的节点打印处（`src/stdlib/std/gir/dot/graphviz.cpp`，`factsOf` 那行之后）
对 `kind==Loop||Each` 打 `PROBE-READ ref kind count names`。**同样一行都没有** ⇒ 这个打印分支也
没被打到：`std::gir` 打出的 EACH/LOOP 字样不是走这条 record 路径（或者这个文件不是 `std::gir` 用的
那个打印器）。

## 两条读数合起来

- 入口 0 行 ⇒ 属性写在了这个程序不走的函数里（**写的错**，不是丢的）。
- 出口 0 行 ⇒ 读的那处也不是读者真正用的那处（**读的错**，还没找到）。
- 所以 (a)/(b) 这一格依然无解，但方向变了：先找"`values.cml` 的推导式到底由谁降成 LOOP"，再去
  那处写原因；否则写多少行都不会出现在任何表里。

### 读者入口探针：`GraphVizDumpPass::apply` 也不是 `std::gir` 的读者（0 行）

在 `src/stdlib/std/gir/dot/graphviz.cpp:965` 的 `GraphVizDumpPass::apply`（`program->root()` 之后）
遍历 `program->graphs()`，对 `kind==Loop||Each` 打 `PROBE-READ2 graph ref kind count names`：
**零行**。所以那个类不是 `std::gir` 用的读者。

**真实读者已找到**：`dumpCompactRuntimeGraph`（`src/stdlib/std/gir/dot/graphviz.cpp:955`，
声明在 `src/stdlib/std/gir/dot/include/camel/passes/trans/dot/graphviz.h:84`）——`test::each_node`
自己就是直接调它（`src/stdlib/test/each.cpp:321`）。下一个探针应放在**它的第一行**（遍历
`graph->node(ref)` 处），那是 `std::gir` 看到的那张图，也是最近读者的一处。**这一处还没探。**

### 写者这侧：`buildCollectedLoop` 不是这条路，下一步读 `visitEachNode` 的另一条出口

`buildCollectedLoop` 的唯一调用点在 `builder_control.cpp:3008`（`visitEachNode` 判成冲突才回落），
而入口探针零行 ⇒ `values.cml:30` 那个 LOOP 由**别的降级**建出。下一步：读 `visitEachNode` 里
"不回落"的那条出口（以及 `visitEachNode` 之前/之后对推导式的其它处理），找到真正建这个 LOOP 的
函数名，再谈在那里写原因。

### 定位汇总（下一个人从这里接着走）

| 问题 | 结论 | 确切位置 |
|---|---|---|
| 我写属性的地方 | **不在这个程序的路径上** | `src/compile/src/gir/builder_control.cpp:4891`（`buildCollectedLoop`），唯一调用点 `:3008` |
| `std::gir` 的读者 | **不是** `GraphVizDumpPass::apply` | `src/stdlib/std/gir/dot/graphviz.cpp:965`（已探，0 行）；真读者 `dumpCompactRuntimeGraph` `:955`（未探） |
| `values.cml:30` 的 LOOP 由谁建 | **还未找到** | 从 `visitEachNode`（`builder_control.cpp` 起 `:2900` 前后）的非回落出口读起 |

### 探针放进真读者 `dumpCompactRuntimeGraph`：还是 0 行（第五次无信号）

在 `src/stdlib/std/gir/dot/graphviz.cpp:955` `dumpCompactRuntimeGraph` 第一行遍历 `graph->node(ref)`，
对 `kind==Loop||Each` 打 `PROBE-READ3 graph ref kind count names`：**零行**。

但同一次运行里，`test::region_effects` **打出了** `REGION-FX kg=EACH`/`kg=LOOP`，而它读的也是
节点 kind（`src/stdlib/test/region_effects.cpp:54`：`os << "REGION-FX kg=" << kindName(node->kind)`）。
⇒ **`values.cml --comprehension each` 的图里确实有 kind 15/16 的节点**，只是
`region_effects` 之后（或另一份 `Program`）我探的那些地方拿到的图里没有。这是关键新线索：
**探针要放到 `region_effects.cpp:54` 那处**（最早读到 EACH/LOOP 的地方），一次就能同时给
"kind 出现"与"属性条数"两个数——这是下一步唯一该做的探针。

五种探针零信号的汇总：P0 编码器、P1 发布、P2 图→草稿、P3 克隆、P4 定义重造（前三者各 176 行无
15/16）；`apply`（读者别的类）、`dumpCompactRuntimeGraph`（真读者）也都 0 行。**结论只有一条：
"没有属性"到目前为止一次都不是关于回落的陈述。**

### 最早读者那一处（`region_effects.cpp` 的 `REGION-FX kg=` 行）：只打了一次 `kg=JOIN`

在该行前加探针（`kg + ref + nodeAttrs 条数 + 键名`），跑同一个程序：

```
PROBE-READ4 kg=JOIN ref=4 count=0 names=
```

**只有一行，而且是 JOIN** —— 说明这个打印点在一次运行里只被那个节点走到，`kg=EACH`/`kg=LOOP`
那些行不是从这个插入点出来的（同一个文件里 `REGION-FX kg=` 只有一处，所以要么那次读数的图与这次
不同，要么这个 pass 的 EACH/LOOP 输出走的是我没命中的分支）。**这一处没能给出生死读数。**

**而且这一次 `count=0` 不能当结论**：枝上**没有写者**（原因属性那 40 行按指示回滚了，"别在枝上留
半成品"），所以任何探针此刻读到的属性条数天然是 0。要让这条探针有意义，必须先有一个写者（哪怕
临时），否则"条数=0"只说明没人写，不说明写不进去。

## 方法论（写进页，供后来者）

- `std::gir` 的探针零行**不能**证明"图里没有"；要看**第一个真正读到该 kind 的读者**。
- 判"属性在不在"的探针，必须**与一个临时的写者同时在场**，否则读到的 0 无法归因。
- 查"谁建了它"时，`DraftGraphBuilder::addRegionLoopNode`（`draft_graph_builder.cpp:281`）是
  **唯一 choke point**：在它入口打"调用者 + 目标 kind"一次就能定出生地，比逐个调用点撒探针省。

## 回落可读：原因码写在出生地，由 `test::region_effects` 读出（W5）

**出生地**：这条枝的回落只有一个出生地——`Builder::buildCollectedLoop`（`src/compile/src/gir/builder_control.cpp`），
唯一调用点是 `visitEachNode` 里"判成冲突就回落"的那一处。两例实测都进了它，LOOP 在那里建。

**判据**：`Builder::eachRoundsConflict`（`src/compile/src/gir/builder_resources.cpp`）本来只答"冲不冲突"；
现在它同时报**第一个命中的判据**，就是原因码：

| 代码 | 含义 |
|---|---|
| `unplaced` | 走不到这段 reach，按"可能写"处理 |
| `unnamed` | 能到、但分不清（`anyOf`）：不能证明是读 |
| `writes` | 命名的资源上写与写相撞（`roundConflictsWithItself`） |

**写在图上**：LOOP 节点带 `fallback.reason`（Symbol 属性，`combine=inner`、`merge=equalOnly`——
回落不是可以授予别人的东西，两个不同判据的回落也不是同一条事实）。程序自己写的 LOOP 不带这个键。

**读出来**（`test::region_effects` 的逐行读数，原文）：

```
REGION-FX kg=LOOP arms(none) body(external, may fault) cond(none) fallback.reason="writes"
REGION-FX kg=LOOP arms(none) body(external, may fault, may not terminate) cond(none) fallback.reason="unnamed"
```

第一行是 `conflicting_rounds.cml`（轮次写控制台），第二行是 `fallback_reason_unnamed.cml`
（轮次调用一个图只知道其类型的函数值）。两码不同，说明"哪个判据停下了 EACH"是可读的。

**行为不变**：`conflicting_rounds.cml` 的 `each` 与默认降级两条断言仍然逐字节同值；
`fallback_reason_unnamed.cml` 的 `round 1/2/3` 与 `[2, 3, 4]` 也未动。

### 对前页两处结论的更正

- 本枝之前那句"写者不在这个程序的路径上"是**错的提法**：在 `312da6fb2c` 上 `git grep buildCollectedLoop`
  是 **0 命中**——那时这个尖上**根本没有**这个写者（写者在 `waits-handed` 上，未合入）。现在它在本枝上，
  而且就在这条路上。
- 那条 `11 EACH + 1 LOOP` 的计数仍然**不 pin**：它是旧枝旧 case 的读数，与这里的两条原因码无关；
  这里的断言是 `expect_stdout_contains` 的逐行读数，不是计数。

### 这条枝的来历

`lane/each-reason-code` 从 `waits-handed`（`60fb070b57`，基 `ea81e14852`）**换基到当时的 `origin/integration`**
（18 笔全部重放、无冲突），内容 = 换基后的载荷 + 本页的原因码改动。载荷的作者归属见那 18 笔提交；合并时按
"一条枝一笔"处理。

### `Find`/`Race` 的放行条件（W7/W8，决策者要点）

`Builder::eachJoinOf` **一处**给出 `{join, unordered}`：Each 与推导式 → `Collect`（或 `Keep`）、`Find → First`、
`Race → Fastest`；`unordered` 只在显式的 `each`/`find`/`race` 上置位。`Find`/`Race` **暂留
`ConstructNotImplemented`**——**W8 的 `T?` 值类型落地之后，删掉 `eachJoinOf` 末尾那条诊断即可放行**。
现在不删：现在删等于放一个还没有 `T?` 的 `find`/`race` 出去。

### 一个缺口，归 W11（库改写时一起做）

区间与数组并列的多空间（`for i in 0..3, y in ys`）今天被 zip 拒绝：**zip 不收 Range**。
这条缺口在 W11 的库改写里一起解决，不在形状层另开一条路。

### 换基时抓到的一处真伤：`state/module.cpp` 被旧冲突解写回去了

换基到 fetch 后的 `origin/integration` 后，`feat/opt` 出现 35 红，全是
`state.cml:62 [Error]: The declaration 'fetch_add' names the operator 'state:fetch_add', which no
loaded module implements`。基线（同一个尖、不含本枝）**1503/1503 全绿**，所以那些红是本枝带进去的。

追到源头：本枝那笔只改注释的提交（`comments: what the code does and why…`）里，`src/stdlib/state/module.cpp`
被写回了一个**更旧的内容**——`fetch_add`、`set_if_null`、`compare_and_set` 三个 kernel 整段消失（112 行 ±）。
这是**早前一次换基里 `git checkout --theirs` 留下的解**，被带进载荷：注释提交换基后变成了"顺手回滚一个模块"。

处置：把那笔里的该文件恢复成基的内容（`git checkout origin/integration -- src/stdlib/state/module.cpp`），
`commit --amend`，再把其后 18 笔重放上去。现在 `git diff origin/integration..HEAD -- src/stdlib/state/module.cpp`
是 **0 行**，`feat/opt` **1504/1504 全绿**。

**完整链条（可复核）**：哪一笔 = 本枝那笔 `comments: what the code does and why, with the schedule and
the line numbers taken out`；谁的解 = **本车道自己早前一次换基**里对该文件取的 `git checkout --theirs`；
怎么发现 = 换基后同尖对比（同尖不含本枝 1503/1503 全绿，含本枝 35 红，红的原话是
`The declaration 'fetch_add' names the operator 'state:fetch_add', which no loaded module implements`），
再逐文件 `git diff <基> -- src/stdlib/state/module.cpp` 看出三个 kernel 整段消失；修后
`git diff --stat origin/integration..HEAD` 由 **`+1291 / −128`** 变为 **`+1233 / −74`**，该文件 diff 为 0 行。

**教训（给任何换基的人）**：`--theirs`/rerere 的旧解**不等于**对的解。只改注释的提交换基后，
要拿 `git diff <新基> -- <文件>` 逐文件看**有没有非注释行**；混进一行真代码，就是一次静默回滚，
而它只会在别人的测试里露头（这里是 `state:fetch_add` 没有实现）。
