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