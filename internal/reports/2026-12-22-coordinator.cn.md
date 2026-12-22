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