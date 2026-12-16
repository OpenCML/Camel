# task-91 / stream-ending-value：D-1216-39 / D-1216-54 后的零构建施工清单

基线：只读 `origin/integration` = `ffda1f1a8b`；只读 `D:\Projects\Camel-wt\docs` 与 `git show ffda:...`；**0 构建、0 改仓库文件、0 提交、未碰 `internal/work/`**。本任务只备料；fold 落点仍优先。任务事项 `stream-ending-value`；保留原 `release-0-3-0` 绑定，不另换绑定。

> **D-1216-54（2026-12-16）已给三点口径，§4 原待裁 ①②③ 已移出**：① **空终值不诊断**——终值类型是流类型的一部分，空就是空元组 `()`；`followed_by<f>` 的 `f` 收 `()`；类型对不上是普通类型错，不另设诊断。② **`each` 元组空间里计数/数组/字面量分量的终值都是 `()`**，元组保持原分量数，那一格就是 `()`，不删分量、不特判。③ **`followed_by` 是核心算子，不是 native with 函数**；GIR 下沉为 **JOIN**，JOIN 为前段终值开一个输出端口，下一段经普通数据边读；`f` 是普通函数值实参，不需要 with 先例。**第一步仍按 D-1216-39 只放行同函数终值**；III1/III2 形态已按此更新。

## 0. 结论先说

- **没有一组产品代码同时满足 (i) 的四项条件**：`JOIN` 未落；`StreamActivity`/三后端终值读取与 `each` 终值都要碰 `loop_frame.h`/`taskflow.cpp`，与 task-64 S3a 同文件；`followed_by`/`chunks` 要等 JOIN ①；`chunks`/`segments` 在 `stream.cml`，与 task-52 同文件；`StreamType` 的终值类型与 C-1216-47/task-78 同文件面。
- 能开的只有**零构建准备**（本文件）。若坚持先落“共享 `endedWith` + nvm/fvm + 可选 prl”作为无对外行为预备件：最多只能算**预备提交**，无点名用例能证明它，且 prl 的 `taskflow.cpp` 正撞 task-64；**不建议单独开批/单耗 Release**。
- **“第一步只放行同函数终值”不属于 (i)**。D-1216-54 已定终值类型是流类型的一部分（空=`()`），但第一步仍按 D-1216-39 只放行同函数；没有 JOIN ① / `followed_by` 的消费者，先行只能得到未接消费者的类型/死代码。它属于 **(iii)**；其运行时前提（终值读取、`each` 空间终值）属 (ii)。
- 推荐：**现在 0 批；等 JOIN ① 落尖且 1412 批 1–3、fold、task-52、task-64 S3a、C-1216-47 已让开文件面后，把 (ii) 的运行时与 (iii) 的首批合成一次 task-57 批，用 ≤1 Release**；第一步按 D-1216-39 只放行同函数终值；空终值=`()`、f 收 `()`、不另设诊断（D-1216-54）。

## 1. 现状（ffda 读码）

| 事项 | 现状（文件:行） | 缺什么 |
|---|---|---|
| JOIN | `src/kernel/graph/include/camel/graph/stored_kinds.h:27-86` 的 `GCNodeKind` 无 Join；`src/compile/include/camel/compile/gct/types.h:50-90` 的 `NodeKind` 无 JOIN；`src/kernel/include/camel/runtime/exec_plan.h:131-292` 无 `ExecJoin`；`stored_kinds.h:94-105` 的 `GCRegionKind` 无 Join。当前源码里的 `JOIN` 字样只是分支汇合/注释（`builder_control.cpp:471`、`control.h:15`） | 整个 JOIN ①（节点、段记录/多输出端口、调度、带边不提前）；`followed_by` 无落图处 |
| 终值 | `src/kernel/include/camel/core/exec/stream_activity.h:24-40` 只有 `resume/done/delivered`，无 `endedWith`；`SequenceActivity` 同文件 `63-92` 无终值；`loop_frame.h:376-420` 拉取、`849-901` loopTest、`1027-1035` 结束时关活动，都没有读终值；`ExecLoop::stateSlot` 在 `exec_plan.h:215`，最终状态已在 `loop_frame.h:1111-1122` 更新；nvm `nodevm.cpp:1493-1522`、fvm `gotovm.cpp:1365-1404`、prl `taskflow.cpp:1352-1390` 的 region 活动均只有元素、无终值；nvm 另一个 `WalkActivity` 在 `nodevm.cpp:412-428`，非 region；`StreamType`（`stream.h:47-66`）只有元素+资源，无终值类型 | `StreamActivity::endedWith`、三后端读取、在 close 前取终值；`loop_frame.h:376-420/849-901/1027-1035` 的时序改造；`StreamType` 加终值类型分量（D-1216-54；类型是流类型的一部分）；不能写进 `Stream`/recipe（Q11 一次消费） |
| `each` 终值 | `src/kernel/include/camel/runtime/graph.h:419-430` 的 `EachJoin` 只有 Collect/Keep/First/Fastest；`exec_plan.h:177-180` 明写 EACH 无状态；builder 在 `builder_control.cpp:3532-3540` 对 streamWalk 交 `StreamType::create(resultType)`，节点在 `3546-3549`；没有终值类型/字段。`EachJoin::Arrived` 属 task-64 S3a，当前也没有 | C2 的“each 交迭代空间终值”：运行时捕获空间终值；映射/筛选（Collect/Keep）保留；多条序列是终值元组；**计数/数组/字面量分量按 D-1216-54 终值=`()`，元组保持分量数、不删格、不特判**；First/Fastest 提前停不交终值（S3b 退场）；builder 侧按同一规则传播 |
| `chunks`/`segments` | `src/stdlib/stream.cml:126-141`：loop 状态 `(刚满块, 正在攒)`，each 只取满块；尾段丢弃。`segments` 在 `src` 无实现（只有设计 `streams.cn.md:98,108`）；`chunks` 测试 `test/cases/compile/stream/chunks_shapes.cml:2-4,10-12` 和 `test/plans/feat/compile/stream.plan.toml` 的 `stream.chunks_shapes` 就锁“尾段不说”；`test/cases/modules/stream/library.cml:29-30` 与 `test/plans/feat/modules/stream_library.plan.toml:9,16` 同锁旧期望 | C2 三步写法：带状态 loop 逐轮交状态 → each 取满块（终值带过来）→ `followed_by` 补尾段；改期望；新增 `segments` 的函数/库入口与末段用例 |
| `followed_by` | `src/stdlib/prelude.cml:789` 是 `stream` 原生，`:1073-1103` 是 `last`/`last_or`；`stream.cml`/`prelude.cml` 均无 `followed_by`；`StreamType`（`src/kernel/include/camel/core/type/composite/stream.h:47-66`）只有元素类型与资源，无终值类型 | **D-1216-54**：核心算子（不是 native with 函数）；GIR 下沉 JOIN；JOIN 为前段终值开一个输出端口、下段经普通数据边读；`f` 是普通函数值实参；终值类型是流类型的一部分；空=`()`，`f` 收 `()`；类型不符是普通类型错、不另设诊断。另需：`StreamType` 终值类型、核心算子声明/识别、第一步同函数边界（跨函数仍诊断，D-1216-39） |
| 带边段不提前 | 当前无 JOIN 段，也就无“后段提前”的代码；`join.cn.md:69` 例外句**已经在 ffda**（`唯一的例外是读前一段终值的段…多一个输出端口…普通数据边…不开始`），与 S3a 清单里“尚未写入”的旧记录不同；prl 现有流调度只有 `each`/loop 相关（`taskflow.cpp:934-986` 等），没有 JOIN 段调度 | JOIN ① 落图/计划后，段 2 不进预取/提前集合；这是 JOIN ① 与 task-57 的接线点 |
| JIT | `src/stdlib/std/fvm/fastvm.cpp:162-168` 的 `graphHasStreamLoops` 只看 `loop.delivers` 或 `loop.cursorSlot`；`:1815-1827` 据此拒编；当前无 JOIN/followed_by 判据 | JOIN/followed_by 图也要拒编（补判据/用例），否则 `std::jit` 可能进入未支持的图 |

依据：`D-1216-39`（`internal/work/release-0-3-0/history.md:5166`）、`D-1216-54`（决策者 2026-12-16 三点口径：空终值=`()`/不另诊断、计数分量终值=`()`、`followed_by` 核心算子/JOIN）、`stream-ending-value/history.md:20-27`、`streams-core-spec.cn.md:452-460`（Q11）、`streams.cn.md:61,98,100,108`、`join.cn.md:69`、task-57 文本。

## 2. 分组施工清单

### (i) 现在能开（不依赖 JOIN①、不依赖 1412 批 3，避开 task-52/64/82/C-1216-47 文件面）

| 项 | 改动（文件:行） | 判据 | 点名计划 | Release | 重叠边界 |
|---|---|---|---|---|---|
| I1 可选预备件：共享终值接口 + 三后端 region 活动读取 | `stream_activity.h:24-40` 加 `endedWith(slot_t&) const`（默认 false，仅 done 且正常结束 true；读不 resume）；`SequenceActivity` `63-92` 留默认（数组/字面量终值为空）；`nodevm.cpp:1493-1522` 在 `RegionWalkActivity` 读 `walk_.frame`+`walk_.producing->stateSlot`；`gotovm.cpp:1365-1404` 读 `frame_`+`loop_->stateSlot`；`taskflow.cpp:1352-1390` 读 `frame_`+`walk_.producing->stateSlot`；nvm `WalkActivity` `412-428` 默认 false | 能编过；**当前无点名用例可证明对外行为**；真正验收随 (iii) 的 `followed_by`/`chunks` | 无新增；随后续 `compile/stream`、`modules/stream_library` | 若单开：1 Release（不建议）；若作预备提交，仍须在 task-57 唯一 Release 内验 | 不碰 task-52/82/C-1216-47；不碰 `loop_frame.h`/`builder_control.cpp`；**但 `taskflow.cpp` 与 task-64 S3a 同文件**（S3a 要改 `taskflow.cpp:934-986` 等，当前 in_progress 等 fold）⇒ 四项条件中“避开 task-64”不成立（至少 prl 不成立） |
| I2 “第一步只放行同函数终值” | 见 (iii) | — | — | — | **不属于 (i)**：无 JOIN/`followed_by` 时无消费者；D-1216-54 虽定终值类型属流类型，但第一步仍只放行同函数（D-1216-39），先做只会得到未接消费者的类型/死代码；不属于可独立验收件 |

**判断**：I1 最多是“技术预备件”，不是可验收批；完全避开 task-64 只能先做 `stream_activity.h`+nvm/fvm（prl 留待 S3a 后），但那样三后端不齐且仍无点名用例。**因此 (i) 不建议开任何产品批**。

### (ii) 等 1412 批 3 落点（批 2 在批 68；批 3 未落）

| 项 | 改动（文件:行） | 判据 | 点名计划 | Release | 重叠边界 |
|---|---|---|---|---|---|
| II1 终值运行时收口 + `each` 交空间终值（不含 JOIN 消费） | 在 I1 基础上：`loop_frame.h:376-420`（pull 返 false 时活动还活着）、`:849-901`（loopTest 的 each/tuple 拉取）、`:1027-1035`（loopEnd round<0，**先取终值再 close**）；需要给 `ExecLoop`/活动一个终值落点（现 `exec_plan.h:131-292` 无字段，C2 要新增设计，不能写进 `Stream`）；`each` 按 `exec_plan.h:177-180` + `graph.h:419-430`：Collect/Keep 保留空间终值，多条序列为终值元组，First/Fastest 提前停不交；builder `builder_control.cpp:3532-3540`/`3546-3549` 的 each 值类型处同一规则；**C2 的静态类型（终值类型属流类型、空=`()`，D-1216-54）归 III2；本项只做运行时候选值捕获** | 能编过；`compile/stream`、`modules/stream_library`、`compile/loop_value_states`、`consistency/comprehension` 与上批基线逐名比无新红；**对外新增绿仍要等 (iii) 的消费面** | `feat/compile/stream`、`feat/modules/stream_library`、`feat/compile/loop_value_states`、`feat/consistency/comprehension`（按实际改动点名） | 若单开：1 Release；**用掉 task-57 的唯一 Release**，不建议单开 | 1412 批 3 本身是 benchmarks/docs/showcase 的 discarded/len 迁移（`loop-stream-delivery/history.md:30`），与这些核心文件没有直接改行重叠；它主要是 D-1216-39 的批序条件。**真正同文件的是 task-64 S3a**：`loop_frame.h:594-743,1078-1079`、`taskflow.cpp:934-986`、`builder_control.cpp`、`graph.h`/`exec_plan.h`；S3a 明说不做终值/JOIN，但会碰这些文件。要开 II1 须等 S3a 落尖或与它明确让行；另 task-52 若仍动 `stream.cml`/prelude，II1 不改库可避开库文件面 |
| II2 `chunks` 期望、`segments` 用例 | 不能先改断言（旧实现仍红）；等 (iii) 代码同批改 | — | — | — | 归 (iii) |

**补充**：D-1216-39 的“第一步只放行同函数终值”**不是** II1 的独立项；II1 可以先把 loop/each 的终值读出来（无消费者），但“同函数/跨函数”的判定仍要等 (iii) 的 `followed_by`。

### (iii) 等 JOIN ①（第 3 周）

| 项 | 改动（文件:行） | 判据 | 点名计划 | Release | 重叠边界 |
|---|---|---|---|---|---|
| III1 JOIN ① 的终值端口 + 普通数据边 + 带边段不提前（task-57 只接端，不实现 JOIN） | **D-1216-54**：`followed_by` 是核心算子，GIR 下沉 JOIN；JOIN ① 为前段终值开一个输出端口，下一段经普通数据边读到该端口（不是新节点种类/段记录字段）。落图/计划：`stored_kinds.h:27-86` 新节点种类、`exec_plan.h:131-292` 新记录、`stored_kinds.h:94-105` 段区域、`join.cn.md:69` 已有例外句；段 2 不提前；`f` 是普通函数值实参，不是 native with 函数 | 图上两段 JOIN 可读，终值端口/数据边存在；带边段 2 在段 1 结束前不跑（调度读数）；不是第二次消费；故障结束不交；空终值 `()` 也走该端口，`f` 收 `()`，类型不符是普通类型错（不另设诊断） | `feat/compile/stream`（GIR/行为）、`feat/modules/stream_library` | 与 III2/III3 同批 1 Release | JOIN ① 本身；task-64 S3a（段/运行时）、task-52/82；若 JOIN ①未落，本项不能开工 |
| III2 `followed_by` 核心算子 + 同函数终值边界 | **D-1216-54**：`followed_by` 是核心算子（不是 native with 函数），GIR 下沉 JOIN；`f` 是普通函数值实参，收前段终值（`()` 或状态类型），返回序列（数组/流）；终值类型是流类型的一部分，**`StreamType`（`stream.h:47-66`）加终值类型分量**；空=`()`，不另设空终值诊断，类型不符是普通类型错。`prelude.cml` 新增 `followed_by`（位于 `:789 stream` 与 `:1073-1103 last` 附近；现无声明）；核心算子识别；builder 终值类型：loop 终值=`stateType`（`builder_control.cpp:5033-5181`）、each 终值=空间终值（`3532-3549`，空=`()`）；**第一步只放行同函数 loop 局部可见终值**（D-1216-39），跨函数/库流等诊断 | 同函数 `loop`/`each` 接 `followed_by` 正确；空终值 `f` 收 `()` 且类型对得上；跨函数有诊断；类型不符是普通类型错；GIR JOIN 两段；四后端一致 | `feat/compile/stream`、`feat/compile/diag_streams`、`feat/compile/prelude_signatures`、`feat/modules/stream_library`；预置 `docs_links`/`modules/stdlib_registry`（若 prelude 文档/注册表变动） | 与 III1/III3 同批 1 Release | task-52（`prelude.cml`、`stream.cml`、测试）、task-64 S3a（`prelude.cml` 的 first/zip、builder、运行时）、**C-1216-47/task-78（`StreamType` 终值类型/资源、`prelude.cml:789` 流声明、resolver）**、fold（prelude 的新 scan/pairwise）、task-82/测试；要全部让开后再开 |
| III3 `chunks` C2 三步 + `segments` 末段 | `stream.cml:126-141` 改：带状态 loop 逐轮交状态 → each 取满块（终值带过来）→ `followed_by` 补尾段；`segments` 从无到有（设计 `streams.cn.md:98,108`；按 `(键, 数组)` 输出）；不改 loop 的交付规则（C1 不取）。测试/期望：`test/cases/compile/stream/chunks_shapes.cml:2-4,10-12` 的 3 元素 k=2 改为 `[[1, 2], [3]]`；`test/plans/feat/compile/stream.plan.toml` 的 `stream.chunks_shapes`；`test/cases/modules/stream/library.cml:29-30` 与 `test/plans/feat/modules/stream_library.plan.toml:9,16`（`[[1, 2]]`→`[[1, 2], [3]]`）；新增 `segments` 末段/空流/单段用例 | chunks 7 元素 k=3 得 `[[1,2,3],[4,5,6],[7]]`；3 元素 k=2 得 `[[1,2],[3]]`；空流为空；`segments` 交末段；故障结束处按故障；无限流不受影响；四后端一致；旧 chunks 全满用例不回归；GIR 可见 JOIN/followed_by 链 | `feat/compile/stream`、`feat/modules/stream_library`；新 `segments`/`followed_by` 用例按落点定；`feat/consistency/comprehension`（若扩 each 终值）；docs 若改 `tutorial_examples` 自核 | 与 III1/III2 同批 1 Release；AST 重录用同一构建 | task-52（`stream.cml`/prelude；task-52 已把 collect/scan/map/filter 搬走，**本项要等它落后换底**）；fold（`stream.cml`/prelude）；task-64 S3a（`stream` 库 first/zip、prelude）；task-82（showcase 若使用 chunks/stream 期望）；C-1216-47（prelude/stream 类型） |
| III4 JIT 拒编 JOIN/followed_by | `fastvm.cpp:162-168` 的 `graphHasStreamLoops` 只查 loop.delivers/cursorSlot；`:1815-1827` 的拒编；补 JOIN/带终值边的判据；用例落 `.jit`（现有 `compile/stream` 的 jit 条目） | 含 JOIN/followed_by 图在 `std::jit` 拒编/交解释器，四后端结果一致；不入未支持代码 | `feat/compile/stream`（jit 条目） | 与 III1-III3 同批 1 Release | JOIN ①（新节点）；task-64 S3a（EachJoin::Arrived 的 jit 打印/拒因，若有）；不碰 task-52 |
| III5 首步诊断/生成物 | 新语义诊断只给**跨函数终值**（`src/kernel/diagnostics/registry.tsv` 及生成头/实现 `src/kernel/include/.../messages/semantic.h`、`src/kernel/core/error/diagnostics/messages/semantic.cpp`；具体 code 实现时定）；`compile/diag_streams` 用例；若 prelude 增导出，`scripts/stdlib-reference.mjs --write` 等生成物与 `docs/stdlib-reference.md` 自核；空终值**不**设诊断（D-1216-54） | 跨函数终值逐条有诊断原文；空终值 `()` 走普通类型检查，不另设诊断；`diag_streams` 绿；生成物无未提交 diff | `feat/compile/diag_streams`、`feat/compile/prelude_signatures`；文档生成自核 | 同批 1 Release | 与 III2 同一文件面；task-52 的 prelude/测试；C-1216-47/stream 类型的普通类型错不混用 |

## 3. “第一步只放行同函数终值”判断

- **不属于 (i)**：它是 `followed_by` 消费者的类型/诊断边界。D-1216-54 已定终值类型是流类型的一部分（空=`()`；`f` 收 `()`；类型不符普通类型错），但第一步仍按 D-1216-39 只放行同函数；没有 JOIN/`followed_by` 的消费者，先行只能产生未接消费者的类型/死代码，无法用例验收。
- **属于 (iii)**：与 III2 同批；第一批只让 `loop` 表达式/同函数 `let` 局部绑定的流直接接 `followed_by`（D-1216-39 原话）；跨函数（传参、返回、字段、数组元素、库函数返回的流如 from_array/take/iterate）→ 诊断。空终值（数组→流、字面量、计数分量）不是诊断，按 `()` 走普通类型检查（D-1216-54）。`chunks`/`segments` 要的正是 loop 局部状态终值（经 `each` 保留），所以与 III2/III3 同批。
- 运行时前提（终值读取、each 空间终值）可以先在 (ii) 做，但**“只放行同函数”的编译规则**与 `StreamType` 终值类型仍等 (iii)。

## 4. 已裁（D-1216-54）与仍需注意

1. **已裁（D-1216-54）：空终值不诊断**。终值类型是流类型的一部分；空就是空元组 `()`；`followed_by<f>` 的 `f` 收 `()`；类型对不上是普通类型错，不另设诊断。原“空终值是否诊断”待裁移出；`chunks` 用的是 `each` over loop（终值非空）也按此规则处理其余空值来源。
2. **已裁（D-1216-54）：`each` 元组空间的计数分量终值=`()`**。计数/数组/字面量源的终值都是 `()`；元组照原分量数，那一格就是 `()`，不删分量、不特判。原“元组计数格空值表示”待裁移出。
3. **已裁（D-1216-54）：`followed_by` 是核心算子，不是 native with 函数**。按 `streams-core-spec.cn.md` Q11，GIR 下沉为 JOIN；JOIN 为前段终值开一个输出端口，下一段经普通数据边读；`f` 是普通函数值实参，不需要 with 先例。原“实现形状”待裁移出，III1/III2 已更新。
4. **`join.cn.md:69`**：当前 ffda 已含“有这条边的段除外”，无需再补；S3a 清单的“尚未写入”是旧记录。请 JOIN ① 与 task-57 以现行句为准（多输出端口、普通数据边、带边段不提前，不走段记录）。
5. **Release 账**：task-57 文本 ≤1 Release。若先放 (ii) 单开，就耗掉这个额度，III 还要另批；建议 (ii)+(iii) 合并为 JOIN ① 落后的一个 task-57 批。若要在 JOIN 前抢进度，需给 (ii) 单独预算，且先让 task-64 S3a 让出 `loop_frame.h`/`taskflow.cpp`。
6. **task-52 的 each-over-stream 检查**：当前 `chunks` 已用 `each for st in states`（`stream.cml:136-140`）；若 task-52 ③ 报 `each` 过流在目标后端被 S3 挡住，C2 的 `chunks`/`segments` 要与它同停，不另走 loop 替代。

## 5. 建议的放行时点

| 时点 | 可放行 | 说明 |
|---|---|---|
| 现在 | **无产品批**；仅本零构建清单 | (i) 没有同时满足“避开 task-64 + 能验收”的项；I1 最多无行为预备提交，不建议单耗 Release |
| 1412 批 3 落 + task-64 S3a 落（或 S3a 让出运行时文件） | (ii) II1（终值读取 + each 终值）**仅当**协调者愿意给它单独 1 Release；否则并入 (iii) | 批 3 是批序条件；S3a 才是实际同文件条件；II1 无对外绿，验收须等 III |
| JOIN ① 落尖 + 1412/fold/task-52/task-64 S3a/C-1216-47 已让开 | **III1–III5 + II1 同批，1 Release，第一步只放行同函数终值** | 这是建议的 task-57 首批；含 `chunks`/`segments`、GIR、JIT 拒编、诊断与期望迁移；AST 用同一构建；空终值=`()`、f 收 `()`、不另设诊断（D-1216-54） |
| 之后 | III 中的 `segments`/跨函数终值/库流终值声明另批 | 不在第一步；跨函数先诊断；空终值不另设诊断（D-1216-54） |

**交回**：本任务 0 构建、0 仓库改动、0 提交；`internal/work/` 仅只读。D-1216-54 三点已写入 §0/§1/§2/§3/§4；请协调者按 §5 的时点放行；收到 fold 落点通知后仍先做 fold 换底。