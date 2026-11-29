# `opt::inline` 缺的那条边

**类型**：只读判断（**不改 `src/`、不改用例、不改模板、不推**）。读数取自枝 `lane/gauge-entry-value` 的树
`a823a57270`（只多临时探针文件，已删）：run `20261129_171142_92820_rbty`，三个 plan 文件，共 20 个候选
（8 + 7 + 5），`[SUMMARY] total: 3, pass: 3, fail: 0`。前页
`2026-11-29-the-loop-order-diagnostic-is-right-or-wrong.cn.md` 已判：16 格是优化器的账。

## 0 一句话

最小可复现是 **14 行**：一个 caller 从变量**读一次**（读的结果在调用之后**还要用**），一个被内联的 callee
**写一次**同一个变量。`opt::inline` 走一遍就拒，`std::cxx::inline` 走一遍照旧输出 `3 1`。
缺的边是**"那次读 → 内联进来的写"这条 order 边**：规则 `draft_inline.cpp#addSpliceOrderEdges`
（`src/kernel/runtime/draft_inline.cpp:1888`）只补 call 节点**自己站过**的 order / ctrl / sync 边，
而这条读与 call 之间只有一条 **data** 边 ⇒ 它的两个"前/后"表都是空的，函数在 `:1892` 就返回了。
**归类：该规则漏了一条边，属实现**（写得出"这对访问该谁先"，不是内联在这个形状上无解）。

## 1 最小例与两次读数

```camel
func ign(x: int, var c: int) => int sync {
    c += 1
    return 3
}
func line(var c: int) => int sync {
    let k = c
    let r = ign(k, c)
    return k + r
}
func main() sync {
    var v = 0
    println('{} {}'->format<line(v), v>)
    return 0
}
```

```
camel Q3.cml opt::inline        exit 1  0 行 stdout
  Q3.cml:2:7: 'graph::commit' … node 1 of graph 'line' (:var/get) … has no order against
  node 9 of graph 'line' (:op/assn_l) … (read variable / write variable) … 0x040001B1
camel Q3.cml std::cxx::inline   exit 0  1 行 stdout: 3 1
```

`Q3.cml:2:7` 是被内联的 `ign` 里那句 `c += 1`——**内联进来的那条写**。

**四步缩**（每一格都是"只跑一遍"）：8 个候选里只有"p2 的形状（写、读、调用、再写）"拒（三个探针的读数都在
`20261129_171142_92820_rbty` 这一次 run 里）；7 个候选里去掉 caller 自己的写、去掉 `* 3`、callee 读自己的参数
都还拒，而**读挪到调用之后**（`ign(0, c)` 再 `return r + c`）不拒；5 个候选里把读的输出留一处（`return k + r`）
仍拒，**读在调用之后不再用**（`return r`）就不拒。所以这个形状的三个要件是**读在调用之前 + callee 写同一个变量 + 读的结果在
调用之后还活着**；caller 自己不必再写，caller 也不必是 `var` 参数（`var d = n` 的局部变量一样复现）。

## 2 缺的那条边：规则、它搬了什么、没搬什么

调用链（每一处给行）：

- 规则的选择在 `src/stdlib/opt.cml#expandable`（`opt.cml:518-523`）：`writes_captures(n) == 0` 只挡
  "写**捕获**的调用"，**挡不住 callee 写自己的 `var` 形参**——那正是本例的 `ign(x, var c)`；
- 规则的动作在 `src/stdlib/opt.cml#do_expand`（`opt.cml:531-535`）：`inline_call(n)`（`:533`）；
- `inline_call` 是图模块的操作（`src/stdlib/graph/txn.cpp:1037-1045` `inlineCallKernel`，`:1042`
  `spliceCallInDraft`），实现在 `src/kernel/runtime/draft_inline.cpp#inlineCallableInDraft`（`:2183`）：
  `:2332` 把 callee 的体克隆进 caller（`addInlineRegion` `:2327`），`:2797` 把 caller 的链从 call 上
  接过去，**然后** `:2802-2814` 补 order 边；
- 补 order 边的规则是 `src/kernel/runtime/draft_inline.cpp#addSpliceOrderEdges`（`:1888`）：
  对体里每个"不可自由重排"的节点（`splicedBodyNeedsOrder` `:1843`，`:var/get` 与 `:op/assn_l` 都是），
  往 `before` 的每个链尾写一条 order 边（`:1905-1910`）、被 `after` 的每个节点写一条 order 边（`:1911-1918`），
  但只在同一 block region 里（`:1902`）。

它搬的是什么：`before` = `ctrlPreds ∪ callOrderInputs`，`after` = `callFollowers ∪ callOrderUsers`
（`:2802-2813`）——**call 节点自己站过的控制/链/顺序边**。本例的 `line` 里 call 一条都没有：

```
before-opt（`std::gir std::nop`）graph 'line'，全部边：
  N08 -> N09  NORM      # var 参数 → 读
  N09 -> N0A  NORM      # 读 → call（参数 0，`k`）
  N08 -> N0A  NORM      # var 参数 → call（参数 1，`c`，写通道）
  N09 -> N0B  NORM      # 读 → `k + r`
  N0A -> N0B  NORM      # call 结果 → `k + r`
```

一张只有 `NORM` 边的图：call 的 ctrl、sync、order 邻居都是空集 ⇒ `addSpliceOrderEdges` 在 `:1892-1894`
直接 return，**体里那条 `:op/assn_l` 一条 order 边也没拿到**。而"读在写之前"本来是由 `N09 -> N0A` 这条
**data** 边表示的（`docs/design/effects/edges.cn.md` 5.7：链链接让位给数据边的场合），call 一拆，这条边随
call 一起消失——被重接到体的消费者上，但它作为**顺序**的那层意思没有跟着走。commit 的检查
（`src/kernel/runtime/resources.cpp#orderIncomplete` `:2263`）要求同一区域里一对读写有 data/sync/order/GATE
之一，于是这一对立刻被抓住。

## 3 两侧对照：C++ 引擎补了什么

同一份最小例，`std::cxx::inline` 之后 graph 'line' 的相关边：

```
  N1C (:var/get) -> N20 (:var/get)  ORDER        N1C -> N21 (:op/assn_l)  ORDER
  N1C -> N23 (GATE) ORDER      N1C -> N24 (GATE) ORDER      N1C -> N25 (GATE) ORDER
  N1C -> N20  CTRL / SYNC      N20 -> N21  SYNC      N21 -> N23  SYNC
  N21 -> N17 (println 链) ORDER
```

**C++ 引擎把 caller 那次读对体里每一个节点都写了 order 边**（`N1C -> N21` 就是"读 → 内联进来的写"）。
Camel 的内联一个都没写。两张图只差这一层（其余 NORM/体内部 SYNC 都在），而这就是"合法/非法"的分界。

## 4 边界（这一步是为了说明它不是普遍坏）

- 只跑 Camel 的 `opt::fold`/`cse`/`dce` 不拒（前页矩阵）；
- C++ 的十一根单 stage 全过（前页矩阵），`std::cxx::inline` 在最小例上出正确结果；
- 同一份重写在 `var_pipelines.py` 的第 6 条流水线里**连过五遍**也出参考的 15 行；
- 本例换成 `var` 局部变量（`var d = n`）一样拒（Q5）；读在调用之后不再用（Q4）、或读挪到调用之后（P3/P7）
  都不拒——**缺的边只在"那次读的值跨过调用还活着"时才有可观测后果**，这也解释了为什么 176 格里只有 16 格撞上。

## 5 判词

**该规则漏了一条边，属实现。** 三条依据：①程序合法（不内联时对，C++ 内联后也对，`3 1`）；②要的那条边
有唯一答案——读的值必须在写之前取，前优化图的 `N09 -> N0A` 加 `N0A -> N0B` 已经把这个顺序说清楚了，
不是需要作者裁的"内联在这里语义不明"；③缺口在规则的一处选择上：`addSpliceOrderEdges` 的 `before` 只取
call 的 ctrl/order 前驱，**取不到与 call 以 data 边相连的前驱**，而 5.7 恰恰规定了"链链接让位、数据边代管顺序"
的场合——本例就是那个场合。C++ 引擎在同样的输入上补了这条边，两侧的差就是它。

给下一位 owner 的一句话：**要补的边是"体里的访问 × 同一 block region 里 call 之前的访问"之间那条
order 边，C++ 的 `N1C -> N21` 是它该有的样子。** 修法的判据见 §6，本页只定位、不实现。

## 6 本文不做的事：修法的判据，以及它怎么被反驳

**修法的一句话**：`addSpliceOrderEdges`（`draft_inline.cpp:1888`）的 `before` 除了 ctrl / order 前驱，
还必须包含**"以数据边把值喂给 call 的前驱"**（本例是 `:var/get` → call 的 NORM 边，前优化图里的
`N09 -> N0A`），否则体里的写与 call 之前的读之间没有 order 边——这正是 §2 里两个表都为空、函数在
`:1892-1894` 早退的那一处。

**这条判据怎么被反驳**（三条同时成立才算对；任一条不成立，就说明它不是这个缺口的解）：

1. **最小例翻绿**：`camel Q3.cml opt::inline` ⇒ exit 0，打印 `3 1`；
2. **边真的出现**：`camel Q3.cml opt::inline std::gir std::nop` 的图里出现一条"读 → 写"的 **ORDER** 边
   （对照 C++ 侧的 `N1C -> N21`），而不只是改走 GATE 或让 data 边绕过去——后者会把"顺序"换成"求值依赖"，
   在体里带分支或循环时不等价；
3. **不多红、不少绿**：`test/plans/feat/opt` 快层对父**逐名不变**。补 `before` 会动到每一处"体里带访问"的内联，
   这一条是唯一能说明它没有顺手改掉别处的读数。

本页不建枝、不写实现、不改 `src/`、不加 `known_fail`；在修法落地之前，`var_pipelines` 那 16 格仍然是红的
（前页的判词不变：它们的账在优化器）。

## 7 复现

```
camel Q3.cml opt::inline                 # exit 1，PassEffectOrder 0x040001B1
camel Q3.cml std::cxx::inline            # exit 0，打印 3 1
camel Q3.cml std::gir std::nop           # 前优化图（上面的边都在这一张里）
camel Q3.cml std::cxx::inline std::gir std::nop   # C++ 内联后的图
```

探针（三个 `.mjs`、三个 plan）在写本页后逐个删掉，`git status` 为空。候选程序由探针脚本按 §1 的四步
生成在 `out/opt-probe*/` 下，删探针时一并删掉。