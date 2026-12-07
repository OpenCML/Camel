# 收集槽的「某轮不追加」在 `LOOP` 的值里怎么表示？

**提给：负责人**（形状问题，按 `docs/design-principles.cn.md` 的规矩不由实现决定）

## 一句话

带 `if` 的推导式降成 `LOOP` 之后，**某一轮不追加**这件事，要不要在 `LOOP` 的值元组里占一段 presence？现存文字三条互相不够用，且其中一条与代码相反。

## 三条依据，逐条引原文

1. **生效的语义要求** —— `docs/design-principles-log.cn.md` L867（已生效）：
   > 推导式是按下标顺序收集的 `LOOP`……`[e for x in xs if c]` 是循环的语法糖，图上是 `LOOP`，结果与效应的顺序都确定……前端不再按冲突选降级，一律建 `LOOP`。

   它定了**只能收条件成立的轮**，**没有一个字**说值元组怎么表示。

2. **现行值形状的明文** —— `docs/design/op-semantics/README.cn.md` §11.2 **I18**：
   > 节点的值类型是 `k + s` 元组……循环体图的返回类型恰好是 `(状态类型…, 元素类型…)`（**与值类型逐位、严格相等，不做可赋值放宽**）

   同文 §11.6 再说一遍 `k + s`，并写"执行器每轮把 `vc` 原地追加到对应数组，不需要另建算子"。**没有 presence 的位置。**

3. **代码里已经这么做了** —— `src/kernel/include/camel/runtime/loop.h:30-43`（`#LoopView` 的收集槽一节）：
   > Such a slot therefore hands its round on as a pair -- (present, value) -- …… the value has k components in the state, then either s arrays (the plain form) or s pairs (the pair form). `valueComponentCount()` answers k + s and k + 2s for the two forms, and **every reader asks it instead of adding an offset itself**.

   即：**配对形态 `k + 2s` 只存在于代码与其头注释里**。`git grep 'k + 2s|presence|配对' -- docs` **零命中**；`docs/design-principles.cn.md` §3.10 那两句（"每轮产出一个值、按轮次收集成数组""每轮向状态数组追加一个值"）描述的也是平形态。

## 今晚这条缺口造成的实际后果

`export_each_if` / `ort_each_if` 在**标准重写 `std::opt`** 上静默段错误（`rc=139`，stdout/stderr 全空）。前缀二分到的第一步是 `std::cxx::algebra`——它是 C++ pass 调 Camel 侧的 `rules::simplify`；`git grep 'collectionsAreConditional|collectionPresentOf|collectionCount()' -- src/stdlib` **零命中** ⇒ 规则/提取那条链**没有一处读过 presence**，它按 I18 的 `k + s` 读一个实际是 `k + 2s` 的元组。

而 GIR 侧是对的：探针读数 `LOOP for … value_type="(f32[], bool, f32[])"`，配对形态在图上确实存在；`labels` 那条用例已转绿。

## 要定的一件事（以及它决定的三条路）

**问：带条件的推导式降成 `LOOP` 之后，"某轮不追加"要不要在值里占一段 presence？**

- **要** ⇒ `I18`／§11.6／§3.10／`docs/design/repetition/README.cn.md` 四处明文都要补一句"收集槽可以某些轮不加，值里有一段 presence"，并补一句"重写里读者一律走 `valueComponentCount()`，不许自己加偏移"。
- **不要** ⇒ GIR 侧两处 `k + 2s` 分支与 `loop.h` 那一节一起重做，`LoopView::collectionPresentOf` / `collectionsAreConditional` 作废；那么"只能用条件成立的轮"这条语义要求就得用别的形状表达。

**定了形状之后还有一问**：谁负责把它当带 presence 的元组来匹配——重写**之前**先降级成 `k + s`，还是 `rules::simplify` 的规则模式**显式认 presence**？今晚的段错误就是这条没有答案的直接后果。

**顺带一处互斥**：`export_each_if` / `ort_each_if` 的判据要求"条件收集可导出"，而 `src/stdlib/onnx/exporter.cpp:2927` 有一条"只在部分轮追加的槽**没有**导出"的判词——两条互斥，等上面定了再定判据。判据这边没人改。