# 那个回答"我还活着"的护栏

`capacity.fold_clone_limit` 在当尖上**先正确地拒绝**，然后在**退出清理**时段错误，`rc=139`。拒绝语义没有问题，坏的是清理。

## 一、一句话

用例跑 `--spaces block_mb=24 … std::opt constant_budget=100000000`，stderr 打出完整的拒绝：

```
error[RuntimeDiag::MemoryExhausted]: Out of memory in pass 'std::opt constant_budget=100000000':
The block space (data blocks) is exhausted: an allocation of 15.3 MB does not fit in any of the 1 segment(s) …
help: The graph, permanent and meta spaces hold the compiled program …
```

这两行是**正常拒绝**：该 `exit 1`。崩溃发生在它们**之后**——进程退出、`Context` 析构的时候。

## 二、带符号的栈

`libcamel.so` 未 strip，`gdb -batch -ex run -ex "bt 25"` 的原文：

```
Program received signal SIGSEGV, Segmentation fault.
#0  __cxxabiv1::__dynamic_cast (src_ptr=0x7fffecf18d40,
      src_type=0x7ffff7da18e8 <typeinfo for camel::graph::Graph>,
      dst_type=0x7ffff7dae4e8 <typeinfo for camel::runtime::GCGraph>, src2dst=8)
#1  camel::runtime::setNodeFactSlotOf(camel::graph::Graph const&, unsigned int, unsigned int, void const*)
#2  camel::facts::Store::~Store()
#3  camel::core::context::Context::~Context()
#4  std::_Sp_counted_ptr<camel::core::context::Context*, (__gnu_cxx::_Lock_policy)2>::_M_dispose()
#5  std::_Sp_counted_base<(__gnu_cxx::_Lock_policy)2>::_M_release_last_use_cold()
#6  runCommand(int, char**)
#7  main
```

`src_ptr=0x7fff…` 是**栈地址**：`dynamic_cast` 的对象不是堆上的图，而是一张曾经在栈上、此时已经析构的 `camel::graph::Graph`。

## 三、机制：护栏答了"活着"

`src/kernel/facts/facts.cpp:703-711`：

```cpp
void Store::clearSlotsOfLocked(KindId kind, const Entry &entry) {
    for (const Anchor &anchor : entry.anchors) {
        // A graph that has ended is not cleared through: its slot went with it, and the entry that
        // named it is dropped instead (camel/runtime/fact_slots.h, `clearSlot`).
        if (!aliveLocked(anchor.graph)) {
            continue;
        }
        const Anchor one = anchor;
        clearSlot(graphs_, kind, std::span<const Anchor>(&one, 1));
    }
}
```

这道 `aliveLocked` 正是为"图已经结束"写的。但它**答错了**：`alive_` 以**图的地址**为键（`noteGraph`，`facts.cpp:715` 起），而一条记录只在 `forgetGraph` 被调用时才删掉。OOM 从 `std::opt` 里抛出以后，栈展开把那张图析构了，**通告（`forgetGraph`）没有走到**，于是 `alive_` 仍留着这个地址 ⇒ `aliveLocked` 回答 alive ⇒ `clearSlot` → `setNodeFactSlotOf` 对死对象做 `dynamic_cast<GCGraph>` ⇒ SIGSEGV。

`src/kernel/include/camel/core/context/context.h:159-164` 说明 `Context` 这一侧的析构顺序**本来就是对的**：

```cpp
std::unique_ptr<camel::runtime::GCGraphManager> runtimeGraphMgr_;
/// The facts of this context's frozen graphs (camel/facts/facts.h). The destructor gives the
/// graphs back before this member is destroyed, so a graph's end is announced to a live store;
/// a store that went first would leave the announcement with nothing to find, which is what
/// `forgetGraph` is written for.
std::unique_ptr<camel::facts::Store> factsStore_;
```

`factsStore_` 声明在 `runtimeGraphMgr_` 之后，逆序析构下它先死——注释描述的正是这个方向。**崩的不是这里。**

## 四、为什么只有这条路径暴露

正常退出时，"图结束"与"通告"的先后都对：`Context` 析构把图交回，`forgetGraph` 逐条清除，`alive_` 与真实情况一致。只有**异常展开导致某张图没被通告就析构**这条路径会让 `alive_` 与真实情况不一致，而 OOM 是唯一会这样提前退出的路径。

## 五、我没有做的

- **`Context` 的成员顺序已是正确的**，把它再往后挪不改变任何行为。
- 两条真正的改法都超过十行、且都会碰契约：让 `Graph` 的"结束必通告"在异常路径上也成立（`graph/graph.*` 与 `facts.cpp` 两处），或给 `alive_` 加 identity 反查（约十到二十行，动的是共享的 facts 层）。**冻结前不动。**

## 六、对读数的后果

全层读数里 `killed by a signal: 1` 会一直是这一条，直到冻结后修。**这一格不能写成"该拒绝、exit 1"**：拒绝是对的，但进程崩了，两者不是一回事。
