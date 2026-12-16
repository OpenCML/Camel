# 只有 while 的循环以流交付：恢复结构判定，接 1290 的尾账

## 2026-12-16T15:54+08:00 协调者：阶段

立项，当前阶段：讨论。

## 2026-12-16T15:56+08:00 协调者：要求

- `D-1216-26`：`1412` 解除停格。负责人与决策者按原则定：以流交付、没人消费的重复不执行（规格 §8 Q2）；值是配方，元素计算里的写操作属于还没被要求的计算。
- 照设计彻底改回：只有 `while`、没有 `for` 的 `loop` 一律以流交付（反向 `5ad7dff32f` 加的“位置期望流”判据，回到规格 §1.1 的结构判定），不留任何兼容分支。值被丢弃的 `while` 逐处按语义改成正确写法（要写发生就用到值：`->last`/`fold`/交给 `each`；或改成体为 `void` 的为效应遍历；纯无用删掉），不按改动少挑。
- 按大活排：本事项接 `C-1210-1290` 的尾账，分批落；每批判据 = 受影响层点名跑、转绿、其余无新红；第一批 = 库的 8 处（`opt.cml:103,127,207,230,240,270,274`、`analysis.cml:149`）与 `stream.cml` 那 4 条红（`stream.unfold`/`unfold_fvm`/`unfold_sequence`/`chunks_shapes`，同根的 `take_terminates` 一并；以现尖红表为准）。
- “没人读的带写流要不要给编译期警告”等负责人，先不做。构建经 `camel-remote`、回报 hostname。
- 原 `C-1210-1412` 伞形卡与本事项并账；`lane-loop-delivery` 复用，新枝 `lane/loop-stream-delivery-while-only`（旧枝 `lane/C-1210-1412-stream-delivery-for-loop-loops` @ `68692b4223` 无提交、是旧基、已随晋级入 develop，删）。

## 2026-12-16T16:05+08:00 协调者：要求

- `D-1216-27`（`D-1216-26` 补两句）：
  - **① 负责人定了给警告**：没人读、元素计算里有写的流，编译期给一条警告说明它的写不会发生（`values.cn.md` §3.6 与 `streams-core-spec` Q2 已写，`fsh-dev cbf8fba7b5`；与同步块里没被使用的 `T!` 给警告同理）；**同本事项一起做**，加一条正例一条反例。“带效应的流被消费两次”仍待负责人，不做。
  - **② 迁移法按语义**：那 152 处大多是命令式计数 loop（`loop i = 0 while i < n do { …改外面的 var…; i + 1 }`，如 `opt.cml:103`）；迁法**不是**给它们套 `->last` 让它跑，而是改成在真实迭代空间上重复：`for x in xs` 带状态累积，或 `fold`/`join` 这类；值有人用的 `while` 也顺手判，凡其实在走一个有限空间的一律改成 `for`；真正没有有限空间的（收敛迭代、无尽生成）才留 `while`。
- 定论：`values.cn.md` §3.6 原句“交出流的重复不在此列：它的值是配方，遇到它不跑任何一轮，体里的效应属于还没执行的计算，在消费处发生；没有消费者，这些效应就不发生”后加“这样的流（元素的计算里有写，而它的值没人读）编译器给一条警告，说明它的写不会发生，与同步块里没被使用的 `T!` 给警告同理”。

## 2026-12-16T16:35+08:00 协调者：要求

- **批 1 计划已放行（照做 a–d）**（`lane-loop-delivery` 交来零构建计划；枝 `lane/loop-stream-delivery-while-only` @ `716181d34e`，porcelain 0，未改未建）：
  - (a) `5ad7dff32f` 四文件：`builder_control.cpp` 反（恢复 `deliversStream = !stateTypes.empty() && (streamRecipeSpace || !hasIterable)` 与“while 形式 wherever it stands 交流”的注释；`sequenceDelivery`/`splitStructState` 不动）；`random.cml` 留（现尖值用 `->last_or` 读完，无需回改）；`fastvm.cpp`/`fastvm.h` 留（`requireCallCoversPorts` 与流交付无关，恢复会重新引入合法调用 abort）。
  - (b) 现尖重扫：while-only 570（discarded 156、value 414），**可报语料 discarded 146 = `test/cases` 75 + `benchmarks` 63 + `src` 8**（129 finite&writes / 14 finite&noWrites / 3 unbounded&writes）；另 `test/probe` 8、`docs` 1、root `showcase` 1 单列；旧 152 = 146 + docs 1 + showcase 1 + 旧 `src` 误入 3 + 1 probe，旧 152 口径对账到此为止。1290 尾账现尖：`let/var = while-loop` 绑定 220；过滤后 `len` **56 点**（test/cases 42 + bench 14）、下标唯一 1 点（`linear/loops/state_sequence_struct.cml:19`），按 **46–57 待迁** 记、批 2 以 1290 卡逐文件清单为准。5 例 6 行数组标注、6 个已是 `int..` 的保持。
  - (c) **批 1 = 只改** `builder_control.cpp:5033-5039` + `opt.cml` 7 处（`:103,127,207,230,240,270,274`）+ `analysis.cml:149`（`relax`，`loop for i in 0..len(weights)` 带 `fold` 累积）**共 9 处、8 个库循环**；`stream.cml`/`random.cml`/`fastvm.*` 不改。预期：`compile.stream` 7 红 → 4 绿（`unfold`/`unfold_fvm`/`unfold_sequence`/`take_terminates`）、剩 3 条（`loop_state_consumes`/`map_three_owners`/`take_short_stream`）另因保持；`modules.stream_library` 4 红同根预期绿；`opt.analysis` 保持绿；`opt.camel_passes` 2 红、`opt.camel_optimize` 4 红同名同因保持；`chunks_shapes` 绿保持；若出现编译红→运行红/信号，逐名记 rt/信号归 C-1210-1304/1409，不改期望绕。
  - (d) 批 1 用 **1 次 Release**、点名 5 个 plan 文件（`feat/compile/stream`、`feat/modules/stream_library`、`feat/opt/analysis`、`feat/opt/camel_passes`、`feat/opt/camel_optimize`、`-Jobs 3`）；主机 `88zjwei`；同批首跑若仅编译错允许重试 1 次、不换树。后续批每批 1 次 Release，总上限 7（拆 5a/5b 则 8）。**不整树、不整层**（铁律 27）。
- **裁决**：
  - ① **批 2 按测试文件 bundle 三类**（1290 尾账 len/index + 5 例 6 行标注 + 83 处 test/probe 丢弃 `75+8`），同批分 3 个提交、点名这些测试所在的 plan 文件，使点名计划回到基线（该绿的绿、基线红同名同因）；逐文件列改动前后，不按名字特例。**基准/文档/showcase 的 discarded（63+1+1）与它们那 14 个 len 点归批 3**。
  - ② **警告范围只覆盖 loop/each 交出的流**（正值“没人读、体有写”，反例三类）；**库组合子返回值上的流（回调会写、流没人读）不做，另开卡**（批 5/6 计划里给出范围与卡号，我开卡）；不做“效应流被消费两次”的警告（待负责人）。`stream.delivering_loop_not_run` 这类已绿但会新增警告的用例：逐条列并按其语义更新（该期望警告的期望，不该警告的查判定是否误伤），别悄悄放宽 `expect_stderr` 断言。
  - ③ **落批顺序**：批 1 交回**先入合并队列但不单独落 integration**——翻判据会把未迁的 1290 尾账、5 例 6 行标注、83 处 test/probe 丢弃、benchmarks 63（`benchmarks.smoke` 是 **fast** 层：`test/plans/feat/benchmarks/smoke.plan.toml` `tier="fast"`）当场暴露成新红，落在晋级整层里就是一片新红、挡发布；“其余无新红”也不成立。⇒ 批 1+批 2（+批 3，及批 4 若 `std::cpp`/fvm 暴露新红）在枝上做完后**一起进合并批**；每批仍各自点名读数、各自报告；批 1 交回后你继续批 2（每批先报清单再等照做）。批 4（`std::cpp` 流形参、fvm 交付流 while 的 loop pcs）先核尖上现状，逐项给点名计划与预期红表变化再改。已把此排法报决策者；若他另有打算（如批 1 单独落、暴露面逐族开卡）再调。
  - ④ 每批 `porcelain 0`、不推、不 `--no-verify`/`--force`；构建/读数经 camel-remote 报 hostname。

## 2026-12-16T16:50+08:00 协调者：要求

- **`D-1216-32`**（决策者，负责人认）：批 1 计划认；**落批顺序照默认**——批 1+2+3（及批 4 若暴露新红）在枝上做完一起进合并批、不单独落尖，各批点名读数分别报。
- **改一处：警告的范围按流的类型分，不按“谁造的流”分**：流的资源记在类型上（`streams.cn.md` 第 4 节 `T.. uses …`）；**一个值没人读、类型里有写资源的流就警告**，不论它出自 `loop`、`each` 还是库函数的返回值——只有一条规则，**不另开第二张卡**（撤回 16:35 裁决里“库组合子返回值上的流另开卡”的说法）。
- “带效应的流被消费两次”不做，认。
- 判定因此要看类型里的写资源（不是只看 loop/each 自身在体里有没有写）；正例/反例仍各一，反例覆盖：被消费的写流、无人读的纯流、`for` 有限空间效应遍历等（具体口径批 5/6 计划里写清，含“库函数返回的写流、没人读”这一正例）。
## 2026-12-16T18:07+08:00 协调者：C-1210-1074 的 20 行并入批 2；批 2 首轮读数

- **`D-1216-43` 第 1 条**：`C-1210-1074` 的 20 行/12 族旧 loop 主张**不重开旧卡、并入批 2**（同一主题、判据同批；回执逐条点名转绿/仍红）；车道已确认入批。
- 批 2 首轮 Tier all 读数 283 红：125 与 258 同名同因仍红、98 新 fast、60 slow；`unfold`×3、`walk_state`×2、`cml.print_var_read_before_write` 6 条转绿；新红主要来自批 2 迁移的语法/默认态错误、未迁移旧 while 取值/丢弃循环（random、nn、jit_rounds、captures、macro 等）与嵌套 while 流取外层状态的值错误（triangle 得 0、jit_direct_call 60×/单次）；车道正按语义逐类清并核对 12 族，预计 1 次 Release 重建 + 点名计划复读后交回批 2 读数与逐条回执。批 3 在批 2 后；fold 族在批 1–3 后。

## 2026-12-16T21:35+08:00 协调者：1412 批 1+2 落批 68；批 3 开工

- 批 68（`ec3faa1eef`，21:11:57，4 条：1412/⑤/乙59/task-85）落：1412 批 1+2（10 笔，`93147cd191`，143 文件 +610/−509）进 integration（`is-ancestor` rc=0）。
- 8th Release 补读（`20261216_202959_55224_o2gm`，尖 `93147cd191`，`-Backends all -Tier all`，67 点名计划）：total 3873/pass 3555/fail 271/skip 42/skip-by-build 40/known 4/NC 1/timeout 1/signals 13/re-run 1；`.prl` 全绿（`compile.rulesets` 93/93、`vmap_transform_agrees…prl` 7ebd fail→pass、`vmap*.prl` 全过、无 SIGABRT）；daily-all 62→60 fail；old 13 全红（3 SIGSEGV `simplify.*`、6 SIGABRT 等）；13 signals = 6 SIGSEGV + 7 SIGABRT；`native.random_declaration_import` 超时 24000 ms、`random.basic` NC（load）。**8th Release 超预算记我账**。
- 批 3 开工：换底到落点 `ec3faa1eef`，按原清单（13 slow 红含 3 SIGSEGV、`last/last_or`、GC/VM CALL、`mem_blocks`、`discrete_loop_state`、GC major=0、`gc_block_adopted`、benchmarks 63 等）；先交零构建清单；`compile.rulesets` 的 `.prl` 现已绿（vmap 崩溃另有根因，见 `C-1216-59` task-89）。

- 2026-12-16 22:05（协调者）**零构建归族清单已交（`D:\Temp\loop-stream-delivery-260-zerobuild-family-list.md`）；裁定/R1 批准**：计数口径先纠——new_red 105 与 new_crash 13 重叠 10、并集 108、crash-only 3（`train_step.loss.{fvm,jit}`、`stream_library.values.prl`）；要清零的 red∩crash 唯一工作 = 102 + 3 = 105，另 `plan_counts` 2（C-1216-61）与例外 1（负载）。**13 崩逐条不变量已读**：`gotovm.cpp(491) pcs != nullptr`（#1）、`gotovm.cpp(667) function != nullptr`（#7/#8）、`shaped_operators.cpp(168) object != nullptr`（#13），其余 SIGSEGV 待产出处/最小化；**F1（prelude/stream `last` 消费、空流故障值、源位置）先做**。**跨面授权**：可改 `prelude.cml`、`std/exec/*`、`std/prl/taskflow.cpp`、`std/macro/eval.cpp`、`stdlib/opt.cml`/`analysis.cml`/`stream.cml`、`shaped_operators.*`、`gotovm.cpp`/FVM 镜像、`kernel/facts/*`（13 崩+102 红是 `C-1216-62/63` fix-forward 责任；批 69 落点后先换底新尖再 R1；不碰 `internal/work`、不弱断言、不跑整层）。**A（for/while 外层 var）**：R1 先最小判定；设计句 repetition §2.1 为准（外名读循环开始值；内写外 var 成状态；要最终状态用 fold 或 `->last`）；预期 `for` 也读初值 ⇒ opt.cml/analysis.cml/c0/nested/philox 改真实空间 `fold`/`each`（不切回 while）；`while_var_round_value` ②（点名 §2.1 两句）；attempt 3 snapshot ③（优化器空转错 snapshot）；**A′** 8th all-tier 的 3 条 slow-only `opt.camel_passes`（`cse.after_inline.reaches_the_shape`、`dce.by_camel`、`dce.property`；`by_cpp` 259 已红、`by_camel` 259 绿）指批 2 `opt.cml` 重写本身，R1 加 `opt.camel_passes -Tier all`。**五条口径**：`tools.facts` 先判（符合 while 流设计 ⇒ ② 点名设计句，否则 ③）；`runtime.program_graphs` ② 2→4（点名 program=入口可达图）；`runtime.range_function_value` prl 序先找设计句，有⇒②多重集、无⇒③修 prl；`linear.var_reference` 4 ②（依据 `storage_reuse` call-hop 规则，不冒充设计句）；`jit_framed` ① 迁 for 保留 framed；`philox` 先读 meta，去早停性能回归⇒③修，不扩 timeout。**预算**：R1 1 次 Release + R2 ≤1 次复读（记我账；修完起 R1 前若批 69 已落先换底到新尖）；13 崩清零即报我（262 前提）；慢层 11 + opt.camel_passes 3 + fold/task-84 的慢/里程碑切片一并纳 R1/R2。

- 2026-12-16 22:18（协调者）**批 69 落点 `f7a25c39c0`（6 条，含 task-86 `c02a9d9ff6`）**：R1 起前请换底到此尖（我另发含 docs 批的最终 sha）；你已批 R1 1 次 + R2 ≤1 次、跨面授权见上条。**另**：fold（task-42）`158c147be7` 有 19 个 `src/` 文件（`prelude.cml` +58/−23 等），会在 262 之后换底到你落点尖；你改 prelude 的 F1 时保持局部、非空流 `last` 正常/空流交故障值，别动 fold 家族（`->last` 取状态序列末态按 §2.1 合法）。**再另**：task-94（ByArrayCount）因运行时计数看不到调用方/闭包别名而语义回归，未落，记 `C-1216-64`；与你 while 面无关。

- 2026-12-16 22:44（协调者）**批 3 R2 根因核认 + F5 裁 (B)**：`loops.captures` 四红/261 fvm 新崩不是 task-92 多状态 `last` 布局引入（260 四条即 red；单层 2-state `last`/collect/1-state 都对），是**嵌套循环捕获外层循环状态**：`stream_recipe.cpp` 的 `constructInputSlots`/`recipeCaptureSlots` 只收 graph parameters + state/iterable，没收 `LoopView::externalInputs(false)` 的运行期捕获 → 内层 recipe 新帧把外层状态读成 0 → 内层 0 轮 → `last` 空数组 `Index -1`（最小例 `loop acc=0,r=1 while r<=3 do (acc + ((loop j=1 while j<=r do j+1)->last), r+1)`）。修 writer/reader 同一列表；并核 `train_step.loss.{fvm,jit}`、`var_param.hot_stages_timed_permute` 是否同解；若修后 fvm 仍 SIGSEGV 单查 task-92 `fe5e4ba8bf` 并在 cross-surface 内修。**F5 默认 (B)**：while 写回 + delivering stream 的 state 只含声明头状态（carried var 留 cell），`while_var_round_value` 应回 `[1,2,3]`。R2 ≤1 Release（记协调者账）+ 最终树 `-Check ast-hashes`；崩清零即报，13 卡内崩与 `loops.captures.fvm` 新崩（260 红→261 SIGSEGV）同列。

- 2026-12-17 01:05（协调者）**`if` 为真筛选（D-1217-3）与 task-111 口径**：`for … if … do` 的 `if` 是每轮筛选不是 `while` 别名（`06_expressions.md:663`、`repetition.cn.md:12`、库的 `filter` 同义）：假→不跑体、不交值、状态不推进、继续下一 round；`while` 仍停止守卫。实现：新独立 `LoopFilter` 区域（输入元素+状态、输出 bool、排 while 后 body 前；端口放 body 之后，不动既有偏移）；GCT/plan/runtime（`loopTest`/`loopFilter`）、NVM/PRL `stepLoops`、FVM 带标记 LTST、JIT 回落解释；PRL EACH 路径不动；不是 EACH hack。task-111 预算 ≤2 Release（记协调者账），1 次读+第 2 次仅修正/认证；交回前换底 M（批 70 动过 `exec_plan`/`builder_control`）。**C6**：moved-witness C6a `2eb6a2f55a` 已把 `each_over_stream.cml` 回退无状态形状（AST `12295ee61e12f232`，test-only）；C5/C6a 与 task-111 同批进尖（否则 4 条 `each.over_a_stream_one_round_a_pull.*` 成新红，不在 262 红表也不是 daily-all）；C6b（`re.cml:59`/`str.cml:108`）等 task-111 绿后再加。C-1216-81 卡记此四红。
- 2026-12-17 03:05（协调者）**task-111 5th/6th 读数钉出 `loop_filter` 两层根因**：5th `20261217_030253_64068_9pvp` 四后端 SIGSEGV（空 stdout）→ D1 `graph.cpp liveNodesWith` LOOP 分支漏 filter region result 入根（修 `3d38e1b708`）；6th `20261217_031831_14432_61cn` 变 SIGABRT `graph_runtime_support.cpp(346)` → D2 `ControlRegions` 无 filter 访问器、执行序缺 filter 分区（修 `7a897fe9c8`）；顺带 C-1216-94（`graph_block.cpp:1197-1198` 上界放宽到 LoopFilter）、C-1216-95（`regionkind.cpp kRegionKinds` 补 JoinSegment/LoopFilter）；C-1216-91/97 开卡未派。
- 2026-12-17 04:20（协调者）**L73 落点 `958cc6bb75` → task-111 换底零冲突**（10 笔，枝 `lane/release-0-3-0-loop-for-stream-value @ 8b4759587e`；3a 不在批内所以 `node_kinds.def` 未冲突）；第 7 次 Release 单趟在跑（记协调者账，最后一次；再下一层即停报）；**进批 74**；`de5aad1ab05e` AST-only 笔折进相邻代码提交（树不变、读数照用）。

- 2026-12-17 05:02（协调者）**task-111 终稿 / L74 落点**：合并 `5b2f44e78942`（第二父 `4f5efe0450`）；7th 读数 `20261217_042139_57280_5dgw` 432/420/11/1/0、11 红逐条 = 262 表、0 新红/0 新崩；`loop_filter.*` 四后端绿、`loop_value_stateless/states` 绿、`format.loop_filter_round_trip` 绿、C6a 四条绿；AST 5700/0；树 `af88423b1863`。留卡：C-1216-91（`validateRuntimeRegions` 仍接受非法 ref）、`facts_compare.cpp isControlRegion` 缺 `JoinSegment`（未扩面）；本车道收尾。

- 2026-12-17 05:29（协调者）**263 首次读数的 4 条新红归 C-1216-103（疑为 task-111 的 LoopFilter 分区改动）**：`linear.loops_in_arms/loops_in_arms.regions`（`ARM_LOOP_REGIONS refused: 'then_for' … body region 4 is a region of the body`）、`graph_function.return_in_a_loop_or_a_lambda_is_not_the_blocks`、`rules.accuracy_scalar_{expm1,log1p}_rule`（`builder_control.cpp:5372 gir.loop: a loop that declares states collected no sequence to hand out`，node 11/15）；L74 内 `branch_arms.cpp`、`builder_control.cpp` 只被 task-111（`5b2f44e789`）改过；`arm_loops.cml`/`accuracy_scalar_target.cml` 未改。task-111 已收（L74 `5b2f44e789`），4 红带卡发布（263 已发）、候派修（建议优先，含 LoopFilter region kind 与 loop 声明态复习）。
- 2026-12-17 06:20（协调者）**C-1216-103 已修交回**：`lane/loop-stream-delivery-c1216-103 @ c333446f66b3aec7b91173c728ec0d42bdacd2b0`（基 L74；`src/compile/src/gir/builder_control.cpp#collectLoopAppends` 去顶部过宽 `|| body->returned` + `test/plans/feat/linear/loops_in_arms.plan.toml` 期望句补 filter，2 文件 +1/−1）；读数 `20261217_060709_25612_ukha` 16 计划 670/640/29/1/0：4 条 263 新红返绿、`loop_filter.*` 四后端绿、29 红逐名在 263 表、**0 新红/0 新崩**、AST 5709/0、guards 22/133；等 L75/L76 换底进批 77。**D-1217-3 核**：C-1216-81（取 b）与 C-1216-76 随 task-111 落 L74；263 表已无 `each.over_a_stream_one_round_a_pull.*`。**C-1216-106** 派 lane-streams（`lane/prl-each-c1216-106`，基 L75）。**S3b**：前置只读核（lane-streams）确认 S3a 已落（`0cac7da4b7`；`EachJoin::Arrived` 在）、批 A 迁移未落（`find for`/`race for` 60 处/29 文件；task-98 只清单）→ **裁：迁移另起 `lane/loop-stream-delivery-batch-a` 先落、再 S3b**（删 First/Fastest/旧形/parser），迁移执行改派 lane-streams；S4 已落尖（`ac86611a72`），归属仍待裁（非 S3b 前置）。task-98 的零构建清单仍由 lane-misc 交。
