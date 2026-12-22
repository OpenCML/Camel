# 2026-12-22 协调者报点（00:00 落笔；10:00、14:00、18:00 续写）

上一页是 12-21 的 `2026-12-21-coordinator.cn.md`（已归档，见归档仓库同路径）。本页覆盖 12-22 00:00 之后到 10:00：合并批 105g–105j 四批、331 判 new red 与 C-364 修、332 起测（只测不发）、C-291 改形状、C-198 计数口径与问题分类、C-435-P6 与 C-433 的 C-407 复核、`opt.stream_fuse` 7 条新红归因。

## 一、位置（00:00）

```
develop        `dc642723dae9`（329 发布后未再前进；332 只测不发）
integration    `390c8d7ec2aa`（105j 落点 23:58；docs 批 36 随后推）
332 晋级       测 `390c8d7ec2aa`：23:59:01 起，job `20261222-155901-390c8d7e`，**不带 `--publish`**（`opt.stream_fuse` 7 条新红未清前只测不发，D-1222-110）
105j           `390c8d7ec2`（基 `778d32d4a1`；C-364 修 `d58db7db75` p2=`a33cee6cd8a6` + C-445 `335111316d` p2=`7f33fac8cb3d` + 生成 `390c8d7ec2` p2=`4cfb69a8a0`；18 文件 +168/−146；build 582.9 s、再生成 158.9 s、total 1005.6 s；ast 6153→6153、moved 9013）
105i           `ddb3ff335e78`（23:29；C-198 第三刀 `e3226f5c73` p2=`5ae5859fd9` + C-420 `aa95713800` p2=`30bdcb8ac1` + C-291 第一刀 `d13a4c513a` p2=`64a9ada0c3` + 生成 `ddb3ff335e78` p2=`fc6e4621b2`；28 文件 +1627/−758；build 769.3 s 从零、再生成 347.8 s、total 1425.9 s；ast 6152→6153、moved 9012→9013）
105h           `005c174f6d`（22:58；C-432 `881af758a8` p2=`635a9b4bb7`、C-430 `feaa29527a` p2=`0959f9e9fc`、fsh-dev `8514cc95ab` p2=`7d992347fa`、生成 `005c174f6d` p2=`bdf2bb442c`；36 文件 +2144/−1757；build 210.4 s、再生成 303.0 s；ast ±14、moved +4→9012）
105g           `424c429338`（22:21 前；C-428 p2=`1ec3440206`、C-198 第二刀 `ad5c0dfd87`、fe2-finish `c4d0f81af5`、生成 `c06a86a04b`；23 文件 +1305/−809；build 114.3 s、再生成 186.7 s；ast 6148→6149、moved 9007→9008）
docs 批 33–35  `e45a7387b8`（33，内容 `223539fda2`）、`35806bc6ec`（34，内容 `f6723e2dcf`）、`778d32d4a1`（35，内容 `1a26d18838`）
fsh-dev        `7d992347fa`（merge-batch 连接失败重试修，105h 带入；105i/105j 时 fsh-dev 已 == base 无新内容）
```

## 二、00:00 报点（23:00–00:00）

**合并车（四批）**
- 105g `424c429338`、105h `005c174f6d`（22:58）、105i `ddb3ff335e78`（23:29）、105j `390c8d7ec2aa`（23:58）：落点 `ls-remote`==落点、第二父逐枝==pin；build 114.3 / 210.4 / 769.3 / 582.9 s，host 再生成 186.7 / 303.0 / 347.8 / 158.9 s；无冲突、无拿掉；guards/trace 全在基线内。
- 105i 首次起批被工具自版本校验拒（seat 落后 4 个工具文件，EXIT=2，未合未推），复位后重起。

**331（测尖 `b57ee73cff`）与 C-364 修**
- 331（job `20261222-134340-b57ee73c`）：9594 / 9320 / 184 / known 5，**new reds 8**（`benchmarks.rq3.rnn_residual.{fvm,jit,nvm,prl}`、`rnn_residual_one_round.{…}`）、**未发布**；卡 C-1216-448 归因 → 根因 C-364（循环入口状态多拷）。330 的 5 条新红在 331 预检 run `20261222_213234_47932_s9r9` 已 5/5 绿。
- **C-364 修**（lane-graph-fuse，`a33cee6cd8`；9 文件 +69/−27）：`loopStatesNeedingEntryCopy` 只对 `plan==InPlace && initialNeeded && !initialCopied` 的数组状态 clone 一次，copying 仅持有；mark-sweep 点名 33/33、4 后端、8 benchmark 按原期望绿；count 33 条 15/18、18 红在 b57 与 dc642 旧安装同红（既有 count 缺陷）；`--changed fast` 17 红全在 330 表；`--reuse` 与 dc642 逐字相同。**105j 带入**。
- `--no-verify` 流程事故：lane-graph-fuse 自述一次 amend 误带、发现后不带该参数重做、最终提交经钩子、未用绕过态读数；按铁律 19 报决策者。

**C-291（图持有）**
- 第一刀 `64a9ada0c3` 落 105i（7 文件 +532/−9；Handle/会话 7 处持图 + selftest）。
- **D-1222-108 判落地形状不对**（`holdRegistry()` 进程级单例、每次拿还锁一把进程锁查 map、与 ProgramHold/pin 成第二套、450 行大半是读数与自检）：第二刀**先换形状**——`351ecdc4b6`（+166/−641，净 −475）：Program 自带 `graphHolds_`/`takeGraphHold/returnGraphHold/graphHolds`，`pin/unpin`、`rootForRun/unrootForRun` 同一数，根枚举读 `programs_` 中 holds>0；删 `graph_hold.h` 121 + `.cpp` 355 行、自检、`pinned_`/`gcRoots_`/`rebuildGcRoots`/`runRoots_`；`noteUnbound`/`provisional_` 保留为管理器自己的记录（settle(keep)/unbound 的持有），原因交回写清。**第二笔函数值持有 + 用例在做，排 105k**。
- 逃逸常量（图 static 槽常量函数值 retain 进运行帧 count 2、目标悬空；设计 77 行「持有数>0 的图目标是根」）**本轮不做、记设计缺口**，另开一刀（首选 `GCGraphManager`/Context 常量函数值登记表 + 根枚举，约 30 行、无全量扫）。
- 与 C-198 接口已对：nvm-residual 先合两笔，C-198 在其上；`GCGraph` 同名三方法、`Function::createConstant/createConstantAt` 不持、`ProgramHold` 位置签名不变、`Function::holdTarget/releaseTarget` 私有不读 `byId_`/`GraphId`；`draft_session.cpp` 两处常量归 nvm-residual。

**C-198（图号退场）**
- 第三刀 `5ae5859fd9` 落 105i；**D-1222-109：读数 100→93 不是真降**（`holdsId`/`bindIfMissing`/`bindTakenIfMissing` 仍查同一张 `byId_` 表、净增 27 行）；代码不回退；计数口径改「所有拿 `GraphId` 去查 `byId_` 的入口」，全口径 `b57 127 → ad5c0d 114 → 306446 111 → 5ae 105 → fbf 104 → 285c 106`（旧左端硬算 100→101、同口径 104→101）；`285cfa704f` 撤出 105j 先停。
- 问题分类 A–E 已答（图的当前版本/在不在、是不是我这次造的、提交时换谁/撤谁、特化缓存、名字→图）；**先 B、再 A**：B `made_`/`madeIds_` 改 `GCGraph*` 集、`bind` 查表擦 `made_`、`recordMadeGraphs` 经 `fresh`、`pass.cpp` `contains(graph)`；A 会话/提交表持图集合、删按号查，目标 `byId_` 整表删；D 另排、E 归 S2。B 等 C-291 两笔进尖后换底到其尖同批 105k。

**其它交回/派工**
- C-420 收（格式上限单独一类、报到节点源位置、不当程序故障）；落 105i。
- C-432 形状（D-1222-107）：5 处 `resolveRepetitionStreamResources(currGraph_, true)` 收到 LOOP/EACH/JOIN 结果类型唯一出口、单节点早趟、体末全图扫描保留；派 lane-moved-witness（枝 `lane/C-1216-432-repetition-resources`）；实测有 7 条新红（见下）归因后可能并到此刀。
- C-428 split 去重（lane-stream-s3-fuse，枝 `lane/C-1216-428-split-dedup` @ `66f9be722d`）在做。
- C-445 why_not 走引擎同路：换底重交 `7f33fac8cb`（2 笔；`tuplesHolding` 0；rules 192=174/0/18 + ast 6153/0 stale；changed fast 7285=4272/54 全 330 表；parse 143=118/0/25）；落 105j。
- C-433 C-407 复核（lane-kernel-tidy，`73f87b98f1`，15 文件 +306/−49）：裁 A 只撤 step 4 void 图 EXIT 读者项；Debug 171=166/0/5、Release 4854=4770/59/25、changed fast 6416=6268/113/34 均对 330 表 new 0；AST 6149、guards/traces 0；与 C-435-P6 在 `fastvm.cpp` 3 处非生成冲突 → 105l：换底到 P6 尖 `e33101640a` 后重跑读数。
- C-435-P6 + C-441（lane-exec-unify，`e33101640a`，三笔：`fd3e9e741d` 功能 66 文件 +1258/−7789、`b8f54dbf27` 改名 70 文件 +342/−352、`e33101640a` 台账 +24）：taskflow→prl_sched、旧调度器删除；117 文件 +2762/−9303；234 快层 205/11/18、受影响层 870=845/21/4、对 330 表 new 0；profile `[prl] grain` 两行、Debug 过；code-size 382,525→379,042（−3,483）；guards 0、registry 198/4、citations 1244/4544；moved-entries 0 added/31 removed/3 moved；残名只留历史条目与 showcase 捕获输出（无 plan 读）；排 105k。
- C-450（lane-loop-delivery，`40d99265f7`）：count 模式 6 条卡行仍红、loop_gradient 2 绿、tiles 3 崩；基上五条对照与 Debug 分配报告在做。
- 前端 105①（lane-frontend-typing）：出值点在建图侧——`buildFuncBody` 把外层实例的 `constasBindings_` 当嵌套/按需体的静态值；`compileTimeNameOf` 的 `nodeAt` 认不出体内局部函数/模板遮名（与检查器 `localShadowed` 不一致）；检查器 Ⓐ 保留；按 1+2 改（约 20 行、4 文件）、删探针、一条提交、两条端到端金用例锁。
- 旧枝 `lane/C-1216-370-frontend-typing` 不要了 → 存档标 `archive/C-1216-370-frontend-typing-00797e3f99`、本地枝删、item.toml branches 去名。

**`opt.stream_fuse` 7 条新红（330 表外）**
- lane-fmt 在 `778d32d4a1` 复跑 `--changed fast` 见 7 条表外红：`stream_fuse.{valued.opt_nvm, valued.graph, valued_empty.opt_nvm, valued_empty.graph, take_effects.opt_nvm, take_effects.backends.fvm, take_effects.graph}`，同一文本：`graph.cml:764 [Error] GraphInvalid: 'graph::commit' committed a graph that reaches past the effect its own type declares ... makes an access no clause can name (write unknown)`；这 7 条在 e45a 底是绿的（`7285=4272/54` 全 330 表），lane-fmt 枝相对 778d 只多 why_not 分支 + 4 个 CML 注释、这 7 条不走 why_not → 先按底带出：e45→778d 只有 105h 与 105i。
- **D-1222-110**：实测二分（`valued.opt_nvm` 于 `881af758a8`、`feaa29527a`、`d13a4c513a`；先用合并位已有产物）、答为何 C-432/C-430 的 changed fast 没选到/没报、**不放宽提交检查**、修在产生新节点处（类型带两边资源之并/读者认新节点）、若根因是结果类型只在建图时补则并入 D-1222-107 那刀；**332 只测不发**。派 lane-fact-layer 取证；卡 C-1216-452。

**记录/批次**
- docs 批 33 `e45a7387b8`、34 `35806bc6ec`、35 `778d32d4a1`；docs 批 35 内容：backlog、history、item.toml；item.toml branches 加三条（291/428-split-dedup/432-repetition-resources）后去一条（370）→ 57 named。
- 报告：本页（00:00 落笔）。
## 三、02:00 报点（00:00–02:00）

### 位置（02:00 前）

```
develop        `dc642723dae9`（329 发布后未再前进；332 只测不发；333 已起、将发布）
integration    `b889fb1332b45e588c1dc5715712855ac20a5127`（105l 落点 01:40）
332 晋级       测 `390c8d7ec2aa`（`--publish` 不带，D-1222-110）：判 **new red**、未发布——10 条 `opt.stream_fuse` 真新红 + `runtime.program_graphs` 1 条命名缺陷
333 晋级       测 `b889fb1332b4`（含 fsh `a95507a3a5` 新工具；`--publish`，钉 105l 落点）：01:41 起，job `20261222-174128-b889fb13`；判词待出
105k           `34f0d9e50439`（01:20；基 `098635b7c8`；六条：291 `ca127438ab` → P6 `bc3b5095d2` → 433-2 `bdf7c31b58` → 428sd `a95c499770` → 命名修 `6b580cd10b` → stream 修 `d5a8613219` + regen `34f0d9e504`；153 文件 +3807/−10281；build 1148.4 s + host regen 438.2 s）
105l           `b889fb1332`（01:40；基 `34f0d9e50439`；三条：fsh `d968f38a0a` → 前端 `b79ad68bab` → 432 形状 `cd5e549acf` + regen；18 文件 +1143/−926；build 379.4 s + host regen 413.9 s）
```

### 332 判词与处理（D-1223-02/03/04）

- 332（测 `390c8d7ec2aa`，默认 MarkSweep，不带 `--publish`）红表 183 行；对 330 表 182 行：**330→332 转绿 10 = `defun.widened_parameter.wrapped`、`graph_function.fuse_primitive`×4、`stream_library.segments`×4、`debugger.explain_returned`**；**332-only 11 = `runtime.program_graphs` 1（命名缺陷）+ `opt.stream_fuse` 10（真新红）**。
- 命名修 `6ec3b6596e`（lane-exec-unify，`builder_generics.cpp` +15）：拼 `typeText` 按流资源绑定只追加资源子句（`<int, pure>` / `<int, uses fs>`），实例键不动；同步 `program_graphs.py` 4 钉名、`graph_facts.plan.toml` 28 行、`stream.plan.toml` 4 处。读数：关键组 163/159/2（2 红 `loop_state_consumes`/`map_three_owners` 330 既有）、`program_graphs` PASS、`graph_facts` 8/8、`stream.type_resources_each*` 全 PASS；changed fast 3814/3767/41 全 330 表（new 0、off 0）；AST 6153/0 stale。
- stream 修 `b125e4f813`（lane-fact-layer，`draft_fuse.cpp` +9/−2）：shape3 融合流资源改 `both(producer, consumer)`；不带修时 `opt.stream_fuse` 点名 98/88/10（10 红全同 `graph.cml:764` `write unknown`）、修后 10 条全 PASS（含 `take_effects.backends.{nvm,fvm,jit,prl}` 4 变体，13/13 PASS）；changed 2160/855/15 全 330 表 new 0；`feat/opt` 12 红全 330 表；AST 0 stale。**两笔必须成对**（`6ec3b6596e` 与 `b125e4f813` 同进 105k）。
- 造点扫描（D-1223-03）：fuse 管线里造 LOOP/EACH/JOIN/新流类型且写空签名者**只 shape3 一处**（已修）；`handle.cpp:151`、`draft_undo.cpp:169`、`retype.cpp:145` 不该动；`stream.cpp:96` 与 `src/compile/src/**` 属建图期开签名，归 D-1222-107 那刀。

### 105k 六条（01:20 落定）

- **C-291 P4 `142cc331bc`**（lane-nvm-residual）：shape `351ecdc4b6`（11 文件 +166/−641，净 −475：Program 自带 `graphHolds_`/`takeGraphHold/returnGraphHold/graphHolds`，删 `holdRegistry()` 进程锁与 program_hold）+ 第二笔 `0f6bd27b4a`（11 文件 +285/−50：`Function` 持目标、`handle.h` 16 行删、`keepfn.h/.cpp`、graph_space plan + 新用例+新 plan）+ `f9507c3d30`（合 098635）+ `142cc331bc`（ast_hashes +1）。枝净 −194。读数：87 行 113 测 = 101 pass/12 fail、**0 signal/0 crashed/0 timeout**（此前 111 崩）；12 fail = 7 条 330 表内 + 5 条 `opt.stream_fuse`（`b125e4f813` 修）；keepfn slow 两模式 pass、`program_form` mark-sweep pass、`ast_record`/`ast_record_changed` pass；changed 7121 测 = 6968/133/1 xfail，表内 130（125 仍红 + 5 转绿）、8 表外全 `opt.stream_fuse` → **本枝 0 新红/0 崩**；A/B 探针 2.61/2.25×；mm.blocks 自测过。**`program_form` count 模式 SIGSEGV = 逃逸常量缺口（→ C-454）**；rules report 崩归 C-453。
- **C-435-P6 + C-441 `e33101640a`**（lane-exec-unify）：taskflow→prl_sched、删旧调度器；9 条 stale `.cml` AST 在 105k 批内 host 回写（ast_hashes 9 行）。
- **C-433-2 `3572d4842e`**（lane-kernel-tidy，底 `e33101640a`）：15 文件 +306/−49；Debug 171=166/0/5；Release 4847=4763/59/25（59 红全 330）；changed 第一趟 7284=7115/129/39（known 126、off 3 归因 P6 stale×1 + 缺 C-364 的 rq3×2）；第二趟（`-NoBuild`，base e3310）6394=6242/117/34（known 113、off 4 为 `-NoBuild` 旧 `test-modules` 假红；第一趟新鲜构建全 pass）；ast_record_changed pass。
- **C-428 split 去重 `66f9be722d`**（lane-stream-s3-fuse）。
- **命名修 `6ec3b6596e`**、**stream 修 `b125e4f813`**（见上）。

### 105l 三条（01:40 落定）

- **fsh-dev `d968f38a0a`**（= `a95507a3a5` 合入）：晋级工具与选择规则（`scripts/lib/promotion-cards.mjs`、`scripts/promote.mjs`、`test/plan-selection.json` 补 `program_graphs`/`stream_fuse` 两计划、`test/tools/promote.test.mjs`、`selfchecks.plan.toml`）：**旧卡行不再担保已发布读绿的用例**（D-1223-04 已对 330 核过：184 行里 174 作废、流融合 10 条判新红；自检 spent-cards 2/publish 42/compare 66 全绿）。
- **前端 105① `b79ad68bab`**（`lane/release-0-3-0-fe2-finish` @ `5e06ab8e63`，底 098635，8 文件 +165/−51，换底 1:1）：constas 嵌套/局部函数名拒绝（两条金用例 `constas_nested_body_name_refused`/`constas_local_function_name_refused` PASS、期望 `ConstasValueNotConstant`/exit 1 未改）；changed 5142/3210/33（33 全 330 表）；constas 61 PASS/0 FAIL；AST 6155/0 stale；判词过；检查器 Ⓐ 无独立可观察用例记 C-1216-370 待补。
- **C-432 形状 `cd5e549acf`**（`lane/C-1216-432-repetition-resources` @ `27d884a8dd`，底 098635，+128/−135）：建图侧 5 个 LOOP/EACH/JOIN 造点统一经 `writeRepetitionResultType` 写结果类型 + 单节点早趟；删 `resolveOpenReturnStream` 重复全图扫描；6/6 图转储 stdout SHA256 不变；点名 278/195/1（唯一红 `context.loop_state.fvm` 330 表内）、`loop.stream_resources` 等全绿；changed 4997/3090/33 全 330 表；AST 0 stale。shape1/2/3 统一与「忘写资源当场报错」等 A 落定后由 lane-moved-witness 换底做。

### 333 晋级（01:41 起）

- 钉 **`b889fb1332b4`**（105l 落点），`node scripts/promote.mjs start --publish`，job **`20261222-174128-b889fb13`**；seat 树 HEAD==落点、clean；`scripts/promote.mjs` 与 `scripts/lib/promotion-cards.mjs` 的 `git log -1` 均为 `fc641ad198`（fsh 新工具）✓。
- 判词口径（D-1223-04）：红表逐名对 330 表——**旧卡行不再担保已发布读绿的用例，冒出的「旧卡担保」红按新红逐条报决策者**；新崩不可发。
- 起测时已知：105l 无源改动冲突；`opt.stream_fuse` 10 条与 `program_graphs` 已在 105k 修好；本趟预期 332 的 11 条转绿、新红 0、新崩 0（待判词确认）。

### 两新卡与派工（D-1223-05/06/07）

- **C-1216-453**（lane-graph-fuse，枝 `lane/C-1216-453-tail-closure-hold`，底 `34f0d9e50439`，已提交 `9cf79f0375`）：Count 下 `when_rules::report` SIGSEGV 只读归因——**不是取错槽/参数落位**：写侧（视图闭包 tuple[1]=`keep` → 视图帧 slot6，与 TNS 一致）与读侧（`fillFrameForIndirectCall` 按 with port slot1）都对；真因是 **Count 尾调用释放序少目标帧 holder**：`applyTailCallRows` 先释放 countIn 帧的视图闭包 `func`（释放唯一 holder `keep`，FreeList 复用为 GraphHandle）；**MarkSweep `FramePool::traceFrame` 把 active frame 的 dynamic slots 当 GC 根 → 默认无 UAF**；四后端 `--gc kind=count` 均复现、默认全过。修法（决策者同意「按普通错误修」）：`holdsCounts()` 通用规则，尾调用在 `applyTailCallRows` 前给目标帧 capture 取计数（或持被调 Function），目标帧结束还回；无 Count 特判；四后端 × count/default 回归 + 21 条 rules + changed 对 330 表。
- **C-1216-454**（lane-nvm-residual，枝 `lane/C-1216-454-escaped-constant-roots`，底 `34f0d9e50439`）：**不建登记表**（D-1223-05）——回收时 `GCGraphManager` 扫自身 graphs 的 static 区，count>1 常量函数值→目标图入根；用例照 C-291 改「常量函数值逃进帧、原图被换掉、强制回收后仍能调用」；`program_form` count 转绿当机制验证。
- **D-1223-07 补位 6 车道**（C-446 仍 lane-fmt）：C-444→lane-exec-unify（工作站量 prl 单路 `T_1/T_S ≤ 1.1`、`-t16` 加速，带原始数与提交号，不达标只报哪段花时间、先不改）；C-447→lane-fact-layer（`lane/C-1216-447-rewrite-graph-resource`：rewrite 4 处 `ambientAccess("graph")`→`graph::graph`、`rewrite.cml` 导入、3A+4 未打标、全扫裸名）；C-451→lane-moved-witness（`lane/C-1216-451-race-by-signal`：竞速用例改由信号决定先后）；C-347→lane-kernel-tidy（`lane/C-1216-347-ref-holds-closure-capture`：先核 86 现状与 D-1221-80 抽查）；C-354→lane-stream-s3-fuse（`lane/C-1216-354-comprehension`）；C-353→lane-frontend-typing（`lane/C-1216-353-spread-remainders`）。
- **选型缺口**：`draft_fuse.cpp` 的 changed 目标无 feat/opt → fsh-dev `5f00c69131` 补（含 a955 + 合 34f0d9e5，只加此笔），排 105m、不改 105l 钉点。

### 在办读数与余项

- **C-198 B `0a5e273690`**（lane-prl-each，底 `34f0d9e50439`；链 `784d→d764→0a5`，原 757/285/B 换底 1:1）：命名 20 = 289/242/7 → 换底后 **289/243/6**（6 红全 330 已知；`program_graphs` 绿、`graph_function.fuse_primitive.fvm` 绿）；全口径 104（B 单笔 105→104）；changed fast（14 target）在跑；105m 候选。**A 改法已签**（D-1222-109 A 口径）：只动 `draft_session.cpp/.h` 删 9 处按号读问（cloneStaticSlot 1 + collectCommitClosure 8 → 记已解析 `GCGraph*`/fresh），预期 draft_session 26→17、全口径 104→95；外部 78 处归 S1/环境表下一刀。
- **C-450**（lane-loop-delivery，`lane/C-1216-450-v6c-tiles-memory` @ `ca88f2074c`）：3 tiles 附加红已绿；2 条 loop_gradient 附加红（`tail_recursion_scalar.fvm`、`tail_recursion_is_lifted_as_a_loop.nvm`）在基 b57 probe 10 次复现（6/10、5/10 SIGABRT，同 `__range_ints__`/FreeList Unaligned 栈）→ **基上既有 Count 缺陷、不进批**；6 计划 fast Count 全量 + Debug counts + changed 在跑；105m 候选。
- **C-446**（lane-fmt）：heap 笔换底后 `f21b483f2f`（底 `34f0d9e50439`，原 `4ef445e590` 作废）：`prelude.cml` `export resource heap`、`std::mem::blocks` `uses heap`、`collect` `uses var heap`、算子记录 `mm`→`heap`（4 文件 +16/−12）；新底 changed/点名读数在跑；prelude 399（一模块一笔）随后；105m 候选。
- **C-449**（lane-graph-fuse，`7bb39531e6`）：hold 笔已提交；换底 105l 尖重出 78 例 Count 最终表 + apply/report 拆分 + AST/guards/traces/净行数；C-453 修后看 21 条是否仍红。
- **330 的 5 条新红**（`stream_library.segments.{fvm,jit,nvm,prl}`、`debugger.explain_returned`）在 332 已转绿（330→332 差集 10 含这 5 条），integration 已含修复，**不二分、不回退**。

### 记录/批次

- docs 批 37：本页 §三 + `internal/backlog.md`（12 行状态更新 + 新卡 C-1216-453/454 两行 + 6 车道派工行 + 105k/105l 落点）+ `internal/work/release-0-3-0/history.md`（105k/105l 落定、333 起测、两新卡、D-1223-05/06/07、C-291 P4、C-198 B、C-446 heap、C-450 归因）+ `item.toml` branches 加 7 条新枝（347/353/354/447/451/453/454）与 4 条（432-instance/446/449/452）。
- 下一段：333 判词（~02:05）；105m（fsh `5f00c69131` + C-198 B + C-450 + C-446 heap，由 seat-1 起）；C-453/454/449/447/451/444 读数；C-347/354/353 核现状；02:00 报点起本页续写。

---

## 02:00–06:00 续写

### 位置（02:36 后）

```
develop        `b889fb1332b45e588c1dc5715712855ac20a5127`（333 发布；tag `promotion/331`）
integration    `311348b9b3ab831dca1957e9ce2f9ee22c864bf7`（02:02 落 333 记录枝 `5013c8807692`，第二父；105m-fsh 由 seat-1 推中）
fsh-dev        `74991577be6330d0646c54a365279c05f11f533d`（`cc023c979a` 合 integration + `74991577be` 撤 holder 复检）
record/promotion-331  `a62e539fed62`（duration 表）；判词件 `2026-12-23-promotion-331*.{tsv,json}`
```

### 333 判词与发布（02:02）

- 件 `D:\Temp\camel-gate-state\promotion\20261222-174128-b889fb13\reports\2026-12-23-promotion-331.record.json`：**no new red**——total 9586 = pass 9324 / fail 172 / skip 85 / known 5；红表 172 行 = 330 表 182 − 转绿 10；`new_reds 0`、`new_crashes 0`、`unread 0`、`unjudgeable 0`、`rerun-timeouts 0`；25 个改名 missing 经 `--accept-missing` 收（列在 record 的 missing_cases，全是 P6 改名/删的旧名）。
- 卡表 184 句、174 句已花；**旧卡担保红 0**（D-1223-04 口径）。
- 发布：`develop` `dc642723dae9` → **`b889fb1332`**；记录枝 `record/promotion-331-b889fb1332b4` @ `a62e539fed62`；integration 落 `311348b9b3ab`（第二父 `5013c8807692`）；job `20261222-174128-b889fb13` 23m30s。

### 槽位事故与裁定（D-1223-12/13/14/15）

- 28 趟读数里出现 `restoring … (left by run …, which is still running)`。D-1223-13 曾定「重叠→两趟作废重跑」；D-1223-15 撤回：`still running` 是 `orphan_end`（归还后 TERM→10 s→KILL）尾巴的误报，**28 趟不作废、不重跑**。
- 按 D-1223-15 的算式抽 `11284`（C-447 parse）：`BUILD_SECONDS=30.2`、产物 02:01:38 → 建树起 02:01:07；`49864` 归还 02:00:42（stream 末两行）→ **+25.0 s** → 正常交接，两趟读数恢复有效（C-451 的 `987` 照用）。
- 全 28 对扫描（产物 mtime − BUILD_SECONDS 对上一任归还）：26 对 **+0.1~+134 s**；`47616` 建树失败无产物（`optim.cpp.o` FAILED，其留者 `39680` 是 clock-arrival 趟）；**唯一反例 `small-ints 45660 ← frontend-typing 49072`**：45660 建树 23:24:30−271.8=**23:19:58**，49072 建树 23:20:19−45.3=23:19:34、归还 ≈**23:20:37**（stream 末写 23:20:38）；两趟同 `build tree .slots/build-2`、重叠 23:19:58–23:20:19（21 s）；`run.sh` 核 `slot_tree_sync` L2113 在 `build_started_ns` L2170 之前（BUILD_SECONDS 不含 restore/tar）。**D-1223-17 一裁：28 趟全部有效、45660/49072 也不作废**——`产物时刻−BUILD_SECONDS` 只是最早可能起点（产物写出后构建还有后续步骤，272 s 的构建差 40 s 说明不了重叠）；锁文件从未重建、持锁进程都有 7 号 fd，两趟不可能同时拿到；**D-1223-19 补**：`BUILD_SECONDS` 截止到构建结束（产物写出后还编别的模块/安装），故「产物−BUILD_SECONDS」比真实起点早，272 s 冷构建差一分钟平常、热构建看不出，只有这一对是负的；45660 先起跑只等 20 s，正与它从 23:20:17 等到 49072 归还 23:20:37 相符 → 是交接；两趟不专门重跑、不再追。槽位到此为止。
- 修：`origin/fsh-dev` `22fefab956`（归还后不再判 running、holder 仍 running 不拿槽）→ `74991577be`（「the slot lock alone admits a run」撤掉 holder 复检）；**105m-fsh** 由 merge-seat-1 单独成批（工具先行），按铁律 10 在合并树上经 `camel-remote` 跑不带计划的最小运行、正常收尾再推。

### D-1223-08..11 与其后派工

- **D-1223-08**（01:47）：C-455 派 lane-frontend-typing（内层函数看见外层 `constas`；statements.cn.md:42），先只读 8 例报结果与改法。
- **D-1223-09**（01:59）：C-456 补、**不放宽**（principle cn.md:176、repetition.cn.md:174）；C-457 条件先报；C-363 ①③ 取 ③（只做 ③）。
- **D-1223-10**（02:07）：C-444 单线程达标收；`-t16` 慢 40% 是 0.3.0 定版前必修、现在就查（①②③，不等负载窗口）；C-363 ③ 派 lane-kernel-tidy；C-456 先跑用例再进 105m。
- **D-1223-11**（02:09）：审计四类不恢复（旧调度打印/块数/任务图数断言；到达次序改与完成标记对照；旧路径专有用例；改名与措辞）；补 **C-1216-459**（fork_points 七条、exec_pred 三条 predecessors、两处文字）；C-455/444/333 出一件报一件。
- **D-1223-12**（02:19 起）：槽位只读取证（slot 目录 inode/锁、持槽记录、`.holder`/`.last-holder`、`/proc/locks`）；**D-1223-13**（02:26）：槽位重叠→两趟重跑；**C-363 ③ A/B 裁：A 同意、B 同意**（B 附条件：交回列输出移动清单、「跨臂」单列逐条说明、说不清停下报）→ 已发 lane-kernel-tidy 动手（`clock-arrival` 树，枝 `lane/C-1216-363-facts-normalize`，基 `311348b9b3ab`）；**D-1223-14**：防线只看未清登记、不误挡正常交接，用例先跑再进 105m；**D-1223-15**（02:31）：撤回 D-1223-13，见上。

### 交回（02:24–02:36，均本地枝、未推）

- **C-1216-447 `9e043abae6`**（lane-fact-layer，基 `1405824a57`，5 文件 +38/−31，clean）：`rewrite/module.cpp` 的 `readsGraph`（7 算子共用）→ `ambientAccess("graph::graph", Read, readonly)`；`rewrite.cml` 加 `import graph` + 7 声明各 `uses graph` + 删 3 标签（`@effect changes the draft`×2、`@pure`×1）；两份生成参考（7/7 签名 + `- With effects: uses graph.`）；AST 1 行。读数：changed `7353=4799/81/2472`（`NEW REDS 0`、81/182 全 330 表、ast 0 stale、doc-links 0）；点名 `4047=2420/55/1571`（opt 12/modules 41/onnx_cc_backward 2，全表内；`compile.effects_syntax` 92/0、`modules.graph_facts` 9/0、`feat/parse` 118/0）；guards 0、traces 0。问答复：登记口子不能查「资源有模块声明」（`OperatorTable::declareResources` 无 CML 表；只有声明编译的 `resourceIdentities`）；全库 `ambientAccess` 字面 10 处，裸名跨模块唯一就是 rewrite 的 graph。→ **105m 候选**。
- **C-1216-446 `779e3a6bc6`**（lane-fmt，heap+prelude 两笔 +417/−413 净 +4，枝 `lane/C-1216-446-untagged-native`）：prelude 399 条写 `pure` 272、`pure panic` 127（2 条 heap 排除，`len::<C>` 语法修正 + AST 重录）；读数点名 opt+modules+effects_syntax+stdlib_registry `3904=2302/55/1546`、**55 红全 330 表 0 off-table**、与 heap 笔同 55 名；ast 0、doc-links 0、guards 0、traces 0；未跑 changed。`779e3a6bc6` 冻结，transforms 另起 `lane/C-1216-446-transforms`。→ **105m 候选**（卡不关）。
- **C-1216-444 三问**（lane-exec-unify，未改代码，树 clean @ `b889fb`；报告 `D:\Temp\c444-prl-speedup\report.md`）：① **不是 P6 带来**（pre-P6 `098635b7c8` 同慢：fib T_16 0.736–0.832、map 1.398–1.560；`work_pool.cpp` 098635→b889fb 无 diff、旧 taskflow 也走 WorkPool；时间线 `1ee96a7589`→`7ba03f5635`→`b73aa33b3f`→**`b4a016bffc`（reapply `4fa970a5a3`）链交接接进 WorkPool**）；② 线程数 fib 墙钟 .482/.543/.540/.627/.821、CPU .469/1.469/2.375/5.062/11.359；map 墙钟 .921/.921/.927/1.191/1.489、CPU .906/2.562/4.266/9.891/22.516（每 worker 多 0.7/1.4 s，CPU 放大 24–25×）；③ -t16 按调用点交接 85%（pushToken 43.5%、completeOwned 40.8%），按叶 **ntdll 锁/等待 80.0%**（`0xd566e` 自旋 50.1%）、msvcp140 mutex 1.4%、**libcamel 自有交接 1.8%**、分配回收 3.4%、有用 6.7%；根因 `wakeMutex_` `notify_all` 惊群（`work_pool.cpp:318-324/371-374/463/526-539`）；fib -t16 无 each 也 11.4 s CPU；map `each_split=47`、平均 1.33 元素/range（t2 8 split/7.1）。默认：不改代码、待裁（建议另开卡 C-1216-461）。
- **C-1216-451 `558c8ddfb0`**（lane-moved-witness，基 `34f0d9e50439`，4 files +48/−13）：新 case 两臂（慢臂先 `rendezvous`、快臂 `fib(16)` 后 `rendezvous`）；49864 探针趟有效（D-1223-15）；计划式两趟读数回：点名 default `46060` 113=3/0/110、count `52196` 113=3/0/110（3 条 race 全 PASS）；changed fast `5736` 351=213/2/136（2 红全 330 表、0 new；负载 33.64 下 race 仍 PASS）；ast `6156/0 stale`、guards 0、traces 0、doc-links 0；无 restore 行 → **105m 候选**。
- **C-1216-198 A `b53acf3636`**（lane-prl-each，2 文件）：`DraftRefs` 存 `(id, 图或 null)`、闭包按 null id 入队、出队时 `currentGraph` 再取、`draftRefs` 先采纳 home；又查出第三处偏差（旧闭包 `versionOf` 可 null、以 id 入队、出队再 `resolve`；提前回退会把错误版本带进闭包），改回「只给 `currentGraph(id)`，null 按 id 入队延后解」+ `(id,图或null)` memo，A pin 提到 **`8e90c57f9c`**（0a5 未动；全口径 95/draft 17），定向两条重跑中。
- **C-1216-454**（02:30 归因更正）：run `55584` 加扫描后 `program_form` count 仍 SIGSEGV 且与逃出常量无关——全进程一次回收（`scan graphs=4 topFunctionSlots=0 escaped=0`），崩在 `same_function` view 块 `graph:eq graph=__g_451__` 的已释放 Graph 句柄（`equalHandles` 读 vptr），疑 inline 生成的 `graph_of` 句柄多还一次；用例改堆池常量（count 1→2）；runE/E2、清探针、changed fast、干净 count 复跑中；归因更正单列报决策者等裁。
- **C-1216-363 ③**：A/B 裁后已由 lane-kernel-tidy 动手（见上）；**C-1216-443** 新派 lane-fact-layer（`lane/C-1216-443-keyed-co-group`，树 `fn-values-r2`，基当次尖）：keyed co-group 两条组子流 zip 只交一对，先只读判语义/缺陷，拿不准停下报。
- 工具小事：`Generate`(7516)/点名(28480) 在 phase-copy 的 `ssh mkdir -p` 挂住，非致命（`camel-staging-push-phases.ps1`），杀挂死 ssh 后继续。
- 提醒/清理：已合进 develop 未删本地分支 42 条 → merge-seat-2 清理（先工作树后枝）；主检出落后 develop 不进（主检出归负责人）；fsh-dev 未合 → 105m-fsh。

### D-1223-16/17 与续派（02:43–02:45）

- **C-453 进度**（lane-graph-fuse，枝尖 `68523467a1` = 修 `9cf79f0375` + 四后端×count/default tail-capture 用例/AST，clean）：`runtime.held_function_values -Backends all` **10/10 绿**；21 条 count 点名 19 PASS、2 条 `rules_libraries`（`accuracy_scalar_log1p_rule`/`expm1_rule`，SIGABRT，`scalar_counts::report` 单跑 exit 0）**归 C-449**（78 例表）；changed fast 在跑；随后按 D-1223-16 在计数模式跑 `opt.camel_optimize/camel_optimize.program_form`（PASS → 记 C-453 名下并加回归；仍崩 → 开新卡派 C-453 车道）。
- **D-1223-16（C-454）**：① 不打断、按原顺序收完；② 用例改堆池常量（静态槽常量 count 0 到不了 2）同意；③ 归因更正接受（`program_form` 不是逃出的常量）；④ 不搁置、先不开新卡——`program_form`（`view da = a { view db = b { … } }`）与 C-453 尾调用释放序同形，交 C-453 枝 `9cf79f0375` 计数模式验。已转 lane-graph-fuse / lane-nvm-residual。
- **D-1223-17**：一 28 趟全部有效、45660/49072 不作废、槽位到此为止（见上）；二 **开 C-1216-461「prl 工作池：交接不经过共享的锁」**交 lane-exec-unify 现在做、0.3.0 定版前必须合入（七条改法+判据①–⑤ 进卡；`each` 切碎先不动）；三 工具批照推、他随后从 fsh-dev 撤掉「登记的人还活着就不占槽」防线（新尖由下一批顺带合）。
- **C-458** 派 lane-moved-witness（`lane/C-1216-458-tiles-slow-counts`，树 `keyed-incremental`）：只点名 tiles 5 条（`-Tier slow -Entry`），105k 复现 3、105e/105h 对照 2，先定性真退步/设计迁移，不改期望。
- **C-443** 已派 lane-fact-layer（`lane/C-1216-443-keyed-co-group`，树 `fn-values-r2`）：keyed co-group zip 只交一对，先只读判语义/缺陷。
- **105m-fsh**：seat-1 改钉 `74991577be`（base..pin 净 3 文件 +29/−6），合并树 `e3e7c6b863`，02:41:14 起第二趟最小运行（用新脚本，02:45 在等槽）。**D-1223-18（02:47）：105m 立即发 Go**——447 `9e043abae6`、446 `779e3a6bc6`、198 B `@0a5e273690`、fsh-dev `74991577be` 四枝一批交 seat-1（fsh 批未推、并进去只走一批）；451/198A/450/453 到齐编 **105n** 交 seat-2（已在做只读 merge-tree 预检）。D-1223-14 不再做；不做二分。
- **C-455 只读 8 例回**（lane-frontend-typing，未改代码；b889 安装 vs 34f0 安装）：5e06 后 8 例全红；34f0 对照 ①②④⑤ 绿、③⑥⑦⑧ 已红 → **只有 ①②④⑤ 是 5e06 才变红**；⑦⑧ 根因 `buildFuncBody` 清 `staticValueScopes_`（105① 前）；③⑥ 是 **GCT 维度名作用域**不含 `constas` 名（`builder_func.cpp:268-293`/`builder_type.cpp:2138`，连 `f` 自己体内 `let a: int[n]` 都错、34f0 即然）→ **D-1223-18 待裁、默认另立 C-1216-462**；①②④⑤⑦⑧ 按拟改法默认开工（检查器 `forwardedConstantOf` 逐帧、`walkFunctionBody` 参数；建图器 `buildFuncBody` `writtenInBody`；旧否定例保持绿）。
- **C-443 形状**（lane-fact-layer）：**实现缺陷**（规格 repetition.cn.md 2.2/6.3、streams.cn.md §5）；根因 `pullTupleRound`（`loop_frame.h` ~905）逐分量拉流，后一分量 Pending 时前面已消费→重试重拉丢/错位；改 `pullTupleRound` 跳过本轮已交付分量；探针 A `[27]`→`[17, 8, 41]`；B 基上 materialized 正常、C-442 后一起错；已令动手（不动 C-442 枝）。

- **C-453 交回**（lane-graph-fuse，pin `68523467a1`，11 文件 +201/−13）：`Frame` 逐帧「closure captures owned」位；尾调用进目标帧前对 closure 捕获取计数引用（`holdsCounts()` 统一判、NVM/FVM/PRL 共用、PRL 默认 no-op），目标帧结束/放弃/再尾调用时 `releaseHeldCounts` 归还；读数：`runtime.held_function_values -Backends all` **10/10**、21 条 count **19 PASS + 2 归 C-449**、changed fast 8427=5177/88/3161（88 红全 330 表、0 新红、0 signal）、guards 0、traces 0、AST ok；provenance restore 遇 `52232 clock-arrival` 17 残留 → 按 D-1223-17/19 判交接（sha 一致、读数不受影响）→ **105n 候选**；紧随做 `program_form` count 验（D-1223-16）与 C-449 换底（78 例表）。
- **D-1223-20（C-455 分卡与改准）**：①②④⑤⑦⑧ 在 C-455（lane-frontend-typing 第一件、修好随最近一批、**334 必须含它再起**）；③⑥→**C-1216-462**（另立确定、C-455 后同车道、同一规则；`types.cn.md:190` 依据）。改准：帧上带「到此为止」标记（按需入口推的帧带、往外找到就停；写在体内不带）；建图器 `writtenInBody` 按书写位置定、不按入口定（`visitFuncNode` 也会被按需建图走到，两边同一判断）。加用例 ⑨ 同名参数遮蔽、⑩ 两实例读 3/4 不串、⑪ 体内泛型读外层 n 两值（`instantiateGeneric` 键分层实例；牵动大单独报）。
- **105m 落定 `61b497ad4287cb6e2d5de19deebe6834fe02cf9d`**（03:19:31；HTTPS push/fetch 各 5 次 schannel 失败 → EXIT=3，提交保留未重建 → 按 D-1223-23 用 ssh 地址推同一提交、未改 remote）。第二父：`1133d8ff2b`←447 `9e043abae6`、`36032c3aef`←446 `779e3a6bc6`、`4be52a374a`←198 B `0a5e273690`、`29e223187d`←fsh-dev `74991577be`；`61b497ad42` p1=`29e223187d` p2=`da296d13c7`（生成物）。读数：build 803.1 s、host regen 370.9 s、ast 6157→6157、moved 8990→8990、guards 274/300·81231/85000·31/31·143/143、17 文件 +1116/−964、merged 4/skipped 0。
- **105n**：451、453 已在手；等 450、446t 读数；198A 仍红、C-455 在改 → 默认 450/446t 到齐即起 451+450+453+446t，198A/C-455 绿了随下一批（已报决策者）。
### 下一段

105m **落定 `61b497ad42`**（03:19:31）；105n 等 450/446t 读数（451、453 在手），198A（红）/C-455（改）绿后随下一批；C-449 联合表 25 PASS/53 红→分类中（改用 `-Sanitize address`）；334 从含 C-455 的尖起；C-461/C-458/C-443/C-455（①②④⑤⑦⑧ 在改，③⑥→C-1216-462 待裁）/C-456→459→457/C-454 收尾/C-363 ③；C-449 换底 78 例表；06:00 报点/收工。