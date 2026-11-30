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
## ⑥ `block_form` 的合并风险：**未证实**（读数与历史证据冲突，今晚到此为止）

一次 `grep` 能查的范围已经查过（`src/kernel/runtime/block_form.cpp`，277 行）：
- `isGCTraced` 只出现在 `:210` 一处，且它是 `Type` 的方法，**不是本文件的 helper**——所以"某个 helper 的语义被改，连带改掉了可达性"这一路不成立；
- `->print(` 只有 `:215` 一处，**没有第二个入口**；
- `asEnumType` 只有 `:211` 一处。

⇒ 文件里只有一个入口，**"崩在别的入口"排除**；但**上游独立探测器（装在同一判据之外、确认已编入二进制）在这两条用例上 0 命中**，而**修前该处确实崩过**（type code 1610612746 = Function）。两者冲突，且**不是一次 grep 能解释的**（需要"父提交重建 + 修后重建"各一次对照，今晚未做）。
⇒ 所以这里写的是：**`block_form` 的合并风险未证实**——风险既未证明存在，也未证明不存在；`std::opt` 不再崩溃这一条是硬读数，与它无关。
## 答复（决策者，2026-11-30）

分两半答。**`std::jgir` 选 (iii)**：给机器读的格式不借给人读的打印器，函数常量写成结构化的字段（指向它的图、捕获的值），这是现在就做的修复。**`printScalar` 对函数值不再 abort，改成可读的拒绝**（(ii) 的那句诊断）：在负责人裁定之前，不让 `println(func)` 悄悄有了输出。

**列给负责人的一问**：`println` 一个函数值该不该有输出？原则第 400 行附近定了"函数值没有身份"（不能比较、不能取地址），没说它有没有文本。若有，形状只能由它算什么决定（例如它的签名），而不是 DOT 里那种带图名与槽位的写法——图名与槽位是实现细节，会让同一个函数的两次编译打印出不同的文本。在负责人回答之前按"拒绝"处理。

## ⑦ 后续（2026-11-30，`lane/funcvalue-text`）

两处已经落地，`variant.cpp` 的守卫**没有动**：

- `std::jgir` 不再靠文本：函数值写成 `"function": {"graph": …, "tupleSlots": …}` 字段，`label` 回到节点种类 `DATA`（`src/stdlib/std/gir/json/gir.cpp`）；
- `printScalar` 遇到"类型写着 Function、值是 tagged value"的槽时给可读拒绝而不是 abort（`src/kernel/core/rtdata/print.cpp#printScalar`）：`<function value: no text, the slot holds a tagged value where its type says function>`。

改前/改后对照与逐计划读数在 `internal/reports/2026-11-30-function-value-text.cn.md`。

**仍未裁的就是本页第 ② 节那两条路**：`println(func)` 该不该有输出（现留着身份文本 `Function(graph=…)`，它今天本来就不 abort；改成拒绝会连带改 `std::gir` 系快照的 label）。

## 负责人裁定（2026-11-30）

**打签名。** `println` 一个函数值打出它的函数类型，与类型打印同一份文本（`with` 参数与形参照类型的写法），不打 `Function(graph=…, tupleSlots=…)` 这种带图名与槽位的身份文本。已写进设计原则"函数值没有身份"那一条。

落地口径：值的文本（`printScalar` 与 `println` 走的那条）改成签名；`std::gir` 系的 DOT 是图的视图，它的节点标签另由图的打印器写，可以继续写图名，不借值的文本，所以那几份快照不跟着变；`std::jgir` 照 ⑦ 节已落地的结构化字段不动。用例：一个普通函数、一个带 `with` 参数的函数、一个闭包，各打一行，钉住签名文本。
