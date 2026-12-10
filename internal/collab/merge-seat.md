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
- **批量 6–8 条**：不同区、都带了读数的枝一批合。每批顺带合 `fsh-dev` 的尖（它只含文档与 `internal/`）。只动文档、测试、`internal/`、工具的枝不编整树。
- **零待合内容不合**：`git merge-tree` 出的树与尖逐字节相同，或 `git merge-base --is-ancestor <车> <基>` 退出 0，就是内容已在尖上。`尖 vs 枝` 的差量若是"合进来会删文件"，是同一内容已由别的提交合入，同样作废，并记一行是谁带进去的（`git log --oneline <尖> -- <路径>`）。这种枝存档后删：`git tag archive/<日期>-<车道> <tip>`（本地）→ 树干净、无锁、无活会话后 `git worktree remove`（不带 `--force`）→ `pwsh -NoProfile -File internal/tools/camel-remote-cleanup.ps1 -Branch <枝>`，先看清单再加 `-Apply`。

### 收件条件

缺了退回车道补，不先合了再补：

- **读数**：车道点名跑过它改动涉及的用例，交回里写明跑了哪些、对哪张红表、新增几条，带 `[provenance]`；改了声明的带 `registry` 检查（`stdlib-declarations --check` 一类）。没有读数的枝不进批。
- **改过 `.cml` 的**，带自己新增、改动用例的 AST 记录（见第 3 节）。
- **改到内存与生命周期的**（facts、gc、草稿与图的接手、槽位表），带"同一程序连跑多次"的读数：同一程序、同一组选项连跑几十次，基、车道每一笔、车道尖各一行崩溃次数，附崩溃原文与规模阈值。在工作站跑，不上构建机；单次全绿不算。
- **只动 `docs/**` 的枝**逐页问"在描述当前行为吗"（开关、环境变量、参数语义、诊断措辞、默认值、生成物形状）：是，它描述的代码必须同一批或更早已在尖上（拿页面点名的符号到尖上 `git grep`），否则退回等那车；设计页与 `internal/` 的记录直接合。
- **动量具的枝**（`test/tools/**`、`scripts/**`、`internal/tools/**`、钩子）：看它是"加一条专用规则"还是"放宽全局匹配器"，后者测得更少，不合，报协调者。

## 2. 怎么合、怎么构建

- **起批前（三样并列）**：`git fetch https://github.com/OpenCML/Camel.git '+refs/heads/*:refs/remotes/origin/*' --prune`（本机到 GitHub 的 SSH 不通，走 HTTPS）；座位树干净，`HEAD` 必须正是本批的基，不是就拒绝并复位——上次中断可能留下已提交未推的合并，不要把它当"车已在尖上"；**宿主读数**：`df` 按槽的构建目录照做（盘快满时构建会以别人的名义失败），`load` 决定这批排不排得上（满槽负载远高于核数时，批会以"编得很慢"或"超时"的形状失败，不会以"编不过"的形状出现，但两者的日志都长得像）。
- **`exit 1` 的构建失败先别信**：先在日志里找 `ending what this run started and did not collect:` 与 `-Cancel` 的记录——**我们自己收掉的 run 也叫 `exit 1`**，而前缀二分只会把它读成"带这条枝编不过"，于是 `merged: []`、`skipped[].reason` 写 `the build fails with it`、树复位到基，看起来像那条枝坏了。凡是 `-Cancel` 之后收到的 `skipped[].reason` 里有 `the build fails with it`，先按**单枝批**重跑那一枝再判，不要拿它当"编不过"的证据。
- **一条命令**：

  ```
  node scripts/merge-batch.mjs --seat <座位树> --no-fetch --base origin/integration --lanes <lanes.json> --push
  ```

  `lanes.json` 是 `[{"branch": "lane/x", "commit": "<40 位 sha>"}]`；命令行写法是 `--lane <枝>@<40 位 sha>`，短 sha 解析不出来。
- **两批流水**：批 N 推送前，批 N+1 用 `--stack-on <批 N 的尖> --stack-from <批 N 的座位树>` 叠在它上面合、编；N 落了 N+1 紧跟着推，N 没落则退出 6、什么都不推。
- **工具替你做的**：在尖上逐条合成合并提交（第一父是尖）；文本冲突的车跳过、退回车道换底；只在 `scripts/generated-files.json` 所列生成物里冲突时取 integration 侧继续，批尾在合并树上重生成一笔；会把尖上较新的文件改回旧版的车跳过并列出 `would revert:`（要合须人判后加 `--allow-revert`）；带过程痕迹的车、只改生成物或记录页的提交跳过；车道新增的文件在合并结果里丢了就停；整批一次增量编译（默认 profile 配置，`--build-config release` 切回）；编不过按前缀二分，拿掉第一个编不过的车，其后的在最后一个好前缀上重合再编；推送时远端新到的若只是页面、记录与生成物，就合进来重检后推（每次最多两回）。
- **退出码**：0 完成（看汇总里的 `skipped`）；2 工具没做成（参数、座位脏、git 失败、构建无判词、座位树没有钩子）；3 推送被拒——新到的提交碰了构建、用例或量具，从新尖整批重来；4 座位树被另一趟运行占着；6 叠在下面的那批没落；7 尖本身编不过（先修尖，不拿掉任何车）；8 已落 integration，但构建机的镜像没跟上。
- 合完再看一眼 `git diff --stat <基>..<批尖>`：文件集合应等于各车交回的并集。

## 3. 改过 `.cml` 的车：AST 记录

- `test/plans/feat/parse/golden/ast_hashes.txt` 覆盖仓库里每个 `.cml`，不缩窄。它是车道的交付物（不在 `generated-files.json` 里），合并位不替录；缺了的车到晋级的读层上就是新红，所以收件时就退回补。
- 要不要重录看"这次会不会改变编译器读到的 AST"：增删或改 `src/**/*.cml`、`test/cases/**`、`docs/tutorial/examples/**`（只改注释也算）；改名字或类型的身份、名字解析、打印的提交，连一字未改的文件也会动。
- 车道的做法是"只读 → `-UpdateAstHashes` → 只读"，交回贴三行：

  ```
  ast hashes: <N> file(s) checked, 0 stale
  [camel-remote] ast-hashes exit 0
  [provenance] tip <录制的那个 sha> (clean)
  ```

  判词读 `summary.json` 里 `checks[]` 中 `ast-hashes` 那条的 `status`/`exit`，不看整趟退出码。数字随尖变，不抄上一轮的。
- 四个词：`mismatch` 文件在、记录的 hash 不是现在的（查是内容变了还是记录旧了）；`missing` 记录里没有这一行，`recorded -` 就是它（新语料，直接 `-UpdateAstHashes` 加）；`gone` 文件没了、记录还剩一行（弄清为什么没了，确该删才 `-AstDrop`）；`stale` 是三者之和。

## 4. 门禁与守卫

- **推送钩子**（`scripts/hooks/pre-push`）在 integration 上查：不强推；无冲突标记；每次到达都是合并（第一父链上每一笔都是合并）；改了构建读的路径（`scripts/common.js` 的 `BUILD_INFO_ROOTS`、`BUILD_INFO_ROOT_FILES`）就要有 `camel-remote` 留下的构建记录（`<git common dir>/camel-built/<sha>`）；过程痕迹；`item.toml` 格式；`owner-rules.md` 的改动带 `Owner-Rule-Change`；`develop` 只收晋级的发布。本地 `npm run build` 不写构建记录；纯文档合并不要求记录。被拒时读它点名的原因补那一样（多半是对座位跑一次不带计划的 `camel-remote.ps1 -Path <座位树> -Kind merge`），不重推、不绕过；误拒停下报决策者。
- **守卫棘轮**（`merge-batch` 自己做，`scripts/lib/guards-ratchet.mjs`）：推之前在要推的树上跑 `node scripts/guards.mjs`，与本批开跑时尖上的数比；哪条比尖上多、或读不出来，这批就红（退出 2），一笔不推，点名守卫与带上它的车。尖上原有的超额是旧债，归造成它的车道还。整批把某条守卫降下来时，同批把基线改低；基线只降不升，要升就单独立项、决策者批。`internal/` 的文件数与行数是 `_caps` 固定上限：超限要降的是树，不是数。
- **存储种类 switch 的守卫** `scripts/check-node-kind-switch.mjs` 不进每批的门；**每日代码审查时取全树读数**（`guard-count` + 逐行 + 与 `home-ownership.json#knownOutside` 的差），写进当天的审查页。棘轮只减不增。

## 5. 推送与核对

- **推成功只认两样**：`MERGE_BATCH_RESULT` 里 `"pushed":true`，和 `git ls-remote origin refs/heads/integration` 回读到的就是这批的尖。本地有合并提交、脚本打了"已推"、`exit 0` 都不算。报给协调者的是回读的 sha 与构建记录在不在。
- **谁先推**：另一个合并位、协调者的文档批、决策者的 `dm/` 枝都可能要推。推之前在通道说一句（起点 sha、预计多久），已开编的一方先推。带发布的晋级在跑时不推 integration。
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
- **何时发布**：崩溃（signal）清零才发布；红只要认领了就可以带着发。认领只认卡表 `internal/reports/<日期>-promotion-reds-cards.tsv`（`plan`、`entry`、`item` 三列，tab 分隔），晋级工具与插件都只读它；没人认领的红由协调者开卡，开卡后可以带着发。改名的用例由车道在交回里点名；上一次读数有、这一次没有的用例，晋级的记录与日志逐名列出，不挡记录与发布。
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
