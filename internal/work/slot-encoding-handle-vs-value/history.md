# 形参槽的两种编码：哪些端口是句柄、哪些是数值（R3 的另半条，截稿后动）

## 2026-11-30T18:19+08:00 决策者：阶段

立项，当前阶段：设计。

## 2026-11-30T18:20+08:00 协调者：立项（R3 的另半条，按实证从 `slot-encoding-one-rule` 分出来）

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

## 2026-11-30T19:40+08:00 决策者：截稿后再做

"哪些端口放句柄、哪些放数值"属 ABI 层，截稿后再动。起点是协调者留的 93 行实验与 nvm 直调的 gdb 栈（见 `slot-encoding-one-rule`）。
