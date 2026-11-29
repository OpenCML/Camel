# 内核编辑会话的一个原语：每日审查第 3、4 条

本轮只交页（形状与站点读数），**不写实现**，`src/` 零改动。枝：`lane/kernel-edit-primitive @ 7fe23df91b`（base = `origin/integration`）。

审查范围原文取自 **`internal/plans/2026-11-28-daily-review.cn.md`**：**该页在 `origin/integration` 上尚无，现取自 `origin/fsh-dev @ 1188fb1b0d`**。

## 一、两条的站点原文

### 第 3 条（`transforms` 相对 include `autodiff`）——命中数：`#include` 1 处、`LINK_MODULES` 1 处

审查页 `:17` 原文：

> **库与库之间互相伸手**：`src/stdlib/transforms/transpose/walk.cpp` 用相对路径 `#include "../../autodiff/pullback.h"`，`transforms/CMakeLists.txt` 加了 `LINK_MODULES autodiff`，为的是共用 `buildReverseCondRegion` 一类的反向区域构造。两个库共用的图构造，放到它们都依赖的那一层，也就是内核的编辑原语，与第 4 条同一处。

站点：

```
src/stdlib/transforms/transpose/walk.cpp:22      #include "../../autodiff/pullback.h"
src/stdlib/transforms/transpose/walk.cpp:3040    （第二处提到同一头文件的注释：the pullback reads the residuals it recorded … `autodiff/pullback.h`）
src/stdlib/transforms/CMakeLists.txt:27          LINK_MODULES            （该段含 autodiff）
```

⇒ 跨库的**真实耦合只有一处 include**（`walk.cpp:22`）+ 一条链接依赖；要拆的是"共用图构造"，不是把 `pullback.h` 的类型搬走。

### 第 4 条（"写一个分支"写了三份）——命中数：三份（1 参照 + 2 份镜像）

审查页 `:18` 原文：

> **"写一个分支"写了三份**：`src/stdlib/transforms/rule_expand.cpp` 新加的 `Brch`/`Join` 构造、`split.cpp#buildHalfBranch`、`jvp.cpp` 的 lift，注释自己点了另两份的名。合成内核编辑会话里的一个原语，三处都调用它。

站点：

```
① src/stdlib/transforms/split.cpp:1372            bool buildHalfBranch(…)              ← 参照形状
   调用点：split.cpp:1528、split.cpp:1632
② src/stdlib/transforms/rule_expand.cpp:1078      注释自点："…the shape the other two writers of a branch in this
   tree build (`split.cpp#buildHalfBranch`, and `jvp.cpp`'s lift): the Join is made first and
   names the Brch, then the Join is rewritten to take the Brch and the arms' results."（:1074-1079）
   实造在 :1080-1090 一带（joinOfBrch、body->nodeBodyAs<GCBrchBody>）
③ src/stdlib/transforms/jvp.cpp:1380,1398-1429     lift 里手造：joinOfBrch（:1399）、mixedMemberTypeOf（:1422）、
   draft.addJoinNode(joinType, kInvalidNodeRef, body->armCount)（:1427）、liftedJoin/joinOfBrch 回填（:1428-1429）
```

## 二、今天"构造一次编辑会话"逐行

三处共用的是同一套内核设施，而不是各自的辅助函数：

```
src/kernel/include/camel/runtime/draft.h:825   gc_node_ref_t addBrchNode(Type *type, gc_node_ref_t joinRef, gc_cnt_t armCount, …)
src/kernel/include/camel/runtime/draft.h:828   gc_node_ref_t addJoinNode(Type *type, gc_node_ref_t brchRef, gc_cnt_t armCount, …)
src/kernel/runtime/draft_construct.cpp:288     GraphDraft::addJoinNode 实现
src/compile/include/camel/compile/gir/draft_graph_builder.h:148   DraftNodeRef addJoinNode(…)   （编译侧包装）
src/compile/src/gir/draft_graph_builder.cpp:253   return ref(draft().addJoinNode(type, brchNode.id, armCount));
```

逐行（以 `rule_expand.cpp` 为观察点，另两处同形）：

```
:1072   auto &draft = transaction.edit();          ← 一次编辑会话从这里开始（拿到 draft）
:1074   //  A branch's Join is made before the copy walks it, and its head is wired after
:1078   //  … the shape the other two writers … (`split.cpp#buildHalfBranch`, `jvp.cpp`'s lift)
:1080   std::unordered_map<gc_node_ref_t, gc_node_ref_t> joinOfBrch;    // body Brch -> 它指名的 Join
:1083   if (brch->kind != rt::GCNodeKind::Brch) continue;
:1087   if (brchBody == nullptr || brchBody->join == kInvalidNodeRef) continue;   ← 半个分支在树里是合法中间态
:1427   draft.addJoinNode(joinType, rt::kInvalidNodeRef, body->armCount);        （jvp.cpp 侧同样的调用）
```

**不变式（三处都靠注释维持，没有一处由代码守）**：`Join` 先造、先指 `Brch`；`Brch` 造出后 `Join` 被改写成"指向 Brch + 臂的结果"。中间态"`Brch.join == kInvalidNodeRef`"在 draft 里是允许存在的（`rule_expand.cpp:1087` 正是跳过它）。

**三份的差别**

- **`split.cpp:1372 buildHalfBranch` = 参照形状**：两份镜像的注释都点名它（`rule_expand.cpp:1078`），它按"half branch"一次给出臂与 Join 的关系，调用点两处（`:1528`、`:1632`）。
- **`rule_expand.cpp:1078`（copy-walk 形态）**：不是从零造分支，而是**复制一棵已有的 body**，先按 body 里每个 `Brch` 造 `Join`（`joinOfBrch` 映射），再在遍历中把 `Join` 接回 —— 差在"输入的臂是现成的"，它只负责造 Join 与回填。
- **`jvp.cpp` lift（类型合成形态）**：多一步 `mixedMemberTypeOf`（`:1422`）决定 Join 类型（`mixedJoinType` 优先、否则单一类型，`:1424`），差在"Join 的类型要算"，而前两份的类型是给的。

## 三、合成后的原语签名（第一版，已被 `D-1128-228` 改成三步 —— 见第五节）

一次成形的写法留在这里只为对照：它要求"臂数与类型在开始时就知道"，而前端的占位（`builder_control.cpp:2169-2170`）恰恰相反，于是第一版不得不给前端开一个例外。决策者的裁定是**例外是原语形状不对的信号**，所以下面这段作废，现行形状是第五节的 `beginBranch → addArm → finishBranch`。

```
// 内核编辑会话的一个原语：在 draft 上造一个完整的分支（Brch + Join 互相指名）
struct BranchDraft {
    rt::gc_node_ref_t brch;   // 选臂的节点；头部与条件线由调用方接
    rt::gc_node_ref_t join;   // 臂写下的值落地处
};

BranchDraft addBranch(
    runtime::GraphDraft &draft,
    camel::core::type::Type *joinType,   // 臂写下的值的类型（ArmType 合成交给调用方）
    gc_cnt_t armCount,
    rt::gc_node_ref_t headCond = rt::kInvalidNodeRef);  // 条件值可能还不存在 ⇒ 允许先空、后接线
```

- **输入**：draft、Join 的类型、臂数、条件值（可空）。
- **输出**：`{brch, join}` 两个互相指名的 ref，**一次返回**（不给调用方留下"只有一半"的机会）。
- **错误**：`armCount == 0`（拒绝）；`joinType == nullptr`（拒绝）；`headCond` 非空但与 `armCount` 不匹配（拒绝）。三者都是 draft 的 `fault`，不是异常。
- 与 `addBrchNode`/`addJoinNode` 的关系：**原语是同一次调用里的两者**；既有两个 `add*Node` 保留，供"改造已有分支"的路径（`rule_expand` 的 copy-walk 需要先造 Join、后造 Brch，仍可用它们，但要在原语之外显式写——见下条）。

**为什么它是原语而不是工具函数**：因为"分支"在内核里是**一个由两个节点互相指名才成立的对象**，任何只造一半的写法都会产生一个 draft 里合法、语义上不成立的分支；工具函数只省重复，原语守住不变式——三处今天都在用注释维持它，这就是它该落成原语的证据。

## 四、本轮边界

- **不写实现**：没有改 `src/`（`git diff --stat` 相对 `origin/integration` 只有本页）。
- 没改语义、没加保守近似、没动调度遍与后端。
- 顺序由负责人定：**先跑基线（三组，逐名，见 5.7）→ 把形状写进本页（第五节）→ 未合并枝数降到 20 以下再落代码**（就在本枝上，不新开）。
- 下一刀候选仍按这个顺序；落代码时第一笔建议 `split.cpp:1372` 的 `buildHalfBranch` 改调三步原语（它是参照形状，改它就能证明形状够用）。

## 五、形状定稿（`D-1128-228`）

### 5.1 三步，不是一次成形

```
BranchHandle beginBranch(runtime::GraphDraft &draft);   // 只登记"这里开始了一个分支"
void         addArm(BranchHandle, …);                   // 每臂一次：条件值、臂 region 的所有权
gc_node_ref_t finishBranch(BranchHandle);               // 唯一出口：造 Join 与 Brch、接臂结果、返回 Join
```

- **检查放在收尾**（`finishBranch`）：`armCount == 0`、`joinType == nullptr`、条件值与臂数不符，三者都是 draft 的 `fault`，不是异常。理由一句话：**臂数与类型只有收尾时才知道**，开始时报的是猜。
- **前端不需要例外**：`builder_control.cpp:2163 buildBranch` 今天就是"先占位（`:2169-2170` 的 `addJoinNode(nullptr, nullptr, 0)`）→ 后定类型（`:2234`/`:2237`/`:2247`）→ 连臂（`:2394`）→ 收尾（`:2636` return）"。这就是 `beginBranch → addArm → finishBranch`；第一版那个"一次成形 + 前端例外"是把形状写错了拿例外去补。
- **两阶段与复用已有 Join 是同一原语的重载，不是第二种入口**：`rule_expand.cpp:1094-1095`+`:1391`、`jvp.cpp:1426-1427`+`:2263` 是"Join 先行、Brch 后到"；`defunctionalize.cpp:621-622` 是"复用已有 `place` 当 Join"。两者都表达为 `beginBranch(draft, existingJoin = kInvalid)`，收尾时才造另一半。

### 5.2 防漏：`finishBranch` 是唯一出口

检查从开始挪到收尾，就多了一条新的静默路径：**有人忘了收尾，会留下半截分支**。所以：

- `finishBranch` 是唯一出口；**未收尾而 draft 被提交/销毁 ⇒ 响亮报错**，并说明是哪个分支没收尾（身份取 `beginBranch` 时的调用点/origin）。
- 不静默留残枝：今天的"中间态"（`Brch.join == kInvalidNodeRef`，`rule_expand.cpp:1087` 跳过它）在旧机制里是合法的，在新原语里**必须不是**——否则防漏等于没做。

### 5.3 第二件：带端口的区域（第 3 条两库耦合的落点）

`buildReverseCondRegion`（`src/stdlib/autodiff/pullback.cpp:5646-5658`）**不造分支**：它给 region 加端口 → `setRegionPorts` → 造一个 `:op/ge_l` 比较 → `setRegionResult`，用的是 pullback 局部助手 `addPort`(:417)、`addOper`(:353)、`addLoopInt`(:2176)。`walk.cpp:3834` 调它，而这是 `walk.cpp:22` 的 `#include "../../autodiff/pullback.h"` 与 `src/stdlib/transforms/CMakeLists.txt:27-28` 的 `LINK_MODULES autodiff` 的**唯一理由**。

内核今天已有 `addPortNode`（`draft.h:815`）与 `setRegionPorts`（`draft.h:1199`），缺的只是那六行的组合：

```
gc_node_ref_t addRegionPorts(runtime::GraphDraft &, uint32_t region,
                             std::span<Type *const> stateTypes);   // 端口 + 结果由调用方写
```

⇒ 原语集是**两件**：`{ beginBranch/addArm/finishBranch, addRegionPorts }`。只给分支那一件，`walk.cpp:22` 的 include 与 `LINK_MODULES autodiff` 拆不掉，第 3 条等于没做。

### 5.4 八处调用点都走原语（今天是 8 处 / 7 文件）

| # | 站点 | 形态 | 三步里怎么落 |
|---|---|---|---|
| 1 | `split.cpp:1384-1385`（`buildHalfBranch`，调用点 `:1528`/`:1632`，收尾 `:1419`） | 一次成形 | `begin`+每臂`addArm`+`finish` |
| 2 | `walk.cpp:2001-2006`（收尾 `:2069`） | 一次成形 | 同上 |
| 3 | `walk.cpp:3232-3237`（反向循环"再来一轮"，2 臂） | 一次成形 | 同上 |
| 4 | `pullback.cpp:1329-1330`（收尾 `:1370`） | 一次成形 | 同上 |
| 5 | `defunctionalize.cpp:621-632`（收尾 `:648-654`） | Join 可复用 | `beginBranch(draft, place)` |
| 6 | `rule_expand.cpp:1094-1095` + `:1391`（收尾 `:1444-1464`） | Join 先行 | `beginBranch` 早、`addArm` 晚 |
| 7 | `jvp.cpp:1426-1427` + `:2263`（收尾 `:3145`） | Join 先行 + 类型合成 | 同上 |
| 8 | `builder_control.cpp:2169-2170`（前端占位，收尾 `:2636`） | 先占位后定类型 | 同上（**不再需要例外**） |

**要随合并删掉的注释**：`pullback.cpp:1350-1352`（"the other two writers of a branch in this tree"）、`rule_expand.cpp:1078`（点 `split.cpp#buildHalfBranch` 与 `jvp.cpp`'s lift）。它们把 8 处数成了 3 —— 这次合并不是"又多了一种写法"，是**把数错的那个数消灭掉**。

### 5.5 判据：一条性质、三条代理（落代码时逐条贴读数）

**性质**：能把一个 `Brch` 与一个 `Join` 配成对的代码路径**只有一条** —— 原语；一对分支**只在收尾时**存在。

**代理 1**（今天要清零的是七个文件里的 16 行）：
```
git grep -n 'addBrchNode\|addJoinNode' -- src modules
```
除内核实现（`src/kernel/runtime/draft_construct.cpp:273/288`）与声明（`src/kernel/include/camel/runtime/draft.h:825/828`）那 4 行、编译侧包装 6 行外**为 0**。今天的 16 行分布：`split.cpp` 2、`walk.cpp` 4、`pullback.cpp` 2、`defunctionalize.cpp` 2、`jvp.cpp` 2、`rule_expand.cpp` 2、`builder_control.cpp` 2。包装 `draft_graph_builder.h:146/149` 可保留，但必须是原语转发，不是自己造。

**代理 2**（今天 5 行，其中 2 行代码、3 行文字）：
```
git grep -n 'setBrchJoin' -- src modules
```
今天实测（`op-names` 枝尖，逐行）：
```
src/kernel/include/camel/runtime/draft.h:1217          void setBrchJoin(brch, join);      ← 声明，保留
src/kernel/runtime/draft_regions.cpp:63                实现                              ← 保留
src/stdlib/test/broken_boundary.cpp:167                draft.setBrchJoin(brch, other);   ← 故意造不一致的 draft 去测编码器
src/kernel/include/camel/runtime/graph_ref_check.h:46  （注释：那种情形应先 setBrchJoin）
src/stdlib/test/include/camel/passes/test/broken_boundary.h:61  （注释：fixture 的说明）
```
落代码后这 5 行**一行都不多**：声明与实现保留，两处注释随 fixture 一起改字，唯一的调用点是那个故意造坏图的 fixture。
为什么必须有这一条：`setBrchJoin` 是"造完之后把 `Brch` 指到某个 `Join`"的带类型写法，它能造出半截分支，而代理 1 的 grep **抓不到它** —— 一条判据只按加法入口去数，就会被一个 setter 绕过。

**代理 3**（前端没有例外分支）：
```
git grep -n 'placeholder\|armCount == 0' -- src/compile/src/gir/builder_control.cpp
```
该文件今天唯一的 `placeholder` 在 `:4631`，说的是 `void[]` 的**类型占位**，与分支占位无关；落实现时这两件事**分开写**，否则这条会误报。

**三条代理都过 ≠ 性质成立**。代理是"今天已知的入口都关了"的读数，性质是"只有一条路"的断言：有人在别处新写一个 setter（或直接往 payload 里写 `GCBrchBody`），三个 grep 仍可以为 0。所以落代码时**另要一条守性质的断言**（提交时检查"每个 `Brch` 的 join 都由 `finishBranch` 写成"，而不是只数拼写）。这页最该防的就是"代理绿了、性质没了"。

**两层检查，别把收尾那道当唯一一道**：`docs/cli.md:512` —— 每次提交的图（含前端编码）在 **release 构建里也**做结构校验，其中就有 `BRCH`/`JOIN` 的臂数与其它交叉引用，违规是 `RuntimeDiag::PassInternalError`。所以收尾那道是**早、且点名**的，提交那道是**兜底**；"删掉收尾检查也没事"是错的 —— 兜底只保证图不自相矛盾，不保证调用方知道自己漏了收尾。

### 5.6 占位路径的用例：覆盖有、点名没有

- `Builder::buildBranch` 今天有 **16 个调用点**（`builder_control.cpp:1209/1276/1364/1512/1876/1947/2020/2049/2057/2078/2097/4207/4350`、`builder_enum.cpp:604/613`、`builder_generator.cpp:505`）：任何 `if`/`match`/`??` 都走"先开始后加臂"，valueless 分支在 `:1875-1876`。
- 要补的不是"再来一个 if"，而是把**"先开始、后加臂"钉住**的最小用例：一个 `if` 无 else（valueless）+ 断言 gir 里该 Join/Brch 的 `armCount` 与类型 —— 进 `test/plans/feat/compile/branch_exit.plan.toml`（已有 `unused_arm_exit`/`used_arm_exit`/`unused_arm_exit.wno`/`unused_arm_exit.werror` 四条）。
- **断言文本先读真输出再写**：`std::gir` 的节点行是 `label="…", type="BRCH"` 形（`test/plans/feat/compile/collections.plan.toml:515` 断的就是 `type="BRCH"`），但全仓**没有一处计划断言过 gir 里的臂数**，`test/goldens/` 在这棵树上是空的（快照跑出来才有）。落那一笔时先实跑那个 `if` 无 else 的程序，把该 `Join`/`Brch` 的那一行 `std::gir` **原文**抄进页与提交里当固定文本 —— 后来人拿它比，不必再猜字段。
- 用例只断**公开可观察**的事（程序的输出与退出码、`std::gir` 打出来的文本），不断言任何内部 API；它并进落代码那一笔，并在**改前基 `0a0a3c2b59` 与改后**各跑一次、两处都 `[PASS]` 才算守护（改前若红，说明它断的不是今天的行为，改写或撤，不硬塞）。

### 5.7 基线读数（`0a0a3c2b59`，三组、逐名）

命令形状（一次一个计划集）：`camel-remote.ps1 -Path . -Plan '<一份>' -Tier fast -Jobs 2 -NoGpuWatch -SlotWaitSeconds 900 -QueueOnTreeLock`；三组运行前后 `git -C op-names status --porcelain` 都是 **0 行**。

| 组 | 计划 | `[SUMMARY]` | 红名（逐名） |
|---|---|---|---|
| 1 | `test/plans/feat/trans` | `total: 105, pass: 101, fail: 4` | `dump_after_each_pass`、`macro_body_effect_stage`、`every_generator_writes_source_the_parser_reads`、`canonical_pairing` |
| 2 | `test/plans/feat/opt/defun.plan.toml` | `total: 23, pass: 23, fail: 0` | 无 |
| 3 | `test/plans/feat/compile` | `total: 2741, pass: 2725, fail: 13, known failures: 3` | `sync.pure_call_has_no_edge_to_the_statement_beside_it`、`passes_never_run_json`、`stream.interval_loop_not_materialised`、`region_roots.writing_freedom_of_two_writes`、`stated_mean_axis_answered_by_the_engine.nvm`、`transpose_runs_a_loop_rounds_backwards.nvm`、`transpose_loop_escape.names_the_value_one_read.nvm`、`transpose_loop_escape.one_value_read_twice_is_one_capture.nvm`、`transpose_loop_escape.two_values_of_two_kinds.nvm`、`transpose_loop_escape.two_states_before_the_escape.nvm`、`transpose_loop_escape.second_state_of_the_same_loop.nvm`、`transpose_loop_escape.int_is_a_zero_tangent_space.nvm`、`cml_var_holding_a_lambda` |

三组的 `BUILD_EXIT=0`，`[provenance] tip 0a0a3c2b59…`。

**读数限制（必须一起读）**：三次运行宿主的 1m load 为 `30.66` / `35` / `40.01`，`camel-remote` 自己打了 `WARNING: 1m load … > 8 -- readings taken now are not comparable to quiet-host readings`。所以这组数只当**基线名册**用：13 条红里 `transpose_loop_escape` 家族、`region_roots.writing_freedom_of_two_writes`、`passes_never_run_json`、`cml_var_holding_a_lambda` 在 11-24 至 11-28 的页里都有记录，是**既有红**，不是这一枝造成的（这一枝 `src/` 零改动）。不当性能读数，也不与安静宿主比。