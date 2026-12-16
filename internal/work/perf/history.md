# 性能：启动提速、内联预算、按比值判的性能闸门

## 2026-11-30 19:5x 协调者：`ratio-gate` 判据=设计/读数类，不起枝（`lane-stdlib-reds` 交回）

（原事项 `ratio-gate`：性能闸门按基准程序的比值判）

- 判据原文：`title="性能闸门按基准程序的比值判"`、`owner="decision-maker"`、`stage="设计"`、`branches=[]`、`criteria=["固定的原生基准程序，读数开头结尾各跑一次", "比值表进仓库", "前后差太多记不可比"]`。
- 读数：`test/plans/perf/**` 计划 **30** 个、用例 **117** 条、声明 `cpu_budget_ms` **81** 条；`test/tools/run-tests.mjs` 里 ratio/baseline 实现 **0 处**（44 处命中全是单词内巧合）⇒ 现状只有绝对毫秒预算一种判据。
- 设计结论（三条判据各落一个物件）：① 原生基准 `test/tools/ratiobase/ratiobase.cpp`（不链 Camel、防优化、提交固定），读数开头结尾各跑一次；② 比值表 `test/plans/perf/ratio_baseline.json`（键=`计划:用例`，值=比值+档位；只由工作站读数更新、单独一笔写依据）；③ 闸门 = `本轮比值/基线比值 > N` 判红、开头结尾基准相对差 `> M` ⇒ 整轮 `不可比`（照存不判红绿）。
- **`N`、`M` 两个数本格给不出**：构建机计时不可比（工具原文 `[load] WARNING: 1m load 15.08 > 8 -- readings taken now are not comparable to quiet-host readings`），只能在绑核高性能独占的工作站上定。
- 后续若要落实现（`run-tests.mjs` 的 `ratio_of`/`ratio_baseline.json` 读法、`summary.json` 记两次基准、`camel-remote` perf 线加首尾基准）——属元层，归决策者；本事项 `owner=decision-maker`，不派开发格。

## 2026-11-30T14:07+08:00 决策者：阶段

（原事项 `startup-speed`：启动提速）

立项，当前阶段：合并。

## 2026-11-30T14:07+08:00 决策者：阶段

（原事项 `opt-budget`：std::opt 内联预算悬崖）

立项，当前阶段：合并。十二小时表第 8 格 的一部分。

## 2026-11-30T14:07+08:00 决策者：阶段

（原事项 `ratio-gate`：性能闸门按基准程序的比值判）

立项，当前阶段：设计。负责人 2026-11-30 定。

## 2026-11-30T14:07+08:00 决策者：阶段

（原事项 `fvm-speed`：fvm 提速：帧持有执行计划、版本缓存清理改摊还）

立项，当前阶段：开发。十二小时表第 3 格。GC 计时这一轮不量。

## 2026-11-30T14:39+08:00 决策者：安排

（原事项 `opt-budget`：std::opt 内联预算悬崖）

已从协调者队列撤出，由本机合并位合入。

## 2026-11-30T16:03+08:00 收口（决策者 `D-1130-259` ③）

（原事项 `fvm-speed`：fvm 提速：帧持有执行计划、版本缓存清理改摊还）

格 3（`fvm` 提速）按协调者判收口：**只改 `version_state.h` 的过时注释**，本事项转**完成**。
`acc->append` 在循环 `if` 臂里没原地的那件事**不属于本事项**，另立 `inplace-append-in-arm`。

## 2026-11-30T18:13+08:00 决策者：阶段

（原事项 `opt-budget`：std::opt 内联预算悬崖）

dm/opt-budget 已合入 integration 06b816a026；4096 档超时按运行器四倍余量放宽到 60 s（提交写明理由）。等晋级进 develop 即完成。

## 2026-11-30T19:25+08:00 决策者：换底中

（原事项 `startup-speed`：启动提速）

分支 11-29 做完未合，落后 integration 一千多笔；子代理正在换底到最新尖并只跑碰到的计划，交回后进我的合并位。

## 2026-11-30T19:55+08:00 拆枝读数（铁律 31：一事项一枝、同一固定起枝点）

（原事项 `opt-budget`：std::opt 内联预算悬崖）

四条枝全部起自 **`06efcd24d7`**（同一固定点，只用 cherry-pick、不改历史），`status` 各 0 行、未推、无 `--no-verify`、**无 `record:` 提交**、**无生成面文件**（`internal/reports/**`、`coverage-table.json`、`ast_hashes.txt` 一条没进）、**`dm/each-syntax` 七笔 0 笔**（按 subject + author 双查）。旧枝 `lane/ssa-residue@637a5eb30c` 原样保留作读数基准。
```
lane/w8-saturation        143436910a   3 笔  4 文件 145+/2-
lane/opt-budget           36a6e92322   2 笔  2 文件
lane/find-race-lowering-1 44c0cff935   4 笔  7 文件 106+/12-
lane/ssa-default-path     04ca874834  11 笔 24 文件
```
`--changed -ChangedBase 06efcd24d7`（每枝各一次，`BUILD_EXIT=0`）：
```
w8-saturation        1020/1016/1(skip 3)  ← 唯一红 frontend.ast_record_changed
opt-budget            152/151/0 (known 1) ← 零红
find-race-lowering-1 4841/4831/2 (skip 7) ← 只有 pg96 两条 transpose
ssa-default-path     2451/2448/3          ← pg96 两条 + ast_record_changed
```
**裁定 ①（我）：`frontend.ast_record_changed` 按"合并时统一重生成"记账，不算新红、不进红表、不加 `known_fail`、不许每枝单独带快照重录。** 理由：铁律 31 明写生成物在合并时统一重生成，合并位车尾有一条 AST 记录枝（`-UpdateAstHashes -Check ast-hashes`），枝条上带快照正是 31 要禁的那一类。装车时若记录枝也拒绝（曾出现过），停下报。
**裁定 ②（我）：保留 `lane/find-race-lowering-1` 不改名。** 旧 `lane/find-race-lowering@bcf0906fb8`（witness 的拒绝见证两笔，只改两个 plan 文件）不是同一条交付，它测今天的拒绝，单独装车、落地后打 `archive/` 标签归档。
**放不下的提交**：`fd38296f7d`、`5fc5e9fa48`、`cd9904f8f4`、`faf3a4ca1a`、`8a06445d97`、`3ba114afa8`、`273e21e5ef`、`858f6df7eb`、`3a89cf585e`、`637a5eb30c` 均**只有记录页**，按 31 丢弃；**`a6836edee1`** 经核**没有代码/用例半**（只有 `internal/reports/2026-11-30-ssa-residue-what-was-counted-and-why-there-is-none.cn.md` 一页）⇒ 无处可放，不硬塞。

## 2026-11-30T19:55+08:00 决策者：合并

启动段与优化遍的性能问题，以及性能闸门改成按基准程序的比值判。计时一律在工作站。

由 `startup-speed`、`opt-budget`、`ratio-gate`、`fvm-speed` 合成，下面是它们原来的记录，按时间排。

## 2026-11-30T19:34+08:00 协调者：读数

`ratio-gate`（旧事项已并入本流）：判据 `title="性能闸门按基准程序的比值判"`、`stage=设计`、`branches=[]`、`criteria=["固定的原生基准程序，读数开头结尾各跑一次", "比值表进仓库", "前后差太多记不可比"]`。
读数：`test/plans/perf/**` 计划 **30** 个、用例 **117** 条、声明 `cpu_budget_ms` **81** 条；`test/tools/run-tests.mjs` 里 ratio/baseline 实现 **0 处**（44 处命中全是单词内巧合）⇒ 现状只有绝对毫秒预算一种判据。
设计结论：① 原生基准 `test/tools/ratiobase/ratiobase.cpp`（不链 Camel、防优化、提交固定），读数开头结尾各跑一次；② 比值表 `test/plans/perf/ratio_baseline.json`（键=`计划:用例`，值=比值+档位；只由工作站读数更新、单独一笔写依据）；③ 闸门 = `本轮比值/基线比值 > N` 判红、首尾基准相对差 `> M` ⇒ 整轮 `不可比`（照存不判红绿）。**N、M 只能在绑核高性能独占的工作站上定**：构建机计时不可比（工具原文 `[load] WARNING: 1m load 15.08 > 8`）。实现属元层，归决策者。

## 2026-11-30T23:30+08:00 决策者：读数

内联预算悬崖已合入。启动提速（`dm/startup-2`）在合并读数里带出 `python_binding.boundary` 的新红（libcamel 静态 TLS 不够、dlopen 失败），子代理在查是哪一笔改了线程局部变量，修好后推给合并位。性能闸门按比值判（ratio-gate）记在这里，等工作站绑核窗口，截稿前不派开发格。
## 2026-11-30T23:05+08:00 协调者：
E8 提交段三次窗口全部不可比，形状仍一致；执行计划计数器那处诊断
- E8 三次窗口（21:01–21:04，cores `0xF000000`、`PriorityClass=High`、高性能电源，读后已还原平衡）：`[load]` 6/10 个样本里第一窗 12 行全 100，`\Processor(_Total)` 在 1%–100% 之间跳，且不是本条车道的进程（它只占 4 核）⇒ 按纪律记**不可比**；两档规模的前后比三窗分别 1.01/0.98、1.18/1.03、1.01/1.01，与 18:04、11:xx 那几次形状一致（1.01/1.06、1.11/0.98、0.91/0.99）⇒ **"提交段在噪声以下、修复无可测正负效应"这个结论更硬**。两枚二进制 revision/fp 都记了。
- 执行计划计数器（只读诊断）：`exec_plan.cpp:2463` 在 `filling` 锁内填 `FrameLayout::execPlanOwner`（非原子 `shared_ptr`），`operator_call.h:104` 在 acquire **之前**无锁读 ⇒ 判定是"**发布顺序没覆盖这次读**"，不是数据坏（`heldOwner` 只影响计数器）。最小修法候选：`planOf` 改用已有的原子借用 `execPlan.load(acquire)`；**未动手**，属内核并发语义，报决策者另派。`tsan-w4` 日志读不到（需 `prl` 车道给两侧栈），不猜。

## 2026-11-30T22:35+08:00 协调者：`lane/docs-examples-self-contained` 换底并交回（`perf` 超停留解除）
- 车：`lane/docs-examples-self-contained@329b11a81f`（基 `a067b27f1c`，**落后 80 笔换底**，3 笔：原 2 笔 + "record the AST hash graph.cml has after the example lines moved"；14 文件 +543/−201）。
- `ast_hashes.txt` 换底冲突一处：`src/stdlib/graph.cml` 三行并存（`1acdc81f8c7f2a6b` / `935855dfa5fcbf3c` / `73514b66b048970a`）。处置：取 HEAD 侧、再 `node scripts/check-ast-hashes.mjs --update --only 'src/stdlib/graph.cml'` 重录（`1acdc81f8c7f2a6b → 51e63c621faee87e`，`git diff --unified=0` 恰好一行），重录后只读检查 `0 stale`。**没有手改、没有改任何 `.cml` 的语义或文档内容。**
- `.lane`：`329b11a81f…lane`，**726 B**，`base=a067b27f1c`、`cases=whole`、`plans=` 10 个（`smoke`、`feat/docs_links`、`feat/tools/portability`、`feat/modules/stdlib_registry`、`feat/docs_ai_reference`、`feat/modules/autodiff`、`autodiff_inspection`、`feat/modules`、`feat/compile`、`feat/parse`）、`backends=fvm`、`tier=fast`、`total 3318 / pass 3313 / fail 1 / skip 4`。
- 唯一红 `transforms transpose_loop_escape.two_values_of_two_kinds.nvm` **是既存自报红**：`internal/collab/references/baseline-reds.md:24` 列在 `transpose` 族；`test/plans/feat/compile/transforms.plan.toml:147-149` 自己写着"**the case was already red**"。**没有给它加标记**（补标记属元层/原车道）。
- 事项状态：`perf` 在 `19:55` 起停留、插件报"合并交回后超两小时"，本车交回后解除；`dm/opt-budget` 已在 integration 与 develop。

## 2026-11-30T22:40+08:00 协调者：停留超两小时的原因（不是没人做，是队列被闸门冻住）
本事项的车**已交回**、读数齐全，但今晚 21:5x–22:0x 合并队列被一道**尖自身**的闸门红整段冻住：`merge-batch` 跑 `check-plan-fields`，尖上 `prl_stats.plan.toml` 两条缺 `kind` ⇒ `baseline=0 delta=+2 ratchet=grown` ⇒ **任何车都 `exit=2`、`nothing was read or pushed`**（决策者 `D-1130-365` ① 已认这是他接闸门时的判法缺陷：应按"这一批相对它的基新增几条"判，不是对基线文件的绝对增量）。
- 闸门前置车 `lane/prl-stats-kind@867064c280` 已落尖 **`bc280453fe04`**（`delta=+0 ratchet=ok`）；
- 之后的顺序：`onnx` → `docs` → `rq2` → 重构四条 → `prl` 两车 → `opt-inline-rule-tag` → `test-throughput-2`；本事项的车在队列里、有明确位次，**不属于"没人做"**。
- 处置：**不换经手人、不重做、不撤车**；合并位按顺序推，落车即在本事项 `history.md` 记一笔。

## 2026-12-01T00:40+08:00 报告更正（决策者 `D-1201-001` ②）：`std::opt` 预算悬崖**已合**，判已达
`06b816a026`（`dm/opt-budget` 那车）已把 `std::opt` 预算悬崖（`spent + calleeNodes > budget`）修进 `integration`；我 24:00 报告里把格 8 判成"未见落地"是错的。
⇒ 格 8 判**已达**；未落地的只剩**块身份的用例**（机制"按内容同身份"在位，缺一条把"两块内容相同 ⇒ 同一身份"钉住的用例，已交 `lane-stdlib-reds` 只读给出"机制在哪/用什么程序证明/用例该长什么样"）。

## 2026-12-01T01:10+08:00 优化器三笔的第三笔定了靶子：`growth_budget` 默认值的两个来源
**枝/树**：`lane/opt-array-share @ 56cbadec60`（父 = `c06817d296`，ahead 1 / behind 0，`status` 0），冲突只有 `ast_hashes.txt`（先取上游、待宿主 `-UpdateGolden` 重录后 `amend`）。枝上那笔 = `fold` 的"新造且独有"属性（`OperatorTraits::freshResult` / `sem::OperatorSemantics::freshResult`，`OperatorTable::freshResult` 回答；Camel 侧 `opt.cml:is_operation` 用 `fresh_result(n)`、C++ 侧 `foldDraft` 用 `freshResult`，两边都不认算子名）+ 用例 `opt/loop_collect/loop_collect_twice.cml`。
**第三笔（A 组）**：`src/stdlib/opt.cml:579-582` 的 `with <growth_budget: int = 4096>` 与 `src/stdlib/std/cxx/opt/include/camel/passes/opt/config.h:55` 的 `kDefaultGrowthBudgetNodes = 4096` 是**同一个事实的两份**——默认值会漂而**没有任何读数会发现**；CLI 的 `growth_budget=` 与声明默认本来就是同一件事。做法：**C++ 侧删掉这个第二来源、改成从声明读**（经 `growthBudgetOf(args, passName)` 同一条路），注释写明"两份默认值必然漂移"；反例 = 把 C++ 侧默认改离声明默认**就该红**。
**不选的两组**：B（`std.cml:361 #op('std:cxx::inline')` ↔ `std_pass_call.cpp:60 kPassCallUris`）——该文件注释自称"这是对 store 的断言，不是第二份内容，启动时校验"，**有校验的断言不是重复来源**；C（`opt.cml:529` 的 `4096` ↔ `config.h:27 kMaxInlineOwnerNodes`）——要先判"是传参回退还是声明默认"，**等 A 落完再判**。
**同文件冲突**：`src/stdlib/opt.cml` 还有 `lane/editview-commit` 在改 188-192 / 258-262 / 349-362 / 560（`open`/`commit` 改 `edit` 块，`D-1201-033`），**区域不重叠**，但 `ast_hashes.txt` 两边都会改，**谁后合谁重录**。
## 2026-12-01T03:30+08:00 第三笔落定 + D-1201-024 归因收口 + "第二句陈述"这条判据
**优化器第三笔（`lane/opt-array-share @ add0fc478f`，父 = 尖 `ab089c1fff`）**：删掉 `src/stdlib/std/cxx/opt/include/camel/passes/opt/config.h:55` 的 `kDefaultGrowthBudgetNodes = 4096`（第二份陈述），`GrowthBudget::nodes` 归 0（= "没读到预算"，不是第二份默认），`growthBudgetOf` 只读声明默认；声明侧 `opt.cml:579-582`、`std.cml:362-364` **一字未动**。反例有生产者：声明默认 4096→0 ⇒ `inline.plan.toml` 两条红（`consecutive_sync_calls.inline.gates`、`compute_node_size.at_limit.inlined`），撤回后 25/25。读数：`feat/opt` 544/544、`--changed` 344 计划新增红 0、`-AsMerge` 4706/4699/1/6（唯一红是基线 `two_values_of_two_kinds`）。
**这条判据要记住**：那个 C++ 常量**没有读者**（只有定义与结构体初值，`growthBudgetOf` 立刻用 args 覆盖）⇒ 它不是"第二个读数源"，而是**同一事实的第二句陈述**；**正因不被读，漂了也没有任何读数会发现**——这才是删它的理由，而不是给它加自检。
**同类第二处**：`config.h:61 kDefaultConstantBudgetBytes = 8MiB` ↔ 声明 `constant_budget: int = 8388608`，**这一处有读者**（`generic.h:48/141` 的默认实参）⇒ 更该收，已排下一件；`opt.cml:529` 的 `4096` ↔ `config.h:27 kMaxInlineOwnerNodes` 先不动（要先判"传参回退"还是"声明默认"）。
**`D-1201-024` 收口（+7 次分配）**：前提两棵二进制复现（68→75、`with_grad` 9→16、`inside` 54→61）；**归因到函数级即够**——**+705 次分配、50 个调用点**，集中在 `GraphDraft::refreshOperRecord`（每次刷新重建函数类型：`intern` +108、`frozenParts`/`partsOf` 各 +52、`addNormArg` +48、`vector<string>` +48）与 `facts::Store::obtainValue`（`takesNoOrder` 每节点走一次 arrange：+56/+49/+28/+28），另有 `EdgeChecker::run` +30（校验一开跑就先造，多余型）。**"那 7 条一一对应到哪个 site"判为做不到**：整进程样本同树两次差 2153（编译期哈希序/临时名不确定）、`with_grad` 的算子入口符号不在栈上 ⇒ 不要求 gdb、不给 shim 加窗口、不建第三棵树。**结论句**："行为变化已归因到机制（draft 每次刷新重建函数类型 + arrange 分析每节点走一遍），+7 是其中一片；未做到逐 site 对应。"
## 2026-12-01T04:10+08:00 后端布局读数底（B2/B3，截稿后动，这里只记读数与判据）
**B2 帧布局**：帧 = `Frame` 头 + 连续槽区；唯一分配点 `GraphDraft::allocateRuntimeSlot`（`draft.cpp:2750-2769`：槽 0 保留 `void`、槽号=表长、`never` 也占 void 位），槽类型表编成 `TupleType` 挂 `FrameLayout::runtimeDataType`（`frame_layout.h:49`），`frameSize() = sizeof(Frame) + sizeof(slot_t)*size()`（`graph.cpp:3318-3321`）。**今天一个区域带 k 个值只占一个槽**：LOOP 的元组状态在 `stateComponents` 下已经"每成员一个槽"（`ExecLoop::stateCount/stateSlots`，`exec_plan.h:149-154`；判据 `planStateComponents`，`exec_plan.cpp:158-249`），**真正缺这一手的是 BRCH/JOIN**（JOIN 值只有一个槽，`builder_control.cpp:2631`、`branch_draft.h:252`）。读数：`reads_one` / `reads_outer` 的 `frameSlots` **都是 13**（1 保留 + 8 PORT + 2 BRCH + 2 JOIN）⇒ 两值两类今天不多占槽（正是 B1 那只用例的要害）。**两处未定位、不凑数**：`sizeof(Frame)` 无出处；`ExecLoop::stateSlot` 的分配点不在那 5 个调用点里。裁定：**截稿前不加仪器**（`--trace frame` 记 backlog：`trace.cpp:15-20` 加一行即可）、对齐按"无额外要求"（`taskflow_frame_pool.cpp:176-200` 只按 `frameSize` 算 `chunkFrames`）、**BRCH 用新开 k 个连续槽**（与 LOOP 同一条规则，不借臂内槽）。后果写死：批式 `allocateRuntimeSlot`、`frameSize` 变大、`retype.cpp:257-270` + `draft_clone.cpp:179/370/542` + `draft_undo.cpp:168/222` 四处"槽表 = 类型表"一并对齐。
**B3 多输出 `If`**：**导出层不缺**——`evalSymbolicAggregateBranch`（`exporter.cpp:278-290`/`:4613-4692`）逐叶摊平 → `emitter_.nodeN("If", …, selected.size())`（`:4683-4688`）→ 重建聚合；拒绝只有四类（臂产出函数、两臂叶子类型/形式不同、臂产出 int 数组、递归/Where 形状不一致），逐条有原文。**缺口在"值的位置"**：原地更新只认"直接或经 `GATE` 绑 `var` 形参"（`draft_writes.cpp:144-181`，`isVarArgument:100-111`）⇒ 装进元组/经 `ACCS`/两臂 `JOIN`/跨区域一律退回造新值（降级实例 `draft_inline.h:72`）——**B2 的"成员即槽"正好把这三行从"不可写"变成"仍是同一个位置的 k 个槽"**，这是 B2 与 B3 的接点。
**优化器对多输出 `If` 的覆盖**：`rules::simplify` 的本体是 **`src/stdlib/rules.cml`**（516 行；规则关键字是 `export rule`，语法 `:69`），C++ 入口叫 **`simplifyGraph`**（`generic.cpp:1994`，`:2095` 点名；`strict` = safe_fp），Camel 侧 `opt.cml:381-388`；**37 条规则对"臂产出多值"零覆盖**（查 `tuple|accs|fill|join|branch|If` ⇒ 0 行）⇒ 准确说法是**"无规则可用、一个节点都不改"，不是规则改错**；缺三类：`ACCS(FILL(…),i)`、`ACCS(JOIN(a_i,b_i),i)`、条件已知时分支常量化。`mergeOutcomes` 的 `unsupported` **只约束递归路径**（`:2162` 在 `evalLoopBody` 内），普通分支另有 `:4662-4672` 两条拒绝。
**两条通用判据**：①**"查不到实现先换名字再下结论"**（按 C++ 符号搜 `rules::simplify` 只命中注释，换 `rules.cml`/`export rule` 才落到本体）；②**"无规则可用"与"规则改错"要分开写**。
## 2026-12-01T05:00+08:00 B2 验收清单（`D-1201-039` ③ 追加一条）
B2（区域状态从"一个元组槽"改成"成员即槽"）的验收，除既有四条（LOOP/BRCH 同一条规则、`frameSize` 与四处"槽表 = 类型表"站点一并对齐、无额外对齐要求、`reads_one`/`reads_outer` 的槽数读数）之外，**再加一条**：
 · **删掉 B1 为"元组值被分支携带"加的臂内物化，并给一条读数证明删了**（同一个程序、删前删后同一输出）；`desc` 里留"此处物化在 B2 之后删除（`D-1201-039` ③）"。
**理由**：那次物化是"成员即槽"落地前的临时代价，展开不因能跑而搁置。
## 2026-12-01T07:00+08:00 优化器"两份实现各写一个数"全表（只读扫描，未改代码）
**第三种形状被扫成一张表**（`opt.cml` 全部数字字面量 × C++ `opt/**` 常数与读者；45 个顶层 + 12 个子目录 `.cml`）。
**A. 同一判据两份实现、两边都没有声明可读（是）**——三行是同一判据（内联决策的两份实现）：
 · `opt.cml:529` `compute_size(c) <= 8` ↔ `config.h:43 smallSubgraphMaxComputeNodes = 8`（读者 `engine.cpp:185`）；
 · `opt.cml:515` `(calls - 1) * copy_cost(c) <= 256` ↔ `config.h:46 duplicationBudgetNodes = 256`（`engine.cpp:1184`）；
 · `opt.cml:529` `len(nodes(g)) + copy_cost(c) <= 4096` ↔ `config.h:27 kMaxInlineOwnerNodes = 4096` → `:49 maxOwnerNodes`（`engine.cpp:1170`，超限 `InlineDecline::OwnerSize`）。
 · **用法一句：收的时候按判据成组收，不按数字收**——只收 `4096` 会留两条腿。
 · **哨兵**：这三行有对拍（`cxx_isolation.inline_figure1.by_cpp` ↔ `.by_camel` 逐字段比 `stdout_normalized`，`test/plans/feat/opt/cxx_isolation.plan.toml:500-532`）。
**B. 声明默认 ↔ C++ 配置默认（growth/constant 那一族）**：
 · `opt::saturate` 的 `rounds = 6` 两处**都是声明**（两个遍各自的）⇒ 不是第二份；
 · **`settle_runs = 32` 是真第二份且"声明改不到"**：`std.cml:208` ↔ `config.h:218 OptimizeRewriteConfig::settleRuns`（读者 `engine.cpp:1600/1612/1622`）；只有 `std::opt` 经 `settleRunsOf` 从声明读（`opt.cpp:72`、`registration.cpp:55`），而 `devirtualize.cpp:13` / `specialize.cpp:13` / `inline.cpp:15` / `exporter.cpp:5410` **自己构造 config、读 C++ 的 32** ⇒ 改声明到不了它们。**该格没有对拍哨兵**（只验"不收敛会不会报告"，且只看 `std::opt` 那一路）⇒ **截稿后按"四个构造点改成读 args + 补声明"一起收**；
 · `generic.h:158 simplifyGraph(..., size_t maxRounds = 16, ...)`：**当前无读者**（两个调用点都显式传值：`opt.cpp:18` 传 `16`，`exporter.cpp:5446/5727` 传 `kMaxRounds`/`kMaxExportRounds`）⇒ 与旧 `kDefaultGrowthBudgetNodes` **同形的"不被读的第二句"**，但是默认实参，**将来一个不传的调用点就把它复活** ⇒ **删默认、改必填**（一笔小活，已派）；
 · `constant_budget`/`growth_budget` 已收成一处；`optimize` 的"每个 stage 一遍" vs `maxRounds` 16/4096 是**注释写明的已知差异**，不是静默漂移。
**C. 扫过、无孪生**：`random.cml:157` 的 2^62 校验、`rules.cml:58-61` 的精度 epsilon、`analysis/statistics/opt` 的 `< 2`/`<= 1` 元数判据、子目录 `rulesets/*` 21 处核参数 `2`。
**结论**：**今天没有可复现的红**；A 三行由对拍看着，`settle_runs` 没有哨兵（记缺陷）；未扫：`opt` 之外的 C++ 目录与 `src/kernel/` 的常数（要扩表约再半小时）。
## 2026-12-01T08:10+08:00 决策者裁定（`D-1201-044` 二）：三处内联旋钮归"常量预算单一来源"族
**裁定**：`opt.cml` 的 `8`/`256`/`4096` **截稿前不动代码**；但它们**不记成"已知缺陷"了事**——它们是**内联这个阶段的旋钮**，归属与 `growth_budget` 一样：
 · **截稿后改成 `opt::inline` 的 `with` 参数**，**默认值在 Lang 里写一次**（`int` 标量，与 `growth_budget`/`constant_budget` 同形）；
 · **C++ 参照实现的默认值保持与 Lang 相等**，由 `feat/opt` 的逐例比对守住（`cxx_isolation.inline_figure1.by_cpp` ↔ `.by_camel` 已是这道哨兵）；
 · **三处一起收**（同一判据），不按数字收——只收 `4096` 会留两条腿。
**同族待收**：`settle_runs = 32`（`std.cml:208` ↔ `config.h:218`，四个 `config{}` 构造点读 C++ 的 32，声明改不到它们，**且该格没有对拍哨兵**）；`generic.h:158 maxRounds = 16`（默认实参、当前无读者 ⇒ 已派"删默认、改必填"）。
**记录一句话**：**"旋钮的默认值写在 Lang 里一次，C++ 参照靠逐例比对守住相等"**——这是本族收口时的验收口径。
## 2026-12-01T11:05+08:00 `perf-w` 读数重跑：W8 不变、W9 变了；`settle_runs` 收口待办
**读数（`lane/perf-w-readings` 换基 `95268bad7b`，整层 `-Plan all -Tier fast -Jobs 4`）**：`total 5037 / pass 5009 / fail 6 / skip 21`；6 红逐名 = 4 × `benchmarks.rq3.refusal_*`（a8 转正面）+ `transpose_loop_escape.two_values_of_two_kinds.nvm`（基线声明缺口）+ `editview.sec2_log`（**在 promotion 101 表里，不是新红**）。
**W8（两道路 × 五程序、比整行 `GRAPH_STATS`）一字未改、CSV 逐字节相同**：`p1/p2/p3` = `45/55/36` 两道路 IDENTICAL；`svm`/`spectral_norm` 仍报 `rewrite::extract cost=rules::nodes` 的 `PassInternalError`（`graph 'svm_train': sync chain forks at node 5 (kind 11): statements 7; 10`、`graph 'main': … node 6 … statements 8; 16; 24`）⇒ "重跑同结论"成立，**要改的只是基**（`ab089c1fff` → `9033673061`/`95268bad7b`）。
**W9 变了（真读数变化，不是枝的问题）**：运行时算子 **455**（记录 454）、`graph` 声明面 **69→70**、总 **407→408**、`rewrite` **425→426** ⇒ 枝上 `w9-module-operators.csv` 与提交正文"graph 69 against 10"已过时，要按新尖重录。
**W10 三格仍空**（写清为什么空，比填一个看起来对的数好）：10k 字面量在建图时折成 5 节点；10 004 节点加法链上 `opt::fold`/`opt::cse` 在 120 s/遍预算内不收敛；`std::cxx::inline` 唯一回话且不改任何东西。
**`.lane` 拿不到（闸门缺口）**：纯 `benchmarks/**` 改动的 `--changed` 选片为空 ⇒ `-AsMerge` 拒（`no rule in test/plan-selection.json matches the 7 changed file(s)`）。**凭证改用整层 `[SUMMARY]` + `[provenance]` + 树 `status` 0**；是否给 `benchmarks/**` 加选择规则归决策者。

### 待办（`settle_runs`，截稿后收）
`src/stdlib/std.cml:208 settle_runs: int = 32` 与 `src/stdlib/std/cxx/opt/include/camel/passes/opt/config.h:218 OptimizeRewriteConfig::settleRuns = 32` 是**同一事实的两份**，且**没有对拍哨兵**（`cxx_isolation` 那类逐字段比对只覆盖 inline 上限，不覆盖它）。只有 `std::opt` 从声明读（`opt.cpp:72` → `settleRunsOf`，`registration.cpp:55`）；四个 `config{}` 构造点 `devirtualize.cpp:13`、`specialize.cpp:13`、`inline.cpp:15`、`exporter.cpp:5410` 读的是 **C++ 默认** ⇒ **收时必须四个构造点都改成读 args（并给这些遍补声明），否则改声明到不了它们**。动 `devirtualize/specialize/inline` 语义面，**排在 `editview` 之后**。
## 2026-12-01T02:15+08:00 判：`perf-w-readings` 车"排队超两小时"是**等闸**，不是没人做
**现状**：`lane/perf-w-readings@61669c5f82` 已交回、排在合并位 2 的队里（第三位），**没有 `.lane`**（只动 `benchmarks/cc/perf-w/` 的脚本与 CSV，`test/plan-selection.json` 里没有对应规则 ⇒ `--changed` 选空 ⇒ `-AsMerge` 直接拒，拿不到 `.lane`）。
**为什么排不动**：① 推闸 `merge-batch.mjs` 的 `held = reading.newReds.length > 0` —— 全队读数里那 4 条 `benchmarks.rq3.refusal_*`（`D-1201-046` 的转正面）落在表外，**任何车都被它挡**；② 这辆车连 `.lane` 都没有，只能按"整层读数 + 一句判词"装。
**判**：**不改判、不催办**——它是"闸的口径"在挡，不是车道的错；转正车落尖、`newReds=0` 之后按队列装，判词照旧（"只动 `benchmarks/cc/perf-w/` 的脚本与 CSV、数值与上次读数逐项对照、`src/` 一行未动"）。这条写在这里，免得下次又当"超时未办"报一遍。
## 2026-12-01T02:10+08:00 提醒"合并交回后超两小时"是**假警报**：那辆车早落了

**提醒说的事**：`perf` 事项"合并交回后超两小时（已 2h33m）"。核过的事实：
- `lane/perf-w-readings` 的提交 **已在 `integration` 与 `develop` 上**（`git cherry origin/integration lane/perf-w-readings` **无剩余提交**，即全部 patch-equivalent 已合；`work.mjs` 的 `show` 也写"已在 integration 已在 develop 提交 1h01m 前"）；
- 尖上确实有它的产物：`benchmarks/cc/perf-w/` 的 7 个文件（`w8-field-equality.*`、`w9-module-operators.*`、`w10-gt10k-chain.*`、`alloc-sites-diff.py`）；
- ⇒ **这辆车的合并早就做完了**，超时的是"事项在 `合并` 这一档上停留的时间"，不是"车没被装"。

**为什么它一直停在 `合并` 档**：这个事项的 `branches` 里还有别的枝（`lane/opt-inline-vjp-tag`、`dm/startup-2`），`lane/opt-array-share` 与 `lane/opt-constant-budget` 已随本轮清枝被删（它们早已合进 `develop`，清枝时按"已合且无工作树占用"处理，删前确认过 `git cherry` 无剩余提交）。所以**事项本身没结束**，只是那一辆车结束了。

**判**：**不改判"没人做"、也不催办**——没有卡住的活；提醒的计时口径把"车落了"与"事项收口"混在一起了。**这条写在这里**，免得下次又按"超时未办"报一遍。若决策者要把 `perf` 从 `合并` 档挪走，那是他名下事项的档位，我不动。
## 2026-12-01T02:21+08:00 四段柱窗口读数（工作站 `KOGLER-WORKSTAT`）：**verdict=ok，有效**

**窗口**：`2026-12-01T02:21:00 → 02:22:00 +0800`（仪器自报 `02:20:58 → 02:21:45`），期间只有这一跑。**绑核逻辑 CPU 2**（掩码 `0x4`，包装进程 `HIGH_PRIORITY_CLASS`，`node/python/camel` 全继承）；电源计划**跑前平衡 → 窗口内高性能 → 跑后恢复平衡**（`381b4222…` → `8c5e7fda…` → `381b4222…`，02:24 复读确认）。树 `status` 跑前 0 行（`status_bytes=0`），HEAD `9d9c4b88e6`。

**四段柱（ms，每段重复 4 轮；C0/C1 逐轮交替，每轮独立输出目录）**

| 轮 | C0 read | C0 scalar | C0 train | C0 eval | C1 read | C1 scalar | C1 train | C1 eval |
|---|---|---|---|---|---|---|---|---|
| 1 | 59.0 | 57.7 | 82.2 | 57.1 | **130.4**（冷启动） | 59.4 | 83.0 | 59.6 |
| 2 | 60.1 | 57.5 | 88.0 | 63.1 | 66.3 | 88.9 | 103.2 | 66.2 |
| 3 | 65.7 | 66.0 | 93.3 | 66.3 | 70.9 | 69.0 | 88.9 | 60.1 |
| 4 | 69.3 | 68.8 | 92.1 | 67.7 | 66.6 | 63.7 | 88.1 | 64.3 |

**C2**（`#gpu` on `logits` + `tiles::compile`，同窗同进程 1 次）：`read 71.9 / scalar 69.5 / train 90.6 / eval 67.0` ms，与同窗 C0 逐值一致 `max_abs_diff=0.000e+00`。
**C3**（eval 段导 ONNX → ONNX Runtime，1 次）：**247.5 ms**，`logits_vs_C0=same`、`max_abs_diff=0.000e+00`、`status=ok`。
**等价性**：C0/C1 每轮 `params_vs_C0=same`、`logits_vs_C0=same`、`max_abs_diff=0`；`C1_INVOKE n reuse=1 refused=0 jit_exec=yes`（4/4）。计划 `[PASS] h2.row`，`[SUMMARY] total 1 / pass 1 / fail 0`，`C1_SUMMARY rounds=4 stage_rows=32 problems=0`。

**量具口径（写在这里，免得下次拿它与 Linux 横比）**：`unit=busy*logical(1.5s)`（Windows 无 `/proc/loadavg` 等价量：1.5 s 忙碌比例 × 逻辑处理器数）；`verdict` 阈值 `delta≤4.0`、`peak≤25` **未改**；本窗口 `delta=0.83`、`peak=10.19`。**不与 Linux 窗口横比。**
**一处必须照实读的格子**：轮 1 的 C1 `read` **130.4 ms 是冷启动**（其余三轮中位数 66.6 ms），不与后几轮当同一测量读。
**读数页**：`2026-12-01-h2-row-reading.cn.md`，由车道放在 `docsgen/h2-row-reading` 枝上交回，协调者并进文档枝。柱值**不进任何源码注释或计划**。
## 2026-12-01T03:16:00+08:00 promotion-104：整层干净，`editview.sec2_log` 那条红自己消失了

```
被测尖（起跑钉住） 1eac75ba2188
[SUMMARY]          total 5053, pass 5029, fail 1, skip 21, known 2
新红表（1 条）      transforms / transpose_loop_escape.two_values_of_two_kinds.nvm / assertion / verify_ms=41.1
判词行              [camel-remote] tree exit 1 (transfer 3.3 s, wait 0.0 s, build 30.3 s, plan 47.9 s, load (min 1m) 12.57; total 83 s)
[records]          2026-12-01-promotion-104: 5053 cases, 1 red, 0 new
develop             1eac75ba2188（promote.mjs --ff-only，未手推）
```
**要点**：翻红的是 **`editview.sec2_log`**——`-103` 表里有、`-104` 表里没有 ⇒ **这一族车（`editview-c-m1`）落尖后它自己好了**。这是"读数消失"，不是"被当已知放过"：本趟 acknowledged 的两条 known 是 `compositions.grad_vmap_f.fvm` 与 `probe.editview/editview.generic_block`，与它无关。

**一条机制细节（下一轮会撞到）**：`promote.mjs` 只在**发布成功**时把红表落在**记录枝**上，**不并回尖** ⇒ 尖上没 `-104` 表时，`merge-batch` 的 `newestRedTable()` 仍选 `-103`（多带一条已消失的 `editview.sec2_log`）——**偏保守、不会漏新红**。处置：让晋级位把 `record/promotion-104-*` 以 **records-only 合并**并回尖，下一轮就用 `-104` 当基线。
## 2026-12-01T04:15:00+08:00 决策者 `D-1201-056` ④：perf 协议取 B、窗口中间按固定间隔采样

**裁**：提案页的 **B** 认可——**外包一层 harness，`perf-run.mjs` 只加 `--window <evidence.json>`** 把证据写进表与报告；窗口中间**按固定间隔采样**（照 H2 那次 30 个采样点的做法），而不是只在首尾各量一次基准。**冻结后做。**
**已知缺口（提案页 §3）**：`readAnchor` 只在首尾量 ⇒ 中间变忙看不出来；`anchorDrift`（占位 0.2）是唯一凭据。
## 2026-12-01T04:22:00+08:00 插件再点名 4h51m：本事项的现场

**在办、不是停着**：`opt-inline-vjp-tag@9173a9cee5` 已换底并重读（`4731/4724/1/6`，唯一红＝基线）**排队等装**；`docsgen/perf-protocol-proposal` 提案页已进尖（取 B、窗口中间按固定间隔采样，冻结后做）。
**为什么还挂着**：事项里剩下的全部**依赖冻结后**（协议实现、`perf-ratios.json` 落库、两条性能入口择一），而 `stage=合并` 由**决策者**持有——**我不改他的 stage**；现场已两次报他（`D-1201-056` 回执与上一条读数）。
**冻结后第一件**：按 B 写 harness，`perf-run.mjs` 只加 `--window <evidence.json>`；第二件：`perf-ratios.json` 进尖并让闸门读它。
## 2026-12-01T06:05:00+08:00 两件：`opt-inline-vjp-tag` 换底重读（`f3048d7340`）；`perf` 事项死枝名清掉
**`lane/opt-inline-vjp-tag @ f3048d7340`**（1 笔、`+197/−3`、基 `f5979008de`）：`graph.h` 加 `declaresRule()`，让 `opt::inline`（`opt.cml` 的 `expandable`）与 `std::cxx::inline`（`engine.cpp`）**都不内联"声明了规则"的函数**；新用例 `opt/inline/rule_tag_kept.cml` + 计划。`-AsMerge` `7842/4724/1`（**唯一红是基线**）、`-Plan feat/opt` 四后端 **922/922/0**（尖 920 + 本枝 2）；`ast_hashes` 用 `-UpdateAstHashes` 重录（`5049 行, 0 added 0 removed`），非手挑。
**口径**：新计划两条把 `std::nvm` 写死在 args ⇒ `-Backends` 对它不展开（`total: 2`）——**这是计划本义**（比的是两条内联实现的 GIR，必须同后端下比），**不是漏读**。
**`perf` 事项的三个枝名是死的**：`lane/opt-array-share`、`lane/startup2-m1`、`lane/opt-constant-budget` 在本地与远端都不存在（`for-each-ref` 全命名空间 0）⇒ "合并交回后超 6h"那条提醒点的是**已不存在的枝**；已从 `branches` 清掉。真需判的两条：`opt-inline-vjp-tag`（已做）、`dm/startup-2`（7 笔、落后 498、28/28 文件全改过；**交回但需重做**：第⑦笔"安装只检查一次 C++ runtime"已在尖上，其余六笔要按单笔 cherry-pick 评估并重测启动数字）。

## 2026-12-01T06:25:00+08:00 合并卡点：不是 `perf` 的活没做完，是队列过不去
事项在停留上限上（合并交回后超两小时），**原因是合并位过不去，不是 perf 的车道或者车**：
- `varpaths-m1` 那辆（93 文件）在合并位上**重做了 11 次**，两个拦路都不是"重跑"能过的：① **`test/selection/coverage-table.json` 在尖上本身就是过期的**（`coverage-table --check` 在 `53490d21e9` 与合并后的树都红，差异只在 `inputs.files` 的 sha）⇒ `merge-batch` 的 cheap check 在基准与合并后两侧都过不了；② **pre-push 的过程痕迹检查**拒了 4 处注释（`builder.cpp:325`、`callback_write_through_parameter.cml:8`、`masking_transition.plan.toml:47`、`effects_kept.plan.toml:394`，都来自那辆车的提交）。
- 处置：已让合并位**在合并树上 `coverage-table --tier fast` 重生成并随批提交**、把那 4 处**只删过程痕迹**（保留技术原因）另起一笔，然后正常推。**根因报决策者**（生成表过期是系统性问题，归元层）。
- `perf` 的车（`opt-inline-vjp-tag`）与读数都齐，**在队里等位**，不重做、不重读。

## 2026-12-01T06:55+08:00 停留超限说明（`perf` 事项，`stage = 合并` 已 7 小时余）
这一格卡在**合并队列**，不是没人做、也不是方案变了：修法在 `lane/fvm-value-return`（两笔）上，**读数已齐**（`perf_fib_smoke.opt.{fvm,jit}` 与 `.opt_twice.{fvm,jit}` 四条 `47/7 → 54/0`；`budget.spent_is_not_a_fixpoint` 复核 `6/6`），**已排进合并位下一批**。之前的等待全部在合并吞吐上（今晚合并位在 `varpaths-m1` 上重试了十余次、又被生成物缺口挡了一次）。`stage` 保持 `合并`，落尖后由晋级整层核这四条。

## 2026-12-01T07:5x 停留超限的处理：车都交回了，位置在合并队列里

插件报 `perf` 事项超停留上限（合并交回后超两小时）。核对：**没有一条是"没人做"**，都卡在合并队列的深度上：
 · `lane/multi-backend-records @ f114d8065f`（perf 最后一条车）——已交回、已换底、`-AsMerge 9/9/0`、自检 16 checks，**在合并队列第 5 位**；
 · `lane/fvm-value-return` 的内容**已在尖上**（`seat-merge-1` 的整层读数里 `feat/runtime` 38/38 绿、`feat/opt` 只剩那 8 条属别人的红）；
 · `lane/tools-meta-promote @ dfd251ebdb0c`（晋级读整层的 `plans` 计数）在队列第 6 位。

⇒ 本事项**不派人**（再派只会多一条车道去等同一个合并位）；合并位是瓶颈，已把队列总表发给它按序装。

## 2026-12-01T08:3x H2 五段柱的补测脚本进 `lane/backend-speed @ a58b59483e`

`internal/tools/rq2-h2-parts.ps1`（529 行，`-Commands` 从行自己的日志回放 13 条剖面命令、`-Table` 出 §6.4 五段柱；柱高 = 无探针墙 × 剖面份额；缺剖面 `not_measured` + exit 2，绝不写 0）。`-SelfTest` PASS。
`-AsMerge` 是 `exit 2` 但**空选择非红**：`internal/tools/` 被 `--changed` 映射到 `feat/docs_links.plan.toml`（`tier = "slow"`），快层 0 条；先例 `29f633be28` 同形状已在尖。⇒ **该脚本在构建机快层里永远不会被执行**，所以冻结夜窗口第 1 步必须跑 `-SelfTest` 并记 `SELFTEST_RC`。

## 2026-12-01T10:25:00+08:00 插件第三次点名（10h51m）：处置结论 = **不催人、不改方案，卡点全在"决策者持有 stage"与"冻结后"**

**现场（三条，逐条判）**
1. **`lane/opt-inline-vjp-tag @ f3048d7340`（1 笔、`+197/−3`）**：换底与枝面读数早已齐（`-AsMerge 7842/4724/1`，唯一红是基线；`-Plan feat/opt` 四后端 `922/922/0`），**在合并队列里，已判"冻结后第一辆"**。⇒ **它不是在等我们做事，是在等冻结**。
2. **`dm/startup-2`（7 笔、落后 498、28/28 文件全改过）**：**交回但需重做**——第⑦笔"安装只检查一次 C++ runtime"已在尖上，其余六笔要按**单笔 cherry-pick 评估**并重测启动数字。这条**归决策者**（枝是他的），我不动。
3. **事项里剩下的全部依赖冻结后**：协议实现（取 B、窗口中间按固定间隔采样）、`perf-ratios.json` 落库、两条性能入口择一。

**处置**：不改 `stage`（`合并` 由决策者持有）；**不新派车道**（没有空手的活，也没有可催的车）；本轮只把现场写清。**结论：它不是"没人做"，是"能做的都在等冻结"。**

**另记一笔（我的操作失误，已复原）**：这条记录第一次被误写进主检出 `D:\Projects\Camel` 的 `develop` 上（一笔 `0df9b5263f`，只加了这段）。主检出归负责人、只在晋级时快进 ⇒ 已 `git reset --hard origin/develop` 复原（`09678ed8e8`），内容改在本工作树提交。**主检出未被改动**。

## 2026-12-01T19:40:00+08:00 协调者：`perf` 事项的"合并阶段超两小时"告警**不是拖欠**，三条车都是冻结后

插件的 `item-overrun` 说 `perf` 在合并阶段已超 12 小时。实情：这条事项挂的三条枝**都不是可以现在推的车**——
- `lane/opt-inline-vjp-tag @ f3048d7340`：判为"**冻结后第一辆**"（决策者口径），现在推会动优化器语义；
- `lane/fvm-signature-probe @ a39e25cf69`：**冻结后探针**；
- `dm/startup-2`（落后 855 笔）与 `dm/each-syntax-2`（落后 571 笔、11 处冲突，**决策者自己处理**）。

⇒ 事项阶段由"合并"改为**搁置**，理由写在这里；冻结夜（12-03 20:00）之后第一件事按"冻结后第一辆"的顺序排。**这一条不改任何枝、不推任何东西**，只把告警的真相记下来，免得每小时被同一条提醒。

## 2026-12-01 三份并行基准的读数（工作站，清窗、绑核 0-15、High、`SCHEME_MIN`、5 次中位）

**(a) 负责人形状 `merge_sort_blocks`（8e6、叶子 10 000 交 `array::sort`、上层 Camel 递归）**：`fvm -t 1` **1.3572**、`nvm` 1.3424、`prl -t 1` 1.3702、**`prl` 吃满 2.0233（0.67×）**。三段分解：**打乱 0.9543（70.3%）**、叶子 0.2031（15.0%）、各层合并 0.1998（14.7%）⇒ **上限 ≈1.28×**。

**(b) 预打乱变体 `merge_sort_blocks_prepared`（把打乱移出计时窗口）**：`fvm -t 1` **0.6365**、`prl -t 1` 0.6445、**`prl` 吃满 1.2828（0.50×）**，cpu/wall 0.52。三段：读入 0.1622（25.5%）、叶子 0.2986（46.9%）、各层合并 0.1757（27.6%）⇒ **粒度上限 2.55×**（串行地板 0.25 s）。**地板允许 2.55×、实际交付 -100%。**

**(c) `#jit` 叶子**：`jit::compile std::prl`/`std::fvm` ⇒ `JitExecHasNoKernel`（`the back end named no operator`）；只有 `std::jit hot_threshold=0` 跑通：1e6 **6.87 s**、8e6 **72.8 s**（同尺寸 C++ 叶子 1.36 s ⇒ **贵约 53×**）。**`reuse` 读数在树里不存在**，未造计数器。

**(d) 参照复现（`e63772cd84^` = `42d4603427`，冻结产物、那棵树自己的 `merge_sort.cml`）**：`prl` 吃满 0.3341（cpu/wall **2.43**、peak 32）、`nvm -t 1` 0.6884、`fvm -t 1` 0.6865 ⇒ **对 nvm 2.06×、对 fvm 2.05×**。**5× 不复现**；那棵树自己的表（`docs/technical/06_runtime_and_execution.md:162`）记 `merge_sort` **1.77×**，**4.4× 是 `mc_pi` 那一行**。`[prl]` 计数在该版本**不存在**。

**结论（论文口径）**：该形状的 5× 是**结构上不可能**（打乱/读入串行地板）；`std::prl` 当前是**净损失**（0.67× / 0.50×），先要把 0.5–0.67 拉回 1.0，再谈加速。Amdahl（P=8）：5× 需串行 ≤8.57%；当尖 1.34× 反推 f=71.0%；10-14 2.60× 反推 f=29.7%。

### 2026-12-01 端点表（构建机，`benchmarks/parallel/cases/merge_sort.cml`，同一脚本 `Probe5` 口径，只比值）

| 树 | 日期 | prl/fvm 比值（5 次） | peak | 1m load |
|---|---|---|---|---|
| `6ab0e673f8` | 10-15 | **2.24–2.41** | — | 44.9 |
| `42d4603427` | 10-14 | 2.50–2.68 | 8–9 | 30–63 |
| `62cc673afc` | 10-23 | **0.98–1.15** | — | 68.4 |
| `11dce64880` | 11-14 | 1.03–1.17 | — | 49.1 |
| `0534d93e9a` | 11-21 | 1.12–1.17 | — | 27.1 |
| `e63772cd84` | — | 2.47–2.69 | — | 28 |
| `1a9ae29813`（当尖） | 12-01 | **1.34**（1.24–1.39） | 5–7 | — |

⇒ **回退发生在 10-15 与 10-23 之间（era A 之内）**，不是"越过 era A 才低"。同一夹具只换树的拆解把它归到**数据生成（shuffle）的代价**：`shuffle` cpu 在 era A 内 0.241 → 0.853（3.5×），而 `peak` 两端都是 9、`task_graphs` 两端都是 7 ⇒ 切分没变。

**读数纪律（已进 `camel-lane`）**：`cpu/wall` 不能跨时段比（同一夹具 load 79 时 0.88、load 52 时 1.59）；可比的只有同一次运行内的加速比与 `cpu`，且每个数都要带当时 load 与 `[provenance]`。

### 2026-12-01 `#jit` 叶子：能力缺口，不是契约 bug（`D-1201-094 ⑤`）

**机制（三问的答案）**
- `jit::compile` **不生成机器码**，只做重写（`src/stdlib/jit/src/compile_pass.cpp:104-165`，在调用点写一个 `jit:exec` 节点，内核 `jitExecKernel`）；
- 机器码由 **FastVM 通道在图版本第一次被调用时懒编译**（`FastVMSchedPass::ensureJitCodeFor`，`fastvm.cpp:1776-1808`），**挂在图版本上**（`FastVmState.jitEntry`，`fastvm.cpp:86-96`），不在节点、不在 pass 里；
- `std::prl` 看不到：`fastVmRunningPass()` 是 **thread-local**、只有 FastVM 自己设置（`module.cpp:128`）⇒ `nullptr` ⇒ `refuse`（那句 "the back end named no operator"）；hosted 解释器是"只解释、JIT 永远关"的实例；
- `std::fvm` 看不到：它用 `FastVMConfig{}`（JIT **Disabled**），`ensureJitCodeFor` 第一道 `if (!jitEnabled()) return false;`；只有 `std::jit` 用 `makeDefaultFastVmJitConfig()`。
⇒ **`jit:exec` 注册是全的，缺的是一个 JIT 打开的 FastVM 实例**：**能力缺口（没给别的调度器留接缝）**，不是契约 bug。措辞：`#jit` 叶子不能被 `std::prl` 调度。

**最小改法（约 30 行 / 3 文件，排冻结后）**：`makeDefaultFastVmJitConfig()` 声明挪出匿名命名空间 → `jitEnabled()` 加 public 访问器 → `module.cpp:128` 改成"没有在跑的 JIT FastVM 就取一个 thread-local 的"，外加每线程持有者与 `ensureJitCodeFor` 的**进程级锁**（`jitFnOf(graph) || jitCompileFailedOf(graph)` 是 check-then-set，跨线程不原子）。

**为什么冻结前不做（决定性读数）**：`-t 1`、n=2e6 次叶子调用，`std::fvm` **0.16 s** vs `jit::compile` + `std::jit hot_threshold=0` **9.23 s（58×）**；`-vv` 里 "reused its prepared version" **2,000,000 次，一次不落** ⇒ **叶子确实是机器码**，慢在**每次越界约 4.5 µs**（取帧 + 根集 + `RunScope`，`SYS 3.86 s` 是分配/GC），且**数组操作在机器码里仍走 `invokeNativeOperator`**。
⇒ **"叶子机器码 + `prl` 调度"只有在每次叶子调用有几十 µs 以上的活时才划算**；逐元素 `#jit` 叶子修好接缝也快不起来。

### 2026-12-01 shuffle 卡片排序（第一步落地）与调度器粒度（结构成果）

**⑦ shuffle 第一步**（`lane-backend-speed`）：`shuffleOf` 的 `std::vector<Draw>` + `std::sort` 换成 `radixDrawsByPosition`（8 bit×8 趟、桶内原地分发、≤24 元素改插入排序；排序键用抽签值的 53 位整数），单文件 `src/stdlib/random/operators.cpp +106/−15`。
- **CPU 1.42 → 0.74 s（1.92×）**、峰值 RSS **294 → 263 MB（−10.6%）**（同夹具、n=8e6、`std::fvm -t 1`）；
- **行为逐字节不变**：150/150 seed 全排列 md5 相同（串 `9b2c0b0d75…`）、n=8e6 全排列 `98c69353…`、指纹 `1ed587cd…`、`merge_sort` 输出 `1d9e1b76…`；
- `-AsMerge` 零红；枝 `perf-shuffle @ 14099e116f`。
- **不主张 1.2×**：10-14 的 shuffle 基线是 CPU 0.37 s，而今天抽签路径本身抽 8e6 个二元组就要 0.37 s ⇒ 串行段底座就是抽签；要进 0.44 s 必须第二步 SIMD 抽签（冻结后）。**RSS 1.2× 结构性达不到**（精确排列的排序态 ≥12 B/元素）。

**② 调度器粒度（结构成果）**：`task_graphs` 从 `2^k−1`（n=8e6 时 524287）压到 **`2×workers−1 = 15`，与 n 无关**（两道上限：`forkLevel >= forkDepthCeiling_` 的 scope inline、`taskGraphBudget_ = workers*4+16`；`fanout_all=true` 绕过）；`worthTask` 未动（决策者口径：递归被调仍值得一个 task）、EACH 那半未动、`handoff.cpp` 未动；`-AsMerge 861/538/0`、`feat/para` 0 红。枝 `lane/prl-parallel-fork @ 87e2722d37`，**待区间读数**（验收 ≥5×，叶子 ≥3×/合并 ≤1.2× 只作诊断）。

**叶子的算术**：1024 个块每个只 ≈0.235 ms 的活，而一次 fork（flow+region+提交+唤醒）是毫秒级 ⇒ 以"每层一个 flow"切叶子必然亏；叶子段要 ≥3× 只能走"一个 flow、N 条 chain"的 marked 算子那条路（EACH 车道）。

### 2026-12-01 读数口径改定（决策者 `D-1201-099`，负责人原话）

**所有并行读数一律是程序内 `time::now()` 框住的被测部分**（排序、采样循环……）；编译、读入、数据生成、打乱都在区间外。**全程序墙钟不再作任何判据**，读数页可附一列备查。

适用范围：`merge_sort`（负责人形状与纯递归两份）、`mc_pi`、`monte_carlo`、W4 配方与论文 RQ1 的 `prl` 一列、性能守卫、`D-1201-096` 的三棵树对照（v0.2.0 与 10-14 读程序自己打印的顶层 `MergeSorted … in … seconds`）。

**作废**：之前按整程序墙钟得出的 `2.05×`、`2.06×`、`0.67×`、`2.3×`、`2.28–2.93×` 等加速比**不再引用**，按新口径重量后替换；论文与读数页里写过这些数的地方一并改。

`mc_pi`、`monte_carlo` 若没有程序内计时，各补一份计时变体（与 `merge_sort_blocks_timed.cml` 同一写法，先用已知时长的忙等验一次计时），原程序不覆盖。

**验收不变**：负责人形状吃满线程，区间上 `prl` 对 `fvm -t 1` ≥ 5×。

### 2026-12-01 三棵树对照（`D-1201-096`）：5× 的参照是 10-14，不是 v0.2.0

全部按 `D-1201-099` 口径（程序内区间；墙钟只作备查）。工作站，绑核 0-15（pin 回读 True）、High、`SCHEME_MIN`、电源计划前后回读一致，各自清窗（v0.2.0 55 s load 6→26；10-14 105 s 4→19；今天尖 105 s 6→14），5 次中位，两腿非计时输出逐值相同。

| 版本 | 执行器 | 区间秒 | 整进程秒（备查） | cpu/wall | 区间加速比 |
|---|---|---|---|---|---|
| **v0.2.0 `edac8477aa`**（1e8、叶 1e6，程序自打 `MergeSorted 100000000 … in X seconds`） | `std::nvm -t 1` | 9.76 | 12.01 | 0.99 | — |
| | `std::prl` 默认 | **9.66** | 11.89 | **1.00** | **1.01×** |
| **10-14 `42d4603427`**（同一份用例、同一行） | `std::nvm -t 1` | 9.08 | 11.07 | 1.00 | — |
| | `std::prl` 默认 | **2.11** | 4.32 | **3.64** | **4.30×** |
| **今天尖**（8e6、叶 1e4，`_timed`） | `std::fvm -t 1` | 0.4225 | 1.3476 | 0.96 | — |
| | `std::prl` 默认 | 1.1221 | 2.0335 | 0.83 | **0.377×** |

- **v0.2.0 的 `prl` 在这份用例上不并行**：`-t 8` 9.64 s、`-t 16` 9.87 s、`-t 1` 9.85 s，与默认 9.66 s 同水平、cpu/wall ≈ 1.00 ⇒ 线程在、活没分。**它不能当 5× 的出处。**
- **10-14 的 4.30× 是区间口径；按整进程墙钟只有 2.57×**（11.07/4.32）——这是之前读错的那一次（整程序墙钟 + 8e6 的 benchmarks 用例，不是这份 1e8 的 test 用例）。
- **今天相对 10-14 要给绝对值**（跨树不比秒）：10-14 区间 4.74e7 元素/秒，今天 7.13e6 元素/秒 ⇒ **慢 6.6×**；区间加速比 4.30× → 0.377× ⇒ 并行效率掉约 11 倍。
- 结论：**严格说 5× 在原实现上从未达到**（连 10-14 也只有 4.30×，对的是那一版的 `nvm -t 1` 底座）；验收仍按 5× 争取，但论文里"历史最好 4.30×（10-14）/ 今天 0.377×"这一对原样写。

### 2026-12-01 cse 的 merge_sweep 改用 Map；fold 的墙在 replace 而不在 opt.cml

**cse（`lane/opt-cse-map @ e9d4e4e5ad`，3 文件）**：`opt.cml` 的 cse 段整体重写 —— 一趟读键 + 一次事务替换。键 = 算子、类型、权限、属性、控制区域号、输入编号（每个输入取"现在还代表它的那个节点"的编号）；`Node` 不是 Map 的键类型（`collectionKeyProblem` 只收 TypeVar/Int32/Int64/Bool/String/枚举/元组）⇒ 键写成带长度前缀的文本、控制区域按"首次出现在第几个区域"编号；计划在**发布图**上算（`id` = `nodes(g)` 的位置），按下标施加到草稿。
读数（主机 load 23–33，只取"120 s 内"，倍率不可引）：duo500（1001 个 `+`）**196 ms**（原实现 >120 s 超时）、duo10000 **1836 ms**、chain10000 **19002 ms**；三者 `GRAPH_STATS` 与 `std::cxx::cse` 逐字段相同（22/36/18/1056、31/54/27/1524、10012/20002/10001/520368）；`cxx_isolation` 27/27。
**坑（记档）**：`len(Map)` 不回答条目数（只有 1 条的 map 读出 8）⇒ 用 `plan_has_hit` 判"有没有命中"会让整趟作废（第一版 26/27 就是这个）。现在 `merge_plan` 返回 `(keep, merges)`，计数停在旁边，计数 0 = 全部停判据。

**fold 的超线性（只报读数，不动代码）**：四档墙 1001 → 292 ms、5001 → 2803、10001 → 9866、20001 → 38250（C++ 同四档 68/323/605/1434），`GRAPH_STATS` 四档逐字相同。扫描**线性且只有两轮**（禁物化 `constant_budget=0`：20005 节点 755 ms、40005 节点 1600 ms）；墙在**逐次 `replace`**：`graph.replace`（`txn.cpp:330`）→ `generic::replaceNode`（`rewrite.cpp:432`），每步复制并重排该节点的控制/同步/顺序邻域；100 次替换在 3608 节点图 304 ms、在 39608 节点图 **35.5 s**（单次代价 ×118）；同一个 C++ 助手便宜 15×/次 ⇒ 还有一段开销在 Camel→运行时→草稿这条路上（精确到项要主机 profile）。
**没有按"只折每片最大常量表达式"去修**：内层节点会留成死节点被剪掉，而"只能出错的常量表达式"即使已死也要被求值并告警、`constant_budget` 的记账顺序也会变 ⇒ 那是改语义不是提速。
## 2026-12-01（下午）

- **`opt::cse` 那辆车落成一处真红**：全量层（尖 `96db47a27a`）11 条红同源——`src/stdlib/opt.cml:266` 的 `apply_plan` 里 `replace(ns[i], ns[to ?? i])` 把**锚定整张图的 exit 节点**也拿去替换，报 `Invalid argument of 'graph.replace': the node anchors its graph and hands out no one value to point at`；同文件 `:382` 的注释自己写着这条限制。修法 = 算计划时不放锚定节点进 `keep`（或 `replace` 前滤掉）+ 补一条"exit 在 `keep` 里"的用例，**改实现不改期望**；12-03 18:00 不绿单件回退。`--time` 对照：`by_cpp`/`by_cpp_jgir` 全绿 ⇒ 红只在 Camel 侧。
- **`len(Map)` 假注释**：决策者撤回那条判据（他把转述的"一条读出 8"当事实），落尖的那句假注释（`e9d4e4e5ad`）**要擦掉**，改由用例钉住语义（`test/cases/compile/collections/map_basic.cml` 金行 `3 true false` / `2 entries`）；`opt` 车道重做那笔一起交。
- **落尖的两处只是注释/金行**：`f8a94a7783`（`opt.cml +11/−3` 与 `ast_hashes` 2/1）已随尖 `a5efb806b7` 落下，不修也不加重 `apply_plan` 那处甲；`pass-as-function-r2 @ 01611c0cce` 被**进程痕迹门禁整辆跳过**（`builder_call.cpp:2233` 注释里带评审页日期）⇒ 去掉日期后重交。
- **JIT 数组算子（1a = `LEN`）**：`byUri` 挂 `:struct/len_arr`、`jitHelperBytecode` 加 `case LEN`（帧槽 `frame->get<Array *>(srcIdx)`、静态区**值转型** `reinterpret_cast<Array*>(staticArea()->data()[-srcIdx])`、编码 `toSlot(Int64)` 照 `__len_arr__` 先例）；`feat/runtime` 两条 SIGSEGV。**已排除四层**：静态区指针类型（`graph.h:925`/`rtdata/array.h:86`）、枚举位置（无区间判据）、`opsize`（`fastops` 非空 ⇒ `operandUnits=0`、`totalUnits=1`）、`emitCallHelper` 前提（`mir_builder.h:715` 只塞 `pc` 与地址）。下一步：留 WIP 提交后跑 `std::nvm`/`std::jit`/`std::fvm` 三条 exit 对照定性。
- **图源四件（`D-1201-109 ③`）派下**：(a) `show` 的出口 `GATE` 三个输入全 NORM、无 CTRL（`main` 的有 `[0|0 CTRL]`）⇒ 按 GATE 卡设计改，并让校验器拒"无 Ctrl 或 >1 条 Norm"的 GATE；(b) 两条导出对 `pow2` 给出不同点边集合（DOT 引用 `N17/N18/N19` 无定义行、jgir 里没有）⇒ 从同一份点边枚举生成 + `N1B` 带 `origin/span`；(c) `var` 声明处两种降低都不生成 `:op/copy`、常量靠"算作被共享"，补跨两次调用原地更新的用例；(d) `camel --help` 补列 `--lowering`。
- **`ssa-var-param-call` 甲交回**：`bcb49eb568`（8 文件 +383/−31，换底到 `0fc870847c` 零冲突）；`arm_cell` 判据 1 由"直接 spawn + 真文件"证实（`arm_cell.cml:40:9`，sha256 `03a5b9a4…861814`，上轮"运行器差异"是匹配串漏了反引号）；判据 3 口径改为"只有臂读族变动"：`refused 97→107 / through 3241→3231`、`internal 3`、`other 1230` 不动，`vararg=23`、`armcell=yes`；`-AsMerge` 3883 条、唯一红是基线 `transpose_loop_escape.two_values_of_two_kinds.nvm`。


## 2026-12-02（夜）

- **old 的平方：索引那一半已落尖**（lane/perf-fold-quadratic @ 83043adeea，合 865178d7ea）。opt::fold 的 `is_written_slot` 改成草稿维持的 O(1) 表查（5 文件 `+183/−8`：`draft.h`/`draft_writes.h`/`draft.cpp`/`draft_writes.cpp`/`graph/read.cpp`）；296 例 `jgir canonical=true` 的 `cmp` **differ=0**、`feat/opt` 1222/553/0 前后一致；`20001/10001` 的比值 **3.88× → 3.14×**，仍未达 2.5×——作者如实报为 fold 骨架自身成本。
- **worklist 两版都输**（这是本班最贵的一次证伪）：先按 `D-1201-084` 做"每轮只问上一轮折掉节点的 users"，四档 user CPU `0.33/5.51/25.93/135.91 s` 对比基线 `0.14/0.54/1.36/4.27 s` ⇒ **慢 2.4×–31.8×、比值 5.24× vs 3.14×**；换基到带索引的尖重跑仍然输。判词：**代价不在轮数，在 `users()` 在草稿上是线性的**（`fold_pass` 每折一节点问一次，`usersKernel` 要读 `normUsersOf`/`withUsersOf`/`ctrlUsersOf` 三份表再排序去重）。已授权把 `users` 做成 O(度数)（随 `replace` 增量维护，**不是缓存/记忆化**，`opt.cml` 里不许加缓存），仍不过就如实报"压不过"。
- **途中挖到的真缺陷：草稿上没有判活查询**。折到一半抛 `Invalid argument of 'graph.kind': the node is not in its graph`（`opt.cml:406`）：`kind`/`inputs`/`users` 对已折掉（不在草稿里）的节点**一律抛**，而 frontier 里必然含这类节点。修法 **只加不改**：`alive(n)`（`graph/read.cpp` 的 `aliveKernel` 走 `draft.header(id) != nullptr && draft.alive(id)`、冻结图恒 true、**不经过 `viewOf`**；`graph/module.cpp` 两张表各一项；`graph.cml` 导出并写文档），**`kind` 语义一字未动**。读数：加之前抛错 rc=1，加之后同一跑 rc=0、`opers 1002→1`、`chain2 2→1` ⇒ pass 真在折。
- **区域端口的孤立端口在内联器修好**（`lane/perf-region-port-orphans @ b766c0b834`，合 `c7e50cc9c3`）：`src/kernel/runtime/draft_inline.cpp +39`，`inlineCallableInDraft` 清掉**每个克隆出来的、没有草稿表声明也没有人读的 PORT**（有读者的仍留到 commit 的按名拒绝）。`std::opt std::cpp` 的复现 rc=1（466 B）→ **rc=0（5,326 B）**；`a4` rc=1（1,719 B）→ rc=0（250,715 B）；两者跑出 `16` / `623530`，与 `std::fvm` 一致。`feat/opt` 996/0；非 opt 的 `jgir` 逐字节相同。
- **两条被否的路线（记档）**：① 在 dce 里删端口 ⇒ `feat/opt --tier all` 出 2 条新红（`progen_check`/`progen_seed_4`，`CRASH exit -6`，`the callee declares 0 closure node(s), but the closure tuple holds 1`）——删掉了闭包捕获端口，**撤**；② `dissolveRegionsOf` 是 no-op（只溶解 Arm region 1/2，`ports 0`、`retireRegion` 0 次、`jgir` 字节相同）——**撤**。
- **fold 的草稿视图是误读**：探针在 `88949010c6` 上显示 `constant_inputs 0→1`，剩的 `opers: 1` 是**锚定节点**（`anchor=true`，`opt.cml:384-386` 写"`replace` 拒绝锚定节点"），`foldable = !is_anchor && !is_written_slot` ⇒ 新建草稿读到的字段逐字相同，**没有草稿视图缺陷**。

## 2026-12-02（报点 10:00 前）

- **merge_sort 的"回退 23%"是我方报点的错**：`4.30×`（10-14 产物 `art-42d46`，用例 `test/cases/para/core/merge_sort.cml`）与 `3.27–3.30×`（今天，`merge_sort_blocks_timed.cml`，`dadfd54e3b` 12-01 才出生）**是两份不同程序的测量，不可相减**。同程序同窗同负载重测：旧用例今天默认 **6.75 s** vs 10-14 **2.13 s** ⇒ **慢 3.2×**，并行因子 **4.24× → 0.97×**（`task_graphs=0`、`cpu/wall 0.99`）；**同一二进制在计时夹具上仍 2.92×**（`task_graphs=63`、`cpu/wall 2.04`）⇒ **不是调度器整体退化，是这份递归被判成不值得并行**（`graphIsHeavy` 假 ⇒ 递归 Call 不进 chain ⇒ `scope.sequential`；顶端只 2 次 handoff、`offered=2/taken=1`、`fork calls=2`、`task_graph_budget_left` 满 128 未扣）。
- **逐层**（`-t 1` 序列路径今天 **更快**：1e8 9.03 → 6.54、叶层 `array::sort` 0.08 → 0.04 快一倍；3.1e6–6.2e6 各层快 2–3×）：旧用例今天 1.535/3.22/6.75（**每层翻倍 = 纯串行**）vs 10-14 0.89/1.18/2.13。**成本八成压在 128 个叶子的 `array::sort`**（128 × 0.04 ≈ 5.1 s / 串行 6.5 s）⇒ 要拿 5× 只能"让叶子真并行"，不是"把叶子再变快"。
- **`-t 8` 慢 3.54× 只在 `leaf=1e4`（800 叶）成立**；`leaf=1e6`（8 叶）时 `-t 8` 反而更快（0.208 vs 0.455）⇒ **叶子粒度是这条判据的前提**。`fanout_all` 8e6 = 1.154 s（比默认快 20%，不是解药）。
- 页：`internal/reports/2026-12-02-merge-sort-layer-comparison.cn.md`（9,301 B / 111 行 / `sha256_16 1005CAB531AC2F06`）；两坑：旧产物要 `<root>\libs` 进 `PATH`（`0xC06D007E`），且**那个 `libs` 只能给旧腿**，否则新 exe 装旧 `libcamel.dll`。

## 20:06 性能上界窗（prelim，非静窗）：五格全到，两条 1.0001 级、三条 8–64 倍

- 量法：`bound = T1 / T_serial`，五条各起一次进程、每条打印自己的 `BOUNDS` 行；绑定 `cmd /c start /affinity 4 /b /wait`（逻辑核 2/28），Release。
- 窗 `2026-12-02T20:06:22.4916734+08:00` → `20:06:23.7401845+08:00`（1.25 s）；`load` 13% → 7%（`Win32_Processor LoadPercentage`；**Windows 无 loadavg，`os.loadavg` 恒 0 不可当 1m/5m/15m 读**）；`other_camel = 0`（另有 19 个别的车道 node 进程存活但空转）。
- 树 `4e1f8331de` / tree `abe78feef1`、bin 19:12 建（已温；上一轮 190 s 是冷启动编 stdlib 的时间，不是跳过）。

| program | T1 (ns) | T_serial (ns) | bound | segments |
|---|---|---|---|---|
| `markov_chain` | 76 384 600 | 76 374 100 | **1.000137** | 1 |
| `monte_carlo` | 14 145 200 | 1 727 100 | **8.190145** | 1 |
| `mandelbrot_rows` | 172 800 600 | 2 716 800 | **63.604461** | 1 |
| `kfold` | 36 414 400 | 4 555 300 | **7.993853** | 1 |
| `fib` | 196 409 200 | 196 388 200 | **1.000107** | 1 |

- 与 15:39 那五格**不是同一口径**：树 `0e3ba5a957` / tree `279ed91da6`，merge-base `c7671e64`，本树 99 笔、那树 2 笔 ⇒ **是换基、不是回退，只可比量级与形状，不可比 ±%**（`monte_carlo 8.19 vs 7.87`、`mandelbrot 63.60 vs 66.16`、`kfold 7.99 vs 8.06`，两条 1.0001 级）。
- 本窗标 `prelim-not-quiet`（19 个别的车道 node 存活、13%→7%）；**静窗内的三遍判据在 23:25 之后另跑**（`markov`/`fib` 偏 1.0 ≤1%、`mandelbrot_rows`/`kfold` 散布 ≤5%）。
- 产物留 `D:\Temp`（`perf-bounds-2006.csv` / `perf-bounds-spans-2006.csv` / `perf-bounds-meta-2006.json`），**不进车道分支**（铁律 31）。
## 并行格一律用 0xFFFF5555（2026-12-03 决策者定，`D-1202-400`）

- 这台工作站：**28 个逻辑处理器 = 8 个带超线程的性能核（逻辑 0–15）+ 12 个能效核（16–27）= 20 个物理核**。
- `0xfffff` 只覆盖逻辑 0–19 = 8 个性能核的两个超线程 + 4 个能效核 = **12 个物理核** ⇒ 20 线程必然超订（e-size 那次 PyTorch `n=1024` 读到 589.6/614.9 s，对 16 线程 `6.5 s`；Lang 三档 20 线程同样作废）。
- **候选掩码 0x0FFF5555**（不是 0xFFFF5555——它的 28–31 位指向不存在的逻辑处理器，Windows 会拒）：每个性能核取一个逻辑处理器 + 全部能效核 = 20 个物理核。**用前必须实测**：在工作站上用 GetLogicalProcessorInformationEx（或 Win32_Processor + coreinfo）列出每个逻辑处理器所属的物理核与 EfficiencyClass，**按实测算掩码**，映射表进读数 meta；实测与"8 P 核 + 12 E 核"不符时以实测为准。今后所有"并行格"（Lang -t N、PyTorch set_num_threads(N)）都用它，**线程数 ≤ 掩码内物理核数**。
- **论文引用判据**：凡掩码不是"20 个物理核各一"的并行读数（含 0xfffff、0xffff、绑 2,3、不绑核），引用前在实测掩码上重取。
- 读数 meta 必写：掩码原文、掩码内每个逻辑处理器的物理核与 sibling、物理核数、两侧线程数与理由、`OMP_*`/`MKL_*`/`KMP_*` 实际生效值、BLAS 后端与版本、窗口起止与 `load` 序列、外来进程与 PID、电源计划。先各一轮小样确认量级，再正式 3 轮取中位。
## 掩码拓扑实测（2026-12-03 05:12，工作站 `GetLogicalProcessorInformationEx(RelationProcessorCore)`）

- **20 个物理核**：8 个性能核（`EfficiencyClass=1`，每核成对 SMT：逻辑 0/1、2/3、4/5、6/7、8/9、10/11、12/13、14/15）+ 12 个能效核（`EfficiencyClass=0`，单线程，逻辑 16…27，每个一位）。
- **每核取一个逻辑处理器的掩码 = `0x0FFF5555`**（`0x5555` = 8 个性能核各取偶数号；`0x0FFF0000` = 12 个能效核），掩码内物理核数正好 20。`0xFFFF5555` 的 28–31 位指向不存在的处理器，Windows 会拒。
- **由此作废两批**：`0xffff`（逻辑 0–15 = **8 个物理核**）上跑的 16 线程读数、`0xfffff`（逻辑 0–19 = **12 个物理核**）上跑的 20 线程读数，都是超订 ⇒ 全部按 `0x0FFF5555` 重取（Lang 两侧线程 20、PyTorch `set_num_threads(20)` + `set_num_interop_threads(1)`，先小样再 3 轮）。
## 2026-12-06 09:20 协调者：快层逐名比与三条“旧红自愈”的真相

`test-tiers-thin` rebase 到尖后（父 = 当时的尖）跑快层：改前 `[SUMMARY] total: 8946, pass: 5213, fail: 37`、改后 `8961 / 5215 / 34`；逐名比 `only in base: 0`、`only in lane: 15`（全是新 build-skip，entry 5347→5362 与 `skipped by build 78→93` 一一对上）、`verdict differs: 4`。

4 条判词变化里：1 条是新 `NOTCOMPARABLE`（`loadClassOf` 判的环境，不是绿转红）；另外 3 条（`frontend.ast_record_changed`、`headerweight.draft_graph_builder`、`registry.verify_ops`）在 base 上红、lane 上绿，**复跑后确认不是“变绿”也不是 flaky，是 base 那侧读数不成立**：base 对照树没有 origin 引用（`--changed` 退化成读整份记录 ⇒ `1 stale (1 missing)`）、没有编译数据库（`no compile database at …/build/compile_commands.json`）、`out` 软链把 lane 的安装指给了 base（`refusing to measure an install that is not this tree's build`）。因此 `37 → 34` 应读作“改前 37 里有 3 条根本没被读”。

判据：改前 37 里那 3 条要在 `064dcbd815` 上真构建一次、用该树自己的安装重跑，才能与 lane 同口径相减。**两条读数不是一对，就不能相减。**

## 2026-12-06 09:35 协调者：同口径下 34 对 34——那 3 条从来没红过

`test-tiers-thin` 换底到尖后（tip 只比基线多一份重生成的覆盖表），把 base 侧补成同口径：`/tmp/base-20` 加 `origin` 远端并 fetch、删掉指向本枝的 `out` 软链、**真构建**（`npm run build` 857 步；`npm run profile` 的 collect-out 因工具链 `libstdc++` 缺 `GLIBCXX_3.4.36` 失败，把那份放进 `out/latest/libs` 再 `collect-out` 才成，并写出 `build-info.json`）、安装是自己的构建。三条结果全绿：`frontend.ast_record_changed` 150.10 ms、`headerweight.draft_graph_builder` 2.00 s、`registry.verify_ops` 666.05 ms。

三处此前的红各自的原因随之消失：无 `origin` 引用（`--changed` 退化成读整份记录）、无 `build/compile_commands.json`、安装不是该树的构建（先报 `refusing to measure an install that is not this tree's build`，后报 `out/latest has no build-info.json`）。

结论：`fail 37` 里那 3 条是**“没读”**，同口径下是 **34 对 34**——车道两笔既没修红也没造红；15 条新 build-skip 与 entry 5347→5362 一一对上，1 条新 `NOTCOMPARABLE` 是 `loadClassOf` 判的环境。

判据（写死）：**两条读数不是一对，就不能相减**——同构建（含工具链那份 `libstdc++` 的补法）、同安装（`out` 不许软链别人的树）、同 `origin` 可读。

## 2026-12-06 09:55 协调者：性能闸门只留一个判据（交回三分之二）

枝 `lane/release-0-3-0-perf-budget @ 2860b4207a`（基 `6ceb6bf391`，12 文件 +237/−684）。已落：
- **旧基线判红整条链删掉**：`perf-gate.mjs` 1214→920 行，`DEFAULT_BASELINE`/`BASELINE_SCHEMA`/`readBaseline`/`writeBaseline`/`compare`/`--update`/`--baseline`/`--threshold` 与判红段全去，只测不判（0 测得 / 2 用法或拒绝 / 3 测量失败）；`test/perf-baseline.json` 删除；引用面 8 处改净（`check-plan-fields.mjs`、`selftest/run.mjs`、`coverage-table.mjs`、`docs/test-plans.md` 等）；`coverage-table` 重生成后 `--check` 一致。
- **一份判据**：`loadClassOf({load1,nproc,availableCores,anchorDrift})` 同时判宿主负载与锚漂移，返回 `reason: 'load' | 'anchorDrift' | null`（都坏按固定次序取 `'load'`）；`perf-ratio.mjs` 新增 `windowOf(loadBlock,{drift,limit})`、`judge(ratios, table, window)` 改问它；`perf-run.mjs` 删掉自己的 drift 判断，不可比原文 `[perf-run] NOT COMPARABLE (load|anchorDrift): …`、`exit 3` 不变；表头记 hostname / load / 读数树 sha。自检 `perf-ratio: 18 checks, 0 failed`、`load-comparable.test.mjs 13 pass`（新增静+稳 / 静+漂 / 忙+两者都坏 / 读不到+漂 四种输入）。
- 被删判红点三条各一句："原来靠什么判、现在靠什么"（基线中位数+spread → 比值表 `limits.ratio`；`perf-run` 本地 drift 算式 → `windowOf`→`loadClassOf` 的 `reason`；`--threshold` 默认 15% → 没有阈值开关）。

未做两件（等条件）：① `cpu_budget_ms` 退休 46 文件，主线 `test/tools/run-tests.mjs` 须等 `task-751` 落尖——**删字段与删判法必须同一口气落**，半边状态是没人验证的中间态；② 首代 `test/selection/perf-ratios.json` 需宿主安静窗（`load1 < 32`，当时 103.8），表为比值、表头记 hostname/load/读数树 sha，演示用未提交的演示表（不碰用例）。

另：`node scripts/perf-gate.mjs --list` 在尖上本就 rc=2——`test/plans/perf/` 有 10 个计划未进 `PLANS` 分类（`docs_links`、`gc_tools`、`gemm_library_status`、`instruction_counts`、`instruction_counts_load`、`merge_sort_pure`、`reduce_layout_counts`、`rq2_c1`、`showcase_c3`、`showcase_d4`），已报决策者（元层）。

## 2026-12-16 16:05 协调者：从 backlog 收一张比值闸门卡

`C-1204-225` 移入 [worklist-from-backlog.md](worklist-from-backlog.md)：比值闸门只留一个判据（退休 `cpu_budget_ms`、退役 `test/perf-baseline.json`、生成首代 `perf-ratios.json`）。工作树里 `cpu_budget_ms` 仍有 35 处命中（含历史页），`test/selection/perf-ratios.json` 已存在；这两件只说明卡里哪几项可能已落，整张卡的“一个判据”未完成。移入时原日期、来源、内容与判据原样保留。
