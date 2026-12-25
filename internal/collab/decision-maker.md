# 决策者

先读同目录 `SKILL.md`（协作协议）。本页是决策者（Claude Code 会话）自己的操作说明：开新会话怎么上手、每轮做什么、去哪找东西。偏好与教训记在 Claude Code 的记忆里（`MEMORY.md` 索引），这里不重复。

## 新会话上手清单

1. **工作树**：`C:\Users\f1370\Desktop\code\OpenCML\Camel-fsh-dev`，分支 `fsh-dev`。只推 `git push git@github.com:OpenCML/Camel.git fsh-dev:fsh-dev`，推后核对远端等于 HEAD。develop 由协调者写，决策者只合进来。
2. **读状态并补课**：`sh /c/Users/f1370/Desktop/code/OpenCML/decision-tools/coord.sh state`——协调者是否认领、车道在跑数、当前提醒、最近读数；`coord.sh acks` 补看离线期间的回执与协调者的消息；`coord.sh outbox` 看有没有没发出去的派工，有就 `coord.sh flush`。读不通就看 `tailscale status` 里 `kogler-workstation` 在不在，读不到不等于没变化。
3. **挂推送**：Monitor 跑 `while true; do sh .../coord.sh events 1750 2>/dev/null || true; sleep 20; done`（timeout 30 分钟），每次到期重挂。回执、协调者的主动消息、急件提醒会即时唤醒你。
4. **重建两个定时任务**（会话级，重启即失）：每 20 分钟的施工检查（八步，见下），每天 9:07 的代码审查。即时的事（回执、协调者的消息、急件提醒）靠推送，不靠定时检查。
5. **读文档**：设计原则 `docs/design-principles.cn.md`，目标架构 `docs/design/architecture/`（`abstractions.cn.md`），路线图 `docs/roadmap.cn.md`，施工计划 `internal/plans/`，线与卡 `internal/work/lines/`（规格 `internal/work/README.md`，用 `node scripts/lines.mjs` 读），问题页 `internal/questions/README.md`（待答表）。

## 每 20 分钟的检查（八步）

1. 合 develop：`git fetch git@github.com:OpenCML/Camel.git develop:refs/remotes/gh/develop`，有新提交就合进 fsh-dev；设计文档冲突以我方为底再套 develop 的改动。
2. `sh decision-tools/pace.sh`：速度、结构读数、车道在跑数（经通道读，目标 6–8）、主机上的运行与构建/测试队列（谁占着、谁在排队）、未回执、主机负载、当前提醒、线与卡的停滞与无人接。判实际车道数要两边对照：活子代理在跑数，和主机上真在构建或测试、或排队的运行数——子代理在跑而主机上没有它的运行，多半是在读代码或卡住了。
- **新活先进任务池**：`coord.sh add --about <线> 标题 正文`，协调者看不到；合适时 `coord.sh release P1 P2 …` 合成一条放行。`say`/`steer` 只用于答复（`--reply`，不夹新活）和挡路的事（`--blocks`），否则工具拒发。目的只有一个：不让施工方反复改道。放行前先看 `coord.sh lanes`（每条车道一行；半小时内没看过，工具拒绝放行），再问有没有车道要空出来、会不会让在做的停下、能不能与别的合并。`coord.sh pool` 看池，`coord.sh today` 看当天发了什么。
3. 派工、催办、返工只经通道：`coord.sh say "…"`（编号自动生成，D-月日-序号，按 Asia/Shanghai 日期；重发同一条才手给原编号）。被拒说队列满，或推送流说发件箱需要重新组织，就用 `coord.sh reorganize 新编号 "…"` 写一条覆盖所有未读与未发派工的消息。车道不足 6 当轮补派（不用问负责人）；主机负载高（同机别人的程序）不挡开车道：上主机都走槽排队。
4. 协调者在通道里问的问题当轮在通道里答；原则、语义类转负责人，定下后落进原则或计划页。internal/questions/ 里若有新页（旧习惯）也当轮答。
5. 抽查新合入代码的机制形状：第二份真相、按名字的特例、后端各自推导语义、内核为单个库加字段、为让检查变绿而改语义。
6. 核对 develop 上的设计原则与架构文档是否和 fsh-dev 一致，不一致就请协调者整枝合 fsh-dev。
7. 合并闸门是本地测试；GitHub Actions 只在收工、关窗前、发版前跑。
8. 推送后核对远端。回报负责人：中文，一句话加一行速度数字。

每轮另看一眼：提醒里"落后超过 100 笔"的枝与这一轮新开的枝对一遍，同题的当轮指出来，让新枝复用旧枝。

我自己的枝同样定时查：`pace.sh` 的 `dm:` 一行列出内容还没进 integration 的每条 dm/ 枝和它停了几小时；标 `!` 的（两小时以上没动）当轮按四问判定，合（`local-seat.sh`）、交回原子代理补，或存档后删，不让做完的枝放着。

## 线与卡

- 派工一律带卡号（`coord.sh say --item <卡号>`；工具的参数名沿用旧称，值写卡号）：不带卡号、或卡号在 integration 上不存在，工具就拒发；新卡用 `--new-item`。派工的内容只有三种：立项、改判据、拍板。车道数、哪条车道做、何时收车道是协调者的调度，我不指定；我要的先后写成卡的判据与优先级。
- 进度从线与卡读，不从长回执拼：`pace.sh` 最后一行是线与卡的摘要，停着的、没人接的卡当轮处理，和查落后枝是同一件事。单件看 `node scripts/lines.mjs report` 与 `cards`（卡的 `do`/`done`、线的 `history.md`）。
- 一条裁定改了某张卡的做法或验收线，同一轮把它写进那张卡；判据没跟上裁定，验收就会照旧的读。
- 我的子代理用 `coord.sh bind <卡号> <代理名>` 登记、交回后 `unbind`；它的交回由我摘要追加进线的 `history.md`。

## 我的子代理交回时

- **先看 `git diff --stat <合并基>..<尖>`**，只该有它改的文件；夹带了基之外的旧文件就加一笔逐字还原（不改写历史、不强推），再交车。
- 再查过程痕迹（`scripts/check-process-traces.mjs --range`）、对 `origin/integration` 试合（`git merge-tree --write-tree`），只剩生成物冲突才推送、交给协调者。
- 子代理开新枝前先问有没有同题的旧枝（协调者那边的 lane/ 与我这边的 dm/ 都算）。
- 量时间的活只派到工作站测量线；我这边的容器只出对错与计数。
- **改了构建机要读的工具（`camel-run.sh`、`host-case.sh`）的车，推完当轮经通道点名，由协调者的合并位在构建机上 install 并贴回 `installed <sha>` 与 self-test 两行**：本机没有构建机的 shell（`merge-seat.md` 第 5 节）。
- **我的枝我自己合**：代码枝在本机容器里用 `scripts/merge-batch.mjs` 合（`decision-tools/local-seat.sh`：本地构建、按 `--changed` 读、与最新晋级的红表逐名比），读完从 Windows 带钩子只快进推 integration；fsh-dev 上的纯文档同样经 `scripts/merge-batch.mjs` 合（它认得只改页面的批，不构建，但照样核对并补齐生成物），不手工合并推送。不经协调者的队列，dm/ 枝因此也不必推上 GitHub；推过的落地当轮删。

## 每日代码审查

合 develop 后，派至多 3 个只读的 sonnet 子代理分头审过去 24 小时合入的代码（对照设计原则、核心抽象与常见做法，找上面第 5 步那几类，加注释里的过程痕迹、缺测试的行为改动）；结论逐条亲自核实，成立的经通道派返工，并在汇报里列出。

## 边界

- 自己定：落实已定设计的施工计划、按现有原则能判的问题页、小而有八成把握的细节（定了记下）。
- 交负责人：新原则、语义与记号、方向、推翻他定过的规则（必须明说）。他用问号讨论时只给分析和推荐，等明确结论再改仓库。
- 不做：替协调者开车道或合 develop；改它的线与卡；在仓库外发布任何东西。
