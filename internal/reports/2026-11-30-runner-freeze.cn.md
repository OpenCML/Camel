# 测试运行器"冻结"诊断（2026-11-30）

## 结论

运行器没有死锁。停在 1,167 条的是**有序打印器**，不是调度。带 `skip_unless` 的条目先跑探针、再入槽位队列，因此它在槽位队列里排在全部不带探针的条目之后。打印器必须按计划顺序输出，条目 4（`constant_fault_untaken.simplify_jit`）一直没有拿到槽位，它后面的所有结果就一直压着不打。条目 4 要等整轮其余几乎所有条目跑完才会执行。

全量 `--tier all` 有 16,336 条：这条要等约 15,000 条之后才轮到，所以看上去"20 分钟没有新结果"。当天那次"完成了全部 16,336 条但在 1,169 处停了很久"也是这样：它没有挂住，是到队尾才放行。

## 机制（run-tests.mjs，行号为 Camel-fsh-dev 当前树）

1. `executePlans` 里每个条目的 async 函数在 `entries` 循环中同时启动（约 5465 行起），不带探针的条目在第一个微任务里就进入 `slots.acquire`，全部在槽位队列里按序排好。
2. 带 `skip_unless` 且非串行的条目走 5509–5535 行的分支：先 `await probes.acquire(1)`、建临时目录、`await checkPrecondition(...)`（要起一个 `node have-native-jit.mjs`，几百毫秒到数秒），之后才在 5543 行 `await slots.acquire(tokens, priority)`。此时队列里已有成千上万的条目，`Slots.acquire`（997–1020 行）是先进先出，只有 `priority`（只给"依赖其他条目"的条目）才 `unshift`。
3. 所以探针条目被排到队尾。打印器 `drain`（5456 行起）按序输出，遇到未结算的条目 4 就停。别的条目照常运行、照常占令牌，但没有一行输出。

注释里写的"探针放在槽位之前，不占槽位"这个优化（5509 行注释）正是这里的来源：它把探针条目从队列前部挪到了队尾，而打印顺序仍按计划顺序。

## 实测（docker camel-lanes，develop 尖 ea778b18ec，`--camel /work/dm/eval/out/latest/bin/camel`，自己的 worktree `/work/dm/scratch-freeze`，令牌池 `/work/dm/scratch-freeze-pool3`，12 枚）

- 整个 `test/plans/feat/opt`（8 宽）：输出停在 `constant_fault_untaken.fold_simplify_fvm` 之后，之后 8 分钟没有新行。停住时：`process.getActiveResourcesInfo()` 里没有探针的 ChildProcess 句柄，8 个 Timeout 全是别的用例的；运行器 `S`/`do_epoll_wait`；`ps` 里正在跑的是排在后面的 `opt/effects`、`opt.e9` 等用例；`tmp/test/run-<pid>/` 下只有条目 4 的临时目录是 t=0 建的，其余都是新近建的。也就是别的用例一直在跑、只有条目 4 没动。
- 在我自己的 worktree 里加了日志：探针 `status=0, timedOut=false` 正常返回；随后 `enters slot queue: queued=194 free=0 index=124`（`fold_warning` + `generic` + `e9` 三个计划，4 宽，共 373 条）；`got slot: settled=356/373`，即队列几乎排空才轮到它。整轮 370.6 s。
- 同一组合只改一行（下面的修法）：`got slot: settled=0/373`，立刻拿到槽位，条目 4 不再卡住打印器。
- 单独跑 `fold_warning.plan.toml`（11 条）总是正常：队列短，几十秒内就轮到。这也说明为什么小范围、窄并行时看不到问题。

## 令牌池与探针无关

- 探针不经过 `host-case.sh`，不取令牌，不设 `CAMEL_TOKENS_COVERED`（`runProcess` 不带 `awaitReady`，且 `delete CAMEL_CASE_READY_FD`），所以池满不会拦住它。
- `host-case.sh` / `host-tokens.sh run-quiet` / `CAMEL_CASE_READY_FD` 的行为我核对了，没发现问题；就绪管道在令牌拿到后写一字节并关闭，计时从那里开始。
- 令牌等待本身没有运行器侧的超时（`armTimer` 要等就绪字节，`run-tests.mjs` 1160 行起），只受 `CAMEL_TOKEN_WAIT_S`（默认 1800 s）约束。池满时 8 个槽位上的用例都在 bash 里 `sleep` 轮询，进程 0% CPU，这与"子进程 0% CPU、池 24/24"的观察吻合，但这是令牌被别的车道占满时的正常排队，不是本问题的原因，只是让停滞更难分辨。
- 容器里 `/proc/locks` 看不到令牌的 flock（`host-tokens.sh show` 恒为 held=0，而 `flock -n` 证明锁确实被持有）；我的仿真靠 flock 本身限流，`show` 的读数在这个容器里不可信。构建机上池读数 24/24 是可信的。

## 没能解释的

- "4 宽那次 259 ms 就越过同一位置"：按上面的机制，只要队列里有成千上万条，条目 4 就排在后面；我没有那次运行的范围，推测是选择范围很窄（队列短）。未验证。
- "take-up-to 8 等 12 分钟只拿到 1 个"：8 宽的全量跑 + 其他车道占着令牌，池确实一直是满的；这与本问题无关，我没有单独证据。

## 顺带发现的另一处缺陷（不是这次停滞的原因）

`checkPrecondition`（约 2376 行）的环境是 `{ ...process.env, CAMEL_TEST_TMPDIR }`，不带 `CAMEL_HOME`；`have-native-jit.mjs` 在 `CAMEL_HOME` 缺省时读 `<树>/out/latest`，不读 `--camel` 指定的安装。我的第一次仿真里 `--camel` 指向 `/work/dm/eval/out/latest/bin/camel`，探针却在问 `/work/Camel/out/latest/bin/camel`（另一个构建），结果探针说"两种读数都没有"，用例被跳过。探针问的是别的构建，会给出错误的跳过/运行判断。修法：给探针环境加 `CAMEL_HOME: camelInstall(options)`（`checkPrecondition` 目前没有 `options` 参数，需要传进去）。

## 最小修法（不应用）

`test/tools/run-tests.mjs:5543`，把

```js
await slots.acquire(tokens, priority)
```

改为

```js
await slots.acquire(tokens, priority || wantsProbe)
```

含义：已经做过探针的条目到槽位队列时插队到队首（`Slots.acquire` 的 `priority` 分支 `unshift`），因为它已经为探针让出了一次排队，不该再排到全部条目之后。已在 `/work/dm/scratch-freeze` 验证（见上，`settled=356/373` 变成 `settled=0/373`）。多个探针条目之间次序会倒过来，但都只在队首附近，打印器仍能很快放行。

更彻底的做法是让探针条目在 t=0 就按计划位置排进队列、拿到位置后在槽位里跑探针；这会收回"探针不占槽位"的收益（5509 行注释测过 4–17 秒/条），所以不推荐作为最小修法。

## 现场与清理

- 复现用的 worktree：`/work/dm/scratch-freeze`（`test/tools/run-tests.mjs` 里有我的日志和上面那一行改动，未提交；原文件备份在 `/work/dm/scratch-freeze-run-tests.orig`）。令牌池目录 `/work/dm/scratch-freeze-pool`、`-pool2`、`-pool3`，日志 `/work/dm/scratch-freeze-run{2,3,4}.log`、`scratch-freeze-run4-before.log`。
- 我起的运行器与占令牌的 `sleep` 都已结束。`/work/dm/eval` 未写入。Camel-fsh-dev 的受跟踪文件未改动，本报告未提交。
- 容器里有若干早先遗留的僵尸 `camel.real`（ppid 1，容器的 init 不回收），不是我起的，也与本问题无关，未处理。
