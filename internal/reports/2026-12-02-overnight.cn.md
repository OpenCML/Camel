# 12-01 18:00 → 12-02 06:00 报点（00:00 一版）

> 本页逐格对 `internal/plans/2026-12-01-18-to-06.cn.md` 的每一行写一行：**格 · 判据原文 · 到没到 · 读数或卡点**。00:00 与 06:00 各一版，第二次覆盖改写同一页，不追加流水。
> 口径：构建机只判对错；计时只在工作站，且只在净窗口；每条读数带命令、层、树 sha、机器。**"当尖"以写这一行时的 `origin/integration` 为准**；尖上若无构建，写"哪棵树 + HEAD + 构建时间"，不写成"尖上构建"。

**当前状态**：`origin/integration` = `7bf0db084c27`（18:37:13）；`origin/develop` = `7bf0db084c27`（晋级 111 已发布）。今日 18:06–18:37 落车 6 辆（`49060f192a`、`19d189427c`、`244d2679d9`、`8554df0e52`、`920a95a258`、`06c796bb2b`）+ 回退车一笔（`0850e802fc1f`）。

## 一、`prl` 加速（定版前必须完成）

| 序 | 判据原文 | 到没到 | 读数或卡点 |
|---|---|---|---|
| 1 | poison 默认宽度、`-t 8`、`-t 1` 各 300 次，不开 poison 300 次，全部 0 非正确；`prl_handoff_functional` 绿、`gave_up=0` | **未达** | 只有一半：`handoff_prl_poison` 300 + `merge_sort_pure` 300 ⇒ `total 600 / pass 600 / fail 0`（枝 `lane/prl-parallel-nested-subflow @ 8ac85154e2`、`-Jobs 1`）。**四档矩阵未齐**（默认宽度 / `-t 8` / `-t 1` / 不开 poison 各 300），`prl_handoff_functional` 与 `gave_up` 两项未报 |
| 2 | 等待出区、等的值进帧；map 形与 `merge_sort_pure` 各开 poison 300 次 0 非正确、`gave_up=0`；feat/para、smoke 无新红 | **未达** | **无车道、未开工**。这一格与序 1 共用同一把有根交接，排在序 3 之后 |
| 3 | diag 的 task 数随 n 增长、不超过上限式；叶子段 ≥3×、合并段不慢于串行；同参数（1e8/1e6）区间 ≥5×（今天 3.27×）；8e6/1e4 夹具不慢于串行；逐值一致 | **未达（但有决定性读数）** | `diag`：n=1e5/1e6/8e6 **三次都是 `task_graphs=63 workers=32`**，上限 `4×32+16 = 144` **从未用完**；叶子段 `time::timed` 串行 250,964,571 ns vs 并行 240,877,205 ns = **1.042×**；总区间中位 560.3 ms vs 681.9 ms（load 42–56，**不可比**）。⇒ 卡的 0.319× **不复现**；"取不到预算就 inline"那条补丁是 **no-op（429 行读数全绿也不合）**；根因指向 **`forkDepthCeiling_`**，`task-663` 正在核（抬高上限后 task 数是否随 n 增长） |
| 4 | 三档在 `-t 8` 下都不低于纯算术档的一半，逐值一致 | **未达** | 未开工（先要读帧池补货/换出计数，再核 if 那档每轮取还几次 `Frame`） |
| 5 | 读数页带窗口元数据 | **未达** | 依赖序 3、4，未做 |
| 6 | 三后端逐行相同；带效应的 each/find/race 各跑一次给原文 | **部分** | 车已落尖（`lane/prl-each-defects @ 19d189427c` ⇒ `9b1bdada8792`，`reading 4 plan(s), 0 red, 0 new`）；**"三后端逐行相同"与三条效应原文未在报点复述**，回执里没有这两项的原文 |
| 7 | 改写后加速不低于改写前，逐值一致 | **部分** | 只落了一条：`filter_keeps_all.cml` 换成 `keep_keeps_every_round.cml`（`50216c5c00`）。其余改写与"加速不低于改写前"的读数未见 |

## 二、冻结前缺陷（到 12-03 18:00 不绿就单件回退）

| 事项 | 判据原文 | 到没到 | 读数或卡点 |
|---|---|---|---|
| 程序里调 `std::run`/`std::nvm`/`std::fvm` 打死进程 | 驱动程序里 `m::main->std::run` 只跑一次、输出与命令行一致、exit 0…；修不好就改成点名拒绝 | **红** | 四条用例（`run_in_program`/`nvm_in_program`/`fvm_in_program`/`run_after_opt`）**rc=1 + `RuntimeDiag::MaxRecursionDepthExceeded` @ `func main()`**；134/139 不再出现，但**整个程序被拒**，`match f->run { case error e => … }` 接不住。用例在 `lane/pass-entry-from-tip`（撞 `pass_call_operator.cpp`，未进尖），`lane-witness` 正在换底解冲突（`task-662`） |
| 导出三处 | 两条导出出自同一份点边枚举；程序内外 canonical 逐字相同；binary-trees 25 s 内出规范形 | **绿** | ① 点边：`gir` DOT 去 ARGS/EXIT 记号后 **19 点/25 边 == `jgir` JSON 19/25**（另一单图 7/7 == 7/7）；② `canonical=true` 生效：405 行 vs 620 行、`cmp` 有差、两者 rc=0；③ binary-trees `--arg max_depth=2` rc=0 40 ms / `=10` rc=0 219 ms，**旧的 25 s 挂死不复现**。（读数取"含尖的树、18:34 构建"） |
| `std::cpp`：按名字找 `main`；`enum` 撞保留字；c2 链接失败 | 入口取流水线交来的入口函数值；9 个程序 `std::opt std::cpp` 输出与 `programs.tsv` 一致，b1/b2、a2 能出；c2 定位到未定义符号后报 | **红（三件各有归属，两件已在枝上）** | 十二格实测（**不带 `--arg`、不带 `std::nop`**）：**出源码 4**（a1 6355 B / a2 36269 B / a4 22915 B / c4 10787 B）、**被拒 7**（b1、b2、b3、b4、c0、c1、c2，`the program has no call of 'main' std::cpp can find` **逐字相同**）、**`PassEffectOrder` 1**（a3，属下一格）、其它 0。⇒ 判据要 b1/b2 能出，**未达**。机制：`main` 名仍在（`program_emitter.cpp:148` 接受 `main$…`），丢的是 `__root__` 里那个指向 main 的 call，拒绝点 `:195-198`；修法方向 = **root 当入口**（只改 `std::cpp`，不动 `std::opt`），已派 `lane-kinds-oper`。**另单列一条缺陷候选（今晚核清）**：**`--arg` 的有无是两个世界的分界**——不带 `--arg` 时 `std::opt` 留下一个还有 `main` 调用的图 ⇒ 出源码；带 `--arg n=20` 时 `std::opt` 把入口**特化到底**（`OptimizationStoppedShort`，`growth_budget of 4096`、`inlining 'fib$spec127' into '__root__'`），图里那个 `main` 调用没了 ⇒ `std::cpp` 拒（a1 `stdout=0`）。而 `std::nop` 只影响**退出码**、不影响出不出源码（不带 `nop` 时图仍非空 ⇒ `std::run` 兜底执行 ⇒ `EntryArgumentMissing` + rc=1；加 `nop` ⇒ rc=0，**stdout 同为 6355 字节**）。⇒ **"七格被拒"这条判词必须带"不带 `--arg`"这个前提**，否则与"四格能出"看起来冲突。修法已按两种写法各报一遍（枝上：不带 `--arg` 时 11/12 出源码；带 `--arg n=20` 时 a1 出 86397 字节，b1 报 `EntryArgumentInvalid`、b2 rc=1 无诊断 ⇒ 参数位这一支**仍未收口**，排冻结后设计面）。**九程序对拍（`benchmarks/rq1/matrix/programs.tsv`，构建机 `921863aea9`）**：**8 格一致**（a1/a4/b2/b3/b4/c0/c1/c4，其中 **b2/b3 是新达成的格**），4 格不一致且各有原文——**a2** = `enum` 撞关键字（`const Tree enum{…}`，`cpp_types.cpp:1025` 的 `hint` 没过已有的 `cppIdentifier`；**一行改法已在枝上 `lane/cpp-enum-identifier`，改后 a2 变 `same`、golden 零变化**）；**a3** = `#4`；**b1/c2** = **构建机 `libstdc++.so.6` 只到 `GLIBCXX_3.4.30`、`libcamel.so` 要 3.4.31/32/35/36** ⇒ 链接必失败（b1 与 c2 逐字相同的错、c2 单独 `-c` 编译干净）⇒ **不是 `std::cpp` 的缺陷；判据"c2 定位到未定义符号后报"已经做到** |
| `std::opt` 在 a3 上 `PassEffectOrder` | a3 走 `std::opt` 通过，feat/opt 无新红 | **红** | `a3_queens.cml std::opt` rc=1：`node 41 of graph 'place$spec3' (:var/get)` @ `a3_queens.cml:15:27`。**无车道**；`#3` 那辆车不许顺手掩盖它 |
| pass 里 `len(Map)` 读到垃圾值 | 定位表示不符之处，在产出处修；修不了就点名报错 | **绿（按"用例钉住"这一列判）** | **遍里那条不可达**（已查实，不是没量）：一张 `Map` 给不进 pass 的 `with` 参数（入口类型检查直接拒 `Cannot bind the argument 'm' … a value of type 'Map<string, int>' cannot be gi…`）；`graph.cml` 70 个 `export func` 无返回 Map 的接口；`src/stdlib/**` 的遍里一处 `len(Map)` 都没有。落地：新用例 `len_of_map_is_its_items`（成对读 `len(m)`/`len(m->items())`，四后端 + `backends_agree`）⇒ 枝面 `total 217 / pass 217 / fail 0`、`--changed` `241/153/0`；车 `lane/len-map @ 8f2e698bda39` |
| 求导捕获变量 SIGABRT | 四格全过、Release 不 abort、`.macro`/`.opt` 都绿、闭包族的盒在最后一次使用后归零 | **红** | 仍 rc=134（`boxOf+403`、守卫 `!handle->disposed()`）。根因：`runNode` 每次执行套一行计划，而被调图用同一批行跑 fwd+bwd ⇒ 归还两次/持有一次；`balance` 打印无用（`copies = held + kept + takesIt − 1` 恒 0）；幂等守卫否掉（帧 `consteval`、`thread_local` 在 `prl` 下不成立）。正解 = **计划行绑到图实例**（候选 2，冻结后） |
| fold 超线性 | `replace` 单次代价与图规模无关；fold 20001 档不超过 10001 档的 2.5 倍，`GRAPH_STATS` 逐字段相同 | **子判据 (a) 达 / (b) 不可达** | (a) 每次替换 **14,270 ns（图 30,003）→ 15,119 ns（图 60,003）= ×1.06**；(b) 修前 **3.72×**（7712.5→28654.4 ms）、B 方案（每 draft 一份 `WrittenSlots` 快照）**3.53×**（4979.6→17594.6 ms、自检 0 mismatch、命中率 67%）、A 方案估计 **~2.9×**。⇒ **2.5× 给定判据不可达**，B 已 revert（`status` 0 行、重建 binary `sha256 17d1be904f1c` 与干净构建同 sha）。判据改不改归决策者。计时属工作站净窗口，**本轮未在净窗口重跑** |
| cse 重做 | 有车道空出来就做；判据同 W10：千级节点在预算内返回、与 C++ 逐字段相同 | **未达成；收窄修法已作废，改写进论文** | 40 步直链：双侧 `nodes` **86 vs 47**，`edges/opers` 相同；39 个多余的是 **f64 常量 `1.0`**。四个合取项逐项有读数：`kind==Data`、`is_constant`、`!is_written_slot`（40 个 `accesses` 全 `null`）、`same_constant`（唯一 value `0x3ff0000000000000`）——而 `same_constant` 对 **float 故意返回 false**（`opt.cml:70-77`：`case 'int'/'i32'/'bool'` 之外 `case _ => false`，注释写明因读不出标量位、`0.0`/`-0.0` 会被并成一个）。区域相同（链无分支/循环 ⇒ 全回落 body region 0；**导出文档不带 region 是量具缺口，已记**）。三条实验：`cse cse` 仍 86、`fold cse` 仍 86、去掉 `println` 仍差 39 ⇒ 不是递归条件、不是 fold、不是读数链。修法（**收窄版**）：只合并**拼写逐字相同**的 float 常量（`show(a)==show(b)`）；前提读数是 `show` 对 `0.0`/`-0.0` 必须给不同串。判据 `86→47` + `feat/opt` 0 新红；**许可已查**：`cxx_isolation.cse.*` 只比 OPER 不动点、`budget_bound` 是 `nodes <=` 上界、唯一要重跑的是 `camel_passes.cse.after_inline.by_camel_jgir`（整份文档对拍）。**但收窄版撞了资源效应系统的墙（19:30 实测，三跳原文）**：`show` 声明是 `=> string spelling` ⇒ 调用体必须 `uses spelling`，不写就 `SemanticDiag::SpellingNotDeclared`（`opt.cml:79:1`）；写上又是 `SemanticDiag::UnknownResource`（`opt.cml:79:46`）——**资源只能被声明它的模块点名**，`import resource {…}` 本身是语法错误 ⇒ **拼写关在 `graph` 里、`opt` 读不到**，收窄版第③条前提**在 `opt` 里量不到**（读不到 ≠ 没变化 ⇒ 前提不成立，收窄版作废）。**另一条更值钱的读数（三组对照，把 C++ 的判据钉死）**：`std::jgir` 数 DATA 节点（`main` 自己算 1、已减）——`floats`（`0.0 -0.0 1.0 -1.0 1e0 1.00`）：无优化 **6** / `std::cxx::cse` **4** / `opt::cse` **6**；`signed_zero`（`0.0 -0.0`）：**2 / 2 / 2**；`two_spellings`（`1.0 1e0`）：**2 / 1 / 2**。⇒ **`0.0`/`-0.0` 一个都没并**（若按 `==` 会 3→2）且 **`1.0`/`1e0` 拼写不同却并了**（若按拼写会 3→3）⇒ **C++ 的判据是 f64 的位型相等**；而 `opt::cse` 三组**原样不动** ⇒ `86 vs 47` 的差距**全部**来自这里。Camel 侧读不到 f64 的位（`constant::<T>` 受 `is_ordered` 限制），这才是差距的根。**判词：不是修好了，是"改成在论文里说清"**——计划页原文是"有车道空出来就做"，不做不违约；`86→47` 这一晚**不达成**，照实写。冻结后的修法形状：`graph` 模块加一个 f64 常量的**按位相等**查询，`same_constant` 加 `case 'float' => …`（API 增加，归决策者） |
| E9 的 `rc10_seed186` 迁进 feat/opt/e9 | 今天还崩就列为冻结前缺陷 | **红（未落）** | 被 **pre-push 的 process-trace 规则**拒（不是撞车、不是被拿掉）：`test/plans/feat/opt/e9.plan.toml:1457` 注释里带"负责人 2026-11-26"。已派人只删那半句、语义不动重交一笔。另：这条用例原先承担的 `probe.corpus_arm.fannkuch_model` **已随回退转 PASS 31.16 ms**，缺陷本身另记在 `internal/work/ssa/history.md` |
| 求导库效应次数复测（`D-1201-106`） | 三个程序库与引擎都是 1 次；有 0 次就是静默错，冻结前必须修或点名拒绝 | **绿** | 三程序取自 `benchmarks/rq3/autodiff/check.py:33` 的 `PROGRAMS`：`rnn_varlen`、`adaptive_ode`、`early_stop_train`；命令 `camel <p>.cml std::fvm --arg mode=0 --arg reps=0`（与 `std::nvm` 同）⇒ **6/6 格全 `library_writes=1 engine_writes=1`**，`silent_zero=0`、`other=0`、`no_line=0`、rc 全 0；`rnn_varlen` 旧值也是 `1/1`（**无退化**）。旁证：钉子用例 `library_effect_runs_once` 在当尖绿（该计划 `total 128 / pass 69 / fail 0`） |

**十项计数：绿 3（导出三处、`len(Map)` 按用例钉住、求导库效应次数）· 红 6（`std::run` 程序内、`std::cpp`、a3 `PassEffectOrder`、求导捕获、E9 未落）· 子判据半达 1（fold）· 判据未达成 1（cse，改写进论文）**；十项里**没有"读不到"**了——每一格都有判词，其中 2 格从"读不到"变成绿，1 格从"待修"变成"不在判据内（论文说清）"。**晚间三条新发现（不在这十项里，排冻结后）**：① 循环里每轮新建的 Program 与图版本不被回收（`programs 558→6043`、`versions 609→6094`、峰值 1.5→14.0 MB，对照 A 三档恒定 4/4、22/22 ⇒ **与 autodiff 无关**）；② `--arg` 的位置会改变 `std::opt` 的结果（待 2 号矩阵判词）；③ 构建机 `libstdc++` 只到 `GLIBCXX_3.4.30`，`libcamel.so` 要 3.4.36 ⇒ 链接类读数在本机不可得。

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

## 五、整层读数

- 今日最近一次 `-Tier all`：**17:44–18:07**，`862935d59d70`，`total 16523 / pass 16293 / fail 26 / skip 166 / known 38 / signal 2`，1392.7 s。与 15:45 那份（尖 `96db47a27a`，`16511 / 16263 / fail 45 / known 37`）比：**红 45 → 26**，15:45 里由 `opt-cse-map` 带来的 11 条 `camel_passes.cse.*` 与 `loop_collect_copy` 那 2 条已随回退消失。
- 26 条里：`var_pipelines`、`backend_differential.tree`、`transpose_loop_escape…nvm` 是基线三条；`docs.links.questions_index` 是**过期读数**（当场实跑 `the pending table lists 308 row(s) … as the header says`，exit 0）；`probe.corpus_arm.fannkuch_model` 已随回退**转 PASS**；其余为簿记未跟上的计划/目录账。
- **下一份 `-Tier all -Jobs 1`** 按计划最晚 **12-02 16:00** 起跑；05:00 的定时读数照跑。

## 附、今日的账（供交叉核对）

- **晋级 111 已发布**：`develop 10c6195f4ff0 → 7bf0db084c27`；`total 7518 / pass 7491 / fail 1 / skip 23`，**新增红 0、消失红 0**；唯一红是基线 `transforms/transpose_loop_escape.two_values_of_two_kinds.nvm`。
- **一处我自己的错，已作废并更正**：`std::cpp` 十二格我先报"4 发源码 / 6 干净拒绝 / 1 `PassEffectOrder` / 1 其它"，审计车道在同尖自量后推翻（先后两版：1/10/1/0 也作废），**正确形状 4 / 7 / 1 / 0**；差异来源是**命令里 `--arg` 的位置**。
- **另一处口径更正**：晋级只读**快层**（红表 1 行），我说的"26 条红"是**整层**的表，两层不能逐名比。
- **需要决策者裁的（已问，未回）**：① fold 的 2.5× 判据要不要改写；② `moved-entries` 的"1 旧名 → 3 个带后端后缀的读数名"表达不了（`promote.mjs` 是元层），A/B/C 三条路，默认 A；③ 十项在 12-03 18:00 前不可能全绿，"冻结前必须绿 / 冻结后做"要不要分两栏。