> 本页并入旧页 `2026-12-06-retention-cleanup.md`（旧名保留，供检索）。

**原文页与行数**：`README.md`（57 行，其中正文 56 行） + `reports/2026-12-06-retention-cleanup.md`（45 行，其中正文 44 行） = 102 行；本页 111 行 = 各旧页正文照搬 100 行 + 结构 11 行（页头、标题、行数对照、每节的节标题与导语、空行）。

# 内部协作


本目录是决策者与施工方之间的全部协作记录，公开发布时整体删除。`docs/` 只放公开文档。设计结论写在设计原则（`docs/design-principles.cn.md`）与设计稿（`docs/design/`）里，不只留在本目录。

## 两种东西，两个地方

即时的东西走通道：派工、接手、回执、催办、车道在不在跑。它们几分钟就过时，放进要靠合并才能同步的文件，只会慢、会漏、会过时。要长期留下的东西进仓库：待办清单、计划、问题页上的推理、报告。

| 位置 | 谁写 | 内容 |
|---|---|---|
| 决策者通道（`tools/camel-oversight/`） | 双方 | 派工与回执、协调者的主动消息、插件的提醒、车道与会话的实时状态；日志在协调者机器上 |
| `questions/` | 施工方提问，决策者答 | 一题一页（目录里现在只有 `collection-slot-presence.md` 一页；生成待答表的 README 已不在树上） |
| `plans/` | 决策者 | 施工计划 |
| `work/lines/` | 双方 | 线与卡：每条线一个目录（`line.toml` 目标与常驻状态、`cards.toml` 卡、`history.md` 只追加）；规格见 `work/README.md`，用 `node scripts/lines.mjs` 查看；旧的 `work/<事项>/` 目录只读保留，按留存规则退役 |
| `reports/` | 施工方 | 读数与报告 |
| `archive/` | — | 只读：旧批次任务书、m2–m5 笔记、旧的待做清单、标准库笔记等（`reviews/` 这层已不在树上，历次裁定与审查的旧长页并在这里） |
| `tools/` | — | 内部脚本与 DSH 插件（`camel-oversight/` 是协作引擎：通道、提醒、界面） |
| `collab/` | 双方 | 协作技能：`SKILL.md` 是共同的协议，`decision-maker.md`、`coordinator.md` 各是一方的操作说明，`rules.md` 是插件每小时复读的铁律；`reading-discipline.md` 是读数的七条纪律（2026-11-29 七次读数出错的原文、判据与命令，派活/回执可直接引用编号）；`dead-tree-criteria.md` is the four independent readings and three process criteria that decide whether a working tree's run records are dead and can be cleared (check it before clearing, list the skipped items); `pre-merge-trace-scan.md` 是合并前的痕迹表（`lane/*` 逐条跑 `check-process-traces` 的读数与复现命令，以及两点 diff 为何会假阳性，排批前先跑一遍）；两边的运行环境都链接到这个目录 |

## 流转

1. **派工**：决策者经通道发一条，编号 `D-日期-序号`，消息自成一体（做什么、完成标志）；细节长的写进 `plans/`，消息里给路径。
2. **接手**：协调者当轮用 `oversight_ack` 回执 `taken`，并把这条派工记进卡（或线）；不做就回 `declined` 写理由；做完回 `done` 写合入的提交。
3. **自己发现的活**（红基线、闸门欠账、`known_fail`、搁置的分支、问题页答复带出的跟进）以 `C-日期-序号` 落成卡（`tools` 线或所属线，`node scripts/lines.mjs add`）。
4. **车道**：开车道就是派子代理。车道在跑与否由通道实时读出（协调者会话的活子代理），不手写表；每条车道的读数（改了什么、测试数字）写进它的合并提交说明。
5. **提问**：写好 `questions/` 的一页后，用 `oversight_tell` 告诉决策者页名；决策者当轮答在页上，原则与语义类转负责人。
6. **主动找决策者**：卡住、出现他必须马上看到的读数、某个结果会改变他接下来派什么，用 `oversight_tell`。
7. 关掉的卡由协调者用 `lines.mjs close <卡> --commit <提交> --result "<结果>"` 移出打开卡表，结论与读数留在线的 `history.md`；历史以 git 为准。

通道不通时（协调者没认领、决策者那边离线），派工由决策者存着待发，通了再发；不另开第二条路。

## 格式

线与卡：每条线一个目录，`line.toml` 写目标与常驻座位数，`cards.toml` 每张卡写 `id`、`do`（做什么）、`done`（怎样算完成）与可选的 `after`/`kind`/`seats`；过程与读数写进 `history.md`。写法与状态口径由 `work/README.md` 规定，`node scripts/lines.mjs check` 校验。

决策者每次检查读：通道上的车道在跑数（目标 6–8 条）与未回执的派工、线上停着与没人接的卡（30 分钟没人接、3 小时交回没提交、24 小时结果没下来）。

## 留存

`internal/` 只放指针，不放原件：一件事情的完整内容在提交历史与归档仓库里，这里留的是指向它的那一行。本目录自己的五条规矩：

| 内容 | 留多久 | 为什么 |
|---|---|---|
| 按日期写的报告（`reports/`） | 14 天 | 报告是给人当轮看的；过期的那一份只在提交历史里有价值 |
| 晋级红表的认领卡表（`reports/<日期>-promotion-reds-cards.tsv`） | 只留当日一份；往日份先拷进 `Camel-Archive/internal/reports/` 再删 | 往日只作证据；每份上百行，天天累加撞行帽 |
| 晋级记录 | 最近 2 次 | 当前这一次 + 前一次：前一次要撑到当前记录落 integration，树上才始终有比较基线；更早的由工具在新记录落 integration 的同一批里删掉（git 历史与 record 枝里都还在）。旧规则「最近 3 次」见下方 12-06 节，留作历史 |
| 关掉的卡（`work/lines/<线>/cards.toml`） | 关掉即移出打开卡表 | 结论与读数在线的 `history.md` 与提交里；卡的编号不再复用 |
| 读数原件（日志、`summary.json`、计时表） | 不进本目录 | 直接进 Camel-Archive，本目录只放指向它的指针 |
| 事项的工作清单（`work/<事项>/`） | 按"当前计划还引不引用它"判，不按它在不在 `work/` 下判 | 一件事情的经过在 `history.md` 与提交历史里；清单只在还被当前计划引用时有用，不再被引用时它就是一份按日期写的东西 |
| 已完成或作废的事项（`work/<事项>/`） | 满 14 天整目录退役：`item.toml`、`history.md` 与目录内其余文件一并退 | 一件事情的经过在提交历史里，目录留着只是第二次写下同一件事；退役前把 `history.md` 里仍被引用的读数改指提交 |

这六条是上限而不是目标：能更早就更早。删之前按 `collab/references/dead-and-live-trees.md` 的四条读数判断有没有人还要用，判断过的与跳过的都写进那一次清理的报告里。

**归档的判据是远端**：一份东西算归档，是它**提交并推到归档仓库的远端**（`git ls-remote` 能在归档仓库的 `main` 上读到那份提交）；只拷进工作目录不算归档，要在推上之后再删 `internal/` 里的原件。

`internal/` 的规模只有两个数——文件数与行数，由 `scripts/guards.mjs` 的 `check-internal-files` 与 `check-internal-lines` 读，数字写在 `scripts/guards-baseline.json` 里（该文件的 `_caps` 标明这两个数是**上限**，其余是基线）。它们是**固定上限**，不是随读数走的基线：读数在限内就过，过了限要降的是树——按 `collab/references/dead-and-live-trees.md` 的留存规则清理——不是把数字改上去；`--update-baseline` 不写这两个数，合并批也不动它。**先撞到的是文件数**：243 / 300 对 79 698 / 85 000，文件余量 19%，行余量 7%。

**清理前的完整内容在提交 `62f5bf4b22`（本地标签 `archive/pre-0.3.0-cleanup`）**

## 2026-12-06 internal 留存清理：晋级记录只留最近三次 —— 旧页 `reports/2026-12-06-retention-cleanup.md`（45 行，下文原文照搬）
留存规则的一次执行记录：退役了哪些、引用改指到哪一笔提交。


依据是 `internal/README.md`「留存」表的第二行——**晋级记录 ｜ 最近 3 次 ｜ 上一份是下一批的比对对象，再往前的比对对象已经过时**——与同一页那句"过了限要降的是树……不是把数字改上去"。删之前按 `internal/collab/dead-tree-criteria.md` ①–④ 逐条读了一遍（读数见下节）；判断过的与跳过的都记在这里。

## 一、判据读数（读于 2026-12-06T01:07+08:00）

**① 最后一次写**：看每个文件最后一次提交的时间（`git log -1 --format='%ci' -- <文件>`），逐行写在下表"最后写"列。132/133 停在 12-04，134 停在 12-05 17:36；135 起的三次都在 12-05 晚上以后。

**② 运行面板**：`oversight_readings()` 当场取（时点 01:07），`panel.running` 五条——`effects-kept-enum`（livev-holders，starting）、`transforms-skeleton`（resource-param-identity，fail）、`cw2`（moved-entries-case，starting）、`tree`（camel-sha-a029641972da，starting）、`arrangeable`（prl-element-grain，building）——**没有一条是晋级**；`panel.testQueue.holder` 为空。

**③ 宿主/本机进程**：此刻本机有一个 `promote.mjs` 在跑：`pid 48176`，`promote.mjs run --job 20261205-165948-a0296419 --state-dir D:\Temp\camel-gate-state`（00:59:49 起，`phase: measure`）。它的 `job.json` 写着 `config.repo = D:\Projects\Camel-wt\merge-seat-2`、`paths.tree = D:\Temp\camel-gate-state\promotion\tree`——**它读的不是这几个报告文件**：晋级只取 reports 引用上编号最大的那一次（`scripts/promote.mjs:926` `const n = highest(tables)`），当前最大是 137，132/133/134 不在它的读入集合里。这一条如实记下，不当"没人用"糊过去。

**④ 不动名单**：135/136/137 三次**全部**（含三份 `-durations.tsv`）——`D-1205-093` 写明 `D-045` 的超时界脚本要读最近三次的逐例时间，删 durations 等于删它的输入；`2026-12-05-daily-all-6189227241*`（按日期写的报告，14 天未到）；`README.md`；以及代码、计划、用例一律未动。

## 二、逐文件判定（`internal/reports/`，18 个文件全过一遍）

| 文件 | 行数 | 最后写 | 判定 | 理由 |
|---|---|---|---|---|
| `2026-12-04-promotion-132-reds.tsv` | 25 | 2026-12-04 20:40 | 删 | 不是最近三次，也不是下一次晋级的比对对象（下一次比 137）；内容在提交 `f3ba26e3e9` |
| `2026-12-04-promotion-132.record.json` | 509 | 2026-12-04 20:40 | 删 | 同上（同一提交） |
| `2026-12-04-promotion-133-reds.tsv` | 25 | 2026-12-04 22:40 | 删 | 同上；内容在提交 `a5982c6c5f` |
| `2026-12-04-promotion-133.record.json` | 509 | 2026-12-04 22:40 | 删 | 同上（同一提交） |
| `2026-12-05-promotion-134-durations.tsv` | 7928 | 2026-12-05 17:36 | 删 | 134 比最近三次旧；durations 只留最近三次（`D-045` 读 135/136/137 三份），内容在提交 `231af7cdeb` |
| `2026-12-05-promotion-134-reds.tsv` | 52 | 2026-12-05 17:36 | 删 | 同上（同一提交） |
| `2026-12-05-promotion-134.record.json` | 1003 | 2026-12-05 17:36 | 删 | 同上（同一提交） |
| `2026-12-05-promotion-135-durations.tsv` | 7928 | 2026-12-05 19:43 | 留 | 最近三次之一；`D-045` 的逐例时间输入，一个不能少 |
| `2026-12-05-promotion-135-reds.tsv` | 53 | 2026-12-05 19:43 | 留 | 同上 |
| `2026-12-05-promotion-135.record.json` | 623 | 2026-12-05 19:43 | 留 | 同上 |
| `2026-12-05-promotion-136-durations.tsv` | 7928 | 2026-12-05 21:43 | 留 | 最近三次之一；`D-045` 的逐例时间输入，一个不能少 |
| `2026-12-05-promotion-136-reds.tsv` | 54 | 2026-12-05 21:43 | 留 | 同上 |
| `2026-12-05-promotion-136.record.json` | 795 | 2026-12-05 21:43 | 留 | 同上 |
| `2026-12-06-promotion-137-durations.tsv` | 5358 | 2026-12-06 00:45 | 留 | 最新一次，下一次晋级的比对对象；`D-045` 的逐例时间输入 |
| `2026-12-06-promotion-137-reds.tsv` | 33 | 2026-12-06 00:45 | 留 | 同上 |
| `2026-12-06-promotion-137.record.json` | 684 | 2026-12-06 00:45 | 留 | 同上 |
| `2026-12-05-daily-all-6189227241-reds.tsv` | 158 | 2026-12-05 18:04 | 留 | 按日期写的报告，14 天留存未到（今天 12-06） |
| `2026-12-05-daily-all-6189227241.record.json` | 287 | 2026-12-05 18:04 | 留 | 同上 |
| `README.md` | 18 | 2026-12-05 18:54 | 留 | 目录自己的说明，不是按日期写的东西 |

## 三、数

删 **7 个文件、10051 行**；`internal/` 从 **88144 行 / 251 文件** 降到 **78093 行 / 244 文件**；**本报告页自身 45 行计入后为 78138 行 / 245 文件**（cap 85000，余量 6862 行；文件 cap 300，余量 55）。

## 四、此后不再靠人记

决策者已授权把"**发布时删掉第四旧的那次晋级记录**"写进 `promote.mjs`（`D-1205-093`、`D-1205-094`）⇒ 此后由晋级工具在发布时执行同样规则，**这次是最后一次手工清**。`-durations.tsv` 也一并只留三次：它是留给超时界脚本的逐例时间，不是给人看的报告。


## 2026-12-13 internal 留存清理：待办完成行与两份已结卡的页
按「留存」表六条执行一次，判据读法同上一节。今天 12-13，14 天线是 11-29，7 天线是 12-06。

- **退役**：
  - `backlog.md` 中状态为完成、更新时间 2026-12-06 或更早的行，112 行（含被折成多行的行）；开放行与读不出状态的行全留，行格式未动。状态词按 `scripts/backlog-open-rows.mjs` 的方法从右往左找，内容里带 `|` 的、更新时间不是日期的行一概留下。
  - `work/release-0-3-0/env-ledger.cn.md`（台账已在 `test/tools/check-env-switches.mjs` 的 `LEDGER`，计划页标"已落尖"）与 `work/release-0-3-0/promotion-cpu-margin.cn.md`（读数页，所属卡 `D-1207-375` 已结）。两页只有 `backlog.md` 各一处引用，已改指 `2bb58ee050:internal/work/release-0-3-0/env-ledger.cn.md` 与 `e8205fa346:internal/work/release-0-3-0/promotion-cpu-margin.cn.md`。
- **跳过**：
  - 晋级记录：只有 227/228/229 三次，没有第四旧的；`*-promotion-reds-cards.tsv` 三份由 `scripts/lib/known-reds.mjs`、`scripts/lib/promotion-cards.mjs`、`scripts/promote.mjs` 读最新一份，旧两份未满 14 天。
  - `reports/` 其余：最旧 12-07，未满 14 天。
  - 事项目录：完成或作废的最晚也是 11-30（`commit-check`、`var-paths`），差一天满 14 天；其余完成的事项更晚。`release-0-3-0` 与 `graph-editing-design` 不动。
  - `work/release-0-3-0/` 里没有计划页引用的 `v1-assert-table`、`axis-position-readings`、`resource-footprint-divergences`、`repetition-gaps`：12-09 至 12-11 才写，对应工作在办，跳过；`work/tools/cpu-budget-retirement.md`：`cpu_budget_ms` 仍有引用，批未收完。
- **数**：`internal/` 从 297 文件 / 82 721 行降到 295 文件 / 82 226 行（含本节；cap 300 / 85 000）；引用检查 `check-doc-links.mjs --citations` 无断。

## 2026-12-14 internal 留存清理：过程页、计划不点名的工作页、归档的读数原件与十件已结事项
按「留存」表六条执行一次，判据读法同前两节。今天 12-14，14 天线是 11-30，7 天线是 12-07。表的六条是上限，「能更早就更早」：已结事项的正文都在提交历史里，目录留着只是第二次写下同一件事。

- **退役（33 个文件、2998 行）**：
  - **过程页（4）**：`work/release-0-3-0/handoffs/` 的 `attr-decorator-b`、`execution-order-repetition-piece`、`push-gate-phases`、`s2-compiler-service`——交接页是一次性的，树里没有一处引用；完整内容在各笔提交里。
  - **计划不点名的工作页（7）**：`work/release-0-3-0/` 的 `axis-position-readings`、`core`、`handoff-tuple-stream-space`、`repetition-gaps`、`resource-footprint-divergences`、`streams-s2`、`v1-assert-table`——`internal/plans/` 四份与 `backlog.md` 都没有点名，本事项之外也没有引用；这些页的结论落在 `docs/design/release/` 与提交历史。
  - **读数原件（2）**：`reports/2026-12-11-daily-all-74a096d3e7.record.json`、`reports/2026-12-11-slow-reds-cc063fc8f8.tsv`——按第四条「读数原件不进本目录」，正文进归档仓库 `D:\Projects\Camel-Archive`（同路径），本目录不留原件。
  - **已结事项整目录（10 个事项、18 个文件）**：`slot-encoding`（搁置，最后一条记录 11-30，满 14 天）、`caret-tangent-traces`、`core-operator-protocol`、`design-audit`、`exception-table-names`、`loop-program-versions`、`resource-param-identity`、`slow-cases`、`tiles-layout-grad-source`、`vjp-loop-escape-split`（后八个 `stage` 为完成，正文都已在尖上）。`ssa` 只在 `backlog.md` 一行里被顺口提过，结案读数已在 `history.md` 与提交里，一并退役；`item.toml` 的枝清单与 `history.md` 的读数改指提交历史。
- **跳过**：
  - `reports/` 其余 21 个：最老 12-07，14 天未到；`2026-12-11-slow-reds-0a9dd1143c.tsv`（backlog 里 20 行按族点名）与 `2026-12-11-daily-all-74a096d3e7-reds.tsv`（2 行点名）还有活读者；`2026-12-14-promotion-237/238/239-*` 恰是最新三次晋级记录，`*-promotion-reds-cards.tsv` 三份由 `scripts/promote.mjs` 与 `known-reds.mjs` 读最新一份。
  - 计划或 `backlog.md` 点名的 14 个工作页（`audit`、`libcamel-split-design`、`prl-single-path-spec`、`streams-core-spec`、`value-repr`、`value-update-draft`、`weeks`、`language-features`、`sessions-design`、`try-exit-behavior`、`resources-rebuild-spec`、`resources-reorg`、`design`、`handoff` 之外的 `core` 同批已删）：仍被当前计划引用，删了会留下悬空指向。
  - `work/release-0-3-0/resources-revision.cn.md`：被 `docs/design-principles-log.cn.md` 引用；要退役得先改 `docs/` 的指向，不在本轮的授权路径里。
  - `work/release-0-3-0/release-note-draft.cn.md`：发布稿原件，发布前还要用。
  - `work/graph-editing-design/designs/`（7 页）：事项 `待负责人审`，这些是评审材料，评审完再退。
  - `questions/` 六页：12-08 与 12-12 才写，14 天未到。
  - `var-param-alias`、`try-exit-boundary`、`prl-element-grain` 三个已结事项：分别被 `work/release-0-3-0/history.md`（两处）与 `plans/2026-12-04.cn.md` 点名，先退役会把指向留空；等引用改指提交后再退。
  - `tools/` 99 个文件：脚本与 DSH 插件源码，不是记录。
- **数**：`internal/` 从 290 文件 / 81 421 行降到 257 文件 / 78 423 行（含本节；cap 300 / 85 000）；归档到 `D:\Projects\Camel-Archive` 的 33 个文件逐个核过字节数与行数一致后再删树里的那一份。

## 2026-12-17 internal 留存清理：五份旧报告（为 fsh-dev 工具批让出文件与行数上限）

按「留存」表执行：按日期写的报告 14 天，六条是上限不是目标、能更早就更早。今天 12-17，14 天线 12-03。本次不是到期清理，是**批 63C+165+167+fsh-dev 被 guard ratchet 停住**（`check-internal-files 303/300（+3）`、`check-internal-lines 85045/85000（+45）`；基 `4b6b6b7439` 已 301 文件——22:00 文档批新加报点页 1 文件；fsh-dev `25c9d7afac` 再加 `internal/tools/camel-tool-version.ps1`、`.test.ps1` 与 `camel-remote.ps1` 改动共 +175 行）之后，按判据清出余量，不抬上限。

**判据读数（2026-12-17 22:15）**：
- ① 最后写：五份分别停在 12-07 16:49、12-10 12:12、12-11 12:45、12-12 10:57、12-12 09:26（`git log -1 --format='%ci'`）。
- ② 引用：`git grep` 在 `internal/`、`docs/`（除 `reports/` 自身与其索引）无命中——没有计划、backlog、work 或 collab 页点名。
- ③ 运行面板：此刻 7 条车道在跑（161/94/172/170-171/173/3b/57a），没有哪条车道或哪份在写读数的输入指向这五份。
- ④ 不动名单：22:00 报点页与 12-15/12-17 其余报点页；`reports/README.md`；`*-promotion-reds-cards.tsv`；269/270/271 三次晋级记录（恰为最近三次，272 未发）；被 backlog 或 work 点名的 `2026-12-08-array-reduction-counts-replacement.cn.md`、`2026-12-10-extract-cost-reach-repro.md`、`2026-12-12-loop-value-shapes.cn.md`、`2026-12-11-daily-all-74a096d3e7-reds.tsv`、`2026-12-11-slow-reds-0a9dd1143c.tsv`、`task87/`；`questions/` 六页（最晚 12-12，14 天未到）；`work/` 全部事项目录；`tools/` 源码。

**逐个判定（删 5 个文件、534 行）**：

| 文件 | 行 | 最后写 | 判定 | 内容所在 |
|---|---|---|---|---|
| `2026-12-07-libcamel-pass-kernels.cn.md` | 244 | 12-07 16:49 | 删（无引用，10 天前） | 提交历史 |
| `2026-12-10-nocostmodel-extract-runs-the-graph.cn.md` | 97 | 12-10 12:12 | 删（无引用） | 提交历史 |
| `2026-12-11-github-ssh-handshake.md` | 50 | 12-11 12:45 | 删（无引用） | 提交历史 |
| `2026-12-12-all-backends-supplement.cn.md` | 51 | 12-12 10:57 | 删（无引用） | 提交历史 |
| `2026-12-12-morning-coordinator.cn.md` | 92 | 12-12 09:26 | 删（无引用；报点页只当轮看） | 提交历史 |

**数**：`internal/` 从 301 文件 / 84869 行（本页写前）降到 296 文件 / 84335 行（含本节）；`internal/reports/README.md` 索引由 `scripts/reports-index.mjs` 重生成。清完等 `fsh-dev` 的 +2 文件 / +175 行进批 → 预计 298 文件 / 84510 行左右（cap 300 / 85000，文件余 2）。

## 2026-12-18 internal 留存清理：三份无引用报告 + 两份读数原件（为成本模型页让出文件上限）

按「留存」表执行：按日期写的报告 14 天，六条是上限不是目标、能更早就更早。本次不是到期清理，是 `check-internal-files` 在 `f32c171f7c` 已是 301/300（超 1）——成本模型页 `internal/work/release-0-3-0/cost-model.cn.md` 随 fsh-dev 合入文档批（f32c 之后每批的守卫都会停在 cap 上；cap 是固定上限、不许抬）。今天 12-18，14 天线 12-04，7 天线 12-11。

**判据读数（12-18 16:05）**：全树检索（除 reports 自身与索引）四份报告 0 命中（`2026-12-16-evening-coordinator`、`2026-12-16-load-readings-baseline`、`2026-12-17-value-repr-root-cause`、`2026-12-16-daily-all-bd548983a8`）；两份 daily-all 是读数原件（TSV 表 + record.json），按第四条进 `D:\Projects\Camel-Archive\internal\reports`（同路径，字节与 SHA256 已核）。

| 文件 | 行 | 判定 | 内容所在 |
|---|---|---|---|
| `2026-12-16-daily-all-bd548983a8-reds.tsv` | 297 | 归档（读数原件） | Camel-Archive |
| `2026-12-16-daily-all-bd548983a8.record.json` | 110 | 归档（读数原件） | Camel-Archive |
| `2026-12-16-evening-coordinator.cn.md` | 143 | 删（无引用；报点页只当轮看） | 提交历史 |
| `2026-12-16-load-readings-baseline.cn.md` | 94 | 删（无引用） | 提交历史 |
| `2026-12-17-value-repr-root-cause.cn.md` | 92 | 删（无引用） | 提交历史 |

**数**：`internal/` 从 301 文件 / 84639 行（本节写前）降到 296 文件 / 约 84000 行（含本节）；`internal/reports/README.md` 由 `scripts/reports-index.mjs` 重生成。

## 2026-12-20 internal 留存清理：四份 12-18 报点页（为 294 的记录落点让出行数）

按「留存」表执行：报点页只当轮看，无引用、内容在提交历史里；六条是上限不是目标、能更早就更早。今天 12-20，本次不是到期清理，是 294 的 record 合并被 `check-internal-lines` 停住（合并树 85140/85000，超 140；文件 300/300 恰在帽上）——`promote.mjs publish` 的 record 落点被 pre-push 拒 5 次，`develop` 与 `promotion/294` 已发、record 留在 `record/promotion-294-cf0d2869f956`。

**判据读数（12-20 02:20）**：四份在 `internal/`（除 reports 自身与索引）、`docs/`、`backlog.md` 均无命中（`git grep` 逐个 0 命中）；不动名单：12-19 两份报点页与被 history 点名的 12-18 afternoon/early 两份、`reports/README.md`、`*-promotion-reds-cards.tsv`、最近三次晋级记录（292、293 与将落的 294）。

| 文件 | 行 | 判定 | 内容所在 |
|---|---|---|---|
| `2026-12-18-morning-coordinator.cn.md` | 74 | 删（无引用；报点页只当轮看） | 提交历史 |
| `2026-12-18-forenoon-coordinator.cn.md` | 58 | 删（无引用；报点页只当轮看） | 提交历史 |
| `2026-12-18-midday-coordinator.cn.md` | 78 | 删（无引用；报点页只当轮看） | 提交历史 |
| `2026-12-18-evening-coordinator.cn.md` | 83 | 删（无引用；报点页只当轮看） | 提交历史 |

**数**：`internal/` 从 300 文件 / 85002 行（含 12-20 02:10 文档笔的 +5 行）降到 296 文件 / 约 84710 行（含本节）；`internal/reports/README.md` 索引由 `scripts/reports-index.mjs` 重生成；`check-doc-links` 无断。清完待 294 的 record 合并（+143 行、文件净 0）→ 预计 296 文件 / 约 84850 行（cap 300 / 85000）。

## 2026-12-20 internal 留存清理（二）：晋级记录只留最新一次（决策者 D-1220-11）

「留存」表改一行：**晋级记录 ｜ 最近 1 次 ｜ 下一次晋级只对最新一份比；新记录落 integration 的同一个文档批里删掉上一份**（卡表仍按天留最新一份；`-durations.tsv` 按 12-09 起规则只在 record 枝）。旧规则「最近 3 次」的说明在上方 12-06 节，留作历史。

- **删**（本笔，随 294 落定）：`2026-12-19-promotion-292-reds.tsv`（207 行）、`2026-12-19-promotion-292.record.json`（715 行）、`2026-12-19-promotion-293-reds.tsv`（195 行）、`2026-12-19-promotion-293.record.json`（728 行）——只有 294 是下一次晋级的比对对象（`2026-12-20-promotion-294-reds.tsv` 在树）；292/293 的正文在 git 历史（`03b2bed3c9` 删 292/293 的原笔在 fsh-dev，未整笔合）。
- **291 不在这里删**：record 落点 `2eca0a5adb` 已把 291 两文件改名为 294 两文件；fsh-dev 的 `03b2bed3c9` 在改名之前删了 291+292，与落点成 rename/delete 冲突，**不整笔合**；它的设计页两笔（`d4fc9e136e`、`2609b0de59`）由本笔落（291 已随改名不在树）。
- **不再靠清报点页腾地方**：本页上一节（四份 12-18 报点页）是当日的权宜；新规则下记录落点本身就让出 1845 行。
- **数**：`internal/` 从 296 文件 / 84801 行降到 292 文件 / 约 82970 行（含本节；cap 300 / 85000）；`reports/README.md` 索引重生成；`check-doc-links` 无断。

## 2026-12-20 internal 留存清理（三）：为 FE-2 计划页搬进仓库让位

决策者 D-1220-97 要求把 FE-2 的计划页从 `D:\Temp` 搬进仓库 `internal/work/release-0-3-0/plans/`。本批搬 6 份（②、②-1、S3、S3-4、S4 复核、④ = 2107 行 / 6 文件）；`fe2-s4-zero-build-summary.md`（206 行）与 `fe2-s4-d4-draft.md`（51 行）是工作稿，仍留 `D:\Temp`，等下次让位再搬。加完 302 文件 / 86341 行，过帽 300 / 85000；按「留存」表清（均先复制到 `D:\Projects\Camel-Archive` 同路径、SHA256 核对一致后删）：

| 文件 | 行 | 判定 | 内容所在 |
|---|---|---|---|
| `reports/2026-12-15-promotion-reds-cards.tsv`、`reports/2026-12-17-promotion-reds-cards.tsv`、`reports/2026-12-19-promotion-reds-cards.tsv` | 444 | 删（卡表按天留最新一份，只留 12-20；12-20（二）节同规则） | `Camel-Archive/internal/reports/` + 提交历史 |
| `reports/2026-12-18-afternoon-coordinator.cn.md`、`reports/2026-12-18-early-coordinator.cn.md`、`reports/2026-12-19-coordinator.cn.md`、`reports/2026-12-19-early-coordinator.cn.md` | 254 | 删（报点页只当轮看；12-20 12-18 四份先例） | 提交历史 |
| `plans/2026-12-04.cn.md` | 397 | 删（按日期写的计划页，16 天前；内容由 `release-0-3-0-plan.cn.md` 接替） | `Camel-Archive/internal/plans/` + 提交历史 |
| `work/release-0-3-0/on-place-construction-list.cn.md`（C-1210-964 施工清单） | 267 | 删（不再被当前计划引用的工作页；全树只在 history 一处点名） | `Camel-Archive/internal/work/release-0-3-0/` + 提交历史 |
| `work/release-0-3-0/cost-model.cn.md` | 88 | **误删（D-1220-98 订正）：页首写着「负责人已审定」，是规格、不该归档**；内容已由决策者移入 `docs/design/release/internals/cost-model.cn.md`（fsh-dev `b8cb0e6f45`，引用改符号、过引用检查）；归档件留在 `Camel-Archive` 同路径 | `docs/design/release/internals/cost-model.cn.md` + 提交历史 |

**数**：`internal/` 从 296 文件 / 84234 行 → 292 文件 / 约 84840 行（含 6 份计划页与本节；cap 300 / 85000）；`internal/reports/README.md` 索引重生成；`check-doc-links` 无断。余 8 文件 / 约 160 行的余量；S4 两份工作稿仍在 `D:\Temp`，下次让位再搬。

**判据补（D-1220-98）**：清理前先看页首——写「已审定 / 定稿」的是规格，**不进归档**；要么并进 `docs/design/`，要么留。S4 两份工作稿（summary/d4-draft）留在 D:\Temp，帽不抬。
## 2026-12-21 internal 留存清理：退役已结事项 `try-exit-boundary`（为 impl-debts 交接页让出文件上限）
本次不是到期清理：`check-internal-files` 301/300——02b6f55b83 已 300（文件帽），docs 批新增 `work/release-0-3-0/impl-debts.cn.md` +1。按「留存」表清：六条是上限不是目标、能更早就更早；今天 12-21，14 天线 12-07。判据（12-21 19:16）：① 最后写 12-11（`history.md` 956 B、`item.toml` 141 B），状态「完成」；② 引用：`git grep` 除 `internal/README.md` 自身历史节（12-14 节）外 0 命中，backlog / plans / docs / release 事项 history 均无点名；③ 面板此刻无引用它的车道（已结、无在跑枝）；④ 不动名单：`release-0-3-0` 事项、`reports/`、`*-promotion-reds-cards.tsv`、归档仓库、其余已结事项。**退役**：`work/try-exit-boundary/`（2 文件）——内容先复制到 `D:\Projects\Camel-Archive\internal\work\try-exit-boundary\`（SHA256 逐个核对一致）后删树里目录。**数**：`internal/` 从 301 文件 / 82647 行（本页写前）降到 299 文件 / 约 82630 行（含本节）；cap 300 / 85000。本批新增的 `impl-debts.cn.md` 已在 299 之内。

## 2026-12-27 internal 留存清理：一份无引用报点页（为今日红卡表让出文件上限）

文件帽已到 301/300：`internal/reports/2026-12-27-promotion-reds-cards.tsv`（367 新崩 limit.raised.option 归 C-1216-940）是新加的 1 个文件。按留存表清一份无引用页：`reports/2026-12-25-coordinator.cn.md`（最后写 12-25，全树除 `reports/README.md` 索引外 0 命中，内容在提交历史）。`reports-index` 重生成；清完 `internal/` 回到 300 文件以内。晋级 367 的 4 条新红（consistency.limits/limit.raised.option.nvm/.fvm/.jit/.prl）归 C-1216-940；新崩是 911 的 `RuntimeFault::errorLocation_` 增大栈帧（4000 帧、--native-stack-guard off），nvm SIGSEGV，另三后端只 exit_code 差异。
## 2026-12-29 internal 留存清理：一份无引用的读数原件（为 12-29 红卡表让出文件上限）

文件帽已到 300/300（integration 尖 300）：`internal/reports/2026-12-29-promotion-reds-cards.tsv`（384 的三条新红 `modules.autodiff_library_reverse` / `autodiff.grad_after_inline.{fvm,jit,nvm}` 归 C-1216-1118）是新加的 1 个文件 → 301。按留存表清一份无引用的读数原件：`reports/2026-12-27-daily-all-8826c7d331.record.json`（全树只有它自己与 README 索引提过这行；被引用的是 `-reds.tsv`，那份留着）。原件原样进归档目录 `D:\Projects\Camel-Archive\internal\reports\`（同路径），本目录删那一份（内容在提交历史）。另 docs 枝上两份 12-28 的 record 原件（`2026-12-28-promotion-378.record.json`、`-379.record.json`，integration 里本来就没有）同路径移走，免得再被 `git add -A` 带回来。清完 `internal/` 回到 300 文件；`reports/README.md` 只索引 `.cn.md` 页，json 不在索引内，不用重生成。


## 2026-12-29 internal 留存清理（三）：晋级 394 记录落点，退役 391 旧记录与两份旧报告页

晋级 394（钉 `13f8359e9f`，`new red` 不发布）的 reds 与 record 随本批入 `internal/reports/`。按「留存」表「晋级记录 最近 2 次」，更早的 391 两份同批删（`2026-12-29-promotion-391-reds.tsv` 39 行、`2026-12-29-promotion-391.record.json` 665 行；内容在提交历史与 record 枝 `record/promotion-391-338e4d5b3739`）。为让出 394 record 的 980 行，另退两份无活读者的按日期报告（内容在提交历史）：`2026-12-24-coordinator.cn.md`（107 行，报点页只当轮看，全树只 release history 与索引点名）、`2026-12-25-duplicate-concepts.cn.md`（173 行，全树只 architecture history 与索引点名）。

**数**：`internal/` 从 298 文件 / 85825 行（含 394 两文件与两处 history 追加）降到 294 文件 / 84845 行（含本节；cap 300 / 85000）；`internal/reports/README.md` 索引由 `scripts/reports-index.mjs` 重生成；`check-doc-links` 无断。
## 2026-12-31 internal 留存清理：九条线的 history 归档到 Camel-Archive（为 daily-all 与晋级记录让出行数）

行帽实测：`internal/` 85007/85000（含本批待落的缓存项与批十三记录；integration 尖 84989/85000，只余 11 行）——daily-all 的 12-31 记录+红表（1432 行，旧对 12-30 的 363 行同批替掉）与 431 记录都落不下。按「留存」与守卫判词（已结线的 history 全文归档到归档仓库、树里留指针；`internal/work/lines/function-value`、`test-tidy` 先例），把九条线的 `history.md` 里 2026-12-30 前的条目**正文**复制到 `D:\Projects\Camel-Archive\internal\work\lines\<线>\history.md`（每份 sha256 写在各自指针行里），树里只留一行指针 + 归档部分各 `关卡`/`不做` 标题行（`lines` 由它们识别已关的卡；删了标题行 `lines check` 会报 `after` 指向不存在的卡）+ 12-30 起的条目。九条：defects、release、red-tests、refcount-default、frontend-dedup、tools、module-cache、language、architecture；`prl`（327 行，无 12-30 条目）与其余小文件未动。`lines.mjs report` 前后逐行相同（交回/没人做计数不变），`lines check` exit 0（12 线 66 open 723 closed）。没动的：`internal/reports/` 全部（12-31 待落、旧 12-30 对）、`cards.toml`、被 history 或现行页引用的旧报告与旧工作页。

**数**：`internal/` 从 85007 行降到 77224 行（含本节与五张新卡）；cap 300 文件 / 85000 行。