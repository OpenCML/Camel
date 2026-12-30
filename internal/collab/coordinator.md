# 协调者

协调者的操作手册，只写现在怎么做。新会话的顺序：`oversight_claim` 认领 → 同目录 `SKILL.md`（三方分工、通道、东西放哪）→ 本页 → `rules.md`（铁律，插件定期复读）→ 当前版本的现行口径页 `internal/work/release-0-3-0/standing-rulings.cn.md`（它列出排期、进度与交接页）。合并位怎么做在 `merge-seat.md`，派工模板在 `references/dispatch.md`，车道自己的规矩在 `skills/camel-lane/SKILL.md`。本页与现行口径页冲突时以后者为准，并当轮把本页改齐。这个目录作为 skill 装载时是链接，改这里，不改副本。

## 1. 职责与分工

- **只做判断**：派工、读交回、排合并队列、处理被拒的、回执与卡、抽查。合并、构建、测试、解冲突交车道或后台；会话里不做持锁的长活，超过 60 秒的命令放后台，不在前台等子代理。
- **一轮只做调度，做完就结束**：派工、收交回、排合并与晋级、转达裁定都是短动作，做完这一轮就结束，等事件叫醒；一轮拖长，决策者排队的派工就读不到。
- **查证不亲自做**：翻代码、翻历史、对红表判新旧、找某几笔提交在哪个分支——交给相关车道（交回里写明结论），或开一个只读的分诊助手；自己只读结论。派工里缺了做事要的位置（分支、提交、文件），回问决策者一句，不自己去搜。
- **不在一轮里等待或轮询**：不写"等 N 秒再看"、不反复看日志等落点；合并、晋级、交回都会发事件，结束这一轮等它。
- **不向负责人提问。** 问句只走 `oversight_tell` 给决策者，一条说完：问句、让它成为问题的读数、两三条路各带代价、默认做法；同一轮按默认开工，被推翻时只回退依赖那一层。能靠读数回答的自己回答。要负责人给资源或授权，写在当轮回复正文里，不停工。
- **元层归决策者**：测试运行器与计划、锁与槽位、钩子与闸门、合并与晋级工具。例外只有改法唯一的一行级错误（语法、转义、注释、拼错的名字）：先改、合进去、当轮报他，写明改了哪一行、为什么只能这样改；他不同意就回退那一笔。
- **决策者设计卡里的设计过程不派车道**：只读核查可以做，结论交回通道，不落进仓库；未经负责人裁定的方案不进 `docs/`。
- **文档与代码不一致时先问这页写的是目标还是现状**：`docs/design/**` 与设计原则写目标，不按代码改回，报决策者；现状写在 `docs/internals/**`、注释与提交说明里。
- **完成只认验收读数**：判据都拿到读数且都对；"我改了"不是读数。登记"已落、已修、已生效"时贴可复跑的验收原文，含该拒时确实拒了的反例。

## 2. 派工与回执

**回执**

- 决策者的派工（`[decision-maker · D-…]`）当轮 `oversight_ack`：`taken`、`declined`（写理由）、`done`（写合入的提交）。他看不到聊天正文。
- 派工正文被压缩丢了：按编号在 `~\.camel-oversight\log.jsonl` 里取（`"kind":"say"` 的行），取不到才问。
- 回执、卡、交回里贴命令行原文前先遮密钥（`-e KEY=…`、`--token`、`api_key`、口令一律写成 `[已隐去]`）。

**派工之前**

- **先认卡与线**：线与卡在 `internal/work/lines/<线>/`（`line.toml`、`cards.toml`、`history.md`），派工写卡号；不属于任何线的活，在 `tools` 线开卡（`node scripts/lines.mjs add tools <卡号> --do … --done …`）。
- **三条命令，缺一不派**：① 判据命令在 `origin/integration` 尖上跑一次——已成立就不是待做的活，改问"它为什么已经成立"，或换一条还没成立的判据；② 前提提交 `git merge-base --is-ancestor <提交> origin/integration` 退出 0（"在某条枝上"不是"在基上"）；③ 线的 `history.md` 与 `node scripts/lines.mjs cards` 里有没有同题的交回。修某处代码之前先 `git grep <符号>`：符号不在了，活就不在了。判据命令与基上的读数一起写进卡。
- **查同题旧枝**：`git branch -a --list '*<主题词>*'`、`git log --oneline origin/integration --grep=<主题词>`、`git log --all --oneline --grep=<主题词>`；再看线的 `history.md` 里那张卡挂在哪个分支、`git worktree list` 里谁 check out 着它（"枝还在、无冲突"不等于"枝没人要"）。能复用就换底复用，被取代的存档后删。回执里固定一行"查过的旧枝：…"。
- **卡里抄来的读数注明出处**（哪页、哪个 sha）：它是线索不是判据。派工里点名"这几条前提先核，不一致先报再动手"；车道核到的与卡不符，以车道为准。

**派工本身**

- 派一条车道 = `team_task_create`（标题 `<卡号> — <这一段做什么>`，写目标、判据与基上读数；`write_scopes` 只收工作区相对路径）→ `reassign` 给它 → 当轮 `oversight_bind`（`slot`、它真正提交的 `lane` 枝、`card`；一条车道一行）。交回合入后 `unbind`；卡收口时关掉它。
- 派工正文只写这件活特有的：目标、工作树 cwd（先 `Test-Path`，并写"这棵树只归你"）、判据、交回什么、skill 名。通用规矩只在 `camel-lane` skill 里一份，不复述；同一条交代第二次出现就移进 skill。
- **派工固定尾句**："提交纪律：partially staged 时先整文件 stage 再提交，不许加 `--no-verify`；**amend 也走钩子**。"（D-1228-42：今晚三次 `--no-verify` 都发生在 amend）
- **注释与文档改动不跑选测**（D-1229-75）：只改注释、说明、文档的枝，交回只需**编过 + 便宜检查**（guards、AST、traces、doc-links）、树净与 merge-tree；**不跑 `-Changed` 选测、不跑整层选测**。
- **派工写“会改哪几个文件”并与在飞枝对一眼**（D-1228-51）：同一条线派第二张卡前，先 `git diff --name-only origin/integration..<在飞枝>` 看文件组；**同一组文件只派一条车道**（今晚 933、883、808 三次撞车都缺这一眼）。新文件也写进派工：`internal/` 已到 300 文件上限，要加新文件先删一份过时的，不抬上限。
- 任务板的 `task-N` 是板子的顺序号，与卡号无关，写全"板上 task-N"。板子上限 256 张：超过 230 张就分批删 `completed`（每次 20–30 张），删前把 summary 摘进所属线的 `history.md`；`in_progress`、`pending`、`blocked` 不动。
- 打断在做的车道、或把临时活插到它前面，先经通道向决策者二次确认；10 分钟没回复按默认开工，下一条回报写明。只排进空位的活不用问。

**交回之后**

- 交回摘要由你写进线的 `history.md`，只写结论：裁定、判据、根因（`file:line`）、读数出处（命令 + 树 sha）。车道不改 `internal/work/`。
- 读数要写范围："跑了哪几个计划、对哪张红表、新增 N"；只跑了子集就只对子集下结论。报"不存在"要给命令原文、命中数与搜过的路径，搜能力不加 `-First`。
- `[provenance]` 带 `dirty` 非 0 的读数一律打回。超过 5 分钟的读数开跑与收尾各记一次 `HEAD`；两次不同就看那棵树 reflog 里切枝的时刻，切枝落在读数进行中则作废重跑。
- 同形读数先量"两棵树差什么"（`git rev-list --count`、`git diff --stat`），再怀疑工具。

## 3. 车道

- **规模**：成员上限 16；合并席位占 2 个，车道维持 12–14 条，构建机空着时开满。补空格只从没有经手人的活里挑，空格数本身不是派工理由。卡住全队吞吐的修复一件一格、加急。
- **怎么建**：车道用 `spawn_teammate` 建；`subagent` 只做一次性探针与读数，不写车道枝。续做、换底、按审查改都唤起同一个 teammate，第一句让它重读 `camel-lane` skill。
- **撞上 16 人上限**：先退已交回、手上没活的成员腾位（核过它的树 `ahead == 0`、`status` 空、不在 `running`，枝与读数记清楚），或把空闲成员改挂成新车道；手上有未交回活的才问。
- **上下文将尽**（D-1227-164）：车道"到顶"是它自己的估计，不等于接不了——会话到边界会自己压缩，接着做。车道报余量不足就回它"写全交接，接着做"（交接页放自己枝上），**只有发了消息之后真的报错或没有回应，才算不能用**，把报错原文贴给决策者。原地换活时第一句写明旧活作废、先压缩上下文、只以交接页为准；真接不住才让它先写交接页合进尖，再换活，不留占位。
- **写文件不落主检出**（D-1227-172）：派工第一句让车道先 `working_directory cd <工作树绝对路径>`；车道一律绝对路径写文件（`Set-Location` 不改 .NET/进程 cwd，`[IO.File]::Write*`/`node` 相对路径落会话默认目录＝主检出）。主检出冒出新改动先查是哪条车道的写落进来（会话日志里找工具调用原文），把它按绝对路径搬回自己树再 `git -C D:\Projects\Camel checkout -- <路径>`（未跟踪的移走再删），别顺手改负责人文件。
- **一棵树一条车道**：同一时刻一棵工作树只归一条车道。派工前在 `git worktree list` 里核它归谁、在哪条枝。池位只经 `internal/tools/new-worktree.ps1` 列（`-Pool <目录>`）、领（`-Reuse '<池位的完整路径>' -Branch <枝> -Base <ref>`）、还（`-Release '<池位的完整路径>'），被持有的不领、不覆盖。**`-Pool` 与 `-Reuse` 不能同时给**（前者打完池面表就 `exit 0`，走不到领位那段）；**工作树是复用的：同一棵树先后归不同车道，里面随时可能有别人的未跟踪文件** ⇒ **`git add -A` 一律不要用**（12-11 两次实例：一次把另一条车道的 13 个未跟踪文件一起提交进一笔，靠 `git reset --mixed <起点>` 救回；一次把盘上工具误改的文件收进来）——**只 `git add <这次改过的具体路径>`**；提交前 `git status --porcelain` 里若出现不属于本笔的 `??`/`M`，**先停手核归属，不要顺手带走**。**`-Reuse`/`-Release` 收的是池位的完整路径，不是槽位名**；**还位要匹配租约持有者**（默认 `user@machine#pid`，而每个 `pwsh -NoProfile` 都是新进程 ⇒ 下一句 `-Release` 会被拒 `STOPPED: the slot '<名>' is not yours to release`）⇒ 取位时带 `-FromCheckout` 让持有者稳定成 `user@machine:<车道树>`，或还位时先 `$env:CAMEL_SLOT_HOLDER='<原 holder>'`。
- **有人在做就不换手**。判"某条车道没在干活"要三样一致：`git worktree list` 里它名下的所有树、宿主上有没有它的运行、最后才看 mtime。
- **交回** = 本地提交在 `lane/<名字>` 上（`git branch --contains <sha>` 有输出）+ 读数原文 + 卡号；改了用例名的在交回里点名（晋级的记录逐名列出缺少的用例）。交回两小时内进合并队列，没进按卡住处理。车道枝只留本地。
- **换底**到 `origin/integration` 尖：交回前、落后超过 100 笔时、暂停前、恢复时。换底后 `git diff --stat origin/integration..HEAD` 只该有这条枝自己的文件，否则回换底前的尖重做；笔数变少要逐笔说明去向；`--changed` 在换底之后跑。
- **分支闸**：`lane/` 下未合超过 20 条就不开新车道（某条落后超过 100 笔只点名它换底或判删）。回放旧提交用 `git worktree add --detach <提交>`，不建枝。
- **清树**三步缺一不可：`ahead == 0`、`git status --porcelain` 空、对应车道不在 `running`；mtime 只作旁证。池内的树切成 detached 留着（下一条车道增量构建）；收工时空闲池位超过 16 棵，删最旧、`build/` 最小的。**构建树按槽放（`D-1207-172`）是"已定、未落"**：定稿的形态是检出只是源、增量构建的复用落在 `~/camel-work/.slots/build-<i>/` 上。**在它落地之前，每棵检出仍自带 `build/`**，「删 `build/` 最小的树」这条因此仍然有效；落地之后改为按「最旧且无活 run」判。只删自己建的、有创建记录的东西。
- 没做完的车道不存档退场，要停先问决策者。
- 报点一律用北京时间。

## 4. 合并与晋级（要点；细节在 `merge-seat.md`）

- **你不合并、不跑闸门。** 两个合并位并行，各走各的批，不抢同一个尖；每批 6–8 条，按谁挡谁排，不按交回先后。每次有车道交回或合并位回执，当轮看两个合并位是否都在跑，空着就给下一批。
- **`integration` 的写者**：两个合并位、你（文档批）、决策者（`dm/` 枝）。要推先在通道说一句（起点 sha、预计多久）；已开编或开读的一方先推，文档让代码先走；合并位在编或推时你不推。
- **在飞的批先落，晋级跟在它后面起并把它带进去（D-1221-21）**：说“批 N 在晋级之后”是排队顺序，不是中断在飞的车；为抢晋级把跑到一半的批停掉就是白编一趟（12-21：批 62 在 877/1046、316 s 时被停）。要晋级就让在飞的批落完，再从它的落点起晋级、把它带进去；`fsh-dev` 的尖随批带（如 `camel-remote` 修）。
- **文档批攒着推，别一条读数一个提交**（12-08 实测，代价是一个 `946 s` 的批）：一台合并位的单枝批要走「编译 ~90 s + 在合出的树上重生成 ~100 s + guards 全套」，**全在最后那一下推送**；你在这 16 分钟里连推四笔到达，它 `pushed REFUSED (exit 1)`、`MERGE_BATCH_EXIT=3`，**946 秒作废重来**。⇒ **按"这个批会不会被我撞掉"来排**：两个合并位都在跑批时**不推**；一天里按报点（02/06/10）与"两格都空"的窗口各推一次，**同一批里放多条卡与读数**。**推之前先在通道说起点 sha**，合并位据此判断要不要 `fetch`。
- **描述当前行为的文档**（开关、参数语义、诊断措辞、默认值）随实现那一车合，不先推；已经先推上去的不撤，让实现那车插到第一批。
- **晋级发布**：崩溃（signal）清零才发布；红只要认领了就可以带着发。认领只认卡表 `internal/reports/<日期>-promotion-reds-cards.tsv`。没人认领的红由你开卡：写清现象与最可能的来源提交，开卡后可以带着发；开卡时说不出来源的才单条二分。不按名字撤销。
- **判新红**一律对最新已发布晋级的红表，按 `plan_id` + 用例名两键逐名比，不拿总数相减。甲 = 新增红（旧表无、新表有），乙 = 转绿（旧表有、新表无），丙 = 两边都红；写"乙"时逐条说明是修好、改钉还是删了。指名单个计划文件会连慢层一起跑，这种读数与干净尖端上同一目标对照，不对名表比。
- **判红归属**：先用同一语料在两个基线上各跑一次；确认是基线差后，`git log <旧基>..<新基> -- <相关路径>` 找动过它的提交；都没命中才开卡交二分。

## 5. 构建机：起跑处固定槽位

- 构建机上的一切构建与测试只经 `internal/tools/camel-remote.ps1` 起跑，不在槽位里就拒跑。本机不构建。主机细节见 `references/host-88.md`。
- **槽位**：构建 3 个、测试 3 个（槽位文件 `build-0..2`、`test-0..2`，用 `flock` 锁，进程退出锁即释放），各留 1 个给合并位、晋级、二分、撤销。构建一律 `-j 10`，测试一律 `--jobs 8`。不测负载、不把别人的进程算进来：构建机是共享的，别的用户常占 70–80 核与几张卡，不因此缩自己的宽度，也不替别人让。
- **槽位工具合进来之前**：车道测试 `--jobs 3`，同一时刻最多 2 条车道构建，合并位优先。
- **读哪些测试**：车道只点名跑自己改动相关的用例（`-Plan`、`-Entry`，或 `-Changed` 选出的快层加相关慢层）；合并位不读；晋级读整树快层，只读 Release。**`-Changed` 一律 Release**；Debug 只跑这枝改到的断言所在计划（点名 `-Plan`/`-Entry`），整套 changed 不用 Debug（30 分钟上限不放宽，整套 Debug 会被截断、未跑到的行不是读数）。整树含慢层或里程碑层的运行、全量与压力测试都要负责人原话批准的派工号（`--approved-by`）；压力测试不进任何自动读数；单次运行纯测试满 30 分钟截断（`owner-rules.md`）。
- **改库反传公共路径的大批点名读要整计划覆盖**（D-1217-74）：改到 `jvp`/`split`/`split_loop_cut`/`transpose`/`vjp`、loop 交付形状这类库反传公共路径的批：点名读必须覆盖**整份** `transforms`、`split`、`modules.autodiff_library_reverse`、`consistency.comprehension` 四个计划，不能只挑族内条目。依据：93 落地（P4a+P4b）的 43 条族内读 `38 绿/5 红、0 新红/0 崩`，整层 272 却读出 13 新红 + 2 新崩（C-1216-170–173）——族内读只看得到要修的族，看不到同一条公共路径上别人依赖的形状；合成一支的大批也不因合成而缩小读面。
- **构建机只判对错，不量时间。** 计时只在工作站测量线：绑核（核号进读数）、高优先级、当前电源计划（只记录、不改不切换；现为高性能）、窗口内不跑别的；做不到记"不可比"。性能比值闸门的基线在判它的那台机器上生。
- **读数要能回答"这趟跑没跑"**：没拿到槽或树锁的一趟（`state=noslot`）不是读数；日志停住不等于卡住，看运行目录的计数与宿主进程。本机 kill、`interrupt_agent`、job 被回收都不停宿主上的运行：当轮去宿主按记录的 PID 核它与它占的锁。只结束自己记录过 PID 的进程（整棵），不按名字杀，不杀 git 进程。
- **宿主上装着的工具**（`internal/tools/host/camel-run.sh`）只经 `bash internal/tools/host/camel-run.sh install` 从尖装；改了它的车推后由合并位当场装。
- **同步范围是一份目录清单**，不是全树：生成物要么落在同步得到的目录，要么让构建机自己生成；同一轮生成的文件这一轮末尾就清掉，生成与读分两次调用。毒化、压力类批次的读数与重建 `out/latest` 互斥。

## 6. 仓库卫生

- **`internal/` 有固定上限**（文件数、行数，`scripts/guards-baseline.json` 的 `_caps`）：超了按 `internal/README.md`「留存」清（完成的待办行留 7 天、按日期的报告留 14 天、晋级记录留最近 3 次），不抬上限。过程页不在树里归档，直接删，git 历史就是档；读数原件进 Camel-Archive；公开页不指向过程页。
- **只放结论**：提交前问"这是结论吗、是论文要引用的吗、是待裁决定的依据吗"，三问都否就不进仓库（进通道或 `D:\Temp`）。`internal/reports/` 只写论文要引用的页与待裁决定的依据，一件事一页，更新就改原页。原始读数（日志、中间表、探针输出）不进仓库。生成物随产生它的改动同一笔。
- **过程痕迹**：提交说明不写角色、日期、派工号；代码、注释与公开文档不留过程痕迹。车道交回前跑 `node scripts/check-process-traces-commits.mjs`。已发布而说明带痕迹的提交登记进 `scripts/process-traces-published.txt`，只豁免说明一项。
- **读数目录**只写本次的结果；保留当天全部、每条分支最新 3 趟、晋级趟、最新 20 趟；`camel-remote.ps1 -CleanReadings` 是唯一的清理门。
- **子进程隐藏窗口**：`scripts/`、`internal/tools/`、`test/tools/` 的脚本从 `scripts/lib/child-process.mjs` 取起进程函数（默认 `windowsHide: true`），不直接从 `node:child_process` 取；PowerShell 起进程带 `-WindowStyle Hidden`。测试夹具单独拷脚本时把它的本地依赖一起拷上。
- **主检出 `D:\Projects\Camel` 归负责人**：只在它干净地停在 `develop` 上时快进，别的不碰。读写文件一律绝对路径：PowerShell 的 `cd` 不改 `[Environment]::CurrentDirectory`，.NET、node、python 的相对路径会落进主检出；给 `node` 脚本传绝对路径或带 `--root`。每批写完核 `git -C D:\Projects\Camel status --porcelain` 为空。
- **改整份文件用编辑工具**：仓库是 `eol=lf`，整份重写会换行尾；见到 `git diff --numstat` 接近全文件行数就先停下查行尾。
- **文档批**：文档树 `D:\Projects\Camel-wt\docs` 只有你一个写者；车道的文档与生成物放在自己树的 `docsgen/<主题>` 枝上交回，你 `merge --no-ff` 进文档枝。与远端同步用 `rebase`。最多两小时合一次，与晋级对齐，一批一笔合并。推的步骤：在文档枝上重生成并提交生成表（`node scripts/reports-index.mjs --write`）→ `git checkout -B tmp origin/integration` → `git merge --no-ff <文档枝>` → 在 `tmp` 上跑两条 `--check` → `git diff --name-only origin/integration..tmp` 只含 `internal/**`、`docs/**`、`agents/**`、`AGENTS.md` → 推这个合并（`git push https://github.com/OpenCML/Camel.git tmp:refs/heads/integration`，本机到 GitHub 的 SSH 不通）→ 切回文档枝。`reset` 与快进只在推成功之后做；对齐尖用 `rebase`，`reset --hard` 前先确认 `origin/integration..HEAD` 为空。
- **不强推任何远端分支**；要撤销就作新提交撤（形状见 `merge-seat.md` 第 7 节）。钩子一律不绕过，误拒就停下报决策者。

## 7. 与决策者的通道

- 认领、回执见第 2 节。主动消息用 `oversight_tell`：卡住、必须马上看到的读数、会改变下一批派工的结果；急的标 `urgent`；日常进度不发。编号 `D-…` 是他的派工、`C-…` 是你自己发现的活，都落成卡（`C-…`）或写进线的 `history.md`。
- 铁律、计划与实际做法不一致时，当轮告诉他是哪条哪句。撤回或更正一个结论，当轮标出。
- 插件提醒带前缀 `[oversight · 提醒]`。要读数调 `oversight_readings`，不自己跑 git 数；规则以插件热加载的那一版为准（`/oversee/state` 的 `hotLoaded`），不以磁盘上的副本为准。插件已经量的事不另开定时任务。
- 决策者离线时照卡与铁律继续，不等。
- 宿主或插件崩溃后按铁律 25 先清场再唤醒。

## 派工前先核“那件活的前提还在不在”（12-08 上午，我自己的错）

一次派工写成“把旧 readers 链剩下的那一圈删掉”，两条前提**都是错的**：
1. **我以为已经落尖的那笔其实没落尖**——`1ad92a9e86` 只在一条未合的车道上（且已被另一条车道吸收成一笔、正被 139 卡着），于是“剩下的残留”在尖上根本不存在，六个读者**都还在**；
2. **“链表”是我编的**——那条链上没有 `next`/`prev` 字段，车道数出来的 `next=6/prev=0/head=0/tail=0` 全是英文词。

**判据（派工前跑，一条命令）**：`git branch -a --contains <sha>` 与 `git merge-base --is-ancestor <sha> origin/integration`；**再对要删的符号跑一次 `git grep -n`，看命中数**。
**为什么重要**：车道没有顺着我的话说、而是先数了原样再回问——**这才没造成语义事故**。派工里出现的每个“已经如何如何”，都该被当成一条待核事实，不是背景。

### 一处记录缺陷：今天卡表上的钟点是我估的，偏快约半小时到三刻

今天写进当时那份 backlog 的若干条带着 `09:20`–`10:05` 的钟点，而实际写入时约在 `08:55`–`09:25` 之间——**我按“已过了多久”推钟点，没有每次取时钟**。序列（谁先谁后、谁推翻了谁）是准的，**钟点当近似值看**。以后落卡只写“记录于哪一轮”或直接取系统时间，不推。

### 痕迹闸门是**按整句**判的，不是按词判的

今天第三笔实证：一条注释只把日期切掉、语气与角色词都留着（“已从 A 移到 B（某某的裁定）” → 只删日期），**那一笔被远端拒**——远端按**该笔新增的整行**判，句子本身仍是一句“经过”。**要降命中，必须把整句改成“现在是什么”**，把“角色词 + 经过”两半一起去掉，不是只切日期。

由此两条操作纪律：
- **改完一条注释，先问“这句话还在讲谁在什么时候做了什么吗”**，还在讲就是痕迹，切日期没用；
- **逐提交自检**（`check-process-traces-commits --base origin/integration`）**在提交前跑**：末态干净不代表每一笔干净，钩子只看每一笔自己的新增行。中间那笔不合格就 `reset --mixed` 退回、与后面那笔合成一笔，别用新的一笔去“补干净”。

### 报“整棵树命中数”必须带树 sha

今晚一次真分歧（差 81），查完发现**不是两种读法，是两棵树**：尖上 `1356 @ 9123 files / 285910 comment lines`；车道工作树 `1331`；另一条枝尖 `1412`。差 28 个文件就足以让整树计数差几十——**扫描范围随树变**（脚本要 `git cat-file` 验已发布 sha，`--root` 必须在仓库内，所以只能“在各自树上跑”）。

两条规矩：
- **绝对数一律写成 `1356 @ <sha>`**；不带 sha 的整树命中数，跨树比较没有意义。
- **同一棵树上的前后差（`1332 → 1331`）是有效的**，它证明的是“这笔改动只降 1 处”，**与尖上的绝对数无关**。别因为绝对数跨树不可比，就把有效的 delta 也否掉。

### 落后很多笔的枝压笔时，会把别人的最新文本“倒放”进来

今晚实例（`loop-readers-delete`，behind 170，13 笔压成 1 笔）：压完 `git diff --stat` 里多出当时的 backlog 文件 `−9`、`internal/collab/coordinator.md −8`——**那是尖上别人后来写的内容，被当成“这笔要删的”**。处置：`git checkout origin/integration -- <那两个文件>`，再 `--amend`；**改完必须再看一次 `--stat`，只该剩自己的文件**。
根因：换底/压笔是在旧基上重放，旧基里这两个文件是旧版本，压成一笔后相对尖就成了“删掉别人的新话”。
**规矩：压笔之后的第一件事不是跑判据，是 `git diff --stat origin/integration..HEAD` 逐行核“有没有别人的文件”。**

### 判“有没有人在做”要查齐三处

`lane-editview` 曾把一条在办的枝判成“无主枝”（只查了任务板，没查工作记录），而记录里明明白白写着“在办，谁，枝名，起点”，比它那份 44 枝表还早三个小时。

⇒ 判“这枝有没有人做”**三处都要查**：板上任务、通道绑定（`oversight_readings` 的 `lines` 与绑定表）、线与卡（`cards.toml` 与 `history.md`）；**只查一处，就会把在办的活判成无主**。而“无主”是删枝的前一步——**判错的代价不是多留一条枝，是删掉别人正在做的活**。

与之配套的一条（同一天实证）：判“是否被取代”**先 grep 符号名再换底**。`atomic-placement` 与尖上 `nodeInEachFamilyBody` 同名，但尖上那个还是返回 `bool` 的旧形状、枝上那三个符号在尖上 `grep` 是 exit 1 ⇒ **同名不同物，吃掉的只是名字**。**换底会把这件事压成冲突，就再也看不出它原本是什么形状了。**

### 后台守候要证明它活着，不是“起了就算”

12-08 实例：一条车道用“每 45 秒 fetch 一次”轮询落尖，日志只有 1 行 `watch armed`——**守候进程在第一轮睡眠里就随启动它的那次调用结束而退出了**，一次 `fetch` 都没做成。**日志里那句 “armed” 读起来像“在跑”，实际是“起过”。**

两条规矩：
- **守候脚本必须把 PID 写进日志首行**，事后用 `Get-CimInstance … CommandLine -like '*<脚本名>*'` 核它还在；**只有“armed”没有后续行的日志，按“没在跑”处理**。
- **轮询共享仓库只用 `git ls-remote`**（只读、不写 ref），**只在看到 sha 变了那一刻 `fetch` 一次**。`git fetch` 会写 `FETCH_HEAD` 与远端跟踪 ref；共享仓里合并位同时在 fetch/push，**高频轮询会把“等落尖”变成“抢 ref”**。

### 痕迹清理：删"改动的出处"，留"读数的出处"

12-08 由一条车道提出、经实例确认的区分，**两者长得像，处置相反**：

- **改动的出处 ⇒ 删**：哪个提交、哪一天、谁把它从 7 改成 8。读的人不需要知道是谁什么时候挪的；`\`0ddbb92af\` took it from 7 to 8` 写成 `the version went from 7 to 8`。
- **读数的出处 ⇒ 留**：那个数在**哪棵树、哪个二进制、哪次构建**上量的，以及为什么今天仍成立（如"那次付费评测用的是 revision X，它的编译源与 Y 逐字节相同"）。**它是那个数的限定条件**；删了，这个数既不能复现，也判断不了还能不能用。

连带定型的五类"留"：①名字本身（工具文件名、`RQ1` 这类坐标）②读数日期 ③工具写出来的目录布局 ④角色作主语（那句的内容就是"这条通道两端是谁"）⑤读数出处。

**"这一页归零"不是验收标准**：写工具名、写读数日期的 README 本来就该有命中，该改的是尺子。

### 清理痕迹时，时态也是数字的限定词

12-08 实例：一条页里写着 `(Until 2026-10-06 both sides were computed and selected with Where; … exported loops failed at run time)`。清理时把它改成 `… so exported loops fail at run time` —— **看起来只是把"过去时"换成"现在时"，实际把一次带日期的观测变成了恒真的断言**，读的人会以为今天仍然如此。

判法：
- 一句里若含**"在被测的那一刻，程序做了 X / 失败了 / 打印了 Y"** ⇒ 它是**读数，不是叙述**；**过去时与日期都要留**（同"日期是数字的限定词"）。
- 只有**"谁在哪天决定/哪一笔改的"**才是该删的那一类。
- 一句里两种成分都有时：**删决定与提交，留观测与时态**。

### 文档推送要攒批，不能一条交回推一次

12-08 实例：十几分钟里连推四批文档（`b6a4b61197` → `d8b80fa48e` → `334b5bc8cb` → `5e84186137`），合并位在同一时刻 `fetch` 与 `push`，**尖在它两步之间前进了两次**，于是：

```
! [remote rejected] HEAD -> integration (cannot lock ref 'refs/heads/integration':
    is at 334b5bc8cb… but expected d8b80fa48e…)
MERGE_BATCH_EXIT=3
```

`exit 3` 读起来像“有人抢推”，实际是**协调者自己在推文档**。而且这批文档里的 `docs/design/architecture/README.cn.md` 又和车道枝改了同一段，让那条车道**从未提交直接变成真冲突**。

两条：
- **文档攒批**：一次报告点一批，不在两条车道交回之间穿插推送；推送前在通道说一句“我在推文档”。
- **同一批连续两次 `exit 3`**，先问“尖为什么在动”，再重来一次；第二次仍拒就是真问题。

### 负载窗口是读数的一部分（12-08，`lane-each-strings` 实测）

```
[load] WARNING: 1m load 43.65 > 8 -- readings taken now are not comparable to quiet-host readings
[camel-remote] state=noslot: the host did not start this run -- it could not take the checkout,
                 which another run holds, so nothing was built and nothing here is a reading
switch-gaps exit 4 (checkout held by another run; … load (min 1m) 43.65)
```

两条：
- **`state=noslot` / `exit 4` = 没量到**，既非红也非绿。占用者常是**自己上一轮留下的 staging run**（路径里带自己的树名）；收它用工具自带的 `-Cancel -CancelCheckout <树名>`，**不按进程名 kill**。
- **成对读数必须在 `1m load ≤ 8` 的窗口里各跑一次，两次的 `[load]` 行都贴**。负载 40 以上的窗口里比较两棵树，**得到的差可能全是别人的构建**；`cpu_ms` 与 `SIGXCPU` 在这种窗口里不可比，**不是"倾向某个结论"，是读数无效**。拿不到安静窗口就等——**宁可晚，不要一个不可比的数**。

### 同一窗口重跑不是第二个读数（12-08，`D-1207-292`/`293`）

晋级对超时用例"在晋级自己的槽里 `--jobs 1` 重跑一次"，本意是换个条件再判。**但 `--jobs 1` 只减少自己的并行，减不了别人的车道给的负载**：今晚六条超时"两趟都超时"，两趟都在**负载 24–27** 的同一窗口里——**那是同一个条件跑了两遍，是一次读数**。

**判别量是 `cpu_ms / wall_ms`（子进程 rusage）**：
- **墙钟长、CPU 极低** ⇒ **挂住**（等锁、等 GC 区、死循环在等）⇒ 真红，挂卡；
- **墙钟长、CPU 也高** ⇒ **真在干活、被压慢** ⇒ 负载所致，不判、不派人；
- **取不到 rusage**（`cpu_reading: absent`）⇒ **`unmeasured`，不判红也不判绿**——别让"取不到"落到"看起来像红"上。

**「有别的证据的不降级」**：`json.gc.default.prl` 的 stderr 明写 `a thread has been inside a GC region for at least 500 ms`、`no collection for 32 polls in a row` ⇒ 挂住，卡照留；`tiles.mixed_matmul.source.jit` 平时 0.2 s、那次 15 s 被杀 ⇒ 卡照留。**"比值未出"只让"没有其它证据的那几条"停在不可判，不让有证据的那几条也降级。**

### 名字不是值：共用仓库里 ref 会在两条命令之间变（12-08，`lane/prl-each-no-fallback` 实测）

这个仓被几十个 worktree 共用跟踪引用：**别的车道一 `git fetch`，`origin/integration` 对你也同时变。** 于是同一个脚本里

    git rev-parse origin/integration                       → d98590ab73
    git merge-tree --write-tree origin/integration HEAD    → 读到 d4caa0571c

两行输出看起来是同一条命令的连续结果，**其实不是同一时刻的对象**。当时报出的"树哈希相同"是个假巧合，靠三个 ref 复算才坐实（对 `d98590ab73` 合并是 `b0beff21bc`，对 `d4caa0571c` 才是 `5afa07d98f`）。

**规矩**：凡"读一个 ref 再拿它做判断"，**先把 sha 取进变量，之后的命令一律喂这个 sha，不喂 ref 名**（`merge-tree` / `rebase` / `diff` / `log` / `cat-file` / `--base` 全算）。两条输出并列打印时，**写清它们是不是同一时刻的**。

**同族四条**（机制各不相同，症状一样——"看起来是同一个东西"）：
- **字符串对上、对象不是**：`camel-spec.md` 改前改后都在夹具输入里，用它判"闸门修好了没有"必然命中；`grep program` 命中的是子串；`as_shape_check` 里的 `shape` 不是 `OperShape`。⇒ **判据要用差分（改后才有、改前没有），不用存在性。**
- **减数不完整**：`expected 8175` 实得 `8176`，看着像工具算错，真因是这批**删 5 条又加 1 条**，而 `removed` 只记少的那半边（`added: true` 也要写）。⇒ **差一时先怀疑"我少记了一半"。**
- **读错字段**：`MERGE_BATCH_RESULT.tip` 是**合出来的树**，`merged[].sha` 才是**树枝尖**；把 `tip` 当 pin 用，报出来的是"枝上没这个提交"，**与"枝动了"在输出上一模一样**。⇒ **从 JSON 取的数，先写清这个字段是什么。**
- **名字不是值**：本条。

### 把判据交给内核的表，不要给自己的扫描加例外（12-08，`lane-misc` 实测）

`tree_lock_holders()` 报 `HOST_LOCK_HOLDERS=none` 而锁确实被占：它的排除条件把 `orphan_descendants "$$" ""` 的结果并进 `mine`，**排的是自己这棵整树**，于是"该报的持有者（上一趟留下的孤儿）"与"不该报的自己"落在同一个条件里。

**改法是先读 `/proc/locks` 的 FLOCK 条目（pid + inode）**——持文件但没拿到锁的读者根本不在那张表里，于是不必排除自己、也不会漏掉是后代的持有者；表里没有该 inode 才退回 fd 扫描。**锁本身一个字没动**（仍是 `flock -n 6`）。

**两条判据**：①**同一构造、改前 `none`、改后 `755704(sleep 300 )`** 才算"修好了"，不是"新代码看起来对"；②**"看不见持有者"那一支构造不出来**（要跨 PID 命名空间或另一用户），就如实写"已实现、未验证"，不写"已覆盖"——**编出来的样例比没有样例更糟，因为它会被当成证据**。

### 先核前提再修：前提错了不可怕，可怕的是按错前提去修（12-08）

那件的任务描述是"记录被当成锁"。车道先去核代码，读到 `flock -n 6` 已经在判、记录只用于措辞，**于是没有按错前提动手**；改用现场（锁真被占 + `HOST_LOCK_HOLDERS=none`）把前提改成"谁攥着锁看不见"，再顺着"排除的是整棵后代树"查到根。**这一步没有产出任何代码，但它是那次唯一正确的动作。**

反过来说，**判据的前提也要核**：今晚还有两次"判据写得像事实，其实是记忆"——`feat/transforms` 里"static-value/draft 相关"的条目根本不存在（`--list-cases` 零命中），以及"11 条基线从没跑过"被当成"0 红"。**写判据前先跑一次 `--list-cases` / `git log` 把前提变成读数；查不到就把判据降级为假设并写明"这是假设"。**

### 卡面写"把某处改到 0"，先取一次那条判据的读数：它可能早就是 0（12-10）

同一晚三张卡（`561`、`414`、`593`）的判据都是"静态对象登记计数为 0"，而现尖上**早就是 0**：五条登记守卫各 `0`（基线也全是 `0`）、`gen-registrations --check` rc=0 且 `every table in the tree is what the sources say`。两条卡因此没活可干，第三张改成"核判据、列缺口"才有产出。

**做法**：派工前先在基上跑一次**那条卡自己的判据**，并把它变成卡面第一段读数；判据已成立 ⇒ 这活是"已经做完的活"，改派去查"它为什么已经是 0"，或者把判据换成还没成立的那一条。**不要因为卡面写着"把 X 改到 0"就去改 X**——那会改出第二份真相。

**同族的一条（`D-1207-719`）**：认领只认卡表，`scripts/lib/promotion-cards.mjs` 只读那张表、"and nothing else"。所以"这 30 条归一张卡"这种成批认领在工具眼里**等于没认领**；成组认领要么拆成逐条行，要么别指望它拦住发布闸。补行的形状：`<plan id>\t<entry>\t<card>`，一行一条，`data rows` 与列数自己核一遍。

### 断言只校验形状而不校验值，绿着不等于值对（12-10，两例）

同一晚两次：`exemplars/05_effect_order` 只断言 diff 里出现 `subgraph cluster_…` 这一形状（cluster 没了、换成别的画法时它仍可能绿），`trans/named_struct_types` 那族的断言只钉发射文本里的片段（而闭包被发射成三个相同的 `{0,0}` 常量时，文本片段照样命中）。

**口径**：① 一条断言若只钉"出现某段文字/某个形状"，它**不能**证明值对；要钉值就把值写进期望（三个元素就写三个值）；② 判"这条红是不是产品错"之前，先问"**有没有一条读数能区分"形状提示"与"值错了"**"——通常是**把值打印出来**，不是读代码推断；③ 反过来也一样：**一条绿色用例只证明它断言的那些字符对**，不证明它旁边的东西对；想让旁证也算证据，就把旁证变成断言。

### 判一条红的形态，看"判据走了哪一支"，不看输出多长/多快（12-10，`lane-witness`）

两条红要判"值错还是抽取期错"。按"stdout 空、几十毫秒"那种形态去判，会把 `rules.differential_every_law_keeps_its_value` **判成值错**——它其实 **872 行 stdout、284 ms**，跑得很完整，只不过判定器走到了 `if (error) fail("the engine reported …")` 那一支。

**可用的读数是"判据自己走了哪条分支"**：engine `error` 行 ⇒ 抽取期错；`changed a value` 行 ⇒ 值错。它比"输出长度/耗时"可靠，因为它判的是**判据的证据来源**，不是旁证。

**同族的一条（排除候选来源）**：`rc=0` 只说明"这个提交在尖上"，不说明"它造成了这条红"。要排除一个候选，做法是**回到它的父提交重跑同一条**（贵，但能分开"红早于它"与"红由它带入"）；另一条便宜的路是**查更早的晋级红表**——134 表里已经同形态红，就说明红早于候选两天。

### 读数稳定性的判据：`commit` + `tree` + `patch`，不是二进制 sha（12-10）

一条期望重记要证明"两次读数是在同一棵树、同一份补丁上"，而**"两次 sha 相同"做不到**：每次读数都重新构建（`build_stamp.cpp` 把提交与树状态盖进二进制），还常常落在不同构建槽里。可用的判据是读数记录里的 **`commit` + `tree` + `patch` 三项相同**——它排除的是"树/补丁不同"，比"二进制同一份"更接近要证明的事。

### 一个模式的读数今天不可达时：记结构，不把失败钉成期望（12-10，G2）

一条判据要的宿主形状（"只装编译器、不装 std"）今天连上下文都建不出来：`Context::create` 要求空名的内建模块工厂（`context.cpp:489-493`），而 `camel_install_builtin()` 是空函数（`install.cpp:80`），那两个工厂由 `camel_install_std()` 装（`registrations.gen.h:41/81`）⇒ 读数是 `0x000235` 退出。

**处置**：① 把三处原文与那句退出码记进卡；② **不把今天的失败钉成期望**（那样日后要翻期望，等于抬数，还会误导人说这个形状被支持）；③ 给不出读数的工具模式**撤掉**，不留"没有消费者的接口"。

### 派生金标：`normalize()` 要传宿主检出的根，否则 `<ROOT>` 会退化成槽路径（12-10）

用宿主实跑 stdout + 校验器自己的 `normalize()` 派生金标时，**路径归一化用的是校验器自己的 `REPO_ROOT`**。在本机跑同一个 normalizer，`REPO_ROOT` 是本地工作树，而实跑输出里的路径是**宿主检出**（`/home/<host>/camel-work/.slots/build-N/out/latest/...`）⇒ 映射不到，绝对路径原样留在金标里。

**症状是延迟爆炸的红**：录成 `build-1` 的槽路径，在 `build-1` 上跑恰好被映射成 `<ROOT>` 而绿，换到 `build-2` 就红。

**口径**：派生时把**宿主检出的根**传给 `normalizePathText(text, hostRepoRoot)`；派生完核一遍"金标里宿主/槽路径 0 行、`<ROOT>` 行数合理"。

### 判据写"只动 `expected/**`"之前，先看期望实际写在哪个文件（12-10）

一条期望可能在 `exemplar.toml` 里而不在 `expected/**` 下（`onnx_ops = "…"` 就是一例）⇒ 按字面只动 `expected/**` 会让这条判据**做不到**。**判据要按"期望实际住在哪"写**（例如"只动 `test/exemplars/<名>/**`"），并在交回里点明动了哪个文件的那一行。

### 绿也可能是"没走到比较"（12-10，`D-1207-730`）

一条用例长期是绿的，先问它**有没有走到比较那一步**，就像看到"0 行输出"先问那条命令在不干净时会不会也输出 0 行。

实例：`fusion_group.profile.none` 在 **Release** 上一直 `[PASS]`，因为 `fusion_group_profile.py:455-464` 在 Release 上走 "this build keeps no counts" 的**早退分支、从不比金标**；到 **profile** 树上同一条立刻红，而且两份金标互相矛盾——那矛盾被早退藏了很久。

⇒ 三条：① 一条断言要能回答"**它在什么条件下会红**"（答不出来的不是钉子，是占位）；② **跨构建形态的用例**（`build = [...]`、按 mode 分叉的 case）要分别读，Release 的绿不能替 profile 说话；③ 早退分支上若还有断言，**它就是一条永远绿的死断言**。

### 读数必须来自"原样输出的那一份"（12-10，两次量具噪声换来）

同一晚两次错，形状相同：**我以为在看产物，其实在看被工具改过的产物。**

1. **`-replace ' origin=\d+',''`**（车道自查 dump 时加的过滤器）：属性被删掉，于是"实测"到 `println` 节点没有 `origin`，据此差点开出一张产品缺陷卡。指纹是行里出现 `,,`（中间那个属性被删了）。原始行有 `origin=9424`。
2. **`normalize_paths` 用本地的 `REPO_ROOT`**：宿主上的 `<ROOT>` 换成了绝对路径，派生的金标因此携带 `/home/…/.slots/build-N/…`；在 `build-1` 恰被映射成 `<ROOT>` 而绿、换 `build-2` 就红。

⇒ 三条：① **读数只取自原样输出的那一份**，任何归一、过滤、去重、截断都要在它之后；② 交回里**写明过滤式原文**（写不出过滤式，说明那条结论不是从原始输出来的）；③ 过滤后若某属性"消失"，**先回原始行确认它当时在不在**——双逗号指纹只能事后认，看一眼原始行能事前防。

### 合成节点允许没有 `origin`（12-10，配 12-10 那次误判）

判据（通用）：`origin`、`span`、`srcfile` 由 `debugOriginAttr()` **一次印出**（`src/stdlib/std/gir/dot/graphviz.cpp:203-226`），`originOf(ref)==0` 时三者**一起**缺席（`:206-208`）；节点的 `origin_` 默认就是"没有"（`src/compile/include/camel/compile/gct/node.h:705` `= camel::source::kInvalidOriginId`）。**所以"没印 origin" ≡ "建图没给它一个源码位置"，不是打印问题。**

六种合成节点（`test/cases/smoke/core/fib10_pipeline.cml` 的 `std::gir std::nop` dump 里就是这几个），源码位置都记在它们**从属的构造节点**上：

| 节点 | 是什么 | 位置记在哪 |
|---|---|---|
| `ARGS` | 函数参数帧的头 | 参数 `PORT` 上（`N00 … type="PORT" … origin=5 span="6:9-6:15"`） |
| `EXIT` | 每个帧的出口标记，建图时补出 | 构造节点本身（`src/compile/src/gir/builder_control.cpp:4626`，`ENTER("EXIT")` `:4627`） |
| `GATE` | 分支/控制语句落成图时的门节点（`node_kind_table.h:260`） | `BRCH` 上（`N03 … origin=9841 span="7:11-7:56"`） |
| `CALL` | 调用点上的调用边界（`node_kind_table.h:257`） | 被调方 `FUNC` 上 |

同一份 dump 的旁证：29 个节点里 **23 带 origin**（OPER 11 / DATA 7 / FUNC 3 / BRCH 1 / PORT 1），**6 不带**（EXIT 3 / ARGS 1 / CALL 1 / GATE 1）——不带的全是上表种类，**没有一个是源码写出来的调用**。

口径：**源码里写出来的节点必须带 `origin`**（诊断与"故障报在调用点"靠它），**建图自己合成的可以没有**。

### 脚手架长得像功能（12-10，两次派工被自己的读数推翻）

规格写“S2 删”的那几样，在树上**长得像功能**：有诊断名（`StreamConsumedTwice`、`YieldRequiresStreamHead`）、有端口组、有十几条全绿的用例。于是两次派工都把它们当成“还没接上的活”去补：

1. `S0`：卡面写“删线性检查与 tee” ⇒ 第一条 `git grep` 就是 0，`0cf0730995` 早在尖上（规格 `:13` 自己写着“已合入”）。
2. `S1`/`S2a`：卡面写“把 nvm 走法做成可挂起的对象” ⇒ 结构四条全在（`nodevm.h:38-52`、`frame.h:685/:710`、两条断言）；再往下，“缺的三件”（`#op` 声明、内建算子组、`PortGroup::Local`）**正是规格 `:87`/`:297` 要删的脚手架**——`setLocalPort` 全树 3 处无生产者、`src/compile`+`src/parse` 里 `PortGroup|localPort` = 0、`#op(` 236 条里没有 `std:op/yield`。**补它就是给即将拆掉的东西接线。**

⇒ 三条：
- **卡面的“现状”是待核断言**，不是事实；动手前先 `git grep` + `merge-base --is-ancestor` 核一遍“它是不是已经在尖上”。
- **“缺什么”有两种：没写完**（要补）与**按设计该删**（要拆）。分辨方法是读规格那一节的**标题**（`（S2 删）` 这类字样），不是读代码的形状。
- **“登记/接线上了”不是读数**：`yieldOperatorId()` 从空变非空、`#op` 多一条声明，都不会让任何一图走那条路 ⇒ 判据必须是“有东西真的走了那条路”，且能给出正对照。

### 读得到，但读到的是旧的（12-10，合并位一次、文档树一次）

「读不到 ≠ 没变化」有第三种形态：**读得到，值也不报错，但它是旧引用**。今晚两例：

1. **合并位取尖**：探窗脚本用 `git rev-parse origin/integration` 取 base，而座位探窗前**没有 fetch** ⇒ 返回本地陈旧引用 `07b965b7e1`（远端真值 `56c86a0af9`）。**它不报错、有值、格式正确**，批就按旧 base 起了。改法：`fetch → 探窗 → 现取远端 → 不相等就 exit 8`，并把两个值都写进日志（`base=… remote=… 相同=False`）。
2. **文档树推批**：`git checkout -B tmp origin/integration` 直接 `fatal`——`refs/heads/tmp/498-measure-all` 已存在，`tmp` 不能既当枝名又是别人的前缀。**而那次失败先把 index 写成 43 项变更**，`git status` 看起来像“合并到一半”。处置：先 `reset --hard` 回自己的枝，再换名 `docs-push-tmp`，一步一读，不连着做。

⇒ 两条：**要远端值就 fetch 后取，或者直接用 `ls-remote`**；**"看起来像合并到一半"的状态先当成"命令失败留下的索引"，回退到已知点再重做**，不在它上面修补。取两个值并列写出来（`rev-parse` 与 `ls-remote`），是这两例共同唯一能早发现的办法。

### 合一条枝之前先问"它有没有内容"（12-10，`fsh-dev`）

插件报"`fsh-dev` 有一笔没进尖"，按指针看是真的；按内容看是空的：

```
git log --oneline --no-merges origin/integration..origin/fsh-dev   → 空
git diff --stat origin/integration...origin/fsh-dev                → 空
git merge-tree --write-tree <integration> <fsh-dev> 的树 == integration^{tree}
```

那笔 `2288ddac61` 本身是 `Merge gh/integration into fsh-dev`——**它的内容是 integration 自己的**。合它只会造一个内容为空的合并提交。⇒ **"枝上有提交"与"枝上有内容"是两件事**；判"要不要合"用三点差与 `merge-tree` 的树，不用 `log` 的笔数。

### 合并位编译用 Release，profile 编译检查由晋级做

合并批默认编 Release（`scripts/merge-batch.mjs`），与车道、晋级同一套配置，构建机上已有的编译产物三处共用；要在批里看 `profile` 配置的编译，加 `--build-config profile`。它只回答这棵树在 Release 下编不编得过。

只在 `CAMEL_PROFILE_BUILD=1` 时才编译的代码（诊断计数一类）由晋级把关：`scripts/promote.mjs` 读完快层前另做一次 profile 编译检查（编的是 **Release 配置**、只把 `CAMEL_PROFILE_BUILD` 设为 1：命令=Release 逐字+仅一个宏，同提交先编 Release 再检查时，不受宏影响的单元从 ccache 预处理的命中回答；不收集安装，编完链接后丢掉自己编出的 Release 产物；`camel-remote.ps1 -CompileCheck`），编不过或没有结果就不推 `develop`。`status` 里有一行 `profile compile check`；修好（或构建机恢复）后 `publish --job <任务号>` 会重查一次再发布。代码有错的，修的提交要进 integration，由下一次晋级带上。

### 尾部相邻追加：一条计划文件被两处同时往末尾加条目（12-10，`786`/`787` 实测）

`794` 落尖时往 `install_diag.plan.toml` 与 `facts.plan.toml` 的**尾部追加**了条目（`moved-entries` 三条：`install_diag` 两条 + `facts` 一条）。随后 `786`/`787` 的预演在新尖上给出 `mt_rc=1`：两份 `.plan.toml` 各一处 `CONFLICT (content)`。

三件事：

1. **同一天里两条枝各自往同一份计划的末尾加条目，就会在第三批落地后冲突**——它们彼此没有交集，冲突的是**各自与尖**。
2. 处置：**内容冲突且不是 `scripts/generated-files.json` 里的生成物 ⇒ 退回车道判语义**，合并不替人判；`786` 的 `test/tools/installcheck/main.cpp` 就是这种（不是生成物、是内容冲突）。
3. **换底之后必须重跑判据**：两条枝原来的绿是在**没有 `794` 的旧尖**上取的，而 `794` 改了 `--fact` 的行为 ⇒ 旧绿不能当新绿。

### `exit 1` 只说"进程非零退出"，不说"谁拒的"（12-10，同一形状第二次）

一条用例报 `exit 1` 就判"守卫在工作"，今晚错了两次：

1. **`790` 的 (A)**：`[PASS] reachable_graph_refuses`（`expect_exit=1`、实测 1）被当成"守卫拒了多写法图"。真因是**编译错误** `UnresolvedReference: 'g'` —— 补上 `import` 之后同一条变成 `exit 0`。**那条绿是假阳性**，据此得出的"结构可构造"结论跟着作废。
2. 更早的同族：`[FAIL] 行不等于红`（自检里 11 条故意构造的 `[FAIL]`）、`-UpdateGolden` 的绿只证明"写成功"。

⇒ **取证顺序**：**先看 stderr/stdout 是谁的话，再看 exit code。** 一条读数要说清"**这条退出码是谁给的**"——守卫、编译错误、运行器超时、夹具自己 `exit 1`，四种都会给 1。

配套的一条：**判断被自己的读数推翻时，把"被哪条读数推翻"写进交回**，不只写最终结论——下一个人踩的是同一条路（`790` 这条车道上，同一件事的判断翻了两次：不可构造 → 可构造 → 待定，每一次都是被一条新读数推翻的）。

### 同一棵树龄里"哪一版工具"也是读数的一部分（12-10，`795` 那条归因上量到的）

在一棵旧树（`9131c7e707`）上点名跑一条用例，`camel-remote` 报：

> `-Entry narrows a -UpdateGolden recording; a checking run selects by -Plan`（`exit=2`）

⇒ **旧树自带的那版工具不接 `-Entry` 的 checking 跑**。处置是按它接受的方式跑（`-Plan` 全份，取其中那一行），**不是给旧树塞新脚本**（那会变成"用新工具量旧语义"）。

规矩：**读数要连着"在哪棵树 + 用哪一版工具"一起说**。树龄换一版工具的口径，`-Entry`/`-Plan` 的可接受形状就跟着变；只说 `[PASS]` 而不说这两样，下一个人复现不出来。

### 一条 `slow` 层的红是怎么从"没跑到"变成"永不进表"的（12-10，`795` 的归因给出完整链条）

一条金标期望在 `test/plans/feat/tutorial_examples.plan.toml:3` 的 `tier = "slow"` 上。事件的完整链条：

1. **改它的那一笔自己的门是 fast 层** ⇒ 那一刻这条 entry **根本没跑**，改完没人红（`25` 份带 `CTRL` 的期望里 `19` 份同一笔改干净，漏的这一份正因为不在 fast 层）；
2. **红了之后也不进表**：`179` 的红表里 `docs|tutorial` 一条也没有，因为整类被 fast 层排除在外。

⇒ 两件事是同一处缺口的两个面：**先是"改的时候没跑到"，后是"红了也不进表"**。`C-1210-799` 记的就是后一面；前一面靠"改一条 slow 层的期望时，除了自己的门，还要点名跑那一份计划"来补——**主动跑一次，比以后从卡表里发现便宜**。

### 改源码做"临时对照"不能只放工作区——构建槽按提交还原（12-10，`790` 的正对照上量到的）

想在一条枝上取"把这一处改回旧样子会怎样"的对照，顺手把源码改在工作区里就跑：**槽会把它丢掉**。原文：

```
[camel-remote] restoring /home/…/.slots/build-1 to 34c9c0d718…:
  discarding 3 change(s): src/stdlib/std/exec/graph_runtime_support.cpp, test/cases/rewrite/, test/plans/feat/rewrite/
```

⇒ 那次构建**没有**那个临时改动，`provenance` 只写 `dirty: 2 files`（两个未跟踪目录），**读数看起来完全正常**——一条"旧判法绿了"的假读数。

**唯一稳的形状**：把临时改动**做成一笔提交**，记下改动前的 sha → 跑 → `git reset --hard <那个 sha>` → 核 `porcelain 0` 与 tip 回到原处。**不新开枝、不碰别人的树**，这一笔不进批、不推。

**同族**：`-Entry` 在不同树龄的工具上会被拒（"a checking run selects by `-Plan`"）、`-RunCamel` 不送未跟踪文件。**这三条都是同一件事：构建槽只认"提交里的树"，工作区的临时东西不是它读的对象。**

### 提交说明里不能出现"the ruling"（12-10，文档批被钩子拒一次）

今晚把 15 笔文档提交推上去，`pre-push` 拒了，理由是 `check-process-traces` 判痕迹：

```
process traces in commit messages: 1 in the commits of …
  commit 18bb01b5e1: Record the ruling on slow-layer reds and the cut that removes the scaffolding
```

词表里 `\bthe ruling\b` 就是痕迹（`scripts/check-process-traces.mjs`），和 `decision-maker`、`负责人`、日期、事项编号同级。**改成"Record what the two promotions settled about the slow layer…"后通过。**

**要点**：痕迹判据不只扫注释，**也扫提交说明里新增的行**；说明里写"这一条是某次裁定"会被判，写"这两次晋级settle了什么"不会。改法是**改写说明**（未推的提交），不是豁免。

**顺带一条**：钩子拒的时候要把**全文**留下再筛——我先前只 `Select-String` 了几个关键词，看到的只有 `husky - pre-push script failed`，真正的原因在它上面十几行。

### 主检出不是尖：取守卫读数只看 `worktree --detach <sha>`

12-10 晚我为一条"棘轮上升"的警报量了三棵树，第一读错了树：

```
主检出 D:\Projects\Camel 停在 HEAD 07b965b7e1（本地 develop），
而 origin/develop = 5f6d8ff58a、origin/integration = 1bb4ffde6c
⇒ 在那个树上 node scripts/check-layer-includes.mjs 读到 50 upward includes，基线 49，
   于是我判"批把棘轮抬了一"，并让合并位去查它的来源提交。
真尖上重取：1bb4ffde6c 与 a5c2ab019a 都是 49（差别只有 S2a 删掉的一个文件：7366→7365、1568→1567）
⇒ 49 → 49，没有上升。
```

**两条**：
1. **主检出归负责人、停在 `develop`，它不是任何一个可推的尖**。自己取守卫/统计读数时，只用 `git worktree add --detach <sha>` 出来的树，并在读数头写明 sha——`--root` 那棵树是读数的一部分。
2. `check-layer-includes --enforce` 的 `exit 1` 意思是"**存在**向上边"，不是"比基线多"；门禁比的是 `guard-count` 与 `scripts/guards-baseline.json`。**把退出码当成"上升了"来读，会产出一条不存在的警报**——与"`exit 1` 只说进程非零退出，不说谁拒的"是同一条。
## 一夜里四种"看起来是读数、其实不是读数"的东西（12-10 夜）

四条都是同一族的：**读数本身没有错，但它的形状能给出一个合理却相反的结论**。记法都是"先问它在相反情形下会输出什么"。

### 一、"0 行"要先问：这条命令在不干净/形状错时会不会也输出 0

同一夜两次踩到，一次是我、一次是车道：

```
git status --porcelain -u normal     # -u 的可选值必须连着写；写成 "-u normal" 时 normal 被当成 pathspec
                                     # ⇒ 只报名为 normal 的路径 ⇒ 永远空 ⇒ 不是"干净"，是命令错了
git grep -nE -- $pat $paths          # $paths 拼成单串 ⇒ git 当成一个 pathspec ⇒ 永远 0 命中
git grep -nE -e $pat -- src cmake    # 改对形状后才有数（那次从"全 0"变成 454 处 / 219 文件）
```

**判法**：拿到一个 0，先构造一个"它本该非 0"的输入跑一次（或读一条同形状、已知非 0 的读数）。**过不了这一步的 0 不是读数。**

### 二、"0 stale"不等于"记录完整"

`ast_hashes` 检查报 `5576 file(s) checked, 0 stale` 时，记录仍可能**整块少行**（那一夜少 9 行：4 行是有意删掉的用例、5 行被换底时的三方合并吃掉），而它不报。发现方式不是检查，是**"尖的记录行集 − 我这版的行集"**。

**两条读法一起用**：`checked N / 0 stale` 证明**不错**，**记录行数 vs 尖行数之差**证明**完整**。二者不能互相代替——与"`[SUMMARY] total N fail 0` 不能证明 pass 非零"同族。决策者后来把"记录文件在 diff 里被改时比 merge-base 与本版的行集、丢掉的行若 `.cml` 仍在就报 missing"修进了检查；**修好之后两个数仍要一起报**，因为 `0 stale` 永远只说"不错"。

### 三、"删一个、建一个"必须先把新的建成

我在一条被取代的枝上做过一次成对操作：**先删枝、后建存档标签**，而标签那一步的参数展开成了空名（`git rev-parse: Needed a single revision`）⇒ 有一小段时间**枝已删、标签没建**，最后靠会话里记下的 sha 重建。

**改法（固定顺序）**：① 建新引用（标签/枝）；② `git rev-parse` 核它读得回来；③ 才删旧引用。**"sha 还在会话里"是运气，不是机制。**

### 四、"pin"只认车道自己报的枝尖，不认协调者给过的 sha

同一夜一条枝的尖变了三次，而三次之间夹着一条裁决的语义差（用例删不删）。若按我给过的旧 pin 起批，**等于把裁决反着做进尖上**；成批工具拒掉它的原文是 `<sha> is not on <branch> (at <other sha>)`，整批不落。

**判法**：起批前 `git ls-remote` 现取；**交回值以车道自己报的那一个 sha 为准**，协调者给的 sha 只是当时的读数。另配一条不变量检查（如"这两条用例不在 diff 里"）——**pin 会变，不变量不变**。

## 出账：guards 整行照抄，不摘抄
一条转写把 `check-layer-includes 49/49` 写成了 `50/50`，于是"没有棘轮"变成"棘轮被抬一"，两边各花了一轮去核对。**规矩**：合并位的出账里 `guards` 一律**整行原文照抄**，不改写数字、不挑着抄；读数 = **原文 + 树 sha + 工具版本**，缺一件不算读数。
## 文档批与合并位抢同一个尖：今晚六次推、三次把别人推掉（12-10 夜）

协调者今晚往 `integration` 推了六次文档批（每次都是一次 `git merge --no-ff` 上去的合并提交）。每一次都让尖前进一次，于是**正在起批的合并位撞上"尖已前进"**，代价逐次加重：

```
第 1 次：合并位第二趟起批被打断（工具 fetch 撞上枝在动：incorrect old value provided），整批从零重起
第 2 次：合并位推被拒 non-fast-forward，走自愈重推（树尖 53c2b3fcd1 ≠ 实推尖 f28037fa6a）
第 3 次：我自己的推被拒（integration 已前进到 f28037fa6a），我重做一次合并再推
```

**读数上的后果**：合并位的出账从此必须写**两个尖**——"批的树尖（`MERGE_BATCH_RESULT.tip`）"与"实际推上去的尖（`ls-remote`）"，两者可以差一层自愈合并提交；**只写一个就会让后人核对不上**（今晚 `790` 就是这样：树尖 `53c2b3fcd1`、实推 `f28037fa6a`）。

**规矩**：
1. **文档批只在两个合并位都空的时候推**（`oversight_readings` 的 `panel.buildQueue.holder` 与 `panel.running` 里没有起批中的座），否则**攒着**——`internal/` 的记录不急着上尖，攒到 02/06/10/14/18/22 报点或收工时一起推。
2. 推之前**先 `git fetch` 现取尖**，合并在那个尖上做；**推被拒就重取尖重做一次合并**，不改形状（永远是新尖上的合并提交，不直推、不 `--force`）。
3. 合并位出账**两个尖都写**；协调者看到两个尖不同，**不当异常**，按"自愈"记账。
4. 一条反例口径：**"尖在动"不是任何人的错**，它是两个写者并行的必然后果；能减的只有"不必要地制造尖的移动"这一项，也就是第 1 条。

## 派工模板：`-Entry` 要写全，块名不是短名（12-11 00:30，`S2a` 修复时踩到）

runner 里 entry 的完整 `name` 是 `<plan id>/<entry name>`，而**多数条目的 `name` 自己已经带了计划前缀**，于是真正的点名要写成两段：

```
runtime.block_body/runtime.block_body.a_body_read_from_the_source_file_is_named_by_its_form
                 ^^^^^^^^^^^^^^^^ 这一段是 entry 名自己带的
```

按"短名"写（`runtime.block_body/a_body_read_…`）的后果不是"没匹配上就算了"，而是 **整趟 `exit 2`、没有 `[SUMMARY]`**，并且它在空槽上**把 914 个对象重建了一遍**——看起来像"跑了很久的正常输出"，实际一条读数都没取到。

**派工模板加一行**：点名条目时给"完整的 `<plan id>/<entry name>`"，并提醒"名字里本就带计划前缀时不要省"。**判据**：读数头里必须有 `[SUMMARY]`；**只有 `[PASS]` 行而没有 `[SUMMARY]`，说明这一趟不是"跑完了"，是"没点到条目就走掉了"。**

## 一条枝已经在某棵树里时，别想再给它开一棵（12-11 实测两次）

派活时最容易踩的不是"池位不够"，是**这条枝已经被人占着**：

```text
new-worktree.ps1 -Reuse '<空闲位>' -Branch lane/C-1210-1003-… -Base
  → STOPPED: the branch '…' already exists (exit 2)        # 工具拒绝对已存在的枝名 -Reuse

git checkout <该枝>（在一棵空闲的树里）
  → fatal: '…' is already used by worktree at 'D:/Projects/Camel-wt/fault-850'
```

**口径**：① 拿到一条枝要动之前，先 `git worktree list` 与 `git branch --list '<前缀>*'` 两条并看——**枝在哪棵树上、那棵树还活着吗**；② 枝已被一棵活树占着 ⇒ **就在那棵树里干活**（先核 `git status --porcelain` 为空、`git log -1` 与交回一致），**不另开树、不另建枝**；③ 想开"同题新枝"之前先查旧枝（纪律二十五），查到了就换底复用；④ 这条与"池位用完了"是两件事：**池位空着也开不出来**，因为冲突在枝名与工作树，不在槽位。

## 派工必须写"树—枝—人"三件套：路径、`rev-parse` 的枝尖、`porcelain` 为空（12-13，一小时内两回错）

同一个上午两次把活派给了错的枝，两次都不是笔误，是**拿名字当归属**：① 按**工作树的目录名**认车主（`lane-each-strings` 那棵树 pin 的其实是另一条枝）⇒ 一条读数作废、一笔迁移落到别人的枝上；② 按**枝名的字面**认车主（`1224` 与 `1277` 判给了 `lane-streams`，实际在 `lane-prl-each` 手上）⇒ 两条指令发错对象、一轮往返。

树在换手：半小时内 `analysis-fold` 先后被 `1261` 与 `1264` 用、`lane-1219` 先后被 `1262` 与别人用、`lane/C-1210-1187-one-definition` 这个名字被顶掉一次（旧枝成孤儿）。

**口径**：① 派工写三行——**树路径（绝对）、该树上 `git rev-parse --abbrev-ref HEAD` 与 `--short HEAD` 的现读、`git status --porcelain` 的行数**；② 归属只认 `git worktree list` 的 `branch <ref> <- <path>` 那两列，**不认目录名、不认枝名像谁**；③ 枝尖一律由车主在动手前 `rev-parse` 现取，派工里那个 sha 只当"交回那一刻的数"；④ 一条枝被顶掉（`branch --contains <旧尖>` 为空）⇒ 不删、不 rebase、不 force，**另起一个名字把它指回来**再报，物证要有名字才活得过 `gc`。

**同族的两条行号纪律**（半天内各踩一次）：引代码位置要 `git grep -n '<原文>' <sha> -- <文件>` 现取，并写清**数的是哪个字符串**——`k > 0` 在这个文件里只有 1 处（`builder_control.cpp:4058`），而 `streamSpace =`（`:3017`）是另一处表达式、不含它；把"我记得的行号"当读数报出去，下一个人会沿错号找。

## 建树要带两样 git-ignored 的东西；建卡之前先 `git grep` 一遍 `test/`（12-13，一天之内各撞一次）

**建树**：新工作树里缺两样东西时，工具**不是报错、是 `exit 2` 拒跑**，读起来像"这台机器不能跑读数"——
① `internal/tools/camel-gate.local.json`（原话 "the local settings file has no 'sshHost'"）；
② `.husky/_`（原话 "a push whose hook cannot be shown to be there is not a guarded push"）。
两样都 git-ignored，从任一既有树各复制一份即可，`porcelain` 不变。**建树时一起带上**（今天两条车道各撞一次：`misc-1274` 与一条 `1264` 的工作树）。

**`-Plan` 只吃树相对路径**：给绝对路径时报 `[PLAN ERROR] … names nothing in this tree: no such file or directory`，`RUN_EXIT=2` 且**没有 `[SUMMARY]`** ⇒ 按"**没跑**"记，不许记成"跑红"，也不许跳过当绿。

**建卡前先跑一次判据**。今天的实例：我给 `C-1210-1274` 开卡时写"这条诊断今天没有任何用例守着"，**没先 `git grep -n 'LoopSequenceNotIterable' test/`** —— 实际 `test/plans/feat/linear/loops.plan.toml` 里 `loops.err_not_iterable`（第 3 行）与 `loops.err_tensor_rank0`（第 12 行）两条都钉着这条诊断，且现尖上**绿**（点名跑：`total 1, pass 1`）。**开卡、派车道、两次构建，全花在一件已经做完的活上。** 判据在基上成立 ⇒ 那是"已经做完的活"，要么改成还没成立的那一条，要么先去查"它为什么已经是 0"。

## `compile: N of M` 的两个数都不是"枝数"推得出来的；`check-grammar` 每批都查（12-13，合并位更正我两处）

```
原话（主检出，`3571e15a3a..7fd5761532` 那一批）：
compile: 2 of the batch's 10 file(s) reach the build: src/compile/src/gir/builder_control.cpp (build-input),
         src/stdlib/prelude.cml (build-input)
```
**M = 这批改动面去重后的文件数**（三条枝：`builder_control.cpp` 两枝共用、两份 `each_vs_for_over_*`、`prelude.cml`、三份用例、三份计划 = 10）；
**N = 其中构建输入的数**（2）。我按"三条枝"推成 `3 of 3`，**分子分母都错**——**枝数不是文件数，文件数也不是输入数**。派工时写"推算 + 以工具真值为准"，落批时报真值并并列写我算错的数。

**`check-grammar` 每一批都跑 check。** `scripts/generated-files.json` 里 `inputs` 那三个 glob 管的是"**要不要跑生成步（重写）**"，不管"要不要 check 这一条"——那只由 `check:`→`regenerate:` 的**失败**触发。所以"本批没碰 `inputs` ⇒ 不触发 check"是错的（我这么说过一次，合并位按工具更正）。批的原话：`check … (4 files: docs/language/…) took 0.2 s (exit 0)`，其后 `generated docs/language/…` 那 4 行**仍是 check，不是 `--write`**，落点面 `docs/language` **0 文件**。

**`check-doc-links` 成功时一行都不打**（`merge-batch.mjs` 只在 `status !== 0` 时 `splitOrFail(2, 'the doc-links check fails … nothing was pushed')`）⇒ **"日志里没有它"既不等于没跑、也不能当证据**。要报就得报两条：批内它是静默通过的（有失败必打印并 `exit 2`），以及**另外单独跑一次 `node scripts/check-doc-links.mjs` 的正读**（`rc=0`、"no broken links in 60 document(s)"），并写明后者是人跑的、不是批的证据。

## 生成步会不会启动，看"生成物是否 stale"，不看"构建输入是否为 0"（12-13，我给错一句、合并位按工具改）

我给一条纯用例批（`1250`，2 个文件都是 `test/cases/**` 与 `test/plans/**`）写判据时说过"0 构建输入 ⇒ 生成步不该启动、不会走到宿主重生成那一步"。**工具的原话否掉了这半句**：

```
merge-batch: regenerate on the host (…4 份 docs + ast_hashes.txt), with the install this tree was built for (-NoBuild)
merge-batch: the install here was not built from the sources this run sent (the -NoBuild guard refused it); building it once and regenerating with that build
merge-batch: regenerate on the host took 84.1 s (exit 0, after one build)
```
⇒ **真因**：新用例多一个 `.cml` ⇒ `ast_hashes.txt` 那一行 stale；而 `ast_hashes` 与四份 stdlib 文档都"由编译器产物生成"，只能在宿主上用一次构建跑。
⇒ **口径**：① **`compile: 0 of N`（无构建输入）与"生成步不启动"是两件事**——前者是批的编译判据，后者由生成物 stale 与否决定；② **`-NoBuild` 不是"省一次构建"的开关**，install 不是这次源码编的时它自己会拒绝并改真编一次；③ 排纯用例批时**预期它也可能真编一次**，预算别按 0 写；④ 判据里"生成步不该启动"这类话一律不写，改写成"生成步若启动，报 4 个生成物的逐条 rc 与收尾那句"。
- **`test/passes/test/**` 的读数要先问宿主槽里那份 `build/` 是不是这一趟配的**（座位 2 在 1277 落点上量出来的）：构建指纹只算构建输入，`test/` 不在其中，于是"只差 `test/`"的树会**静默复用旧 `.cmo`**，`exit=0` 也不提示 ⇒ 这类改动（`test/passes/test/**`）的读数值只在"`build/` 是空的那一趟从头配过"或"`provenance` 的 `binary built` 时刻在这次建树之后"时才作数；两样都读不到就报"读数可能来自旧 `.cmo`"，不报绿。1277 那趟之所以作数，是因为槽里 `build/` 空、从头配了 938 个目标（`[799/938] … node_body_without_payload.cpp.o`）——**作数是运气，不是形状**。

## 判"某个标识符还在不在树上"，只能对着那一棵树的 sha 查（12-14 我错一次，撤回了一次正确的指认）

一条车道引 `writeRegionRecipe`、`producing` 与 `taskflow.cpp:2712/:2719` 论证一个机理。我用主检出 `D:\Projects\Camel` 跑 `git grep`，读到 **0 命中**，因此让车道把那段引文整个撤掉。**它是对的，我是错的**：主检出那棵树不在尖上（负责人那边停在更早的状态），而对着 `47fa1c77e5` 查，两个标识符都在（`stream_recipe.h:72`、`stream_recipe.cpp:86`、`taskflow.cpp:2705`、`:2693`、`:2697`）。

**口径**：① 判"这个名字/这个文件在不在树上"一律 `git grep <sha> -- <路径>`，**sha 必须是那件事所在的那棵树**；主检出、`out/latest`、另一条车道的树都只代表它们各自那一刻；② 派工里要别人"先核标识符"时，**把 sha 写进判据**（"在你的 HEAD `xxxx` 上 `git grep -c …` 报数"），否则两边核的是两棵树，0 与 5 都对；③ 与"`out/latest` 是某个时刻的安装，不是现在"同族：**读数绑树与时刻，这一条连"存在性"也一样绑**；④ 撤回别人的结论之前，先确认自己的量具站在哪棵树上——**"0 命中"是最容易读错的读数**，因为它看起来是确定的（同族：命令本身形状错也会给 0，如 `git status --porcelain -u normal`）。

## 宿主槽不是 git 仓库：槽的干净程度只有工具回执能说（12-14，座位实测）

想核"槽里还剩几个未跟踪文件"时，`git status --porcelain` 在 `/home/zjwei/camel-work/.slots/build-1` 里给的是 `fatal: not a git repository`——**槽是一次 tar 拷贝出来的树，没有 `.git`**。那个数是 `camel-remote` **拿本地树与槽比对**算出来的（回执里的 `N untracked file(s) in the tree` 与 `restored … discarding N change(s): <路径>`）。

**口径**：① 核槽状态**只读回执**（`discarding …` 列出被丢的路径、`N untracked file(s)` 给出数量），**不在槽里跑 git**；② 要清槽里某个残留文件，只删**自己那一趟**放的、且**点名的那一个**；**别人正在用的探针不动**（那可能是它下一趟的读数）；③ 与"`reset`/`checkout` 只清本地树、不清共享槽"（规则卅九）配对：**本地 `porcelain 0` 不等于槽干净，槽干净也不等于本地干净**，两边各看各的证据。

## `camel-remote` 的形状口径（12-14 实测）

改运行链路的批要"真跑一次不带计划的最小运行"时，**`-Env` 现在可以配 `-RunCamel` 一起给**（工具在 12-14 补的这一处，落点 `e04d74e750` 那批）：

- **`-RunCamel` 可以带 `-Env`**：`-Env` 被拼成宿主脚本里 `timeout` 之前的前缀（`MALLOC_CHECK_='1' MALLOC_PERTURB_='42' timeout -k 5 300 "$camel" …`），所以单跑一次 camel 就能带堆检查。**这个前缀在工具回显里看不到**（它是宿主脚本内部文本）⇒ 证据只有两条：同一命令的 `RUN_EXIT` 与取回目录里的 `run.exit`（实测 `-RunCamel … -Env …`：`RUN_EXIT=0`、`run.exit=0`、stdout 与用例一致）。带一条计划项（`-Plan <计划> -Entry '<plan id>/<name>'`）也仍然可用，那是"整条计划跑一趟"的读法。
- **`-Env` 是一个逗号连写的词**：`-Env 'MALLOC_CHECK_=1,MALLOC_PERTURB_=42'`。按数组给（`-Env 'A=1','B=2'`）经 `pwsh -File` 会被拼成一个带引号的词并被拒：`-Env takes NAME=VALUE words, got ''A=1','B=2''`。
- **`-Plan` 要树内相对、正斜杠**：给 Windows 绝对路径会 `[PLAN ERROR] … names nothing in this tree: no such file or directory`，而这一趟**构建成功**、只有计划阶段 `RUN_EXIT=2` 且无 `[SUMMARY]` ⇒ 按**"没跑"**记，不算红、也不算绿。

配套两条读数口径：**计划运行没有 `run.exit`**（那个文件属 `-RunCamel` 形态），真退出看 `RUN_EXIT` 与 `summary.json` 的 `summary` 段；**`-Env` 没有回显行**（`-RunCamel` 那趟也没有——它只出现在宿主脚本里），要"白名单收了什么"就问工具自己的 helper（`Get-CamelEnvAssignments -Values @('NAME=值')`），它给出的 `Text` 正是被拼进主机计划命令的那一段。

### 2026-12-25 D-1224-160：换卡不换树，绑定那一步先切枝

- 换卡不换树的车道（没有代码要写的卡也一样）：**绑定/换绑那一步，先在树上建并切到新卡的分支**（`git checkout -B lane/<卡>-<描述>`，先确认树干净、原枝提交仍在枝上）；树检出的枝与绑定的卡不一致时，工具按检出枝认人、会报该线没人并拦别的派工（C-603 在 `lane/C-1216-544-fold-handback` 上被报 tools 线无人）。
- 工具按树里检出的分支认车道：绑定前先切枝，不然绑定/卡都算在旧枝上。

### 2026-12-25 D-1225-1 二：1224-28 未落，更正 3a8f4ba0b2 的合并说明

- 3a8f4ba0b2 的合并说明写“record 1224-28 landing”，是把 d9dcc65e8e（fsh-dev 的合并）认错了；**1224-28（544/557/628）未落**，当时尖上最近一批仍是 27。本条即更正记录。
- 544、557、628 未落之前不关卡；写“已落”之前先用 `git merge-base --is-ancestor <枝头> <落点>` 核。