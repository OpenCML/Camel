# C-1216-115 设计：嵌套循环切分与穿过循环交付值的求导

状态：D-1217-15 批准；**D-1217-17 改 §1/§3.6——终结读者由算子表声明消费方式（不按名字），P4a 排在终值端口第一批（C-1216-132）落点之后或与它共用同一端口实现**；P1 已交回（`d3099f98d8`），P2 在办。读码与判据都在 114 已落、流迁移已进的 integration 尖上核对过；设计不预先承诺 P4 的读数。

## 0. 结论、验收与边界

**0.3.0 的验收改为端到端**：一个含循环的函数走 `grad`/`vjp`，值、梯度与手算或中心差分一致；不是只让 `split(jvp(f))` 建得出两半就算完成。split 层测试仍是 P1-P3 的中间判据，但不作为 115 的最终完成标准。

**一条循环规则不变**：循环只切一次——前向环跑原程序的轮次，把每轮残差收进 tape；反向环读 tape 算切向。P4 不加第二套循环切法，也不为 `fold` 写特例；它只决定循环的**值如何被读者读走**，使循环能进入同一次切分与同一次转置。

115 的范围：

- **P1-P3**：`split` 的嵌套循环切分。循环在外层直线体（包括循环后接 `last_or` 这样的 pair-answering call，或后接分支）是 P1；循环在另一个循环的轮内是 P2；循环在分支某条臂内是 P3。顺序 P1 → P2 → P3。
- **P4（紧接 115，不延后到 0.3.0 之外）**：端到端闭包。P4a 让循环交付的值/流被终结读者读走（含 `first` 半步）：`last`/`last_or` 走循环的**终值端口**（与 C-1216-132 的终值端口是同一件；P4a 排在它第一批落点之后，或与它共用同一端口实现），`len`/`is_empty`/`first` 等按**算子表的声明**消费序列，无声明按整条序列拒绝（§1、§3.6）；P4b 让 `transpose` 读循环（倒序轮、嵌套循环）；P4c 让没有切向 state 的循环进入切分。P4 仍先用零构建设计定下规则，再按段实现。
- **不在 115**：一般的流到流/流到 `for`/扇出求导，反向流，无限流求导；它们继续按 streams note 的规则拒绝。P4a 只覆盖“有限循环、交付的值只被声明了终结消费的算子消费”的形状，不把一般流求导默默并进来。现有 `transforms/stream_entry.plan.toml` 的未融合流拒绝必须保持有效。若 0.3.0 要一般流求导，是 115 之外的另一次决策。
- **C-1216-118（range 的末次取值/交付形状）**与 **C-1216-119（分支反向 with/capture 残差）**都是独立卡；115 只共用残差机制、不替它们决定交付规则，边界见 3.4、3.5。

### 0.1 两条旧红及所在段

| 旧红 | 根因 | 段 |
|---|---|---|
| `benchmarks.rq3.loop_output_times_weight`；`autodiff.loop_output_times_weight.{fvm,nvm}` | 循环的值被 `len`/`last` 读；JVP 给循环值配了 `k+2s` 的 value/tangent 数组，而终结读者按 `k+s` 的投影读，`std::fvm` 的图边不变量报 `forwards ((pair), val[], tan[]) as ((pair), (val[], tan[]))` | P4a（JVP 终结读者）；P4b（`transpose` 读反向轮）；单层循环已由 P1 的直线切口接住 |
| `benchmarks.rq3.tuple_state_while_loop`；`autodiff.tuple_state_while_write.{fvm,nvm}` | `while` 循环交付流，`last_or` 迁移后读者仍读流；`jvp` 在走图前按 `firstStreamConstruct` 拒绝“stream-delivering loop” | P4a（把终结 `last_or` 读成的最终 state 交给循环切分，lift 后的图不再带流）；P4b（反向轮） |

两条 benchmark 的失败图名都是 `jvp_of_readout__first_with_as_param` / `jvp_of_run__first_with_as_param`（`first_with_as_param` 之后），模块侧同名根因；修法不得按图名或函数名开特例。两条旧红的模块侧与 benchmark 侧要同时转绿，不能只迁一侧。

## 1. 存什么、存哪里：残差形状跟着控制结构走

规范依据：`skeleton.cn.md:64-86`（表 4.2）与 `design-principles.cn.md:731-732`。直线残差是元组，循环残差是每轮一个元素的数组，分支残差是每臂一个变体的和类型；后一半读到的前一半值全部作为值越过切口，不重算。

把这张表推广到嵌套时，**tape 放在同时包含“前向生产者”和“后向消费者”的最内层作用域**：

| 循环所在的位置 | tape / 该循环的残差放在哪 | 后一半怎样拿到 |
|---|---|---|
| 外层直线体（包括 `fold`：循环后接 `last_or` 这个 pair call，或后接分支） | 函数切口的直线残差元组，一个循环一个 tape 数组成员 | `lin` 闭包成员，进反向半后在反向循环里按轮取 |
| 分支的某条臂内（P3） | 该臂的和类型变体字段；分支的前向臂生产，反向臂消费 | 反向分支按 enum 选中同一条臂，从变体取 tape |
| 另一个循环的轮内（P2，训练循环） | 外层循环每轮 tape 元素的一个字段（内层 tape 本身是数组） | 外层反向轮读出该字段，内层反向环遍历它 |
| 外层循环的直线体、但内层循环在分支之前 | 仍是外层每轮元素（不因分支改变） | 同外层轮 |
| 外层循环的臂内、臂里再有循环 | 臂的变体字段进臂的 enum，enum 再进外层轮 tape | 逐层匹配 enum / 取 tape |

其余值按同一规则：

- **循环值**（前向环的值，例如 `fold` 的 `xs` 或一次 loop 的状态序列）：是前向半的普通值。若反向代码读它，它就是所在作用域的一个普通残差（直线元组成员 / 臂变体字段 / 外层轮 tape 字段）；它不在 tape 里，除非它是**每轮**都要读的轮内值。
- **循环的切向**：不是残差，不存。反向环按 tape 和前向半交下来的初始切向算出来，再交给外层反向代码。
- **循环的 invariants / 轮外读的值**：反向环要读的、在前向半算出的值，是外层作用域的残差（不是每轮 tape）；每轮都读的轮内值才进该循环的 tape。
- **分支 enum / 条件**：分支前向半产出和类型 enum，后向半 match 它选臂；条件不另存。循环若在臂内，enum 变体还携带该臂循环的 tape；循环切向不塞进 enum。
- **效应**：仍然整体在前向；效应产出的值总是残差；反向环纯。嵌套循环不改变这一点。

**终结读者不产生“整个序列的切向”**。P4a 的规则是同一张表的一部分，而且**“谁是终结读者、怎样消费序列”由算子在算子表里声明**（与 `declareHandlesFaults` 同一种做法），求导问声明、不问名字；不维护 `last`/`last_or`/`len`/`is_empty`/`first` 的名字表（D-1217-17）：

- **终值端口**（`last` / `last_or`）：它们读的就是循环的终值（`internal/work/release-0-3-0/streams-core-spec.cn.md` Q11：loop 的终值是它的最终状态），与 stream-ending-value 的终值端口是**同一件**。P4a 不另立一套“最终 state”读法：求导处理的是“循环的终值端口”这个图上的概念，**排在终值端口第一批（C-1216-132）落点之后，或与它共用同一个端口实现**。值是最终 state（零轮时 `last` 给空/空值，`last_or` 给默认值）；切向是最终 state 的切向（零轮走默认值的切向规则，不把初始 state 的切向当默认的切向）；`last_or` 的零轮分支必须保留，不能用最终 state 无条件替换默认。
- **按声明消费序列的读者**（`len` / `is_empty` / `first`）：它们不是终值。它们消费序列的方式（只要轮数、只要第一轮并取消后续轮）写在算子表自己的声明里，求导读声明：`len`/`is_empty` 切向为零、不把整条收集序列的切向 lift 出来；`first` 是第一个 state（零轮为 null）、切向是第一个 state 的切向，对流必须保留取消语义（后续轮不执行、效应不发生，不能“先 collect 再取首”）。`first` 仍单独读。
- **没有声明消费方式的读者**一律按“整条序列”处理：仍需要整条序列及切向的收集布局，仍按现有循环 pair 布局（`loop_pairs.h` 的 `k+2s` 约定）处理，本设计不为一两个读者改这个约定。`collect`、把循环值传给别的循环/函数、索引、扇出等仍属这类，仍按现有拒绝/布局。
- 这些规则只决定**值/切向怎么进入切口**；循环仍按 1 的规则做每轮 tape。最终 state 的切向由反向环按 tape 算出，不需要预先存每轮切向。

## 2. 两半怎样合：`fold` 的走法

`fold` 现在（C-1216-102）是：

```
return (loop acc = initial for x in xs do f(acc, x))->last_or<initial>
```

旧 `fold` 的 `if len(xs)==0 then initial else (loop ...)->last` 已被删；本设计**不恢复**旧两块形状。`fold` 的循环在 `last_or` 之前；`jvp` 保留普通被调者为 pair-answering call，`last_or` 自己的分支在 callee 里（114 已修其前向 with/capture 端口）。因此 `fold` 当前的 `forward/a loop` 主要落在**直线/调用出口**：循环是 pair call 的实参；若 `last_or` 被内联，同一规则落在**分支出口**（循环在分支之前）。P1 同时覆盖这两条。

前向半（循环在分支或 pair call 之前，P1）：

```
前向环: (xs_value, tape) = forward_loop(initial, xs, f)
外层前向: (value, enum) = forward_branch(xs_value)        // 若出口是分支
   或:     (value, dvalue) = pair_call_forward(xs_value)  // 若出口是调用（fold 的 last_or）
lin 闭包: (loop invariants, tape, 外层前向的后向所需值)
```

反向半：

```
从 lin 闭包取: invariants, tape, 外层前向残差
反向环: dys = backward_loop(tape, invariants, dinitial)
外层后向: tangent = backward_branch(enum, dys, 臂外残差)  // 分支形状
   或:     tangent = pair_call_lin(外层前向残差, dys)   // 调用形状
```

要点：

- 前向半先建前向环，再用它的值建外层前向（分支或 pair call）；反向半**先**建反向环得到 `dys`，再用它建外层后向。外层后向的臂/被调线性半要读循环切向，所以反向环必须先于外层后向。
- 循环的值投影在前向半用前向环的值 seed（`Half::seed`/`copyOf`）；循环的切向投影在反向半用反向环的切向 seed。现有 `cutLoopGraph` 对“出口投影读循环”的用法已经是这个 seed 方式，只是现在把它放到外层的分支/直线切口里。
- 分支后向读的循环切向由反向环算出，不需要从 enum 取；enum 只负责“选了哪条臂”和“臂内算出的值”。调用形状里，pair call 的线性半是普通的后向残差（现有 `copyPairCall`/`residualsOf` 已经这样处理），不是 enum。
- tape 是值（每轮一个元素），不是闭包；反向环的轮数由 tape 长度定，不重新求 while 条件；无下标查找，逐轮消费。
- 当 `fold` 的源改成 `xs->stream` 或循环交付流时，`last`/`last_or` 先走 P4a 的终结读者规则：循环的值按最终 state 交给切口，lift 后的图不再有交付流；之后仍是本节这两半和 P4b 的反向轮。P4a 不改变 `fold` 的源码，也不在入口自动跑 `opt::fuse`。

循环在另一个循环轮内（P2）时，把上面两层叠起来：

```
外层前向第 r 轮:
    (inner_value, inner_tape_r) = forward_inner(...)
    outer_tape_r = (..., inner_tape_r, ...)
外层反向第 r 轮:
    (..., inner_tape_r, ...) = outer_tape[r]
    inner_tangent = backward_inner(inner_tape_r)
    用 inner_tangent 与外层轮内其它值算外层轮切向
```

循环在臂内（P3）时，把 tape 放进该臂变体，反向分支 match 到同一条臂后取 tape、跑反向环。这三段是同一 `LoopSubCut` 原语在三个作用域的调用，不是三套切法。

## 3. 代码落点、共享原语与分段

### 3.1 现有锚点

- `split_internal.h#Half::copyHalf`：`Loop` 不能由 `copyHalf` 进区域的拒绝；`Half::seed`/`copyOf` 是值投影的先例。
- `split.cpp#planBranch`：臂里自有循环/分支的拒绝在这里；`buildForwardBranch`/`buildBackwardBranch` 是分支前后半；`cutBranchGraph` 先放前向残差、再建分支前向、反向先建分支后取 tape。
- `split.cpp#residualsOf`、`#buildSplitGraph`、`#exitShapeOf`：直线路径与出口分派。
- `split_loop_cut.cpp#readLoopCut`、`#loopTapeOf`、`#priorLoopsOf`、`#cutLoopGraph`：现有循环读取、tape 类型与前后向环构造。
- `loop_pairs.h`：`jvp` 给循环打的 pair 标记与 `k+2s` 约定；P4a 不改这个头文件，只为“只被终结读者读”的循环决定不构造收集切向。
- `jvp.cpp`：`firstStreamConstruct` 的流拒绝在 JVP walk 之前；`JvpLift::liftLoop` 是循环 lift；`liftedLoopValueType` 写循环值/切向的布局。P4a 的规则加在这三者读的同一份语义判断上，不加图名特例。
- `transpose/members/loop.cpp`：循环的倒序读法；`transpose/members/oper.cpp` 的 `LastElement` 是终结读的现有解释点。
- `autodiff/operators.cpp`：`grad`/`with_grad` 的引擎入口及它对流的拒绝；库入口在 `vjp.cml`。
- `src/stdlib/prelude.cml`：`fold`、`count`、流数组的 `last`/`last_or`；P4a 的读者规则以这些函数的语义为准，不改它们的展开来绕开流。

### 3.2 共享原语

把 `cutLoopGraph` 里的前向环/反向环构造抽成可复用的 `LoopSubCut`（同一份代码，`cutLoopGraph` 也调用它，不改现有行为）：

- 输入：`LoopCut`（`readLoopCut` 的产物）、`LoopTape`、当前的外层前向/反向 `Half`、本轮的插入区域。
- 输出：前向值、tape；反向切向、seed 好的投影。
- tape 元素类型由 `loopTapeOf` 生成；P2 起，元素成员里允许出现“内层循环的 tape 数组”这种 artifact 成员。

不为 `fold` 写第二套循环构造；现有 `split_loop_taped_rounds` / `split_loop_value_projected` 是这次抽取的回归护栏。

### 3.3 P1-P3

**P1（先做，解当前 `fold` 的墙）——循环在外层直线体、出口是直线（包括 pair-answering call）或分支**

1. 抽出 `LoopSubCut` 的前向/后向构造，`cutLoopGraph` 改为调用它；行为应逐字不变。
2. 在 `cutBranchGraph`/`buildSplitGraph` 进入前后两半之前，规划外层直线体里的循环：从出口分支的条件、各臂的 value/tangent 输入、出口直线链（含 pair call 的 value/tangent 参数与返回值）的根出发，找到活着的循环；用 `readLoopCut` 读它的 state/tape/outside/projections，按依赖顺序（复用/扩展 `priorLoopsOf` 的扫描与排序）得到 `PlannedLoop` 列表。
3. 把循环的 tape（以及反向环要读的 invariants）作为切口 artifact 加入残差顺序；前向半在出口前建前向环，反向半在出口后向前建反向环；seed 值/切向投影。分支的 enum 仍是原有的最后一个残差；pair call 的线性半仍是普通残差。
4. 对直线/pair-call 出口先接这套规划（`buildSplitGraph` Straight + `residualsOf` 需能报出 loop artifact）；同一规划随后接分支出口（`cutBranchGraph`）。`fold` 的当前读数决定哪一条是它的直接墙；两条都要在 P1 通过。
5. 判据见第 4 节。

P1 不碰 `planBranch` 的“臂里自有循环/分支”拒绝——P1 只处理循环在分支/call **之前**的外层直线体；因此它不是 loop-in-arm，也不恢复旧 `fold`。

**P2（嵌套训练循环）——循环在另一个循环轮内**

- 规划递归进外层循环的 body；内层循环的 `LoopSubCut` 在前向外层轮里建前向环，内层 tape 作为外层轮 tape 的一个字段；外层反向轮取出字段，在内层循环处建反向环。
- `loopTapeOf`/tape 类型要接受内层 artifact 成员；外层反向轮的 tape 读取要按字段位置取内层 tape。
- 判据见第 4 节；这一步才覆盖“训练循环里再套一个归约循环”。

**P3（通用臂内循环；不是 `fold`）——循环在分支某条臂内**

- 去掉/改写 `planBranch` 的臂内循环拒绝，让分支的前向臂建前向环，并把该臂的 tape 放进该臂 enum 变体；反向臂 match 到同一条臂后取 tape、建反向环。
- 这是旧 `fold` 会需要的形状（旧 `fold` 把循环放在 else 臂里），所以它排在 P1/P2 之后，且 **P1 的 `fold` 不靠它**。它只作为通用嵌套循环的一段，不复活旧 `fold`。

### 3.4 与 C-1216-119（branch 反向 with/capture 残差）的关系与先后

**同一套残差机制，不是第二套。** C-1216-114 补的是分支**前向**半的 `with`/capture 端口声明；C-1216-119 是它的后向镜面：分支**反向**半的臂读到 `with`/capture 值时，那个值必须像其他“后一半读到的前一半值”一样作为值越过切口（或由反向半声明其端口），不能靠前向端口顺带解决。115 的循环 tape、循环 invariants、循环值残差走的是**同一份 `cuts`/`residualMembers`/closure 顺序**。P4a 的图是 `first_with_as_param` 之后的图：`with` 已成为第一个普通参数，循环体/终结读者读到的权重是参数或轮外 invariants；若反向环或反向臂再读到它们，仍然走同一份残差 plan。实现上要留一个共享入口：119 的 with/capture 残差和 115 的 loop artifact 都进同一个 plan，而不是 115 自己另造一套端口或复制路径。

**先后**：

- 114 已落，是当前 `fold` 能走到 `forward/a loop` 的前提；115 的 P1 以 114 为基础。
- 119 保持独立卡，**现在不做 119 的设计**；本设计只给它留同一套残差入口。旧臂读 `with` 的复现件是 119 的证据，不拿来当 115 的判据，也不把它的新红混进 115 的读数。
- 115 P1 当前观察到的墙是 `jvp_of_prelude::fold` 的 `forward/a loop`，不是后向 `a port`；P1 能否一次走到 `lin`，取决于循环 invariants 是否来自 `with`/capture。若 P1 读数撞到 `backward/a port`（或等价的 with/capture 后向读），那是 119 的边界：停手报出，不往 115 里临时加端口；由 lead/决策者定是让 119 先落，还是把 119 作为 P1 的前置小笔。P4a/P4b 的 `first_with_as_param` 图若撞到同一墙，同样处理。
- P2/P3 更容易撞 119：外层循环的不变量、臂内循环的 invariants 可能来自 `with`/capture。它们本来就排在 P1 后；因此建议顺序是 **114 → 115 P1 → 视读数决定 119 / 115 P2/P3**；119 不并入 115 提交，避免一张卡里两套改动互相掩盖。

### 3.5 与 C-1216-118（range 的末次取值/交付形状）的边界

C-1216-118 掌握的是 **range 这个迭代空间交出什么、末次怎样取**（`count`/`fold` 的 range 路径）；115 不改 range 的交出规则，也不改 `count`/`fold` 的 range 读者。

P4a 的终结读者规则对两种交付形状都成立：无论 range 交最终 state，还是交 state 序列/流，`last`/`last_or` 读到的都是循环的最终 state（零轮走默认）。因此 115 与 118 独立：

- P1 的 `fold` 基线用数组输入；`fold` over range 的联合判据在 118 落点后跑，不能把 118 的交付形状变化算成 115 的回退。
- 若 118 改变了 range 循环的值类型（state 对序列/流），P4a 的“只被终结读者读”判断必须按语义用途做，不能假设值一定是 array 或一定是 Stream；P1 读取 loop value 形状时也不能只按数组假设。两卡交接时先对齐这一点。
- 115 不新增 range 末次取值规则，也不许用 P4a 去补 118 的遗漏。

### 3.6 P4 端到端闭包

P4 排在 P1-P3 之后（P4a 可在 P1 后开始，但发布前全部完成）；先按本节写零构建设计，再实现。P4a、P4b、P4c 是同一 `LoopSubCut`/tape/layout 的下游，不改 P1-P3 的切分规则。**P4a 的终值读法排在终值端口第一批（C-1216-132，stream-ending-value）落点之后，或与它共用同一个端口实现**（D-1217-17）。

**P4a——循环交付的值/流被终结读者读走**

目标：让两条旧红、`fold` 的流形状和终结读者（终值端口与声明了消费方式的算子）在 lift 后成为普通循环，不再把整条序列的切向数组或一个流交给 `split`。

实现规则（读者由算子表的声明决定消费方式，不按名字）：

1. 在 JVP 走图前的流拒绝处，先判断“这个交付流/序列的循环值是否只被**声明了终结消费方式**的算子读走”（问算子表的声明，与 `declareHandlesFaults` 同一种做法；不按名字列举）。只有全部消费路径都是这类声明消费、循环有限，才走 P4a；只要有一处没有声明、或把它交给 `for`/`each`/另一个流、`collect`、索引、函数参数或扇出，就仍按 `firstStreamConstruct` 拒绝并点名 `opt::fuse`。不自动跑 `opt::fuse`。
2. 对符合条件的循环，JVP 的循环 lift 使用终结值模式：循环仍按每轮 tape 的规则切；声明了终结消费的读者不要求构造整条收集序列的切向数组。`last`/`last_or` 走循环的**终值端口**（与 C-1216-132 的终值端口同一实现，不另立读法；零轮保留默认分支）；`len`/`is_empty` 按声明是离散值、切向为零；`first` 按声明读第一个 state，并保留数组不取消、流取消后续轮的区别。这个判断由 `liftLoop`/`liftedLoopValueType` 和流检查共用，读算子表的声明；不写 `last_or`/图名特例、不列名字表。
3. 对数组/range 的循环，这就是 `loop_output_times_weight` 的修法：循环的值仍然有它前向的值，但只为声明了终结消费的读者 lift；不生成一个 JVP 读者按另一形状读取的 `value/tangent` 收集数组，因此不触发“3 元组当 2 元组”的边不变量。对交付流的 `while`，就是 `tuple_state_while_loop` 的修法：`last_or` 经终值端口读最终 tuple state，lift 后的图不再带交付流，于是能进 P1 的循环切口。
4. `last_or` 的零轮分支、`first` 的零轮空值/null、`last` 的空序列错误点都要保持；回调/默认参数的切向按各自原有规则，不拿最终 state 的切向冒充默认的切向。
5. `first` 半步：对数组/range 的 `first` 可直接按第一个 state；对交付流的 `first`，后续轮不得执行，不能先 collect 再取首。若本轮 Release 的尺寸容得下，就把按声明消费的 `first` 与终值端口放在同一 P4a；若需要单独一笔，则记为 P4a-first，另 1 次 Release，不能把流 `first` 写成 collect。
6. 不改变循环值语义、不改变 `last`/`last_or`/`first` 的库定义来绕开；不在入口跑 `opt::fuse`。`transforms/stream_entry` 的未融合流拒绝和正例继续按原口径。

**P4b——`transpose` 的循环读法**

- `transpose` 读循环时按 tape 的轮数倒序走；嵌套循环（P2/P3 的 tape 字段/臂变体）逐层倒序，不重算前向轮次，不重新求 while 条件。
- P4a 把终结读者变回普通循环后，`transpose` 看到的是普通循环：`last`/`last_or` 只给最后一轮的 seed，`len`/`is_empty` 不给循环 seed（切向为零），`first` 只给第一轮；嵌套循环按 tape 的层与字段选轮。一般收集序列/反向流不在 P4b 范围，仍拒绝或留给后续卡。
- `vjp_loop.rounds_are_undone_in_reverse` 是这条的第一道已知红；P4b 还要让 `grad`/`with_grad` 在 115 的嵌套循环和 P4a 的旧红上端到端正确。
- `transpose` 读的布局与 P1-P3 的 tape/layout 必须同源；若 transpose 读的是 split 建出的前向环，不能另写一套轮循环；若读的是原始 JVP 环，必须与 split 的 `loop_pairs.h` 标记一致。

**P4c——没有切向 state 的循环**

- `split_loop_two_collections_not_lifted` 这一类当前 pin 着“no state carries a tangent”的拒绝。P4c 的前向半复制这个循环（用 `LoopSubCut` 的零 pair 模式，保留效应一次），把它的值作为普通残差；反向半没有该循环的切向环，切向为零或不读它。不得把整个 body 区域用 `copyHalf` 拼出来，也不得把它当普通值静默复制。
- 只处理没有切向 state 的有限循环；有切向 state 的仍走同一 `LoopSubCut`。P4c 的判据是把这条拒绝移到它真实的下一个墙/行为，并加行为断言；不预设转绿。

**预算**：P1、P2、P3 各 1 次 Release（已认）。P4a 1 次；P4a-first 若单独做 1 次；P4b 1 次；P4c 1 次；即 P4 最多 4 次、115 合计最多 7 次 Release。设计阶段 0 构建。若决策者要把 P4a 的 `first` 半步并入 P4a，则 P4 最多 3 次、115 合计 6 次。无论哪种，两次 Release 之间不夹着“等 transpose”这种跨卡空窗；P4a/P4b 的读数按下面的端到端判据收口。

## 4. 判据用例

### 4.1 P1-P3 的 split 层判据

**`test/cases/trans/split/split_loop_before_branch.cml`（P1 新增）**

```
func f(x: float) => float {
    let s = loop acc = 0.0 for k in [1.0, 2.0, 3.0] do acc + k * x
    return if s->is_empty() then 0.0 else s->last * x
}
```

`split(jvp(f))`，`fwd(1.5)` 的值与 `lin(1.0)` 的切向。手算：状态 `[1.5, 4.5, 9.0]`，`last = 9.0`，值 `9*1.5 = 13.5`；切向状态 `[1, 3, 6]`，`last` 切向 `6`，`lin(1.0) = 9 + 1.5*6 = 18.0`。这钉的是：循环在分支之前，循环值进出分支，循环切向由反向环算出并进入臂的切向；旧树在这里是 `forward/a loop`。

**`test/cases/trans/split/split_loop_in_loop.cml`（P2 新增）**

```
func f(x: float) => float {
    let s = loop acc = x for step in [1.0, 2.0] do
        (loop a = acc for k in [2.0, 3.0] do a * k)->last
    return s->last
}
```

`fwd(1.0)` 值 `36.0`，`lin(1.0)` 切向 `36.0`（每层每轮乘 2、乘 3；外层两轮共 `2*3*2*3 = 36`）。这钉的是 tape 嵌套：内层每轮的 tape 存在外层轮元素里，外层反向轮再驱动内层反向环。

`split.plan.toml` 的计划条目加入新 case；P1 至少 `nvm`（现有 split 循环条目的口径），若价格允许，P1 的 `split_loop_before_branch` 可照 114 的 `split_branch_with` 用 `nvm,fvm,jit,prl` 四后端。新 case 需要 `test/plans/feat/parse/golden/ast_hashes.txt` 的行，按 `-UpdateAstHashes` 的流程（先落 AST 行再定读）。

**P3 的用例（后做）** `split_branch_arm_loop.cml`：循环只在 then 臂内，检查选中/未选中两条路，证明 tape 进了 enum 变体而不是外层直线残差；不作为 P1/P2 的验收。

### 4.2 回归与现有读数

- `split_loop_taped_rounds`、`split_loop_value_projected` 维持 pass；`split_loop_value_projected` 是“循环不是出口、出口投影读它”的现有先例，证明 seed 思路已经存在。
- `split_loop_two_collections_not_lifted` 在 P1-P3 期间继续 pin 它的原文；P4c 才把它移到真实的下一个墙/行为。
- `autodiff.fold_statement_keeps_the_fold`（`autodiff_library_forward.plan.toml`）：P1 后旧的 `forward/a loop` pin 必须移动——若 split 成功、`grad` 到 `transpose` 停止，就 pin 那条 `transpose` 的有名叫法；若 `grad` 已能报出与 plain 相同的结果，则改成行为断言。P4a/P4b 后这条应成为端到端值/梯度断言，不能留着旧的 split 拒绝。
- 已知红表中带同一 `fold` 拒绝的条目（至少 `transforms.open_shape_loop_round_counts.{nvm,fvm}`）在 P1 和 P4a 后逐条重读；它们可能进到下一道墙，不预先承诺转绿。逐名比 264 红表；不新增红/崩溃。
- 构建：P1 先 `-NoBuild` 试，实际读数最多 1 次 Release；P2 另 1 次；P3 另 1 次。现在 0 构建。

### 4.3 P4 的端到端判据

**A. 两条旧红（目标用例必须真绿，不是“没有新红”）**

- `benchmarks.rq3.loop_output_times_weight`（fvm；若计划含 nvm 一起）从 `exit 1` 变 `exit 0`，stdout 维持计划要的值/梯度断言；同时 `benchmarks.rq3.tuple_state_while_loop` 同样转绿。
- `autodiff.loop_output_times_weight.fvm`/`.nvm` 与 `autodiff.tuple_state_while_write.fvm`/`.nvm` 四格转绿，`engine_agrees=true`、`fd_agrees=true`、`writes library=1 engine=1` 维持；库与引擎一致。
- 失败图名从 `jvp_of_readout__first_with_as_param`/`jvp_of_run__first_with_as_param` 是这条的复现入口；修后不应再在这个名字/同样的节点不变量或流拒绝上停。不得以修改这两个 benchmark 的期望、删掉 benchmark、或用 `opt::fuse` 前置来替代 P4a。

**B. `fold` 的端到端**

- `autodiff.fold_statement_keeps_the_fold` 在 P4a/P4b 后按 `grad`/`with_grad` 的行为断言值/梯度（与手算/中心差分）；不再只 pin split 拒绝。
- 新增/点名一个 `fold` 含循环的端到端用例，函数体用 `fold`，权重在 `with`，用库与引擎各跑一次并比 FD；数组输入是 P1 基线，流/range 输入分别在 P4a 与 C-1216-118 落点后跑。若目标 `fold` 源码迁到 `xs->stream`，同一个用例必须覆盖 `xs->stream` 的 `fold`。
- `fold` 的 `last_or` 零轮分支、默认值与最终 state 的梯度分别有断言；不让默认的切向与初始 state 的切向混同。

**C. `first` 与终结读的边界**

- 新增流循环 `->first` 读取用例：第一轮后还有效应/状态变化；断言 `first` 的值/梯度正确且第一轮之后的轮不执行（用副作用计数或状态输出证明）。数组 `->first` 不取消任一现有轮。零轮流/空序列给 null/default，切向按规则。
- `last`/`last_or`/`len`/`is_empty` 各有小而直接的梯度用例（至少 `last`/`last_or`/`len`，与 `loop_output_times_weight` 的 `len`+`last` 不重复但钉住离散切向为零）。
- 反向对照：非终结的流消费（`stream_entry` 的 while 流到值读 `for` 循环）仍按原文拒绝，`opt::fuse` 仍被点名为前置；不得因为 P4a 把这条拒绝放松。若 P4a 的分类误把非终结流接收，这条就是反例。

**D. `transpose` 与嵌套**

- `vjp_loop.rounds_are_undone_in_reverse` 从红变绿；P4b 的循环倒序读法至少由这条点名。
- 新增/点名嵌套循环的 `grad` 端到端（如上面 split 例的 `grad` 版本，或训练循环含归约循环），与手算/FD 比；证明 P2 的 tape 字段在 transpose 里按倒序轮读。
- 若 transpose 只对 raw jvp 环通过、对 split 前向环不过，视为 P4b 未完成；`split_transpose` 的入口和两半顺序要与 P1-P3 的残差顺序一致。

**E. P4c**

- `split_loop_two_collections_not_lifted` 的原拒绝被真实的下一个墙/行为替换：前向复制循环、效应一次、值越过切口、反向不读循环切向；有行为断言，不预承诺转绿。若这一版只能到下一道有名叫法，照实 pin 并说明它仍是 P4c 未结，不阻塞 0.3.0 其他项。

**F. 阴性/阳性对照与回归**

- 阴性：新的“只被终结读者读”判断不能把 `collect`/索引/扇出/传给 `for` 的流也放行；`stream_entry` 的拒绝用例和 `grad` 引擎入口的未融合流拒绝都要留在原位。阳性：P4a 至少让两条旧红、终结读者和 `fold` 端到端变绿；不能只有“没有新红”。
- 对 264 红表（按 `plan_id` + 用例名，四后端、同覆盖面的读法）逐名比：目标红消失要单列；`new red = 0`、`new crash = 0`。全部计划层的读数与目标用例的读数分开报。每段 Release 1 次；P4a/P4a-first/P4b/P4c 分别计，不合并成“一趟大读”。
- 新 `.cml` 的 AST 行先落再读；`node scripts/guards.mjs`、`check-process-traces-commits`、`check-doc-links` 按车道自查。`-UpdateAstHashes` 不在未提交的 goldens 上直接改；数值/期望的改动说明依据。

## 5. 风险与审阅请求

风险：

1. 抽取 `buildForwardLoop`/`buildBackwardLoop` 是行为敏感的重构；现有循环测试与 `split_loop_value_projected` 必须先零改动通过。
2. tape 作用域若规划错（最内层作用域不对），反向会拿不到 tape 或把切向塞进 enum；必须由同一份 plan 同时驱动前向 `residualMembers` 和后向 closure ports，不能一边临时发现。
3. 反向代码读循环的**值**（不是切向）时，它是普通残差；若漏了就会变成重算或拒绝。P1 的残差规划要把“循环值投影”和“循环 tape”分开。
4. 分支 enum 仍是 `cutBranchGraph` 自己产生的残差；循环在分支前时，循环 tape 不能塞进 enum，否则前向分支被迫算切向。循环在臂内（P3）才进 enum，且只放 tape/臂内值。
5. P4a 若把“循环值”与“终结读”分类错，会把一般流求导误开、把 `first` 的取消语义丢掉，或把 `last_or` 的零轮默认弄错；三条都要有专门的反例/阳性对照。P4a 不得以放宽 `firstStreamConstruct` 代替语义判断。
6. 若 P4a 发现仅靠“不构造收集切向”仍不能消除 `loop_output_times_weight` 的边不变量，应停手报出，把收集布局的 `k+2s`/`k+s` 问题作为独立卡/决策处理，不能局部改 JVP 的一处投影或压掉图检查。
7. `first` 的流取消要保留效应时序：不能先 collect；数组 `first` 不取消，二者的规则不能混。若一个 Release 容不下，P4a-first 单独一笔，不能把 `first` 从 0.3.0 删除或静默改成拒绝。
8. P4b 的 transpose 若读的是 split 建出的前向环，必须按 split 的 tape 布局/标记读；不能给 transpose 另造第二套环布局。`vjp_loop.rounds_are_undone_in_reverse` 是第一道，但不是唯一一道。
9. P4c 的“无切向 state”是 JVP lift 侧边界，不是 P1 的嵌套切分；前向复制不能把整个 body 区域当普通值拼，也不能靠 `ASSERT` 拦 Release 的非法路径。
10. 新 case 的 AST 行必须随提交先落，读数的 AST 阶段不要吃掉它（114 的教训）；P4 的新 `.cml` 更多，逐文件核对。
11. 两条旧红的源文件/行在 1412 迁移后是 `last_or`/`while` 形状；不能把旧的 `if len...` 形状当 P4a 目标，也不把 1412 的旧红收益算到 115 而不修根因。

审阅结论（D-1217-17，已裁）：

- **验收**：认——以含循环函数的 `grad`/`vjp` 端到端正确为准，split 层只是中间判据；P4 紧接 115、不延到 0.3.0 后。
- **P4 的次序与预算**：认——P4a（可拆 P4a-first）→ P4b → P4c，`first` 能并就并进 P4a；P4 最多 4 次 Release、P1–P3 各 1 次，115 合计 6–7 次（`first` 并入则 6 次）。
- **两条旧红归 P4a+P4b**：认——`loop_output_times_weight`、`tuple_state_while_loop` 及模块四格在 P4a+P4b 后必须端到端转绿；不迁 benchmark、不改期望。
- **C-1216-118**：认——边界归 118，115 不补。
- **C-1216-119**：认——独立卡、共用同一份残差 plan；**可提前作前置小笔**。
- **P4a 的布局不变量**：认——若仍消不掉 `k+2s`/`k+s` 的收集布局不变量，停手报出、另开卡，不在 115 局部改投影。
- **P4a 的读者怎么认（D-1217-17 新增要求）**：不按名字列表。终结读者由算子在算子表里声明消费方式（与 `declareHandlesFaults` 同一种做法），求导问声明、不问名字；`last`/`last_or` 读循环终值（与 stream-ending-value 的终值端口同一件，P4a 排在终值端口第一批落点之后或共用同一端口实现）；`len`/`is_empty`/`first` 按声明消费；没有声明的读者一律按整条序列处理（拒绝）。§1、§3.6 已按此改。
