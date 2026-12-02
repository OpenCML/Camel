# 12-01 18:00 → 12-02 06:00 报点（**00:00 版**；06:00 再覆盖改写一次）

口径：构建机只判对错、计时只在工作站（铁律 22）；每条读数带**命令 / 层 / 树 sha / 机器**。**今晚两次更正都是同一个病**：读数没带树，旧尖的数被当成现状 ⇒ 从本页起，**凡引用前人读数，一律标"在哪条尖上量的"**。

**此刻的账**：`origin/integration` = **`bef07a5268`**（23:56 推的文档合并，只含 `internal/`）；`origin/develop` = **`65497fe266`**（晋级 112 已发布）；主检出 `D:\Projects\Camel` 在 `develop`、`status` 0 行、已快进到 `65497fe266`；`lane/` 未合 **15–16 行**（两个读数时刻不同，**06:00 用同一刻的 `oversight_readings` 定一个数**）；工作树 110 棵。

## 一、`prl` 加速

| 序 | 事项 | 判据原文（节选） | 到了没 | 读数 / 卡点原文 |
|---|---|---|---|---|
| 1 | 有根交接验收（`432d92fa48`） | 开 poison 默认宽度、`-t 8`、`-t 1` 各 300 次，不开 poison 300 次，全部 0 非正确；`prl_handoff_functional` 绿、`gave_up=0` | **部分到** | 已拿到：`prl_handoff_functional 4/4`、`gave_up=0`、抬高上限后 `-t 8` 三次 checksum 全 `7999999`（与抬之前逐值一致）。**未到**：四档各 **300 次**这一半没有一轮完整读数（见"缺窗口"） |
| 2 | taskflow 两处持区等待 | 等待出区、等的值进帧；map 形与 `merge_sort_pure` 各开 poison 300 次 0 非正确 | **到了（收下）** | `D-1201-120 ③` 裁定"已由 P0 顺带满足、收下"；600 次 poison 即它的验收。附：`frame.h:154` 修复（块帧只装"这一轮要读的外部值"+`loop.stateSlot`），Debug `-Jobs 1/8` 与 Release 三读数 `41/26/0`，`concurrent_alloc.prl_fans_out` PASS 86 ms |
| 3 | 递归调用作嵌套 subflow | 深度上限 ⌈log2(workers)⌉+2；叶子段 ≥3×、合并段不慢于串行；同参数 `1e8/1e6` 区间 ≥5× | **未到（卡在预算）** | 上限 `2+log2 → 2+2·log2` 后 `task_graphs`：1e5 **15**、1e6 **127**、8e6 **144**，`budget_left` 129/17/**0** ⇒ 卡点是 `taskflow.cpp:1641` 的 `!takeTaskGraphBudget()`（定义 `:637`、写入 `:1390`）。另：`lane/prl-parallel-nested-subflow @ 5378bc320ec4`（`695/693/0`）是**扣牌**，等裁定 |
| 4 | 循环体有分支或调用就不缩放 | 三档在 `-t 8` 下都不低于纯算术档的一半，逐值一致 | **未到** | `D-1201-119` 已认定旧 `4.70×` 六项条件**齐 2 缺 4**（线程数、分母为 `prl -t 1`、机器/负载/diag/口径未记）；新口径"5 程序 × 默认宽度与 `-t 8` × 分母 `fvm -t 1` 与 `prl -t 1`"等净窗 |
| 5 | W4 按 `timed` 口径重量；RQ1 的 prl 两列用它 | 读数页带窗口元数据 | **未到（表已作废）** | W4 的 `C0–C3` 是**报错耗时**（`exit=1` + 空 digest `E3B0C44298FC`，`wall_ms≈57–61 s`），四行作废、只有 `C4` 有效（`93A9B2B38D0F`）；重测排明早净窗 `pwsh -File D:\Temp\w4-run.ps1 -Only C4 -Reps 10` |
| 6 | `prl-each` 两处缺陷 | 取法跟关键字走；`LOOP` 遍历 `Range` 被拒；三后端逐行相同 | **未到（未接手）** | 夜里没有一条车道在这条上；`lane/prl-each-exec` 相关内容已落尖（存档标签 `prl-each-exec` 在），**但判据本身没有当尖读数** |
| 7 | prl 用例改写成 each/find/race | 改写后加速不低于改写前，逐值一致 | **未到（依赖 6）** | — |

**窗口这一摊（已完成的部分）**：工作站净窗 `ACCEPT 22:47:15`（`cpu avg 5.7% / max 12.0% / free 18.3 GB`；`sha256(16) 6659e4992961752a`、revision `db6b366e65`、`dirty=false`）；`mcpi` **18.157 → 4.323 s = 4.20×**（hits `3926996777` 两腿相同）；`_timed` 两格 **0.27× / 0.28×**，`prl-default` 格标 **待查**（|span−own| 5.4%/9.4%，按规矩不入结论）；**144 格矩阵跑完**（36/后端）；**宽度块没跑**——`widths-v5.txt` 原文 `stopped before running a1/prl-default rep 1 (after 0 run(s)) (MaxMinutes 40, Deadline 23:00)`。

## 二、冻结前缺陷（十项，尖 `160d8167db` 上逐项量过；`bef07a5268` 只多文档）

| 行 | 事项 | 到了没 | 读数 / 卡点原文 |
|---|---|---|---|
| `:25` | 程序里调 `std::run/nvm/fvm` 打死进程 | **红（在修）** | `Maximum recursion depth (0 open calls: the native stack of the thread, 8188 KiB, is full) exceeded when evaluating graph '__root__…'`、exit 1、stdout 无 `42`。修复枝 `lane/pass-as-function-deep-recursion` 已 3 笔（首笔即"执行遍执行传进来的图、不是程序入口"），读数未交回。旧枝 `lane/pass-entry-from-tip @ 1bc790cb09` 的五条目与期望已抄全（四正例 `expect_exit=0`+`stdout` 含 `42`,`ok`；负例 `expect_exit=1`） |
| `:26` | 导出三处 | **绿（①② 按消歧后对象）** | ① `std::gir` vs `std::jgir`：点-only **165** / 边-only **223** vs JGIR **165 / 223** ⇒ 逐项相等；② `canonical=true` vs `=false`：**3595 行 / 72,231 B vs 4753 行 / 114,933 B**，`cmp` 有差（7833 行）⇒ 参数生效；③ `binary-trees model.cml --arg max_depth=2/10`：`rc=0`、72,231/72,232 B、`"canonical": true`、84/64 ms，**无挂死**。**原判据的 ①② 未署程序名**（"7/7"、"405 vs 620" 只在过夜页旧行），本轮归一到 ③ 的对象，页里已写明 |
| `:27` | `std::cpp` 三处 | **部分到（11/12 翻译成功）** | 十二格：**11 出源码 / 1 被拒**（`a4`：`error[RuntimeDiag::TranslationRefused]: Translation pass 'std::cpp' refused the graph: a port of function 'permute' has no value.`）；**b1/b2/a2 都出源码**（我先前报的"4 出 7 拒"是旧尖读数，**已作废**）。**"9 个程序"无出处**（`programs.tsv` 自创建 `4fc6bef7f7` 起就是 12 行），**需要点名**；"输出与 `programs.tsv` 一致"与"c2 链接失败"两半**宿主不可判**（`libstdc++` 只到 `GLIBCXX_3.4.30`，`libcamel.so` 要 3.4.32/35） |
| `:28` | a3 走 `std::opt` | **绿** | 真 a3 = `benchmarks/rq1/matrix/a3_queens.cml --arg n=8`（`programs.tsv:4`）：`std::opt` PASS 256.85 / `std::opt std::nop` PASS 138.88 / `std::nop` PASS 43.14 ms（`3/3/0`）；`std::opt std::fvm` 与 `std::fvm` 的 `exit_code`/`stdout_normalized` 一致（`3/3/0`）。**先前那格"红"是量错程序**（`q_a3_inline_literal.cml` 不是 a3，自身报 `SemanticDiag::NoMatchingFunction`） |
| `:29` | pass 里 `len(Map)` | **绿** | `len_of_map_is_its_items.fvm` PASS 25.49 ms（collections 计划 `113/47/0`）。**定位（不修）：遍里那条不可达**——`Map` 进不了 pass 的 `with` 参数、`graph.cml` 无返回 `Map` 的接口、`src/stdlib/**` 遍里零处 `len(Map)` |
| `:30` | 求导捕获变量 SIGABRT | **绿（当尖不再复现）** | `grad_captured_var_written` 四格（`.default/.macro/.macro.opt/.macro.fvm`，`autodiff.plan.toml:2033-2088`）全 `rc=0`、输出都是 `1\|2\|19.0\|6.0\|2\|6.0`、runner 四行 `[PASS]` 43.85/34.39/165.80/41.52 ms、`296/288/0/7`；`grep 'boxOf\|Camel Invariant Violation\|Aborted\|SIGABRT'` **0 命中**。**正解（计划行绑到图实例）未做**，这是"不再复现"不是"已修" |
| `:31` | fold 超线性 | **未交付：判据在树上不可复现** | 每个替换 `14,270 ns（图 30,003）→ 15,119 ns（图 60,003）= ×1.06` ⇒ 这一条达；整体 **3.72×（修前）/ 3.53×（B 方案，已 revert）** ⇒ **2.5× 达不到**。数的唯一出处 `internal/questions/2026-12-01-night-rulings.cn.md:12`（树 `2571f508f1`，`397.45 ms → 204.94 s`），**无程序、无生成器**（`fold_20001`/`gen_fold` 全树零命中）⇒ 已报裁决 |
| `:32` | cse 重做 | **未开始** | `git grep -c 'merge_key\|merge_plan\|key_field' src/stdlib/opt.cml` → **0**；`lane/opt-cse-map @ c547ce0d4f` 我判"冻结待接手"，仍停在枝上 |
| `:33` | E9 `rc10_seed186` 迁进 `feat/opt/e9` | **绿** | `test/cases/opt/e9/rc10_seed186.cml`：`without_the_pass rc=0 out=0`、`std::cxx::fold rc=0 out=0`（`opt::fold`、`std::opt` 同产物亦 0）⇒ 原 SIGSEGV 不复现 |
| `:34` | 求导库效应次数（`D-1201-106`） | **绿** | 三程序 × fvm/nvm **六格**全 `EFFECT library_writes=1 engine_writes=1`，**无一格 0**；`VALUE` 与 `ENGINE_VALUE` 逐字相同 |

**量测契约**：十行判据逐条做了"对象校验"（`D:\Temp\2026-12-02-prefreeze-measurement-contract.cn.md`）：**5 行钉死**（`:28`/`:29`/`:32`/`:33`/`:34`）、**1 行候选**（`:30`，已按正确对象量）、**3 行不可确定**（`:26`①② 原判据未署程序名、`:27` 的"9"、`:31` 缺复现物）、**1 行对象在枝上**（`:25`）。规矩：**名字不是对象，路径才是**。

## 三、论文读数

| 项 | 状态 | 读数 / 出处 |
|---|---|---|
| 三个计数 | **要改稿（已定）** | 当尖 `export func` **333→334**（`graph` 的 `bit_pattern`，`d73e885997`）、运行时算子 **456→457**（tiles +1 已记、**graph 70→71 未记**）、`OperatorGroup::create` **153 只写"导出的算子组"**。页：`internal/reports/2026-12-01-paper-numbers-copyable.cn.md`（含 `## 23:40 追加`） |
| 矩阵 144 格 | **可引，带树** | 树 **`db6b366e65`** / `sha256_16 6659E4992961752A`（`run_cell.ps1:21` 的 `-CamelHome` 默认值 + 同 sweep 兄弟块 provenance 互证）。**csv 里没有树行**（工具缺一行 provenance，已进 backlog） |
| `mcpi` | **可引** | nvm **18.157 s** / prl **4.323 s** = **4.20×**，`hits 3926996777` 与 `para_speedup.plan.toml:26` 同 workload；**参考机 16.18× 不搬** |
| `_timed` 两格 | **不可引** | `0.27× / 0.28×`，`prl-default` 格标**待查**（|span−own| 5.4%/9.4%） |
| 报告稿 `monte_carlo_pi` 1.5 s | **改稿（单位错）** | 指纹：`3926996777/(50×1e8)×4 = 3.1415974216` 与 `para_speedup.plan.toml:26` 逐位吻合；同行 `speed-up 16.18 over the 1.5 floor` ⇒ **"16"/"1.5" 是加速比与闸门下限被写成秒**（标推断） |
| W4 四行 60 ms | **不得引** | `C0–C3` 是报错耗时，页里有更正注记 |
| 计时盘点 | **乙 5 条重测** | `D:\Temp\2026-12-01-paper-timing-inventory.cn.md`（249 行，§9 最终三档、§10 指纹纪律） |

## 四、SSA（分母 + 树 + 命令）

**`var` 形参写回（方案 A）：判"已在当尖、按新口径实现"，本轮不改代码，交证据。**
```
树：bef07a5268（origin/integration）
命令：node scripts/test.js test\plans\feat\compile\var.plan.toml --tier fast --jobs 4
读数：[SUMMARY] total: 43, pass: 37, fail: 0, skip: 6, back end not selected: 6 (jit,nvm,prl)
分母行：43 例里通过 37、失败 0、跳过 6（跳过全是后端 jit/nvm/prl 未选）⇒ 剩余待做 0
关键例：var.parameter_write_is_the_callers_value PASS 25.49 ms
```
**主证（实现，不是用例）**：`builder_call.cpp:3216-3220` 登记 `pathWriteBacks` / `:3516-3517` 执行写回；`builder_calls.cpp:1084-1095` `writeBackPath`（"the call is the cell's last writer… read takes the version after it"）；`builder_resources.cpp:1060-1085` `addVarParameters`（`Variable` + `ReadModifyWrite`）；**无调用处特化/别名路径**（设计原则 `:198` 已取代旧方案）。引入提交 **`3695ad8cc2`**（2026-11-30），`--is-ancestor` True。旧枝三条逐条核过（`ssa-var-param-call` / `ssa-arm-bindings` 各有 1 笔与本题无关、`ssa-lowering-hang` 无独有提交）。

**其余两件（`copyNodeOf` 按甲删去、分支携带收尾）未动**——按计划页排在后面。

## 五、整层读数

- **fast 层（`b91d84ba76`，收窄车落地后）**：`total 7410 / pass 7388 / fail 1 / skip 19 / known 2`，唯一红 = 基线 `transpose_loop_escape.two_values_of_two_kinds.nvm 99.93 ms`（promotion-112 红表唯一基线红）⇒ **新增红 0**；`check-doc-links: exit 0`；两阶段 `TREE_STATE=clean`。
- **整层（`e1886afacb`，`-Tier all -Backends all`）**：`[SUMMARY] total 16559 / pass 16329 / fail 27 / skip 166 / known 37 / killed 1`；该次抓出的 10 条新红（`ref.foreach_gives_back`×4 等）已随 revert + 收窄车消掉。
- **下一次整层**：12-02 16:00 起跑 `-Tier all -Jobs 1`（含 stress），负载不到 8 也照跑并标负载。

## 六、缺量具 / 缺车道 / 缺窗口

- **缺量具（3 件）**：`:31` 的 `20001` 档**没有复现物**（无程序、无生成器）；矩阵 csv **没有 provenance 行**（`C-1201-05`）；读数记录 `own-reading.mjs` **没有 `config=` 字段**（切 profile 前必须补，否则 Release 读数会满足 profile 判据）。
- **缺车道（2 件）**：**任务板已满 256**（`team_task_create` 直接拒），铁律 19 的"派一条 = 建一条任务"今晚**建不出卡**，派工只能走消息 + backlog；`:32` cse 与 `:27` 的 `a4` 两件无人接手。
- **缺窗口（4 件）**：宽度块（4 程序 × 4 腿 × 3 轮）；W4 `-Only C4 -Reps 10`（定 `T_S/T_1` 那对矛盾数：0.90 vs 1.83）；prl 五程序（默认宽度与 `-t 8` × 两分母）；`fib(30)`/`merge_sort` 三棵树。

## 七、宿主账

- **`w9` 算子普查（当尖）**：产物行 `D:\Temp\w9-operators-at-tip.csv`，计 **457** 个运行时算子（论文口径用的是这个数）。**`w9` 那次没记 PID**——这是纪漏，写下不补。
- **宿主占锁的直接读数**（今夜之前）：`camel-remote` 的 `misc exit 4 (checkout held by another run; transfer 3.3 s, wait 13.5 s, build 0.0 s, …)`（`internal/reports/2026-11-28-task364-checkout-lock.md:35`）；卡死形态的 PID 递增读数 `997046 → 1009768 → 1021381`（`internal/reports/2026-11-29-why-there-is-no-whole-tree-table.cn.md:31`，每个子进程 `etime 00:00`、`0.0% CPU`、`meta.json` 数固定 1169）。**今夜没杀任何 git 进程、没删锁。**
- **构建机负载**：夜里全程忙，`1m load` 读到 `19.59 → 44.53 → 34.79 → 26.02`；**毫秒只当"有没有挂死"，不作时间读数**。

## 八、附：夜里的批次记录（21:00–23:50，原样保留，不再改）
## 21:00–21:35 追加（窗口之前的收拢）

**一、今晚已落 10 辆**（合并位原文，`lane/` 未合 **22 → 20**）：`plan-cite-symbol`→`1b5774d857`、`ssa-lowering-hang`→`a2bb4d9d34`、`opt-spec-arg-pairing`→`28ea85edad`、`prl-depth-ceiling`→`dd3bf82051`、`len-map-comment`→`5a054f9e56`、`prl-parallel-default`→`a94b2fa92d`、`ast-parent-fix`→`53c94b0a49`、`misc-slow-plans`→`1ebeb9d5c6`、`cse-float-bits`→`0e4138c112`、`retire-two-effects-diags`→`7216039360`、`prl-slot-init`→`ed047ea4b0`（修槽）+`3ff9fd5017`（符号引用）、`program-retention`→`0d1e90132b58`。**尖 `4b363795dc`**（含协调者 docs-only 合并）。
**二、闸的读数与开闸史**（合并位本仓原文）：20:52 `count: 22`（尖 `5b951dcfdc`，闸关，据此撤了两条开枝）→ 21:01 闭 `prl-slot-init`、21:09 闭 `program-retention` → 21:15 `count: 20`（**闸开一格**）。口径：`docs/notes6`、`fsh-dev`、`tmp` 不是 `lane/` 前缀、不计入。**那一格给了 `lane/autodiff-return-sink`**（`#6`），此后回到 21、闸再关。
**三、`#6` 求导返回下沉：方向判死为甲，且**修法被加严****。11 条 apply 全在一张 37 节点 plan、28 节点图对这些盒子**零行** ⇒ 不是"两图各记一次出生"；那张 plan 自己是平的（`slot1 = 1+3`、`slot2 = 1+2`）⇒ 归零**按计划**发生。真病灶：**归零之后那次读是打包进闭包、由被调方执行时的读，任何 plan 都没给它记行**。⇒ 对修法是加严：**入口取 hold + 出口 give-back 缺一还会崩**（只搬行会从"立刻 over-release"变成"更晚的归零"）。**协调者裁定：甲**（归被调方留着，`kept`）——依据是 `exec_plan.h:344-350` **明写** "row doesn't land, value counts as kept"，实测却行落、值归零 ⇒ **实现与明文不一致**（铁律 14 修实现）。乙（接收侧认领）属新增一整类行、冻结前不动。**代价要量化**：另加判据"同函数调 1/10/1000/10000 次的 `live` 盒子数"，线性涨则另立缺陷卡、但不挡落地。
**四、`#7` fold：判死为 O(N²)**（详见 `cc-eval-readings` 的 history）。`opt::fold` 397 ms → **204.94 s**（规模 ×19.96）；`is_written_slot` 单次 52.6 µs → **1.55 ms**、调用 ×19.97；`mark/map_arr` 占比没升（是容器）；`graph:replace` 只占 2.6%→3.7% ⇒ **旧口径"墙在逐次 replace"作废**。修法＝一轮 fold 内缓存该查询，**排冻结后**。
**五、两处"前提被驳回"（都不改代码，算完成）**：① `call` 档 host 判定——`one`/`arm` 早已在字节码镜像（`offered=320000 taken=0 inlined=320000`、`calls=17`），问题页那行 diag 在尖上 0 命中；② 0.55× 的真构成＝执行层为"带 1 轮循环的被调图"多付 **2.7×** + **8 线程倒退 2.3–2.6×**（`prl -t 1 / fvm` = 1.05–1.08×，`T_1/T_S ≤ 1.1` 已过）。
**六、冻结前缺陷第一行（`std::run`/`nvm`/`fvm` 在程序里打死进程）：记未交付**，但**根因已定**——FastVM 的 `apply` **不可重入**（进来就 `precompile` + 清零 `stackDepth_/nestedCalls_`，外层 `main` 帧仍在跑），正确入口 `invoke(...)` **不崩但丢效应** ⇒ 要连效应刷新边界一起动，**冻结后**。枝停 `1bc790cb09`；**不许**移出用例或标 `known_fail`。
**七、`CAMEL_PROFILE` 那半边：开关能建、证据齐，但整车不落**。`nm` 五根诊断名 Release **0** / profile `noteForkCall` 3；`camel::profile::counters` 0→7；`count/stat` 608→616、`nm` 总行 29,264；构建耗时 Release 301.11 s vs profile 297.15 s（+1.3%）。**33 条"读诊断行"的红在 profile 构建上实测 32 条转绿**，唯一红 `transpose_loop_escape.two_values_of_two_kinds.nvm` **两配置同红** ⇒ **红因是构建配置、不是语义**。卡两处等裁：CMake（`-fno-PIE` 去掉、`-O2→-O3`）去留、33 条期望怎么改。
**八、两条交回判据缺陷（协调者的账）**：**改注释必跑 `check-doc-links --citations`**（今天两次：`e9.plan.toml:1461`、`taskflow.cpp:2070`，第二次落地后才发现，代价是全队每次整次运行 exit 1）；**新增/改动用例必重录 AST 记录行**（今天三次：`len-map-comment`、`cse-float-bits`、`program-retention`）。另立口径：**报"当尖读数"必须并列 `HEAD` 与 `origin/integration` 两个 sha**。
**九、主检出两次被写脏、都复原**：①`.NET file API + 相对路径`（走进程 CWD、不跟 `Set-Location`）；②同上机制写 `fvm/fastvm.cpp` 的探针。两次都 `checkout --` 复原、`develop @ 7bf0db084c` 未动；两条车道各改做法（只用绝对路径、探针只在车道树、交回前先报主检出 `status`）。
**十、论文两格**：`libraries.operators` **引 D2（运行期算子表 own 列 = 456）**、不引 `OperatorGroup::create` 的 153（六条理由）；`perf-e-size` **配方缺失**（`size-sweep.ps1` 不存在、清单的 `--model/--sizes` 参数是错的、`mlp/model.cml` 写死 `x[64,784]` 无 `n` 轴）⇒ 不硬造，待决策者定 E 类行是哪个程序。**撤回协调者先前的「C++ 7,520 行 / 11 文件」**（树内复不出）。
**十一、`SSA` 的期望争议自解**：`ssa-lowering-hang` 落地后 `ssa_lowering` **27/27**、`arm_crossing.ssa` **PASS 29.90 ms**。
**十二、新 P1 卡**：长表达式栈溢出（变量链 N=700 即崩、字面量链 N≈4585 且边界抖动、`0xC00000FD`、崩在 parse 之后 pass 之前）。
**待窗口**：`mcpi` → `timed`(24) → `144 格` → `宽度块`(48)，23:00 硬收；结果与 prl 一节的读数在 00:00 版补。


## 21:35–22:05 第二批收拢（窗口预检之前）

### 一、`#6` 求导返回下沉：落尖（冻前清单第三行）
`lane/autodiff-return-sink @ bbab7b62de`（1 文件 `src/stdlib/std/exec/exec_plan.cpp +32/−0`，只动 `passesWhatItReadsOn` 一处判据）→ 合并 **`7b9eca0a16`** → 尖 **`db6b366e65`**（`merged 1 / builds 1（25.2 s） / reading 4 plan(s), 0 red, 0 new / pushed yes`）。判据：`grad_captured_var_written std::opt` rc=0、stdout `1 / 2 / 19.0 / 6.0`；A 的 `pos=20` 两条 `packed=1` 行不再落、两盒终值 **2/1 从不归零**；`box_of_a_round` 仍 rc=134（另一条病因）；`live` 在 N=1/10/1000/10000 恒 1、`released=0`。**如实记账：B 的表也变了**（`pos=6` 两条 give-back 不再落、0/0 → 1/1，B 仍 rc=0）——"行按明文不落"的必然结果，属**行为变化**不是误伤。

### 二、晋级 111：`develop` 跟上
`develop` `7bf0db084c` → **`db6b366e65`**；判词 **`no new red`**；`[SUMMARY] total 7526 / pass 7499 / fail 1 / skip 23 / known 3`（比 110 多 8 条：四个被接受的改名格在 `nvm,fvm,prl` 下展开、`keep_keeps_every_round` 3 份替代 `filter_keeps_all` 2 份）；`new_reds 0 / vanished_reds 0 / 新跳过 0`；唯一红仍是计时型 `transforms transpose_loop_escape.two_values_of_two_kinds.nvm`（基线那条）。`record/promotion-111-db6b366e65c2` 已上 GitHub，按"records-only merge"落 integration。**读数取自 load 12.87–16.5 的宿主，只作对错判据、不作计时口径。**

### 三、分支闸：20 → 14
- 存档后删：`prl-each-exec`（427559a13d）、`cc-eval-readings-paper-data`（a7086d51c5）、`cpp-entry-after-opt`（921863aea9）、`misc-cc-v1-probe`（aba9681a01）、`opt-specialize-order-tip`（0d9da24c18）。
- **只打标签、枝保留**（被别人的工作树检出，按纪律不动别人的树）：`prl-parallel-forkbody-safepoint`（a43f175ed8，被 `Camel-wt/autodiff-else-if-chain` 检出）、`rc10-seed186`（4af6b7195b，被 `Camel-wt/effect-pure` 检出）。
- 计数口径钉死：`git branch --no-merged origin/integration | Select-String 'lane/'` 的**行数**（含 `+` 前缀行）。**记我一次错**：我先算成"应 18"，把"删一条 + 落一辆"重复扣了两次；合并位与我逐条比对后确认**两边名单完全相同**。

### 四、10 条无人认领旧枝的盘点（只读，12 条全表在车道的交回里）
`lane/` 18 条中 12 条既无 owner 也无记录。结论五类：**① 内容已在尖、只能删**：`cc-eval-readings-paper-data`（7 文件逐字节同尖，**合回会把 ast 记录退回旧状态**）、`cpp-entry-after-opt`、`misc-cc-v1-probe`；**② 近完成**：`prl-parallel-nested-subflow`（1 文件 12 行，merge `695/693/0`）、`opt-specialize-order-tip`（`3039/746/0`）、`opt-cse-map`（fast `4599/3325/1`，仅基线红）、`boxof-static-hold`（`4236/4233/1`）、`jit-array-inline`（8 文件、无读数）、`builder-call-comment`、`prl-each-defects`、`rq1-startup-definition`；**③ 半成品**：`rc10-seed186`。**12 条最后提交全是 2026-12-01**，没有"搁置很久"的枝——它们是今晚各车道滚出来的，不是陈年债。

### 五、四辆复活车的实际结局（这是今晚最有信息量的一段）
| 车 | 结果 | 关键读数 |
|---|---|---|
| `prl-parallel-nested-subflow` | 等枝面 `-AsMerge` | 基=当尖，`merge-tree` 无冲突，1 类 12 行 |
| `opt-specialize-order-tip` | **被取代、存档后删** | 车枝全部增量（`noteDerivation`/`derivationNodesOf`/`commitViolation` 的 `derivedFrom`/`derivedNodes` 门）**尖上全有**，`resources.cpp:2845` 同一行文本只多 `walks != nullptr`；**尖上更成熟**（`resources.h:449` `DerivedSource` 惰性逐对查询 vs 车枝整表） |
| `opt-cse-map` | **不落** | rebase 到尖成 `c547ce0d4f`（3 文件 `+184/−90`），`feat/opt/camel_passes -Tier all` **自带 6 条红**（`cse.after_inline.by_camel/.by_camel_jgir/.reaches_the_shape/.still_runs.fvm`、`cse_written_variable.by_camel/.program_still_runs.fvm`），**原提交 `87c53f65fe` 上一模一样**⇒ 不是 rebase 引起；其中 **`signed_zero 2/2/2` 通过**（float 位模式语义没被吃掉）。卡：`D:\Temp\2026-12-01-card-cse-map-rewrite.cn.md` |
| `jit-array-inline` | **整绿但扣牌** | 8 文件 `+105/−21`：新 `OpCode::LEN` + 解释器 computed-goto + JIT helper/regalloc；**五条腿（nvm/fvm/jit/prl/prl bytecode=false）输出 26 字节完全相同**；`-AsMerge` `848/549/0`、四后端 `695/693/0/2`、0 新红；**按"执行层改动排冻结后"扣牌**（性能收益是假设、未量） |

### 六、两条判据/方法上的收获（都来自今晚的失败，不来自成功）
1. **"合并位窄读"不能证明"行为没变"**：`opt-cse-map` 的 6 条红不在 fast 层，合并位读 `4599/3325/1` 时看不到它们，只有 `-Tier all` 才现形 ⇒ **"能合" ≠ "没吃掉别的修复"**；凡删/改既有判据的车，判据必须是**点名用例的行为读数**，不是红表。
2. **同一改动可能从两条路落地**：`opt-specialize-order-tip` 与当尖"同一行文本、只多一个条件"，rebase 冲突就是这么来的 ⇒ **"冲突"有时是"重复"的信号**，先 `git grep` 当尖有无那几个符号，再决定是合并还是判取代。
3. **工程事故一次（车道自报）**：PowerShell 字符串拼文件把 `opt.cml` 写成 1 行，随后 `git checkout <枝尖> -- <文件>` 复原并主动报出；记法：拼文件用临时文件 + `git diff --stat` 核行数。

### 七、P1 栈溢出卡：追到底（判词三条）
① **是深递归用光栈、不是死循环**：8 MB 栈 `var N=600 exit=0 / N=700 exit=139`；**64 MB 栈 `N=700/3000/4000/4500/5000 全 0`、`5600/6400` 才崩**（约 7–8× 同比例）。② **两个形状死在两个不同递归点**：变量链在 `gir::Builder::visitOperand → visit → dispatch → visitLinkNode`（**4 帧/操作数、13.4 KB/操作数**，`bt` 总帧 **2533**、栈顶 `compileForLoad` ⇒ 模块编译期）；字面量链在 `gct::Builder::visitData ↔ visitBinaryExpr`（**2 帧/操作数、1.8 KB/操作数**）⇒ **GCT 阶段**。③ 原卡"阈值差 5×"的真来源是**两死点每操作数栈耗差 7.3×**（13.1 vs 1.8 KB），不是"每层折叠"；旁证 `var N=600 → 2423 行 DOT`、`lit N=4000 → 13 行 DOT`。**冻结后两条独立车道**；**回归用例不能按固定 N**（ASLR 抖动），按栈深度判或用例侧给大栈。

### 八、待窗口
21:50 刷新到尖 `db6b366e65`（`dirty 0`）、**构建 exit 0（4.8 min）**、二进制 revision 与尖一致（`sha256(16) 6659e4992961752a`）；**22:05 交给 `sweep-clean` 做四条件静窗判定**。判定不成立只落一行 `NO CLEAN WINDOW`。


## 22:05–22:25 第三批（窗口在等、车都扣住、清场收尾）

### 一、窗口：两轮不干净，按规矩不硬测
```
2026-12-01T22:06:13 attempt 1: cpu avg 13.1% (=3.7 threads/28) max 30.0% builds 8 free 18 GB -> wait
2026-12-01T22:17:15 attempt 2: cpu avg 12.5% (=3.5 threads/28) max 24.0% builds 5 free 18.7 GB -> wait
  sleeping until 22:31:00
```
⇒ **四条件之一不成立就不测**：今晚的计时读数宁可缺席，不掺不可比的数。若 23:00 前始终不过，四段（`mcpi` / timed 24 格 / 144 格 / 宽度块 48）整体顺延明早，论文只推迟、不改口径。**注意"宿主 load"不是窗口条件**：宿主 15–16 是我让车道取行级 diff 的那轮 plan 读数造成的，窗口判的是负责人机器上的四个条件。

### 二、尖前进了两笔（records-only）
`integration` `db6b366e65` → **`e1886afacb`**：`Merge record/promotion-111-db6b366e65c2: the whole fast layer's reading of db6b366e65c2`，**只三只 `internal/reports/` 文件**（durations 7527 行 / reds 3 行 / record 488 行），代码与计划零差异。第一次推被 pre-push 拒（"merge(s) without a Lane-Reading trailer"），补 `Lane-Reading: records only` 才过——**这不是格式洁癖，是钩子硬要求**。

### 三、两张牌扣在手上（都整绿，都等一句裁定）
| 牌 | 枝尖 | 读数 | 扣住理由 |
|---|---|---|---|
| `jit-array-inline` | `b25e0fdfa1` | 8 文件 `+105/−21`；**五腿输出 26 字节完全相同**；`848/549/0`、四后端 `695/693/0/2`、0 新红 | **执行层**（新 `OpCode::LEN`）——今晚所有读数取在 `db6b366e65` 那个二进制上 |
| `prl-parallel-nested-subflow` | `5378bc320ec4` | `taskflow.cpp +12/−1`；`695/693/0`、`[TREE] clean`、`--citations` rc=0；`HEAD^` = `db6b366e65` | **调度语义放宽**（`takeTaskGraphBudget()` 对调用打开的 scope 不再生效，只剩深度天花板）——论文 prl 读数就建立在这套语义上 |

两张都是单笔、可单独回退；决策者说一句就是第 13、14 辆（需一次 record-only 换底 + 一次重读，约 54 s）。

### 四、`opt-cse-map`：自带 6 条红，判不落（卡已写）
枝停在 `c547ce0d4f`（3 文件 `+184/−90`、ast 按闸门命令只换 1 行）。`feat/opt/camel_passes -Tier all` **6 条红**：`cse_written_variable.by_camel`、`.program_still_runs.fvm`、`cse.after_inline.by_camel`、`.by_camel_jgir`、`.reaches_the_shape`、`.still_runs.fvm`，**在 rebase 前的 `87c53f65fe` 上一模一样** ⇒ 不是 rebase 引起。`signed_zero 2/2/2` 通过（float 位模式语义没被吃掉）；`after_inline`（含 canonical jgir 逐字节对比）与"写在原地的变量"两类说明**键式合并与两两比较不等价**。卡：`D:\Temp\2026-12-01-card-cse-map-rewrite.cn.md`（含 expected 原文、6 条红逐名、接手 6 点）。**`actual` 未取到**——三路全断（`-FetchFile` 的 `fail/<plan>/<test>/` 层名不对、宿主 `.remote-runs` 本地不可达、本地旧二进制装不了新 stdlib），已报决策者作为元层缺口（建议 `-FetchDir` 或"取不到时列目录"）。

### 五、分支清理：已合未删 62 → 36
`lane/` 下已合进 develop 且不在任何工作树里的 **26 条**用 `git branch -d` 删掉（**0 条被拒、全程 `-d` 无 `-D`**），恢复表 `Camel-wt\_logs\cleanup-merged-lanes-20261201.tsv`（26 行 名字→sha）。剩 36 条 = 工作树检出 26 + doc/record/前缀类 ~7 + 今日 3，**"压到 20 以下"不值得用"删别人工作树的枝"或"删文档枝"去换**。`worktrees: 108` 的清点排冻结后（逐棵核 `status` 0 行 + 无活会话，一次一棵、写清单）。

### 六、主检出快进
`D:\Projects\Camel` 干净停在 develop、落后 81 笔 ⇒ 只做 `merge --ff-only` 到 `db6b366e65`，`status` 0 行。

### 七、P1 深递归：修法页落地（252 行，`D:\Temp\2026-12-01-fixplan-deep-recursion.cn.md`）
三条**推翻朴素判词**的结论：
1. **两处都不是尾递归、不能换 `while`**：GIR 的 `visitLinkNode` 在参数循环中间递归（`builder_call.cpp:522`；该函数 188–3652 共 3,465 行、**20 项活状态** + 3 个成员式 RAII 作用域 `ExpectedValueScope`/`UnusedStatementScope`/`ExtentCallScope` + `pipe_` 的"receiver 只建一次"）；GCT 的 `visitBinaryExpr` **先建父 link（1070）再下行（1071）**、回来回填再走下 rhs（1085）。⇒ 第一刀是**「左脊迭代 + 自底向上回填」+「编译期栈守卫」**，不是通用显式栈。
2. **第三处必须同时改**：`foldedLiteralValue`（`builder_literals.cpp:222`，递归在 243）**自己沿链递归、不经过 `visit`**，回溯正崩在它里面 ⇒ **只修前两处，阈值上移、崩点下移**。
3. **只能用栈守卫、不能用一个深度常数**：13.4 KB/操作数（GIR）vs 1.8 KB/操作数（GCT）**差 7 倍**，同一常数在 GCT 合法、在 GIR 崩；风险表还点出 **GCT 父/子建序会改 DOT 与节点编号**（`makeLink(2)` 必须在父）。守卫复用 `nativeStackNearlyExhausted()`/`nativeStackFloor()`/`stackReserve()`（Windows reserve 15/16）。
用例**写法 A**：`expect_exit="script"` + `verify_script` 断言 `input.signal === null`（不锁 N）；写法 B（用例侧大栈）不推荐——runner 无 per-case 栈字段、Windows 不可移植、且与修法方向相反。

### 八、下一件（冻结后第一批，按序）
1. `jit-array-inline`（执行层，输出逐字节相同）→ 2. `prl-parallel-nested-subflow`（调度语义，需决策者点头）→ 3. 深递归三处按修法页开工 → 4. `opt-cse-map` 的两类不等价 → 5. `#7` fold O(N²)。**清工作树（108 棵）**排在最后，一次一棵、写清单。


## 22:35–23:30 第四批：窗口开了、尖上抓出 10 条新红、撤掉我自己判错的那一辆

### 一、窗口：先修判据，再取数（`ACCEPT` 原文）
```
2026-12-01T22:47:15 attempt 1: cpu avg 5.7% (=1.6 threads/28) max 12.0% builds 0 free 18.3 GB -> ACCEPT
```
**关键发现：窗口开不了不是机器忙，是判据把我们自己判成了"忙"。** v4 三次 attempt 的 `builds 5/5/8` 里 `clang/clang++/ninja/cmake` **一个都没有**，全是 **`node`**——即我们自己的 agent 宿主（`dsh web`、`dsh-subprocess-local runner.js`）。而验收条件是 `builds -eq 0` ⇒ **会话活着时永远不成立**；第 3 次 attempt 已 `cpu avg 2.1% / max 9.0% / free 19.2 GB`，机器本来是干净的。
**改动**（只动 `D:\Temp\w1-rq1-v2\sweep-clean.ps1`，仓内工具一行未动）：① `node` 只有命令行带 `test.js|run-tests.mjs|as-merge|scripts/test` 时才算一次测试运行；② `param` 块补上漏掉的 `[string]$Tree`（第 30 行用它，`Test-Path -LiteralPath $null` 在 `Stop` 下抛错，v5 第一次启动当场死）。`v4` 三次 attempt 原文**保留不覆盖**，作为"判据错"的证据。

### 二、窗口读数（工作站、绑核、高性能电源、`sha256(16) 6659e4992961752a`、revision `db6b366e65` `dirty=false`）
**① `mcpi` 基线**（`mcpi-v5.txt`，`monte_carlo_pi`，两腿各 3 轮）：
```
std::nvm 18.157 / 18.166 / 17.968 s  median 18.157 s
std::prl  4.334 /  4.323 /  4.311 s  median  4.323 s
[result] speedup 4.20x  (floor 1.5；win32 上 para-speedup.mjs 拒跑，故直接读同一对 span)
```
**hits 每条都是 3926996777，两腿一致** ⇒ 并行没改结果。

**② timed 块**（`timed-v5.txt`，2 程序 × 4 腿 × 3 轮，22 秒）：
```
monte_carlo_timed  prl -t 8 (0x3FC) / prl -t 1 (0x4) = 0.27x     (≈3.7x)
mc_pi_timed        prl -t 8 (0x3FC) / prl -t 1 (0x4) = 0.28x     (≈3.6x)
data line 四条腿完全一致（PASS）
```
**纪律**：`prl-default` 两格 `|span−own|` = 5.4% / 9.4% ⇒ 标 **`待查`**、排除在比值外 ⇒ **"`prl-default` vs `prl -t 8`"这对对照今晚不可用**，如实记、不硬凑。

**③ 144 格矩阵**（`matrix-v5.csv`，`cores=2,3 reps=3 backends=fvm,jit,cpp,prl`，`sweep v5 finished at 23:24:02`）：**每后端 36 行 × 4 = 144 行，全部取到**；`cpp` 行 `translate_ms/compile_ms` 齐全，`fvm/jit/prl` 两列为 **`NA`（该列对本后端不适用）**——**不是缺数**。逐格前后 CPU 记在 `matrix-v5-load.txt`（如 `c4/prl before 0 / after 6`）。
**④ 宽度块：如实"未跑"**——`widths-v5.txt` 原文 `stopped before running a1/prl-default rep 1 (after 0 run(s)) (MaxMinutes 40, Deadline 23:00)`：矩阵把时间用到 23:24，**23:00 硬停已过，块自己拒绝开跑**（不是跑了一半丢掉）。⇒ 宽度块**顺延明早**；今晚四段里拿到**三段**（`mcpi` / timed / 144 格）。

### 三、尖上抓出 10 条真新红（整层 `-Tier all -Backends all`，尖 `e1886afacb`）
```
[SUMMARY] total: 16559, pass: 16329, fail: 27, skip: 166, known failures: 37, killed by a signal: 1
```
**10 条同一族**（`ref.foreach_gives_back` ×4、`closure_capture_gives_its_box_back` ×4、`ref_handle_capture.runs`、`plan_refs.closure_holder`），失败原文 `the table gives back three references at the operator: PLAN_REF_MARKED main at 5 node 5 gives 2` ⇒ **"还 3 个、只还 2 个"**。

### 四、判错与撤销：`#6`（`autodiff-return-sink`）是我判错的
**四路证据一致**：① A 侧 `7b9eca0a16^` = `4b363795dc`，那 4 份 slow 计划 **57/57 PASS**；② 二分（第一父链、判据 `ref.foreach_gives_back.fvm`）六步 GREEN、**`7b9eca0a16` RED**、其第一父又 GREEN；③ `show --stat` 只有 `src/stdlib/std/exec/exec_plan.cpp +32`，`passesWhatItReadsOn` 正是"落不落/还算不算还"那处；④ 形状吻合"还 3→2"。
**我错在哪**：我按 `exec_plan.h:344-350` 的注释（"行不落地、值算 kept"）把它当"修实现偏离、不改语义"，**而它实际改了"还给调用者的引用个数"——那是可观测语义**。我的五条判据（`grad_captured_var_written` rc=0、A 的 `pos=20` 两行不落、`box_of_a_round` rc=134、`feat/modules+opt+mm` 快层、`live` 常量）**没有一条数过"引用给回几个"**。
**已撤**：`git revert -m 1 7b9eca0a16` → `83146ae49a`，经 `merge-batch` 落地 → **新尖 `ca1cfa8c8a`**，`git diff --stat e1886afacb ca1cfa8c8a` = **1 file / 32 deletions**。撤后验证：那 4 份 slow 计划 **57/57**；整层 fast **7526 / 7499 / 1 / 23 / 3**，**与 promotion-111 逐项相同** ⇒ 没把别的弄红。
**代价如实记**：`#6` 想修的那件事（`grad_captured_var_written.macro.opt`）**回到未修状态**；正确形状待决策者裁定（设计原则 10.5 的"算 kept" vs 用例契约的"该还"），由 `lane/autodiff-return-sink-narrow` 重做，两条收窄已指名：**不盖 `Call` 分支**、**算子只留"跑完还持有"那类**（用现成 `elementCalls`/`isMarked` 排除 `foreach/map/filter/reduce`）。

### 五、W4 那张表作废：C0–C3 是"报错耗时"（更正已写进 11-30 那份报告）
原始 csv 逐格核：**C0/C1/C2/C3 全部 `exit=1` + `digest=E3B0C44298FC`（空串，30 轮无一例外）**，err 首行 `Pass <states=64 steps=200> not found` ⇒ **入口参数当裸词传给了 pass**，`wall_ms≈57–61` 是报错退出耗时；**只有 C4 `exit=0`**，而 C4 恰是原表"不过（1.151）"那格 ⇒ **"四个程序都过 1.1"不成立**。根因不是"用了 `--arg`"，而是**驱动压根没写 `--arg`**（`D:\Temp\w4-run.ps1:43` 把 `states=64 steps=200` 直接塞进 pass 位）。修好后五条**全部 `exit=0` 且输出非空**，`C4` digest `93A9B2B38D0F` **与原表逐位相同**。原始数据已进仓 `internal/reports/w4-take-and-run-raw-2026-11-30/`（注明 C0–C3 作废、C4 有效）；重测配方 `D:\Temp\2026-12-02-w4-retest-recipe.cn.md`，**明早净窗只需量时间**。

### 六、工作树清点（冻结后第一天最多安全清 44 棵）
`worktrees: 108`。A 干净且已合 **44**｜B 干净但枝未合 **24**｜C 脏 **12**｜D 不确定 **28**（gate 现场 17 + 中断操作 6 + 刚写过 3 + 在跑 2）。清单 `D:\Temp\2026-12-01-worktree-inventory.tsv`（109 行×6 列）、计划 `D:\Temp\2026-12-01-worktree-cleanup-plan.cn.md`。**两条口径**：`none-seen` = 我没看到证据 ≠ 没人；`git diff --stat` 为空可能是改动在**暂存区**（`coverage-table` 那 63 行就是别人的未收尾工作，不是垃圾）。

### 七、下一件（按序）
1. 收窄车 `lane/autodiff-return-sink-narrow`（换底到 `ca1cfa8c8a`）→ 2. 晋级 112（让 `develop` 不再带 `#6`）→ 3. 明早净窗：W4 重测 + 宽度块 → 4. `jit-array-inline` / `prl-parallel-nested-subflow` 两张扣牌等决策者一句 → 5. 清工作树（44 棵，一次一棵）。


## 23:30–00:00 第五批：晋级 112 发了、论文的数重数完（有两处要改）

### 一、晋级 112：`develop` 不再带着已被撤销的 `#6`
```
[SUMMARY] total: 7526, pass: 7499, fail: 1, skip: 23, known failures: 3
verdict: no new red   new_reds 0 / vanished_reds 0 / new skips 0（skip 集合 23 条逐名相同）
develop: db6b366e65c2 → 65497fe26679 (published)
```
记录支 `record/promotion-112-65497fe26679 → d971e99f88` 已以 records-only merge 落地，**integration 新尖 `30f09a1c03`**（只进三只 `internal/reports/2026-12-01-promotion-112-*`，+8012 行）。
**唯一红仍是基线红** `transforms transpose_loop_escape.two_values_of_two_kinds.nvm`（`verify_ms=38, status=fail`）。**晋级发的当时 1m load 13.62 ⇒ 那轮只判对错、不量时间**（工具自己 WARNING 了，照记）。

### 二、论文的数在当尖上重数：**D1b 漂 +1、D2 论文少记 1**
| 指标 | 论文 | 当尖 | 判词 |
|---|---|---|---|
| D1a `#op` 声明 | 162 | **162** | 没漂（27 模块逐个相同） |
| D1b `export func` 声明 | 333 | **334** | **漂 +1**，唯一差在 `graph`（`+export func bit_pattern(n: Node) => int?`，来自 `d73e885997`） |
| D2 27 模块运行时算子 | **456** | **457** | **论文少记 1**：tiles 11→12（论文已记）+ **graph 70→71（论文未记）**；仓内 CSV 的 455 是 `61669c5f82`（11-30）那份，构造上不可能含 12-01 的两个 +1 |
| D3 `OperatorGroup::create` | 不许引 | **153**（23 文件） | 数成立，但是**算子组**不是算子数（一组持一串重载；声明面 162+334、运行时面 457 都与它不同） |
| 出处 `7b059ae1c0` / `53c94b0a49` | — | **都在** | 今天两次换尖没丢 |
**D2 的重数命令与读数原文**：
```
node benchmarks/cc/perf-w/w9-module-operators.mjs --bin <当尖构建的 camel.exe>
tip 30f09a1c03 | binary Camel v0.2.50 (Build ead0e3079197_archive/bare_integration_20261128_5615_g30f09a1c03) | sha256(16) 682338bb9ebcae21
table: 27 module(s) with a declaration file; run-time operators summed: 457
tiles 行 = tiles 12 (run-time 12 / rows 350 / #op 0 / export func 5)
逐模块对得上：tiles 11→12、graph 70→71 / rows 408→409、rewrite rows 426→427（run-time 仍 18），其余模块 run-time 一列没动
```
**顺带纠一处出处页的解释**：`2026-12-02-paper-number-provenance.cn.md:311` 把 +1 归给"`tiles` 声明面新增算子"——**不成立**（`tiles.cml` 两个尖都是 `export func` 5 / `#op` 0，`b0b1267b9e` 只加了一行 `/// @example` 注释）；+1 来自**运行时表行**（`0088fc3af0` 改 `census.cpp` `+10/−3`），**+1 之外还差的那一个在 `graph`**。
**要决策者定的一句**：论文写 **456** 是"某个旧尖的数"，**当尖是 457**。我的默认：**改 457 并把尖写进出处**（`30f09a1c03`），因为 `456` 的来源二进制 `3819d4fde9` 已不在当尖上。

### 三、收窄车（`lane/autodiff-return-sink-narrow @ d0514c78c1`）读数
`exec_plan.cpp +54 / −0`：`-Tier slow -Backends all` **57/57/0**（那 10 条全 PASS）、撤后基上**本来红的 `grad_captured_var_written` 变 rc=0 且六行不变**、`box_of_a_round` 仍 rc=134、快层 4356/1710/0、`-AsMerge` 686/344/0 + `TREE_STATE=clean`、`--citations` rc=0。**在合并队列里等尖稳定后落。**


## 23:45– 第六批：冻结前缺陷的现状读数（第一批五行）与"sha 未合、内容已合"的那条枝

### 一、第一批五行现状（尖 `160d8167db`，只量不修）
| 行 | 判据 | 现状 | 读数原文/判词 |
|---|---|---|---|
| `:25` 程序里调 `std::run`/`nvm`/`fvm` | 只跑一次、输出与命令行一致、exit 0 | **红** | `Maximum recursion depth (0 open calls: the native stack of the thread, 8188 KiB, is full) exceeded when evaluating graph '__root__…'`；`expected exit 0, got exit 1`、stdout 无 `42`。修在 `lane/pass-entry-from-tip @ 1bc790cb09`（未进尖，红 `fvm_in_program`） |
| `:28` a3 走 `std::opt` | 通过 | **绿（当日更正：先前的"红"是量错程序）** | 第一次量的是 `benchmarks/cc/q_a3_inline_literal.cml`——**它不是 a3**。a3 的定义在 `benchmarks/rq1/matrix/programs.tsv:4`：`a3 queens a3_queens.cml n=8 n=13`。那个 cc 程序自身报 `SemanticDiag::NoMatchingFunction`（`<graph:commit>` 调用不匹配，`std::nop` 也红），与 `std::opt` 无关。按真 a3（`a3_queens.cml --arg n=8`）重测：`std::opt` **PASS 256.85 ms**、`std::opt std::nop` **PASS 138.88 ms**、`std::nop` **PASS 43.14 ms**（`total 3 / pass 3 / fail 0`）；`std::opt std::fvm` 与命令行 `std::fvm` 的 `exit_code`/`stdout_normalized` **一致**（`total 3 / pass 3 / fail 0`）⇒ **(a) 优化器缺陷不成立，无需开 `lane/opt-a3-effect-order`** |
| `:29` 遍里 `len(Map)` | 读到正确值 | **绿** | `[PASS] len_of_map_is_its_items.fvm 25.49 ms`；collections 计划 `total 113 / pass 47 / fail 0`。**定位（不修）：遍里那条不可达**——`Map` 给不进 pass 的 `with` 参数（入口类型检查拒）、`graph.cml` 无返回 `Map` 的接口、`src/stdlib/**` 遍里零处 `len(Map)`，用例注释亦写"no pass takes len(Map) today" |
| `:31` fold 超线性 | 20001 档 ≤ 10001 档的 2.5 倍 | **未量（计时类，构建机不量）** | 前报：每次替换 `14,270 ns（图 30,003）→ 15,119 ns（图 60,003）= ×1.06` ⇒ **这一条达**；整体 **修前 3.72× / B 方案 3.53×** ⇒ **2.5× 这条线达不到**（B 已 revert）。**已上报裁决：记"判据不可达/本件未交付"（默认）还是改验收线** |
| `:32` cse 重做 | 千级节点在预算内、与 C++ 逐字段同 | **未开始** | `git grep -c 'merge_key\|merge_plan\|key_field' src/stdlib/opt.cml` → **0**；`lane/opt-cse-map @ c547ce0d4f` 停在枝上未进尖 |

**计数：红 2 / 绿 1 / 未量 1 / 未开始 1。**

### 二、烂枝判定：`lane/prl-parallel-forkbody-safepoint` 已被尖端取代，零写操作
```
git cherry origin/integration lane/prl-parallel-forkbody-safepoint
- a43f175ed8        ← "-" = 尖端已有等价补丁
取代笔 1b26428d2d（在尖上）；两笔 patch 逐字节相同（各 33 行）
git grep … origin/integration: src/stdlib/std/prl/handoff.cpp:351 与 src/stdlib/std/prl/taskflow.h:124 均命中
```
`archive/prl-parallel-forkbody-safepoint` **标签已存在**且指向同一 sha ⇒ 无需再建；枝**被 `Camel-wt\autodiff-else-if-chain` 检出** ⇒ 按规矩保留，**先挪树、再 `branch -D`**；该树改判**「可清」**、排冻结后第一批。
**落后口径照实记**：本轮读到 **behind = 332**（merge 154 / 非 merge 178），插件报的是 111——两口径不同，都写下。

### 三、一条固定口径（判枝用）
**`lane-HEAD-unmerged` 是 sha 判据，不是内容判据。** 遇"落后很多"的枝，先 `git cherry origin/integration <枝>`：`-` 才算"内容已落"（再核有没有工作树检出）；`+` 才是"还有独立内容"。今晚 `prl-parallel-forkbody-safepoint` 正是"**sha 未合、内容已合**"的样本——下一个人不得据此当成还有活。
**同一条纪律的另一面**：`lane/pass-as-function-deep-recursion` 的"0 特有笔"**只说明还没开始提交**（枝建 23:36:03、`= 160d8167db`、由 `prl-call-loop-host` 检出），**不说明可以放掉**。

## 附二：20:4x 中间版与"今日的账"（原样保留，供交叉核对）

# 12-01 18:00 → 12-02 06:00 报点（20:4x 中间版；00:00 与 06:00 各覆盖改写一次）

> 本页逐格对 `internal/plans/2026-12-01-18-to-06.cn.md` 的每一行写一行：**格 · 判据原文 · 到没到 · 读数或卡点**。00:00 与 06:00 各一版，第二次覆盖改写同一页，不追加流水。
> 口径：构建机只判对错；计时只在工作站，且只在净窗口；每条读数带命令、层、树 sha、机器。**"当尖"以写这一行时的 `origin/integration` 为准**；尖上若无构建，写"哪棵树 + HEAD + 构建时间"，不写成"尖上构建"。

**当前状态（20:4x）**：`origin/integration` = **`0e4138c112`**（今晚从 `6b3f07a770` 一路走到这里：`plan-cite-symbol` ⇒ `1b5774d857`、`ssa-lowering-hang` ⇒ `a2bb4d9d34`、`opt-spec-arg-pairing` ⇒ `28ea85edad`、文档合并 ⇒ `e229d06ec6`、`prl-depth-ceiling` ⇒ `dd3bf820`、`len-map-comment` 重做 ⇒ `5a054f9e56`，之后 `626fac8cb2`/`377bcb45a5` 是生成文件提交）。`origin/develop` = `7bf0db084c27`（晋级 111）。今日 18:06–18:37 落车 6 辆 + 回退车一笔（`0850e802fc1f`）。**冻结前快层读数**（尖 `6b3f07a770`）：`total 7526 / pass 7499 / fail 1 / skip 23 / known 3`，唯一红是基线 `transpose_loop_escape.two_values_of_two_kinds.nvm 111.05 ms` ⇒ **0 新红**。

## 一、`prl` 加速（定版前必须完成）

| 序 | 判据原文 | 到没到 | 读数或卡点 |
|---|---|---|---|
| 1 | poison 默认宽度、`-t 8`、`-t 1` 各 300 次，不开 poison 300 次，全部 0 非正确；`prl_handoff_functional` 绿、`gave_up=0` | **未达** | 只有一半：`handoff_prl_poison` 300 + `merge_sort_pure` 300 ⇒ `total 600 / pass 600 / fail 0`（枝 `lane/prl-parallel-nested-subflow @ 8ac85154e2`、`-Jobs 1`）。**四档矩阵未齐**（默认宽度 / `-t 8` / `-t 1` / 不开 poison 各 300），`prl_handoff_functional` 与 `gave_up` 两项未报 |
| 2 | 等待出区、等的值进帧；map 形与 `merge_sort_pure` 各开 poison 300 次 0 非正确、`gave_up=0`；feat/para、smoke 无新红 | **未达** | **无车道、未开工**。这一格与序 1 共用同一把有根交接，排在序 3 之后 |
| 3 | diag 的 task 数随 n 增长、不超过上限式；叶子段 ≥3×、合并段不慢于串行；同参数（1e8/1e6）区间 ≥5×（今天 3.27×）；8e6/1e4 夹具不慢于串行；逐值一致 | **未达（但有决定性读数）** | `diag`：n=1e5/1e6/8e6 **三次都是 `task_graphs=63 workers=32`**，上限 `4×32+16 = 144` **从未用完**；叶子段 `time::timed` 串行 250,964,571 ns vs 并行 240,877,205 ns = **1.042×**；总区间中位 560.3 ms vs 681.9 ms（load 42–56，**不可比**）。⇒ 卡的 0.319× **不复现**；"取不到预算就 inline"那条补丁是 **no-op（429 行读数全绿也不合）**；根因指向 **`forkDepthCeiling_`**（`taskflow.h:578` = `2 + log2(workers)`）。**23:xx 追加三条**：① `prl-depth-ceiling` 已落尖（`dd3bf820`，`reading 9 plan(s), 0 red`），读数笔把公式钉死——28 核机上实测 `workers=8 ⇒ fork_ceiling=4`、`-t 4 ⇒ ceiling=3`，且 `concurrent_alloc.prl_fans_out` 的 4 worker 来自同一条 `args = ["-t","4",…]`（`-t` 钉线程数、**与机器核数无关**）⇒ 那条断言不会因机器形状翻红；② **分相读数**（8e6、`leaf=1e4`、`load 22.97→23.89` 不可比）：叶子段 247.6 ms、**归并段 = 385.9 ms（占串行 61%）**、全串行 633.5 ms、全并行 379.4 ms ⇒ **`T并行 ≈ M串行`（差 1.7%）**，1.67× 全部来自叶子段；`leaf=100` 那档 **0.46×** 是 **scope 太多（8 万个叶子调用）**，不是 worker 空转；③ **判别实验判死"fork 策略"假设**：`fanout_all=true` 把可 fork 单位 **63 → 1026（16×）**，并行总时只从 398.8 掉到 **360.0 ms**（区间重叠、没到 300 以下），`leaf=100` 档 +1% ⇒ **瓶颈是数据依赖的串行归约，不是 fork 策略**；下一手是**并行归并**（`src/stdlib/array.cml:366 merge_sorted`），属设计改动、排冻结后。**决策者 `D-1201-120` ④ 已定：抬高 `forkDepthCeiling_`、看 task 数是否随 n 增长，排第一。** |
| 4 | 三档在 `-t 8` 下都不低于纯算术档的一半，逐值一致 | **未达（旧读数已被降级为线索）** | 旧三档 `mod 4.64× / if 5.01× / monte_carlo 4.70× / mc_pi 3.91×`、`call 0.55×`，**但六项条件缺四项**（哪台机器、负载、diag 开关、计时口径均未记录；分母也只给了 `prl -t 1` 一个）⇒ **决策者 `D-1201-119` 把它降级为线索**，要求按验收口径重量（`fvm -t 1` 与 `prl -t 1` 两个分母、`time::timed` 区间、5 次中位、不开 diag、Release），已派活等**工作站静窗**。**`D-1201-120` ① 已裁：`call` 档冻结前修**（"带循环、无可分叉之处的被调图整段交给字节码"），判据 = `-t 8` ≥ 纯算术档一半 + 逐值一致 + poison 下 map 形与 `merge_sort_pure` 各 300 次 0 非正确 |
| 5 | 读数页带窗口元数据 | **未达** | 依赖序 3、4，未做 |
| 6 | 三后端逐行相同；带效应的 each/find/race 各跑一次给原文 | **部分** | 车已落尖（`lane/prl-each-defects @ 19d189427c` ⇒ `9b1bdada8792`，`reading 4 plan(s), 0 red, 0 new`）；**"三后端逐行相同"与三条效应原文未在报点复述**，回执里没有这两项的原文 |
| 7 | 改写后加速不低于改写前，逐值一致 | **部分** | 只落了一条：`filter_keeps_all.cml` 换成 `keep_keeps_every_round.cml`（`50216c5c00`）。其余改写与"加速不低于改写前"的读数未见 |

## 二、冻结前缺陷（到 12-03 18:00 不绿就单件回退）

| 事项 | 判据原文 | 到没到 | 读数或卡点 |
|---|---|---|---|
| 程序里调 `std::run`/`std::nvm`/`std::fvm` 打死进程 | 驱动程序里 `m::main->std::run` 只跑一次、输出与命令行一致、exit 0…；修不好就改成点名拒绝 | **红** | 四条用例（`run_in_program`/`nvm_in_program`/`fvm_in_program`/`run_after_opt`）**rc=1 + `RuntimeDiag::MaxRecursionDepthExceeded` @ `func main()`**；134/139 不再出现，但**整个程序被拒**，`match f->run { case error e => … }` 接不住。用例在 `lane/pass-entry-from-tip`（撞 `pass_call_operator.cpp`，未进尖）。**23:xx 定位（不落枝）**：Debug `-Jobs 1 -vvvv` 两条路各一遍（两份 stderr 全文 6640 / 6644 行）⇒ **`applyFrom` 确实进了 fvm 的 `entryGraph_`**（两份 trace 都有 `<JIT> Entry graph 'answer' not in JIT cache, falling back to interpreter`），**trace 逐行同形、唯一文本差异是算子名** ⇒ **"不同形"不在入口、在跑完回来之后那一步**：`->run` 继续到 `OPER :op/tag_is_error` 并出 `ok`，`->fvm` **崩在紧随的那条指令上**。枝上现状 = 三条绿 + `fvm_in_program` **SIGSEGV** ⇒ 按"静默错 > 崩 > 拒绝"，**崩比具名拒绝更糟，今天不落**（除非能变成具名拒绝）。另：`null` 文件只在**崩的 `->fvm`** 那条出现（带 `stats` 不写、`stats=zz.txt` 确实写、绿的 `->nvm`/`->run` 也不写）⇒ 是**崩那条独有的副作用**，不记成第二个缺陷 |
| 导出三处 | 两条导出出自同一份点边枚举；程序内外 canonical 逐字相同；binary-trees 25 s 内出规范形 | **绿** | ① 点边：`gir` DOT 去 ARGS/EXIT 记号后 **19 点/25 边 == `jgir` JSON 19/25**（另一单图 7/7 == 7/7）；② `canonical=true` 生效：405 行 vs 620 行、`cmp` 有差、两者 rc=0；③ binary-trees `--arg max_depth=2` rc=0 40 ms / `=10` rc=0 219 ms，**旧的 25 s 挂死不复现**。（读数取"含尖的树、18:34 构建"） |
| `std::cpp`：按名字找 `main`；`enum` 撞保留字；c2 链接失败 | 入口取流水线交来的入口函数值；9 个程序 `std::opt std::cpp` 输出与 `programs.tsv` 一致，b1/b2、a2 能出；c2 定位到未定义符号后报 | **绿（修后 12/12 `same`，判据要 9 个）** | 十二格实测（**不带 `--arg`、不带 `std::nop`**）：**出源码 4**（a1 6355 B / a2 36269 B / a4 22915 B / c4 10787 B）、**被拒 7**（b1、b2、b3、b4、c0、c1、c2，`the program has no call of 'main' std::cpp can find` **逐字相同**）、**`PassEffectOrder` 1**（a3，属下一格）、其它 0。⇒ 判据要 b1/b2 能出，**未达**。机制：`main` 名仍在（`program_emitter.cpp:148` 接受 `main$…`），丢的是 `__root__` 里那个指向 main 的 call，拒绝点 `:195-198`；修法方向 = **root 当入口**（只改 `std::cpp`，不动 `std::opt`），已派 `lane-kinds-oper`。**一条被我今晚立了又撤回的"缺陷候选"（19:40 十二格×四份矩阵证伪）**：我一度写"`--arg` 写在 pass 之后还是文件之前会改变结果"。**错，位置不是变量**：`a1_fib.cml --arg n=20` 与 `--arg n=20 a1_fib.cml` 都 rc=0、输出一样。真正改变结果的是**"绑没绑参数" + "有没有 `std::opt`"**：绑了参数 ⇒ `std::opt` 把入口特化到底，`growth_budget of 4096` 到 round 8 仍未到不动点 ⇒ `warning[RuntimeDiag::OptimizationStoppedShort]`，这种"停短"图上 `std::cpp` 的入口判定找不到入口 ⇒ `no call of 'main'`；**不优化（`std::cpp std::nop`）则 12/12 全出源码**（7347…128510 B）⇒ **唯一把 7 格标成"没有 main"的东西就是 `std::opt`**，这才是 `#3` 的判词核心。另：不带 `std::nop` 时源码字节与带 `nop` **逐格相同**，变的只是**退出码**（图落回 `std::run` 又缺参数 ⇒ `EntryArgumentMissing`、rc=1）。⇒ 两份相反读数的历史是**两套不同的调用**，不是同尖两个结果，**没有需要二分的东西**；绑参数那一支仍属 `#3` 未收口的部分（枝上修的是"不绑参数"那半：11/12 出源码）。**九程序对拍（`benchmarks/rq1/matrix/programs.tsv`，构建机 `921863aea9`）**：**8 格一致**（a1/a4/b2/b3/b4/c0/c1/c4，其中 **b2/b3 是新达成的格**），4 格不一致且各有原文——**a2** = `enum` 撞关键字（`const Tree enum{…}`，`cpp_types.cpp:1025` 的 `hint` 没过已有的 `cppIdentifier`；**一行改法已在枝上 `lane/cpp-enum-identifier`，改后 a2 变 `same`、golden 零变化**）；**a3** = `#4`；**b1/c2** = **构建机 `libstdc++.so.6` 只到 `GLIBCXX_3.4.30`、`libcamel.so` 要 3.4.31/32/35/36** ⇒ 链接必失败（b1 与 c2 逐字相同的错、c2 单独 `-c` 编译干净）⇒ **不是 `std::cpp` 的缺陷；判据"c2 定位到未定义符号后报"已经做到** **⇒ 修后读数（尖 `024bbd9cdaa8`，合并树上）**：12 格逐格对，`run.py` 口径 `PASS: 12 of 12 programs agree with std::fvm`（10 格 standalone，b1/c2 是 **bridged**、因构建机缺 `math:bit_xor_l` 独立翻译）；修前那 7 格 `no call of 'main'` **全部转为出源码且 `same`**，a2 的 `enum` 修也落了（输出 36659→36661 仍 `same`）。 |
| `std::opt` 在 a3 上 `PassEffectOrder` | a3 走 `std::opt` 通过，feat/opt 无新红 | **绿（a3 在 `std::opt` 与 `std::cxx::specialize` 下都 PASS）** | `a3_queens.cml std::opt` rc=1：`node 41 of graph 'place$spec3' (:var/get)` @ `a3_queens.cml:15:27`。**无车道**；`#3` 那辆车不许顺手掩盖它 **⇒ 修后读数（尖 `024bbd9cdaa8`）**：`camel --arg n=8 a3_queens.cml std::opt std::nop` **rc=0、无 error**（修前 `rc=1 error[RuntimeDiag::PassEffectOrder]`）；`std::cxx::specialize` 单跑 **rc=0**；`std::opt std::cpp std::nop` 出 31410 B；`benchmarks.queens` **PASS 70.14 ms**。 |
| pass 里 `len(Map)` 读到垃圾值 | 定位表示不符之处，在产出处修；修不了就点名报错 | **绿（按"用例钉住"这一列判）** | **遍里那条不可达**（已查实，不是没量）：一张 `Map` 给不进 pass 的 `with` 参数（入口类型检查直接拒 `Cannot bind the argument 'm' … a value of type 'Map<string, int>' cannot be gi…`）；`graph.cml` 70 个 `export func` 无返回 Map 的接口；`src/stdlib/**` 的遍里一处 `len(Map)` 都没有。落地：新用例 `len_of_map_is_its_items`（成对读 `len(m)`/`len(m->items())`，四后端 + `backends_agree`）⇒ 枝面 `total 217 / pass 217 / fail 0`、`--changed` `241/153/0`；车 `lane/len-map @ 8f2e698bda39` |
| 求导捕获变量 SIGABRT | 四格全过、Release 不 abort、`.macro`/`.opt` 都绿、闭包族的盒在最后一次使用后归零 | **红** | 仍 rc=134（`boxOf+403`、守卫 `!handle->disposed()`）。根因：`runNode` 每次执行套一行计划，而被调图用同一批行跑 fwd+bwd ⇒ 归还两次/持有一次；`balance` 打印无用（`copies = held + kept + takesIt − 1` 恒 0）；幂等守卫否掉（帧 `consteval`、`thread_local` 在 `prl` 下不成立）。正解 = **计划行绑到图实例**（候选 2，冻结后） |
| fold 超线性 | `replace` 单次代价与图规模无关；fold 20001 档不超过 10001 档的 2.5 倍，`GRAPH_STATS` 逐字段相同 | **子判据 (a) 达 / (b) 不可达** | (a) 每次替换 **14,270 ns（图 30,003）→ 15,119 ns（图 60,003）= ×1.06**；(b) 修前 **3.72×**（7712.5→28654.4 ms）、B 方案（每 draft 一份 `WrittenSlots` 快照）**3.53×**（4979.6→17594.6 ms、自检 0 mismatch、命中率 67%）、A 方案估计 **~2.9×**。⇒ **2.5× 给定判据不可达**，B 已 revert（`status` 0 行、重建 binary `sha256 17d1be904f1c` 与干净构建同 sha）。判据改不改归决策者。计时属工作站净窗口，**本轮未在净窗口重跑** |
| cse 重做 | 有车道空出来就做；判据同 W10：千级节点在预算内返回、与 C++ 逐字段相同 | **未达成；收窄修法已作废，改写进论文** | 40 步直链：双侧 `nodes` **86 vs 47**，`edges/opers` 相同；39 个多余的是 **f64 常量 `1.0`**。四个合取项逐项有读数：`kind==Data`、`is_constant`、`!is_written_slot`（40 个 `accesses` 全 `null`）、`same_constant`（唯一 value `0x3ff0000000000000`）——而 `same_constant` 对 **float 故意返回 false**（`opt.cml:70-77`：`case 'int'/'i32'/'bool'` 之外 `case _ => false`，注释写明因读不出标量位、`0.0`/`-0.0` 会被并成一个）。区域相同（链无分支/循环 ⇒ 全回落 body region 0；**导出文档不带 region 是量具缺口，已记**）。三条实验：`cse cse` 仍 86、`fold cse` 仍 86、去掉 `println` 仍差 39 ⇒ 不是递归条件、不是 fold、不是读数链。修法（**收窄版**）：只合并**拼写逐字相同**的 float 常量（`show(a)==show(b)`）；前提读数是 `show` 对 `0.0`/`-0.0` 必须给不同串。判据 `86→47` + `feat/opt` 0 新红；**许可已查**：`cxx_isolation.cse.*` 只比 OPER 不动点、`budget_bound` 是 `nodes <=` 上界、唯一要重跑的是 `camel_passes.cse.after_inline.by_camel_jgir`（整份文档对拍）。**但收窄版撞了资源效应系统的墙（19:30 实测，三跳原文）**：`show` 声明是 `=> string spelling` ⇒ 调用体必须 `uses spelling`，不写就 `SemanticDiag::SpellingNotDeclared`（`opt.cml:79:1`）；写上又是 `SemanticDiag::UnknownResource`（`opt.cml:79:46`）——**资源只能被声明它的模块点名**，`import resource {…}` 本身是语法错误 ⇒ **拼写关在 `graph` 里、`opt` 读不到**，收窄版第③条前提**在 `opt` 里量不到**（读不到 ≠ 没变化 ⇒ 前提不成立，收窄版作废）。**另一条更值钱的读数（三组对照，把 C++ 的判据钉死）**：`std::jgir` 数 DATA 节点（`main` 自己算 1、已减）——`floats`（`0.0 -0.0 1.0 -1.0 1e0 1.00`）：无优化 **6** / `std::cxx::cse` **4** / `opt::cse` **6**；`signed_zero`（`0.0 -0.0`）：**2 / 2 / 2**；`two_spellings`（`1.0 1e0`）：**2 / 1 / 2**。⇒ **`0.0`/`-0.0` 一个都没并**（若按 `==` 会 3→2）且 **`1.0`/`1e0` 拼写不同却并了**（若按拼写会 3→3）⇒ **C++ 的判据是 f64 的位型相等**；而 `opt::cse` 三组**原样不动** ⇒ `86 vs 47` 的差距**全部**来自这里。Camel 侧读不到 f64 的位（`constant::<T>` 受 `is_ordered` 限制），这才是差距的根。**判词：不是修好了，是"改成在论文里说清"**——计划页原文是"有车道空出来就做"，不做不违约；`86→47` 这一晚**不达成**，照实写。冻结后的修法形状：`graph` 模块加一个 f64 常量的**按位相等**查询，`same_constant` 加 `case 'float' => …`（API 增加，归决策者） |
| E9 的 `rc10_seed186` 迁进 feat/opt/e9 | 今天还崩就列为冻结前缺陷 | **绿（甲向：修好）** | 被 **pre-push 的 process-trace 规则**拒（不是撞车、不是被拿掉）：`test/plans/feat/opt/e9.plan.toml:1457` 注释里带"负责人 2026-11-26"。已派人只删那半句、语义不动重交一笔。另：这条用例原先承担的 `probe.corpus_arm.fannkuch_model` **已随回退转 PASS 31.16 ms**，缺陷本身另记在 `internal/work/ssa/history.md` **⇒ 复核（`a78c448e03`，构建 19:14:09，`--version` 自报 `ga78c448e03`）**：四条直跑 `without_the_pass`/`opt_fold`/`std::cxx::fold`/`std::opt` **rc 全 0、stdout 全 `0`、stderr 空**；e9 计划 `[PASS]`×4、`total 240 / pass 72 / **fail 0**`；**无具名拒绝**（不是 `LoweringNotImplemented`）⇒ 落在甲向。保留一句：只证明这个程序不再崩，同机理其它程序是另一件事。 |
| 求导库效应次数复测（`D-1201-106`） | 三个程序库与引擎都是 1 次；有 0 次就是静默错，冻结前必须修或点名拒绝 | **绿** | 三程序取自 `benchmarks/rq3/autodiff/check.py:33` 的 `PROGRAMS`：`rnn_varlen`、`adaptive_ode`、`early_stop_train`；命令 `camel <p>.cml std::fvm --arg mode=0 --arg reps=0`（与 `std::nvm` 同）⇒ **6/6 格全 `library_writes=1 engine_writes=1`**，`silent_zero=0`、`other=0`、`no_line=0`、rc 全 0；`rnn_varlen` 旧值也是 `1/1`（**无退化**）。旁证：钉子用例 `library_effect_runs_once` 在当尖绿（该计划 `total 128 / pass 69 / fail 0`） |

**十项计数：绿 6（导出三处、`len(Map)` 按用例钉住、求导库效应次数、`#3` `std::cpp` 入口、`#4` a3 `PassEffectOrder`、`#9` `rc10`）· 红 1（`#1` 程序里调 `std::run` 打死进程——修在枝上，fvm 那条还带 SIGSEGV）· 排冻结后 1（`#6` 求导 SIGABRT）· 子判据半达 1（`#7` fold）· 判据未达成 1（`#8` cse，改写进论文）**；十项里**没有"读不到"**了——每一格都有判词，其中 2 格从"读不到"变成绿，1 格从"待修"变成"不在判据内（论文说清）"。**晚间四条新发现（不在这十项里）**：① 循环里每轮新建的 Program 与图版本不被回收（`programs 558→6043`、`versions 609→6094`、峰值 1.5→14.0 MB，对照 A 三档恒定 4/4、22/22 ⇒ **与 autodiff 无关**）；② `--arg` 的位置会改变 `std::opt` 的结果（待 2 号矩阵判词）；③ 构建机 `libstdc++` 只到 `GLIBCXX_3.4.30`，`libcamel.so` 要 3.4.36 ⇒ 链接类读数在本机不可得。④ **`std::opt` 会对合法程序报 `RuntimeDiag::PassInternalError`**（值特化绑掉常量实参后**剩余实参与剩余口错位**：`r1(4, a36+1, 'x')` 里第三个实参滑到第 0 个 int 口上；15 行最小程序与 seed 25 原程序都复现，`std::fvm` 打对 `R 16`，`std::opt` 报 `graph '__root__' node 11 (10): passes a string as ordinary argument 0 of 'r1$spec10', which takes a int`）⇒ progen 的"17"是**17 个格子栽在这同一条内部错误上**，不是 17 个错值；位置 `draft_inline.cpp:1528-1544`（删实参处）⇒ **已授权在 `#4` 车之上堆叠修**，2 小时盒。

**当日全量层基线（尖 `6b3f07a7706f`，--tier all --backends all --jobs 6，19:16:18–19:38:35，wall 1337 s）**：`total 16557 / pass 16331 / fail 23 / skip 166 / known 37 / signal 2`。与 17:44 那份（尖 `862935d59d70`，`16523 / 16293 / 26 / 166 / 38 / 2`）逐名比：**少 5 条**（`catalog.doc_is_generated`、`catalog.coverage_zero`、`fixes_apply`、`selfchecks.architecture_guards`、`probe.corpus_arm.fannkuch_model`——最后这条是回退生效、实测消失）、**多 2 条**（①`docs.links.citations` = `e9.plan.toml:1461` 的行号引用，已派`lane/plan-cite-symbol` 改成符号引用；②`registry.docs_complete` = `graph.cml` 的 `sync_inputs`/`order_inputs`/`users`/`value_users` 缺文档）。另 `gate.plan_inventory` 与 `gate.case_ledger` **根因同一行**：`stress/mm/gc.plan.toml` 有 46 条慢测试而 `SLOW_PLANS` 没点名（今天 `gc_root_window` 那批留下的），已派 `lane/misc-slow-plans`。**三条基线红单列、不计入快层**：`transpose_loop_escape.two_values_of_two_kinds.nvm 127.52 ms`、`var_pipelines 78.04 s`、`backend_differential.tree 749.50 ms`。**口径**：这一轮在 `load 46.08 / 37.33 / 36.53`（32 核）的忙机上跑 ⇒ **对错作数、时长一律不当性能读数**（铁律 22）。

## 三、论文读数（`D-1201-103/104/107/108/110/111`）

**清点判词：五条一个都没开工（0 条数齐 / 0 条部分 / 5 条没开工）。** 清点原文：

- `runtime-cost.csv` **不存在**（全树只命中量具设计页 `internal/plans/2026-11-30-runtime-cost-probes.cn.md`，19 行）；**8 个占位 0/8 填**；①②④⑤⑥⑦⑧ 需工作站窗口、③ 需构建机。
- `internal/reports/cc-*.md` **只有 1 个**：`cc-2026-12-01-prl-p0-acceptance.cn.md`（36 行，P0 有根交接的 poison 正确性读数，**不是论文数据、不引 CSV**）。
- 真实产出目录 `benchmarks/cc/paper-data/` **只有脚本**（`paper-data.mjs` 572 行、`check-headers.mjs` 188、`columns.json` 77、`reread-manifest.json` 611、`reread-plan.cn.md` 73、`bounds-timed.cml` 37），**无结果 CSV**。
- 13 份论文 CSV 全在 `internal/plans/paper-data-mock/`，表头原文 `# mock data: invented to show the layout; not a measurement`（RQ1 六份 17/10/10/8/6/6 行、RQ2 六份 11/4/4/6/11/9 行、**RQ3 无 CSV**、runtime-cost 无文件）；全树 `*.meta.json` **0 个 ⇒ 四件套 13/13 全缺**。

| 序 | 判据原文 | 到没到 | 读数或卡点 |
|---|---|---|---|
| 1 | 运行时代价（契约页第三节 8 个占位，`runtime-cost.csv` 长表） | **未开工** | 0/8；`cap-probe` 已派：先立"8 行 = 占位 · 夹具 · 命令 · 机器 · 落点 · 判据"，③ 现在在构建机跑，其余排 22:05 工作站净窗口 |
| 2 | RQ2：H2 累加消融、`std::jit` 对照、`#gpu` 对照、热函数按新口径重测 | **未开工** | 只有 mock，无读数 |
| 3 | RQ1：perf-matrix（含 cpp / cpp_opt 两列）、perf-startup（cpp 行为三段之和）、perf-b1-size、perf-e-size、perf-cores、perf-bounds | **未开工** | 只有 mock；`cpp` / `cpp_opt` 两列依赖第二节那条 `std::cpp` 缺陷——该缺陷已在枝上修好（12 格 11/12 出源码），**列的气数取决于它几时进尖** |
| 4 | RQ3：量化精度与界、梯度时间比、故障注入、rewrite-eqsat、rewrite-native、N2、N3 | **未开工** | **连 mock 都没有**；已要求先列"能复用今天读数 / 要从零跑 / 缺什么" |
| 5 | 已有记录复核：求导库规模、E9、梯度误差 | **未开工** | E9 见第二节（枝已修、待落尖） |

**风险一句**：论文的数字目前**只有 mock 与脚本**，没有一份带四件套的真读数；距截稿 12-04 20:00 不到三天，其中 7/8 个运行时代价占位要工作站净窗口。已就"第三节是'必须真有数'还是'能跑的跑、余下写实状'"问决策者。

## 四、SSA（不受冻结限制）

- **分母**：`--lowering ssa` 全跑 **3174 / 3170**（+1 是新探针进语料）；`a branch arm` **2 → 0**（分支携带已落，`7a037aed565f` → `19e738f91f`）。
- **`var` 形参写回（方案 A）**：**未开工**（今晚只做了回退与缺陷卡）。
- **今晚的回退**：SSA 写回放开那批（`16cd4ecc598b`）已 `revert -m 1`（8 文件 +31/−383），因为放开之后 `branch_arms` 的不变式上没有答案（`fannkuch` 内部错误）。缺陷卡落 `internal/work/ssa/history.md`；`lane/ssa-var-param-call` 在不变式有答案前**不得落**。
- **`copyNodeOf` 按甲删去**：未动。
- **20:0x：静默错改成具名拒绝（已落尖，`a2bb4d9d34`）**。`--lowering ssa` 下"一臂写、另一臂读"的名字原会被**静默读成错值**（生成器 `pc` 派发恒真），现在拒绝为 `SemanticDiag::LoweringNotImplemented`；`ArmCrossingValue`（`arm_crossing.ssa` `12:5`）**优先级不变**、仍走原诊断。`ssa_lowering` 计划 **27/27**、`arm_crossing.ssa` PASS 29.90 ms、`legacy.nvm/fvm/jit` 三条同绿。
- **爆炸半径（110 例，尖 `e229d06ec6` 对改前 `024bbd9cda`）**：(a) **救 3 条**（`generators_error_element` / `generators_sync_order` / `yield_multi_value`，改前 `rc=124`、stdout 30.2 MB / 7.1 MB / 0 B → 改后 `rc=1` 具名拒绝）；(b) **误伤 1 条**：`generators_early_stop.cml`（改前 `rc=0`、stdout **14 B 正是计划里的 `expect_stdout_exact`** ⇒ 改后 `rc=1`）—— 它与 (a) **同形状**，只是消费循环靠 `while acc < 2` 结束、没踩到被污染路径，**它的"对"是碰巧**；**闸门影响 0**（`stream.plan.toml:1101-1126` 那两条不带 `--lowering ssa`，默认 lowering 仍 `rc=0 / 14 B`）。(c) 其余 106（`0→0` 47、`1→1` 59、`1→0` **0**、改后 `rc=124` **0**）。**决定：接受这次能力收窄**，不为一条碰巧跑对的程序放松拒绝规则。
- **正解设计页已成（未改一行代码）**：部件 1 = 臂级回滚栈（漏点唯一是 `ssa_env.cpp:138` 把绑定写进**外层**区域表）、部件 2 = `beginBranch()` 入口快照（`before_` 现在只在写时记 ⇒ 正确性依赖建臂顺序）、部件 3 = JOIN 合 φ（`branchCarry` **已存在且正确**，基本不动）；验证矩阵 V1–V7（含 **V5 `generators_early_stop` 必须回绿 14 B**、**V6 `generators_sync_order` 与默认 lowering 逐字相同**、**V7 反向：只做 1+2 必须回到 `rc=124`**）。**`ssa` 一节不受冻结限制**，已按此矩阵开工（`lane/ssa-arm-bindings`），收尾时删掉那条拒绝、`ArmCrossingValue` 优先级不变。

## 五、整层读数

- 今日最近一次 `-Tier all`：**17:44–18:07**，`862935d59d70`，`total 16523 / pass 16293 / fail 26 / skip 166 / known 38 / signal 2`，1392.7 s。与 15:45 那份（尖 `96db47a27a`，`16511 / 16263 / fail 45 / known 37`）比：**红 45 → 26**，15:45 里由 `opt-cse-map` 带来的 11 条 `camel_passes.cse.*` 与 `loop_collect_copy` 那 2 条已随回退消失。
- 26 条里：`var_pipelines`、`backend_differential.tree`、`transpose_loop_escape…nvm` 是基线三条；`docs.links.questions_index` 是**过期读数**（当场实跑 `the pending table lists 308 row(s) … as the header says`，exit 0）；`probe.corpus_arm.fannkuch_model` 已随回退**转 PASS**；其余为簿记未跟上的计划/目录账。
- **下一份 `-Tier all -Jobs 1`** 按计划最晚 **12-02 16:00** 起跑；05:00 的定时读数照跑。

## 附、今日的账（供交叉核对）

- **晋级 111 已发布**：`develop 10c6195f4ff0 → 7bf0db084c27`；`total 7518 / pass 7491 / fail 1 / skip 23`，**新增红 0、消失红 0**；唯一红是基线 `transforms/transpose_loop_escape.two_values_of_two_kinds.nvm`。
- **一处我自己的错，已作废并更正**：`std::cpp` 十二格我先报"4 发源码 / 6 干净拒绝 / 1 `PassEffectOrder` / 1 其它"，审计车道在同尖自量后推翻（先后两版：1/10/1/0 也作废），**正确形状 4 / 7 / 1 / 0**；差异来源是**命令里 `--arg` 的位置**。
- **另一处口径更正**：晋级只读**快层**（红表 1 行），我说的"26 条红"是**整层**的表，两层不能逐名比。
- **需要决策者裁的（已问，未回）**：① fold 的 2.5× 判据要不要改写；② `moved-entries` 的"1 旧名 → 3 个带后端后缀的读数名"表达不了（`promote.mjs` 是元层），A/B/C 三条路，默认 A；③ 十项在 12-03 18:00 前不可能全绿，"冻结前必须绿 / 冻结后做"要不要分两栏。

**落车与冻结前快层判据（20:2x）**：今晚的合并队列按"单枝小车、插队落"的顺序前进，integration 尖已从 `6b3f07a770` 走到 **`28ea85edadf9`**——
- `lane/plan-cite-symbol @ 78acc6e03e` ⇒ 合并提交 `1b5774d8576b`（尖 `7f88c6d0baca`）；**合并树上 `check-doc-links.mjs --citations` EXIT=0**（`1301 of 1301 symbol citation(s) verified, 2868 path citation(s) across 7859 file(s)`）⇒ **全队每次 plan 运行 exit 1 的根因清掉**。
- `lane/ssa-lowering-hang @ 69986058b2` ⇒ 合并提交 `a2bb4d9d34a1`（SSA 静默错改具名拒绝）。
- `lane/opt-spec-arg-pairing @ 2dfd2cf68a` ⇒ 尖 `28ea85edadf9`（`std::opt` 的 `PassInternalError`）。
- `lane/len-map-comment` 被 pre-push 钩子拒：新增注释里写了"cse 被回退在哪一笔"这类**过程史**（钩子只认"注释说代码做什么、为什么"）；已让车道按固定基点 `6b3f07a770` 重做**一笔**（措辞去掉提交号与"reverted"），再换底到 `28ea85edadf9` 重交。
- **冻结前快层判据（尖 `6b3f07a770`，`-Tier fast -Backends all -Jobs 6`）**：`total 7526 / pass 7499 / fail 1 / skip 23 / known failures 3`，唯一红是基线 `transpose_loop_escape.two_values_of_two_kinds.nvm 111.05 ms` ⇒ **快层新红 0**。
- **`registry.docs_complete` 定性**：`meta.json` 的 `exit_code: 0`、`verification.ok: true`，唯一 failure 是 `used 94580 ms of CPU against a 360000 ms timeout, below the 4x margin`（`cpu_limit_ms 90000`、`cpu_margin_x 0.952`）⇒ **忙机下的 CPU 预算红，不是甲、也不是文档缺**；13 行 `graph.cml … binds n` 是"只在绑了名字时才编译"的正常分类。处置：**不动预算**（那段界已抬过两次），登记为"负荷 46 下的预算红"。

**决策者 22:0x 三连派工（`D-1201-116` / `117` / `118`，属 prl 加速那一格，冻结前完成）**

- **`D-1201-116`（taken）**：**一个**编译期开关 `CAMEL_PROFILE`，只由 profile 构建定义；profile 的优化参数改成与 Release 相同再加 `-g`；`execPlanCountsAsked` / `forkCountsAsked_` 并进它、删各自闸门；执行计划与分叉计数、prl `diag` 统计、`std::profile` 的内部计数与计时全归它；**计数按线程各记各的、结束汇总，不共享原子变量**（开诊断不能扭曲并行读数）；Release 上要诊断**点名报"这些计数只在 profile 构建里有"，不输出 0**。⑥⑧ 的计时对照需工作站净窗口，**标记待净窗口**，不在 load 40+ 的忙机上量。
- **`D-1201-117`（declined，被 118 取代）**：`profile` 层与"Release 上明写跳过：要 profile 构建"两条作废；已按它派出的 `lane/profile-tier-plans` 当轮叫停（0 提交、枝已删），**测试面一行不改**。
- **`D-1201-118`（taken，取代 117）**：**合并建 profile、不建 Release**；开关一律 `if constexpr (kProfile)`、**两类构建都要过编译**（判据加"Release `-Werror` 下 0 警告 0 错误"）；合并闸门与晋级读的**全部用例**（含计数行那几十条）在 profile 构建上跑；**Release 每次晋级与每日整层各建一次**，只跑三条（产物无计数符号、要诊断点名报、工作站计时）；合并工具与 `camel-remote` 构建配置**参数化、默认 profile**，**开关落地后才落**。
- **一处会漏口径的洞（已报决策者，默认"不修不切"）**：`scripts/lib/own-reading.mjs` 的读数记录**没有构建配置字段** ⇒ 合并默认切 profile 后，**一条 Release 上取的读数仍满足 `laneReadingCovers`**、合并会跳过重读。在记录带 `config=` 并纳入比较之前，**不切默认值**；另需 `[provenance]` 行加 `config=`（否则两份读数在记录里分不开）、并把"闸门基线整体切换"当**切换日**处理。

**20:1x 追加（决策者 119 / 120，以及两个"闸门自己会漏"的读数）**

- **`D-1201-119`（taken）**：`monte_carlo 4.70×` 的六项条件**齐 2 缺 4**——线程数是 `-t 8` 对 `-t 1`、分母是 **`prl -t 1`**（不是 `fvm -t 1`）；**哪台机器、负载、diag 开关、计时口径全未记录**。同期同题另有一组工作站读数（绑核 0..15、`priority High`、`powercfg MIN`、5 次中位、Release）是 **2.28×/2.93×**，与 4.70× **不是同一个夹具尺寸** ⇒ **两组数不能互相顶替**。已按验收口径派活：5 程序（`monte_carlo` 必须 `seeds=16 m=200000`、`mc_pi`、`mod`、`if`、`call`）× 默认宽度与 `-t 8` × 分母 `fvm -t 1` 与 `prl -t 1`，`time::timed` 区间、5 次中位、不开 diag、Release，等**工作站静窗**。
- **`D-1201-120`（taken，四条裁定）**：① **`call` 档冻结前修**（统一"带循环"的两条规则：带循环、无可分叉之处的被调图整段交给字节码；判据 `-t 8` ≥ 纯算术档一半 + 逐值一致 + poison 下 map 形与 `merge_sort_pure` 各 300 次）；② **`frame.h:154` 读未初始化槽属 prl 正确性、冻结前修**；③ 序 2 两处持区等待已由 P0 顺带满足、**收下**（①的 600 次 poison 就是它的验收）；④ **抬高 `forkDepthCeiling_` 看 task 数是否随 n 增长，排第一**；仍恒为 63 就报真正卡住的那一行。
- **`D-1201-118` ④ 现在有两处硬阻塞（都在等决策者）**：① `scripts/lib/own-reading.mjs` 的读数记录**没有配置字段**，直调实测三种形状：`记录 config=Release / 合并要 Profile` ⇒ **`{"ok":true}`**、`记录里没有 config` ⇒ **`{"ok":true}`**（连没署名的老读数也放行），而 `fast/slow`、`脏树 dirty=3`、`只读部分用例` 三条**都正确拒绝** ⇒ 函数在咬、**唯独缺 `config` 这一条**；② **`out/latest` 是 Release 与 profile 共用的**（`collect-out.js:44-46`：`profile → RelWithDebInfo/latest`）⇒ **"profile 跑对错 + Release 跑三条"在同一棵树上先后做不到**（profile 建完就覆盖 Release），需要给 profile 独立 tag（`out/profile`）并四处一起动。**默认：两处不堵上，合并默认值不切 profile。**
- **两道闸门今天修好并落地**：`gate.plan_inventory` / `gate.case_ledger` 修前 `[FAIL]` + 四条 stderr（`gc` 46 / `gc_elder_exhaustion` 22 / `gc_soak` 22 / `handoff_prl_poison` 1）+ `4 problem(s)`，修后**双 `[PASS]`**，`read 531 plan file(s)` **修前修后一字不差**（`plan-kinds.mjs` 的整树口径未动）⇒ **没少读**。改动只 `scripts/plan-inventory.mjs` 一处（元层，按铁律 18 的"一行级明显错误"例外批的：实现与它自己 `:57-62` 写下的意图不一致），决策者不同意即回退。

**20:3x 追加（今晚第二批读数：prl 帧语义、GC 触发点、求导归还行、SSA 部件 1+2 与一张卡）**

- **`origin/integration` 已到 `0e4138c112`**（今晚这一路：`a94b2fa92d` `prl-parallel-default` ⇒ `53c94b0a497a` `ast-parent-fix` ⇒ `7cc1a9d48d` `cse-float-bits` ⇒ 两笔合并后"生成物检查并重生成" `cf85d2b700`/`0e4138c112`）。未合 `lane/` **24 条 > 20** ⇒ **分支闸关着**，`#6` 候选 2、`promote.mjs A` 两件已备好、等枝格。
- **`frame.h:154`（未初始化槽）已修好，等 `-AsMerge`**：根因是 `each` 扇出给每个 block 的帧**整段拷贝了父帧动态区**，其中 `4~7` 是**循环条件/体自己**的槽、块开始时一个都没跑（Debug 哨兵命中）。缺的那个槽是 **`stateSlot`(8)**，`join=Position`/`keep=0` ⇒ `if (keep)` 没给它建数组，而且**它不是任何节点的边**（是 plan 自己的字段）⇒ "块内节点 reads 并集"那套枚举**天生盖不到它**（这解释了上一版只拷 reads 仍 SIGSEGV）。修法（`taskflow.cpp` +52/−5）：块帧只装 ① 循环自身节点读的**外部**输入（去重）② `loop.stateSlot`；循环体内节点的槽一律不拷。`Guarantee` 一字未动、读侧无兜底、真·空帧仍在。读数：Debug `-Jobs 1`/`-Jobs 8`、Release 三种都 `41/26/0`，`concurrent_alloc.prl_fans_out` PASS 86 ms。⇒ **prl 帧语义定论：块帧装的是"这一轮要读的外部值"，不是父帧的一张照片。**
- **序 3（`forkDepthCeiling_`）有答案**：上限从 `2+log2`（32 worker ⇒ 6 ⇒ 63）抬到 `2+2·log2`（⇒ 10）、**只改这一处、预算公式一行未动**。`task_graphs`：1e5 **15**、1e6 **127**、8e6 **144**（`budget_left` 129/17/**0**）⇒ **计数随 n 增长、不再恒为 63**，但 8e6 停在 **`144 = 4·workers+16`**、预算先耗尽 ⇒ **真正卡住的是 `taskflow.cpp:1641` 的 `!takeTaskGraphBudget()`**（定义 `:637`、写入 `:1390`）。**结论与设计一致**：计数仍是"机器的一个函数"，抬上限只是把天花板从 63 换成预算。并发正确性：抬高后 `-t 8` 三次 checksum 全 `7999999`（与抬之前**逐值一致**）、`gave_up=0`、`prl_handoff_functional 4/4`。
- **二④（`Program` 不回收）判词翻转：不是"谁钉着"，是"回收没被触发"**。五处排查（`specializations.h:127-186`、`fastvm.cpp:1712-1730`、`program.cpp:396-417`、`graph.h:1583-1591`、`gen.cpp:247-275`）**逐处实测都没钉住**：`--gc-stress safepoint=1` 1e4 轮后 `5/55`、退出时 `0/0`。根因两行：`collectIfGrown()`（`program.cpp:241-249`）每 1MB 触发 `collect()`，而 `collect()`（`:492-496`）开头 **`if (running_ > 0) return;`** ⇒ 整段循环全被静默跳过；`noteGrowth()`（`:251-255`）门槛 `collectionFloor_ = --gc graph_mb` **默认 64 MB**，1e4 只到 18.9 MB、3e4 到 56.6 MB ⇒ 一次请求都没发。读数：**1.9 / 18.9 / 56.6 MB（1.89 KB/轮）**、`major=0`、`coll=1`、`programs_max=versions_max=0`。**裁定：不修策略、按探针文档命令（`--gc graph_mb=1`）落用例守"存活集有界"，峰值线性长作独立读数上报。**
- **`#6` 求导捕获变量 SIGABRT：机制查清（仪表实测）= over-release、跨图共用计数器、收口落在调用方**。会炸形状 `pos=20` 那对 `give-back` 把计数降到 0（`1->0`）后 `state::get` 读到已释放盒子；不炸形状**没有 `pos=20` 那一对**。两个盒子都严格 `1 + retains − give-backs = 0` ⇒ **不是泄漏**。行落点原文：`atPos=20 atKind=OPER atUri=autodiff:grad valueUri=state:ref packed=1`，而**被调的 28 节点图还在 pos 9/11/23 读同一盒子**。⇒ 候选 2 范围比预想小：**进入计数今天已有**（`pos 3/4` 的 retain 在 `state::ref` 产出处），只需把**出口收口下沉到被调图出口**（与 `applyRefEntriesForLoopExit` 同构）。两条附记：`exec_plan.h:346-350` 注释说"行不落、值算 kept"**与实现不符**；`box_of_a_round` 在尖上是 **rc=134 abort**（不是注释里的 `4/2/2`），病因不同，**候选 2 改完它必须仍是 abort、一动即越界**。侦察页 `D:\Temp\recon-D-1201-124.md`（137 行，仓库外）。
- **`#8` cse（`bit_pattern`）已排车**（`lane/cse-float-bits @ 10de7e2cfa`，已落 `7cc1a9d48d`）：`floats 6→4`、`two_spellings 2→1`、**`signed_zero` 仍 2/2/2**、40 步链上 `opt::cse` 与 `std::cxx::cse` canonical jgir **逐字节相同**、`feat/opt 1221/552/0/669`、`-AsMerge 4614/3331/1/1282`（唯一红 = 基线）。**第 5 条 `86→47` 的原探针不在仓库**，车道自建链读数 `none=82/cxx=5/camel=5`，**拒绝拿近似数充判据** ⇒ 该条记"探针缺失、未复现"，报决策者定。
- **`IgnoredSideEffect` 退役已排车**（`lane/retire-two-effects-diags @ 1abc4b4603`）：registry `712→711`、examples `333→332`、`--check` **exit 1（2 problem）→ exit 0（340 codes）**、`--verify-doc` exit 0、`grep src/` **5→0**、快层 `3168/2242/1/925`（唯一红 = 基线）、慢层诊断计划 `62/62`。`TopLevelVarMutable` 与 `EditBlockTypeNotAFunction` **尖上已做完**（`.fix(...)` 与 `none:` 都在），**没有重复造提交**。`check-generated.mjs` 在主机上因 `/tmp` 副本缺 `node_modules` 拒跑 ⇒ 记"主机不可得"，**不为它改工具**。
- **SSA 部件 1+2 已交（安全点 `e92ce403f1`，3 文件 +69）**：臂内首次写记下原绑定、`endArm` 逐条写回；`V1 two_writes_in_arm` rc=0 与默认 lowering 逐字相同、`V2 arm_join` rc=0、**`V3 arm_crossing` 由"被拒"变成"rc=0 / `[1]`，与默认 lowering 逐字相同"**（绑定正确后图里没有跨臂节点，`ArmCrossingValue` 不再命中 ⇒ **用例期望过期，改期望归决策者**，我没动）。`V6 generators_sync_order` **仍 rc=124**：病灶不在派发成员取法（两边 `dispatch` 都是 round 形、`:509` 取的都是 round.point），在 **`builder_generator.cpp:426-459 yieldArm` 的 pc 写**（SSA 下 `valueNodeOf(visit(write))` 拿回纯常量、不是写节点 ⇒ 三个生成器步各少一个 GATE，**legacy 20 / ssa 17**）。两次"把 `__gen_*` 留在 cell 形"的试法都 **编译期 SIGSEGV**；立卡后实测**降级**：`uncaught_exceptions()` 四次全 **0**、同源码重建回到 **rc=1（3/3）**、加一行 `fprintf` 就从 139 变 1 ⇒ **"异常展开中重入"作废，改判"代码生成敏感的不稳定崩溃（UB 嫌疑）、`#0` 未还原"**；危害是让"读路径判不合格"这类修法**不可信**，修法只剩 A（`buildFuncBody` 预热 `ssaScan_`、查询只读），**不声称能修掉崩溃**，回归口径"连建 3 次 + 连跑 3 次不许 139"。
- **`CAMEL_PROFILE` 开关停在安全点 `9fd93f3613`**（11 文件 +359/−117、`smoke 3/3`、能编过）：`kProfile` 由 CMake 按配置给、全 `if constexpr`；两个运行时闸门（`execPlanCountsAsked`、`forkCountsAsked_`）**删成每线程计数、结束汇总**；Release 上要诊断改为**点名提示（不是 0）**；profile `-O2→-O3`。**判据的度量尺已备**：六处"诊断用"站点逐条落到产物实名（`noteForkCall`、`task_graphs=` 串、四个 `execPlan*` 静态量、5 个 `FastVMSchedPass::stats*`、`SYNC_RUNTIME_ORIGIN` 只能上源码判据、532 个 `effect_trace::*`），**实施前基线**：`libcamel.so` 有 **`nm` 29,270 行 / 612 个计数符号**、`strings` 命中 `COUNTS execPlanOf`/`task_graphs=`/`[prl] offered=`/`"refSlots":`/`payload_sha1`，**且没有 `CAMEL_PROFILE` 这个名字**。
- **论文计数读数有底稿**（`internal/reports/cc-paper-counts.cn.md`，未提交）：13 份 CSV 逐列分**计/时/对/缺**四类；构建机树 `f4eb960813` 上数出 `opt.cml 727`/`rules.cml 599`/`rewrite.cml 288`/`vmap 664`/`int8 71`/`jvp 2667`/`transpose 1938`/`transforms.cml 31`（合 6985）、**C++ 侧 `std/cxx/opt` 8996 行**、`graph_space` 6 条用例、`perf-bounds` 的 `bound=1224/2248/4296`（**约定上界不是实测**）；`runtime-cost ③` 三档并入（`versions 910/2992/9737`、`programs 859/2942/9686`、`collections 4/8/12`、`peak_kb 1786/5368/17389`）。**四件"没成数"按性质分开**：`libraries.rules/operators` 是**缺读法**（真实形制：规则是 `Rule` 值、注册是 `OperatorGroup::create` 全树 **153** 次）、`perf-e-size.pytorch` 是**缺配方**（按决策者 §三④ 写 eager 版）、`⑦⑧` 前端占比**按口径不算缺量具**（`std::nop` 墙钟 ÷ 完整运行墙钟）、`stage-faults-*` **是我漏抄**（E9 6 页记录、逐条抄待补）。**计时列一律等窗口**。
- **窗口与机器口径（一条可能污染整批读数的问题）**：提速车道的 `build-info` 带**构建机**特征（`88zjwei`/`footprint`/`ccache`）⇒ 按铁律 22 **构建机上量的计时一律不可比**。已裁定：**22:05 窗口归有绑核口径的那条线**（绑 `2..9`/High/高性能/`[gate]`+`[reading]` 两行/不静记 `NO CLEAN WINDOW`），**一台机器一个计时跑者**；`prl` 默认与 `prl -t 8` **同一组 8 核（mask 0x3FC）**、两条 `-t 1` 分母**同一单核（mask 0x4）**，两个 mask 分开写；`fx_arm_*`/`monte_carlo_timed`/`mc_pi_timed` **今晚不入树也不跑**（尖上无文件），要全文 + sha256；**23:00 硬收**（`mcpi` 3 min → 144 格 35 min → 最多 40 分钟宽度块，超时截断并写明截到第几格）。
- **主检出一处被写脏，已复原**：`D:\Projects\Camel`（develop @ `7bf0db084c`）出现 2 处未提交改动（`diagnostics/examples.tsv`、`registry.tsv`，内容正是 `IgnoredSideEffect` 那三处删除）⇒ 是车道在主检出里跑了一次生成/改表；已 `git checkout --` 复原，`status` **0 行**。已要求：车道写文件一律用工作树绝对路径、交回里加一行"主检出未被本事项触碰"。
