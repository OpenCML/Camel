# 只读审计：七处"用种类回答形状的问题"，同族、无读数支持所以不改

`2026-11-29`，枝 `lane/equal-branch@6d6d15b38f`。只读：树未改一行、未跑计划、未建用例。

判据引 `src/kernel/include/camel/runtime/oper_shape.h:14-23`（`shapeOfOperation` 答"执行哪种操作"，OPER 读算子记录；`shapeOfKind` 答"携带哪个种类的 body"，OPER 答 `None`）与 `src/kernel/include/camel/runtime/node_kind.h:43-46`（`CAST`(2)／`COPY`(3) 两个种类已删，转换/复制现在是 `:op/cast`、`:op/copy` 的调用）⇒ `shapeOfKind` 的定义域**给不出** `Conversion`／`Clone`。

| 位置 | 判据原文 | 恒假 / 活 | 兜底在哪 |
|---|---|---|---|
| `src/kernel/runtime/draft_inline.cpp:500` | `if (shapeOfKind(header->kind) == OperShape::Conversion)` | 恒假 | **无兜底**：透过相等类型 CAST 的走法从不发生 |
| `src/kernel/runtime/draft_inline.cpp:516` | `if (shapeOfKind(header->kind) == OperShape::Clone \|\| header->kind == GCNodeKind::Dref)` | `Clone` 恒假，`Dref` 活 | 谓词退化 `kind == Dref` |
| `src/kernel/runtime/draft_inline.cpp:1583-1588` | `carriesValue = oper == Clone \｜\｜ oper == Conversion \｜\｜ kind == Dref` | 前两项恒假，`Dref` 活 | 谓词退化 `kind == Dref`；`L1590-1592` 的注释却说"按形状问" |
| `src/kernel/runtime/draft_types.cpp:161-166` | `if (shapeOfKind(h->kind) == OperShape::Clone)` | 恒假 | `case Oper:` → `operResultType()`（L73+）按算子记录答 |
| `src/kernel/runtime/writings.cpp:70-94` | `switch (shapeOfKind(header->kind))` 的 `cast/copy/enter/refine` 四格 | 四格恒不可达 | `case Oper:`（L117-120）打印算子 uri；注释"answers the same word either way"对 OPER 节点是错的 |
| `src/kernel/runtime/writings.cpp:321-326` | `if (oper == Conversion \|\| oper == Access) return true;` | `Access` 活（`Accs→Access`），`Conversion` 恒假 | `case Oper:`（L340-343）用 `mayBeRecomputed(算子)` 答 |
| `src/kernel/runtime/writings_extract.cpp:162-167` | `kind != GCNodeKind::Oper && shapeOfKind(kind) != Conversion` | `!= Conversion` 永真（空合取项） | 删掉谓词不变；前置已排 Oper |

**结论**：七处同一类问法 —— **判据恒假、答案靠另一条路兜住、注释却声称是这边答的**：三者互为掩护，读代码的人看不出哪一句在起作用。**若要改，先要有可观测差异的读数**（一条探针 `[FAIL]`→`[PASS]`，加 `feat/opt`、`feat/compile`、`feat/trans` 对基线逐名新增红 0）；本页不含"建议这样改"，也没有任何一处被改。