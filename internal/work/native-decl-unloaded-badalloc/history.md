# 导出被拒时应报 NativeDeclarationNotLoaded，实测 internal error: std::bad_alloc（operator new sz≈9.4e13）

## 2026-11-30T18:02+08:00 协调者：阶段

立项，当前阶段：开发。
## 2026-11-30T18:05+08:00 协调者：立项（来源：`lane-kinds-oper` 的取证）

位置：`src/compile/src/gir/builder_modules.cpp:518` 与 `:526`（`declareNativeOperator` 的两道门：`execMgr().findWithoutImport(uri)` 与 `OperatorTable::find(uri)`）。门不过时**本该**报 `NativeDeclarationNotLoaded`，实测是：
```
camel: internal error: std::bad_alloc
```
（`operator new` 尺寸 ≈ 9.4e13，栈顶 `declareNativeOperator ← exportDeclarations ← declareModule`）——那条诊断在导出阶段**被反复重试**，把内存吃光。

取证时加了临时 DBG 读到 `entry=0 kernel=1`（`transforms:reinterp`、`graph:probe_handle` 都是），删 DBG 后未提交任何改动。

与 `kinds-oper` 的差别：那是"模块遍能不能当值取"（选定 A：给模块遍登记调用入口）；这是"取不到时诊断为什么会炸"——诊断路径独立，单独立卡。
