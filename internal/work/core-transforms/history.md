# 求导与程序变换按设计做成 reinterp 之上的库

## 2026-12-02T12:24+08:00 决策者：阶段

立项，当前阶段：讨论。
## 2026-12-02 12:30（协调者）

- 决策者立项：`jvp` = `reinterp<jvp 规则集>`、`vmap` = `reinterp<vmap 规则集>`，求导只留 `vjp.cml`；C++ 引擎 `src/stdlib/autodiff/` 在新路全过后删除。开发在决策者子代理（`dm/core-transforms`），协调者做机械的一半。
- 机械的一半已完成：`verify/core-transforms-vjp @ a6c9c51903`（已推 GitHub、**不合入**）——`test/cases`、`benchmarks`、`showcase` 共 403 个 `.cml` / 405 条 import 从 `autodiff` 改到 `vjp`；刻意保留 56 个（49 个 engine↔library 对照、7 个用旧 `has_aux:`），后者单独列了"改成什么"的映射表。
- 读数（树 `a6c9c51903`，二进制 `739242c2c5cd`）：三个 parity 工具 exit 0；autodiff 五个计划 479 次执行 `pass 191 / fail 145`；`feat/trans` 124 次 `pass 122 / fail 2`。归因：缺规则 13、缺形状 74（调用 36 / 递归 20 / split 正向半边 9 / 调用体 8 / 循环 1）、数值 7、断言不符 45(+2)、环境 6。红全落在被改导入的用例上，保留 engine 的 56 个文件 0 红 ⇒ 是"库比引擎窄"。
- 决策者拍板：47 条断言不符原则上批重钉（逐条给旧/新/理由，在子代理的枝上做，不在验证枝）；5 条编译器内部错误按缺陷修；`GRAPH_STATS graphs 1→149` 单独查是否每次调用多建图。页面已提进 `internal/reports/2026-12-02-vjp-migration-failures.cn.md`（`b4f000b706`）。
- 派工与回执：`D-1202-069`（立项、机械一半归协调者）、`D-1202-074`（页面推 integration、验证枝推 GitHub、47 条重钉的条件、新缺陷开票）。

## 2026-12-02 19:30（协调者）那 8+2 条的复核：不是缺 lowering，是库路缺"导出前的静态展开"

- **复核用的开关**：`scripts/autodiff-parity.mjs` + `scripts/lib/autodiff-cases.mjs#rewriteImports`（把 `import … from autodiff` 改 `from vjp`；`with_grad(f, has_aux: true)` 写成 `has_aux(f)`），引擎跑原文件、库跑用例旁的 probe。在当尖 `5f3d1d7d20` 上逐条跑，**probe 与临时计划用完即删、树 `status` 0 行**。
- **10/10 同一个形状**：库路图里 `transforms:first_with_as_param / jvp / split / transpose` 各 1 个 —— 库的 `with_grad` 就是 `transpose(split(jvp(f)))(seed)`，三个**运行期变换节点**原样留在图里。7 条停在 `transforms:transpose`；`export_grad_mean` 与 `ort_core_slice_grad`、`ort_slice_grad_stride` 停在 `transforms:reinterp` 的**属性 `macro`**（`exporter.cpp:885-935` 的 `not classified`，`node_attrs.h` 命运表里没有这一行），**不是缺 stride/axis 属性**。
- **为什么"按 id 补 lowering"不成立**：`exporter.cpp:4800-4818` 有一段专门分支与注释——`transforms:jvp/split/transpose` 不是张量算子，它的**入参与回值都是函数**（反向是运行期机制），"no entry in the table can express one of these"。⇒ 名单不是"算子→补条目"。
- **真正的缺口两条**：① 库路缺**导出前的静态重写/展开**（把 `transpose(split(jvp(f)))` 在编译期按 `#transpose`/`#vjp` 的规则集展开成张量图再交给 lowering；引擎路之所以绿正因它直接造张量图）；② `macro` 在命运表里没有行，`reinterp` 那 3 条要补行、或随 ① 一起消失。**已报决策者，等他定要不要立"库路静态展开"这件事。**
- **`lane/core-transforms-onnx-uri @ 5f3d1d7d20`**（8 处 uri 的账）读数：`total 3102 / pass 3089 / fail 5 (known 5, new 0)`、`[TREE] clean`、`check-operator-uri-literals` **440 → 432**，已派合并位。
