# 构建机令牌池：规格

本页写令牌池对调用者的保证。实现只有一份：`internal/tools/token-pool/pool.mjs`；所有调用者执行的命令是 `internal/tools/host-tokens.sh`（薄壳）；每条保证在 `pool.mjs` 旁的 `pool.test.mjs` 里有对应检查（`bash internal/tools/host-tokens.sh self-test`）。本页与代码不一致时，以本页为准并按缺陷处理。

## 1 池子是什么

- **一张令牌是一个核。** 池大小 `S` 是 `CAMEL_TOKENS`，没给时是 `max(1, nproc − 2)`（留两个核给 git、ssh 和系统）。
- **持有者是一个进程**，以「pid + 启动时刻」认定（`/proc/<pid>/stat` 第 22 项）。持有者活着，令牌就在它手里；它不在了，令牌就回到池里。
- **没有常驻进程。** 每次调用都读同一份状态、用同一个函数推进、原子地提交。池的正确性不依赖任何一个进程活着。

## 2 状态与并发

- 状态在 `$CAMEL_TOKEN_DIR/state/`（默认 `/tmp/camel-tokens/state/`），文件 `s-<序号>.json`，序号最大且可读的那份就是当前状态。
- **一次推进**：读当前状态 → 回收（§3）→ 按队发放（§6）→ 本次调用自己的改动（排队、撤票、增长、归还）→ 再按队发放 → 有变化就提交。
- **提交**：把写好的完整临时文件硬链接成 `s-<n+1>.json`。链接是原子的：要么整份出现，要么因序号已被别人占用而失败；失败者重读、重做。不加锁，所以任何时刻被杀都不会留下半份状态或没人释放的锁。
- 保留最近 16 份状态；死掉的写者留下的临时文件随下一次提交清掉。
- 最新文件读不出来（不应发生）时，取能读的最新一份，下一次提交仍接在最大序号之后，`show` 报告警。状态格式比本实现新时拒绝（退出 2），不猜。

## 3 持有者与回收

- **发给谁**：`run`、`run-quiet`、`take-up-to` 把令牌发给薄壳自己的进程，薄壳随后 `exec` 成命令，pid 与启动时刻不变，所以令牌恰好跟着命令走；`lease` 和 `take` 发给它们自己。
- **判活**：`/proc/<pid>/stat` 存在、启动时刻与记录相同、状态不是 Z/X。pid 被别的进程复用不算活；僵尸不算活。
- **回收**：任何一次推进都先删去死掉的持有者和死掉的排队票。所以 `show` 看到的永远是活着的持有者；持有进程退出、崩溃、被 SIGKILL 后，令牌在下一次推进时回来——有人在等时最迟一个轮询间隔（`CAMEL_TOKEN_POLL_MS`，默认 1000 ms；提交时立即唤醒等待者）。
- **没有无主令牌**：令牌只以「某条持有记录的张数」存在，每条记录都有 pid、启动时刻、类、lane、用途。被占着却说不出是谁的令牌在这个模型里不存在。
- 令牌属于被发放的那个进程，不属于它的后代：它退出后留下的子孙不再占令牌。
- **池不杀任何进程，但点名持有太久的活进程**：一个进程持有令牌超过 `CAMEL_TOKEN_HOLD_ALARM_S`（3 h；funnel 类 `CAMEL_TOKEN_HOLD_ALARM_FUNNEL_S`，6 h），`show` 的 `status:` 行列出它，`alarm:` 行为它发一条（§10），写明 pid、lane、类、张数、已持有多久。结束它是运行器与协调者的事。

## 4 有效容量

```
C = clamp( S − round( max(0, L1 − P) ),  min(F, S),  S )
```

- `L1`：一分钟负载（`/proc/loadavg` 第一项）。
- `P`：池自己的持有数按内核算一分钟负载的同一方式平均（时间常数 60 s）。`L1 − P` 是池外的工作，四舍五入到整核。池刚发出去的活还没进 `L1`、也还没进 `P`；池刚收回的活还留在 `L1` 里、也还留在 `P` 里——两边同步，所以既不会把自己刚结束的活当成外部负载压低容量，也不会把外部负载当成自己的。
- `F`：下限，`CAMEL_TOKEN_CAPACITY_FLOOR`，默认 8。
- **容量只限制新发放**；已发出去的令牌不收回。
- 外部负载把容量压到下限是一种**状态**：`show` 的 `status:` 行写明容量、负载、外部核数与「在下限」，它不是告警（§10）。

## 5 票类、排序与份额

票类（`CAMEL_TOKEN_CLASS`）：`funnel`（合并位与晋级，所有车道都在等它）、`build`、`test`（默认）、`batch`。所有类都以 nice 0 运行：池决定何时开始，不决定跑多快。

队列按「有效类，到达序」排序：

- **老化**：非 funnel 票每等 `CAMEL_TOKEN_AGE_S`（300 s）提一级，最高提到 build，永不提到 funnel。
- **funnel 优先**：funnel 类持有数低于份额 `H′` 时，funnel 票排在最前；达到或超过份额时与 build 同级，按到达序。
- **预留**：funnel 以外的各类合计最多持有 `C − R′`；预留的 `R′` 只发给 funnel。
- **build 上限**：一张 build 票最多得 `B′`。

份额与预留按满容量命名、按当前容量折算（它们是「机器此刻能承担的」的一部分，而不是池大小的一部分）：

| 量 | 命名（满容量时） | 默认 | 当前容量 `C` 下 |
|---|---|---|---|
| funnel 份额 | `CAMEL_TOKEN_FUNNEL_SHARE` = H | ⌊S/2⌋，至少 1；0 即取消 funnel 优先 | `H′ = max(1, ⌊H·C/S⌋)` |
| funnel 预留 | `CAMEL_TOKEN_FUNNEL_RESERVE` = R | ⌊S/3⌋，至少 1，至多 S−1；0 即取消 | `R′ = min(C−1, ⌊R·C/S⌋)` |
| build 单票上限 | `CAMEL_TOKEN_BUILD_MAX` = B | ⌊S/3⌋，至少 1 | `B′ = max(1, ⌊B·C/S⌋)` |

`C = S` 时三者就是命名的值；`R′ ≤ C − 1` 保证其他类合计至少能持有 1 张。

## 6 发放

每次推进按序处理队列：

- **队首可给数** `g` = `C − 已持有`；队首不是 funnel 时再与 `(C − R′) − 非 funnel 已持有` 取小。旧池在同一目录下仍持有的令牌算进「已持有」（§11）。
- **`g ≥ 1` 就发**：发 `min(要的数, g)`，出队，接着看下一张。要的数先截到 `S`（超出时 stderr 说 `[tokens] width N > pool S: using S`），build 票再截到 `B′`。
- **`g < 1` 就停**：排在后面的票不越过它。唯一例外：队首被「非 funnel 上限」挡住时，后面的 funnel 票可以只从预留里拿（拿完 funnel 持有仍 ≤ `R′`）——那部分是被挡住的票本来就用不到的。
- **增长**（只有 lease 的 `grow`）：队里没有票时才给，最多 `min(要的数, g)`，build 类的持有总数不超过 `B′`；有人排队时一张也不给。

**取舍：要的数大于当前可给时，按 upto 先给能给的、窄着跑，而不是把要的数截到容量再等整份。**

- 截到容量再等整份：队首要 `C`（例如下限 8 时要 8）就得等所有其他持有者走完；严格按队时，等待期间空着的核谁也用不上，后面的小票全被堵住（今天的事故正是这个形状）；允许小票插队，队首又可能永远凑不齐。两头都保证不了「后面的票拿得到」与「队首拿得到」同时成立。
- upto：队首只要有 1 张余量就开跑，后面的票在它之后照样按队拿；机器不会因为一张宽票而空着。代价是拥挤时一趟运行可能窄着跑；lease 用 `grow` 在没人排队时长回自己要的宽度（§8），所以窄只发生在确实有人在等的时候。
- 机器空闲（`g ≥ 要的数`）时两者相同：整份发放。

**例外：整宽票。** 设了 `CAMEL_TOKEN_WHOLE=1` 的请求要的是整宽：一次发整份 `W`（要的数，build 截到 `B′` 之后），否则不发。给计时且要互相比较的读数用——宽度本身是被测的条件；`camel-remote.ps1 -WholeWidth` 只给计划那一步（运行器的租约）打开它，构建宽度探测、检查器、逐编译令牌照旧。默认不开，funnel 也不默认。设 `M` 为这张票的类此刻最多能持有的数（funnel 为 `C`，其他类为 `C − R′`）：

- **`W ≤ M`、但 `g < W`：占住队首。** 与「`g < 1` 就停」同样处理：排在后面的票都不发（队首被非 funnel 上限挡住时，后面的 funnel 票照样只能从预留里拿，那部分它用不到），等持有者走到 `g ≥ W` 时一次发整份。不需要把令牌扣着空等：池子代它发放，后面的票本来就越不过它。
- **`W > M`：让出队首。** 此刻的容量装不下它，占着队首只会把整个队列堵住而它自己也拿不到；它保留排队位置继续等，后面的票照常发。容量回升到 `M ≥ W` 时它按自己的位置重新参与；等满 `CAMEL_TOKEN_WAIT_S` 仍未发放就撤票退出 6（运行记 notoken）。
- 整宽的租约拿到的就是它要的宽度，之后不增长；尾部归还照旧。

## 7 有限时间内拿到令牌

**前提**：（A1）每个持有者在有限时间内结束（命令跑完或进程不在；lease 见 §8 的三种结束）；（A2）每张票的等待者在等待期间每个轮询间隔推进一次状态（等待者自己就是这样做的，§10 的告警报告这一条不成立的情形）。

**保证**：每张活着的票，在有限时间内拿到至少 1 张令牌，或在它自己的等待上限处退出。

**理由**：

1. 一张非 funnel 票至多等两个老化步长（600 s）就到 build 级；此后排在它前面的只有到达更早的 build 级票，以及 funnel 持有数低于份额 `H′` 时的 funnel 票。
2. 到达更早的票是有限个，它们被发放后（按 A1）在有限时间内结束，不会再回到它前面。
3. funnel 票凭优先插到前面，只发生在 funnel 持有 `< H′` 时；每次发放都使 funnel 持有增加。按队首 upto 发放时，一次就可能把余量全给 funnel；funnel 持有达到 `H′` 后，新的 funnel 票与它同级、排在它后面。所以 funnel 不可能无限次插队而不使它成为队首。
4. 它成为队首后，严格按队意味着没有新票再被发放在它之前（只从预留里给 funnel 的那部分不减少它的可给数），已有持有者按 A1 陆续结束，可给数最终 ≥ 1（`C ≥ min(F, S) ≥ 1`，且非 funnel 上限 `C − R′ ≥ 1`），于是发给它。
5. 死掉的持有者与等待者按 §3 在下一次推进时移出，不构成阻塞。

**整宽票（§6 例外）**：

- 对排在整宽票后面的票，保证不变：整宽票只在 `W ≤ M` 时占队首；占队首期间没有新票被发放在它前面，已有持有者按 A1 陆续结束，`g` 最终达到 `W`（`W ≤ M` 时容量能装下它），于是它被发放、队首让给下一张——或者容量先跌到 `M < W`，它立刻让出队首。两种情形下，它挡住后面的时间都以在场持有者的结束为界，加上它自己的等待上限。`W > M` 时它不挡任何票。
- 对整宽票自己，保证换成：**容量在足够长的时间里装得下 `W` 时，它在有限时间内拿到整份；否则在等待上限处退出 6。** 外部负载持续把容量压在 `W` 以下时，整宽读数本来就无从比较，退出 6 是如实的回答。

`pool.test.mjs` 用随机负载、随机到达与随机持有时长模拟各类混合（含两成整宽票），并在每一步检查「队首有余量却没被发放」从不出现、整宽票从不被发一部分、发放从不超出容量与上限、到达停止后每张票都被发放；另有「funnel 需求持续超过整个容量」时 test 票在两个老化步长内被发放的检查。

## 8 一趟运行：租约、宽度与覆盖

- **一趟运行一个租约**：`test/tools/run-tests.mjs` 在设了 `CAMEL_TOKEN_DIR` 时启动一个 `host-tokens.sh lease`，整趟运行只经它拿令牌；用例本身不拿，以 `CAMEL_TOKENS_COVERED=1` 运行。
- **宽度**：租约要 `min(--jobs, 剩余用例所需许可) × coresPerJob`（GPU 用例每个算 2 核，`CAMEL_TOKEN_CORES_PER_JOB`），截到 `S`。池按 §6 发放 `min(要的数, g)`。运行在尾部把剩余用例用不上的令牌即时还回（`drop`）；它只向自己要过的宽度增长，且永不长回尾部已经还掉的宽度；池只在无人排队时给增长。运行的构建阶段宽度不超过这趟运行的 `-Jobs`（`camel-remote.ps1`）。
- **协议**（每行一个请求，每个请求一行回答）：

| 请求 | 回答 |
|---|---|
| （启动） | `ready` |
| `hold [N]` | `held H 0 WAIT_MS`（H 为本租约此刻持有总数，0 是 nice）；等待到上限：`none WAIT_MS`；处在覆盖下：`covered` |
| `grow N` | `held H`（不等待；有人排队或没余量时 H 不变） |
| `drop N` | `held H` |
| `state` | `state H FREE QUEUED HOLDERS POOL`：FREE 为此刻能发给本租约的数，QUEUED 为其他排队进程数，HOLDERS 为持有进程数（含自己），POOL 为 `S` |
| `quit` | 归还全部，退出 0 |

- **租约结束的三种方式**，都把令牌全部还回：标准输入结束（运行者死了）；`CAMEL_LEASE_SILENCE_S`（60 s）内没有一行请求（运行者卡住）；收到 TERM/INT/HUP。被 SIGKILL 时按 §3 回收。`hold` 等待中运行者走掉，租约撤票并退出。
- **覆盖**：设了 `CAMEL_TOKENS_COVERED=1` 的请求，若其祖先链上有持有者，或有某个租约的发起者（租约进程的父进程）在其祖先链上，则什么也不拿：`run`/`run-quiet` 直接执行，`take-up-to` 以 `CAMEL_TOKENS_HELD`（不超过所要）为宽度，`lease` 回答 `covered`。声称覆盖而链上没有持有者：在 stderr 说 `COVERED was claimed and is not true`，照常自己拿，且不把这个声称传给命令。被覆盖的请求不排队，所以「持有者的后代等池」这种持有并等待不会发生。

## 9 等待与超时

- 等待上限 `CAMEL_TOKEN_WAIT_S`，默认 300 s（`camel-remote.ps1 -SlotWaitSeconds` 传来的就是它）。到上限仍没拿到：撤票（同一次推进里若恰好被发放，以发放为准），stderr 一行 `host-tokens: no N token(s) of S within W s ...` 加一行当时的状态，退出 **6**；lease 回答 `none WAIT_MS`，并在 `issue.log` 记一行 `granted=0`。6 的意思是「什么也没测」，不是红（1），也不是请求有误（2）。
- 排队时（非静默）先说一行、之后每 30 s 说一行 `host-tokens: waiting for a token: ...`，写到 `CAMEL_TOKEN_NOTE_FILE`（若给了）否则 stderr；`CAMEL_TOKEN_QUIET=1`、`run-quiet` 与 lease 不说。
- **自检不依赖生产默认值**：`pool.test.mjs` 发出的每个请求都带自己的短等待（默认 5 s，等超时的检查用 1 s），并以「无论环境里的 `CAMEL_TOKEN_WAIT_S` 是多少，整套 30 s 内跑完」作为最后一项检查。

## 10 观测与告警

`show` 推进一次状态后打印（各行形状是接口，见 §11）：

```
host=<主机> nproc=<核数>
pool: <目录> size=<S> lane=<lane> impl=<pool.mjs 的 sha256 前 12 位> state=<序号>
capacity: <C> of <S> cores (1m load <L1>, the pool's own <P>, outside <外部核数>, floor <F>)
limits: classes other than funnel <C−R′> (<R′> kept for funnel), a build request <B′>
funnel holders: <funnel 持有> of share <H′> (...)
  token NN held by pid <pid> (held <秒>s) record: <pid> <lane> <who> <发放时刻> <类> <记录号> <用途>   ← 每张令牌一行
queue: (served in this order)
  ticket <票号> class=<类> effective=<有效类> waited=<秒>s want=<N> pid=<pid> lane=<lane> verb=<用途>[ whole[ (stands aside: ...)]]
legacy: ...                ← 只在旧池仍有持有或旧 serve 仍在跑时出现
status: <一句话：容量与外部负载、持有数、队首为什么在等、哪些整宽票在让出、哪些进程持有太久>
alarm: none | ALARM <原因>[ | ALARM <原因> ...]
free=<S−持有> held=<持有> peak=<历史峰值>
```

**告警只在真的异常时发**，判据按有效容量：

- 某张票按当前容量与上限本可以被发放、它已等待 ≥ `CAMEL_TOKEN_QUEUE_STALE_S`（30 s），并且同样久没有任何等待者推进过状态（等待者每次推进都会更新 `poll.stamp`）——即等待者全部停住或卡死；或
- 当前状态文件读不出来；或
- 一个活着的进程持有令牌超过它的类的时限（§3：3 h，funnel 6 h），每个这样的进程一条：`ALARM pid <pid> (lane <lane>, class <类>) has held <N> token(s) for <多久>, past the <时限> ...`。

同一时刻有几条就在 `alarm:` 一行里以 ` | ` 连接，队列的那条在前。不告警的情形：容量被持有满（不论是池自己的持有还是外部负载把容量压到下限）；池大小意义上的空闲令牌（`free=`）多于有效容量所能发的；等待者正在被服务；整宽票在等整份或在让出。这些都由 `status:` 行说明。`show` 自己不更新 `poll.stamp`，所以反复查看不会掩盖告警；`show` 的推进会把可发的票发掉。

证据：`issue.log` 每次发放一行（`<时刻> <用途> want= granted= capacity= max= load1= outside= inuse= lane= class= pid= waited=`），每次回收一行（`reap holder|ticket ...: its process is gone`），lease 的每次增长、每次等待到上限（`granted=0`）各一行；`peak-<N>` 空文件记历史峰值；`CAMEL_TOKEN_REPORT` 给了时，每次拿到令牌追加 `<pid> <等待毫秒> <张数>`。

## 11 接口

| 命令 | 参数 | 输出 | 退出码 | 调用者 |
|---|---|---|---|---|
| `show` | — | §10 | 0；2 | camel-run.sh（`size=`、`held=`、`free=`）、camel-remote.ps1 报告器（`free=`/`held=` 行；`held by pid` 行里含 ` <lane> ` 的计入本运行）、camel-oversight/measure.js（`free=`、票行、`funnel holders:`、`status:`、`alarm:`）、host-tokens-probe.sh |
| `take N` | 宽度 | stdout `host-tokens: took K of S tokens (asked N, ...)`；退出时归还 | 0；6；2 | 探针、测试 |
| `run N -- CMD` | 宽度、命令 | 命令环境 `CAMEL_TOKENS_HELD=K` | 命令自己的；6；2 | check-clang-syntax.mjs、host-tokens-probe.sh、lease-ramp.mjs、lease-timing.sh、camel-run.sh 自检 |
| `take-up-to N -- CMD` | 宽度、命令 | stdout `host-tokens: running at K of N worker(s) ...` 与 `HOST_BUILD_JOBS=K`；命令环境 `CAMEL_TOKENS_HELD=K`、`CMAKE_BUILD_PARALLEL_LEVEL=K` | 命令自己的；6；2 | camel-remote.ps1（构建宽度）、camel-run.sh build |
| `run-quiet -- CMD` | 命令 | 不说话；拿到后向 `CAMEL_CASE_READY_FD` 写一个字节并关闭；命令环境 `CAMEL_TOKENS_COVERED=1`、`CAMEL_TOKENS_HELD=1` | 命令自己的；6；2 | scripts/common.js（每个编译与链接）、camel-remote.ps1 与 camel-remote-checkers.ps1（生成检查、npm ci）、host-case.sh |
| `lease` | — | §8 | 0；2 | test/tools/lease.mjs（run-tests.mjs；`camel-remote.ps1 -WholeWidth` 在计划那一步给它 `CAMEL_TOKEN_WHOLE=1`） |
| `self-test` | — | `selftest: N checks, M failed` | 0；1 | test/cases/tools/host_tokens/selftest.mjs |
| `serve` | — | 一行说明此池没有 serve | 0 | 旧池的 serve 自我升级时会执行它，随即退出 |
| `install` | — | 指向 `camel-run.sh install` | 2 | — |

读取的环境变量：`CAMEL_TOKEN_DIR`、`CAMEL_TOKENS`、`CAMEL_TOKEN_CLASS`、`CAMEL_TOKEN_WAIT_S`、`CAMEL_TOKEN_CAPACITY_FLOOR`、`CAMEL_TOKEN_FUNNEL_SHARE`、`CAMEL_TOKEN_FUNNEL_RESERVE`、`CAMEL_TOKEN_BUILD_MAX`、`CAMEL_TOKEN_AGE_S`、`CAMEL_TOKEN_POLL_MS`、`CAMEL_TOKEN_QUEUE_STALE_S`、`CAMEL_LEASE_SILENCE_S`、`CAMEL_TOKEN_WHOLE`（`1` 整宽，`0` 或不设为默认；别的值拒绝）、`CAMEL_TOKEN_HOLD_ALARM_S`、`CAMEL_TOKEN_HOLD_ALARM_FUNNEL_S`、`CAMEL_LANE`（默认当前目录名）、`CAMEL_TOKEN_WHO`、`CAMEL_TOKEN_QUIET`、`CAMEL_TOKEN_NOTE_FILE`、`CAMEL_TOKEN_REPORT`、`CAMEL_TOKENS_COVERED`、`CAMEL_TOKENS_HELD`、`CAMEL_CASE_READY_FD`、`CAMEL_HOST_HOME`（只用来找旧 serve）、`CAMEL_NODE`；测试用的 `CAMEL_TOKEN_LOAD_NOW`、`CAMEL_TOKEN_LOAD_FILE` 代替 `/proc/loadavg`。数值变量不是整数或小于下界时拒绝（退出 2）。

不再读取：`CAMEL_TOKEN_LOAD_MAX`（负载只经 §4 的容量起作用）、`CAMEL_TOKEN_NONFUNNEL_CORES`（与预留是同一条规则）、`CAMEL_TOKEN_RECLAIM*`、`CAMEL_TOKEN_FUSER`（池不杀进程）、`CAMEL_TOKEN_RECHECK_S`、`CAMEL_TOKEN_POLL_S`、`CAMEL_TOKENS_SERVE_FROM_INSTALLED`、`CAMEL_INSTALL_HOST`（没有 serve，也没有第二个安装入口）。

**运行环境**：Linux（读 `/proc`）；node 18 或更新，按 `CAMEL_NODE` → 安装时记下的 `token-pool/node.path` → `PATH` → `~/.nvm` → `/usr/local/bin`、`/usr/bin` 的顺序找；所有参与者在同一个 pid 命名空间里（pid 是持有者的身份）。

**旧池**：同一目录下旧实现的 `token-NN.lock`，凡内核 `/proc/locks` 列为 flock 持有的，各算 1 张已持有，直到放开；`show` 有 `legacy:` 行。

## 12 切换

1. 合入 integration 后，由合并位在构建机按尖执行 `bash internal/tools/host/camel-run.sh install`。它把 `camel-run`、`host-tokens.sh`、`token-pool/pool.mjs` 从同一个提交装进 `~/camel-work/bin/`，记下当时 `PATH` 上的 node 到 `token-pool/node.path`，摘要按「`host-tokens.sh` 字节后接 `pool.mjs` 字节」计算。替换是原子改名，已在运行的旧 bash 进程继续读旧文件。
2. 安装之后的每次调用都是新实现。**在飞的旧持有者**（安装前启动的旧 lease、旧 `run`、旧编译令牌）仍以 flock 持有 `/tmp/camel-tokens/token-NN.lock`，新池把它们算作已持有（§11 旧池），所以新旧不会合计超发；它们结束即放开。旧持有者自己不知道新池，安装后短时间内新旧可能各自把对方没占的核发出去——在空闲时刻安装可避免。旧队列里的旧等待者照旧按旧规则抢旧锁文件，被新池计入。
3. **旧 serve**：它的升级逻辑在旧池没人持有、没人排队时 `exec` 新文件的 `serve`，新 `serve` 说明一行后退出，旧 serve 就此消失。想立即结束也可以按 `~/.cache/camel-host/tokens/serve.lock/pid` 记录的 pid 结束它（它不持有令牌）。
4. 核对：`bash ~/camel-work/bin/host-tokens.sh show` 在**非交互 ssh** 下能跑（`impl=` 为新摘要、`alarm: none`）；在任一检出里 `bash internal/tools/host-tokens.sh self-test` 通过；`camel-run.sh status` 不报摘要不符。
5. `show` 不再出现 `legacy:` 行、且没有旧 serve 后，删除旧文件：`rm -f /tmp/camel-tokens/token-*.lock /tmp/camel-tokens/inodes* /tmp/camel-tokens/serve.broker; rm -rf /tmp/camel-tokens/queue /tmp/camel-tokens/funnel /tmp/camel-tokens/reserve ~/.cache/camel-host/tokens/serve.lock`。`peak-*` 与 `issue.log` 可以留着。
6. 盯控插件（camel-oversight）同步到新规则后，`token-pool-idle` 只转述池自己的 `alarm:`；同步前旧规则可能对容量在下限的状态误报，以 `show` 的 `alarm:` 行为准。
7. 回退：按尖重装上一个版本的提交即可；新池的 `state/` 目录与旧池的锁文件互不干扰。
