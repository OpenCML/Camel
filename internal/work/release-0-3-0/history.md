# 发布 0.3.0 正式版

## 2026-11-30T15:31+08:00 决策者：阶段

（原事项 `release-0-3-0`：发布 0.3.0 正式版）

立项，当前阶段：讨论。

## 2026-11-30T15:31+08:00 决策者：要求

（原事项 `release-0-3-0`：发布 0.3.0 正式版）

负责人 2026-11-30：CC 截稿后发布 0.3.0 正式版，发布前要做的事记在这里，一件一行，各自是一个事项。

- cases-layout：用例目录按特性树组织（含测试三类整理留到截稿后的迁移）。

## 2026-11-30T15:31+08:00 决策者：阶段

（原事项 `cases-layout`：用例目录按特性树组织）

立项，当前阶段：设计。

## 2026-11-30T15:31+08:00 决策者：裁定

（原事项 `cases-layout`：用例目录按特性树组织）

负责人 2026-11-30 同意：plans 与 cases 仍解耦（一个程序可以同时被功能、回归、性能计划引用），但 cases 按特性树组织并与 plans/feat 对应，类别目录从用例树取消。时机在 CC 截稿之后、发布 0.3.0 之前：现在 40 来条分支在飞且多在加用例，大面积改目录会让每次换底都撞改名冲突。

做法分两段：截稿前可以先写目标目录树与旧目录到新位置的对照表，以及一个迁移脚本（挪文件、同时改写计划里的路径、写 moved-entries.json），不动仓库里的用例；截稿后挑所有车道停在提交点的窗口一次执行，各车道再换底。同一窗口里一并做测试三类整理留到截稿后的那半：功能计划里因耗时判红的条目移进 perf/，钉缺陷的用例移进 regress/。

现状（integration，11-30）：test/cases 顶层 24 个目录，compile 1831、modules 1269 个文件；feat 46、perf 17、probe 75、smoke 2 是按类别分的；trans 156 与 transforms 50 是同一件事；showcase_s2、macro、diagnostics 各 1 个文件。

## 2026-11-30T18:13+08:00 决策者：要求

（原事项 `release-0-3-0`：发布 0.3.0 正式版）

负责人 2026-11-30：发布前待办再加一条，先记下、暂不立项开工。

- prelude 加载与图缓存优化：启动时 prelude 的加载、模块编成图之后的缓存（"库的编译只付一次"）。已有的相关设计在 internal/plans/2026-11-30-module-cache.cn.md 与重构表 R9（每个模块编成自己的图），立项时从那里接。

## 2026-11-30T18:15+08:00 协调者：0.2.49 已发布，善后记录在 `internal/reports/2026-11-30-release-0-2-49.cn.md`

（原事项 `release-0-3-0`：发布 0.3.0 正式版）

事实（已核）：`main` == `v0.2.49^{commit}` == `9ea375b2bc`；远端 tag 在；`release/*` 与 `maintenance/*` 在 `ls-remote` 上 0 条；`integration` **已经含 `main`**（`integration..main` = 0，由 `4529936f9f Merge develop into integration` 带来）、`integration..develop` = 0、尖上 `package.json` = `0.2.50`。闸门每腿 5120 例：win-x64 9 红 / linux-x64 5 红 / macos-arm64 7 红（v0.2.48 是 16/13/54）。

0.2.50 的下一轮第一件事：定位三平台都红的 `frontend.ast_record_changed`（它来自 14:34 之后、没进 tag 的那批 ast record 改动）。

## 2026-11-30T19:40+08:00 决策者：截稿后再做

（原事项 `cases-layout`：用例目录按特性树组织）

负责人定：CC 截稿后、发布 0.3.0 前做，挂在 `release-0-3-0` 的判据里。

## 2026-11-30T19:55+08:00 决策者：合并

CC 截稿后、发布前要完成的事都列在判据里。

由 `release-0-3-0`、`cases-layout` 合成，下面是它们原来的记录，按时间排。

## 2026-11-30T20:08+08:00 协调者：晋级 100 落地，develop 快进到 7ebd9d48cb

**job 20261130-120251-7ebd9d48**（promote.mjs start --publish），phase done、**4m17s**、**started on 7ebd9d48cbcf**（--tip 显式钉住，期间尖动不追）、promotedFrom = 7ebd9d48cbcf…。

`
total 5702, pass 5678, fail 2, skip 21, known failures 1
verdict: no new red
new_reds 0, vanished_reds 0        (对 pg99 表)
pushed develop 7ebd9d48cbcf
`
红表两行**全是老红**：probe.editview/editview.sec2_log（exit）、	ransforms/transpose_loop_escape.two_values_of_two_kinds.nvm（assertion）。

四条判据逐条核：limit.map.fits.prl **不在**、limit.default.map.prl **不在**、limit.default.map_exceeded.prl **不在**、consistency.attempt/ttempt.depth.limit.prl **不在**；limit.map.exceeds.prl **本趟绿**（不必按 flaky 单列）。

develop：**78c042683 → 7ebd9d48cbcf**（pushed_develop 有值 ⇒ 发布成立）。三类缺席数：left the layer = 0、
enamed = 0、真缺 0。
## 2026-12-02 13:57（协调者，决策者立项内容追加）`n`n- 追加判据：**0.3 发版前完成 prl 深入优化**——任务粒度（静态深度上限 vs 动态按并行容量，**需先由负责人改设计原则 229/231**）、只留一条执行路径、安全点握手的锁竞争、`each` 轮间并发的执行侧、大小核与超线程下的线程放置与默认线程数；明细见 `internal/plans/2026-12-02-core-queue.cn.md` 末节。**冻结前 prl 仍只做正确性与 5× 判定所需的那几处，不提前。**

## 2026-12-02 15:30（协调者）判据追加：编译期求值器收成一套架构
负责人 12-02 定版后重构项加一条：编译器是黑盒、不要求静态求值产出图（\CC 03-design:10\ 那句由论文一侧放宽），但求值器不能分散——今天语法树上的 \GctConstantEvaluator\（\uilder_when.cpp:203\）与建图期的 \literal.cpp\ 两份，定版后收成编译器内部**一个**求值组件，类型函数、\when\、静态循环界都经它；它与执行器对同一表达式的语义一致由差分测试钉住。**冻结前不做**，明细见 fsh-dev 的 \internal/plans/2026-12-02-core-queue.cn.md\ 末节。已写进 \item.toml\ 的 \criteria\。

## 2026-12-02 16:10（协调者）判据追加：函数值不再绑定 Program、不靠 GraphId 找图；并合并重复行
负责人 12-02 同意加一行：函数值直接持有自己的图，另加一张按名字引用的环境表（通常一个模块一张、结构共享）；底层可以有表，但函数值不该经由整个程序的表才找到自己的图——今天是 \{Program*, GraphId, 闭包}\（\core/rtdata/func.h\），拿编号去所属 Program 的表里查图、调用也按编号查表；\GraphId\ 在 109 个文件 678 处、\Program\ 在 74 个内核文件。语义层的那一半（提交发布进上下文"当前运行程序"、提交间比较并交换与合并）冻结前删、在验收清单里，不在这一行。
另：\item.toml\ 里"编译期求值器收成一套架构"此前出现两行（一行在 \criteria\、一行误落进 \links\），已合成 \criteria\ 里的一行、\links\ 恢复为原来的三条。

## 2026-12-02 16:40（协调者）两笔留到发版后：standalone 正则与"函数值不发射"
决策者 12-02 定：① `re:test` 的 standalone 正则**冻结前不做**——`camel/standalone/` 没有正则头，方案（内联 `std::regex` 还是留桥）要单独定。② `transforms:jvp`(93 个程序)、`autodiff:grad`(51)、`transforms:transpose`(45)、`autodiff:with_grad`(37) 这一类**结果是函数值、`std::cpp` 翻译期直接拒绝**（`benchmarks/` 128 个里挡 37 个），要的是"发射函数值"而不是补桥 ⇒ **单独立项、归本事项**；冻结前只把性能矩阵、启动表、`b1` 表里因此缺的 `cpp` 格列出来，meta 逐格写 `absent: std::cpp 不发射函数值`，不估算、不填数。实测结论：**那三张表里这一类缺格 = 0 格**（矩阵 12 行 `std::cpp` 全翻译成功、`C3` 的 `kfold.cml` 也是、`D1–D3` 只有 mock 假数里才有行名、启动表缺的两格是"桥"、`b1` 表六档都有值）。
## 2026-12-02 17:50（协调者）读数身份 = revision + dirty + fingerprint；可重复构建立项（发版后做）
负责人 12-02 定：① **读数身份**不再用 `exe sha256`——同一份源码、`dirty=false`、连续重建两次逐字节相同（`lenA=lenB=1186304`、`differing runs: 0`），而 `BD0A83F18B17`/`D746C9AD7C01` 的差异最可能来自那次构建时工作树里有未跟踪文件、stamp 的 `dirty` 字段不同 ⇒ 身份写成 `revision` + `dirty` + 构建指纹（`footprint`），`exe sha` 只作旁注，新表 meta 写明"exe sha 随构建时刻变、不作身份"；复现脚本（`internal/reports/cc-repro/`）也按这个口径核身份。② **可重复构建**进本事项一行：构建戳不进二进制或可由环境固定、同源码两次构建逐字节相同、并加一条检查钉住；**冻结前不做**。③"除构建戳外还有没有别的差异"的逐段比较等车道空闲时做、不占读数与测试，结论写进同一行。
## 2026-12-02 18:00（协调者）判据再加两行：`std::opt` 默认切 Lang 版、带 `with` 实参的泛型遍不能先存成值
负责人 12-02 定：① **`std::opt` 默认切到 Lang 版**——特化、去虚化、defun 等移到 Lang，按优化器设计第 7 节三条门槛（同一张图、闸门持平、编译时间同一量级）达标后切默认，C++ 版留作对照；**论文不强调"全部是 Lang 实现"**；**冻结前只做** `opt::optimize` 重复到不动点并带参数（开发一侧的子代理在做），不切默认。② **带 `with` 实参的泛型遍不能先存成值**（`let p = opt::inline<growth_budget: 0>` 报"泛型函数的类型变量由调用确定"），流水线因此只能当场写成调用链；按设计原则 9.3 遍与流水线是普通函数值，**定版后补上**，冻结前不做。
## 2026-12-02 18:15（协调者）撤回"可重复构建"立项；读数身份口径保留
负责人 12-02 改判（`D-1202-151` ③）：可重复构建**不立项**——同一份源码、`dirty=false` 连续重建两次逐字节相同已实测，没有再要证明的东西；`D-1202-149` 的第 ③ 条撤回。**读数身份口径照旧保留**：`revision` + `dirty` + 构建指纹（`footprint`），`exe sha256` 只作旁注、新表 meta 写明"exe sha 随构建时刻变、不作身份"，复现脚本同口径。判据行已按此改写（去掉"可重复构建"一条，保留身份口径与"逐段比较可空闲时做"）。
## 2026-12-02 18:45（协调者）"带 with 实参的泛型遍"改写为"泛型函数值"
负责人 12-02 认可（`D-1202-155`）：把设计原则第 5 节"类型函数可以作为类型函数的实参（高阶类型），不带尖括号写名字即指类型函数本身"（负责人原定）**延伸到值层**——泛型函数值的类型就是那个类型函数（如 `F ↦ (f: F) => F!`），先不应用、可以存成值、放进列表、当参数传，用到具体函数时才代入实参类型；运行时两层——函数体不依赖类型参数的（遍都是）**擦除后共用一张图**，依赖的**在使用处特化并缓存**。**先写设计文档组 `docs/design/<主题>/`**（初心、构成、与泛型特化和高阶类型那条的关系、待定），**再实施**；冻结前都不做。
- 2026-12-02 17:15（协调者）**记一条定版后要补的**：遍的参数类型今天**不认 Rule[]**，而设计原则 9.3 明写 std::opt<rules: [...]> ⇒ **定版后补 Rule[] 形参类型**，再给 opt::optimize 加 `rules` 参数（现在它的四参数是 growth_budget/constant_budget/safe_fp/max_rounds）。来源：D-1202-183 ③。
- 2026-12-02（SSA 车道）**记一条定版后要补的**：`var` 形参的原地更新目前由被调函数复制（`sort_rebinding.copies`：被调函数看不到数组的另一个名字，名字不计数，按计数原地写会改到调用方的别名）。要原地，需要调用方在它的绑定是唯一持有者时把所有权交出去，**编译期**决定，不靠运行时计数。

## 2026-12-04 夜：定版后收尾排期（决策者 `D-1204-303`）

- 2026-12-04 22:1x（协调者） 负责人 12-04 晚定：定版后到 0.3.0 的收尾陆续排期。**排期页** `internal/plans/2026-12-05-to-0-3-0.cn.md`（四段，判据仍在本事项）。本事项 `stage` 由「等冻结」改**「开发」**，`links` 加该页。
- 2026-12-04 22:1x（协调者） **第 0 段（本周）**：① 23 条红**不二分**、先针对性修——不跑测试，从 132 那次晋级日志里每条取失败原文一行、按原因归组，出“红 / 失败一句 / 疑似原因 / 建议归谁”的表给决策者分派；修法守「在产出处修、不为变绿改语义」，期望值过时才改并写明依据。② merge-back 照 `D-1204-302` ① 做，0.2.51 版本号那笔等负责人。③ 清理（`D-1204-301`）做完、在飞的枝最少时开 **cases-layout** 车道（用例目录重排，迁移前后每份计划逐名相同）；**module-cache 从搁置恢复**，排 `opt-impl-bodies` 之后。④ 头文件牵连的**量具与基线脚本**交一条空闲车道写（不占宿主），拆头文件本身等草稿增量编辑落地。
- 2026-12-04 22:1x（协调者） 第 1 段的**草稿增量编辑、七件核心层收敛、函数值不绑 Program、编译期求值器**由决策者子代理在 `dm/` 枝上做，**不占本队车道**。

- 2026-12-04 22:2x（协调者） **头文件牵连量具交回，可进合并队列**：`lane/header-fanout-tool` @ `d0eaed013c`，三笔（`scripts/header-fanout.mjs` `2a38b06e6a` 478 行、`internal/reports/header-fanout/baseline-17987dd6ee.tsv` `b163979470` 332 行、来历补记 `d0eaed013c` 5 行），三文件 `+815`，`process-traces` exit 0，`--compare` 自比 278 行 `1.00`。
- 2026-12-04 22:2x（协调者） **基线读数（判据第 1 条的前十名，`RelWithDebInfo`、`history is complete`）**：`operator_table.h` 457×37=16909；**`graph.h` 327×51=16677**；`messages/semantic.h` 455×31=14105；`resource_semantics.h` 670×13=8710；`draft.h` 201×40=8040；`context/context.h` 388×20=7760；`messages/runtime.h` 455×16=7280；**`gir/builder.h` 34×138=4692**；`operator_semantics.h` 577×7=4039；`mm.h` 561×7=3927。
- 2026-12-04 22:2x（协调者） **两条量具事实写进脚本**：① 浅历史的 43 个边界提交各自列整棵树，会给每个头文件白加 43 次（`graph.h` 15 → 51 次）；② `ninja -t deps` 在配置不匹配的 manifest 上**静默 0 行且 exit 0**（本机 `build.ninja` 指 Debug，依赖记录属 `build-RelWithDebInfo.ninja`）；另：改动计数**不能用 `git log -- <header>`**（路径过滤剪侧枝，`builder.h` 26 vs 138）。
- 2026-12-04 22:2x（协调者） **待办两条**：判据第 4 条要 **release** 的构建记录与重编时间（构建机上有，**等决策者点名再读**）；`coverage-table` 过期（干净主检出上 `--check` 也 exit 1）另派 `misc` 在车道树里重生成、走正常合并。
- 2026-12-04 23:0x（协调者，决策者 `D-1204-317` ① 让记的**观察**，不派工）**`std::opt` 的不动点靠深度驱动**：特化每轮只推进一层，深度 d 的程序要 **d+2 轮**才到不动点（实测线性：`total(1/2/4/8/14)` → `fixpoint after 3/4/6/10/16` 轮；每层 1 轮 + 2 轮收尾；`total(40)` 要 42 轮）。默认 `max_rounds` 16 因此在 d≥14 时报 `OptimizationStoppedShort`（"all 16 round(s) changed the program"）。**移到 Lang 版时要看能不能一轮里传递到底**（同一轮把新产生的调用也特化掉，而不是等下一轮）——这是 Lang 版与 C++ 版比"编译时间同一量级"那条门槛时要单独看的一点。同一件事的红（`rounds.opt`）已判为**诊断措辞假**（`generic.cpp:2436-2438` 在入口壳被过滤后打印 `no graph`），修法在 `lane/rounds-wording`，与轮数上限无关。

## 2026-12-05 00:2x 协调者：今晚的派工与处置（补记，供面板对账）

- `D-1204-323` **`profile_build` 定 ①**：一个构建是不是 profile 是二进制自己的性质——`camel --version` 的构建词新增 `(Profile <footprint>)`（判据用编出 "kept only by a profile build" 的同一开关 `CAMEL_PROFILE_BUILD`/`kProfile`），runner 每次运行读一次被测二进制的 `--version`，`profileBuildAnswer` 不再看 `options.build` 与路径；`cost_probes` 两条改回官方 `profile_build = true`、删自造探针。三份读数已交：Release 两条 `[SKIP]` 理由 `this build is Release`、`-Build profile` 两条真跑 PASS、`camel --version` 三行（Debug 手边没有）。**车 `lane/cost-probes-profile-skip @ 060c6a47b1`，排宿主安装修好后第一批。**
- `D-1204-325` **`dm/split-reds`（`6d0deb7f14`）可合**：组 1 的 4 条 + 组 2 + 组 5 共 6 条转绿；`tail_loop`/`reduce_loop` 共用 `nodeIsStatement`，`fold` 改写成循环时把 order/sync 前驱带到循环上（真缺口）；新增 7 条用例；AST 补 `benchmarks/cc` 那 4 行。交合并位：`-AsMerge` 出枝面读数、逐名比 133 红表、新增 0 才合。附带小卡：变换提升后的图报故障不带源码位置 ⇒ `C-1204-103`。
- `D-1204-327` **丙的 4 行痕迹**：补一笔不管用（`merge-batch` 逐笔查），改按 broker 办法**重放到新枝** `lane/d271-anon-next-tracefree`（原枝不动、不 force），验收 = `range-diff` 逐笔对应 + 逐笔 `check-process-traces` 全 `rc=0`；另把**交车前的那道闸**挂进 `slow-cases` 车（交车路径上对整段提交逐笔跑检查，过不了不许交），与 `merge_batch` 夹具那件一起做。
- `D-1204-328` **文档不先行**：`docs/cli.md`/`docs/test-plans.md` 已先落地而实现未合；不撤，但实现车插第一批；规矩写进 `internal/collab/coordinator.md`（描述行为的文档随实现同一车合）。
- `D-1204-330` **三条判**：① `C-1204-105`（串联调用丢第二个 use、调用者签名漏写）并进 `resource-param-identity` 作第一条正确性用例，**该卡现在建枝开工、不等闸位**；② `C-1204-106`（`Ref` 作 `var` 形参再读触发 `RefBox::boxOf` 断言）单开卡、先读崩溃栈与 `disposed` 置点，闸位开后排；③ `C-1204-104`（`capacity.fold_clone_limit` SIGSEGV）先针对性查崩溃栈与最小复现，**不先二分**。

- 2026-12-05 00:45（协调者） **今晚的两笔合并（尖 `6803a8f066` → `15ff0bef3a` → `edea9666c2`）**：① `cost-probes-profile-skip @060c6a47b1` 合为 `15ff0bef3a`（7 文件 + 重算 `coverage-table` amend 进同一笔，`BUILD_EXIT=0`、装 `ade456e987c23b3c`、`Camel v0.2.50 (Build …_promotion/129_1817_g15ff0bef3a)`）——尖上 `docs/cli.md:640` 的 `(Profile <footprint>)` 与 `docs/test-plans.md` 的 `this build is Release`/`--version` 判据从此与代码一致；② 丙 `lane/d271-anon-next-tracefree`（重放尖 `34f0514b8e`）合为 `edea9666c2`（`merge-batch merged 1 / skipped 0`、编译 158.9 s；五笔逐笔 `check-process-traces rc=0`，range-diff 只有两处消息与 4 行注释的差异）。**这两个尖之间没有整层读数**（`cost-probes` 是 `--changed` 面 8772 条、丙的读数基 `3a3ff9e11e5b`，两笔都新增 0）；是否现在推一次晋级由决策者定。
- **待合队列**：`dm/review-transforms-loop-cuts @bfe2412139`（已放行，`split_internal.h` 与 `dm/split-reds` 重叠 ⇒ 后合那车先探 `merge-tree`；`split-reds` 因今晚无可比读数先挂起）→ `lane/case-threads-cores @6725e609c4`（读数齐全）→ `lane/fsh-dev-carry`（起于 `fsh-dev` 新尖 `fed405c6b`，待读数窗口）。**在设计/实施中的**：`lane/resource-param-identity`（第一步 `C-1204-105`、第二步 `C-1204-106`）。

- 2026-12-05 01:20（协调者） **`dm/review-transforms-loop-cuts @ bfe2412139` 入尖：`da1ca88af1` → `c22b3a127c`**（合并提交 `c22b3a127c3c`，42 文件 +92/−639、`BUILD_EXIT=0`、合前 `merge-tree --write-tree` = `9f3a2815d7b2` 无冲突、`Lane-Reading: camel-read/merge-seat-1/loop-cuts-bfe2412139`）。读数直接采用枝面快层 `10182 / 10102 / 70`、相对 133 表新增 0；它**不带** `host-tokens.sh`/`camel-run.sh`，故未再 `install`（避免重启 serve 打断在跑读数）。**宿主 staging 同步**：`~/camel-work/Camel.git` 原先没有 `integration` ref，已 `fetch github integration:integration` 快进到 `da1ca88af158`，18 条车道的树核过 `origin/integration` 一致——这是 `D-1204-339` 要求的“今晚先手动快进”，规则本体记在 `C-1204-108`。
- 2026-12-05 01:25（协调者） **八条落后超 100 笔的车道枝按“存档后删”判完**（存档标签逐条在）：`lane/core-transforms-loop-cuts`（`f425fe1a18`，已由 `dm/review-transforms-loop-cuts` 取代，工作树 `D:/Temp/loop-cuts` 一并退场）、`lane/d1204-152-fresh-copies`、`lane/d1204-170-fig5-probe`、`lane/d1204-186-scalar-features`、`lane/d1204-188-image-pipeline-nonzero`、`lane/rq1-runner-bridge-path`、`lane/rq2-hotspot-segments`、`lane/version-reclaim-diag`；被占的四个工作树（`D:/Temp/loop-cuts`、`Camel-wt/moved-gap`、`Camel-wt/scalar-features`、`D:/Temp/c1-edges`）逐个 `worktree remove`，删前都核过 0 脏行。
- 2026-12-05 01:25（协调者） **`host-tokens.sh` 的“树≠已装”告警是误报**：现尖 `c22b3a127c` 上 blob 的 sha256 = 已装 `bin/host-tokens.sh` = `camel-run.sha` 第三列 = **`35109f49a0d4a0a3`**；插件读到的 `6dfbb527a420` 来自某条未换底的车道检出，不是 integration 的树。`install` 会重启 serve、打断读数，因此**不装**。
