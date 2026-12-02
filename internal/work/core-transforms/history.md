# 求导与程序变换按设计做成 reinterp 之上的库

## 2026-12-02T12:24+08:00 决策者：阶段

立项，当前阶段：讨论。
## 2026-12-02 12:30（协调者）

- 决策者立项：`jvp` = `reinterp<jvp 规则集>`、`vmap` = `reinterp<vmap 规则集>`，求导只留 `vjp.cml`；C++ 引擎 `src/stdlib/autodiff/` 在新路全过后删除。开发在决策者子代理（`dm/core-transforms`），协调者做机械的一半。
- 机械的一半已完成：`verify/core-transforms-vjp @ a6c9c51903`（已推 GitHub、**不合入**）——`test/cases`、`benchmarks`、`showcase` 共 403 个 `.cml` / 405 条 import 从 `autodiff` 改到 `vjp`；刻意保留 56 个（49 个 engine↔library 对照、7 个用旧 `has_aux:`），后者单独列了"改成什么"的映射表。
- 读数（树 `a6c9c51903`，二进制 `739242c2c5cd`）：三个 parity 工具 exit 0；autodiff 五个计划 479 次执行 `pass 191 / fail 145`；`feat/trans` 124 次 `pass 122 / fail 2`。归因：缺规则 13、缺形状 74（调用 36 / 递归 20 / split 正向半边 9 / 调用体 8 / 循环 1）、数值 7、断言不符 45(+2)、环境 6。红全落在被改导入的用例上，保留 engine 的 56 个文件 0 红 ⇒ 是"库比引擎窄"。
- 决策者拍板：47 条断言不符原则上批重钉（逐条给旧/新/理由，在子代理的枝上做，不在验证枝）；5 条编译器内部错误按缺陷修；`GRAPH_STATS graphs 1→149` 单独查是否每次调用多建图。页面已提进 `internal/reports/2026-12-02-vjp-migration-failures.cn.md`（`b4f000b706`）。
- 派工与回执：`D-1202-069`（立项、机械一半归协调者）、`D-1202-074`（页面推 integration、验证枝推 GitHub、47 条重钉的条件、新缺陷开票）。
