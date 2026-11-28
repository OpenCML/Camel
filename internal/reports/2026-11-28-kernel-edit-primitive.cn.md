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

## 三、合成后的原语签名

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
- 下一刀请负责人指定（候选：先给 `addBranch` 签名与 `split.cpp:1372` 的调用替换，或先把"中间态由代码守"落成断言）。