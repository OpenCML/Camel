# prl-each

## 2026-12-01 立项（决策者 `D-1201-087`）

**为什么立**：负责人新要求——**prl 的测试用例最后要用 `each` 一族的语法写**，尽量排进冻结前。顺序：① 先修回 `merge_sort` 两半串行的回退（`D-1201-083`/`D-1201-086`，最高优先、不变）；② prl 执行 EACH（四种取法）；③ 把 prl 用例改写成 `each`/`find`/`race`；④ 删 `unordered_foreach` 与 `:mark/*_arr`；⑤ 库函数 `find`/`any`/`all` 与列表推导式的糖；⑥ `dm/each-syntax` 的 7 笔逐笔判是否已被取代。

**前一步不绿不开下一步**；第 ② 步的设计与准备与第 ① 步并行。冻结前做到第几步就是第几步，没做完的接着做、不进定版树；**第 ① 步没有商量余地**。

**这一轮的开局**：① 两条车道在跑（加速期参照 + 构建机二分）；② `lane-editview-a` 领 `lane/prl-each-exec`；⑥ `lane-parked-rebase` 领 `lane/prl-each-dm-triage`（判读活，绑 `misc`）。

## 2026-12-01 `std::prl` 执行 EACH（决策 ②）交回

枝 `lane/prl-each-exec @ 7fd3cb9357`（基点 `1a9ae29813`，1 笔）：`src/stdlib/std/prl/taskflow.cpp +460` / `taskflow.h +16`。落点：`buildGraphPlan` 标出"轮可并行"的重复（EACH 且两区不含其它重复、无尾调用）；线性走查在 Begin 事件把它交给 `runEachInBlocks`，按 join 归并——`collect`（各轮写自己位置，不归并）、`keep`（每块私有数组按块序追加）、`first`（最低命中轮，其上的轮不再开始）、`fastest`（CAS 先到者胜，已运行的轮跑完丢弃，**不加取消**）；故障取最小轮；`prl diag=true` 打印 `N of M round(s) started`（这是唯一的轮数计数源，见缺陷 ③）。

**判据**：① `each` 在 `nvm/fvm/prl` 一致 `24/24`（树的 each/find/race 用例 + comprehension 降级 + 四 join 探针；顺序 10/10 精确；效果形态三后端同文）；② `prl -t 8` 64×400000 负载：cpu/wall **4.1**（load 51）/ **6.9**（load 29），`-t 1` ≈0.76–0.98；③ 4096 轮 `find if x>3` 只起 **5–8** 轮、`find if x>3000` 起 3003、`race do x` 起 2、`collect` 控制 4096。

**四条既有缺陷（不在本枝修）**：① 效果形态的 `each/find/race` 回落成 LOOP，而 LOOP over `Range` 被拒（`it iterates over a 'Range'`）⇒ 效果形态的 EACH 轮不可达；② join 跟体形不跟关键字（`find … if mark(x)` → `keep`/`collect`，`race … do pick(x)` → `collect`）；③ `std::profile` 看不见这些轮（`profile.cpp:665` 在非记录线程上提前返回）；④ `state::fetch_add` 在 EACH 体里被拒（branch-arm invariant）⇒ **语言内的计数源今天不可用**，轮数只能从运行时读。

## 2026-12-01 合入 integration（`bda957f9f3`）

EACH 的并行执行（`taskflow.cpp`/`taskflow.h`，+460/+16）合入：枝面 `8 plan(s), 0 red, 0 new`，宿主真建 39.8 s，记录 `.lane` 与无后缀两份都在。这是最干净的一种车形（`builds 1 / 0 red / 0 new / 两份记录都在`），可当模板。


## 2026-12-02（夜）

- **`each` 的体给不出值时不再打死进程**（`D-1202-005 ②`）：原来 `each for x in xs do note(x)` 触发编译期不变量 `builder_control.cpp(3182)` ⇒ **rc=134** `Camel Invariant Violation`。改成点名诊断 `SemanticDiag::EachBodyGivesNoValue`（`rc=1`、位置指向体、help 给"只为效应遍历"的写法），**不再出 Invariant Violation**；`each for x in xs do x * 2` ⇒ `[2, 4, 6]` 不受影响。
- **一处语言面缺口（报决策者）**：决策者那句提示写的 **`loop for x in xs do …` 在当尖不是关键字**——parser 报 `SyntaxDiag::UnexpectedToken: Unexpected 'for'; expected '}'`；本树能跑的"只为效应遍历"是内建 `foreach`：`xs->foreach<func (x: int) { println(x) }>` ⇒ 打印 1/2/3、rc=0（实测）。诊断 help 因此写**能编译的形状**并注明"设计原则里的 `loop for … do` 是同一件事，本树拼作 `foreach`"；要不要补这个关键字归决策者。

## 2026-12-02（夜）：`loop for x in xs do …` 无状态循环头（车 18）

- 枝 `lane/loop-without-state @ 6e59a5c4c4`（基 `53adf1758d`，2 笔 / 11 文件 +116/−33）：`loopExpr` 不再要求状态；`loop for x in xs do println(x)` 能解析、能跑、**值是 `void`**；声明了状态的头一字未动；`loop while c do …` 仍拒（`KeywordAsIdentifier: 'while' is a keyword`）。
- **一处非显然的实现事实（这条最值钱）**：**LOOP 节点本身的值不能改成 `void`**——核里要求它的值等于机器状态（`()` 或携带的 `var`）。第一版把节点标成 `void`，`loop for x in xs do total = total + x`（体里写外层 `var`）立刻报 `Runtime graph 'main' has LOOP node 16: its value is a 'void', the state is 'int'`。定稿：节点仍按状态定型，**程序看到的值另给一个 void 静态值**（`materializeStaticValue(NullSlot, Type::Void())`，只在 `declaredStates == 0` 时用）；核里只放宽"无状态的 for 循环"那一条守卫（`norm.size() < iterableAt`）。**这就是"不为让检查变绿改语义"的正面例子：改的是"程序可见的值"，不是"机器状态"。**
- 读数：`loops` 计划 `-Backends all` 163/163（新 case 四后端全 PASS，`without_state` 33.17/29.36/27.36/44.95 ms）；`benchmarks` 23/23；`feat/linear` 1053 里 3 红全是既有红；与 `foreach` 对跑逐值相同（nvm/fvm/jit 三后端 `[1,2,3]`）；金行 `e83c78fc9b0ea6af ok test/cases/loops/without_state.cml`；`snapshot` 5086 files / 0 not in snapshot；`-AsMerge @ 6e59a5c4c4` 5259 / 2940 pass / 1 fail（唯一红 = `transpose_loop_escape…nvm`）。
- **文档本来就写好了这条**：`docs/language/06_expressions.md` 6.8.6 早有"不写状态：循环的值是 `void`"与 `loop for x in [1,2,3] do println(x)` 的例子——**是解析器落后于文档**，所以这枝只补了生成的语法块（`check-grammar.mjs --write`，否则 `parse.frontend.grammar.reference_in_step` 会红）与 01 引言那一句。
- 待办：`each`-void 诊断的 `help` 改回字面 `loop for x in xs do println(x)`（`lane/prl-each-help-loop-for`，要在车 14 进尖之后开枝）。
## 2026-12-02（晨）：`each` 串行开销 A 落尖、B1 交接

- **A 落尖**（枝 `lane/prl-each-serial-overhead @ 46eae0c529`，合 `e2f77bdab162`，读数 8 plan、0 red、0 new）：把 `each` 每轮的机械开销降下来，`map_light` `-t 1` each/map = **1.52–1.55×**（145 对 94 ms）。
- **B1**（枝 `lane/prl-each-serial-overhead-b`，尖 **`7907b02270`**）：每轮机械 **147 → 120 ns（−18%）**、每算子节点 **50 → 31 ns（−38%）**，`map_light -t 1` 降到 **1.21–1.24×**，`-t 8` each 48–51 对 map 62–69 ms（更快、5 次 md5 全同）。**自我更正一条**：`step.hasRows` 原用 `refProducedAt|refTakesAt`，而 `applyRefEntryForNode` 走 `refActionsAt(position)`（计数句柄 retain/give-back）——用错表会在"有行但两张旧表都为 0"处静默跳掉计数调整；已改成 `!plan->shared->refActionsAt(position).empty()`、与早退条件逐字同源。
- `C-1202-29` 仍是既有缺陷：`k2` poison `-t 8` 20/20 挂、无 poison 5/5 正确；`map_light` **仍未改回 `each`**（要等 ≤1.05× 且 `C-1202-29` 绿）。B2 只做设计 + 一次 ~20 行原型测量。

## 2026-12-02 13:51（协调者，绑车道）

- **经手人：`lane-kinds-oper`**（枝 `lane/prl-each-single-overhead`，5 提交，`4b3cacb1fa` 带边绑定备忘：`fillClosureCallFrame` 复制槽 vs `fillFrameForDirectInvoke` 每轮重读 caller/callee 图记录 ⇒ 每轮调用 161 ns / 每元素 78 ns / 骨架 6 ns）。
- **次序按 `D-1202-073`**：第 1 件 = `each` 单线程调用体开销 **1.47× → ≤1.05×**（推导式切 EACH 的前提，核心队列第 5 件等它）；**B7 执行侧并发**（判据里 execution-path 那条）排在决策者编译侧第 9 件之后，本事项不提前动。
- **等什么**：14:30–15:20 工作站窗做 A/B（`1f99ac9f1d` 基 vs 枝 7 轮 + `serial`/手写 `loop for` 三形状），17:20 后做归并 5× 的 `-t 20`/`-t 28` 并排；**读数窗之外不占工作站**（铁律 22）。预计 15:20 前交出 1.47× 那件的 A/B 读数。
- 已绿的部分（不进判据）：`feat/para`+`smoke` 79/45/0、`feat/linear`+`feat/modules` 2533/1579/0，alias 用例 `a=7 b=0 c=9 len=12000 sum=296094000` 两树两线程数一致。
- 2026-12-02 17:38（协调者）**第 0 片交回**：枝 `lane/prl-each-slice0`、提交 `a5ad0f136e`（基点 `ef319f365a`），只动 `compile.h`/`compile.cpp`/`fastvm.h`/`fastvm.cpp`（+97/−6），`exec_plan.h` 未碰。零行为变化三条：整份 `diag` stderr（72 行/6037 字节）改前改后**逐字节相同**；三形状 × map/each **六个数逐位相同**；`feat/para --tier fast` `total 76 / pass 42 / fail 0 / skip 34`。**清单 2(b)「编码时登记 pc」被证据推翻**（优化器 `rotate`/`erase` 使 pc 漂），按意图改成「优化后按 `loopPayload()` 反查最终镜像」，接口与成员位置照清单；清单的验证程序 `each_vs_map_timed.cml` 只在未并的 `lane/prl-each-single-overhead`，用临时副本跑、跑完删。下一步：换底当尖重跑 `-AsMerge` 后排车。

- 2026-12-03 05:50（协调者） **决策者连出三派（`D-1202-408`/`411`/`416`）**，本事项从"看起来无人经手"变成两格并行：
  - **B7② each 单线程调用体对 map ≤1.05×**（现 1.21–1.24×，A 与 B1 已落尖；原枝 `lane/prl-each-single-overhead` 相对 integration 已无独有提交 ⇒ 从当尖起重做那 16%）。派 `task-680` → `lane-oper-shape-guard`。
  - **B7① Ref 归还按边定**改由我们做完、冻结前完成。枝 `dm/core-ref-giveback`：远端 `c81098871b`（WIP 那句就是规格："打包值的归还在**每个读者**处到期，不是按计划序的最后一次使用"）与本机 `95616ed8e7` **互不包含**（`merge-base e36e0bc57d`；两笔实活 `de04c202ea`/`77c51e40c7` 两边都有）⇒ 以本地为基 cherry-pick 那笔 WIP。派 `task-681` → `lane-kinds-oper`。
  - 设计（车道交、决策者批）：`landingOf` → 递归 `landingsOf`（一个打包值**每个读者铺一条** `RefGiveBack{at=读者位置,count=1,packed=true}`，行仍按位置存、`refActionsAt` 签名不改；`lastUseAt`/`--reuse` 的 `last-use=` 删掉）；字段读（`p.0`）是**读者不是落点**（`passesWhatItReadsOn` 的 `OperShape::Access` 分支，`exec_plan.cpp:968/975-979`）；**两张豁免表在当尖已收成一处** `rowsRunAtRegionExit`（`exec_plan.h:677-679`，`nodevm.cpp:861`/`taskflow.cpp:3087/3454`，由 `77c51e40c7` 引入）⇒ 只保持、不许开第三张。决策者批：**(甲) i**——只跳过 Access 那支、普通读者照铺归还行（ii = "有字段读者的打包值整份不还" = 泄漏，不许）；**(乙) 准加 visited**（同一读者经回边只算一次落点），并补一例"循环携带的打包值经回边读"、三后端同答、`refleak` 不涨。
  - 口径纠正（车道纠我）：`applyRefEntryForNode`（单数）在当尖不存在，正确名 `applyRefEntriesForNode`（`exec_plan.h:681`）；"nvm 三豁免 / prl 二豁免"在 `0f107e8fa3` 上不成立。

- 2026-12-03 05:45（协调者） **B7② 按段拆的结果（`lane-oper-shape-guard`，未改代码）**：harness 口径 `map_call 35.53 ms / each_call 48.43 ms = 1.363×`、`map_inline 1.133×`、`map_heavy 1.046×` ⇒ gap 集中在**调用体**那一档。按段拆（探针、`-t 1`、n=200000、9 轮取 min）：
  - `each_nop 38.9` / `each_inline 124.0` / `each_call_nop 161.6` / `each_call 258.1` / `map_call_nop 90.1` / `map_call 183.1`（ns/轮）
  - 四段 = 骨架 **38.9**（15%）+ 每算子节点 **28.4** + **每轮调用边界 122.7（48%）** + 被调体 96.5（map 侧同项 93.0 ⇒ 两边一样贵、不是差距）
  - ⇒ gap = each 的「骨架+调用边界」161.6 对 map 的「内核+每元素调用」90.1 = **+71.5 ns/轮**（harness 口径 +64.5，一致）
  - **关键**：`std::prl diag=true` 原文 `[taskflow] graph 'round_nop' is serial: runs as bytecode` ⇒ 每轮已走 `handoff_->call` 字节码，**不是逐节点解释**；原线索 `fillClosureCallFrame` 不是这条路径（直接调用走 `fillFrameForDirectInvoke` 的缓存路径）。rdtsc 归因：`executeCallNode` 1004 cycles/轮、`callGraph` 885（88%）。
  - 结论：机械层到不了 1.05×（**要省 55.6 ns/轮（harness）/ 65.8 ns/轮（探针）**），只能靠 A1′（调度器驱动轮）。
- 2026-12-03 05:45（协调者） **实验获批（`D-1202-422`）**：只做"**块内复用 hosted 帧**"、**scope 不许跨轮常驻**（会让 fork/GC 语义变味），止损线 **≥40 ns/轮**（122.7→≤82.7）。**结案口径**：做不到记"差 N ns/轮、卡在调用边界"，后果写明——**map 内核与 `:mark/*_arr` 冻结前不删、two-spellings 顺延到冻结后、不为凑 1.05× 改判据**。

- 2026-12-03 05:55（协调者） **B7② 按结案口径关闭**（`task-680`）：实验未能开始，卡点是结构性的——hosted 帧的**归还点**在 `src/stdlib/std/fvm/hosted.cpp:75-77`（`callHosted` 里 `framePool_.release(result.rootFrame)`），`label_RETN` 对 root 帧只 `return CallResult{result, currFrame}`（`gotovm.cpp:341-343`）⇒ "块内复用同一帧"在 `handoff.h`+`taskflow.cpp` 两个文件里表达不出来；而 `FramePool::acquire` 已吃掉的栈顶同 layout 复用（`frame.h:510-529`）使上限只剩边界的一小段 ⇒ **≈20 ns/轮 < 40 ns 止损线**。**不为凑 1.05× 去动 fvm**（那是 A1′ 设计层，冻结前不碰）。
  **新增硬读数**（同窗 `-t 1`、min/7）：每多一次调用，**each +149.0 ns、map +110.4 ns** ⇒ **EACH 的调用包装比 map 多 38.6 ns/轮**，边界本体 ~110 ns 两边都付；`each_call2/map_call2 = 1.546×`。
  **后果**：map 内核与 `:mark/*_arr` **冻结前不删**、two-spellings 顺延冻结后。`feat/para` 干净绿（`total 88 / pass 48 / fail 0 / skip 40`、`RUN_EXIT=0`、`TREE_STATE=clean`）；`test/plans/feat/linear/loops.plan.toml` 待 07:15 后跑（起错名 `test/plans/feat/loops` 被拒 exit 2、未往宿主发东西）。
  **结案读数（最终稿）**：harness `map_call 35.53 / each_call 48.43 ms ⇒ 1.363×`（`inline 1.133×`、`heavy 1.046×`）⇒ 到 1.05× **差 55.6 ns/轮**；探针口径 **差 65.8 ns/轮**。边界构成（rdtsc 仪器，已回退）：取帧 16% / 填参 20% / 3 个 scope+`beginHostedCall` 24% / `callHosted` 入口 32% / 其余 8%。`check-process-traces --root` 在当尖上 `rc=1`（444 条、scanned 7426 files），树零改动 ⇒ **与尖同红、0 新增**，已记 backlog 待判。

- 2026-12-03 09:45（协调者） **ref 交还（(C) 方案）从"手测三条"升级为机器守卫**（车道 `lane-kinds-oper`，枝 `lane/ref-giveback-per-reader`）。三笔已落（均未推）：
  - `22fe18c914` 链接步**为每条 shaped 指令记下它承载的行的计划位置**；
  - `7724fe608e` 运行后**报告哪些位置没有任何行被应用**（5 文件 +100/−1）；
  - `8912a21470`（本日 A 步）**期望只在"该位置至少一行落在计数句柄上"时成立**（`posSeen / posWithCountedRow / appliedShaped / appliedOperator` 四列分开打）。

  **读数口径（三列分开，这是这条守卫的要点）**：`unappliedShaped = posWithCountedRow − appliedShaped`；`appliedOperator` **只作诊断、不豁免**（否则 `callOperator` 路应用过的同一位置会掩盖 shaped 的漏）。实测 arm `posSeen=3 → posWithCountedRow=2 → appliedShaped=2 → unappliedShaped=0`；绿探针 `5 → 3 → 4 → 0`；arm 箱子读数 `created=2 counted=2 released=2 live=0`（`released=2 live=0` 维持）。

  **两条否定结论（都比原预期有用）**：
  1. **没有"第五个绕过 `callOperator` 的 opcode"**——上一轮"每例差 1/差 2"被 `ROWS_PC` 定性：arm `pos=3` 是 `CONSTRUCT`、探针 `pos=6` 是 `CONSTRUCT`、其余是 `ACCS`，都在已接线的四个之内；差的那些位置**行全在非计数槽**（`isCountedHandle` 合法跳过），所以 `expected` 侧的计数句柄过滤是**必须的**、不是掩盖。
  2. **`appliedShaped` 可以大于 `posWithCountedRow`**（探针 4 vs 3）：形位应用是**位置级**的（会把该位置所有行过一遍，非计数槽被跳过），`expected` 只收"至少一行计数"的位置 ⇒ **两列不要求严格相等**，闸门只问"期望位置有没有被应用过"。

  **未解回归**：`tuple_twice` **SIGABRT（rc=134）**，判为"同一位置被两条路各应用一次 ⇒ 多归还一次"。两次错误尝试已记录，避免再犯：① 全局/`thread_local` "该位置应用过就跳过"——循环里同一位置会执行多次，会漏归还；② 用 `NEXT()` 当"指令 tick"——`NEXT()` 在**指令结束**、形位应用在**指令体内** ⇒ `mark == tick` 恒成立，**永久跳过**（表现为 `appliedShaped=0` 的假绿）。**正解 (B)**：`Frame` 上放"本指令已应用位置"标记，**清除点在"取到指令、未进 case"那一刻**（不是 `NEXT()`），**进入新帧时也清零**；判据 `tuple_twice` `exit 0` 且 `appliedShaped` 非 0。
  **同轮附带发现**：`compileRuntimeGraph` 会把调用方的 `localPcNodes` **repoint** 到版本状态（`compile.cpp:127`）且只在 `--gc-check` 要求计数块时非空 ⇒ **链接步读调用方的 `localPcNodes` 永远是空**（`expected` 恒 0 的根因）；应读 `fastVmStateOf(*graph).nodeAtPc`。`gotovm.cpp` 被 `inspectvm.cpp` 直接 `#include` ⇒ 新增成员函数必须 `inline`。
- 2026-12-04 22:1x（协调者） 清理 D-1204-301：枝 $branch 已删，存档标签 $tag（@ a6c8e2811e）。**删的是枝，不是这件事**：恢复时从标签重开（git switch -c dm/core-one-repetition archive/dm-core-one-repetition）。
- 2026-12-04 22:1x（协调者） 清理 D-1204-301：枝 $branch 已删，存档标签 $tag（@ db3e0ecdda）。**删的是枝，不是这件事**：恢复时从标签重开（git switch -c dm/core-repetition-fixes archive/dm-core-repetition-fixes）。

- 2026-12-08 15:2x（协调者） `prl-each-no-fallback` 交回时，枝上的 `internal/work/prl-each/item.toml` 与我的文档批同改一处而冲突；按铁律 30（工作项记录归协调者写）让车主从枝上移除该文件、只留 32 文件的代码/用例/生成。**它原先写在该文件 `criteria` 里的三条随之丢失，由我在这里补记**（新 pin `425f051a0a`）：
  1. `order-reading`（B7 附）**改判**：判据换成一个能被读到的对象——旧口径（`each` 去 fallback 之后按工作集大小读顺序）随 fallback 失效，改指 `test::region_effects` 的 `overlap=`/`conflict=` 两列。
  2. **已核，别再派一遍**：`each` 去 fallback 的删除在尖上已是 0 命中（`33bc5fdc5a`、`aee19a69e4`、`0x1000C1` 均已空），复核读数 `pass 45 / fail 1`。
  3. **缺陷记录**：`each` 的体给出 `void` 时前端拒绝，与 `docs/design/repetition/README.cn.md:43` 冲突；按 `AGENTS.md` 记缺陷、等语言作者裁，不自行改语义。
  - 补：上面第 3 条**可指到的用例痕迹是"三处"、不是四处**（车主按整批 `test/cases` 新增行扫过核对，材料比原话少一条，不凑数）：
    `test/cases/para/core/unordered_foreach_smoke.cml:7-9`、`test/cases/para/core/unordered_foreach_timing.cml:13`、`test/cases/consistency/attempt/lowest_index.cml:12`——三处头注都写着"设计让 `void` 体的值是 `void`、前端还不接受这种写法，所以这里建好的数组被丢掉"。
    另两笔改写（`test/cases/para/core/map_chunks.cml:55`、`test/cases/para/core/unordered_reduce_sum.cml`）**不需要这条注**：前者每轮给 `x`、后者改的是 `reduce`（体给 `acc + item`），都不涉及 `each` 的 `void` 体。

## 2026-12-10T14:10+08:00 lane-misc：交接

`branches` 里 `lane/prl-each-single-overhead` 改指 `archive/prl-each-single-overhead-68fb0772`：这条枝**曾被推到远端**（全队只此一条 `refs/heads/lane/*`，违反「车道分支不推远端」），今天按铁律 12 收掉；本地留这一份存档枝，账跟着改。

## 2026-12-10T14:52+08:00 lane-misc：读数

`node scripts/work.mjs` 报 "lane/prl-call-safepoint" 不见：本仓无同名 branch、无含该名字的 tag、远端也没有，改不成现存名；账上保留名字，等你判（存档删还是留着当记录）。

## 2026-12-16T21:35+08:00 协调者：task-86 预算与修后复验

- task-86（`lane/release-0-3-0-prl-single-path-p3-rest`）：换底到落点 `ec3faa1eef` 后 1 笔 `7bf7bbc444`（含 TOML 正则修正与 `compile.cpp` EACH body 用 `loopRegionOf(..., EachBody)` 取原子区）；预算：Profile 编译失败算 1、补批 1 次（只跑 `runtime_graph_appended`/`commit_made_no_append`）；Release 1 次编译失败 + 1 次成功 = 2 已用尽，**批第 3 次补充 Release**（记我账）复验 `feat/para` fast。
- `feat/para/plan_counts` 的 `asks_stay_flat.tiny/.large` 红不是本枝（`StreamInValuePosition`，`plan_counts.cml:13`；`4a8b40ce3c`/`dc58e34b58` 不在 259/daily-all 树）→ 开 `C-1216-61`，260 带卡发布（后由 1412 批 3 侧认领）。

- 2026-12-16 21:45（协调者）**task-86 交回完成（`95a5612de8`，基 `ec3faa1eef`，1 笔 23 文件 +788/−58）**：Release 3/3（第 3 次补充 run `20261216_213223_30596_43vx`，`feat/para` fast：127 条 69 pass / 2 fail / 56 skip；2 红 = 已知 `para.plan_counts asks_stay_flat.{tiny,large}` `StreamInValuePosition`，批 68 新红 `C-1216-61`，本枝不修）；`prl.fork_mirror.chains`、`prl.fork_mirror.atomic_lock`、`prl.plan_chains_tail_chain_last` 全 PASS；Profile 2/2（`graphs=12 bytecodes=210 … appended=7`，负对照 `appended=0`，`[load]` 高仅作读数）；最终尖只多一行 AST 记录（`98fc7dfb1341d94c`），`frontend.ast_record_changed` PASS；`exec_pred` slow 5 红均在 daily-all 同名、259 无此名；guards/trace/porcelain/`is-ancestor` 齐；`-NoBuild` 最终尖复跑被拒（slot 被覆盖）停报未加构建。读数绑 `7bf7bbc444`（差一行 AST），进批 69。

- 2026-12-16 22:46（协调者）**新派：261 的 6 条 prl 新红**（`C-1216-65` atomic 5 条、`C-1216-66` each.linear_way）：枝 `lane/release-0-3-0-prl-atomic-reds` 从 `925ec3c696`，1 Release（记协调者账），点名 `compile.atomic`、`consistency.comprehension` + 实改面；日志 `D:\Temp\promotion-261-logs\`。归因首判（merge-seat-1）：atomic 5 首疑 V2 `9ba6835f49`（`state::Ref`→kernel RefBox、`foreign.cpp`、give-back `9948f1e3a5`），次疑 task-86 `6cb9a944a1`/task-89 `89ddd2bb37`/task-84 `ff4f444b90`；`each.linear_way` 首疑 task-86 单线程不再按 serial 分类（`95a5612de8`），计划未随改→若是设计变化改期望引原文；不弱化断言、不回退批 69；与 V2 面若撞（`state::Ref`/RefBox）先报协调者与 `lane-oper-guard` 分工。

- 2026-12-17 01:05（协调者）**task-110 收；task-112 改派**：C-1216-72 `mm.mem_blocks` 复核（task-110，run `20261217_004445_34908_vt3r`，1 Release 记协调者账，complete）：6 条复现（4 后端+`optimized` `99 99 0 true`、`not_available_in_cpp` cpp 拒 stream type）；**撤回"262 绿"**——262 layer-summary 是 fast 层、该计划 `tier="slow"`，262 尖带这 6 条慢层红；根因 `mem_blocks.cml:10` only-while 增长 loop 流交付（D-1216-26/`builder_control.cpp:5033`）+ 夹具未迁；修归 task-95 B。**task-112 A（C-1216-79）撤销归还 task-113**（bug 只在 V3 枝 `82cc506f69`，b798 无该断言）；task-112 只剩 B：零构建钉 C-1216-77（`std::opt` 对 `stream_diff.consumed_in_loop` 崩；`loop_frame.h:294` `openOneStreamConsumption` delivers=true 但 space 非 Stream；inline `draft_inline.cpp:2420-2424` 只 `setNodeDataType`）；不建 Release，钉到阶段/行后另批。C-1216-75 归 task-114（lane-stream-type，与 78 同族）。
- 2026-12-17 04:06（协调者）**task-121 ASAN 根因**：`attempt.library.inline_opt.prl` 退出期 SIGSEGV 是 `__run_exit_handlers` 相位的 heap-use-after-free——`FrameActivities::tables_` 静态表析构 → `WalkActivity::~` → `ActiveFrameStore::~` → `releaseAll` 重入正在析构的表（正常退出不清表；`clear()` 只失败路径）；ASAN plain 3/3 PASS（表空）、`-RunCamel -vv gc_stats=1 stats=true` 1/1 UAF（run `20261217_040641_62756_srd2`）；C-1210-1157 已排除、C-1216-86 与 B 为前置。
- 2026-12-17 04:25（协调者）**修 `1700997bd1`（C-1216-100）**：`frame_activities.cpp` +13/−0（`tables()` 里加同函数静态 `ClearActivitiesAtExit`，析构先 `FrameActivities::clear()`；不动 `TaskflowFramePool`）；修后 Release 38/38 PASS（`.inline_opt.prl` 310.76 ms）+ 同安装单 entry 3/3 PASS（312.88/341.51/315.09 ms，binary `b63f087fe931`）、AST 0 stale；`-NoBuild` 两次 exit 4 是安装被覆盖；3 次 Release + ASAN 诊断 1 记协调者账；**进批 74**；C-1216-86 仍 park（活动残留活到 exit）。

- 2026-12-17 05:02（协调者）**task-121 落 L74 `a3f1998c6d33`**（第二父 `1700997bd1`；`is-ancestor` rc=0）；读数 `20261217_041106_61572_z24d`（38/38 PASS、单条 3/3 PASS、AST 0）；C-1216-86 park 保留（`TaskflowFramePool::release` 缺 `releaseAll`）；本车道收尾。

- 2026-12-17 05:29（协调者）**263 读数核对**：`attempt.library.*` 全无、`loops.compiled.native.*` 全无、`rewrite_function.ordered` 全无（C-1216-84/87/100 的修与 C-1216-101 在 L74 已验）；`turned red` 只 1 条且是 C-1216-49（ledger，归 C-1216-104）；`var_param.hot_stages_timed_permute` SIGABRT 仍为旧 signal 红（不阻发布）；`compile.var_param_function` 旧账。C-1216-77/78 可关、C-1216-100 记 fixed、C-1216-86 留 park（§九）。
- 2026-12-17 06:20（协调者）**C-1216-106 派 lane-streams**：枝 `lane/prl-each-c1216-106`（基 L75 `cd479426af` 推入后）；修 `prl/taskflow.cpp` `runEachInBlocks` 的 `collects` 补 `Position+handsOutARun`（或该形态走线性），读数值验；点名 `compile.join`/`each_spread` + prl 相关四后端、对 263 表 0 新红/0 新崩、AST/guards。**S3b 前置**：批 A 迁移另起 `lane/loop-stream-delivery-batch-a` 先落、由 lane-streams 做（task-98 零构建清单仍 lane-misc 交）。
- 2026-12-17 07:54（协调者）**C-1216-106 已落批 77**：`63f1591395`（`prl/taskflow.cpp` 每轮 106）；批 77 落点 `db380468e1`。
- 2026-12-17 09:18（协调者）**C-1216-108（task-137）在飞**：lane-prl-race 在做；无新读数/无交回。**C-1216-132** 的 PRL 一类（`openRegionOnTaskflow` 建无 `RunPrograms` 的新 pass）与 C-1216-128 症状同族，等 132 的交回。
- 2026-12-17 09:40–10:07（协调者）**task-82 换底 M79 中**（`lane/release-0-3-0-showcase-migration`，原 `ac9defb904`，树 `showcase-mig`），随后 `-NoBuild` 复核 + AST 对齐 → 批 81。
- 2026-12-17 10:20（协调者）**更正**：09:18 行"C-1216-108（task-137）在飞"不实——C-1216-108 是**待裁/候派**（B 案设计目标），lane-prl-race 未在跑；**task-82 换底 M79 + 复读**已发给 lane-prl-each；**task-129 frame-pool** 状态待其报。
- 2026-12-18 03:20–03:45（协调者）清理：`lane/C-1216-62-prl-exit-crash` 已合入 integration（合并 `a3f1998c6d Merge lane/C-1216-62-prl-exit-crash into integration`，在 develop 历史内），本地枝此前已删、无存档标签可核；`branches` 清空，内容在 `develop`。

- 2026-12-18 16:20–17:37（协调者）**W1（PRL Wait）派 `lane-prl-each` 并交回 `e6d57b3a15`**：枝 `lane/release-0-3-0-prl-wait`、树 `prl-wait`、基 `c0ad8a4ac7`；范围=单字节码走法后的 Wait（P=1、每解释器至多 1 个 pending、帧不跨线程、OPER `kArrivesLater`、旧 walker 无 Wait）；`with_timeout` 不进本枝（`C-1216-192`，形状 `T!` + `error('Timeout', …)`）；不动 `exec_plan.h`/`fork_points.*`。**交回**（21 文件，1 笔 `e6d57b3a15 feat(prl): stop and resume the root wait at one operator`）：构建账 3/3（build1 编译失败、build2 自有 wait plan 11/12 形状问题、build3 Release + 全 fast）；点名 wait 14/14、frontend 7/7 绿；全 fast `-NoBuild` 8950 = 187 fail（282 表 181 全在 + 6 条 `-NoBuild` 环境红：`docs.headers/headerweight.draft_graph_builder` 缺 compile_commands、`feat.modules.impl_body_effect_beyond_type` 4 条 + `modules.module_resolution/an_entry_that_names_another_module_is_refused` 缺 `build/test-modules`；build3 fresh 全 fast 里 6 条绿——183 = 181 + `wait.function_value` + `ast_record_changed`，两者点名复跑转绿）；0 代码新红/0 崩/0 超时/0 vanished；moved 0、14 added；AST 5820 行（+5 net）；`coverage-table` 10228 files/8950 cases；`fallback_producer`/`fallback_other` 已实现但无专门用例触达（下一个 PRL 车道补）；回执 `D:\Temp\prl-wait-handback.md`。排位：H 之后、209 之前（286 判词后）。

- 2026-12-18 18:41–18:48（协调者）**W1（PRL Wait）落 `8d5a7f1226`**：树 `prl-wait` 清、枝 `lane/release-0-3-0-prl-wait` 删、tag `archive/release-0-3-0-prl-wait-e6d57b3a15`；merge `43651644cd` p2 `e6d57b3a15`、seal `8d5a7f1226` p2 `2250d74831`；base→tip 21 文件 +1441/−621（21 文件里含 coverage 1172 行）；builds 1/113.8 s、total 406.2 s、host regen 80.7 s；moved 8620→8634 +14 added 全 `para.wait/wait.*`；guards 297/300、84488/85000、layer 22/22、edge 49/49、uri 133/133；trace 4 笔 0 traces；287 紧随晋级。下一 PRL 车道：`C-1216-208`（P2 修）+ `fallback_producer`/`fallback_other` 专门用例 + `C-1216-192`（`with_timeout`，等流 EACH 并发/取首 P4/P5 后）。

- 2026-12-18 18:56（协调者）**`D-1218-60` W1 抽查认**：PRL Wait W1（`e6d57b3a15`）长在单路径上（hosted 字节码、`OPER` 的 `kArrivesLater` 标志、同帧同算子恢复），没有另造走法——认；一处并进 `C-1216-209`：`wait_stats` 计数与 `fvm_*` 同类，Release 不累加、收到 `CAMEL_PROFILE` 下（`lane-exec-unify` 在其 209 枝追加；wait 语义 stdout 覆盖留 Release）。