> 本页并入旧页 `pre-merge-trace-scan.md`（旧名保留，供检索）。

**原文页与行数**：`collab/merge-seat.md`（127 行，其中正文 126 行） + `collab/pre-merge-trace-scan.md`（95 行，其中正文 94 行） = 222 行；本页 231 行 = 各旧页正文照搬 220 行 + 结构 11 行（页头、标题、行数对照、每节的节标题与导语、空行）。

# 合并位


合并位的操作手册，只写现在怎么做。合并位是协调者名下的常驻车道：先读 `SKILL.md` 与 `skills/camel-lane/SKILL.md`；负责人定的流程规矩与守住它们的程序在 `owner-rules.md`；构建机槽位在 `coordinator.md` 第 5 节。

## 0. 座位

- **两个合并位并行**：各有自己的座位树与 `seat/merge-<n>` 枝，各走各的批，不抢同一个尖。座位树只归本座位，别人不读不写；合并位也不碰别的工作树，尤其不碰正在跑读数的车道树。
- **只做四件**：成批合入、整批一次增量编译、守卫与静态检查、推送。不跑测试读数（读数在车道与晋级，`owner-rules.md` 的 `merge-compile-only`），不替车道解文本冲突、不替车道重录 AST。
- **晋级、二分、撤销也归合并位**，用合并位的槽；合并位的构建排在车道之前。
- 前台不跑超过 60 秒的命令：放后台，要结果时再取，否则收不到协调者的消息。
- 不 `git stash`（所有工作树共用一份），不杀 git 进程（`index.lock` 用 `scripts/check-index-lock.mjs` 查持有者），不强推任何远端分支，不改写已推的提交。

## 1. 一批怎么组

- **取活**：任务板上 owner 是本座位、车道已交回、写了要合的 tip 的卡，加上协调者排的队列。tip 不等于枝的当前尖就不动手，让车道重交；从说"要合这条"那一刻起，那条车道不再往上提交。
- **批量 6–8 条**：不同区、都带了读数的枝一批合。只动文档、测试、`internal/`、工具的枝不编整树。
- **上一批一落点，当即起下一批（D-1224-156）**：上一批落点一出来，合并位当即拿“已交回、无表外红、核对齐”的枝起批，**哪怕只有一条也起**；没齐的自动进下一批，**不为它等，也不用等协调者或决策者点头**。**“核对齐”由车道在交回时一次给全：NEW 计数、AST 核对行、traces 退出码、guards 退出码；缺一项按未交回处理**（C-544 就因缺 AST 行拖住过一批）。
- **快车道（D-1223-74，取代「每批顺带合 fsh-dev」）**：一批里**没有文件进编译**（`merge-batch` 自己判，打印 `no compile` 或 `documentation merge`）的走快车道——**到了就合，不攒、不排在编译批后面，目标推上来 15 分钟内落 integration**。
  1. 只跑合并工具自带的便宜检查和被改工具自己的自测；**不编译、不跑计划、不要 changed 读数**。
  2. **编译批正在跑也照合**：编译批推之前会自己把这类新到的提交并进去，不重编。为此快车道用**另一个合并位的树**。
  3. 改 `camel-remote`、`host-*` 的，仍先跑一次**不带计划的最小运行**；这一步不省。
  4. 混着源码或用例的枝不算，照常走编译批。
  5. `fsh-dev` 按此快车道合（它只含文档、`internal/` 与工具）。
  6. **带 `Fast-Lane: yes` 尾注的枝只推到 origin 等常驻 `fast-lane.mjs --watch` 合（D-1225-34）**：合并位**不手工合这类枝、不占 `fast-lane` 检出**（手工合会抢它的检出与锁——C-678/C-605 两趟把它的 pass 锁停 14 分钟，state `at` 停走，oversight 才报“停”）。合并位只把该枝 ref 推到 origin 后等 watcher 的落点；watcher 自己判 `no compile`/`needs-build`（带尾注但进编译的枝它会退回编批）。推 ref 被钩子拒就停下报协调者，不绕。
- **零待合内容不合**：`git merge-tree` 出的树与尖逐字节相同，或 `git merge-base --is-ancestor <车> <基>` 退出 0，就是内容已在尖上。`尖 vs 枝` 的差量若是"合进来会删文件"，是同一内容已由别的提交合入，同样作废，并记一行是谁带进去的（`git log --oneline <尖> -- <路径>`）。这种枝存档后删：`git tag archive/<日期>-<车道> <tip>`（本地）→ 树干净、无锁、无活会话后 `git worktree remove`（不带 `--force`）→ `pwsh -NoProfile -File internal/tools/camel-remote-cleanup.ps1 -Branch <枝>`，先看清单再加 `-Apply`。

### 收件条件

缺了退回车道补，不先合了再补：

- **读数**：车道点名跑过它改动涉及的用例，交回里写明跑了哪些、对哪张红表、新增几条，带 `[provenance]`；改了声明的带 `registry` 检查（`stdlib-declarations --check` 一类）。没有读数的枝不进批。**交回时一次给全四样：NEW 计数、AST 核对行、traces 退出码、guards 退出码；缺一项按未交回处理**（D-1224-156）。
- **改过 `.cml` 的**，带自己新增、改动用例的 AST 记录（见第 3 节）。
- **改到内存与生命周期的**（facts、gc、草稿与图的接手、槽位表），带"同一程序连跑多次"的读数：同一程序、同一组选项连跑几十次，基、车道每一笔、车道尖各一行崩溃次数，附崩溃原文与规模阈值。在工作站跑，不上构建机；单次全绿不算。
- **改到运行入口、调用、装载、计数这几处的**，交回除了 NEW=0，还要给一条计数：**同一调用做 N 次与 10N 次时，分配、编译、Program 份数各多少**（一条可核的读数，点名测的是哪条路径）；没有就不收。答案全对而每次调用都重建（C-567）就是这样漏过去的（D-1225-19）。
- **只动 `docs/**` 的枝**逐页问"在描述当前行为吗"（开关、环境变量、参数语义、诊断措辞、默认值、生成物形状）：是，它描述的代码必须同一批或更早已在尖上（拿页面点名的符号到尖上 `git grep`），否则退回等那车；设计页与 `internal/` 的记录直接合。
- **动量具的枝**（`test/tools/**`、`scripts/**`、`internal/tools/**`、钩子）：看它是"加一条专用规则"还是"放宽全局匹配器"，后者测得更少，不合，报协调者。
- **卡面写着"留枝不落 / 待裁 / 停手"的车不进批**：起批前对清单里每一枝核一次卡面，不是新闸门，是起批时本该看的那一栏。按枝名里的卡号在 `internal/work/lines/<线>/cards.toml` 与 `history.md` 找到那张卡，**把卡面与相关记录读完再判**——出现"留在枝上不落""不许落""不落尖""待裁""停手""他定之前不派"中的任何一种 ⇒ **这一枝不进这一批**，报协调者并贴那句原文。判据只认卡与线记录的原文，**不认任务标题、也不认交回里"可以落了"**；除非卡面上有更晚的一句取代它，那时要**点名取代它的那一句**才可落。`C-1210-1290` 就是读了交回、没读这一栏被合进批的那一条：那一趟整层随后报 `new_reds 205`、`new_crashes 10`，整笔撤回。
- **找不到状态列不等于没有禁止**：卡面或线记录里可能带着多行的原文片段（含 `|` 或 `||`），读的是整段卡面而不是某一格；读不出是否被禁止就按"未定"处理并报协调者补明，不许读成"没说什么"。

## 2. 怎么合、怎么构建

- **起批前（三样并列）**：`git fetch https://github.com/OpenCML/Camel.git '+refs/heads/*:refs/remotes/origin/*' --prune`（本机到 GitHub 的 SSH 不通，走 HTTPS）；座位树干净，`HEAD` 必须正是本批的基，不是就拒绝并复位——上次中断可能留下已提交未推的合并，不要把它当"车已在尖上"；**宿主读数**：`df` 按槽的构建目录照做（盘快满时构建会以别人的名义失败），`load` 决定这批排不排得上（满槽负载远高于核数时，批会以"编得很慢"或"超时"的形状失败，不会以"编不过"的形状出现，但两者的日志都长得像）。
- **推送前必填：点名读数未到不推（D-1225-26，D-1225-28 更正）**：本批要交回的“点名读数”在推之前写成一项填清——**范围**（哪组计划/后端）、**谁交**、**run 号**、**判词行原样**（如 SIGABRT 条数、NEW 条数）；**填不出就不推**。**批可以照常先编、读数同时跑**（“未到”管的是推，不是编；写成“不起批”会每批白等一次编译）。上一批没等读数就推、就起晋级（`b7f` 前那批 91 红/31 SIGABRT）白跑一趟。已有读数的枝也要写明“读数在哪个枝尖上量的、对哪张红表”。**动求导或变换的枝（autodiff 规则/规则集、transforms）交回前的点名读数必含 `compile/rulesets` 与 `benchmarks.smoke`**（D-1225-33 四：这两处四趟没人点过，崩溃到晋级才现）。
- **`exit 1` 的构建失败先别信**：先在日志里找 `ending what this run started and did not collect:` 与 `-Cancel` 的记录——**我们自己收掉的 run 也叫 `exit 1`**，而前缀二分只会把它读成"带这条枝编不过"，于是 `merged: []`、`skipped[].reason` 写 `the build fails with it`、树复位到基，看起来像那条枝坏了。凡是 `-Cancel` 之后收到的 `skipped[].reason` 里有 `the build fails with it`，先按**单枝批**重跑那一枝再判，不要拿它当"编不过"的证据。
- **一条命令**：

  ```
  node scripts/merge-batch.mjs --seat <座位树> --no-fetch --base origin/integration --lanes <lanes.json> --push
  ```

  `lanes.json` 是 `[{"branch": "lane/x", "commit": "<40 位 sha>"}]`；命令行写法是 `--lane <枝>@<40 位 sha>`，短 sha 解析不出来。
- **两批流水**：批 N 推送前，批 N+1 用 `--stack-on <批 N 的尖> --stack-from <批 N 的座位树>` 叠在它上面合、编；N 落了 N+1 紧跟着推，N 没落则退出 6、什么都不推。
- **工具替你做的**：在尖上逐条合成合并提交（第一父是尖）；文本冲突的车跳过、退回车道换底；只在 `scripts/generated-files.json` 所列生成物里冲突时取 integration 侧继续，批尾在合并树上重生成一笔；会把尖上较新的文件改回旧版的车跳过并列出 `would revert:`（要合须人判后加 `--allow-revert`），合并后仍是尖上新版的文件只列 `behind:`、照常合；带过程痕迹的车、只改生成物或记录页的提交跳过；车道新增的文件在合并结果里丢了就停；整批一次增量编译（默认 Release，`--build-config profile` 换成带调试信息的）；编不过按前缀二分，拿掉第一个编不过的车，其后的在最后一个好前缀上重合再编；推送时远端新到的若只是页面、记录与生成物，就合进来重检后推（每次最多两回）。
- **退出码**：0 完成（看汇总里的 `skipped`）；2 工具没做成（参数、座位脏、git 失败、构建无判词、座位树没有钩子）；3 推送被拒——新到的提交碰了构建、用例或量具，从新尖整批重来；4 座位树被另一趟运行占着；6 叠在下面的那批没落；7 尖本身编不过（先修尖，不拿掉任何车）；8 已落 integration，但构建机的镜像没跟上。
- 合完再看一眼 `git diff --stat <基>..<批尖>`：文件集合应等于各车交回的并集。
- **批里有 revert 时**：合完要核**被退的内容确实不在**（对被退的每个文件/符号逐条 `git grep` 原文核对），不能只看祖先关系——同一批里别的枝可能带着被退内容的副本，把退回盖掉（C-567 退回被 C-651 枝上的副本盖回，尖上 `holdClosure(` 仍有 7 处，D-1225-24）；解 revert 冲突时整份取退回侧也会把同文件里别的提交（如 C-544 的 CAST/COPY/LEN 三段）一起丢掉，取回要按“带着要找的内容、不带被退内容”的那个提交来取（D-1225-25）。

## 3. 改过 `.cml` 的车：AST 记录

- `test/plans/feat/parse/golden/ast_hashes.txt` 覆盖仓库里每个 `.cml`，不缩窄。它现在也列在 `scripts/generated-files.json` 里（`host` 条目：`regenerate` 是 `--update --only '**/*.cml'`，`check` 是 `scripts/check-ast-hashes.mjs`）：合并位在合并树上跑生成步重录、再检查。车道仍在自己树上录好并在交回贴读数（缺了到晋级读层就是新红）；但只改生成文件或记录的提交会被 `merge-batch` 的 `noiseCommits()` 跳过整条枝（碰构建、用例或工具的车道不自己提交生成物）——录/生成物要和源或用例的改动放在同一笔提交里；若已单独成笔，合并位按源提交的 pin 合（`--lane '<枝>@<源提交 sha>'`），生成物交给合并树的生成步重算。
- 要不要重录看"这次会不会改变编译器读到的 AST"：增删或改 `src/**/*.cml`、`test/cases/**`（只改注释也算）；改名字或类型的身份、名字解析、打印的提交，连一字未改的文件也会动。
- 车道的做法是"只读 → `-UpdateAstHashes` → 只读"，交回贴三行：

  ```
  ast hashes: <N> file(s) checked, 0 stale
  [camel-remote] ast-hashes exit 0
  [provenance] tip <录制的那个 sha> (clean)
  ```

  判词读 `summary.json` 里 `checks[]` 中 `ast-hashes` 那条的 `status`/`exit`，不看整趟退出码。数字随尖变，不抄上一轮的。
- 四个词：`mismatch` 文件在、记录的 hash 不是现在的（查是内容变了还是记录旧了）；`missing` 记录里没有这一行，`recorded -` 就是它（新语料，直接 `-UpdateAstHashes` 加）；`gone` 文件没了、记录还剩一行（弄清为什么没了，确该删才 `-AstDrop`）；`stale` 是三者之和。

## 4. 门禁与守卫

- **推送钩子**（`scripts/hooks/pre-push`）在 integration 上查：不强推；无冲突标记；每次到达都是合并（第一父链上每一笔都是合并）；改了构建读的路径（`scripts/common.js` 的 `BUILD_INFO_ROOTS`、`BUILD_INFO_ROOT_FILES`）就要有 `camel-remote` 留下的构建记录（`<git common dir>/camel-built/<sha>`）；过程痕迹；线与卡的写法（`node scripts/lines.mjs check`）；`owner-rules.md` 的改动带 `Owner-Rule-Change`；`develop` 只收晋级的发布。本地 `npm run build` 不写构建记录；纯文档合并不要求记录。被拒时读它点名的原因补那一样（多半是对座位跑一次不带计划的 `camel-remote.ps1 -Path <座位树> -Kind merge`），不重推、不绕过；误拒停下报决策者。
- **守卫棘轮**（`merge-batch` 自己做，`scripts/lib/guards-ratchet.mjs`）：推之前在要推的树上跑 `node scripts/guards.mjs`，与本批开跑时尖上的数比；哪条比尖上多、或读不出来，这批就红（退出 2），一笔不推，点名守卫与带上它的车。尖上原有的超额是旧债，归造成它的车道还。整批把某条守卫降下来时，同批把基线改低；基线只降不升，要升就单独立项、决策者批。`internal/` 的文件数与行数是 `_caps` 固定上限：超限要降的是树，不是数。
- **存储种类 switch 的守卫** `scripts/check-node-kind-switch.mjs` 不进每批的门；**每日代码审查时取全树读数**（`guard-count` + 逐行 + 与 `home-ownership.json#knownOutside` 的差），写进当天的审查页。棘轮只减不增。

## 5. 推送与核对

- **推成功只认两样**：`MERGE_BATCH_RESULT` 里 `"pushed":true`，和 `git ls-remote origin refs/heads/integration` 回读到的就是这批的尖。本地有合并提交、脚本打了"已推"、`exit 0` 都不算。报给协调者的是回读的 sha 与构建记录在不在。
- **谁先推**：另一个合并位、协调者的文档批、决策者的 `dm/` 枝都可能要推。推之前在通道说一句（起点 sha、预计多久），已开编的一方先推。晋级钉在它读的提交上，跑的时候 integration 照常合批；记录枝由晋级自己落，落不上的由合并位补。
- **`push`、`fetch` 非 0 先读末行**：`pre-push:`、`husky` 开头才是钩子在评判内容；`non-fast-forward`、`fetch first` 是远端动了，`merge-batch` 先自己处理；TLS 握手失败、`unable to access` 是网络，重试同一条命令。
- **宿主工具**：改了 `internal/tools/host/camel-run.sh` 的车，推完当场在构建机上从尖装（来源树 `HEAD == origin/integration`）：`bash internal/tools/host/camel-run.sh install`，再跑 `camel-run status` 与 `camel-run self-test`，把 `installed <sha>` 与 `selftest: N checks, 0 failed` 两行贴进这批的回报。`camel-remote.ps1` 每次运行随传，不用装。

## 6. 晋级与发布

- **工具** `scripts/promote.mjs`，起了就走、轮询看，不在前台等：

  ```
  node scripts/promote.mjs start --publish [--tip <ref>]
  node scripts/promote.mjs status [<任务号>]
  node scripts/promote.mjs cancel [<任务号>]
  node scripts/promote.mjs publish --job <任务号>     # 读完而没发布的，在已有读数上发布
  ```

  一律 `--publish`，不手推 `develop`。同一时刻只有一个晋级（一把锁）。死活只看 `status`：工作进程有心跳，判死即清理、放锁；不看日志 mtime。
- **读什么**：整树快层、只读 Release、全部后端；与紧邻上一次已发布晋级的红表按 `plan_id` + 用例名逐名比。约两小时一次；只改一两个测试文件的单枝小车可插到成批车之前。
- **多久起一次**：每批落完就判够不够晋级条件，够就起，不等下一批攒厚。
- **何时发布**：profile 编译检查（编的是 Release 配置、只把 `CAMEL_PROFILE_BUILD` 设为 1，命令=Release 逐字+仅一个宏；不收集安装，编完链接后丢掉自己的 Release 产物，晋级自己在另一棵树上做）通过才发布，编不过或没有结果都不推 `develop`；崩溃（signal）清零才发布；红只要认领了就可以带着发。认领只认卡表 `internal/reports/<日期>-promotion-reds-cards.tsv`（`plan`、`entry`、`item` 三列，tab 分隔），晋级工具与插件都只读它；没人认领的红由协调者开卡，开卡后可以带着发。改名的用例由车道在交回里点名；上一次读数有、这一次没有的用例，晋级的记录与日志逐名列出，不挡记录与发布。
- **GPU 观测行**只归 gpu 壳与它的例外表 `internal/tools/gpu-plans.exceptions.txt` 管，晋级的红表比较跳过这一类。例外写实际看到的主机原因（`CUDA_VISIBLE_DEVICES`、显存被外部作业占满等），是临时的：卡空闲时单独重跑，绿了删条目，红了开卡。真用例不在观测行里重复。
- **发布做的事**（工具自己做）：把被测提交本身推到 `develop`，写并推 `refs/tags/promotion/<n>`（编号取自 `develop` 上的 tag），把红表与记录以只含记录的合并落到 integration，尖动了就换尖重做（最多 5 次）。落不成时日志点名 `record/promotion-<n>-<尖>` 枝，由合并位手工以只含记录的合并落一次；晋级本身已经发生，不重跑。`develop` 比 integration 只少一笔纯文档时不为它补跑。

## 7. 撤销与二分

- **不按名字撤销。** 只有协调者开卡时说不出来源的红才单条二分：`scripts/bisect-merge.mjs` 在 integration 的第一父线上二分，用合并位的槽。
- **二分前先证判据可重复**：同一提交连跑三次一致，内层命令先单独跑通一次；判据不稳定就不二分。不为二分去撤一个让缺陷稳定下来的提交。
- **撤之前查两件**：有没有别的枝按它的新接口依赖它（有就只撤致红的那一笔，同族文件整体取一方）；有没有一笔只改金标、按它的新形状重录过（`git log -G` 记录文件），有就一起撤或当场重录。
- **撤一笔的形状**（钩子要"每次到达都是合并"，也要构建记录）；推之前先在回报里写一句要撤哪一笔、以什么形状：

  ```
  git switch -C seat/merge-<n> origin/integration
  git revert --no-commit <被撤的提交>          # 撤一笔合并加 -m 1；有冲突就停下报
  git commit                                   # 说明写撤的是哪一笔、为什么
  git switch --detach origin/integration
  git merge --no-ff seat/merge-<n>
  pwsh -NoProfile -File internal/tools/camel-remote.ps1 -Path <座位树> -Kind merge   # 留构建记录
  git push https://github.com/OpenCML/Camel.git HEAD:integration
  ```

- **判"撤了没有"不用 `--is-ancestor`**（被撤的合并仍是祖先）：看第一父线上的撤销提交，或 `git diff --stat <被撤合并的第一父> origin/integration -- <路径>` 为空。

## 8. 卡住时先看什么

- **不出活先看树，不加活**：`git log -1`、`git status --porcelain`、宿主上有没有占着座位树锁的运行。
- **树锁被占**（退出 4、`state=noslot`）：读持锁的 `host= pid= run=`。`that pid is gone` 是残留，同一条命令加 `-QueueOnTreeLock` 重试；pid 活着就查是谁的运行——本机 kill 与会话中断都不停宿主运行，按记录的 PID 整棵结束（先确认不是 git 进程），不按名字杀。
- **远端运行的死活**看远端运行目录（`transcript.txt` 的 mtime、`pass/`、`fail/` 下的目录数、子进程），不看本地镜像日志；构建阶段慢不是卡。
- **在老提交的临时树里跑**：先把后来才有的钩子开关、被前置检查点名的新脚本与生成表从尖上补进去，否则是"钩子拒了、什么都没量"。

- **在座位树里 install 宿主工具要带两个环境变量**（12-08 实测，两座位通用）：WSL 里的 git 读不了 worktree 的 `.git` 文件（里面写的是 Windows 路径 `D:/Projects/Camel/.git/worktrees/merge-seat-1`），于是 `camel-run.sh install` 报 `cannot take a commit from …: it is not inside a git checkout` 并退 3。解法不改文件、不建新树：
  ```
  export GIT_DIR=/mnt/d/Projects/Camel/.git/worktrees/merge-seat-1
  export GIT_WORK_TREE=/mnt/d/Projects/Camel-wt/merge-seat-1
  bash internal/tools/host/camel-run.sh install
  ```
- **本地杀干净不等于宿主干净**：座位树里提前停掉合并批之后，宿主那层 `run.sh` 可能还活着（只剩两个 `tee`），下一次运行会因此 `exit 4`（座位树被占）。停批要连宿主那一层的 PID 一起看（`host-slots.sh status` 两栏）。
- **合并批的输出接到文件，不要接管道**（`| Tee-Object`）：接管道时后台任务一 abort，管道就销毁，之后再问"它当时在跑哪一步"就只剩推测。
- **"痕迹"类拒收先看枝的基，不要先怀疑车道**（12-08 实测）：痕迹检查按 `origin/integration..HEAD` 的 diff 判"新增的行"。**一条落后很多的枝，会把 integration 已经删掉的行重新显示成"它新增的行"**——于是闸门拒收，而车道一个字节都没写。实例：一枝落后 21 笔、被指"新增 14 行带日期的注记"，核下来那些行在 integration 上早已改过、不在它改的 31 个文件里；只 `git rebase origin/integration` 就绿了。**判法**：被指的行**在不在 `git diff --name-only <基>..HEAD` 的文件清单里**；不在 ⇒ 先换底再重跑检查。
- **交回前自己先跑一遍 `--range` 检查**：同一辆车被同一个检查器连退两轮，多半是它只改了被点名的几行、没确认整个范围已经干净。让车道**把 `--range` 的命令与 rc 贴进交回**，一次到位。
- **写提交消息时"描述删掉了哪种形状"会命中那个形状**（12-08 两次实测）：说明"删掉带日期的注记"或"去掉被取代的条目"时，一旦把形状举例写出来，检查器按字面命中，**连 `-UpdateAstHashes` 都跑不起来就被拒**。改写方向是"**只留规则本身**"，不举例、不复述检查器给的原句。判法：重写历史后 `git diff <merge-base>..HEAD | git hash-object --stdin` 改前改后相同 = 只动消息、内容未变。

## 合并前的痕迹表：`lane/*` 逐条跑 `check-process-traces` —— 旧页 `collab/pre-merge-trace-scan.md`（95 行，下文原文照搬）
排批之前先跑的那张表：哪条枝带着过程痕迹进来、几处、`文件:行`、该谁擦；复现命令与两点 diff 的假阳性说明在节内。


> **排一批合并之前，先跑一遍这张表：它说哪条枝带着过程痕迹进来、几处、`文件:行`，以及该谁擦。**

过程痕迹（`refactor stage 2.3`、带日期的裁定、枝名、`task-<n>`、提交 hash、"以前是 X 现在改成 Y"的叙述）在
`scripts/check-process-traces.mjs` 里有确切定义。合并位替人擦痕花的是**排批时才发现**的时间；这张表把它挪到
**排批之前**。

## 做法（只读，不改任何枝）

一条专用工作树，逐条检出待查枝的尖，对**该枝自己的提交**跑 `--list`：

```powershell
$repo = 'D:\Projects\Camel-wt\misc'          # 任一条基于 integration 的工作树
$tmp  = 'D:\Temp\trace-scan'                 # 一次性
git -C $repo worktree add --detach $tmp origin/integration
foreach ($b in (git -C $repo for-each-ref --format='%(refname:short)' refs/heads/lane/*)) {
    if ((git -C $repo rev-list --count "origin/integration..$b") -eq 0) { continue }
    $tip = (git -C $repo rev-parse $b).Trim()
    $mb  = (git -C $repo merge-base origin/integration $tip).Trim()
    git -C $tmp checkout --force --detach $tip
    node "$repo\scripts\check-process-traces.mjs" --root $tmp --range "$mb..$tip" --list
}
git -C $repo worktree remove --force $tmp; git -C $repo worktree prune
```

`--list` 只要求读数、不判红（退出 0），所以整轮不会因为某条枝带痕而中断。

## 口径：主列用 `merge-base..<枝>`，不要用 `origin/integration..<枝>`

`--range a..b` 的语义是**从 `a` 到 `b` 的 diff 里新增的行**。用两点 `origin/integration..<枝>` 时，一条
**落后** integration 的枝会把 integration 自己**删掉**的行读成"新增"：

```
$ git diff origin/integration lane/stale-rows -- test/plans/feat/transforms/compositions.plan.toml
-known_fail_owner = "(nested-b)"
+known_fail_owner = "lane-grad-form"
```

integration 侧已把四行 `lane-grad-form` 换成 `(nested-b)`；老枝的树里还是旧值，于是两点方向成了 "+新增"，
**18 条落后枝各报 4 处假阳性**（同一批四条 `known_fail_owner`）。换成三点口径（`<merge-base>..<tip>`）后这
18 条全是零。

⇒ 规矩：**问"这条枝自己要合进来什么"就用 `merge-base..<tip>`；两点只用来回答"这棵树和 integration 现在差
什么"，而那个问题永远包含"integration 变过什么"**——两个数不是升与降，是两个问题。

## 2026-11-29 夜间这一轮的读数

`lane/*` 共 45 条，其中 26 条有未合提交；按自身提交口径，5 条带痕，21 条零痕。

| 枝 | 笔数 | 痕迹数 | `文件:行` | 谁擦 |
|---|---|---|---|---|
| `lane/canonical-walk-termination` | 1 | 1 | `scripts/collect-out.js:402`（注释里引了提交 hash） | 该枝作者 |
| `lane/jit-compile` | 6 | 1 | `test/plans/feat/opt/jit_compile.plan.toml:5`（`desc` 里写步骤号与带日期的计划页路径） | 该枝作者 |
| `lane/knownfail-vmap-call` | 1 | 3 | `test/plans/feat/transforms/compositions.plan.toml:33`、`:34`、`:38`（日期叙述、提交 hash、`known_fail_owner` 里写枝名） | 该枝作者 |
| `lane/rename-resnapshot` | 1 | 6 | `test/cases/modules/rename/identity.mjs:11`、`:17`、`:18`；`test/plans/feat/modules/rename_identity.plan.toml:20`、`:21`、`:22`（提交 hash、日期、带日期的问题页与行号） | 该枝作者 |
| `lane/ssa-path` | 8 | 1 | `src/compile/src/gir/ssa_lowering.h:30`（`Corrected <date>.`） | 该枝作者 |

零痕（可直接合）：`lane/cc-forward-backward`、`lane/diagnostic-recipe`、`lane/editview-block-b`、
`lane/fact-value-not-data`、`lane/gate-without-a-wait`、`lane/gauge-entry-value`、`lane/hooks-exec-bit`、
`lane/inline-splice-order-edge`、`lane/inliner-copy-inherits-waits`、`lane/json-arg-diagnostic`、
`lane/memory-exhausted-says-reserved`、`lane/onnx-run-squashed`、`lane/oper-no-record`、
`lane/plan-launch-own-root`、`lane/prl-step3`、`lane/process-trace-field-domain`、`lane/run-is-a-pass`、
`lane/scheduler-pass-diagnostic`、`lane/stale-rows`、`lane/stdlib-example-reduce-int`、`lane/tail-let-position`。

## 擦痕时容易踩的四个坑

1. **`known_fail_owner` 不能擦成占位词**：`test/tools/run-tests.mjs` 的 `OWNER_PLACEHOLDERS` 会拒绝
   `unassigned`、`tbd`、`nobody`、`待定` 这些；合法的中性写法是**说明谁负责的那件事**，例如
   `"the \`pullback\` pass's rule for a call of a function value (\`stdlib/autodiff/pullback.cpp\`)"`，
   既不带枝名、也不带日期和页码。
2. **只改注释与描述文本**，别动断言与判定含义；改完再跑一次 `--list` 证明零痕。
3. **提交后再验**：`--range` 读的是范围内**提交的树**，工作区里改完还没提交时，检查器仍在旧内容上报红。
## 2026-12-08：一夜两次"枝没错、注释触发钩子"

同一晚两条枝被同一条钩子挡住，**内容都没问题**，只是新加的注释里写了沿革：

| 枝 | 被点 | 原文 | 处置 |
|---|---|---|---|
| `lane/release-0-3-0-build-tree-per-slot-rebased` | `internal/tools/camel-remote-args.test.ps1:392`、`camel-remote.ps1:5347` | 两句 `used to be`（"It used to be exported beside the…" / "It used to be echoed once, here,"） | 改成现在时、**amend 同一笔**，sha `167392c078` → `6544f1b8c3` |
| `lane/prl-each-no-fallback` | `test/cases/para/core/unordered_foreach_timing.cml:8` | `The repetition used to be a call of unordered_foreach; each is the same promise` | 车主改成现在时、amend，合并位重取 |

**两条的代价都不是"改代码"，是"一次排队往返"**——而 `merge-batch` 对这两种情形的报法是同一个 `skipped`，**读起来像"内容有问题"**。

**口径（写给车道，也写给合并位）**：
1. **车道**：注释写**现在是什么**，不写**以前是什么**；交回前跑一次
   `node scripts/check-process-traces.mjs --root . --range <merge-base>..HEAD`，要 `no trace in the lines added`，
   再跑 `check-process-traces-commits.mjs` 要 `0 with traces`。
2. **合并位**：看到 `skipped`、原因是 `its added lines carry process traces`，**默认判"车主改注释"，不判"内容有问题"**；
   **不许绕过钩子、也不许替人改写内容**——一句话把 `文件:行` 原文交给车主。
3. **一句更一般的**：**"沿革叙述"是最容易被写进注释、也最容易被自己忽略的一类痕迹**——它读起来像在解释代码，
   实际上在记录"谁在什么时候改了什么"。


## "既有红逐字同文"不是判"没有新增"的证据（12-11 00:20，`D-1207-754`）

`S2a`（局部资源端口离开图）落尖的那批，用它自己的话说是"两条既有红逐字同文"⇒ 判无新增。而实情是：那两条（`mm.writings/rules.from_functions`、`runtime.block_body/a_body_read_from_the_source_file_is_named_by_its_form`）**在这批落地前是绿的**，落地后转红；**因为卡表里有卡**，晋级工具按 `known_by_card` 不计 `new_reds` ⇒ **回归在账面上变成了"已知红"**。

```
逐点读数（三趟同答，同命令同 -Jobs，不是 flaky）：
  5f6d8ff58a (180 尖)        PASS / PASS
  668d2aa0d2 (只带 768)      PASS / PASS
  1bb4ffde6c (S2a 合并后)    FAIL / FAIL     ← S2a 合并提交 f28ce2f5073c
```

**口径（合并位）**：一批落尖前，凡要写"既有红逐字同文"，**先核那条在上一趟晋级记录里是不是红的**——
不是红 ⇒ 这是**新转红**，即使有卡也要报，并按"回归"处理（派回它自己的车道向前修）。
判据命令：拿上一趟的 `record.json`（或红表 TSV）逐名比，不凭"我记得它是红的"。

**口径（晋级工具，归决策者，`D-1207-754`）**：记录里加 `comparison.turned_red_with_card`
（上一趟不红、这次红、有卡的逐条带卡号），输出在 `new_reds` 旁多报一句；**只记录、不挡发布、不改 `new_reds` 含义**。
理由一句话：**有卡只说明有人认领，不说明它不是新的。**

## 判"有没有别的批在飞"：`--seat` 必须落在合并位的树上（12-11 实测）

按 `merge-batch\.mjs --seat` 数进程会**多算**：`test/tools/merge-batch.test.mjs` 的夹具自己会起一条
`node …\scripts\merge-batch.mjs --seat D:\Temp\merge-batch-<随机>\added-noise-mixed\seat --lane lane/mixed --build "…stub-build.mjs"`
——**临时座位在 `D:\Temp`、构建是桩、不写 `integration`**，看起来与真批一模一样。

**口径**：`--seat` 的值落在池里的合并位树（`D:\Projects\Camel-wt\merge-seat-*`、`D:\Projects\Camel-wt\merge*`）才算真批；
**`D:\Temp\…` 一律当夹具**。另：一条 `pwsh`/`runner.js` 包着带 `merge-batch` 字样的检查命令也不算批——**看 `--seat`，不看命令行里出现过的词**。
## 改宿主运行链路的批：推之前那趟最小运行怎么做（12-11 实测，第一次真做）

改了 `internal/tools/camel-remote.ps1`、`internal/tools/host*`、`scripts/host-*` 的批，**编不编译都看不出它会不会把每一趟运行弄坏**，所以要在这批推之前、在合并树上真跑一次**不带计划**的最小运行。`merge-batch` 内部没有推前打断点（见纪律四十），做法是**在座位自己的树上合一下、跑、再复位**：

```powershell
# 座位树里
git fetch origin '+refs/heads/fsh-dev:refs/remotes/origin/fsh-dev'
git merge --no-ff 11a5da5b14            # rc=0、然后 porcelain 0
pwsh -NoProfile -File internal/tools/camel-remote.ps1 -Path <座位树> -Build release -Kind merge `
  -RunCamel "test/cases/modules/graph_pass/typed_target.cml"
git reset --hard <原尖>                  # 不留临时合并提交
```

**三条判据**（缺一条就不推这一批）：
1. **正常收尾**：`state=read`、`TREE_STATE=clean`（after-build 与 after-plan 两行）、`RUN_EXIT=0`；
2. **改动的读数真出现**：这一步验的是"宿主侧新印的那一行"——当晚是 `HOST_NAME=tangshan88`，**由宿主自己打、工作站按 `^HOST_NAME=(\S+)$` 读到**；
3. **真退出码取自取回目录的 `run.exit`，不是 `rc`**（`-RunCamel` 的 `rc` 是工具自己的编码，用例 `exit 1` 时它可能仍是 0）。

**两个坑**：`-RunCamel` 与 `-Plan` 互斥；**`-RunCamel` 的第一个词必须是树里真实存在的路径**——给一个不存在的文件时它 1.1 s 就退（`-RunCamel: this tree has no file '…'; nothing was pushed or transferred`、`rc=2`），**没推、没白等**，但也什么都没验。

**这条只证 `camel-remote` 这一半**：像 `readings.host` 那样进**晋级记录**的字段，只有下一次晋级才看得见，**两半分开报**，别用"最小运行绿了"代替"晋级那半边也验过"。
## 晋级会拒"用旧工具判新树"：编排树必须停在被量的那个提交上（12-11 第一次真遇上）

`promote.mjs start` 有一道我们没预料到的守卫，原文：

```text
promote: the orchestrating tree (…\merge-seat-2) is not at the measured commit 814096a73d5f
  for the files that decide the verdict; these differ: scripts/promote.mjs, scripts/lib/fetched.mjs.
PROMOTE_REFUSAL {"exit":2,"reason":"verdict-tools-differ","files":[…],"measured":"814096a73d5f…"}
```

当晚的情形：座位树仍停在上一趟晋级的尖（`f754680e0a`），而这一批刚落进来的提交恰好在改**判据工具本身**（`scripts/promote.mjs`、`scripts/lib/fetched.mjs`）。工具里的注释就是它的理由：`// The tool that judges must be the one the measured commit carries.`

**口径**：① 这道拒绝是**对的**——用旧工具读新树，量出来的字段（当晚是 `readings.host`）是旧代码的结果，**"证明"不了新代码**；② 处置是把编排树 `git checkout --detach <被量的尖>`，**不是**去改工具或绕过；③ **拒绝发生在建 job 之前** ⇒ 不算重跑，也不必记成一次浪费（这个区分要在回报里写明）；④ 顺着这条可以核"换了工具之后工具真在树上"：`git grep -c HOST_NAME <尖> -- internal/tools/camel-remote.ps1`（当晚 **3** 处）。

## 收枝时比对“读数所在提交”与“枝头”（D-1225-7 一，12-25）

- 合并位收枝前：**核这份读数是在哪个提交上取的，与枝头比**；**两者之间动过 `src/` 就退回补读**，不看改动大小（哪怕只加一行）。读数所在提交自己报（交回里点名），没有就退回问。
- **只换底**（换底前后 `range-diff` 逐字相同）照旧认前后差，可以代替重读。
- 事故来由：C-566 重进枝的读数 `20261224_215131_41208_jn1l`（21:51，在 `78b1197c85` 上）早于给它带来 jvp 崩溃的那笔 `57a0a5e245`（22:01，`transforms: bind every result value to its closure program's module table`）；1224-27 按旧读数收了含那笔的枝头 → 晋级 348 两条新崩溃。