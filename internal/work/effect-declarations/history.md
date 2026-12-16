# 效应声明与包含：12 例 PassEffectContainment 拒收的归因与修法

## 2026-12-01T18:25:00+08:00 协调者：立项（由 `task-645`/`task-658` 的读数改写归因后从 `ssa` 事项移出）

**缺陷**：12 个程序在**任何降级**（默认 cell 与 `--lowering ssa` 图字节相同）下，把图交给 `std::gir`/`std::agir`/`std::opt` 时被 `PassEffectContainment`（`0x0001AF`，"call site reaches past the type it declares"）拒收；运行路径不交回图 ⇒ 12 例全跑得通。默认降级全语料扫描：`total=4562 ok=3299 notOk=1263 graphOk=3287 containment=12 otherContract=0 graphFailedOther=0`（12/3299）。

**判词出处**：`pass.cpp:2062 effectContainmentText` ← `resources.cpp:1693 effectContainmentViolation`；#5 的"超承诺"行在 `resources.cpp:1562-1564`。

**三族**：算子"没声明资源" 6 例；调用点"没有函数类型的值" 4 例；写了 `pure` 却读 external 1 例（`effects/pure_reads_an_external_resource.cml`）；`modules/std/python/basic` 归算子族。

**根因**：① 调用点的被调值在编译期拿到**空承诺函数类型**（`builder_resources.cpp:402-485`，`:412` 只看 `mode != Concrete`）⇒ 等于把 `pure` 当默认值；② `onnx:run` 只登记纯/非纯（`src/stdlib/onnx/module.cpp:726` `{"run", false}`）**没写资源**（`:745-747` 只给 `onnx:save` 写了 `externalAmbient("fs", rmw)`）；python 九个算子写了 `externalEffect = true` 但**没有具名访问**（`src/stdlib/python/module.cpp:113-144`）；而**发布口只拦 `anyOf`、不拦 `external`**（`builder.cpp:1911-1917`，孪生口 `builder_resources.cpp:1294-1313`）⇒ 承诺照样写上类型，检查按运行期足迹拒。

**三个方案（冻结后选一或两组）**
- **(a) 改声明（正确解）**：给 `onnx:run` 补 `declareResources(… externalAmbient("fs", rmw))`（照 `onnx:save` 现成写法）；python 九个算子把 `usesEverything` 变成具名 `var python`（或允许承诺写 `any unknown`）；"空承诺函数类型"那一步单独钉（`builder_calls.cpp:615/629/847` 与 `<f>` 泛型推断）。**代价**：一部分程序开始被要求写宽承诺（`usesPromiseViolated` 一族）；`from|import (python|onnx|fs|pyplot)` 的 `.cml` 约 **187 个**（onnx 142 / fs 30 / python 11 / pyplot 4），精确影响面要建一版再扫。
- **(b) 改发布口（保守解，不动声明）**：两个发布口把门从 `anyOf.empty()` 改成 `anyOf.empty() && !measured->external` ⇒ 足迹含 external/unnameable 的体保持"不承诺"；检查对 Generic 调用点直接跳过（`resources.cpp:1714-1716`）⇒ 12 例拒收归零。**代价**：这些函数失去推断出的 `uses`（只减不增），影响面≈187 个用例里那些函数；**修不了 #5**；把"分析命不出"藏进"不承诺"。
- **(c) #5 单列**：是否允许 `pure` 读 external（原则 3.3 说"读不是效应、`pure` 只禁写"）——**设计裁定，归作者**；若裁定允许，改 `resources.cpp:1562-1564` 一行即解。

**建议次序（车道给的，协调者附议）**：先做 (b) 的发布口（两个口、十几行 + 一条计划条目，把 12 例降到 0、只减不增），同时做 (a) 的第一格（给 `onnx:run` 补一行声明，定下 4 个 onnx 例是不是"漏声明"这么简单）；(c) 等作者裁定。

**边界**：冻结前不动（语义改动）；`task-658` 只读只跑，未改源码/用例/计划、未 `-Generate`/`--update`/未推。证据 `D:\Temp\task-658\{report.md,evidence-12cases.txt,default-gir-scan.txt,probe1-python-main.txt,sample-python-main.ssa.dot}`。

## 2026-12-01 结论：#5 `pure` 读外部资源不再算超承诺（方案 (i)，改检查一处）

**裁定**：决策者 `D-1201-079 ①` —— 原则 3.3 原句"`pure` 承诺函数没有写入……读什么都可以（读是依赖）"优先 ⇒ **检查让步**，不走 (b) 改发布口、不走 (c) 改原则。

**改动**：`lane/effect-declarations-pure-reads @ 08806945eb`（一笔，`src/kernel/runtime/resources.cpp:1560-1564`，7+/1-）：external 只在不被 `covers` 覆盖时才进 `beyond`。`covers` 本来就是"`pure` 只问写"（`resource_semantics.cpp:624-630`），所以 **读 external 被覆盖、写 external 仍算超承诺**；判词串 `an effect outside the program` 一字未改。

**判据（命令 + 读数）**：`camel <case> std::gir std::nop` —— #5 `rc=1 containment=1` → **`rc=0 containment=0`**；其余 11 例逐例 `rc=1/containment=1` **全部不变**；三个效应计划 `[SUMMARY] total: 112, pass: 75, fail: 0, skip: 37` **改前改后逐字相同**；交回 `-AsMerge`（`744` entries）`total: 3012, pass: 742, fail: 0`、`RUN_EXIT=0`、`[TREE] clean`。

**一处口径（记下来，免得后人再混）**：`effects_syntax.plan.toml:234` 那条用例**跑程序**、改前改后都过，**测不到这条检查**；能测它的读法是"把图交回来"（`std::gir std::nop`）。⇒ 若要为这条检查钉一条回归，须在 `test/plans/**` 加一条 `std::gir std::nop` 条目（**元层，决策者域**，未批）。

**孪生三处（本次不动的依据）**：`builder_diagnostics.cpp:1132-1139` 早已读写分开（**本次改动的先例**，判的是"作者子句 vs 体"，另一问题）；`resources.cpp:2015-2031` 只消费 `beyond` 翻译成节点级判词，inherit 收窄，改了反而造第二份真相；`builder.cpp:1911-1917` 是发布口，动它改"类型承诺什么"= 方案 (b)，未批。

**仍红的 11 例**：算子没声明 6、调用点无函数类型 4、python 归算子族 1 —— 等 (a) 补声明与 (b) 发布口，冻结后按序。

## 2026-12-01 合入 integration（`d2aff7a75b`）

7 笔合入：遍带 `uses …` 声明后**保留其资源**（不再被当值拒绝的那条路径取代）；枝面 `-AsMerge` `20 plan(s), 1 red, 0 new`（红=基线 `transpose_loop_escape.two_values_of_two_kinds.nvm`）。宿主真建 25.2 s（`builder.h`/`builder_expr.cpp`/`builder_modules.cpp` 被读）。合并时第一次被 `Recorded preimage for 'test/selection/coverage-table.json'` 拒，按工具指示从新尖重跑，第二次落。

## 2026-12-16 17:02 协调者：安排

从 `internal/backlog.md` 挪入 1 张：`C-1204-123`（装载期“体 ⊆ 声明”检查有三类判不了的形态）。见 `worklist-from-backlog.md`。
