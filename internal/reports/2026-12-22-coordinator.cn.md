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