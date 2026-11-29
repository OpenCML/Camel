# canonical 文档里该不该比「类型号」

- 时间：2026-11-29
- 缘起：`test/plans/feat/compile/region_roots.plan.toml#region_roots.writing_freedom_of_two_writes` 的一条红
- 对象：`src/stdlib/std/gir/json/gir_canonical.cpp`（`addType`、`collectTypes`）、`test/tools/writing-freedom.mjs`（`region_write`、节点形状）
- 相关：`internal/questions/2026-11-27-does-a-type-table-belong-to-a-context.cn.md`（类型号的空间分两段：进程前缀 + 每个 `Context` 自己的表）

## ① 现象

这条用例要钉的是「同一区域内两条写、两种书写顺序，是**一张** canonical 图」（`test/plans/feat/compile/region_roots.plan.toml:214`：`expect_stdout_contains = ["expect=same-graph", "[graph] seed_first same_graph"]`；两个用例是 `test/cases/compile/region_roots/write_order_print_first.cml` 与 `write_order_seed_first.cml`，比较方式见 `test/tools/writing-freedom.mjs:254-261`）。

实跑红，两边第一个不同的字节落在一个节点的 `"type"` 上（原文）：

```
[stdout]   print_first   53 |           "inputs": [],
[stdout]   print_first   54 |           "kind": "DATA",
[stdout]   print_first   55 >           "type": 4,
[stdout]   print_first   56 |           "value": {
[stdout]   print_first   57 |             "k": "i64",
[stdout]   seed_first   53 |           "inputs": [],
[stdout]   seed_first   54 |           "kind": "DATA",
[stdout]   seed_first   55 >           "type": 2,
[stdout]   seed_first   56 |           "value": {
```

同一个节点：`kind` 相同（`DATA`），紧跟的值两侧都打印 `"k": "i64"`，只有 `"type"` 的数是 4 与 2。

## ② 那个数是「本文档类型表里的下标」

- 文档里每个类型引用写的是**下标**：`{"type", addType(...)}`（`gir_canonical.cpp:619`、`:640`、`:645`、`:652`、`:1068`、`:1152`），配套一张 `{"types", typeEntries_}`（`:174`）。所以 `"type": 4` 的含义只是「本文档 types 表第 4 项」。
- 表**按结构去重**：`addType` 用 `typeKey(t)`（`:452`）当键，`typeIndexByKey_` 命中就复用同一项（`:559-576`）⇒ 一份文档里，结构相同的两个类型不会占两个下标。
- 但**下标取「首次出现顺序」**：`const size_t index = typeEntries_.size();`（`:572`），而 `collectTypes()`（`:705-721`）按 `graphs_` 与 `graph->nodes()` 的迭代顺序把类型过一遍。⇒ 同一组类型、不同的遍历顺序，得到不同的下标。
- 两个写法恰好制造这种差：canonical 的节点顺序本来就随书写顺序变（`writing-freedom.mjs:248-253` 自己写着：canonical 文档按节点被写下的顺序编号，换两行顺序就会让两个节点换号）。节点号在节点层被**重新编过**（`numbers[g]`），类型号没有经过同一层对应。

## ③ 为什么类型号不该成为比较对象

1. `"type": 4` 单独读不出来任何东西：它是**本文档** types 表的位置。拿两份文档的这个数比，比的是两张表的**排列**，不是类型。
2. 这条用例的判词是「两种写法是同一张 canonical 图」。两份文档的节点、算子、值、边都一样，只有表的排列不同 —— 那是表示层的编号，不是图的事实。
3. `same-graph` 这个比较存在的理由正是「有对应关系地比」：它已经把节点号当布局抹掉（`writing-freedom.mjs:362-384`，节点形状「不带它站在哪」，`id` 不读），却没有对类型号做同样的处理 —— 一处按结构对应，另一处按数字相等。
4. 这条红里两侧 `value` 都打印 `{"k": "i64"}`，所以至少在这一处两个数指向的**不是**两个不同的类型；若 `"type"` 真承载类型差异，抹掉它应当让某条真差异消失，而这里不是。
5. 还有一层放大：两个写法是**两次独立编译**（两次 `camel` 调用）。`internal/questions/2026-11-27-does-a-type-table-belong-to-a-context.cn.md` 定的编号口径是「内置类型在进程前缀里编号固定，其余一切由 `Context` 自己的表在编译中 intern」⇒ 两份不同程序的类型编号空间本来就不必相同，把它们按数字比，等于假设两次编译的 intern 顺序一致。

## ④ 不主张改法

三个方向各有代价，本页不下判词：类型表按 key 排序、比较时先对齐两张类型表、给类型一个与顺序无关的名字。要判的是「canonical 文档的承诺到哪一层：只承诺节点与边的对应，还是也承诺每个引用处处一致」。这是设计页与作者的裁定，不属于这条读数能回答的问题。

## 答复（决策者，2026-11-29）

不该随写法变。设计原则 9.5：默认编号是规范编号、与创建顺序无关；canonical 文档自己的节点也按规范编号。唯独收类型那一步按节点的槽顺序收，把拼写漏进了类型下标。

改在产出处：按规范顺序收类型（图表的顺序若不是规范的，一并改）；不在比较器里对齐两张表。`test/tools/writing-freedom.mjs` 里"按书写顺序编号"那句已过时，一并改。验收：`region_roots.writing_freedom_of_two_writes` 转绿，之后 `region_write` 可以改成 `identical`。

## ⑤ 裁决与追记（2026-11-29，`D-1129-007`）

**两层分开定，两条都成立，互不取消。**

**（一）E3 的比较器按内容读（比较侧）**：逐函数比较时，`signature` 与节点 `type` 的**下标解析成类型文本**、`g<i>` 解析成**被引用图的内容**，再逐字节比。**这不是迁就，是"同一个函数"的正确定义**：一个函数的规范形不该随文档里**别的函数在不在**而变；内联会改变图集合，下标跟着平移是**文档层面**的事，不是这个函数的属性。⇒ 规则写在比较脚本里、带一句"为什么"（就用上面这句）；读数页与报点里写明**口径**，**不写成"修好了几条"**。

**（二）写侧的编号要由内容定（文档侧，照派）**：同一图集合下，`types` 表与图编号要**按规范顺序**定，不取"遍历/追加的次序"。物证（`lane-misc`，2026-11-29 读数）：`src/stdlib/std/gir/json/gir_canonical.cpp:143` 图 id 取 `collectReachableGraphs` 的**位置**、`:572` 类型下标取 `typeEntries_.size()`（**追加次序**，`:154-159` 的注释自认"先写图才定住类型表"）⇒ 内联改了图集合与遍历次序，同一段类型文本被追加到不同位置。**24/24 条 `order_or_numbers_only` 都是这一类**：`nodes` 的 id 序列两份文档逐一对齐，唯一变的是 `signature`（22 条，两条下标指向的类型文本完全相同）与图 id 平移（2 条，`g6`→`g5`）。**判词：借位的不是 `number`（格 1 那处是 `active_`），是文档的 `types` 表与图 id——"文档里的编号不是内容的函数"。**

**影响（口径变化，不是代码收益）**：`test/cases/opt` 246 程序 × plain/after_inline，一致比例从 `750/1085 = 69.12%` 改为 **`≥772/1085 = 71.15%`**（上界 `774/1085 = 71.34%`，差的 2 条待验"两张图内容是否同一"）。剩下 311 条（`graph_changed 222` / `kinds_changed 19` / `carried_changed 70`）是真·图变化，不属于"同一张图给出不同编号"。

**影响（口径变化，不是代码收益）**：`test/cases/opt` 246 程序 × plain/after_inline，一致比例从 `750/1085 = 69.12%` 改为 **`774/1085 = 71.34%`**——**24/24 条全部是位置编号，不是区间**。那 2 条图 id 已验完：`adb67e081/rc00_seed27::g4` 与 `e9/rc00_seed27::g4` 里一个函数值节点写 `callee: g6`（plain）与 `g5`（after），而 after 的 `g5` 与 plain 的 `g6` 是**同一张图**（节点数 2/2、`signature` 类型文本逐字相同；把 id 换成本图规范次序的位置、`type` 下标换回类型文本、`callee` 换回被指图的内容后**逐节点相等**）——机制是 plain 的 `g5`（3 节点）/`g6`（2 节点）在 after 里**交换了位置**，因为 `collectReachableGraphs` 的遍历次序变了而 `:143` 用遍历位置命名。剩下 311 条（`graph_changed 222` / `kinds_changed 19` / `carried_changed 70`）是真·图变化，不属于"同一张图给出不同编号"；分母不变（246 程序 / 两变体都编过 241 / 函数成对 1085 / 编不过 5 条单列 / `too_large` 0）。
