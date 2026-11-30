# 变参 inline(at, fn, args...) 与 sec2_log 示例显式拆可空

## 2026-11-30T14:07+08:00 决策者：阶段

立项，当前阶段：开发。exit 的 Node? 是有意的（void 函数没有出口）。


## 2026-11-30T16:55+08:00 交接：lane-enter-shape 三笔已排车，② 待下一窗口

枝 `lane/graph-inline-args@7545c099dc`（3 笔：变参 `inline(at, fn, args…)` + 用例/计划 + 设计页与 `sec2_log` 收窄），`graph_inline` 5/5 绿，`status` 0，未推。**待做**：按 3.8 与设计页例 2，让 `edit` 块的值类型取块外期望（GIR 的 `expectedValueType_` 在 `return`/let 两档实测已拿到 `G!`），**同一笔**加"形参与出口必须与提交出来的图一致、效应只准加不准减（`G ⊇ 图`）"的核对与新诊断，再加三条期望档用例与一条错类型负例。已排除 ①（GCT 建的 `commit::<G>` 调用上显式类型实参被丢，`<>` 空列表为证；程序手写同一写法生效）。GCT 三档接线备份在 `D:\Temp\plumbing-{builder.h,builder.cpp,builder_expr.cpp,builder_func.cpp}.bak`。
