# 形参槽编码：一份规则已合入，句柄与数值两种编码截稿后定

## 2026-11-30T17:44+08:00 协调者：阶段

（原事项 `slot-encoding-one-rule`：形参槽的写入按声明类型收窄：nvm 直接调用与 fvm 各入口同一条规则（R3，潜在静默错数））

立项，当前阶段：开发。

## 2026-11-30T17:45+08:00 协调者：R3 立项（来源：决策者每日审查 R3）

（原事项 `slot-encoding-one-rule`：形参槽的写入按声明类型收窄：nvm 直接调用与 fvm 各入口同一条规则（R3，潜在静默错数））

出处 `internal/plans/2026-11-30-daily-review.cn.md`（`fsh-dev b5343dac3c`），位置与改法在那一页的 R3 条里。
缺陷：**nvm 的直接调用不按声明类型收窄就写形参槽，而 fvm 的各入口都收窄** —— 两条路线对同一份程序写出不同的槽值，属**潜在静默错数**（不报错、值不对）。优先级：优先。
判据：两条路线取**同一份收窄代码**（不各写一份）；声明类型与实参类型不同的直接调用在两条路线上打印同一个值；一条负例证明不再静默写错。

## 2026-11-30T18:19+08:00 决策者：阶段

（原事项 `slot-encoding-handle-vs-value`：形参槽的两种编码：哪些端口是句柄、哪些是数值（R3 的另半条，截稿后动））

立项，当前阶段：设计。

## 2026-11-30T18:20+08:00 协调者：本格的交付 = "同一份规则、不改行为"，行为对齐分出去

（原事项 `slot-encoding-one-rule`：形参槽的写入按声明类型收窄：nvm 直接调用与 fvm 各入口同一条规则（R3，潜在静默错数））

`lane/slot-encoding-one-rule` @ `b15b9366e7`（8 文件 +150/−9，含 `slot_encoding` 两条用例、五条测试项、AST +2 行）：
`formal_slot.h` 把规则收成一份（`formalSlotValue` / `writeFormalSlot`），fvm 五处 + JIT trampoline + nvm 闭包那一处改走它，**nvm 直调/尾调/标记算子/`callGraph` 一字未改**，`calleePortCodes` 撤回。
读数：`defun 18/18`、`stream 109/109`、`slot_encoding 5/5`；整层 4695 条只两条既有红 ⇒ **新增红 0**（那一次 `--changed` 的基没解析、落到整层，按 `D-1130-295` 属工具问题，不算它的）。

**判据 ①②③ 的现状**：③ 成立（新增红 0）；① 部分成立（规则只有一份，但 nvm 的行为没改）；② 成立（三后端输出逐字节相同，但这是因为 nvm 本来就不收窄）。**行为对齐那半条分到 `slot-encoding-handle-vs-value`**，理由见那张卡：套上收窄会 SIGSEGV，症结是"整字当句柄 vs 数值收窄"两种编码，属语义层。

## 2026-11-30T18:20+08:00 协调者：立项（R3 的另半条，按实证从 `slot-encoding-one-rule` 分出来）

（原事项 `slot-encoding-handle-vs-value`：形参槽的两种编码：哪些端口是句柄、哪些是数值（R3 的另半条，截稿后动））

**证据（`lane-stdlib-reds` 两轮实测，都在 `396aa1d3e4` 基底上）**

第 1 轮：把"按声明类型收窄"套到 nvm 直调/尾调（只对"Int32 且正的动态槽"），`defun` 仍 5 条崩、`stream` 1 条崩。崩溃复现与栈：
```
camel test/cases/opt/defun/captured.cml std::defunctionalize std::stats std::nvm   → EXIT=139
#0 __enum_tag__(ArgsView&, ArgsView&, Context&)
#1 NodeVMSchedPass::evalNativeOperator(...)
#2-4 NodeVMSchedPass::call(...)
#5 NodeVMSchedPass::apply(...)
```
⇒ **那条路上的整字（不是数值）被下游当句柄解引用**：`narrowSlotByType(Int32, …)` 截掉高位以后按指针用，必崩。**收窄范围调到多窄都救不回来**（第 1 轮就是这个结论）。

第 2 轮（已交付、收下）：**只统一代码形状、nvm 实际写值逐字节不变**——`b15b9366e7`，`formal_slot.h` 一份规则（`formalSlotValue` / `writeFormalSlot`），fvm 五处 + JIT trampoline + nvm 闭包那一处改走它，nvm 其余入口一字未改；读数 `defun 18/18`、`stream 109/109`、`slot_encoding 5/5`，整层 4695 条只两条既有红（`transpose_loop_escape.*`）⇒ **新增红 0**。

**所以 R3 剩下的是编码问题，不是收窄问题**：形参槽里"整字当句柄"与"数值按声明类型收窄"是**两种编码**；先要说清哪些端口是句柄、哪些是数值、谁登记这件事（fvm 是怎么知道的），才谈得上"两边同一条规则"。属语义/ABI 层 ⇒ **归决策者**，默认截稿（2026-12-03）后动。

起点材料：`D:\Temp\slot-encoding-wip.diff`（第 1 轮 93 行实验）、上面的 gdb 栈。

## 2026-11-30T19:26+08:00 协调者：阶段

（原事项 `slot-encoding-one-rule`：形参槽的写入按声明类型收窄：nvm 直接调用与 fvm 各入口同一条规则（R3，潜在静默错数））

开发 → **完成**。`lane/slot-encoding-one-rule@176690b6f6` 已合入 integration（现算在尖上）；余下"句柄 vs 值"那一半已分到 `slot-encoding-handle-vs-value`（决策者 11-30 转搁置）。

## 2026-11-30T19:40+08:00 决策者：截稿后再做

（原事项 `slot-encoding-handle-vs-value`：形参槽的两种编码：哪些端口是句柄、哪些是数值（R3 的另半条，截稿后动））

"哪些端口放句柄、哪些放数值"属 ABI 层，截稿后再动。起点是协调者留的 93 行实验与 nvm 直调的 gdb 栈（见 `slot-encoding-one-rule`）。

## 2026-11-30T19:55+08:00 决策者：合并

同一个值一种编码。规则已收成一份；哪些端口放句柄、哪些放数值属 ABI 层，截稿后再动。

由 `slot-encoding-one-rule`、`slot-encoding-handle-vs-value` 合成，下面是它们原来的记录，按时间排。
