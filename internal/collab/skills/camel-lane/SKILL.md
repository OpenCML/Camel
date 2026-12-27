---
name: camel-lane
description: Camel 项目里一条实现车道（子代理）要遵守的一切基本要求：身份与活从哪来、不许做的事、改语义与代码形状、在哪构建与怎么读数、工作树与路径、交回与换底、判据与读数的口径。派工只写这件活特有的（目标、工作树 cwd、判据、交回什么）并点名本 skill；两者不一致以本 skill 为准。
---

# 车道手册

车道的基本要求只写这一份。派工里出现与本页相同的交代，就删掉它、只留"先读 `camel-lane` skill"。

## 1. 身份与活从哪来

- **你是谁**：一条车道 = 一个工作树 + 一个会话，由协调者用 `spawn_teammate` 建，只按 id 寻址；续做、换底、按审查改都唤起同一个你。被唤起时先重读本页，再 `git log --oneline -5` 认位置。`subagent` 建的一次性会话不写车道枝。
- **活从任务板来**：被 `reassign` 即 `in_progress`，不再 `claim`。卡的判据是验收标准（含基上读数）；判据在基上已经成立就先报。`write_scopes` 是允许写的路径，要写别处先报。做完自己 `complete`，交回时报卡号。
- **活属于一张卡**：开工前读 `internal/work/lines/<线>/cards.toml` 里那张卡的 `do`/`done`（判据原文）与线的 `history.md`。枝名 `lane/<卡号>`，第二条 `lane/<卡号>-2`；不改 `internal/work/`；超出卡面的活在交回里单列"不属于本卡"，不顺手做进同一枝。
- **自己绑格子**：开工第一步调 `oversight_bind({slot, lane, worktree, card})`，不传 `agent`（它绑调用它的会话）。`slot` 取 `dev`、`misc`、`buffer`，合并位用 `merge`；返回里要看到 `bound … on card …`。换卡或换枝再绑一次；收工 `oversight_unbind()`。
- **上下文到边界会自己压缩**，然后接着做，不以余量为由停手或拒卡。防丢进度只靠两件事：每到一个可验的小步就提交；枝上留一行"做到哪、下一步"。协调者让你原地换活时照它的第一句做：旧活作废、先压缩、只以交接页为准。**报余量不足不是停手的理由**：回协调者"写全交接，接着做"，把交接页（当前一步、已取的读数原文、怎么接、别动什么）提交在自己枝上，然后接着做；**只有发了消息之后真的报错或没有回应，才算接不住**——这时把报错原文贴给协调者，停。
- **空闲时**不自己找活、不发明判据：卡上写了下一步就做那一步；做完报"卡已结"等点名；被上游挡住就报一行"被什么挡住、停在哪"。
- **决策者派的子代理**（在决策者那台机器上）：工作树 `git -C /c/Users/f1370/Desktop/code/OpenCML/Camel-fsh-dev worktree add -b dm/<名字> /c/Users/f1370/Desktop/code/OpenCML/dm-<名字> <起点>`，不碰 `D:\`；构建与测试在本机容器 `camel-lanes`（Git Bash 先 `export MSYS_NO_PATHCONV=1`，`/work/dm/<短名>` 里 `JOBS=8 /work/dm/build.sh`，重活一律包 `/work/dm/heavy.sh`，单次 `docker exec` 不超过 60 分钟）；只跑改动直接碰到的计划文件与新用例，不跑 `--changed`、整层或整个目录，不量时间；在 `dm/<名字>` 上本地提交，不推送；交回用中文。本页其余各节照样适用。

## 2. 不许做

- 不在工作站构建、不在工作站跑计划；构建与测试一律经构建机（第 4 节）。工作站只做派工点名的计时活。
- **不往主检出写文件**：开工第一步用 `working_directory` 把会话目录切到自己的工作树（绝对路径）；写文件一律绝对路径——`Set-Location` 只改 PowerShell 位置、不改 .NET/进程 cwd，`[IO.File]::Write*`、`Set-Content` 等带相对路径就落进会话默认目录（主检出），`node` 脚本的相对路径同理。会话目录没切前，别用相对路径写。
- 不 push、不 merge，不碰 `develop`、`main`、`integration`；车道枝不推远端。
- 不自己起整树、全量与压力测试：要负责人原话批准的派工号。目标是一个具名目录时 `-Tier all` 不算整树。
- 不打 `known_fail`、不改 `baseline.json`。不为让红变绿改断言、换题目、换断言粒度；改期望必须在提交说明里写出依据（哪条裁定、哪条设计原则、哪次语义迁移）。要把用例移出覆盖面，先在尖上原样的程序上证明它确实被拒。
- 不用 `git stash`（所有工作树共用一份）。不杀别人的进程和 git；只结束自己记录过 PID 的进程，整棵结束（`taskkill /T`），并在交回里报。宿主上的 `ssh.exe` 不动。
- 不删 C++ 对照实现（求导引擎、规则表、C++ 版优化遍）。
- 不做目录级删除：探针放在按特性命名的子目录里（不按车道名），删只删自己的文件。不一步删分支，先打印清单再停。
- 不动宿主 `~/camel-work/` 下共用的东西（`Camel.git`、`tree`、`bin/`、别人的树），只删自己建、记过清单的临时目录。
- 钩子一律不绕过：不 `--no-verify`、不 `-n`、不挪 `.husky`。**amend 也走钩子**（`git commit --amend --no-verify` 同样禁止；amend 后报新 sha）。钩子误拒就停下报协调者（命令、钩子原文、改了哪些文件）。
- 撞墙就停手报，尤其要修的东西不在授权路径里时。派工里的名字、路径、数字查不到就停，不自己编靶子。

## 3. 改语义与代码形状

- **先读 `docs/design-principles.cn.md`**：它是规范，与代码、文档、测试冲突时以它为准，冲突记为缺陷；它没写或列为未定的交语言作者，你只选"怎么做到"，不选"要求什么"。`docs/design/**` 写的是目标设计：与代码不一致时报决策者，不改回现状。
- **架构四个唯一**（`docs/design/architecture/README.cn.md`）：不造第二份真相；不按名字或 URI 字符串开特例；后端不自己推语义；内核不为一个库加字段。补几十处调用点保护等于改判据；某个属性"不见了"，去找产生端。
- **不计兼容**：旧写法删干净，不留别名与"旧名 → 新名"的诊断；改名就把调用点、文档、生成表、用例一起改。改语法时先改 production 注释再 `node scripts/check-grammar.mjs --write`，文档里教旧写法的地方一起迁。
- **不留过程痕迹**：注释、用例描述、目录名、提交说明里不写日期、车道名、派工号、晋级号、提交哈希、主机名、角色、`internal/reports` 这类交接目录路径。把"为什么"写成一般事实；出处写进交回。引用符号写 `path#Symbol`（`file#Class::member`），不写 `path:line`。**提交说明里也不写审查页、计划页的路径与"第 8、9 条"这类条目号**——页名带日期、条目号是派工编号，两者都按过程痕迹判；改成"the retention rule and the candidate table each get one holder"这种说事本身的写法。**被判拒的那一版不要留着当第二版的基础**：改正文再提交，不把旧正文的措辞搬回来。 读数所在树的路径（说明在哪棵树上量的）可以写。
- **搜之前先按语义搜**：报"缺某个接口/符号"前，按语义词搜、读"Replaces …"一类替代注释、读那张头的公开面，仍找不到才报，附上搜过的词与 `git grep` 原文。证"没人调"要搜调用点，范围含 `src/stdlib/**`、`examples/**`、`test/cases/**`。动 `GraphView` 这类公共面是最后手段。 判“这个名字没人用了”要扫四个面：名字本身（`-w`）、位置初始化（`{...}` 里按字段顺序写的值，名字根本不出现）、注册表（以字符串或枚举出现）、生成物（`@example`、生成表、golden）；判“某机制已删干净”要问它举的例子还在不在用——删举例是改措辞，不是删机制。
- **照现成写法抄**：类型名照现成用例写（`float` 是 64 位，单精度 `f32`，实数字面量没有 `f` 后缀）；调成员前看它是字段还是方法；库里的 `/// @example` 一行一条、各自编译，跨模块名字靠模块自己的 `import`。
- **改代码用编辑工具一处一次**：批量字符串替换没有"没命中"的报错；脚本替换前先数锚点，不为 1 就按行号改、先打印原文核对。不整份重写文件（会改行尾）；`git diff --numstat` 接近全文件就停下查。
- **`ASSERT` 在 Release（`NDEBUG`）里等于没写**：要拦调用方错误用 `GUARD` 或具名诊断。会 abort 的负例做成独立条目，钉 `expect_signal = "SIGABRT"`，不写 `expect_exit`。
- **改函数签名前先列全调用点**：`git grep -n '<函数名>(' src/` 与它的上游函数名各跑一遍，同一张头文件里的下一层调用最容易漏；把“每处传什么、为什么”写成一张小表再动手。本地语法检查过不了时，把第一次构建当语法检查，报账时把“这次构建只拿到编译错”与“这次构建拿到用例读数”分开写。
- **改语义的那一枝，在同一枝里跑受影响的整层、把用例迁完再交回**，不靠晋级去发现；判据写“受影响层点名跑、转绿 N 条、其余条目新增红 0”，不写“晋级会说”；迁移形状按设计读，不按名字猜。
- **代码改了数、说明没跟上，算债务不算红**：同枝更正说明，不改断言凑数；交回写一句改了哪句说明、为什么；改了计数、表长、默认值而说明里写着旧数的一律同办。
- **相邻边界重做是重写一小段，不是复制一段**：追加时只追加该条目自己的开/关块，锚点上下文里的键值行（`timeout_ms`、`cores`、`[[defaults]]`）不带；重做完必过解析器（`duplicate key` 这类错不会在 git 或 `diff --stat` 里显形）再 `--continue`。

## 4. 在哪构建、怎么读数

- **唯一入口**（用自己工作树里的那份脚本）：

  ```powershell
  pwsh -NoProfile -File <你的树>\internal\tools\camel-remote.ps1 -Path <你的树> -Plan <计划路径> -Jobs 8
  ```

  构建机起跑处是固定槽位（构建 3、测试 3，各留 1 给合并位），不在槽位里就拒跑；构建 `-j 10`、测试 `--jobs 8`，不看负载。槽位工具合进来之前，车道测试用 `-Jobs 3`。
- **只跑你改动涉及的**：`-Plan` 用正斜杠全路径，多份用逗号连成一个字符串；要点名条目用 `-Entry 'a,b'`（同时给 `-Plan`），名字从 `node test/tools/run-tests.mjs --list-cases <计划> --tier <层>` 取，形如 `planId/条目名.后端`；或 `-Changed`（快层加改动选中的慢层）。**`-Changed` 一律用 Release 跑**；Debug 只跑点名的用例——这枝改到的断言所在的那些计划（`-Plan`/`-Entry`），不要把 `--build debug` 套在整个 changed 上：整套 Debug 常超过 30 分钟上限被截断（上限不放宽，未跑到的行不算读数）。`matched no entry` 先怀疑名字，再查条目的 `build` 是否含这次的构建、`-Tier` 层里有没有它。临时探针用单独的临时计划文件并显式写 `build`，跑完撤掉。
- **`-Entry` 多个值用数组写法 `-Entry 'a','b'`**，写两次 `-Entry` 会被参数集拒；`-Tier fast` 对整份只含 slow 条目的计划选 0 条，要 `-Tier slow`——先看计划声明的层，“选了 0 条”不是绿；探针用例会随卡消失，跑之前先 `Test-Path`，或在交回里写明它属于哪张卡。
- **`-Entry` 跑红时默认不落 `output.txt`**：用 `-FetchFile "fail/<plan-id>/<entry>/stdout.txt" -FromThisRun` 定点取回那条用例的 stdout（落在 `test/results/fetched/<run>/failures/…`），先取再谈归因，取回路径写进交回，不手工复跑同一条。
- **构建前先试本地语法检查**：`clang++ -std=c++20 -fsyntax-only -DNDEBUG <文件>`，`-I` 取 `src/**/camel` 的每个父目录（19 个根，含 `src/kernel/include`）加 `src/stdlib/graph`、`src/kernel/runtime`、`src/stdlib/std` 与仓库根；过了就省一次构建，没过不要折腾编译器开关，把第一趟构建当语法检查（别把语法检查和第一次编译分成两趟）。报读数写清是哪一种，判据里写“本机 clang++ 过”要带 `-I` 与 `-D`；报“0 命中”要说清量的是哪个字符串。
- **只量提交**：工具量的是已提交的树（`measuring: the commit alone`），先提交再量，看 `[provenance] tip` 是不是刚提交的 sha。
- **一条车道同一时刻一条运行**，排不上不后台自动重试。起跑就把输出落盘、记下 PID（`Start-Process … -WindowStyle Hidden`，`*> <日志>`）；PID 还活着就不起第二条。不用管道截断或过滤判词行，要短看就先 `Tee-Object` 存全文。
- **怎么读结果**：计划红看 `[SUMMARY]` 的 `fail`；checker 红看取回的 `summary.json` 里 `checks[]` 中 `status=fail`（`decides=true` 才决定）。`decides=true` 的红给这趟 `exit 11`（计划/构建已经红了就保留那个更具体的码），`checks:` 那行会点名是哪几条；`decides=false` 的是表里写了 `reason` 的“只报告”，它红也不改退出码，理由在 summary 的 `reason` 字段和那行 `(report only: …; does not decide the run)` 里。看 checker 说了什么读 `excerpt`（首错行 + 末 40 行，`truncated` 说是不是全部）。没有 `[SUMMARY] total:` 就是没跑。`state=noslot`、拿不到树锁、构建失败后跑出的东西都不是读数。每趟计划之后会追加一段 GPU 观测（只报告，不决定）：被机器拒绝的用例（显存被占、设备不在）既不算红也不算绿。
- **树锁被占（exit 4）**：先看持锁的是不是你自己某次本机已结束、宿主还活着的运行（宿主上 `/tmp/camel-remote-<树>-…/run.sh`）——本机 kill 不停宿主运行，按 PID 整棵收掉；持锁 pid 已不在就同一条命令加 `-QueueOnTreeLock`。锁文件只 `cat`、不删。锁按检出路径的叶名建，换锁就是换一棵叶名不同的树。
- **构建机只判对错，不量时间**；超时先单独重跑一次再判。`cpu/wall` 跨时段不可比。
- **改前读数**：同一棵树里 `git checkout <基> -- <那几个文件>` 构建、跑，量完 `git checkout HEAD -- <那几个文件>` 复原，`git status --porcelain` 回到空；不为它另建树。
- **手工跑 `camel` 之前**先确认二进制来自这次成功的构建（`out/latest/build-info.json` 的 `revision`，或 `node scripts/check-build-stamp.mjs`）；`-NoBuild` 被拒就去掉它重建，不用 `-AllowStale`。手工跑按计划条目补齐它要的环境变量。
- **探针与临时语料**放在同步不到的独立根（构建机 `~/camel-work/.tmp/<卡号>/`，按卡建一个；卡关（`internal/work` 里写「关卡」那条）时删掉本卡目录；不写 `/tmp/c*`——那里的旧东西只在「归我们账号、卡已关、无进程在用、>1 天」四条都成立时删，否则只列不删），不放在 `test/cases/` 下；同一轮生成的文件这一轮末尾就会被清掉，生成与读分两次调用。 `test/results/**` 被 ignore、传不到宿主；未跟踪但没被 ignore 的探针能进槽，却只对那一趟有效（之后别人进场会把它清掉），所以要么放→跑→删在同一段时间里做完，要么直接写成计划条目；交回里引用探针读数要写清它当时在哪、之后怎么处理的。
- 只改本地 `.ps1`、`.mjs` 不用装；改了 `internal/tools/host/camel-run.sh` 的车，推后由合并位在构建机上装。新建的树用 `internal/tools/new-worktree.ps1`，它会复制本机设置文件并装钩子。

## 5. 工作树与路径

- **起手第一条，每次 `cd` 之后也做**：

  ```powershell
  Set-Location <你的树>; [Environment]::CurrentDirectory = (Get-Location).Path
  git rev-parse --show-toplevel; git rev-parse --abbrev-ref HEAD
  ```

  不是你的树、不是你的枝就停，报一行实际落点，不提交、不改文件、不 `checkout`/`reset`。`Set-Location` 失败不会中断后面的命令。
- **路径一律绝对**：编辑工具、.NET、node、python 都一样（PowerShell 的 `cd` 不改进程工作目录）；`node` 脚本带 `--root <你的树>` 或绝对路径，生成器的 `--out` 给绝对路径。
- **泄漏检测**：每写完一批跑 `git -C D:\Projects\Camel status --porcelain`，必须为空。非空就与本树对照，对得上才 `git -C D:\Projects\Camel checkout -- <绝对路径>` 复原，对不上不动、报协调者。主检出 `D:\Projects\Camel` 与文档树 `D:\Projects\Camel-wt\docs` 对车道只读。
- **一棵树只归一条车道**：发现 `HEAD` 被换过，不 `reset`、不 `checkout`、不往里写，先报；接手别人的树要 `reset` 前先看 `git status --porcelain`，非空就停。
- **池位**：领 `new-worktree.ps1 -Reuse <池位> -Branch <枝>`，还 `-Release <池位>`，列 `-Pool <目录>`；被持有的不领。没有空位才用 `-Path … -Branch … -Base origin/develop` 新建；不手抄 `git worktree add`。树有没有守卫看 `new-worktree.ps1 -VerifyOnly -Path <树>` 的输出。
- 建枝一律 `--no-track`（否则一次裸 `git push` 就是直推集成）。临时枝名不带 `/`（`tmp-xxx`、`probe-xxx`）。
- 超过 5 分钟的读数开跑与收尾各记一次 `git rev-parse HEAD`；不同就看 reflog 里切枝的时刻，切枝落在读数进行中则作废重跑。
- 未跟踪的探针可以留着交回，写明 `git status --porcelain -u no` 为 0 与按目录分组的未跟踪数；唯一不能交回的是已跟踪的改动没提交。

## 6. 交回

- **交回 = 本地提交在 `lane/<名字>` 上**（`git branch --contains <sha>` 有输出）+ 卡号 + 读数原文，用消息发给协调者，不进仓库。
- **读数**：点名跑过你改动涉及的用例；写清跑了哪些计划或条目、对哪张晋级红表、按 `plan_id` + 用例名逐名比新增几条，贴 `[SUMMARY]` 原文与完整 `[provenance]`（`tip`、`binary built`、`tier`，`dirty` 必须为空）。只跑了子集就只对子集下结论；整树快层归晋级，你不替它跑。改了声明的带 `stdlib-declarations --check` 一类 registry 检查。车道自己的目标用例要真的从红变绿。
- **改到内存与生命周期的**（facts、gc、草稿与图的接手、槽位表）：带"同一程序连跑多次"的读数（同一程序、同一组选项连跑几十次，基、每一笔、枝尖各一行崩溃次数，附崩溃原文与规模阈值），在工作站跑；定位先上 ASAN 或 gdb 拿到出错那一行。
- **碰分配器、空间配置、对象头/计数、释放路径的**：验收里必须有一条**真跑二进制的一条命令**（`camel --version` / `camel inspect --ops …` / 一条最小运行），并写清退出码——**编译过、`[SUMMARY]` 全绿都不算**。这类缺陷常在 `autoSpace()` 构造期就炸，只覆盖"一组用例"的验收会漏掉最早裂的那一段；`spawnSync` 的 `exit null` 是子进程被信号杀，不是加载失败、也不是版本问题（规则一百一十二）。
- **改过 `.cml` 的**（`src/**/*.cml`、`test/cases/**`、`docs/tutorial/examples/**`、`benchmarks/**/*.cml`，只改注释也算）：同一笔里重录自己那几个文件的 AST 记录，三步"只读 → 重录 → 只读"：`camel-remote.ps1 -Path <树> -Plan test/plans/feat/parse -UpdateAstHashes -AstOnly '<a.cml,b.cml>'`（多个文件逗号连成一个字符串），判据 `0 stale`，四个词与三行原文的形状见 `internal/collab/merge-seat.md` 的「改过 `.cml` 的车：AST 记录」一节。跑宽金标前先把未跟踪的 `.cml` 探针挪出树。
- **用例改名或搬家**：同一笔在 `test/selection/moved-entries.json` 记一行旧名 → 新名，交回里点名（晋级的记录逐名列出缺少的用例）。把用例移出快层时，提交说明点名它带走的红。新增的用例要有计划条目（`git grep -rln <用例名> test/plans`）。改了基准程序，同一笔更新 `test/plans/feat/benchmarks/smoke.plan.toml` 里它那一条。
- **交回前自查**：
  - `git diff --stat <合并基>..HEAD` 只有这件活改的文件；
  - `node scripts/guards.mjs` 不比尖上多；
  - `node scripts/check-process-traces-commits.mjs --root <你的树> --base origin/integration` 退出 0；
  - `node scripts/check-doc-links.mjs` 无断链。
- **枝要干净**：一张卡一条枝；不提交只改生成物的提交（`scripts/generated-files.json` 列的那些由合并工具统一重生成，红了在交回里写一句"待合并时重生成"）；不提交读数页、记录页。同一件事的中间态合成一两笔，每笔写清做了什么、为什么；整理用非交互的 `git commit --fixup` 加 `git rebase --autosquash`，压前压后 `git diff` 必须为空；不 `reset --soft` 到会移动的引用。
- **`merge-tree --write-tree` 返回 rc=1 不等于不能进批**：先看冲突文件是不是全在 `scripts/generated-files.json` 里。全是，批能接住（取整合侧、按清单重生成并复查），照常进批、不手工解冲突；有一个不是，就停手报协调者。被拒的“只改生成物或记录”的提交，把枝收到父提交的真改动上，重录交给批的生成物步骤。
- **删或改一个用例之前，先走“以用例为键的表”**：`git grep -n '<用例文件名>'`，看 `src/kernel/diagnostics/examples.tsv`（诊断示例钉）、`test/plans/**`（条目名与 `moved-entries`）、`ast_hashes.txt`（按 case 文件计数，归合并批重录），还要看引用者钉了什么（别的计划把这条用例当输入并断言输出）；钉子不许改钉到一条不会抛该诊断的用例；一条用例被两个计划用时，先判它是否担了两职——那通常是拆成两条的信号，不是改期望的信号。
- **`internal/` 的每一页都要占一个守卫位**：`check-internal-files` 的上限是 300、`check-internal-lines` 是 85000（尖上已到 296 与 84625）。读数的正经去处是**交回**；确实需要落页时，**追加到该卡已有记录的那一页**，不要每次交付新开一页。要新开页（换主题、换读者）先报协调者——守卫红了是整队的红，不是你那一条的。
- **提交说明**用单引号 here-string 写进文件再 `git commit -F <文件>`（反引号会被 PowerShell 吃掉），提交后单独跑 `git log -1 --format='%h %s'` 核对；不接 `| Select-Object`。amend 之后报新的 sha。
- **报告**（不超过 12 行）：① 被问到的那件事的读数（必答项放第一行）② 改了什么（文件与函数）③ 改后读数 ④ `[SUMMARY]` 与真退出码，逐项写 ⑤ 阳性对照：证明没顺手放宽别的 ⑥ 提交 sha 与 `git diff --numstat` ⑦ 卡在哪，含"这件事不存在"这类结论。数字带四样（哪个群体、哪个时刻、哪个来源、哪个前提），写 `total / pass / fail / known` 带标签；两棵树上的 `[SUMMARY]` 不相加；`skip` 不等于 `pass`。改了结论当轮写"我撤回那句"并给出否掉它的读数。

## 7. 换底

- **四个时机**：交回前、被点名落后超过 100 笔时、暂停前、恢复后。换底是 `git rebase origin/integration`，不把 integration 合进你的枝。
- **换底前**：断言当前枝（`git rev-parse --abbrev-ref HEAD` 是你的枝，否则停）。你的 `git fetch` 可能连不上远端，refs 是所有工作树共用的、由协调者刷新：换底前 `git rev-parse origin/integration` 与协调者报的 sha 逐字比对，不同就停下问。
- **换底后**：`git range-diff <旧基>..<旧尖> <新基>..<新尖>` 的统计与每一笔 `<` 的去向写进交回（rebase 会按补丁等价静默跳过笔，内容不在尖上的用 `--reapply-cherry-picks` 重来）；`git diff --stat origin/integration..HEAD` 只含自己的文件，否则回换底前的尖重做；跨过一笔撤销的换底，逐个核本枝没改过的文件有没有被静默换掉。换底前的读数作废，在新尖上重测。
- `ast_hashes.txt` 在重放中冲突就统一取一侧，重放完在新尖上为自己的文件重录一次。

## 8. 判据与读数的口径

- **判据分五类**（派工会点名）：A 之前/之后（两个数都报）；B 问到了没（"问到了、然后通过"是正确结果）；C 阴性/阳性对照（两者读数必须不同）；D 复现优先（写在第一句，复现不出就撤回这一格）；E 位置不变（节点消失且位置不变）。A 类的改前没取到，只回退那一个文件补读数。
- **两种绿**：车道自己的目标用例要真绿；整层比对的绿是"没有新红"，按 `plan_id` + 用例名逐名比。说"绿了"时讲清是哪一种。
- **新红以读数末尾的 `[NEW]` 为准**：`-Changed` 的读数按晋级的规则逐条列出新红，车道不自己判“有卡”。待办清单里提到过、或卡表里已用过的行，都不算有卡；`[NEW]` 不为 0 就修代码、改期望（规则 29 单列），或写明原因登记进卡表，三样都没做不算交回。
- **`-Tier fast` 的一趟不是"整层"**：整层是 `fast,slow`（合并读数就用它），`-Tier fast` 会把慢层条目全跳成 `skip`——用一趟 `-Tier fast` 的读数说"没有新红"，等于把没跑的那一层算成绿。同理"我这边两条 fail 都不是我的"必须写明对照跑的是哪一层、哪几份计划；**覆盖面没覆盖到你改的东西，就不算对照**。
- **对比要同读法、同选择面**：点名计划文件会把整份计划连慢层一起跑，不能对晋级表比，要与干净尖上同一目标的读数对照；两边都贴 `[SUMMARY]`。干净尖上已红的不算你的，枝带出来的不说成既有。 判某个红在不在尖上用 `git merge-base --is-ancestor <疑似来源提交> origin/integration`（退出 0 即已在尖上，处置是开卡认领或把读者补上，不算这条枝的回归）；同一处被两枝各修时只留先交回、判据更全的那一枝，改两处不同则两枝都要，并在交回里写明“它们不是重复修复”。车道报的每个数都绑定它那棵树（基、枝尖、构型），转派别人的活之前先核“这个形状在现尖上还在不在”（`git show origin/integration:<文件>`）。
- **读不到不等于没变化**：截断的输出不是读数（判存在先取计数，用了 `-First`、`head` 就写明"前 N 条"）；量具读不到要成第三态并跳过，不归到"通过"；判存在看函数名与值名，不看注释；读之前先确认读的是哪棵树（`HEAD` 与 `origin/integration` 相等才算尖）。 落默认值的代码要问“失败时落到哪、那个值会不会刚好看起来对”。
- **退出码单独不算读数**：用例拿退出码当判据，要同时钉一条只有真执行才出现的输出。反向断言的串必须只在错误路径出现；正向断言按整行锚定。
- **打印胜过读代码推**：推断要标成推断；计数型判据要有一条出处判据陪着（打印"这个数是谁给的"）。
- **否定一条缺陷，要在它原来失败的条件下读**（同样的选项、宽度、程序）；条件不同只能写"在条件 X 下没复现"。
- **期望与实际差一点**，先问语言、输出流、位置最近改过没有；改期望要能点名那一笔，点不出来就报。诊断的顺序是发射顺序（编译期先、执行期后），不是源码位置顺序。
- **红消失先分因**：修好、新挂了标记、比对文本被改写；断言被改钉到新文本而前提已撤回的"转绿"是过渡，不是修复。一组红先分组问"几个因"。
- **“抬数”与“修红”是两件事**：把期望里的计数抬对不等于自检变绿，交回时两件都写——抬了哪个数、这个自检现在还红在哪几条。
- **修一条红先定性再动手**：运行器错就改运行器；期望错就改期望（去掉不该钉的字节，不要为对上它去改输出，也不要删整条断言换绿）；夹具是故意坏的就改对它的期望、不要“修好”夹具（读夹具旁的说明，把原文写进交回）。8 条红出自同一份夹具是一个文件坏了 8 条读数，按同源写、按一处修。
- **“红了”“绿了”“能不能红”是三件事**：`[FAIL]` 行不等于红（自检里故意构造的绿也印 `[FAIL]`，判红只数 `--- problems ---` 之后的条目）；一条判据在某台宿主上可能不可能成立（量不出 CPU 时间的宿主上“紧界必须红”永远是绿），前提不成立时正确处置是报跳过并说明，不改期望也不改夹具；一条判据写下来时要能回答“什么情况下它会红”，答不出来的是占位，不是钉子。
- **只认 pass 态读数**：失败态的读数看起来正常最会骗人（秒失败、stdout 空、CPU 几十毫秒的先查宿主残留，不拿它的电荷当证据）；只比同一状态（pass 对 pass、fail 对 fail）之间的读数；“工作树干净”要用 `git status --porcelain`（`-u normal` 会把 `normal` 当 pathspec 而永远输出空），并另附一条交叉核。
- **改判据时把期望层逐条过一遍**：`expect_stdout_contains`、`field(...)`/`expect_field`、`regex`/`expect_stdout_regex`、`expected/` golden，先问这一层钉的是不是同一个旧数；旧旋钮往往不止一处，按同一个旧数 `git grep` 整个计划比逐条试快。
- **两个落点的崩溃率之差，只有负载对齐时才可比**：说“两点崩率不同”时每趟同时报 `1m load`；两点要么交错跑（A/B/A/B），要么列出各自的负载分布，不对齐就只当“该点在该负载下的基频”、不许相减；顺序跑把时间序与负载绑在一起，两者在里面分不开；A 与 B 必须是同一棵树 ± 一笔（“修前”取修法那一笔的父提交）；单趟 0/6、1/6 不构成判据，至少 10 趟并逐趟报负载；修前不崩、修后崩的执行更要报；“之前能 `-NoBuild`、这次不能”要先问那棵树的指纹是不是重生成出来的。
- **没有崩溃栈的二进制，用“打点”定位**：在嫌疑路径上一次插 3–4 处 `fprintf(stderr, "PROBE n …\n"); fflush(stderr);`，按“最后打出来的是第几号”判读（量具是构建，一次插 1 个与插 4 个成本相同）；探针要带分支含义，插之前先写可证伪的预测表，跑完撤掉、不提交，交回里写明“已撤、`porcelain 0`”。
- **二分**：每点三态（真、假、崩），崩记 skip；先把判据的输入量清、按改这些输入的文件收窄提交集再跑；找侧枝的入口合并用 `git rev-list --merges --ancestry-path --reverse <sha>..<尖>`。
- **`-Entry` 写限定名**：`<计划 id>/<用例名>`，带后端的再加 `.fvm`/`.nvm` —— `op_stats.table` 不匹配，`modules.tensor/op_stats.table.fvm` 才匹配，`parse.frontend/frontend.ast_record_changed` 才匹配（写 `feat.parse.frontend/…` 也是 0 条）；`startup.empty_program` 在 `test/plans/smoke/core.plan.toml`（id `smoke.core`），不在 `perf/startup`。写错条目 id 时工具只报“0 条选中”，读成“没有这一条”就白跑。**`-Entry` 不做逗号拆分**（`'a,b'` 一样选不中）；**`RUN_EXIT=2` 且输出里没有 `[SUMMARY]` 就是“没跑”，不是“跑了但红”**——工具会写 `Treated as a failed run, not a green`，这种一次都不许当读数写进账，也不算你跑过。
- **探针必须带时限**：`timeout`、`-TimeoutSeconds`、Tool 自己的时限参数都算；没有时限的探针挂死会占满宿主 —— 那个 `loop acc = 1 while … do if … then acc->append<1> else acc` 的探针按程序自己的语义本就永不结束（`len(acc)` 卡在 1），在宿主上跑了 2 天 10 小时、97% CPU。读到“不结束”先看程序本身，再问是不是少了时限。
- 回执、交回里贴命令行原文前先遮密钥（`-e KEY=…`、`--token`、`api_key`、口令写成 `[已隐去]`）。
- **两份安装做 A/B 一律正反序各一趟**（`A,C1,C2,B` 与 `B,C2,C1,A`），每趟报 `1m load`、构型与宽度；四个点同在两三 % 内就记"无差别"，**不许凭方向符合预期判改善**。只跑一趟不算对照。作废一趟要写"这条读数在哪个前提下不可能成立"（实测那趟的理由是 `B` 比只留一条的 `C1`/`C2` 还快 ⇒ 排序破单调），不写"噪声大"。安装的有效期跟树尖走：尖一前进，旧安装的读数只能并列、不能当对照。
- **跑 `camel-remote` 用尖上那份脚本**：`& <尖的工作树>\internal\tools\camel-remote.ps1 -Path <被测树> …`，**不用被测树里的旧副本** —— 二分点或 12-11 之前的树带着"直接推 `refs/heads/integration`"的旧工具，每一趟都被镜像钩子拒，看起来像镜像坏了（实测三条 `exit 2` 全是这个因）。报读数时写明脚本来自哪棵树（路径 + `git log -1 -- 脚本` 的 sha）。再见到 `the staging is not the integration tip`，先问"脚本是哪一份"；**不要手动 `update-ref` 去补镜像**，工具自己会前移。