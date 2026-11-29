# 一个函数值的文本是什么

- 时间：2026-11-29
- 缘起：`opt.effects_kept/pass_written.inventory.nvm` 与 `camel test/cases/opt/defun/stream_pull.cml std::opt std::jgir std::nop` 的 SIGABRT 被剥到最后一层
- 已修：`fact.cpp`（事实键）、`fact_persist.cpp`（静态常量哈希）、`block_form.cpp`（块形状哈希）——三处都改成"有文本才取文本，否则按身份"
- **未修**：`src/kernel/core/rtdata/print.cpp:116-121`、`variant.cpp`、`std::jgir`

一句话：**树里已经有一个函数值的文本（`std::gir` 的 DOT 就那么写），但同一个值送进 `printScalar` 时会让进程 abort**——两个消费者对"函数值有没有文本"给了两个不同答案，而没有一条裁定。

## ① 事实

**DOT 已经在打这个值**（实测，`stream_pull.cml` 的 `std::gir` 导出，节点 `N4A`）：
```
N4A [label="Function(graph=main, tupleSlots=0)", type="DATA", origin=11014, span="5:0-8:1", …]
```
⇒ 一种函数值的文本**已经存在于树里**：`Function(graph=<名字>, tupleSlots=<n>)`。

**同一条路走不通的另一半**（`print.cpp:116-121`）：
```cpp
void printScalar(std::ostream &os, slot_t data, const Type *type) {
    if (type->isGCTraced()) {
        reinterpret_cast<const Object *>(data)->print(os, type);   // → Variant::print
```
`Variant::print`（`variant.cpp:108-109`）第一句 `enumTypeOf(type)`，守卫（`variant.cpp:33`）对 `TypeCode::Function` 直接 abort。

⇒ **同一个值，两个消费者两个答案**：DOT 打出 `Function(graph=main, …)`；`printScalar` 崩。

**受影响的两个计划**：`opt.effects_kept`（`165/164/1`，仍是 `pass_written.inventory.nvm`）、`stream_pull` 的 `std::opt std::jgir std::nop`（SIGABRT）。`std::opt` 本身已经不崩（`std::opt std::nop` → `PASS 175.67 ms`）。

## ② 三个选项

**选项 (i)：`printScalar` / `Variant::print` 沿用 DOT 的写法。**
即 `Function(graph=…, tupleSlots=…)`。
- 好处：**不发明新语义**，复用树里已有的那一个文本；`println(func)` 有输出。
- 代价：`println(func)` **从此有输出**（今天是 abort）—— 那是语言行为的变化，不是实现细节；而且"函数值可打印"会诱使更多地方依赖它。

**选项 (ii)：打印器明确拒绝，并给可读诊断。**
报"a function value has no text; the consumer asked for the text of a DATA node of type Function"。
- 好处：**守住"函数值没有文本"这条原则**；把误用变成一条可读的话而不是 abort。
- 代价：`std::jgir` **不能再用文本这条路**，它得改自己的序列化——也就是说这个选项**必然牵动 jgir**。

**选项 (iii)：`std::jgir` 把函数常量写成结构化的 `{"k":"func", graph:"main", …}`。**
`printScalar` 不动。
- 好处：**问题不在打印器，在"用一个给人读的打印器去造机器读的 JSON"**。JSON 里本来就不该出现人读文本；DOT 的 label 与 JSON 的字段本来就是两种东西。
- 代价：`std::jgir` 的实现要改（**本页不改**）；`printScalar` 仍会对函数值 abort——但**没有任何消费者再向它要函数值的文本**，于是那条守卫不再被触发。

## ③ 默认做法与为什么

**倾向 (iii)**：**一个给机器读的格式，不该借人读的打印器**。`std::gir` 的 `label=` 是给人看的，`std::jgir` 的字段是给工具看的，把它们混成一条路，才有今天这个崩溃。
**(i) 作为退路**：若作者认为 `println(func)` 应当有输出，那就选 (i)，并且 `std::jgir` 也能顺着它恢复。
**(ii) 不推荐作首选**：它最正确，但代价是把改动推到 `std::jgir` 里——那与 (iii) 的落点相同，却少了一个"JSON 里本该结构化"的理由。

**本页不裁决**：`print.cpp`、`variant.cpp`、`std::jgir` 都未改。