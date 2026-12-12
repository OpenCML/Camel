# 交接：`1224` 的"元组空间含流"（EACH 侧）

写于 12-13 凌晨。给接手 `lane/C-1210-1224-stream-loop-delivery` 的新会话：**第一句就按本页做，别从零读代码。**

## 事务
事项 `release-0-3-0`；卡 `C-1210-1224`（"同一句'空间是流'：交付字节与消费两侧一起落"）。
枝 `lane/C-1210-1224-stream-loop-delivery`，工作树 `D:\Projects\Camel-wt\stream-loop-delivery`。
**交回时枝尖已推到 `5a3571f637`**，另有**一处未提交改动**在 `src/compile/src/gir/builder_control.cpp`（`iterableElements` 元组支加流分量元素类型 + 注释"这是元组轮类型的唯一入口，LOOP 侧读同一入口"）。**先 `git status --porcelain` 核这一处还在不在**；不在就按本页第 3 条重做。

## 现状一句话
**这一枝现在让 6 个库编不过（`array, opt, random, re, str, vjp`）、落不了。** 交付字节与 `collect` 那半（`s as T[]`）已就位；剩下的是**消费侧**：空间是流、以及元组空间里含流分量。

## 三条库红与它们的归属（已读到，不必重查）
```
stream.cml:44:38   'for' takes the elements of an array, a string, a map, a tensor ...
stream.cml:101:31  The source of this list comprehension has type '(int.., Range)'
stream.cml:136:31  The source of this list comprehension has type '(int.., string..)'
```
- `:101`/`:136` = `take`/`zip`，**元组空间含流分量**，`iterableElements` 元组支答 `nullptr`（`builder_control.cpp` 元组支，`:2673` 那一格）。
- `:44` = `LoopSequenceNotIterable`，全树只有 `builder_control.cpp:3971` 一处抛出；判为**甲**：`pairs` 的根**是** `StreamType`（`stream.cml:27` `unfold`、`:35` 来自 `iterate`，都写 `=> T..`），但泛型体里**元素类型未代入**，`elemType()` 在这个位置拿到"未定"，`:3948-3968` 交空 ⇒ 落到 `:3971`。**乙（根不是流）已排除。**

## 要做的事（顺序固定，一次写完再编）
1. **甲**：`iterableElements` 与 `:3948-3968` 在"流元素类型尚未定"时**原位交出那个未定的类型**，不答空（元组支同理）；
2. **(a1) 元组含流的新路径**：`visitEachNode` 的元组支拆两条——**分量全是 array/string/range ⇒ 今天那条一字不改**（`count = min(各分量长度)`、`0..count-1` 区间、`idx_arr`/`idx_str`/`range_nth` 三个按位置读的写法）；**含流分量 ⇒ 新的逐分量拉取路径**（每个流分量建端口、接 `cursorSlot+i`，**拉取有序、体并发**，轮数不由 GIR 预算）。约 130 行。
3. 与那处 `iterableElements` 改动**合成一笔**提交。
4. `clang++ -fsyntax-only`（断言开，不传 `-DNDEBUG`）先过，**再一次构建**。

## 语义（已裁定，不要再问）
- EACH/推导式**以流为迭代空间是既定设计**：`reference/repetition.cn.md:79`、`:95`；`values.cn.md#3.3`（"迭代空间是流 … 交出流"、"要从流得到数组写 `->collect`"、"序列函数的输出跟着输入走"）。
- 元组空间 = 各分量同步各取一个，**任一边结束就结束**（`reference/streams.cn.md:99`）。⇒ **轮数由执行层逐分量拉取决定**，不是 GIR 预算。
- `each-exec` **已有**"一轮拉一个"的机器：`loop_frame.h:348` `pullOneStreamElement`、`:212-217`（`cursorSlot != UINT32_MAX` 时轮开始时拉好、放进体端口）；计划侧 `exec_plan.cpp:395-412` **已按流分量个数**发 `cursorSlot/cursorCount`。
- 交付按 `delivery` 字节：流空间 + `as T[]` ⇒ 数组（`collect`），否则跟空间走（`take`/`zip` 交流）。
- 流空间上 `keep`/`first`/`fastest` **保持今天的拒绝**（另卡 `C-1210-1249`），**不许顺手放开**。
- `:3351` 那个"`streamWalk && 推导式 ⇒ 拒绝`"是**遗留**，已在 `5a3571f637` 删掉。

## 判据（这一趟构建要一次拿全）
1. **6 库全编过**（`library:` 行消失）、`fail ≤ 30`；
2. `[1,2,3]->stream->collect` 与 `->collect->last` 三后端；
3. `std::gir`/`std::jgir` 两图：`collect` 的 EACH 带 `to_array`、推导式不带；
4. `[1,2,3] as int[]` 恒等；
5. `take`/`zip` 真跑值对（流长 3、范围长 5 ⇒ 3 个）；
6. 交回里**指真行**说明"体不被拉取顺序串行化"（`loop_frame.h:212-217` + `bindEachRound` 的 `frame.set(...)`）。

## 纪律
- 构建账：**累计 12 次、其中 4 次是编译错**。这一条活的目标是"一次写完 → 语法检查 → **一次构建**拿到上面 6 条"，不是再试一版；不达标先贴原文。
- 边界：`builder_control.cpp` 这一段**只有本枝在写**；`1244`（`loop` 的 for 头装一列名字）**等这枝落完之后**才动 GIR 侧，别碰 `visitLoopNode` 的绑名字逻辑。
- 交回第一句：**这一枝现在让 6 库编不过、落不了**（做完且达标之后才改这句）。
## 12-13 补：`甲` 的前提被查证推翻，以及 (a1) 的精确落点

**甲不成立**（两处 grep，零构建）：树里**没有"未定类型"这种对象**（`git grep 'static Type \*Unknown' src/kernel/include/camel/core/type` 无命中；只有 `TypeVarType`，`typevar.h:42`），也**没有** `StreamType::create(nullptr)` 的调用点（全树 0 处）。⇒ "流的元素类型是 null、于是被当空处理"**没有代码支撑**。
**新的解释（待证）**：`stream.cml:44` 的 `for q in pairs while …` 里 **`spaceDeclaredType` 没拿到**，于是 `:3028`/`:3948` 那两处"声明类型是流"的分支**根本没进**，直接落到 `iterableElements`，而它对**纯流**没有分支（`:2677` 之后走 `__iter__` 查找 → 空 → `:3971` 报 `LoopSequenceNotIterable`）。
⇒ **接手第一件事**：读 `builder_control.cpp:3935-3955`，定 `spaceDeclaredType` 从哪来、为什么 `for … while` 这一形态拿不到它。**读到定论再决定改哪一层**；不要按"交出未定类型"改。

**(a1) 的精确落点**（照抄，别重新找）：
1. **入口条件唯一落点**：`:3091`（`node_handle_t count = nullptr;`）之后加 `const bool hasStreamComponent = <遍历分量判 TypeCode::Stream>;`，随后 `if (hasStreamComponent) { …新路径… } else { …今天这条… }`。**它在 `:3094` 的 `for (size_t i = 0; i < spaceTuple->size(); ++i)` 之前。**
2. **一字不改**：`:3048` `tupleComponentRead` 容器；`:3103-3131` 三个读法（array `:3107-3114`、string `:3118-3125`、range `:3128-3131`，**它们是就地 push 进 `tupleComponentRead` 的匿名 lambda，没有名字**）；`:3140-3144` 的 `count = min(...)`；`:3156-3160` 的 `0..count-1` 区间；`iterableElements` 元组支整段（除已落的那条流分量元素类型）。
3. **唯一约定**：`tupleComponentRead` 的**第 i 项 = 第 i 个分量的读法**。新路径与那三个匿名 lambda **并列**（同样 push 一个"按端口取值"的读法），**不改它们**。
## 12-13 补二：`:44` 的落点定到 `k > 0` 这道闸（比代码值钱的一条读数）

**结论（二选一已答）**：`spaceDeclaredType` **取到了**、类型**就是** `StreamType`；把它排除在"空间是流"分支之外的唯一条件在 `builder_control.cpp:3941` 末尾的 **`&& k > 0`**（`k` = 循环的 state 个数）。

```
L3940  if (!intervalIterable && spaceDeclaredType != nullptr &&
L3941      spaceDeclaredType->code() == TypeCode::Stream && k > 0) {
L3951      streamRecipeSpace = true;
L3953      elementType = static_cast<StreamType *>(spaceDeclaredType)->elemType();
L3961  }
L3962  if (!intervalIterable && !streamRecipeSpace) { … 落到 iterableElements … :3971 LoopSequenceNotIterable }
```

`stream.cml:44` 的 `let kept = loop for q in pairs while q != null do q` **头里没有 state**（值由体给；`stream.cml:41-44` 的注释自己写着 "a loop whose head carries no state hands out the values its body gives"）⇒ **`k == 0`** ⇒ 整条流分支被跳过 ⇒ 落到 `iterableElements`，而它对**纯流**没有分支（`:2677` 之后走 `__iter__` → 空）⇒ `:3971`。

⇒ **`:44` 的落点是「LOOP 头（无 state 的 `loop for`）」这一层，不是 `iterableElements`**。那另一条岔路（`iterableElements` 对纯流没分支）是 `take`/`zip` 走的，别混。

**第四条读数（接手必读）**：**`:3941` 的 `k > 0` 是"空间是流"今天唯一的闸。**

**要做的事**：放宽这道闸之前先读两处（零构建）——① `sequence` 在 `k == 0` 时是否仍存在（`:3951-3958` 依赖它）；② `exec_plan.cpp` 给"无 state 的流循环"发的游标（`streamLoops` 计数是**空间**的属性，与 state 个数无关，按此它应当已经发）。**两处都成立 ⇒ 放宽 `k > 0` 属于 `1224` 这一枝**（设计原文没有"必须有 state"这一条）；**任一处不成立 ⇒ 停手报协调者**，不自己补机器。

## 怎么核一个页面在不在尖上（读不到 ≠ 没有）

远端 ref 是本地缓存：**过期时 `git grep <ref>` 不报错，只安静地回答"没有"**。所以"这一页不在"这句话，只能由下面两条命令给出，不能由 `git grep` 或工作树里的 `ls` 给出。

```bash
# 1) 先把要问的那条线取新（integration 为例）
git fetch origin '+refs/heads/integration:refs/remotes/origin/integration'

# 2) 问这一页在不在：退出 0 = 在；非 0 = 不在（fatal: path ... does not exist）
git cat-file -e refs/remotes/origin/integration:internal/work/release-0-3-0/handoff-tuple-stream-space.md; echo $?

# 3) 在的话读它（或整页导出给别的机器核）
git show refs/remotes/origin/integration:internal/work/release-0-3-0/handoff-tuple-stream-space.md | head -40
```

要回答"某一族页只有哪几页"，同样先钉住 ref 再列目录，别列工作树：

```bash
git ls-tree --name-only refs/remotes/origin/integration:docs/design/release/repetition/
```

两句话记住：**工作树里没有 ≠ 那条线上没有**（检出的可能不是那条线）；**`git grep <ref>` 说没有 ≠ 那条线上没有**（ref 可能过期）。两种"读不到"都先按上面把 ref 取新、把路径钉死，再下"没有"的结论。
