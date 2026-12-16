# 规则引擎

## 2026-12-16T17:02+08:00 协调者：阶段

立项，当前阶段：讨论。

## 2026-12-16T17:10+08:00 协调者：安排

- **`D-1216-38`**：规则引擎（第 2 周排期「规则引擎的必需部分」）现在开，依据 `internal/work/graph-editing-design/designs/final.cn.md` 第 8.2、8.3 节（第 1 步索引与工作表已落）；两条车道，**都先零构建交施工清单给决策者审再动手**：
  - **甲（引擎主线，按顺序）**：第 2 步语句块模式（原则 9.11 连续段与锚点、写接出口 GATE，复用 `draft_inline` 接线）→ 第 3 步右边实例化、调用与函数形参、挑选参数/`matches`/`at:`/`apply<r>(n)`（8.2 第 3、4、6 项；第 6 项里“同一处几条规则的挑选”那半边不做，牵连 2.12 重设计）→ 第 4 步区域模式与体变量；验收照 8.3（`opt.cml` 的 `fold`、`inline` 改写成规则加挑选参数、`cse` 改 `saturate->extract`，与 `std::cxx` 版比规范形与耗时）。**已开**：`lane-fmt`，树 `rule-engine-a`，枝 `lane/rule-engine-a-engine` @ `3e98e15e64`，task-48。
  - **乙（另起一线）**：第 5 步程序级事实（函数值可能是谁、调用图、调用处常量，同一不动点、按调用结构失效、上线前差分检查）。**已开**：`lane-rule-engine-b`，树 `rule-engine-b`，枝 `lane/rule-engine-b-facts` @ `3e98e15e64`，task-49。
  - 第 6 步 represent 宿主在甲第 3 步之后开；第 7–9 步先不开，等决策者设计改完交负责人。

## 2026-12-16T17:50+08:00 协调者：乙清单裁 A、进事实存储；甲清单待审

- **`D-1216-40`（乙 第 5 步）**：① 取 A（同一不动点一般值事实跨调用传播；形参=各调用处实参并、出口=出口值事实；range/shape/constant/targets 都做）；② 事实进**内核事实存储**：给 `Dependence` 加“依赖调用结构/摘要版本”一档，程序级事实登记为事实种类、走同一套失效与读取，不在 `Context` 旁另挂；若牵动面大先报改动清单、不许另起一套；③ 去虚化消费遍另线；④ 小口照车道建议。**乙 task-59**（树 `rule-engine-b`，枝 `lane/rule-engine-b-facts`；先交改动清单，覆盖 facts 存储/`Dependence` 新种类/值事实传播与注册/金样/撞面；已 rebase 到 `e27c8db28d`）。
- **甲（task-48）清单**已交（`D:\Temp\rule-engine-a\step2-4-construction-list.md`）：第 2 步无待定；第 3/4 步待定 5+2 个（static (a)、`Match<rules>` 值依赖类型、fold 预算/锚点/with 实参、§9-4 标签库/§9-7/§9-8）。**待决策者裁**。乙改成进事实存储后，甲的接口（快照 begin/end、matcher h、`checkAddedCallSites`、条件注册）要按新放置重对，乙改动清单里一并给。
- **甲任务卡**：task-48 已 complete；甲车道等裁，不自行开工。

## 2026-12-16T18:07+08:00 协调者：甲第 2 步开工、第 3 步口子；乙清单裁与笔③另卡

- **甲 `D-1216-42`**：第 2 步语句块模式照做、现在开工（task-66，树 `rule-engine-a` 先 rebase 到 `fbfde2f7f5`，与 1412 并行）；第 3 步等负责人定 `final.cn.md` §9 第 1 条（static 调用写法）与第 8 条（`cost:` 是否改名 `charge:`），定了即开；口子先裁：`Match<rule>`/`Match<rules>` 照 2.11 做值依赖类型（编译器内建类型族、规则集编译期常量）；fold 规则化三口（① 度量在候选实例化之后调用、能拿到结果；② 锚点与写入位按引擎新语义交引擎护，与 `std::cxx::fold` 的差按 §7 逐条归因、不扩 2.7 保旧行为；③ 带 `with` 实参的算子 h 绑定成那个函数值（with 实参是它的一部分）、不加常量匹配）；同规则多绑定先按"规范顺序依次施加"留接口（§9 第 7 条若定别的再改）；第 4 步等 §9 第 4 条与第 3 步落地、先不开；接口与顺序照清单。
- **乙（task-59）**：清单已交（未写码）：`range` 是用户 fact（旧 store `src/stdlib/rewrite/fact.cpp:754`、`camel/runtime/facts.h`，`docs/design/rewrite/v2.cn.md:109-131`；`facts.cn.md` 第 4 节与代码不符；旧 store 只有 Anchors/Cone/Node 版本戳）；无内置 `core.range`。改法：笔① `Dependence::CallStructure`（`Reads` 加 `callStructure`/`summaries`、`ReadLog`、`KindInfo` 值事实槽 `join`/`meet`/`transfer`、程序状态与 pin 快照、`beginProgramScope`）、笔② `core.targets`/`core.constant`/`core.shape` 扩展/`core.calls`/`same_const` 派生 + `--facts` 开 scope 与金样迁移、笔③ range/用户 fact 跨调用与迁位（另需放行 `fact.cpp` 与甲排）；估 ①+② 2,300–3,500 行、③ 另 900–1,500 行。
- **裁**：**①+② 本卡做（内核一半）**；**③ 另开卡 `C-1216-41`**（同事项紧跟；`range`/用户 fact 跨调用 + 迁进框架 store）；放行：`src/kernel/facts/**`、`context.cpp`/`context.h`（最小）、`resources.cpp`、`install.cpp`（注释级）、`camel-cli/main.cpp`、`src/stdlib/graph/facts.cpp`（若读者要 scope）；**不放行** `src/stdlib/rewrite/fact.cpp`；`--facts` 开 scope 的金样迁移认（`twice` 形参 `[2,3]` 按 9.11/2.12 移、`fact_kind_names.mjs --write` 重录报前后、提交说明点名依据）；kind 命名认（`core.targets`/`core.constant`/`core.calls`/`same_const` 派生/`core.shape` 扩展，不另立 `crossShape`；`core.range` 本卡不立）；快照认（程序 kind 值 `shared_ptr` 快照、嵌套取最内层、pin 外按状态校验、`Entry/StoredFact` 不加字段）；换底：⑦ 落尖后 rebase，乙已在 `fbfde2f7f5` 起笔①；已报决策者（若要求 ③ 在卡内即改范围）。

## 2026-12-16T21:35+08:00 协调者：批 68 落点与 task-90 开工

- 批 68 落 `ec3faa1eef`：乙 task-59（`e4ce0168bd`，程序级事实）与甲 task-85（`b69dde7fbb`，formatter）都已落（`is-ancestor` rc=0）。
- 乙 task-90 解锁开工：照 A 方案（用户 fact 进框架事实存储；`range` 字面量与多段 `fact aligned` 另卡 `C-1216-57`；跨调用只冻结程序；未知 caller top 无值；`--facts` 金样 0 行、不动 kind 注册）；从落点切 `lane/rule-engine-b-range-facts`；预算 2 Release。卡 `C-1216-41` 已派。
- 甲 task-66 第 2 步交回并已 rebase 落点：`ee3e14e52f`（3 笔 `2edfcca3d5`/`8bbc85f2bc`/`ee3e14e52f`，range-diff 全 `=`；25 files +1736/−57；无源冲突、未重建）；进批 69。第 3/4 步仍等 `final.cn.md` §9 第 1/8 条与第 4 条。**构建账**：task-66 用了 25 次 `-Build release`（早先已认超）；硬要求：上机构建前本机 `clang++ -fsyntax-only` 先过。

- 2026-12-16 21:52（协调者）**task-90 第 2 次 Release 交回（`c6b71ed471`，run `20261216_214308_37416_bp8u`）：named 6 计划 227 条 202 过 9 红 16 skip；9 红非本枝回归**：4 条 fast 已知（`graph_facts rewrite_inline`、`rules.accuracy_*`×2 在 258/259/260 表；`tools.facts facts.compare_control_regions` = 260 新红 `C-1216-63`），5 条 slow 是批 68 while-stream 面慢层切片（`graph_facts` 3、`tools.facts` 1、`rules` 1；`tensors_and_loops.cml` 多 `prelude::last<int>` 图/节点，自 `3e9f9f7f12` 起）已记 `C-1216-63`。补 `fact_invalidation.cml`（`2bd87fd063`：改实参/被调出口后同一冻结图读 `tag` 0→7）；`-NoBuild` 被顶 ⇒ **批第 3 次（最后）Release** 验证该用例 + 录 AST；若红修用例或撤 commit；之后进批 70。

- 2026-12-16 22:05（协调者）**批 69 第一次尝试被拒（21:57:43，生成步）**：7 条（含 task-66甲 `ee3e14e52f`）全合上、编译过（`build (7 merge(s)) exit 0 in 535.6 s`，中间尖 `58460b095110`），但宿主重录 `ast_hashes` 时 `camel-parsecheck hashes` SIGSEGV（chunk 3 of 4，1419 文件，1.3 s 后 exit -11）；`merge-batch` atomic 拒收、`nothing was read or pushed`、尖仍 `6487c91e46`、席位复位 `ec3faa1eefae`。**归因 task-66甲**：chunk3 第 1134/1136/1138 行 `test/cases/modules/rules/blocks/{bad_effect,bad_order,blocks}.cml` 各自单独 `camel-parsecheck hashes` SIGSEGV rc=139（其余 12 个 blocks 用例中 9 个 rc=0；`camel bad_effect.cml std::nop` rc=0 ⇒ 崩在 AST 哈希/快照路径不是纯解析）；7 条里只有它动了 parse（`parser_rule.cpp`/`builder_rule.cpp`/`rule_head.cpp`/`node_kinds.def` + 12 个 `blocks/*.cml`）。**处置**：拿掉 task-66甲、6 条（92/86/89/84/V2/88）22:02:15 重跑（base `6487c91e46`，96 文件/74 build-input）；task-66甲 修 parser/AST 哈希、1 次 Release 验证后进批 70；1 次 Release 记我账。chunk3 清单 `D:\Temp\batch-69-ast-hashes-chunk3.txt`；日志 `D:\Temp\batch-69-2144.log`、`D:\Temp\batch-69-2203.log`。

- 2026-12-16 22:37（协调者）**甲 3a/3b 切分批准**：3a（`cse` 已改 `f->saturate<[]>->extract<nodes>` + parser `static h(x)` 调用标记、fn-param 作被调者、`Pattern::Call`/`SideReader` 调用项、引擎核心、贪心 driver 调用根接入；无 `Match<rules>`/选择）1 Release；3b（`Match<rules>` + score/cost/key/budget + fold/inline 改写驱动）1 Release；`cost:` 名保留；3a 枝 `lane/rule-engine-a-right-side`（`rule-engine-a` 树，从 `1e21b6f2f6`），`lane/rule-engine-a-engine @ 1e21b6f2f6` 留作批 70 候选；3a 清单已认（touched 面：parser/AST/compile/kernel runtime/stdlib rewrite+tests；`internal/work` 不碰）；AST 记录随读注重录；`static` 调用为新增语法（与 §9 默认 (a) 一致，引擎侧先做，界面按推荐、待裁默认）；`Match<rules>` 与选择 driver 留 3b；3b 后 step 5 先问协调者。

- 2026-12-17 01:15（协调者）**3a 交回终绿、3b 开工、乙 range facts 开工**：3a（task-102）第 4 次（末次）Release 终读 `20261217_005149_41712_b14t`（7 计划 fast）：203 条 168 过 5 基线红 30 skip、crashed 0、AST 5674/0 stale；4 新红全清（`cse_written_variable.by_camel` 53、`static_call_keeps_effect_order`、`ordinary_call_is_built_then_static_call_expands_it`、`frontend.ast_record_changed`）、5 基线逐名不变；golden 53（C++ `generic.cpp#cseDraft` `constantReplaceable`、`writings_driver.cpp#DraftWritings::rewrite` 同 callee matched call `eraseUnused`）；交回进批 71（01:17 起，`merge-seat-2`，base `6790c14d70`）。3b（task-103）清单 `D:\Temp\rule-engine-a\step3b-construction-list.md`；**A–F 裁**：A 泛型规则依赖类型参数的字段用句柄（值→Node、函数→Graph）、非泛型照 2.11；**度量可读 `result`（候选 RHS 的 Node，隐式字段，D-1216-42 口子①）**；B 规则集只支持字面量、`Match<rules>` 声明保留、变量规则集带度量诊断；C 缺省按 2.11 给全、score int/float、**`cost:` 名保留**；D fold `cost=constant_bytes(result)`、`budget=constant_budget`、差异按 §7 归因，硬条件=cse 53/golden 不变差；E inline 照 2.11 例子（`score=0-size(h)`、`cost=tagged::<inline>(h)?0:size(h)`、`budget=growth`，`expandable` 的 caller/剩余预算用近似、差异归因）；F 事实名 `foldable/recursive/tagged/size` 放 `graph` 模块、不引 `calls`/`same_const`、不依赖 range；`by:` 归 2.12 不做，撞上且无 `by:` 点名报错，同规则多绑定不算撞上（§9 第 7 条）。1 Release 记协调者账、先 `-NoBuild`；对 262 表 278 行。**乙**：task-90 `c6b71ed471` 补进批 71（我漏排）；task-108（乙·取值范围）照 A 开工（`core.range` 新原生、`widen` 阈值 3、Interval、`RangeTransfer`；三点已批；≤2 Release 记协调者账）。
- 2026-12-17 03:15（协调者）**3b 4th 读数阻塞（`20261217_031318_10596_0c08`：737/415/308、6 库 not compiling、新红 303、8 新用例红）**：`rewrite.cml` 的 score/cost/key `= null` 默认把自由 `TypeVarType("__Match<rules>")` 带进 `__root__` static slots → `validateRuntimeGraphTypes` 拒；设计 `final.cn.md:447-448` 未定依赖类型/泛型声明形态 → 设计面；提案 A（GCT/GIR 依赖类型）/B（rewrite 特例）/C（仅探针）；**默认停 3b、只合 3a、卡 C-1216-92**，3b 枝 `af1ab01e75` 本地存档不删。
- 2026-12-17 04:08（协调者）**3a 被 `check-edge-kind-layer` 棘轮拦下**：批 73 首次因 3a 的 10 处 `GraphDraft::syncInputsOf/orderInputsOf` 越层读（`writings_diag.cpp`×2 + `writings_driver.cpp`×8）从 49 升到 59 → RC=2 未推。
- 2026-12-17 04:22（协调者）**3a `0cac4002bd` 收回语义层**（用语义层现成 helper `hasWaits`/`waitInputsOf`/`orderedAfterOf` 换掉 10 处直读；guard 49/49、guards 0 above）；读数 `20261217_041239_4324_yewi` 187/182/5（5 红逐名同 262、0 新红/0 新崩）、AST 5714/0；**3a 进批 75**（换底 L74，并 task-111 `node_kinds.def`、task-116 `opt.cml`、fold ref 名）。

- 2026-12-17 05:02（协调者）**L74 落 `e45c9ee417`；3a 换底 L74 + 1 趟 Release（7 点名计划、`-Backends all`、`-Check ast-hashes`），进批 75**（16 个名字重叠文件待解：`node_kinds.def`、`control_regions.h`、`graph.h`、`opt.cml` 等）；L75 落定后 V3-1 换底 → 批 76。
