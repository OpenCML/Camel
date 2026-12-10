# 内部协作

本目录是决策者与施工方之间的全部协作记录，公开发布时整体删除。`docs/` 只放公开文档。设计结论写在设计原则（`docs/design-principles.cn.md`）与设计稿（`docs/design/`）里，不只留在本目录。

## 两种东西，两个地方

即时的东西走通道：派工、接手、回执、催办、车道在不在跑。它们几分钟就过时，放进要靠合并才能同步的文件，只会慢、会漏、会过时。要长期留下的东西进仓库：待办清单、计划、问题页上的推理、报告。

| 位置 | 谁写 | 内容 |
|---|---|---|
| 决策者通道（`tools/camel-oversight/`） | 双方 | 派工与回执、协调者的主动消息、插件的提醒、车道与会话的实时状态；日志在协调者机器上 |
| `backlog.md` | 协调者 | 手上的全部工作，一条一行 |
| `questions/` | 施工方提问，决策者答 | 一题一页；`questions/README.md` 是待答表（脚本生成） |
| `plans/` | 决策者 | 施工计划 |
| `work/` | 双方 | 事项：每件一个目录（`item.toml` 现状、`history.md` 只追加）；规格见 `work/README.md`，用 `node scripts/work.mjs` 查看（分支状态现算）、`new` 立项 |
| `reports/` | 施工方 | 读数与报告 |
| `reviews/` | — | 历次裁定与审查（只读；`questions-2026-10-29.md` 是封存的旧长页） |
| `archive/` | — | 只读：旧批次任务书、m2–m5 笔记、旧的待做清单、标准库笔记等 |
| `tools/` | — | 内部脚本与 DSH 插件（`camel-oversight/` 是协作引擎：通道、提醒、界面） |
| `collab/` | 双方 | 协作技能：`SKILL.md` 是共同的协议，`decision-maker.md`、`coordinator.md` 各是一方的操作说明，`rules.md` 是插件每小时复读的铁律；`reading-discipline.md` 是读数的七条纪律（2026-11-29 七次读数出错的原文、判据与命令，派活/回执可直接引用编号）；`dead-tree-criteria.md` is the four independent readings and three process criteria that decide whether a working tree's run records are dead and can be cleared (check it before clearing, list the skipped items); `pre-merge-trace-scan.md` 是合并前的痕迹表（`lane/*` 逐条跑 `check-process-traces` 的读数与复现命令，以及两点 diff 为何会假阳性，排批前先跑一遍）；两边的运行环境都链接到这个目录 |

## 流转

1. **派工**：决策者经通道发一条，编号 `D-日期-序号`，消息自成一体（做什么、完成标志）；细节长的写进 `plans/`，消息里给路径。
2. **接手**：协调者当轮用 `oversight_ack` 回执 `taken`，并在 `backlog.md` 以同一编号加一行；不做就回 `declined` 写理由；做完回 `done` 写合入的提交。
3. **自己发现的活**（红基线、闸门欠账、`known_fail`、搁置的分支、问题页答复带出的跟进）以 `C-日期-序号` 进 `backlog.md`。
4. **车道**：开车道就是派子代理。车道在跑与否由通道实时读出（协调者会话的活子代理），不手写表；每条车道的读数（改了什么、测试数字）写进它的合并提交说明。
5. **提问**：写好 `questions/` 的一页后，用 `oversight_tell` 告诉决策者页名；决策者当轮答在页上，原则与语义类转负责人。
6. **主动找决策者**：卡住、出现他必须马上看到的读数、某个结果会改变他接下来派什么，用 `oversight_tell`。
7. 完成的 backlog 条目写上提交哈希，保留一周后删除；历史以 git 为准。

通道不通时（协调者没认领、决策者那边离线），派工由决策者存着待发，通了再发；不另开第二条路。

## 格式

`backlog.md`：`| 编号 | 来源 | 内容（一句话 + 指向） | 车道 | 状态 | 更新时间 | 完成提交 |`，状态只有 `待做`、`在做`、`卡住（原因）`、`完成`。

决策者每次检查读：通道上的车道在跑数（目标 6–8 条）与未回执的派工、backlog 里卡住和停滞（`在做` 超过两小时没更新）的条目。

## 留存

`internal/` 只放指针，不放原件：一件事情的完整内容在提交历史与归档仓库里，这里留的是指向它的那一行。本目录自己的五条规矩：

| 内容 | 留多久 | 为什么 |
|---|---|---|
| 按日期写的报告（`reports/`） | 14 天 | 报告是给人当轮看的；过期的那一份只在提交历史里有价值 |
| 晋级记录 | 最近 3 次 | 上一份是下一批的比对对象，再往前的比对对象已经过时 |
| 完成的待办行（`backlog.md`） | 7 天 | 一周之内还要能对着提交核查；之后历史在 git 里 |
| 读数原件（日志、`summary.json`、计时表） | 不进本目录 | 直接进 Camel-Archive，本目录只放指向它的指针 |
| 事项的工作清单（`work/<事项>/`） | 按"当前计划还引不引用它"判，不按它在不在 `work/` 下判 | 一件事情的经过在 `history.md` 与提交历史里；清单只在还被当前计划引用时有用，不再被引用时它就是一份按日期写的东西 |
| 已完成或作废的事项（`work/<事项>/`） | 满 14 天整目录退役：`item.toml`、`history.md` 与目录内其余文件一并退 | 一件事情的经过在提交历史里，目录留着只是第二次写下同一件事；退役前把 `history.md` 里仍被引用的读数改指提交 |

这六条是上限而不是目标：能更早就更早。删之前按 `collab/dead-tree-criteria.md` 的四条读数判断有没有人还要用，判断过的与跳过的都写进那一次清理的报告里。

`internal/` 的规模只有两个数——文件数与行数，由 `scripts/guards.mjs` 的 `check-internal-files` 与 `check-internal-lines` 读，数字写在 `scripts/guards-baseline.json` 里（该文件的 `_caps` 标明这两个数是**上限**，其余是基线）。它们是**固定上限**，不是随读数走的基线：读数在限内就过，过了限要降的是树——按 `collab/dead-tree-criteria.md` 的留存规则清理——不是把数字改上去；`--update-baseline` 不写这两个数，合并批也不动它。**先撞到的是文件数**：243 / 300 对 79 698 / 85 000，文件余量 19%，行余量 7%。

**清理前的完整内容在提交 `62f5bf4b22`（本地标签 `archive/pre-0.3.0-cleanup`）**
