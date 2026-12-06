# 12-07 每日代码审查

范围：integration 过去 24 小时的非合并提交（`src/` 下 67 笔，另含 `scripts/`、`internal/tools/` 的工具改动），行号在 integration `22c43cce0e` 上。三个只读子代理分审内核与编译器、`std` 执行器、各库与工具，只给标准不给结论；下面每条标明"已核"（决策者读到代码行确认）或"车道先核"（审查报告可信，但要施工车道先复现或比对再改）。底稿在审查子代理的报告里，不进仓库。

## 交协调者：代码

| 编号 | 状态 | 位置 | 问题 | 改法 |
|---|---|---|---|---|
| R1 | 已核 | `src/kernel/graph/region_kind_table.h:39`；读者 `src/kernel/graph/chain_place.h:29`、`:55` | 合成一张表时把 `GCRegionKind::Inline` 映成 `RegionKind::Root`，旧的两个适配器都映成 `Inline`。`chain_place.h` 两处按 `RegionKind::Inline` 判"内联进来的代码"，现在恒假，同步链在内联代码周围的放置变了 | 表里 `Inline` 映 `Inline`；表的每一行加编译期断言；补一条用例钉住"内联进来的代码里的同步链位置" |
| R2 | 已核 | `src/compile/src/gir/builder_control.cpp:2545-2550`（推导式建成 `EACH`）；被删的回退在 `aee19a69e4` | 原则 5.x（`principles.cn.md:222-223`）：推导式是按下标顺序的 `LOOP`，把各轮不冲突的 `LOOP` 改写成 `EACH` 是遍里的一条优化。今天前端仍把推导式建成 `EACH`，原先"各轮有写就降回有序循环"的回退随无序标志一起删了，带写的推导式现在各轮无序 | 前端把推导式建成 `LOOP`；`LOOP` 改写成 `EACH` 只在 `std::opt` 的一个遍里做（各轮足迹不冲突时）。这样 `EACH` 只来自 `each`/`find`/`race` 与遍，与 `aee19a69e4`"EACH 只说各轮无序"一致。随之删无人调用的 `buildCollectedLoop`、`eachRoundsConflict`，改正 `graph.h` 里 `GCEachRef::reserved1`、`node_kind.h`、`eachJoinOf` 周围已不实的注释。用例：推导式体里打印，输出按下标顺序 |
| R3 | 车道先核 | `src/kernel/runtime/graph.cpp:2093-2128`（`3449ce3549` 之后的 `carriesOrdering`） | 合进表后 `Gate` 由"有同步输入才算"变成恒真，`Each` 由"按事实层判"变成恒假；提交说是纯重构 | 列出每种节点改前改后的答案；两个读者若确实要不同答案，表里显式写两列；否则说明新答案为什么对并配用例。`Each` 的答案随 R2 一起定 |
| R4 | 已核 | `src/kernel/core/error/runtime.cpp:252-275`，`:265` | 可隔离故障的名单里有 `MaxRecursionDepthExceeded`；原则 3.9（`principles.cn.md:281`）"资源极限不转换"。名单按诊断码逐个列，新增诊断默认不可隔离 | 去掉递归过深；"能否在 `try` 出口变成错误值"改成诊断声明上的一个性质，不在这里列名单。并入"故障是值"那条车道的设计说明（D-1207-16） |
| R5 | 已核 | `src/stdlib/std/cml/cml.cpp:3929` | `if (false)` 包着一整段旧逻辑 | 删掉这一段 |
| R6 | 已核 | `src/stdlib/std/cpp/include/camel/standalone/format.h:239`、`:246`、`:766` | 解释器的 `print`/`println` 已是 `=> void`（`prelude.cml:845`），转译出的程序仍 `return first`；`debug::print`（`debug.cml:32`，`=> T`）在 `std::cpp` 里没有对应规则 | 转译一侧与 `prelude` 同一签名；补 `debug::print` 的转译规则；cppexec 加一条 |
| R7 | 车道先核 | `std/prl` 的 `eachIteratedArray` 类型检查；`loop_frame.h`、`loop_driver.h` | 同一项检查只有 `prl` 有 | 挪到执行计划或共用的循环驱动里，四个执行器同一处 |
| R8 | 车道先核 | 步长为 0 的判定与消息（审查报告列了四处），故障名误写成 `to_array` | 第二份真相 | 收成一个判定与一条消息，故障名改对 |
| R9 | 车道先核 | 资源签名参数的排序比较器（七份）；`runtime/node_kind.h` 与 `graph/node_kind_table.h` 两张种类表各写一遍"拥有哪些区域" | 第二份真相 | 比较器收成一个；两张种类表随图视图迁移合成一张 |

`faultAmongInputs` 把错误值当故障、`try` 出口标志无人读取，已在 D-1207-16 处理；秩零修复只认 `f32`/`f64`，已在 D-1207-27 处理。

## 交协调者：工具

| 编号 | 状态 | 位置 | 问题 | 改法 |
|---|---|---|---|---|
| T1 | 已核 | `internal/tools/token-pool/pool.mjs:57`、`internal/tools/camel-remote.ps1:5062`、`:5354`，以及 `camel-run.sh` 一处 | 票池大小"核数减 2"四份实现，下限与回退不同 | 只在 `pool.mjs` 算一次，其余处读它的结果 |
| T2 | 车道先核 | `internal/tools/camel-remote.ps1:4013`、`:4036` | GPU 观察段在运行器之外用 `awk` 按缩进读 `meta.json`，并按几句英文和子串名单判时序失败与拒绝，等于第二次解析运行器输出 | 改读运行器的结构化判决 |
| T3 | 车道先核 | `known-reds.mjs` | 读不到计划文件时返回 `null`，整张红表都可豁免；另有死分支，发现逻辑与 `merge-batch` 重复 | 读不到就报错退非零；发现逻辑共用一份 |
| T4 | 车道先核 | `check-node-kinds`、`check-diagnostic-ownership` | 两个新检查没接进任何门禁 | 接进快层门禁，或删掉 |
| T5 | 车道先核 | `merge-batch.mjs` 的 `stagingRemote` | 配置 JSON 写坏时被吞掉，推送照发而镜像不动 | 读坏就失败 |
| T6 | 车道先核 | `camel-remote.ps1:6857`、`camel-run.sh:132`、`:313`、`perf-gate.mjs:92` | 注释里有日期与派工号 | 只写做什么、为什么 |
| T7 | 车道先核 | `scripts/check-doc-snippets.mjs` 的 PENDING | `try` 示例仍标"尚未解析"，`try` 已落地 | 去掉这条豁免，示例照常检查 |
