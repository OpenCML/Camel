# 推送闸与推送六时刻：交接（A/B/C 三件的状态，B 仍缺宿主读数）

这一页只说一条车道的一件事：把**从工作站推到 staging 的那一步**装上机器级闸、并把一次推送的六个时刻记下来。
代码已经写在枝上、两笔本地提交、判据里的本地部分全绿；**B 的宿主读数还没取**（构建机冻结），这是这页存在的主要理由。

## 出发点与现状

- 工作树 `D:\Projects\Camel-wt\board-archive`，枝 `lane/release-0-3-0-build-slots-push-gate`，尖 `0f387ca5f7`。
- 基于 `origin/integration` 尖 `4eeced5db0` 起，两笔本地提交（`e3ba3e4e5b` 闸 + 表项，`0f387ca5f7` 六时刻记账），`porcelain` 0，**未推**。
- 为什么另起一条枝而不是往旧枝加：那条旧枝的内容已经在这批合并里，不能再往里加提交；工作树里另一条枝的原提交保持不动。

## A · 机器级三 permit 推送闸（完成）

**它挡什么**：每条车道的 run 都从**自己的工作站**推 staging，而构建与计划是在宿主上排队的；十几条车道同时开工就同时到达同一个仓库，宿主的分钟花在收树上。
闸只包 `Sync-StagingIntegration` 与那一次 `git push`（含它唯一的一次 5 秒重试），构建、测试、install 一律不进闸。

**怎么挡**：三个命名互斥体 `camel-push-gate-0..2`（`internal/tools/camel-push-gate.ps1`）。
到达时 `WaitOne(0)` 轮转取第一个空闲的；三个都忙时 `WaitAny` 等全部，等超过 1 秒打一次
`[camel-remote] push gate: waiting, all 3 busy`，没有二级心跳。取到打 `[camel-remote] push gate: permit <n>`。
用互斥体而不用锁文件：持锁进程死了内核自己释放，锁文件要人来删。

**自检**：`internal/tools/camel-push-gate.test.ps1`，六个真 pwsh 子进程在同一 go 文件放行、各记进出时间，读数原文：

```
contenders: 6, acquired 6, max inside 3 (limit 3), permits 0,1,2
workers that announced a wait: 3 of 6
lone run: permit 0 in 69 ms
7 checks, 0 failed
```

单跑一条车道不加等待（`permit 0` 立即拿到），这是闸不能伤到日常单跑的那条界。

## C · 一次推送的六个时刻（完成）

**为什么记**：一次推送慢，事后只有一个 `transfer <秒>` 的数，说不出慢在哪一段。六个时刻在推送进行时写下，每行一次 flush，
所以挂住、超时或被杀的推送会留下一个文件，**最后一行就是它到过的最后一个时刻**。

**六个时刻**（`internal/tools/camel-staging-push-phases.ps1`）：

| 时刻 | 什么时候写 |
|---|---|
| `gate` | 取到 permit，计时从这一刻开始 |
| `ssh` | 传输层启动了 ssh 命令 |
| `receive-pack` | 该 ssh 命令行里带的远端命令（`git-receive-pack`）被启动 |
| `advertisement` | 远端 ref 广告的结束包（`0000`）被读到 |
| `pack-start` | 客户端自己的命令段 flush 发出（`push> 0000`），从此在走 pack |
| `end` | 推送返回，带退出码 |

`pack-start` 存在的理由就是分开两种慢：**停在 `advertisement` 之后没有 `pack-start`** 是广告之后、包之前；**有 `pack-start` 没有 `end`** 是包传输里。

**落在哪**：先写本地 `<stateDir>/staging-push-<runid>.phases`（增量 flush），推送返回后**在释放 permit 之后**再 scp 一份到
`/tmp/camel-remote-<tree>-<runid>/staging-push.phases`；stdout 一行摘要：

```
[camel-remote] staging push phases: gate=… ssh=… receive-pack=… advertisement=… pack-start=… end=… (+N.N s)
```

复制失败只打一行说明、保留本地文件，不让记账把一趟 run 弄红。

**限度（写进文件头，也写进本页）**：`ssh`/`receive-pack`/`advertisement`/`pack-start` 都是**客户端**的时刻（git 自己的 trace 与 packet 行），
**不是宿主时间**，也**不指因果**——一次慢推卡在哪一段是下一次推的读数来回答，不是这一笔提交。

**推送行为没变**：参数不变、仍是一次重试；trace 变量只作用那一个 git 子进程、用完还原；trace/packet 行从失败消息保留的文本里滤掉。

**自检**：`internal/tools/camel-staging-push-phases.test.ps1`，按 git 打印的顺序喂 trace 行、读回文件内容：`18 checks, 0 failed`。
覆盖六时刻各一次且有序、时间戳单调、`pack-start` 在 `advertisement` 之后、`end` 最后、桩停在中途时文件停在那一刻且无 `end`、
trace 不渗进失败消息、复制失败只说不抛。**它不覆盖**"真推是否真产出这些 trace 行"——那要一条真推的读数。

## B · `node-kind-switch` 进检查表（差宿主读数）

**已做**：`internal/tools/camel-remote.ps1` 的 `$checkers` 报告段加了一行
`'node-kind-switch'`：`scripts/check-node-kind-switch.mjs --compile-commands build/compile_commands.json`，`reportOnly = $true`，
`findings` 取 checker 自己的 `guard-count: check-node-kind-switch <n>`。它读的是编译器 AST（不是文本模式），所以限定符、别名、`using enum` 算同一个分支，页面里的代码块不算分支。

**为什么算报告行**：它的读数是"有多少个 switch 覆盖了存下来的节点类型"，不是"这一趟该不该红"。判据是它自己的数往下走，不是把 run 判红。

**没有 build 目录时**（`build/compile_commands.json` 不存在，代码路径已核、未跑）：checker 在 `scripts/check-node-kind-switch.mjs:277` 走 `die(...)`，
打印 `check-node-kind-switch: cannot read the compile commands at build/compile_commands.json (…)` 后 `process.exit(2)`；
表里它是 `reportOnly`，所以 `camel-remote.ps1:7113` 打的是
`  node-kind-switch exit 2 (report only: does not decide the run)`，`N failed` 只数 `decides` 的红（`:7106`），
`summary.json` 的 `checks[]` 里记 `decides=false`；因为没有 `guard-count` 行，行上**没有数**（不是 0）。
脚本头 `:55-57` 写明"红 checker 不进 run 的退出码"。三种退出码要分清：缺库 **2**、`--enforce` 下真命中 **1**、正常 **0**。

**缺的读数（接管的人第一步做这个）**：构建机放开后，在有 `build/` 的树上跑一次

```powershell
pwsh -NoProfile -File internal\tools\camel-remote.ps1 -Path <树> -Check node-kind-switch
```

贴三样原文：`[camel-remote] running N checker(s) on <host>`、`  node-kind-switch exit N …`、`guard-count: check-node-kind-switch <n>`。
**不要**为这条读数专门真推一次树；`-Check` 本身不验推送。**也不要**单独为"无 build 目录"占构建机时段——上面的代码路径就是那一情形的交代。

## 合并时要看的

- 两个自检都已登记进 `test/plans/feat/tools/selfchecks.plan.toml`（`selfchecks.camel_push_gate`、`selfchecks.camel_staging_push_phases`），
  `test/selection/coverage-table.json` 随之重算（**生成物，不是手改**），`--check` 绿。
- 本地核过的：四个 `.ps1` 的 `Parser::ParseFile` 0 errors；`plan-inventory` 的问题集里没有这两个自检；`check-process-traces` 命中数未因这笔变化。
- 真推之后要做的一件事：把本地 `staging-push-*.phases` 与宿主 `/tmp/camel-remote-<tree>-<runid>/staging-push.phases` 对照，
  给 `advertisement`→`pack-start` 的间隙与六个时刻的实际值——这是这条线唯一还没被回答的问题。