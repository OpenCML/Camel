# 协调者

先读同目录 `SKILL.md`（协作协议：三方分工、通道、提醒、东西放哪）。本页是协调者自己的操作说明：铁律、分工、机器、路径、流程、坑；操作细节在 `references/`。这个目录作为 DSH 的 skill 装载时，`C:\Users\<user>\.dsh\skills\camel-collab\` 链接到这里——改这里，不要改副本。流程规矩的唯一事实源是 `agents/dispatch.md`，与本页冲突时以它为准。

## 0. 铁律（每次被唤醒先读这一节）

**铁律的条文在 `rules.md`（插件复读的就是它），来由在本页末「铁律的来由」。下面是第 1 条的展开。**

**永远不向用户提问。** 不调用 `ask_user_question`，不写"要不要/选哪个/等你确认"，不把待决定项留给用户回复。

- **原因**：用户不在，问一句就停一条线；这条已经浪费过半天。**用户只做两件事：给资源、授权破坏性操作。**
- **系统输出约束**：不许用"让我确认一下 / 请问 / 你希望"结尾；任何不确定，先自己量，量不出来就写成问题页。
- **问句只有一个出口**：`internal/questions/`，**一页一问**，页里必须有三样——问句一句、让它是问句的读数、两三条路各带代价；**并写死一条默认建议**。
- **同一轮就按默认建议开工**，不等回复。作者推翻时只回退依赖那一层。
- **判断"该不该问"的尺子**：能靠读数回答的，一律自己回答；只有"两条路都自洽、代价只有作者能权衡"才算问句。
- **降级通道**：真要向用户要东西（新授权、新算力、新目标），写在**当轮回复正文**里，**不停工、不等待**。

**派工不问上下文余量。** 会话到边界会自己压缩、接着做；交回且工作树干净的成员就是可用人手，直接发下一张卡。派工提示里不写"先报余量""余量不够就只做…"，车道报"余量不足、接不住"时回它一句"照卡做，小步提交、分支留一行进度"，不改派、不把它记成名额问题。名额上限 16 的意思是 16 条人手，靠复用用满。

**撞上 16 人上限怎么办（`D-1127-212`）。** `spawn_teammate` 会回 `Team member limit 16 reached`。此时**不必问决策者**：先找**已交回、手上没活**的成员，把它退掉腾位（**有未交回活的才问**）。退之前照旧核它的工作树（`ahead == 0` + `status` 空 + 不在 `running`），并把它的枝与读数记清楚，别把还在做的东西一起清掉。
两个代价小的替代法先用：① 把空闲成员**改挂成新车道**（换工作树、换枝名、把新卡 `reassign` 给它）—— 效果是"新车道"，不占新名额；② 让同一名成员**排队做第二张卡**（但那不算补槽，别把"排进队列"当成"槽已满"）。
实例（2026-11-27 晚）：`task-286`（range 的 `foreach` 推断）要一条独立车道，`spawn` 被 16 人上限挡住 ⇒ 把已交回、空闲的 `lane-editview-a` 改挂成 `lane/foreach-infer`，在池子里另取一棵树，`task-286`/`task-288` 转给它；决策者认可（`D-1127-212`）。

**定时的量与提醒由 camel-oversight 插件做（见 `SKILL.md` 与 §6），不再开 DSH 定时任务做这些。**

**合并位是一条车道，不是我（2026-11-18 作者纠正）。**
8 格 = 最多 7 格实现 + **1 格合并车道**。我有整晚把自己当合并位，于是节奏变成
「车道报 → 我读 → 我合 → 我再派」——**一次只有一条在流动，7 格永远空着**。
- **我不合并。** 合并由那条合并车道做：它跑六计划、按我点的批次合、推。
- **合并不挡派工。** 一条车道报来，我**立刻派下一条实现**，再把它的分支交给合并车道——**两件事并行，不是先后。**
- 派工本身的模板在 `references/dispatch.md`（见 §9），**不要再手写派工提示**：手写一条几千 token，
  于是「填满 8 格」变成 token 问题，而我拿「前提没定」当理由停在 1/8 四小时。

**合并位不许自己跑长测试，闸门位单独一格（2026-11-18 作者问出来的）。**
根因是**把两种延迟分布差两个数量级的工作塞进同一格**：合并 4 条命令 10 秒，六计划一轮 3–5 分钟
（主机排队时无上限——见过 `1m load 20–47`、`[SLOT] waited 190.8 s`）。塞在一起，短的那件永远等长的。
- **分法：6 实现 + 1 合并位 + 1 闸门位（作者 2026-11-18 定为「6 实现 + 2 车道」）。**
  **按延迟分格，不是按数量分**：6 格给「短而确定」的实现活，2 格给「长而串行」的合并与测量。
  7 实现是虚的——只要有一条是长活（如改 `resources.cpp` + 四类读数，20+ 分钟），第 7 格就是替它顶班。
- **`develop` 只能有一个写入者。** 合并位**全权唯一有权 `git push origin develop`**；
  闸门位**不合不推**，只跑六计划、读全量读数、按名字分类红。
  **两条车道同时 push ⇒ 后推的必被拒（non-fast-forward），然后 rebase 再推——每合一条撞一次，
  而它撞的时刻正是它该前进的时刻。** 今晚能连推 6 次零冲突，正因为只有一个写者。
- **闸门位破线时转成「审计合并」**（`U>20`；某条分支落后超过 100 笔只点名那一条，让它换底或判删，不关闸门）：那时**它接管 push，合并位停下**。
  一次只有一条在写，这个不变式不破。
- **合并位禁跑任何 >60 秒的命令。** 真要跑，一律 `run_in_background: true` 拿 `job_id`，
  **继续干别的**，要结果时 `job_output(wait: true)`——否则它的回合被阻塞调用占住，
  **父代理发的消息它收不到、也答不了**，而我在外面按分钟计时催它。
- **顺序：先推，再测。**「已合未推」是最贵的状态；测出来红是**下一条**要修的东西，不是这一条不该推。
- **每一笔带新问题页的合并，合完推完之后跑一次只读 `node scripts/check-doc-links.mjs --questions-index`。**
  它会报 `the pending table is hand-edited: … (N page(s) in the directory, M kept row(s))` 并 **exit 1**。
  **2026-11-19 这一晚抓了两次**（`ssa` 两页、`wide` 一页）：**车道记得写页，却忘记那张表是生成的。**
  规矩三步：① **只读在前**——先看它报什么再决定重生成，因为「表被手改过」这件事本身就是信息；
  ② 重生成（`--write`）之后**必须再跑一次只读**，看到 `lists N row(s) … one row each` 且 exit 0 才算完；
  ③ 合并提交里写一句「索引是重生成的，不是手写的」。
  ⇒ 一般的教训：**任何由生成器写的表，车道提交时都会漏掉它**——而只读模式是唯一能发现它的东西。
**协调位的文档推送也会抢合并位（2026-11-28 撞了两次，白跑 20 分钟）。**
我每推一笔台账，合并位的批次就 `non-fast-forward` 一次，而它**每批要重读 10 分钟**：两次 `REFUSED` = 它两次重来，读数本身完全没问题（两趟都是 `141 / 甲 0`）。
- **规矩**：合并位**读数与推送期间，我一笔都不推**。台账与文档照常提交在本地 `Camel-wt\coord`，**攒着**。
- **"窗口"不用分钟数**（"给我 15 分钟"这种约定会在第 16 分钟破）：**以它的 `ls-remote` 回读为界** —— 它报回读之后，我 `fetch` + `rebase` + 一笔推完。
- 推之前先看它在不在飞：`oversight_readings` 的 `testQueue.holder`、以及它上一条消息里有没有"已推/回读"。**在飞就攒着。**

- 我看到「工作树停在合并中间」或「`develop` 25 分钟没动」，**都不足以判「卡住」**：前者要同时查
  `git log` 里有没有那个 merge commit（正在解 vs 已解），后者要先问它在跑什么。
  **2026-11-18 我凭这两个信号各误判一次**，对作者说了「合并位卡住了」，而它 30 分钟里合了 6 条推了 6 次。

**分支卫生是一条硬闸，不是建议（2026-11-14 用户定）：**
**未合并的车道分支 > 20 个，或任一未合并分支落后 `origin/develop` > 100 commits ⇒ 立刻停派新分支，转入清理与审计合并。**

- 触发判据看 **commits 数，不是天数**。分支「老」不要紧，**落后多少**才要紧：落后 100+ 的分支，合并时冲突面已经不可控，
  而它自己的 2 笔改动也会因为「基线太旧、跑不出真红」变得没法验证。
- 触发后按这个顺序收拾，**不许把「清理」理解成删分支**：
  1. **先把手上正在合的那条合完并推掉**——已合未推比未合更贵；
  2. 逐条 `git merge origin/develop` 进落后分支，解冲突、**小跑**（它自己的计划 + `-Changed`）、合、推；
  3. **合不进去或语义已被后来的改动取代的，不许硬合**：写一句「哪一笔被什么取代了」，再决定丢弃还是重派。
- 台账脚本（10 分钟与 60 分钟两条都跑它）：

```powershell
$m='D:\Projects\Camel'
$rows=@()
foreach($b in git -C $m for-each-ref --format='%(refname:short)' refs/heads){
  if($b -in @('develop','main','release')){ continue }
  $a=git -C $m rev-list --count "origin/develop..$b" 2>$null
  if($a -eq '0'){ continue }
  $rows += [pscustomobject]@{ b=$b; ahead=[int]$a; behind=[int](git -C $m rev-list --count "$b..origin/develop" 2>$null) }
}
'U=' + $rows.Count + ' maxBehind=' + (($rows | Measure-Object behind -Maximum).Maximum)
$rows | Sort-Object behind -Descending | ForEach-Object { '  {0,-24} ahead={1,-3} behind={2}' -f $_.b,$_.ahead,$_.behind }
```

**不许在这个脚本里加任何前缀过滤（2026-11-16 事故）。** 我在临时命令里加了 `-or $b -notlike 'lane*'`，
于是 `hold/vjpgrad ahead=2 behind=311` **一直在闸门外看不见**：我报了整整一晚的 `maxBehind=42`，
真实值是 `311`，而 `>100` 这条硬闸**早就破了**——破线期间我还在持续派新分支。
**闸门的判据是「有没有未合的内容」，不是「它的名字像不像车道」。** 三条不是 `lane*` 的分支：
`hold/vjpgrad a=2 b=311`、`tmp-saved a=1 b=19`、`wzj-dev a=0`（已合，删掉）。

两个方向都会漏，**必须两边都数**：
- 用 `worktree list` 数 ⇒ 漏「**有 ref 无树**」的（`hold/*`、`tmp-saved` 就没有树）；
- 用 `for-each-ref` 数 ⇒ 漏「**有树无 ref**」的（一条纯测量的车道可以没有任何分支，如 `e9fix` 那条线只有一个 `tmp-e9-pin`）。
**一条车道的产物若是「读数」而不是「提交」，它必须在报告里显式写出「本线不产分支」**，否则它在账上会凭空消失一格。

**本节最容易忘、且每次都付了代价的三条**（其余在 §6）：

- **「读不到」≠「没变化」。** `git fetch` 退出码必须先打出来，管道吞掉 `Permission denied` 之后的一串「无变化」全是盲的。
- **查不到就落到默认值，是今晚最隐蔽的一类缺陷。** 它们全部表现为「读数干净」：`--changed` 读不到基线时静默回落成整层；
  `known_fail` 的词匹配到一句已经不是原因的话；判据用 `git grep` 数词而 member 是文件路径；3518 条里 3272 条是镜像副本。
  **凡「选择/匹配/统计」类代码，都要问一句：失败时它落到哪里？那个默认值会不会刚好看起来是对的？**
- **每合完一条就推一次，不要攒。** 攒着推看起来省事，实际上是让「已合」与「已到达」脱钩，
  而脱钩期间所有基于 `origin/develop` 的读数都在骗人。

## 1. 分工

| 角色 | 谁 | 做什么 |
|---|---|---|
| 协调者 / 审查者 | 我 | 派工、审查、合并、跑闸门、维护任务书、发布。**不空等**：没有 agent 在跑就补派 |
| 施工方 | 子代理，最多 8 个并发 | 在自己的工作树里实现一个 `Hxx` 任务，写中文报告，提交英文信息，**不 push、不碰 develop/main** |
| 语言作者 | 用户 | 设计原则的裁定、未决问题的最终决定 |

- 用户说"加速"就是真的可以并发铺开；额度不紧张，机器是瓶颈。
- 用户的硬约束：**不在本机构建**（会蓝屏）、**编译与测试各一个互斥量**、**只留必要的工作树**、
  **不往 git 历史里拉屎**、**本机的测试规则包装不上传**。
- 报告用中文写，但**不进 `develop` 的树**（见 §5「报告走 git notes」）；提交信息用英文写"这组改动的目的"，
  用 `git commit -F <file>`，不要 `-m` 里塞多段。
- **报告长度的教训（2026-10-22）**：143 个任务往 `internal/reports/` 写了 **153 个文件、33,000 行、
  3.5 MB**——比整个标准库迁移的改动（4,600 行）多七倍，占那两个角色的提交里 **192 个 `docs`/`chore` 提交**。
  检查/验证本身（85 个测试提交）不多，**多的是叙述**。所以：报告给结论、证据、数字、没做的，**上限 60 行**；
  长论证进 `docs/technical/`；看板只留一行。

## 2. 算力

| 机器 | 规格 | 用途 | 限制 |
|---|---|---|---|
| 本机 `D:\Projects` | Windows，28 核 | 编辑、git、派工、面板、发布 | **不构建**：0x50 PAGE_FAULT 蓝屏；`dotnet build` 没有 SDK |
| `ssh 88zjwei` | 32 核 EPYC 7343 / 503 GB / 1.8 T（余 ~530 GB）/ 8×RTX 3090 / Ubuntu 22.04 | 全部构建与测试 | 无免密 sudo；校园网认证门户，**访问不了 GitHub 与 pypi**（要 `ssh -N -R 127.0.0.1:1080 88zjwei` 反代）；CUDA 驱动有、**没有 nvcc** |

主机工具链（都是绝对路径，脚本里已导出）：

```
~/camel-eval/conda/envs/clang/bin/x86_64-conda-linux-gnu-clang++   # clang 23.1.2
~/camel-eval/venv-build/bin/{cmake,ninja,conan}                     # 4.4.3 / 1.13.2 / 2.33.0
~/camel-eval/venv-bench/bin/python                                  # 3.10 + onnx 1.23 + onnxruntime 1.23
node 20.20.2；docker 可用
```

主机的 `~/.cache/pip` 有 25 GB，**不要清**——那是离线安装的唯一来源。

## 3. 位置

| 路径 | 是什么 |
|---|---|
| `D:\Projects\Camel` | 主检出，**`develop` 归它**（2026-10-22 起）；闸门也从这里跑 |
| `D:\Projects\Camel-wt\verify` | 集成树，**游离 HEAD**：合并、解冲突在这里做，推送用 `git push origin HEAD:develop`（helper 拒绝游离 HEAD，所以闸门指向主检出） |
| `D:\Projects\Camel-wt\<任务>` | 每个任务一个工作树，分支 `handover/Hxx-*` |
| `D:\Projects\Camel-wt\camel-remote.ps1` | 远程构建/测试入口（见 §4） |
| `D:\Projects\Camel-wt\camel-build.ps1` / `camel-test.ps1` | 本机串行 helper（互斥量 + 面板状态），备用 |
| `D:\Projects\Camel-wt\watch-fsh-dev.ps1` | 后台守候 fsh-dev，一变就退出并通知我 |
| `D:\Projects\panel-deck` | PanelDeck（.NET）桌面面板，Camel 面板在 `src\PanelDeck\default-panels\camel\panel.html`，运行中的 app 读 `%APPDATA%\panel-deck\panels\camel\panel.html`（改完复制过去，自动重载；`POST http://127.0.0.1:4520/reload` 强制） |
| `88:~/camel-work/Camel.git` | 裸库：`git push` 的中转远端 |
| `88:~/camel-work/<工作树名>` | 每个工作树一个常驻检出，带自己的 `build/` 与 `out/` |

分支：`main`（发布）、`develop`（集成）、`fsh-dev`（作者的文档/设计/任务书）。合并一律 `--no-ff`，
永不 rebase、永不 force-push `main`。

**文档工作树（`D:\Projects\Camel-wt\docs`）的两条操作口径（2026-11-27 实测）：**

```
· 同步用 **rebase**，不用 merge：这条分支从不作为远端分支存在，只 `push HEAD:integration`；
  用 merge 同步会在 integration 上留下一笔 "Merge remote-tracking branch 'origin/integration' into docs/…"，
  主语说的不是被合进来的内容（违反 §5「合并提交要概括合进来的内容」）。rebase 后 `ahead/behind` 干净、历史是一条直线
· 推送走 **HTTPS**：本机 `origin` 是 SSH，`ssh.github.com:443` 直连会 `Connection timed out`（握手前失败，
  后面那两行 "correct access rights" 只是 git 的通用提示，不是凭据问题）
  ⇒ `git push https://github.com/OpenCML/Camel.git HEAD:integration`
  ⇒ 推前核 `origin/integration..HEAD` 的**唯一文件集合**只有 `internal/**`、`docs/**`、`agents/**`、`AGENTS.md`
· **推完立即报一句**（本轮唯一一次推送）；合并批次在飞时不推
· **回执落行只有推上去才算落账**：插件读主检出/develop 侧的 `internal/backlog.md`，
  行写在未推的 docs 分支上，插件会一直报「回执了 taken 但不在 backlog 里」
```

## 4. 构建与测试：只走 `camel-remote.ps1`

```powershell
# 全量闸门（合并前）：smoke + feat 全层
pwsh -NoProfile -File D:\Projects\Camel-wt\camel-remote.ps1 -Path D:\Projects\Camel-wt\verify -Plan smoke,test/plans/feat -Jobs 8

# 单项验证
pwsh -NoProfile -File ... -Path <wt> -Plan test/plans/feat/modules/graph.plan.toml -Jobs 8
pwsh -NoProfile -File ... -Path <wt> -Plan smoke -NoBuild          # 复用已有构建
pwsh -NoProfile -File ... -Path <wt> -Clean                        # 收尾：删掉它在 88 上的检出
```

- 传法：`git push` 分支到裸库 → `git diff HEAD --binary` 补丁 + 未跟踪文件 tar → 一次 `scp -r` →
  主机 `checkout -f -B` 后叠补丁。树干净且已在那个提交上时自动跳过检出。
- 退出码原样带回；面板状态带 `remote: "88zjwei"` 显示为 `88`，本机显示 `本机`。
- **并发用 `-Jobs 8`**：`-Jobs 12` 下 `gpu_preference.no_device.*` 会撞 10 秒超时而假红。
- **主机上的并行度由令牌数决定，不由约定决定。** 预算是令牌（一个 worker 进程一枚），计划、检查、构建共用一个池子；计划与构建一样，启动时按它要的宽度（`-Jobs`，至多 16）拿现有的令牌、至少一枚，用拿到的数跑，结束或被杀时还回——没有测试槽，也没有为合并位保留的份额，合并位与大家同样排队；每份运行登记带 `jobs`、`buildJobs`、`overlapping`、`loadAtStart`/`loadAtEnd`——读数自己说明它是怎么跑的，"两条同时跑、各自红"与"一条跑时红"因此分得开。构建与计划都没有固定槽：启动时拿到几枚令牌就几枚。锁与池子都在 `internal/tools/host-tokens.sh`，约定页（`agents/dispatch.md` §6）只指路。
- 禁止在 agent 提示里写 `cmake --build`、`npm run build`、`node scripts/test.js`；不要跑
  stress / progen / GC-stress / PyTorch 重测试。

**合并位的 `scripts/merge-batch.mjs` 在本机必须 `--no-fetch`（2026-11-27 实测）：**工具自带的那一步 `git fetch origin`
走 SSH，本机到 `ssh.github.com:443` 握手前就超时 ⇒ 整批根本起不来。合并位先用
`git fetch https://github.com/OpenCML/Camel.git '+refs/heads/*:refs/remotes/origin/*' --prune` 刷共享 ref，
再 `node scripts/merge-batch.mjs --no-fetch --base origin/integration …`。**只有 `origin/integration` 这一个 ref 是合并的判据**，
刷它的路径不受限制（HTTPS 可用），但要**在起批前刷一次**——否则你合的是自己本地那份旧尖端，推送会被拒或把别人挤掉。

## 5. 一个任务的完整生命周期

1. **派工前核对**（血泪）：`git log --oneline origin/develop --grep="Hxx"` + 看任务书那行 +
   `reports/Hxx*.md` 是否存在。任务书常年滞后，已有三次按过期任务派空工。
2. **开工作树**：`git worktree add D:\Projects\Camel-wt\<wt> -b handover/Hxx-<slug> origin/develop`。
3. **派子代理**：提示必须自包含——`AGENTS.md`、设计原则、任务原文、主机命令、禁止项、报告要求、
   验收标准、"任务已完成则核实并记录，不要重做"。
4. **审查**：读 diff（不看 agent 的自述）、看报告、看数字；代码风格与设计原则是否被绕过。
5. **合并**：`git merge --no-ff handover/Hxx -m "<这组改动合起来做了什么>"`；冲突按内容解
   （文档：双方章节都留；代码：两边的 case 都留；任务书：取新表）。
6. **生成物折进合并提交**：合并前在主机重录 `ast_hashes.txt` / `docs/stdlib-reference.md`，
   作为合并提交的一部分入库——**不要再单独提交 `chore: regenerate`**（那 16 个提交是纯噪音，
   而且"每个提交都绿"照样成立）。
7. **闸门**：§4 全量；**0 fail 才算绿**，14 个 skip 是正常的。
8. **推送**：`git push origin HEAD:develop`（verify 游离）；主检出 `git pull --ff-only`。
9. **报告走 git notes**：
   ```powershell
   git notes --ref=handover add -F report.md <合并提交>
   git push origin refs/notes/handover:refs/notes/handover
   git fetch origin refs/notes/handover:refs/notes/handover   # 换机器要显式拉
   git notes --ref=handover show <合并提交>
   ```
   派工时**不要求 agent 提交报告文件**，只要它在最终消息里给出全文；我转成 note。看板仍留一行。
10. **收尾**：`git worktree remove --force <wt>`（顺手 `camel-remote.ps1 -Clean`），汇报腾出多少空间。

## 5.5 AST 金标：不要缩窄

`test/plans/feat/parse/golden/ast_hashes.txt` 覆盖**仓库里每个 `.cml`**（2,569 条：测试 1,978、示例 255、
`stdlib` 72、benchmark 45、其余教程等）。有人提议"缩窄到只看 parse 用例"——**不要**，量过：

- 一次声明迁移只改 **1–6 行**（真正在 `stdlib/` 那一段里）；缩窄省的正是这几行；
- 缩窄会丢掉 `stdlib`（迁移对象本身）、`examples`、`benchmarks` 的 AST 覆盖——**这些是用户程序的样子**，
  也正是"某次改动悄悄换了图"最容易藏的地方；
- golden 提交"多"是**提交数**问题，不是体积问题（范围总计 +579/−276 行）。解法是 §5 第 6 步（折进合并提交），
  不是砍覆盖。

真要让 diff 好读，只能按区域拆文件（`stdlib` 一段、用例一段），但那只是排版，收益小。

### 5.6 金标什么时候必须重录：三种情形，第三种最容易漏

推之前先看 `frontend.ast_snapshot` 与 `ast_hashes.txt`，**判据是「这次提交会不会改变编译器读到的 AST」，不是「有没有改 `.cml`」。**

1. **增删 `.cml`** —— 显然。
2. **改了会导致读数变化的期望** —— 例如把一条用例从「跑起来」改成「被拒」，行号一变，快照就动。
3. **一个字节都没改，读数照样变** —— 2026-11-14 实测：`guardid` 把类型层「守卫的身份」从指针改成模块+文本，`bb00e95` 推出去时没带金标，`frontend.ast_snapshot` 红在 **`stdlib/test_support.cml`、`concurrent_calls.cml`、`concurrent_recursion.cml`** 三个**该提交没碰过**的文件上。原因：AST dump 打印的是编译器读到的东西，**类型身份一变，所有用到那个类型的文件都会移动**。

所以任何改动「名字/类型的身份、名字解析、打印」的提交，都要假设金标会动，**重录再推**。这条与「合并迟到比实现迟到代价大」并列：一次漏录会让 `develop` 红一段，而红的那几条与提交内容看起来毫无关系，下一个人会以为是自己弄坏的。

**同一类错误的第三种形态（`2957a4d` 那次）**：合并提交的标题被写成 `placeholder` 也是同一件事——**推之前没有把「这次推出去的到底是什么」读一遍**。

## 6. 提醒来自插件，不来自定时任务

**以前**这里是四条 DSH 定时任务（5 / 10 / 30 / 60 分钟），每条到点给我发一段提示，让我自己跑脚本量 develop、车道、分支、清理。问题有三：每条都吃上下文，健康的时候也吃；量的脚本写在提示里，写错一次（前缀过滤、`$a` 盖掉 `$A`、`refs/heads/` 解析不了）就整晚读出看起来合理的错数；阈值在 SKILL、定时、脚本三处各抄一份。

**现在**由 camel-oversight 插件每 5 分钟自己量（`measure.js`），按 `rules.js` 判，只在不正常时提醒我（`[oversight · 提醒]`），每小时复读一次 `rules.md`。阈值只在 `rules.js`。要读数调 `oversight_readings`。

- **原来的四条 DSH 定时任务删掉**（`schedule-654e707b…`、`schedule-d453ce11…`、`schedule-66540517…`、`schedule-8eaa4cc1…`），不再新建做同样事的定时。
- **看规则以 `hotLoaded` 的 blob 为准，不以磁盘上那份文件为准**：插件按 `origin/integration` 热加载 `rules.js`，`oversee/state` 里的 `hotLoaded`（如 `2807e0bb18cd`，来自 `fsh-dev` 的 `1fe0e45d9`）才是**实际在跑**的那一版；`D:\Projects\camel-oversight-live` 下的旧文件**不是**。2026-11-27 我据旧文件断言"没有 `main-checkout-touched` 这条规则"，而它其实存在（`1fe0e45d9` 已进 `integration`）—— 它这次没报，是因为那条车道在 r 规则 5 分钟的保持期内自己还原了。教训与"读不到 ≠ 没变化"同族：**读到旧副本 ≠ 规则不存在**；查规则先看 `hotLoaded` 的 blob 与它对应的提交。
- **会话只做判断，不做持有锁的长活**：跑到一半的闸门、解冲突、推送，一律交车道或后台。
- 后台 `watch-fsh-dev.ps1` 不再需要：`fsh-dev` 有没合的提交由插件的 `fsh-dev-ahead` 提醒，决策者的派工经通道直达。

## 7. 参考文件

- `references/host-88.md` —— 主机细节、排障、离线网络。
- `references/workflows.md` —— 合并闸门、发布到 PyPI、面板部署的具体命令与期望输出。
- `references/pitfalls.md` —— 踩过的坑与正确做法（新坑往里加）。
## 5.7 清工作树：先问「这条线还活着吗」

2026-11-14 事故：清理脚本用「`ahead == 0` 且树干净」当判据，把 `inline4` 的树和分支在**车道正在缩程序时**整个删掉（那时它还没提交，所以两项都满足）。**「没有提交」不等于「没有工作」。**

固定三步，缺一步不许 `worktree remove`：

1. `ahead == 0`（无未合提交）；
2. `git status --porcelain` 为空（干净）；
3. **该树对应的车道当前不在 `list_agents` 里 `running`** —— 这一条是新增的，前两条今天证明不够。

**`mtime` 不是活死判据（2026-11-27）**：它只证明「文件被写过」，不覆盖三种情形 —— **只在内存里编辑**、**正在跑长构建/长测试**、**待唤醒的会话**，这三类都可能几十分钟不落一次盘。判死树只认上面三步（`ahead == 0` + `status` 空 + 不在 `running`），`mtime` 只能当辅助证据，单独命中「60 分钟无写盘」不足以回收。当晚实例：`editview-commit` 11:17 之后没有写盘，但那个座位正有活在修 `4de37116f3`；`value-ports`/`witness` 各挂着在跑或待唤醒的座位 —— 按 mtime 判会把三条活线一起清掉。

另外：**正在跑的线要自己把可复现物落到树外**（`D:\Temp\` 或主机 `/tmp`，并在报告里写明路径），因为树随时可能被重建成更早的 sha，主机上的 `~/camel-work/<lane>` 也可能一起消失。

**工作树当池子用，但池子不是一个脚本参数**（2026-11-27 更正：`new-worktree.ps1` **没有** `-Reuse` / `-Release` / `-Pool`，它的参数只有 `Path/Branch/Base/FromCheckout/VerifyOnly/NoHusky/NoFetch`；此前那一版写着有，是错的，害得一条车道到处找开关）：合完的树**留着**（不 `worktree remove`），切成 detached head 放回 `D:\Projects\Camel-wt\`；新车道先**挑一棵 detached 且干净的**直接 `git checkout -B lane/<名字>` 用，挑不到才 `new-worktree.ps1` 新建。「空闲」只认「detached 且干净」两条。
**换一把 `flock` 锁的合法办法**（宿主的 tree lock 按 checkout 路径的 `cksum` 建）：`new-worktree.ps1 -Path D:\Projects\Camel-wt\<新名字> -Branch lane/<名字> -Base <sha>` 另开一棵，或用 `git worktree add --detach` 到新路径 —— **换路径就是换锁**；跑完 `git worktree remove` + `git worktree prune`。

**一棵树一次只归一条车道（2026-11-27 一夜两起）**：树是池子，但**同一时刻只有一个写者**。那一夜两起同形事故：
- 一条车道在自己的树里跑到一半，另一条车道在同一棵树里 `git checkout` 了自己的分支 ⇒ 前者的页面提交落到了**后者的分支头上**（污染别人的支），而后者那笔还在工作区里的改动有被前人 `checkout --` 清掉的风险；
- 另一条车道接手时发现 `HEAD` 已被换成**第三条车道分支的尖端**（`git worktree list` 对上了：两棵树指同一个 sha），它的 run 全部作废。
⇒ 三条口令，写进每条派工：① **动手前先 `git log -1 --format='%h %s'` 确认 HEAD 是自己那条支**，不是就停下报；② 发现 HEAD 被别人换过 ⇒ **不要 reset、不要 checkout、不要往那棵树写**，先报；③ 接手别人的树要 `git reset --hard origin/integration` 之前，先 `git status --porcelain`（非空就停 —— 那可能是别人的未提交内容）。
因此上面第 1、2 条判据只用于**删池子以外的树**；池子内的树按下面的收工动作处理。

**收工动作（每天最后一轮做一次，不进任何定时流程）**
1. 列空闲槽（detached 且干净）——git worktree list --porcelain 里 detached 且 git -C <树> status --porcelain 为空的就是：
2. 空闲槽 **> 16** 时，`git worktree remove` 掉**最旧的、`build/` 最小的**那些，留 16 棵（构建产物留着，下条车道是增量构建）。
3. 删 3 小时前的 `%TEMP%\camel-remote-*`（正在跑的那几次不动；按目录名里的车道名与本轮 `list_agents` 对一遍）。
4. 报 D 盘余量与本次释放量；`D:\Temp` 下的大目录**只清自己造的、且对应任务已合的**，别人的（负责人手上的产物、`camel-gate-state` 这类活的状态目录）一律先问。

## 5.8 写文件一律绝对路径：相对路径落在主检出

2026-11-14 事故：一条实现线用 `[System.IO.File]::WriteAllText` 加**相对路径**写文件，.NET 按**进程 CWD**（= 主检出 `D:\Projects\Camel`）解析，于是三个半成品文件落进了 `develop` 的工作区。后果不是「文件放错地方」，而是：

- `camel-remote.ps1` 传的是**工作区**，脏文件会被一起构建 ⇒ **合并车道那一次门禁量的是别人的半成品**；
- 门禁的含义是「这个提交被量过」，掺进别人的脏文件后这句话就不成立；
- 半成品彼此矛盾时（`NodeKind` 里还没有那个名字）会直接把构建打断。

规矩：
0. **这条在 2026-11-16 晚上犯了三次**（`lane-ssas1` 的 `builder_static.cpp`、`lane-refleak` 的 `exec_plan.cpp` 124 行、
   `lane-refleak` 的 `ref.plan.toml`）。三次的共同成因**不是**脚本自己 `cd`、也不是 git 少带 `-C`，也不是「它忘了用绝对路径」，
   而是：**`subagent` 不传 `cwd` 时，子代理会话的 CWD 就是主检出 `D:\Projects\Camel`**，
   于是凡写相对路径（`src/...`、`test/plans/...`）就落在主检出里。**而主检出此刻正被合并车道拿去跑闸门。**
   **派工时必须传 `cwd: "D:\Projects\Camel-wt\<lane>"`** —— 这是根治，不是提醒。
   判据不是「我确认过了」，是**两行输出**：`git -C <你的树> status --porcelain` 里能看到你的改动、
   `git -C D:\Projects\Camel status --porcelain` 为空。
1. **改任何文件用 `edit`/`write` 工具 + 绝对路径**，不用 .NET 静态方法、不靠 shell 的 CWD。
   **机制（`lane-refleak` 2026-11-16 认定，比我原先「相对路径」的说法准）**：
   `cd <树>;` 只改 PowerShell 的 location，**不改进程 CWD**。`[System.IO.File]::ReadAllText/WriteAllText`
   这类 .NET 调用按**进程 CWD**（= 会话工作目录 = 主检出）解析相对路径；`edit` 工具的路径由 FS 后端按会话工作目录解析，**坑一样**。
   后果不只是「写错地方」：**读也是读错的**——它读到的是主检出的旧内容，于是出现「改了却没变化」。
   **所以：路径一律绝对，.NET 调用也一样。** 2026-11-26 再确认一次机制：`cd` 只改 **provider 位置**，不改 `[Environment]::CurrentDirectory` —— 于是**同一个脚本里的两种相对路径指向两个地方**（`Get-Content "src\..."` 跟着 `cd`，`[IO.File]::ReadAllText("src\...")` 留在会话 workspace 即主检出）。判据不是「我 cd 过」，是 `[Environment]::CurrentDirectory` 与 `git rev-parse --show-toplevel` **两行都打出来对齐**；更省事：读写文件只用 `edit`/`write` 工具 + 绝对路径。
2. **每次改文件前 `git rev-parse --show-toplevel`**，应是自己的 `Camel-wt/<lane>`。
3. **主检出只许合并车道写**。合并车道在每次门禁前先 `git rev-parse --show-toplevel` 与 `git status --porcelain`；除 `internal/tools/camel-remote.ps1` 之外只要有任何一条脏文件，**先停下报协调者，不要开始构建**。

## 9. 派工提示：模板在 `references/dispatch.md`，不要再手写

**2026-11-18 教训**：我每个子代理都手写一段派工提示（基线、判据、红线、报告格式、主机命令），一条几千 token。
于是「填满 8 格」变成了 **token 问题而不是能力问题**——我停在 1/8 四小时，用「前提没定」当理由，
实际是写不出第四条好提示。**作者一句话点破：「把派工提示写进 SKILL，直接告诉子代理去读 skill 不完了」。**

**从那以后派工正文只需三样，其余让子代理自己读 `references/dispatch.md`：**

```
① 基线 sha（`origin/develop` 的七位短 sha）
② 这条车道要判的**那一件**事，以及它是 §5 的哪一**类**判据
③ 红线里要排除的具体文件 + 哪条车道正在改哪一段
```

**派工正文照抄 `references/dispatch.md` §6**，只在 `<...>` 处填。**一条派工从此是 8 行，不是 80 行。**

**`subagent` 必须传 `cwd: "D:\Projects\Camel-wt\<lane>"`**（§5.8：不传则子代理 CWD 是主检出）。

**这一页的维护责任在我**：某条车道踩了一个新坑，就把那一条加进 `dispatch.md` 对应小节，
下一次派工自动带上。已经加进去的五条见它 §7。
## 回放的基线不建分支

要在一笔旧提交上回放（证明某个检查在它上面红、在它父提交上绿），用**分离头**，不要建分支：

```
git worktree add --detach <旧提交>
```

在分离头上做临时提交，用完删工作树。**不留引用。**

理由：分支闸门量的是「未合车道分支数」与「最落后多少笔」，而回放基线**必然落后很多、也必然不合** ——
它会把闸门顶破，让一条本该靠审计合并解决的问题看起来像积压。`replay/parent` 落后 520 笔，
今天就是它把「最落后」推到 491 以上；删掉它，这个数字立刻回到 100（一条真车道）。

不要为此给插件加「按名字豁免」的例外：一个按名字的例外会让下一个人以为那个名字有特权，
而不留引用是**机制上**不需要例外。

## 铁律的来由

`rules.md` 只写做什么，一条一两行，由插件定期复读；为什么这样、出过什么事，记在这里。决策者定期把铁律整理一遍（超过十几条或明显变长时），合并重复的、删掉被机制取代的，来由挪到这里。

- **不杀 git 进程**（8）：git 正在写索引时被杀，索引会坏，而且坏得安静——下一次读到的是一份不是任何人写的索引，比合并失败糟。锁只在"超过 120 秒且没有任何 git 进程"时才删，有 git 进程就停下报出来。11-23 协调者在手动命令里两次结束 git 进程，被决策者叫停。
- **清理只删自己建的**（9）："看起来没人在用"不是读数，是对没人读过的状态的猜测。11-23、11-24 出过三次：删掉一条仍在等 CI 结果的车道检出；一条车道删掉了配置里共享的 `~/camel-work/Camel.git`；删掉一条车道等着切回去的分支（四条判据检查的是检出，不是分支名）。临时检出、回放工作树、沙箱一律建在 `~/camel-work/tmp/<车道>-<时间>/` 并写清单，清理脚本只接受清单里的路径。回放用的旧基线不建分支，用分离头工作树。
- **交回 = 已提交**（4）：工作区里的改动没有记录保护，一次误清理、一次检出就没了。车道分支只留本地（负责人 11-24：偶尔丢一条可以接受，GitHub 将公开）。
- **正在合并的检出里不提交**（7）：合并工具的中间状态就是那个检出的 `HEAD`，在上面提交再推，会把一笔还没比对过的合并顺带推上共享分支，推的那一刻没有任何一步失败。11-24 出过三次。
- **红了不强推**（5）：强推 `develop` 会让每一条已经取到它的车道分支带着一笔 `develop` 上不存在的合并；`git revert -m 1` 作新提交推，不强推。
- **主检出归负责人**（7）：11-24 负责人在主检出里挑提交发 0.2.46 时，合并位把它切回 `develop` 并在上面合并；根子是合并工具默认用主检出。现在这个树不再有默认值：从 `internal/tools/camel-gate.local.json` 的 `mergeWorktree` 读（pre-push 钩子读同一个键），读不到就退出码 2 并说出是文件缺还是键缺。
- **分支闸只数 `lane/`**（6）：负责人的发版分支、文档分支、合并位分支、基线与探针分支都不是等合的车道；11-24 闸门曾因把它们算进去而虚报 31 条。
- **你只做判断**（3）：作者 11-18 定"合并位是一条车道，不是我"；11-24 协调者亲手跑了九次合并，并在会话里一等十几二十分钟，把派工堵在后面一个多小时。
- **读数对 P 负责，不对尖端负责**（15）：晋级要的是“这一批改动在它自己的基 `P` 上跑出来的数”，不是“把 `P` 与当时的 integration 尖端并排看是否相等”。尖端一直在动，把“相等”当门槛，等于让每一批都去等一个永远在变的对照。11-27 协调者把“树相等”当成晋级前提，合并位因此停推了一轮；决策者 `D-1127-116` 纠正。读数要连同它跑在哪个 sha 上一起记，比对只与同一 sha、同一计划的基线做。

## 读数与归属：2026-11-26 一夜长出来的一族

这一族是同一个形状：**判据的归属与调用方，不能靠相邻位置猜**。每条后面是那一夜真实撞上的实例。

再往下一层，它们其实是**一个动作的三次落点**：把合成数拆成可归因的部分 ——
`156→94` 拆成「删 −65 / 建 +3 / 净 −62」，`94` 拆成「Camel-wt 内 77 + 别处 17」，
`47 个孤儿` 拆成「0 带注销标记 / 6 纯空 / 41 装数据」。拆不动的地方，就是读不出来的地方。

再补一条可追溯性：**「截至 10:59 已删 42」要求那个 42 能逐名复核。** 那 42 条 baseline 是另一条车道删的，
本车道只独立观测到「清单行在减少」；若删的那一侧没有同名清单，这个数只能写成「截至 10:59 减少 42」。

- **注释解释得通 ≠ 那件事该存在。** 一条拒绝可以是错的，同时又是别处 bug 的遮羞布：`red-table.mjs` 的 `ENOENT` 看着像“检查 rightful 拒绝了一个有问题的仓库”，真相是另一个 gate 把共享的 `test/results/log/<run>` 删了。
- **写在围栏/注释/清单里的提示，等于从“被检查”降级成“被希望”。** `check-references.mjs` 只把围栏外的 `path:line` 当引用；报告页里四条待办原本写在围栏内，机器永远不会红。
- **「能被读到」与「被读到」之间差一个调用方。** 把四条挪出围栏后它们确实可解析（点名量 4 条全解析），但默认那趟 `skipRecordDirs` 跳过整个 `internal/`，闸门也不调这个检查器 —— 今天没有任何机器盯它。写“机器会盯”就是假的。
- **数字挨着新东西写，就归给新东西。** `check-references` 全树 `8323 → 8324` 的 +1 来自合并带进来的 integration 文件，不是那一页；把 394 写在 `188d76ad14` 后面，读者会读成那一笔的判据，而它其实是另一条车道 diff 的量。
- **两个数并排写，就默认同时刻。** 不同时刻的数必须各自带时刻与命令。“156（10:20 插件读数）→ 94（10:58 车道读数）”与“165（10:35 我的 `git branch --list`）”并排，会被读成同一时刻的一对假基线。
- **合成读数不能证明任何一条车道的功过。** 工作树掉 38，其中 −23 是 A、−15 是 B；只认能唯一归因的那一格。
- **一个“孤儿”数字先要问它数的是什么。** `Camel-wt` 下“不在 worktree list 里”的 47 个目录：0 个带注销标记、6 个纯空、41 个装着 log/probe 数据。把 47 当“47 棵待清工作树”在派，是数和名字都错。
- **两个集合的成员数不能相减，除非确认数的是同一个群体。** “孤儿 = 119 − 94 = 25”错在 94 条注册里只有 77 条在 `Camel-wt` 下；正确是 119 − 77 = 42。
- **拒绝不带原因，等于没有读数。** `-ErrorAction SilentlyContinue` 把 `3a-gir` 的 `IOException: being used by another process` 吞成“拒绝”两个字。同理：**空输出 + exit 0 = 没有守卫 = 失败**，这条已固化成 `push-hooks-guard` 的测试。
- **「有 `.git`」不是“已注销”，也可能是“另一个仓库”。** `_quarantine-20261116-camel-wt-git` 是 `Camel-wt` 根下的独立仓库（`.git` 是目录，有 README），按“有 `.git` 就删”会毁掉另一份历史。
- **删之前先问“它会不会自己再长出来”。** `camel-baseline-*` 是测量工具按需重建的可再生产物（清理期间又新长出两棵）；删它不是清理，是打扰。
- **一个“最近被写过”的信号，要先问是谁写的。** 24 棵 `lane/*` 的 newest 全部命中 `.husky/`、时段统一 10:05–10:19 —— 是另一条车道在给 89 棵树装钩子，不是车道在改源码。
- **一条判据坏了而不触发动作，等于它从未被验证过。** 一个比较两串 40 位 sha 的自测出了 bug，只往“更保守”的方向错（把可清的标成不可清），全程零动作、没人看得出；事后复测得 `equal=True` 才证明是仪器坏，不是仓库变。**判据本身也要有一条能变红的自测。**
- **同一条指令发给两条车道，会让两边各“完成”一次。** 一份清单是主记录时，写者必须唯一；并发派工前先问“这份清单是不是只该有一个写者”。
- **净变化把“删”和“建”压成一个数。** “工作树 156 → 94”会被读成“清掉 62 棵”，而真相是删除 −65、新建 +3、净 −62（`.git/worktrees` 的创建时刻逐个对得上）。二者因果相反：一个是清掉的债，一个是新欠的债。**能唯一归因的才记成绩，新建的另记一行**；而“净效果”那行必须带秒级时刻 —— 仓在别人手里动着，差一分钟就是另一个数。
- **“清完”与“截至某时刻已删 N”不是一句话。** baseline 那 42 棵在 10:59 之后又重新长出来（测量工具按需重建），所以只能写“截至 10:59 已删 42”。
- **合进去了 ≠ 他看得到。** `rules.js` 合进 integration 后自动生效，`client.js` 那一格要负责人刷新页面才出来；回执必须分开写这两半。
- **一行记录要记在改它的那一笔上。** 补一行 golden、补一条基线、删一条豁免都是小事，但它必须跟着**引起它的那次改动**一起落地。记在别的提交里，后来人就查不清这一行是何时、因为什么被重录的，账也就从此对不上。看到别人改出来的记录缺口，正确做法是**指明“该谁补”并给出能核的证据**，而不是顺手替它补掉。反过来的例子同样错：本车道一个 `.cml` 都没改，却去跑 `-UpdateAstHashes`，改的是别人的行。实例：`db6ca46229` 改了 `src/stdlib/opt.cml` 却没重录它的 AST 行，尖端带着 `1 stale` 推上去，下一条换过底的车道一跑就红，看起来像它的账 —— 车道只报「该谁补」，由集成步骤在尖端补一行。
- **同一处筛选器，两个方向都要有用例。** 按 `when` 筛候选，修好「假候选被计数」（`zip` 报假歧义）与「唯一候选静默误绑」（`len(Bytes!)`）之后，反向可能把**真候选**也筛掉：`Range->foreach` 配一个有返回值的 lambda 曾一度无重载可选。改筛选器时要同时钉住「该进的进得来」与「该出的出得去」。
- **判据触发就停，比“顺手把活做完”值钱。** 金标重录时两个文件的金标从 17 行变 4 行、46 行变 7 行 —— 不是位置漂移，是用例在尖端已编译不过。停下的那一刻避免的是「把诊断写进金标」：从那以后这条缺陷再也测不出来。

- **一条红的真因可能在另一层；改在错的那层，就会用一条红换另一条红。** `dap_pipeline` 的读数是「流水线结束没停、还跑了默认遍」，看着像 debugger 的缺陷；按实现改一版能让它 60.63 s → 416 ms，但 `http_gateway` 立刻新增 3 条红 —— 因为网关正是靠那条有文档的 fallback 规则跑程序的。真因是十几天前翻译遍的契约从「消费」改成「交回」（`32c6e52374`），用例没跟。动手前先 `git log -S<契约符号>` 看那条契约最近是否改过；改过就先问「用例跟没跟」，再问「实现是不是错的」。
- **判据是提交正文，不是它搭哪班车。** 撤一笔实现时要撤的是「记着这次实现的那份记录」：`1c78c2c829`（诊断改到 stderr）撤了，同一次合并里的两笔金标也被我一起撤 —— 但那两笔记的是**用例改写**后位置变了（`kinds.cml:7:42`→`:8:14`，只有行列号变），与流无关；结果 34 条 `consistency.attempt` 转红。「都在同一次合并里」只说明同时到达，不说明同因。
- **文档提交成批推，不要每几分钟推一次。** 2026-11-27 03:00–03:45 我一个人往 integration 推了 **22 笔文档提交**（平均 ~3 分钟一笔），合并位那一侧每条车道合完都要 `fetch → reset → 重做合并 → 重编 → 推`，于是它连续几次撞上非快进。**文档不急着到远端**：先在文档工作树里攒着（本地提交），合并位报完一批再推一次；要推之前先问一句“你现在在推吗”。
- **两个合并位不要同时推。** 一次 6 支的批量构建要 7 分钟，期间另一个合并位推了 revert，于是 `non-fast-forward` 拒了两次，看起来像那 6 支里有人坏了。推之前先 `fetch` 判断是否落后，构建后立刻推，`REFUSED` 才重跑；两个合并位推之前互相说一句。
- **派工与计划页写错的地方，以车道核到的为准。** `conv-constas` 的派工里三处按字面做会崩或静默失效：`with <…>` 参数不包 `positionally` 会「推理对、核读到空」；三个推导函数删掉会让 `OpDef::infer` 成为空 `std::function`，一调用就 `bad_function_call`；`with` 参数留缺省会让律按位置匹配不上、**静默不生效**。车道核出来的当场改口径，不等我，也不许硬按错的派工做。
- **不确定「缺省会不会被补上」时，选能验的那一条。** 原生算子的 `with` 参数省略后会不会被 builder 补成操作数，没有读数可依；那就把参数全部改成必填 —— 必填能验，缺省只能等红。同理：`sum` 的 `keepdims: bool = false` 说明「原生 `with` 不能有默认值」这句话是错的，判断要落在「这次能不能验」上，不落在「有没有先例」上。

- **判据在基上已经成立 ⇒ 这不是“待做的活”，是“已经做完的活”。** 2026-11-27 一夜连犯三次：派 `task-30`（`frame.h` 去 include `graph.h`）时，`runtime/frame_layout.h` 早已在 integration 里（`task-52` 的 `961fc03410`）；派 `task-73` 时那件事已经做完；派一条车道改 `cpp_types.cpp:593/603` 的 `memberCount == 0`，而 `:584-591` 早在 `10c9d41558` 就有 `members.empty()` 分支，那两行只在非空时执行 —— 是死代码。**车道两次当场拒绝并贴原文，第三次是我自己核出来的。**
  改法不是“下次记得”，而是把这一步变成**写在任务描述里的两件事**：① 判据命令 ② 那条命令在**基上**跑出来的原文读数。写不出 ② 就还没到派工的时机。判据若在基上成立，改派去问“它为什么已经是 0”（谁做的、覆盖了什么、还差哪一段），或者把判据换成**还没成立的那一条**。
  附带一条：**这条同样适用于“修一处看起来是缺陷的代码”** —— 先 `git log -S<符号>` 看那处最近被谁改过，再决定是补还是删；不然会把“已经修好留下的兼容分支”当成缺陷再修一遍。
  **第四次（同一夜，换了个形状）：前提提交根本不在基上。** 派一条活去改 `time.cml` / `process.cml` 的 `@effect` 散文，前提是另一条车道的 `ebc7f8fe96`（把 clock 改成“写”）已经进 integration —— 而它**只在本地 `lane/effect-audit`**，`origin/integration` 上 `process/module.cpp:52` 至今还是 `AccessMode::Read`。车道当场停手、给了三处证据，**没有硬做**；硬做的后果是生成物写“writes the clock”而同树的可执行声明是 Read，**文档开始说谎，比现状更坏**。
  ⇒ 于是这一步有两条命令，派工前都跑：`git merge-base --is-ancestor <前提提交> origin/integration`（exit 0 才能派）、以及判据命令本身在基上的读数。**“我以为它已经合了”不是读数；“它在某条支上”不是“它在基上”。**
  **第五、六、七次（同一夜，形状是“那条别人的活已经做完，我又派了一遍”）：**`task-100`（前提只在本地支）、`task-105`（`lane/console-rescue` 的换底与验收刚被另一条车道交回）、`task-72`（`feat.trans.cml` 两条早已被 `e095299875`/`1d8ca78c4e` 修掉并合进 integration，总账 `R-2026-11-26-24` 记着）。三次都有车道当场用读数挡住，零损失，但**三次都是我少跑了一步**。
  ⇒ 派工前现在是**三条命令**，缺一条就不派：
    ① 判据命令在 `origin/integration` 尖端跑一次（判据若已成立 ⇒ 不是待做的活）；
    ② `git merge-base --is-ancestor <那格的尖端/前提提交> origin/integration`，exit 0 才算已合；
    ③ `Select-String internal/backlog.md "task-<号>"`（或 R 编号）—— 总账里已有交回记录的，先读它再决定派不派。
  一条更省事的等价写法：`git log --oneline origin/integration --grep="<那格的主题词>"`，能搜到就说明事已经做完。

  **一条红记录必须写明它测的是哪棵树（2026-11-27）**：晋级红表若不带所测的 tip，“已经修好”与“还在红”就读不出来，读它的人只能重跑。那一夜一条车道量到 `feat.mm.capacity` 四条红，实际是**一个测试生成器**把返回类型写成冒号（`a76209bd22` 之前）留下的记录；它在 `065bfb1690` 与晋级 20 自己的 `28f74cab05` 上**都是 18/18 全绿**，两棵树里那四条与生成器逐字节相同。⇒ 写红表时同时写 tip；读红表时先看它记的是哪棵树，再决定“这是活，还是记录过期”。

  **第八次（2026-11-27 04:5x，同一条 `task-72`，被同一条车道第二次挡住）**：这一夜第十一批合并刚进（`065bfb1690`），我从**晋级位的红表清单**里看到 `feat.trans.cml` 那两条，就把它当新活派给了 `lane-editview-commit`；车道 25 分钟前报过“`1d8ca78c4e` + `e095299875` 都是祖先、新尖端复测 0 红”，我又派了一遍。**根子是我看的是“红表里有什么”，不是“这三条命令跑出来什么”** —— 红表是**过去某一刻**的读数，它不会因为修好了就自动把条目删掉。⇒ 改用这一条口令：**先把红表条目转成三条命令的输出，再决定它是不是活**；红表本身只是“去哪儿找候选”，不是判据。
  同期第二例（同一轮）：`task-75`（`facts.cpp` 的 `anchorOf` 不认草稿）—— `a56be34dcd`/`37ebd80bd0`/`34a61610f8` 都是祖先，`git grep anchorOf -- src` **零命中**（那个名字已不在树里，代码改成了 `viewOf` + `node.isDraft()`）。⇒ 派“修某处代码”之前先 `git grep <那个符号>`：**符号都不在了，活就不在了**。

  另：**局部成立的活也跟着这条走** —— 前提在别人未合的分支上时，正确做法是把这条活排在“那次合并之后”，而不是让车道在旧树上先把文档改了。**文档与可执行声明必须同树**，这是硬边界。

整理前的全文：`git show 5a0b93049^:internal/collab/rules.md` 之后各版（`git log -- internal/collab/rules.md`）。

**任务板的两个工具备注（2026-11-27，`D-1127-162`）**：
- `team_task_create` 的 `write_scopes` **只接受工作区相对路径**（传 `D:\Projects\...` 会被拒：`invalid workspace-relative write scope`）⇒ 写 `docs/reference`、`test/cases/modules/rename` 这种形式。
- 板子有 **256 条上限**，撞到就 `Team task limit 256 reached`、新派工建不出任务。**常态清理**（不等撞墙）：满足三条才删 —— ① 状态 `completed`；② `internal/backlog.md` 有对应行且**写着结果与提交**（没有就先补行，补不出就不删）；③ **不是今天建的**。`open`/`doing`/`blocked` 一律不动。删前把 id + 标题存 `internal/reports/2026-MM-DD-board-prune.txt`，删后报“删了几条、板上还剩几格”。
  查条件 ② 的便宜办法：`Select-String internal/backlog.md "task-<号>"`，再看同一行有没有 9–40 位 hex（有 sha 才算“写着提交”）。**只被“任务板固化为派工流程”那条总账行提到的任务不算** —— 那行的 sha 是它自己的提交，不是那些任务的结果。
- **删除归 Lead、留底一次列表写成（`D-1127-165`）**：`team_task_update` 的 `delete` **只允许该任务的原 owner 或 Team Lead**，DSH 工具层不改 ⇒ 车道删不动别人的任务，清理只能由协调者做。所以分工是：**车道每次列表取 10 条 completed、按 `id | 标题 | status | owner | revision` 一行一条写进 `internal/reports/2026-11-27-board-prune.md`（结果与提交在 git 与 backlog 里，留底只要能查回是哪条），提交并推 integration；协调者照那份 `id + r<n>` 清单连续删。** 代价的真相：不是“删”贵，而是**每删一条返回一整条任务转储（约 2.5–6k 字符）**，所以一轮能清的条数取决于上下文余量，报数时按实测报、不估。

**回执与 backlog 里贴原文前先遮密钥**：`ps` 命令行里的 `-e KEY=…`、`--token`、`api_key`、口令，一律先写成 `sk-[已隐去]`。2026-11-26 实例：构建机上一个挂了三天的一次性探针，其 `argv` 里带着明文 `KG_EXTRACT_LLM_API_KEY=sk-ws-…`，我在回执里贴了截断形式（未泄漏全文），随后把它作为**固定规矩**写进两条 skill 页。

---

## 基线口径：甲、乙、丙，以及"今天拿哪张表比"

**只有放行过 develop 的晋级表才是基线**，而且引用时必须点名**哪一张**表，不能写"对上一版""对基线"（上一版可能未放行，见 `D-1128-31`）。

- **今天的基线 = 73 表 141 名**：`internal/reports/2026-11-28-promotion-73-reds.tsv`（141 行 / 40 个 `plan_id`，两列 `plan_id` + 用例名，按 runner 写 `test_timings[]` 的原样）。它量的 tip 是 `cca900c611`，binary built `2026-11-28T11:37:45+08:00`（`tier fast`、`jobs 2`），`total 9919 / pass 9718 / fail 141 / skip 27 / known 33 / timedOut 0 / rerun 0`；与 72 表（141 名）逐名比 **甲 ∅ / 乙 ∅ / 丙 141**（逐名同一集合），`next_promotion_compares_against` 就是这张，`develop` 已快进 `0967afd6159a → cca900c611`。**74 的基线就是它** —— 路径、口径、以及"那条乙要按过渡重钉读"的说明写在 `internal/collab/baseline-74.md`。两条附注：pass 比 72 多 1、skip 少 1 **与红集无关**（`gpu.profile | device_region.nvm` 由 skip 变 pass，其余状态未变）；这张表**不覆盖**它读数期间到达的那 30 笔（25 笔碰 build 路径、5 个 merge），也不覆盖 `argp d3287fd4f4` 与 `tensor-pow-law a8925c2cd2`。
- **三个词只有一个定义，不按"好消息/坏消息"用**：
  - **甲 = 新增红**：旧表里**没有**、新表里**有**；
  - **乙 = 转绿**：旧表里**有**、新表里**没有**；
  - **丙 = 两边都红**：旧表、新表都有。
- **一句可自查的判据原话**（我写反过两次，防的就是它）：
  > 写"甲 N"之前，逐个名字去**旧表**里查 —— 查到任何一个，它就不是甲；写"乙 N"之前，逐个名字去**旧表**里查 —— 漏了任何一个，它就不是乙。**只有一件事能把甲乙写反：把"新增"读成"变好"。** 所以看到"甲"和"转绿"出现在同一句里，那句就是反的；看到"乙"和"新增"同句，同理。
- **乙不等于缺陷少了一条**：转绿可能是修好、可能是**过渡重钉**（断言被钉到新文本/新位置，而它断言的前提已撤回 —— 例见 `baseline-74.md`），也可能是用例被删。写"乙 N"时，N 条里凡不是"那条断言从红变 PASS"的，都要单独说一句它是什么。反过来也成立：**一条名字连着两轮都没进过乙，不等于它没动** —— 它可能一直红着、只是理由句换了（同一条用例改钉，红表上读不出来）。
- 比较按 **`plan_id` + 用例名** 逐名，不拿总数相减；表里没有的名字**不等于绿**（只等于"这张表量的那一刻不红"）；跨 tip 的两个表不能直接逐名比，先当"base 的差"（`references/pitfalls.md`「同一个绿还必须在同一个尖端上」）。

---

## 派工卡里的前提：一律标来源，动手前以车道实测为准

**一轮里连续四次同一失误（2026-11-27）**，起因完全相同：**我拿旧账的读数写新卡，把它写成"事实"**。

| 卡 | 我写的（抄来的） | 车道实测 |
|---|---|---|
| 板上计数 | 62 条 | 61（`task-22` 被算了两次） |
| `jvp` 分支缺陷 | "12 条红" | 7 条红 |
| 浮点打印 | "同一个 double、一边被截断" | 是两个相差 1 ulp 的 double（打印器截断不会恰好等于另一个 double 的最短往返） |
| 容差唯一一处 | 在 `diff-compare.mjs` | 在 `run-tests.mjs` 的 `ulp` 三函数，`diff-compare` 只是读取方 |

**规矩（三条）**
1. **来源必写**：卡里每个读数后面注明"抄自哪里、什么 sha/什么时候量"。抄来的读数是**线索**，不是判据。
2. **开工前核前提**：派工里点名"这几条前提先核，不一致先报再动手"。车道的 `camel-lane` skill 里有这条，卡里要显式引用，否则它默认照卡开工。
3. **推翻时不返工已有的绿**：前提被推翻只回退**依赖那一层**；已经成立的读数与已绿的用例保留。

**为什么这条重要**：这四次里有两次（板上计数、浮点前提）若按卡开工，**会把检查器的缺陷记到被检查的东西头上**——改的是不该改的地方，还会在文档或用例里留下"为了迁就一个错前提而写的解释"。车道的实测比我的记忆可靠，**因为它在树里跑过，而我在抄**。

**形态判据（省一次 CI）**：判断"是打印截断还是计算不同"看形状就够——打印器截断的输出，不会恰好等于另一个 double 的最短往返。

## 换底的两个坑：基线选错、笔数变少

换底（rebase 到 integration 尖端）之后要交"换底前后逐名比"。这两件事都在今晚各踩了一次，记下来。

**坑一：拿 rebase 的原尖端当"改前基线"是错的。** 那条枝落后 416 笔，原尖端上别人修的红、加的红都会算到这条枝头上，比出来的"新增红"没有意义。正确的对照是**在 integration 尖端建一次**（那正是 rebase 的底），与换底后的枝比：这才是"这条枝加了什么"。原尖端只有一个用途 —— `git range-diff`。

**坑二：rebase 让笔数变少不等于丢笔。** 9 笔变 5 笔，是因为 4 笔在上游已有等价补丁，`rebase` 正常跳过。判"丢没丢"的办法只有一条：**逐笔在 integration 上查同名提交**，查到就把"原几笔 → 新几笔对应哪一笔"列成对照表写进交回。不写这张表，半年后看这条枝的人只会看到"少了两笔"，然后开始怀疑 rebase 吃掉了东西 —— 而那时已经没人记得查过。

由此得一条通用的：**"读数前后比"里的"前"，永远是"这条活开始之前的那个能代表基线的状态"，不是"这条活开始之前它自己所在的那个位置"。** 两者在落后很多的枝上是不同的两棵树。

## 工作树里留着上个会话的 `rebase-merge`：先读、再 abort、别 `rm -fr`

`coord` 那棵树今晚出现过一个症状组合：`git status` 说 "interactive rebase in progress; onto 164245bb8f"，`git push` 一直被拒（non-fast-forward），`git rebase` 又说 "there is already a rebase-merge directory"。三个都指向同一件事：**上一个会话被强停时留下了一个没走完的 rebase**，而当前分支的 ref 还停在那次 rebase 的 `orig-head` 上。

处置顺序（这次生效的）：
1. `git rev-parse --git-dir` —— 工作树的 `.git` 是文件，`rebase-merge` 在 `D:/Projects/Camel/.git/worktrees/<名字>/rebase-merge`，不在树根
2. 读 `head-name`/`orig-head`/`onto`/`stopped-sha`/`message` —— 这五个文件就能说清"它在做什么、卡在哪一步"
3. `git rebase --abort` —— 回到 `orig-head`
4. 用 `git reflog` 找回自己真正最新的那个提交，`git reset --hard <sha>`，再按正常方式 rebase 到目标尖端

**不要 `rm -fr` 那个目录**：它里面 `message` 与 `stopped-sha` 是"停止原因"的唯一记录；`--abort` 会先读它们再清场，`rm -fr` 只会把它们丢掉，然后你会对着一个 ref 停错位置的分支猜。

一条伴随症状值得记：`pull --rebase` 在有残留 rebase 时**不报错、也不动**，看起来像成功。所以"pull 之后引用没变"不是远端没更新，可能是本地起不来 —— 判据是 `git rev-parse HEAD` 与 reflog，不是命令的沉默。

## 机器坑（2026-11-27 夜，三次现场）

**`-Plan` 只吃一个参数，多条用逗号。** 车道写 `-Plan test/plans/feat/trans test/plans/feat/compile`，被当成位置参数，报 `找不到接受自变量 'test/plans/feat/trans' 的位置参数` —— 而且它**退出得像"还在跑"**，两条构建就这样"发起"了半小时。正确写法 `-Plan 'test/plans/feat/trans,test/plans/feat/compile'`。**判据：日志里有 `BUILD_EXIT`/`[SUMMARY]` 才算跑过**；只有"已发起"这句话不算。

**日志"停住"不等于卡住：结果按 plan 块落盘。** promo54 预检的日志在 `[PLAN] feat.opt.fold_warning` 那三条 PASS 之后 4 分钟不动，看着像挂死；实际 `run 目录` 里已有 49 条完成、4 个 `child-cpu.mjs` 在跑。**判据是 run 目录的计数与宿主进程，不是日志尾部。** 反过来也成立：日志不长 ≠ 没进度。

**`starting` 记录不持令牌：判"排队是不是被别人占着"要读 holder 文件，不要读重叠清单（我按后者判错过一次）。** `HOST_OVERLAP_START` 里一条 `36844-20261127200107:starting` 在**开始与结束两份清单里都在**（别的 run 结束后会消失），我据此断言"一条本地已 kill 的残留运行在宿主侧占位、卡住全队"，是错的：把 `/tmp/camel-tokens/token-*.holder` 逐条读出来，24 枚全被**活运行**持有（`merge-seat-1` ×8、`bang-suffix` ×3、`editview-commit` ×2、`onnx-run` ×2、`cli-rework` ×4、`misc` ×4、`witness` ×1），`grep` 那次运行 id **无命中**，它不持令牌、没有持有者、不需要释放。
真正的瓶颈是**池子被活车道占满**：合并位那次排队 `wait 1,200.2 s`、构建只 `31.0 s` —— 排队 20 分钟、编 31 秒，这个比例说明等的是令牌，不是构建。
判据顺序：① `token-*.holder` 逐条（谁拿着、拿了几枚、什么时间拿的）② run 目录的 `run.json` ③ 最后才看重叠清单。**重叠清单是给人看的进度摘要，不是占用证据。**

**"读数一字不差"先查两棵树差什么。** promo54 预检与上一次晋级的四栏（9778/9535/182/28/33）**完全相同**，第一反应是"读到旧日志"。用 `git rev-list --count <base>..<tip>` = 16 笔 + `git diff --stat … -- src/ test/ scripts/ stdlib/` = 空 就排除了：那 16 笔只动 `internal/`，读数相同是**必然**。**同形读数先量"两棵树差什么"，再怀疑工具。**

## 今夜（2026-11-28）长出来的四条，都是"读数与文档"上的坑

**1. 生成的表要照"读它的工具的口径"生成，而文档要照"它说的是谁"改。**
`promotion-66-reds.tsv` 第一版是用运行日志的 `[PLAN]` 行生成的，那列是计划**声明的名字**（`compile.transforms`），而 `merge-batch` 读的是 runner 写进 `test_timings[].plan` 的**plan id**（`transforms`）⇒ 14 行键错，合并位每批报 14 条假甲。重建时**只从一次运行的 `summary.json` 里取它自己的 `(plan, test)` 成对值**，不猜、不归一。教训：**表给谁读，就按谁的口径生成**。
同一天的另一面：`docs/design/graph-editing/README.cn.md:90` 有人把设计页上的 `Draft<F>` 按"今天的代码"改回 `commit_of(d, f)`。设计页写的是**目标设计**（`Draft<F>` 是负责人 11-27 定的方向、`task-374` 正把代码做到那里），**现状写在 `docs/technical/**`、注释与提交正文里**。教训：**文档对照代码不一致时，先问"这页写的是目标还是现状"** —— 目标页不改，报给决策者。

**2. 只核 case 名会给出假吻合。**
有两个计划里有同名用例时，只比 case 名看起来"146/147 吻合"；按 `(plan, case)` 两键比才是 147/147。**判"甲"一律两键**；`D-1128-43` 那条"名表看得见什么、看不见什么"也是同一件事的两面。

**3. 枝底红不是表的错，是这条枝的账。**
`lane/editview-commit` 报"`feat/modules` 81 红里 39 条不在 66 表里，表过期了"。核法一句：`git merge-base --is-ancestor <枝底> origin/integration` —— 退出码 1 就说明枝底是**未合枝上的提交**，那 39 条是这条枝带出来的新红。**判之前先问"这个 sha 是不是 integration 的祖先"**；是，才谈"表过期"。

**4. 偶发红要修根因，不要写回 `flaky`。**
`fault_deep.prl_off` 三次现形（晋级绿 → 批 5 首趟红 → 下趟绿）。临时办法（`flaky` 字段 + 工具认它）只让闸门不响，**根因是引用比所有者活得久**（`OperatorCallSite` 在调用前取 `const ExecPlan &`、调用后才用），修法是持强引用，**语义一字未改**。修完 10 连绿、`flaky` 字段删除。教训：**`flaky` 是记账，不是通行证；账要说得出"哪一行"，说不出就别记账**。
同一族的另一条：**读的 12 分钟里 integration 又走了十几笔** ⇒ 车道的评分读数要带 `[provenance] tip`，进队前换底再读一次；两段读数不能混成一段。

**5. "能通过 checker"不是"能被 runtime 读"。**
`lane-block-hash` 把 `Sequence.elem_type` 写成只包一层：`TypeProto.Tensor` 的消息直接塞进 field 1 ⇒ 字节 `22 04 0a 02 08 01`。**`onnx.checker` 说 ok，`onnxruntime` 直接拒绝**：`Load model … failed: Unsuported type proto value case.` 正确形状要包两层：`22 06 0a 04 0a 02 08 01`。
教训：**落盘类读数必须两口径都过** —— `onnx.checker` 一次、ORT 真正加载并逐值跑一次；只过 checker 的"通过"是假绿。这条与 `D-1128-47`（设计页写目标、现状写别处）同族：**校验器说的"合法"与消费者说的"能读"不是一件事**。

**6. 一棵树只能有一个车道 —— 我把两条 lane 派进了同一棵 `editview-commit`。**
2026-11-28 07:1x：`lane-editview-a` 在 `D:\Projects\Camel-wt\editview-commit` 上做着 39 条二分的修复；我把 `lane-editview-commit` 也派进了**同一棵树**（它以为那是自己的）。对方的 `camel-remote` 跑一轮就 `git switch` 了分支并 `pushed lane/pass-decl-3`，前者的未提交改动**整个消失**（`fatal: cannot lock ref 'HEAD'`，`git status` 变空）。前者的第一反应是"有别人的 lane 乱跑"——**其实是我的派工错误**。
教训：**派工前先在 `git worktree list` 里核那棵树属于谁、当前在哪个枝上**；`spawn_teammate` 时写进派工文案的 cwd 与"工作树"必须是那一条 lane 自己的。**两条 lane 共用一棵树的代价不是冲突，是别人未提交的活凭空消失。**

**7. "两个都是指针，非空检查照样通过" —— 版面读反了也像加载成功。**
同一天第二条同族教训（`D-1128-57` 那条是 checker 与 runtime 不一致）。`lane-ssa-residue` 的报告：本树把 `OrtApiBase` 的两个成员顺序读反了（官方是 `GetApi` 在前、`GetVersionString` 在后），于是"拿 `GetVersionString` 当表、拿 `GetApi(22)` 当版本串函数"——**两者都是函数指针，非空检查全过**，所以"库能加载"一直是假读数；照原顺序调第一个真正的表条目（`CreateStatus`）直接把进程打死（`killed by a signal`，stdout/stderr 全空），改对顺序后同一段代码四步全答话。
判法：**接外部运行时/动态表的地方，"非空"不是加载成功的证据，必须取一个只有布局对了才读得出的东西**（版本串、首条目调用）当冒烟；并让错误分成"版面/加载错"与"模型被拒"两类，别混成一个崩溃。

**8. 晋级记录与 develop 的物理约束（2 号位实测，2026-11-28 07:2x）。**
`promotion-record.mjs` 要求 `record.tip == 推给 develop 的 sha`，而 record 提交必须在那个 sha **之上** ⇒ **"record 随 develop 一起推"物理上不可能**。实际走通的路径只有一条：
1. 先推 `develop` 到**被测量的那个 sha**（pre-push 靠"这个 tip 有 record"放行）；
2. 再把 record 与红表作为**单独一笔**落到 integration —— 而且是 `git merge --no-ff <record 提交>` + 提交信息带 `Lane-Reading: docs-only` 尾注（直推被拒两次：`a lane commit that went straight in` / `merge(s) without a Lane-Reading trailer`）。
漏做第 2 步的后果：`newestRedTable()` 仍选上一张表，下一趟的"甲"是拿旧尺子量的 —— 今晚 `promotion-67` 就这样漏过一次，是协调者手工补的。

**9. 在"枝被别的工作树占着"的树里提交，会造出悬空提交。**
`lane-arrangeable` 的两笔（代码 `cab8cec417`、卡 `9e0749733f`）在 `lane/task-229` 上找不到：它当时在 `cli-rework` 树里干活，而那棵树是 **detached HEAD**，`lane/task-229` 的枝却挂在 `value-ports` 上 ⇒ 提交只挂在游离头上，`reset --hard`/`switch` 一过就成了悬空对象，枝一格没动，交回形式上不成立。
**判据**：交回前用 `git branch --contains <sha>` 核一次；`git log -1` 看到的分支名不是它自己的枝，就说明在别人的树里提交。**修法**：在枝所在的那棵树里 `switch` 后重放（这次是 `reset --hard 9e0749733f`），别在两棵树之间搬提交。**记法**：交回 = 提交在 `lane/<名字>` 上 **且** `--contains` 有输出，两样都要报。

**9½. docs 推之前，**两张**生成表都要在要推的那棵树里重生成，并在合并提交上再 `--check` 一次（11-30 夜连犯两次）。**
`reports-index` 与 `coverage-table --tier fast` **不是同一件事**：新增一页，前者要加一行，后者要看**文件数与哈希**（页也是文件）⇒ 只重生成 index 就把尖推红了（`README.md: the page is not what the generator writes`、`coverage-table … files sha 不符`，两次都发生在 `04781b497a` 与 `35f64ddb70`）。正确顺序：`git checkout -B tmp origin/integration` → `merge --no-ff <docs 枝>` → **在 tmp 上跑 `node scripts/reports-index.mjs` 与 `node scripts/coverage-table.mjs --tier fast`**（有改动就 `git commit` 成合并的子提交）→ 两条 `--check` 都 rc 0 → `push tmp:refs/heads/integration`。**"我刚在别的尖上 check 过"不算**：合并提交的树才是被推的树。

**10. 台账提交也是推送，会和合并位抢锁。**
一晚上 `cannot lock ref 'refs/heads/integration'` 出现了三次，其中两次的原因是我在一刻钟里推了五笔台账（`D-1128-58` 回执、卡尾 step 7/8/9、nvm 比较卡、`D-1128-59` 回执）；合并位那边看到的是"远端每十分钟被推一次"。
**规矩**：合并位在推一批时，**协调者停推**，台账在本地攒着（`git status` 干净、提交可以留）；合并位推完（它报"推上了"或 `ls-remote` 回读变化）再落。合并位连被挡两次就停手报一声，别连推。

**11. 尺子是"已发表的红表"，不是上一轮的笔记。**
`lane-ssa-residue` 把"旧笔记里 onnx 家族 18 条"当成基数，于是把现在的 21 条读成"多了 3 条红"；对着 `2026-11-28-promotion-68-reds.tsv` 逐条核，那 3 条**本来就在表里**（是丙），而它以为"修绿"的那条（`reference_is_generated`）**根本不在表里**（是口径变化，不是修绿）。
**规矩**：判"新增 / 修绿"一律**只对 `newestRedTable()` 选中的那张表、按 `(plan, case)` 两键**；自己上一轮的名单只能当线索、不能当基数。交回里写"对 X 表：甲 N / 乙 N / 丙 N"，不要写"比上次少了几条"。

**12. `git cherry -v` 换底后仍全 `+` 是正常的。**
我一度让车道"换底后 `cherry -v` 应该变空、空了才算干净"，`lane-oper-shape-guard` 纠了我：`cherry -v` 列的是"目标里没有等价补丁的那些提交"，换底（`rebase`）不改变"这 4 笔在上游有没有等价物"⇒ 本来就该全 `+`。**换底干净的判据是**：`rebase` 无冲突、`git status --porcelain` 空、`git log --oneline` 里提交数对得上，**不是** `cherry` 变空。判删才用 `cherry`：`+0 / -N`（全 `-`）才等价、才可删。

**13. 任务板的例行清理：超过 230 张就清一次 `completed`。**
决策者 2026-11-28 定（`D-1128-62`，起因是 `team_task_create` 报 `Team task limit 256 reached`，派不出新卡）：板上总数**超过 230** 就清 `completed`，**只删 `completed`，`in_progress`/`pending`/`blocked` 一张不动**；**不用先列 id 给他** —— 卡的记录在 `internal/backlog.md` 与提交里，卡只是派活的把手。清的时候按 `team_task_list({status:"completed"})` 分页取 `id + revision`，逐张 `team_task_update({action:"delete", expected_revision})`。清到 230 以下即可继续派活；不要一次清空（每次删 20–30 张，观察两轮再说）。

**14. 「甲」的尺子必须是**同一份计划、同一个跑法**；68 表只是**fast 集合**的尺子。**
`lane-ssa-residue` 在整文件跑 `test/plans/feat/modules/onnx.plan.toml` 时得到三条红（`pass_export_equals_export_model`、`ort_core_slice`、`export_loop_for`），它们在已发布的 `2026-11-28-promotion-68-reds.tsv`（147 名）里**查不到** —— 但**不是它带来的**：那张表是按 `feat/modules` 的 fast 集合登记的，整文件运行还会启动**表外**的慢层/tier 条目。正确的判法是**同一份计划的改前/改后读数对账**：`150/119/30` → `150/118/31`，三条在改前改后都在红名单里，真正新增的只有 `export_unsupported_op`（31−30=1）。⇒ 凡"整文件跑出来的红"要判甲，先取改前读数；拿 68 表查不到就说"甲"是错的。

**15. 生成文件（`ast_hashes.txt`）在换底时的处理：冲突统一取一侧，重放完再一次重生成，单列一笔。**
26 笔重放撞在 `test/plans/feat/parse/golden/ast_hashes.txt` 上 —— 它没有语义可解。定法是：冲突时对这份文件统一 `git checkout --theirs`（rebase 里 `--theirs` = 被重放的那笔），**不逐笔看内容**；全部重放走完后 `-UpdateAstHashes` 一次、**单列一笔**（"golden: the AST record regenerated after the rebase onto `<sha>"，不 amend 进语义提交），再单跑 `feat/parse` 证明绿。

**16. 别用字符串替换去改 `verify_*` 的 JS 行。**
同一手法连坏三次（引号、反引号模板串、转义），每次都只坏"断言那一行"而读数本身是对的，浪费三轮。改法：**整块重写那个 `[[tests]]` 条目**，写完先单跑该用例再提交。

**17. 台账树的本地提交：不许 `reset --hard` 去对齐尖端，用 `rebase`。**
我把 `docs/backlog-sync` 上**未推**的台账提交（`53826b8f37`，三课）用 `git reset -q --hard origin/integration` 对齐尖端，那一笔就掉出了分支 —— 只能靠 `git reflog` 找回（`HEAD@{5}` 那条 `commit:`）再 `cherry-pick` 回来。**定法**：对齐尖端一律 `git rebase origin/integration`；真要 reset，先 `git log --oneline origin/integration..HEAD` 确认**没有**未推提交。恢复手法也记下：`git reflog` 找 `commit:` 那一行 → `git cat-file -t <sha>` 确认对象还在 → `git cherry-pick <sha>`。

**18. 判晋级死活：看 `oversight_readings` 的 `panel.running`，不看 `.log` 的 mtime。**
晋级 69 的远端 stdout 日志按块缓冲，`promo69-*.log` 曾连续 8 分钟停在 1749 行，而 `panel.running` 里一直有 `{worktree: promote, phase: plan, startedAt 08:19:01}`。我先拿日志 mtime 判"卡住"、又拿 `camel-gate-state\test-state.json` 的 mtime 判"活着"（那个文件是**令牌池**，别人跑也会更新它，**不证明这一轮在跑**）。⇒ 唯一可信的是 `panel.running` 里有没有这条 run、`phase` 是什么。日志只用来读 `[SUMMARY]`/`[PASS]` 原文。

**19. `git cherry` 的普查必须在换底之外、对完整 HEAD 做；`-AstOnly` 必须逗号一次传。**
`lane-ssa-residue` 在 rebase 进行中跑 `git cherry b250a0659b HEAD`，只数到已重放的 10 笔（`plus=10`），abort 之后才对完整 HEAD 得到 `plus=25 minus=0` —— 两个数会得出相反结论。另一条来自 `lane-enter-shape`：`-UpdateAstHashes -AstOnly 'a.cml,b.cml'` 的 `-AstOnly` 要**一次逗号传完**，重复传参会绑定失败。

**21. 任务板 id 与内部卡号是两套编号，永远不要混着写。**
`D-1128-64` ③：我在板上建了 `task-392`（删 `graph::commit_of`），而 `internal/collab/task-392-math-abs-l.md` 是另一件活（`math:abs_l`），决策者看到"task-392"立刻问"卡号别混"。板上 `task-N` 是 `team_task_create` 的顺序号，与 `internal/collab/task-N-*.md` **毫无关系**。**定法**：派工与回执里写"**板上** `task-N"或"**内部卡** `task-N-<slug>"，建卡时把"这是谁的哪一步"写进标题（如"这是 `task-374` 的一步"），并在接回里的第一行复述一遍。

**22. "`src/**` 零改动 ⇒ 不用跑整层"不等于"不用重录 AST"。**
`docs/notes6` 落地时合并位踩到（`seat-merge-1`，`db77af3b49`）：那枝 `src/**` 零改动，可它**改了 `test/cases/modules/rules/check_when.cml`、加了 `test/cases/modules/stdlib/abs_smallest_int.cml`** —— 两条都在 AST 记录里 ⇒ 首趟 `parse.frontend frontend.ast_record` 报甲（`recorded 04da6afb… now 4835f1d1…` / `missing … recorded -`）。按金标纪律"只读 check → `-UpdateAstHashes` → 只读 check"补 `4704 lines recorded, 2 added and 1 removed`，再 check `4704 file(s) checked, 0 stale`，单列一笔只动 `ast_hashes.txt`。
**判据分两件事**：判**要不要跑整层**看 `src/**`；判**要不要重录 AST**看有没有动 `src/**/*.cml`、`test/cases/**`、`docs/tutorial/examples/**`（三者任一都要看；`ast_hashes.txt` 收的是 `.cml` 内容哈希，含 `src/stdlib/**`，注释也参与）。**同一族第二次踩**：`opt-inline` 改了 `src/stdlib/opt.cml` ⇒ 下一批 `frontend.ast_record` 报 `mismatch src/stdlib/opt.cml recorded 8e30555972 now f1d50ae81a`。

**23. 派工里写的工作树路径不存在时，车道会落在主检出上 —— 派工前先核路径。**
`lane-oper-shape-guard` 接 `jvp` 那条活时，我写的树是 `D:\Projects\Camel-wt\op-guard`（**不存在**）；它 `Set-Location` 报错后，后续 `git switch -c lane/jvp-through-loop origin/integration` 落进了**主检出 `D:\Projects\Camel`**（会话默认目录），主树 HEAD 就此离开负责人位置，插件当场报 `main-checkout-touched` 并列出 3555 个"改动"（其实是换枝造成的文件差异，不是脏）。车道没动代码、没提交；恢复三行：`git -C <主树> switch --detach <原游离 sha>`、`git -C <主树> branch -D <误建的枝>`、再各报一次 `status` 与 `rev-parse --abbrev-ref HEAD`。
**教训**：① 派工里每条路径**先 `Test-Path`**，写错一个字就等于把活派进负责人的树；② 车道起手第一句应是"`cd <树>` 成功了吗"（`Set-Location` 失败**不中断** PowerShell 后续命令，所以错会静默传播）；③ 主检出那时的本地 `develop` 还比 `origin/develop` 多一笔 promotion-67 的 record 提交（`git cherry origin/integration develop` 给 `-`，内容已在 integration 里）—— 那种状态下主树不是"干净地停在 develop 上"，**先核等价、再 `reset --hard origin/develop` 对齐**，别直接快进。

**20. 一行级工具错误的例外用法（铁律 18 的实操）。**
`benchmarks/tools/grad_referee.py` 把计划给的 `--block-limit` 原样转给 camel，而 camel 只认 `--spaces block_mb=`（`src/tools/camel-cli/config.cpp:650/:823/:1239`）⇒ `unknown option`、4 条 slow 用例全红。改法唯一（目标写法由 CLI 自己规定），按铁律 18 例外我先改后报：`cmd += ["--spaces", f"block_mb={_block_limit_mb}"]`，当轮 `oversight_tell` 写明"改了哪一行、为什么只能这样改、不同意就回退"。**两笔缺一不可**：计划侧传裁判的参数名（`--block-limit`）与脚本侧传 camel 的参数名（`--spaces block_mb=`）是两个不同的接口，别把两笔当成重复。

**24. 判"这条红是谁的账"先换基线跑一遍，别先怀疑合并进来的枝。**
`cxx_isolation.inline_closure.by_cpp` 在合并位读出 `4/25`（期望 `4/26`），我第一反应是"哪条枝合进来把它带红了"。`lane-oper-shape-guard` 用同一语料（`bound_closures.cml`）在自己的两棵树上各跑一次就分开了：`lane/opt-inline @ bb25349c42`（基线 `8788cb501b`）= **26 绿**；`lane/nvm-int-compare @ 3f33b62591`（基线 `97e6bf8a47`，另含两笔与内联无关的提交）= **25**。两棵树唯一的差别是**基线** ⇒ 变化来自 `8788cb501b..97e6bf8a47` 之间的上游提交，与那两条枝都无关。
**定法**：判红归属先做"同一个语料、两个基线各跑一次"这一步（一次语料级读数，比二分便宜得多）；确认是基线差之后，先用 `git log <old>..<new> -- <相关路径>` 看那段里有没有人**动过那条路径**（零构建），再决定是"期望该跟改 + 写原因行"还是"转给动它的那条车道"。只有 `git log` 一条都没命中时才值得 `git bisect`（那是每发一次构建）。
另：`by_cpp` 一侧读的是 C++ 参考实现（`std::cxx::inline`），所以"枝让它红"与"改动造成"是两件事 —— 交回里要分开写。

**25. `provenance` 里带 `dirty: N files` 的读数不是读数。**
`lane-oper-shape-guard` 报"同语料两个数 26/25、怀疑内联器对执行宽度不可重入"，七跑（`-Jobs 1`×3、`8`×3、`4`×1，同一尖端）**全部 26** ⇒ 宽度无关、也不抖；翻回那次 25 的 `provenance`，写着 `dirty: 4089 files` —— 它建临时枝失败、`merge` 也失败，工作树留在半合状态，25 是**半合的树**读出来的。差一个节点就是这么来的。
**定法**：交回里凡引读数，必须贴完整 `[provenance]` 行（`tip` + `binary built` + `tier` + `dirty`/空），**`dirty` 非 0 的读数一律打回**（它测的不是任何一个提交）；同理，"临时枝建失败/merge 失败"之后**必须先 `git status` 核空再跑**，否则后续命令全跑在原枝上、还留下半合树。附带一条：建临时枝前先 `git branch --list '<name>*'`，撞名会让 `switch -c` 整条命令失败而后续命令照样执行。

**26. 车道会话的起点目录 = 它自己的工作树（`D-1128-89` 定的，从起点断掉"写进主检出"）。**
`D-1128-78`（`lane-oper-shape-guard` 写 `base.h`）与 `D-1128-86`（`lane-stdlib-reds` 写 `fusion_group_profile.py` + golden）是**两条不同车道撞上同一个起点问题**：会话默认目录继承协调者的 `D:\Projects\Camel`，任何相对路径（`.NET File`、`Set-Content`、`git checkout --`、编辑工具）都按**进程 cwd** 落到负责人的树里。纪律管不住下一条车道，所以从起点固定：
```
· 派卡/唤起子代理的**第一条命令**必须是目录断言，原文照抄（树存在的才派）：
    Set-Location D:\Projects\Camel-wt\<名>; [Environment]::CurrentDirectory = (Get-Location).Path
    Get-Location; [Environment]::CurrentDirectory; git rev-parse --abbrev-ref HEAD
  **三条读数不对就不开工**（`Set-Location` 失败不中断后续命令 —— 误派进主检出的那次就是这么静默传播的）
· 卡模板固定这一段（`camel-lane` skill 里也有同一句）：**工作树 + 目录断言 + 泄漏检测**
· 每写完一批：`git -C D:\Projects\Camel status --porcelain` **必须为空**；非空 = 有车道的写进了主检出，
  与本树 `status` 对照，内容对得上才 `git -C D:\Projects\Camel checkout -- <绝对路径>` 复原，对不上**不动、报协调者**
· 改写计划/用例的**脚本**一律显式给根：`scripts/camel-pass-nop-patch.mjs`、`camel-pass-scan.mjs` 的
  `root` 默认是 **`process.cwd()`** ⇒ 不带 `--root` 就会写到起点树；用它们时必须带绝对 `--root`
```
**限制（已报决策者）**：`spawn_teammate(name, description, prompt, context)` **没有 cwd 参数**，子代理会话继承协调者的起点目录；`subagent`/`subagent_fork` 有 `cwd` 但建出来的会话不能按 id 寻址、不能当车道。⇒ 协调者侧只能做到"第一条命令断言"，真正的结构性修复在插件侧（车道命令的 cwd 落在主检出时当场提醒或拒绝）。

**27. cd 不改 [Environment]::CurrentDirectory —— .NET 写文件必须绝对路径。**
今天三次写进主检出，第三次是我自己：脚本里写了 `cd D:\Projects\Camel-wt\coord`、`Get-Location` 也显示正确，但下一行 `[System.IO.File]::WriteAllText("internal\backlog.md", …)` **仍然写进了 `D:\Projects\Camel`**。原因只有一条：
PowerShell 的 Set-Location 只改 `$PWD`（PowerShell 自己的位置），不改 `[Environment]::CurrentDirectory`（进程工作目录）；.NET 的 `[System.IO.File]::*` 与按相对路径解析的任何非 PowerShell 代码用的是后者，而进程工作目录是**会话起点**（协调者与车道都继承 D:\Projects\Camel）。
更隐蔽的后果：**验证也会验证错** —— 我用 `ReadAllBytes("internal\backlog.md")` 数控制字符，读的是主检出那份（刚被我改好的），于是把"已修"当结论、把没修的那份提交了。
**规矩**：.NET / node / python 一切写文件**只用绝对路径**（先 `$tree = "D:\Projects\Camel-wt\<名>"` 再拼完整路径）；"验证刚才写的那份"也必须用同一个绝对路径；`.NET` 写之前先 `[Environment]::CurrentDirectory = (Get-Location).Path`（第 26 条的断言里已带，别省）。

## 读数要说实话：跑了哪几个计划，就对哪几个计划下结论（2026-11-28，`D-1128-98`）

**一句话**：车道的「甲 0」要写成「**跑了 `feat/compile` 与 `feat/transforms`，对 73 表，甲 0**」—— **把计划范围写进结论**。只跑了子集就只对子集下结论；整层读数是 `merge-batch` 的活，不是每条车道各跑一遍。

（表名跟着晋级走：今天最新的是 `2026-11-28-promotion-73-reds.tsv`，141 行 / 40 个 plan_id；写的时候照当天那张填，别抄这一句里的数字。）

（2026-11-30 起合并位读的是这一批碰到的计划与后端，整层与全部后端由晋级读；"合并位读整层"一句今天读作"晋级读整层"。）

**为什么不是"必须附整层"**：构建机今天负载 30–50，要求八条车道各跑一遍 fast 层 = 把闸门的活复制 N 遍。合并位读整层本来就是那道闸门，它今天正好抓到了东西。

**它抓到了什么**：两条车道（`lane/tensor-pow-law`、`lane/arg-parse-uaf-w`）各自交了「甲 0」，合并位一进整层就各带出**同一组 15 条表外红**（`compile.casts cast_target_type_expression.nvm` 等，根因是 `()` 单位类型被当成 `int`）。隔离实验：只合其中一条 ⇒ 整层 156 红、15 条表外；干净尖端同一计划 17/17 全绿。它们的读数**不是造假** —— 是只跑了自己那几层，表外红根本没进视野；错在**没写范围**，于是被读成整层。


**铁律 21 的来由（2026-11-28 下午）**：合并位一小时的八条队列没动。我给它压了三次队列（"七条""八条""第一批只做三条"），每次都只是**再加活**；真正的原因两件，都写在它的树上：① 它本地那个 `Merge lane/facts-version-key into integration`（`fa7fa230bb`）**从没推成功**；② 我 13:35 `interrupt_agent` 打断的那轮，**宿主侧 `run.sh` 还活着**、一直占着 `merge-seat-1` 的 checkout 锁，于是它 13:55/13:57 两次起批都是 `exit 4 checkout held by another run; nothing was pushed and no lane was dropped`。**清场**：按记录过的 PID 杀（动手前先确认其中没有 git 进程）、清完 `free=12 held=12`。**另记一处我判错的**：我一开始说它"树分叉"，核了才发现 `71272d01aa` 是 integration 的祖先 —— **是"本地有未推的合并提交 + 锁被占"，不是分叉**；结论对（那小时读数作废），理由错，照样要更正。

## 长读数的树轮转（2026-11-30 03:47 补，由 `task-509` 的复现读数引出）

工作树池会轮转：一条车道跑完长读数后回头看 `status` 时，树可能已经被别的车道切到另一条枝上。读数本身没错，但**要能证明跑的那一趟树没被中途换掉**：

- **超过 5 分钟的读数**（整层、全层、`-Tier all`、profile、soak）：**开跑与收尾各记一次 `git rev-parse HEAD` 与 `git status --porcelain` 原文**；
- 两次的 `HEAD` 不一致 ⇒ **这次读数作废、重跑**，不要用“跑完之后才换的”来解释——除非记录里有收尾那次 `HEAD`，且它与开跑相同；
- `[provenance] tree …/… | tip <sha>` 里的 `tip` 是**开跑时**的值，它不证明跑完时还是那棵树；
- 交付时把这两次记录与 `[provenance]` 放一起，读的人才不用猜。

**补（`lane-arrangeable` 抓到活例子后修正口径）**：判据是**“切枝的时点”**，不是“末态是否一致”。做法：开跑与收尾各记 `git rev-parse HEAD`；两次不同时，再看**该树 `git reflog` 里那次切枝的时间戳**与这次读数的**起止时间**——切枝在读数**结束之后** ⇒ 读数**有效**（`task-509` 的复现正是这种：开跑 `38829d9ef6`，收尾时树已被切到 `lane/doc-model-regen@438618a5d7`，读数仍然有效）；切枝落在读数**进行中** ⇒ 读数作废重跑。**只有“末态不同”就判作废，会把有效读数误杀。**

## 改本仓的整份文件：用 `edit`，不要用 `WriteAllLines`（2026-11-30 04:05 实测）

`.gitattributes` 是 `* text=auto eol=lf`，而本机 `core.autocrlf=true`：**整份重写会把行尾换掉**，`git diff --numstat` 立刻变成 `2870/3187`（几乎全文件），并且混进孤立 `\r` 之后，再按 `\n` 切分**会把两行并成一行**——我今天就这么把 `internal/backlog.md` 弄坏过一次（丢 331 行、其中含当晚未提交的六段读数），**恢复方式**：`git checkout HEAD -- <path>`，再把未提交的内容按原文重贴一遍（读数都在会话与交回里，重贴成本 < 追查成本）。

规则：① 改整份文件只用 `edit` 工具（它按字面替换、不动行尾）；② 确实要整份重写时，读进来先 `-replace "`r`n","`n"`，写回用 `UTF8Encoding($false)` + `"\n"`，写完立刻核 `git diff --numstat`（**只应是你真改的行数**）与 `CR` 计数（应为 0）；③ 见到 `--numstat` 的行数接近文件总行数，**先停下查行尾，别继续改内容**。