# 多写法状态下的记录不刷新

## ① 现象

`lane/inline-variadic` 的尖上，三层的红都是同一条内部错：

```
Pass 'std::run' failed with an internal error:
GraphDraft::mutablePayloadOf: the draft has values with several writings
```

哪些层哪几条（同一棵树上、`tier fast`、`jobs 4`）：`feat/mm/writings` **16** 条（`congruence`、`congruence_chain`、`nop_takes_the_state`、`extract_pass`、`draw_classes.*` 等）、`feat/modules/rewrite_function` **2** 条（`engines`、`ordered`）、`feat/modules/rules` **9** 条。归零之后只剩 `saturate.deterministic.again` 一条红，那是选择面的既有红，与本题无关。

## ② 两条"不是它"

**不是"刷新时把读者或口登记成了第二条写法"。** 查过刷新的记账：它只往 `lowLevelEdits` 里记节点、按边找读者，没有任何一处 `push_back` 一个新写法；报错原文说的是"草稿里有值带多写法"，而多写法是**饱和自己留下的状态**，不是谁多登记了一条。

**也不是 `mutablePayloadOf` 的判据错。** `src/kernel/runtime/writings.h:437` 把等价日志放进草稿（`setWritings`）；`src/kernel/include/camel/runtime/draft.h:1188-1191` 写明：有 writings 时草稿不在可执行状态，节点只能加，"每个改动或删除节点的成员都拒绝（`std::logic_error`）"。这是**设计**：抽取才是把草稿带出该状态的那一步。

## ③ 真因与修法

本枝让算子节点携带"它是什么调用"的记录（`7a30d6fe4d`），而写这条记录的 `GraphDraft::refreshOperRecord`（`src/kernel/runtime/draft_construct.cpp:866`）**无条件**去要节点的可写 payload：

```
auto payload = mutablePayloadOf(id);            // 多写法状态下这里抛 requireOneWriting
```

冻结/编码时会调它（`src/compile/src/gir/graph_encode.cpp:466` 与 `src/kernel/runtime/draft_session.cpp:495/517-520`），于是"某个遍留下了饱和状态"这件事在遍边界上变成内部错——`std::run`、`std::gir` 一类只是恰好第一个碰到它的遍。

修法：`draft.h` 加 `carriesSeveralWritings()`（`!writings_.empty() && writingScope_ == 0`，与 `requireOneWriting` 同一个条件），`refreshOperRecord` 开头在该状态下直接返回。抽取会把草稿带出该状态，抽取后那张图在冻结时照常刷新记录，那时 payload 才可写。**`mutablePayloadOf` 一行未改**——那条不变式正是让这里停下、而不是让检查沉默的理由。

## ④ 读数

```
feat/mm/writings              改前 25 / pass 9 / fail 16   →  改后 25 / pass 24 / fail 1
    唯一红 saturate.deterministic.again（选择面既有红）
feat/modules/rewrite_function 改前 5 / 3 / 2   →  改后 5 / pass 5 / fail 0
feat/modules/rules            改前 154 / 145 / 9 →  改后 154 / pass 154 / fail 0
每层 [TREE] clean：run 前后各 0 行（993 个目录被看住）
```

换底到 `c3f2a3d435` 之后（14 笔全部接上、无冲突），三层**逐条相同**：`writings` 仍 `24/1`（同一条 `saturate.deterministic.again`）、`rewrite_function` `5/0`、`rules` `154/0`，`[TREE] clean` 依旧。换底不改变任何一条结果。

改动面：`src/kernel/include/camel/runtime/draft.h` +5 行、`src/kernel/runtime/draft_construct.cpp` +9 行，合计 2 文件 14 行。

## ⑤ 边界

- 不改不变式：`mutablePayloadOf` 的条件与实现一行未动，`requireOneWriting` 未动。
- 不改断言、不改 golden、不加 `known_fail`。
- `export_collect_reverse_refused_by_name` 属另一条车道（拒绝点前移到 `:op/idx_arr` / `needs a constant index`），本页不涉及、未改。