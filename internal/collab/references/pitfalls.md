# 踩过的坑（新坑往里加）

## 派工

| 坑 | 表现 | 正确做法 |
|---|---|---|
| **任务书是旧的** | 三次按任务书派工，agent 干到一半发现任务早已合入（H37、H39、H43 的 JIT 循环编译 `48345984`） | 派工前 `git log --oneline origin/develop --grep="Hxx"` + 看 `reports/Hxx*.md`；已合入就核实并记录，不重做 |
| 分支基线过期 | agent 基于两周前的 develop，量出的数字与现行代码不符（JIT 案例：分支里没有 48345984，于是"jit 和 fvm 一样慢"） | 派工时写明基线 `origin/develop <sha>`；收到结果先看它基于什么 |
| 提示不自包含 | 子代理看不到本会话，缺 `AGENTS.md`/设计原则就会自己发明规则 | 提示里给：读哪些文件、任务原文、主机命令、禁止项、报告要求、验收标准 |
| 相对路径写错树 | 有 agent 把改动写进了主检出 `D:\Projects\Camel`（两次） | 要求所有写入用绝对路径；发现后立刻 `git checkout --` 还原并核对 diff |
| **`[IO.File]::` 写进主检出**（2026-10-23，我自己犯的） | 命令以 `cd D:\Projects\Camel-wt\verify;` 开头，然后用 `[IO.File]::ReadAllText('test/plans/...')` 读、`WriteAllText` 写：**PowerShell 的 `cd` 不改 .NET 的当前目录**，.NET 用的是会话工作目录（主检出），于是读写的都是主检出那份文件，改动落到 `D:\Projects\Camel` 且两棵树各改了一半。当场表现为"写了但没生效"（`Get-Content`/`git diff` 走 PowerShell provider 看的是 verify，200 行没少） | `[IO.File]::`/`[IO.Path]::` 一律用**绝对路径**（`Join-Path (Get-Location) ...` 或写全）；批量改文件优先用编辑工具或 `-Path` 取绝对路径的 cmdlet（`Set-Content`/`Get-Content`），不要混用。收尾核对：`git -C D:\Projects\Camel status --porcelain` 必须为空 |
| **判据只给单文件目标，漏掉同目录的其它计划**（2026-11-03） | 合并闸门跑 `feat/compile/transforms`（单文件）得 80 = 77/2/1 全绿，但**目录**一跑出 4 红：`rules_angle_args.mean_axis_transpose.nvm/.fvm` 报 `known failure changed its mind`——它的 `known_fail_msg` 钉在旧墙（`reason=no-rule`），而新律让它走过那道墙、停在下一道 `skip=arity uri=tensor:mean_axis` | 改动**规则/律/诊断**时，判据要跑**容纳它们的目录**，不是那一支所在的那个 plan 文件：邻居计划的 `known_fail_msg` 与按目录采样的中毒副本都会跟着动。给判据时写"`feat/compile` 目录层 + 单文件各一份"，两份都要 |
| **车道对"另一支该不该合"的判断要自己核一遍**（2026-11-03） | 合并闸门说不合 `lane-docsync`，理由是"它缺 `sum_to`，合进来会删掉那一行"；实际 grep 是反的——`docsync` 有 `sum_to`、**缺 `may_be_rearranged`**。结论（不合）对，理由说错了 | 这类"要不要合"的判断**用 `git grep -c <符号> <ref> -- <文件>` 核一遍再落**，别只转述；理由写错和结论写错一样会误导下一个人（这已经是今晚第三次"转述别人的量法"出偏差） |
| **批量清理按"分支已合并"判活死**（2026-11-03） | 清理开工时 `lane-dedupe` 还是"已合并 + 13 处未提交改动"，清理过程中它自己提交了，于是**纯按"已合并"它会被当成尸体连树一起删**——那次是保护名单挡住的，不是规矩挡住的 | 判定基准必须**现取**：每删一棵之前对那棵树重新 `git status`，**有未提交改动本身就是活着的证据**；已合并但上方有未跟踪/未提交改动的树一律进保护名单。手动点名的保护名单不能替代这条 |
| **`git branch -d` 因上游过期拒删**（2026-11-03） | `not yet merged to refs/remotes/origin/<name>, even though it is merged to HEAD`——分支内容确实合了，但它的远端跟踪引用停在旧位置 | 正确解是先 `git branch -rd origin/<name>` 再 `-d`；**不值得为此动别的 ref 时就留着**（一条分支成本为零）。绝不为删干净去用 `-D` |
| **同一件事派给两个 owner**（2026-11-03，我自己犯的） | `-Plan` 选不到计划这件事同时派给了两条车道（一条先拿到活、另一条隔了几轮又拿到同一个题），两支改**同一个文件同一处行为**、各自写了 exit 2 与 `[PLAN ERROR]`、各自加了回归断言。处理成本远高于当时省的那点判断时间 | **一个操作只能有一个 owner**（历史代价是两次 `git reset` 打掉一个提交）。派工前扫一眼"手上有没有车道正在做同一处"；真撞了就**内容比对后留一支为基底、另一支只挑互补部分**，并在合并正文写清"同一件事的两份实现，最终只有一处"。重复实现留两份 = 以后改一处、另一处不响 |
| **reset 打掉在跑的 agent** | 建完工作树后统一 `git reset --hard develop` 对齐基线，其中一棵里 agent 已经在写，未提交改动被清空（H60，靠主机检出里的 patch 救回） | 先建树、对齐基线、**再**派工；已派工的工作树只用 `git fetch` 看，绝不 `reset`/`checkout`/`clean` |
| 工作树基线过期 | `git worktree add -b ... origin/develop` 取的是本地缓存的 `origin/develop`，落后于刚推的提交 | 建树前 `git fetch origin`；或建完 `git -C <wt> reset --hard develop`（仅在没派工时） |

## 构建与测试

| 坑 | 表现 | 正确做法 |
|---|---|---|
| **本机构建** | 0x50 PAGE_FAULT 蓝屏，日志/状态文件损坏 | 一次都别在本机 `cmake --build` / `npm run build` / `node scripts/test.js` |
| 并发太高 | `-Jobs 12` 下 `gpu_preference.no_device.*` 撞 10 s 超时假红，`nested_return.compile_time` 撞 5 s | 用 `-Jobs 8`；判断假红前先单独重跑该计划 |
| 互斥量混用 | 编译与测试共用一个锁会互相阻塞 | 两个独立互斥量：`Global\CamelBuildSerialized` / `Global\CamelTestSerialized`；`AbandonedMutexException` 来自 `WaitOne` 说明**已获得**锁 |
| **远程 wrapper 的两把锁**（2026-11-03） | 7 条车道同时压满主机时读数不可比；更隐蔽的是**同一棵树**上两条并发：第二条的构建覆写 `out/latest`，第一条的 plan 半途 `exit 1`（看起来像用例红了） | `camel-remote.ps1` 主机侧：按树的 `/tmp/camel-tree-<路径 cksum>.lock`（**锁 build+plan**，为的是同一棵树不互相覆写）；并发由起跑处的固定槽位管（构建 3、测试 3，各留 1 给合并位）。拿不到树锁 ⇒ `exit 4`（**与构建/测试失败的退出码分开**），**等锁本身不算失败**。实测：两条并发长跑后者 `waited 271.6 s`；加树锁前同树并发的第二条会 `exit 1` |
| 状态写失败杀掉构建 | 面板读者占用目标文件时 `Move-Item` 抛错，构建被终止 | 重试 25×40 ms 后放弃；状态发布是**非致命**的 |
| 黄金文件过期 | 合入改了语法后 `frontend.ast_snapshot` 红 | 在**合并后的树**上、主机跑 `python3 test/tools/parsecheck/check.py snapshot --update`、`scp` 回来提交。**别让每个任务只提交自己那几行**：分支的黄金是从比它树更新的构建里记的，最后攒出 77 条互不相同的偏差（2026-10 一次全量刷新 2501 文件才对上） |
| 参考页过期 | `stdlib-reference.mjs --verify-ops` 红 | 标准库声明合并后同机跑 `--write`，把 `docs/stdlib-reference.md` 一起提交；`--verify-ops` 的算子数会随迁移上下变（343→341→365），别当常量 |
| **两个生成页的顺序写反** | 先跑 `camel-for-ai.mjs --write`、后跑 `stdlib-reference.mjs --write`：`ai_reference.current` 停下来说 `the 'stdlib-signatures' region is read from docs/stdlib-reference.md, and that page could not be shown to be what the declarations produce now`；或那页刚更新、`--check` 又红一次 | 顺序是硬的：**先** `node scripts/stdlib-reference.mjs --write`（写出 `docs/stdlib-reference.md`），**再** `node scripts/camel-for-ai.mjs --write`（`stdlib-signatures` 区域从上一页读，`precedence` 区域从 `src/parse/src/syntax/parser_expr.cpp` 的 `///` 注释读），**最后** `--verify-doc` 与 `--check` 各一次、都要 exit 0。声明变了走全程；只改了 `///` 注释就只需第二步。两页的生成区域归生成器写，手改会在下一次重生成时丢 |
| **合并后用了 `-NoBuild`** | 合入了 C++ 改动（`src/`、`include/`、`modules/`）却复用旧二进制：9 条用例假红（`-I` 全红、`native.random_*` 文案不对）；反向也成立——H139 曾拿 `-NoBuild` 证明"只移动 id 的金标变化"，其实读的是旧 `out/latest/stdlib`，**证明本身无效** | H149 之后守卫会拦：构建写 `out/<tag>/build-info.json`（9 个构建相关根、1125+ 文件的**内容**指纹，跨机器一致），`-NoBuild` 不匹配则 **exit 4** 并打印 `built from:` / `this tree:` / `changed since the build:`；只改 `docs/` `test/` `scripts/` 静默放行，`-AllowStale` 是唯一显式覆盖——**而且只覆盖本树自己的 `out/<tag>`**：安装路径落在本趟工作树之外（别人的 checkout、槽树）时一律 **exit 4**，报错里点名那个路径与"它不属于本趟的树"，release/debug/profile 一样；拿别棵树的二进制出的读数不是这棵树的读数 |
| **旧模块产物残留** | 模块改名（`sys`→`env` 等）后 `out/latest/stdlib` 里还有 `sys.cmo`，旧名**仍能解析**，`*_old_name_rejected` 假绿/假红 | 改名类任务收尾删掉旧 `.cmo`（`out/latest/stdlib`）再跑；不以增量目录的解析结果为准 |
| 计划里写了不存在的键 | `expect_stdout_exact` 被运行器静默忽略，用例"通过"其实没比较（H52 在修） | 用 `verify_script` 做逐字节断言 |
| **slow 层从没被扫过** | 所有闸门都是 `--tier fast`，且 tier 过滤对**目录**目标生效：2026-10-20 起没有任何闸门能看见 `debugger.dap_protocol`，它红了几个月才被发布提案顺手撞见；`gpu/**`、`perf/**` 不在任何闸门目标里，**102 个 GPU 用例此前一次都没跑过**（H154 首跑 83/83 全绿） | 发布前用**计划文件清单**跑 slow（H154 报告 §3 的列表）；**不要**用 `-Plan test/plans -Tier all`——它会把策略禁止的 200 个用例（perf、GC 压力/投毒、progen、PyTorch）一起拉进共享主机 |
| 主机没有 GPU 工具链（**已过期**） | 旧笔记说主机没 nvcc、GPU 用例跑不了 | 主机是 CUDA 12.3 + 8×3090，`gpu/tiles` 等能跑（H154 实测）；仍别跑压力/GC 类 |
| **不带负载的读数不可比**（2026-11-03） | 同一棵树、同一个二进制的自检：安静时 **12.3 s CPU**（7.50+4.78 user+sys），`load 42–46` 时 **80.6 s**（22.41+58.23）—— **差 6.5 倍，全是负载**；当晚因此花了半小时 bisect 一个"8.5 倍回归"，而它只是 7 条车道各 `-Jobs 8`（32 核机上 56 个任务）压满主机 | 报任何时间/CPU 读数**必须同时给 `uptime` 的三个 load**；`camel-remote.ps1` 现在自己打 `[load] … before run` / `after run`，并在 1m > 8 时打 `WARNING: … not comparable to quiet-host readings`（**只警告，不改退出码**）。判回归前先在安静机器上量锚点与 HEAD 各一次 |

| **完整路径指向"不含计划的目录"**（2026-11-03） | `-Plan test/plans/feat/docs_links`（该目录只有 `fixture/`，计划文件是**它的兄弟** `docs_links.plan.toml`）解析成 **0 个计划**；`test/plans` 下 **74 个目录里 51 个**不含任何 `*.plan.toml`（16 个根 + 35 个嵌套 fixture）。多目标时更坏：`-Plan test/plans/feat/docs_links,feat/docs_links` 曾 **exit 0 / total: 17**，0 计划那个目标凭空消失 | 目标是 `*.plan.toml` 或**含计划的目录**；短名（`feat/docs_links`）会先试 `${base}.plan.toml`，带 `test/plans/` 前缀的直接落到已存在目录、不走兄弟回退。已修：选不到计划 ⇒ **exit 2**、不打 `[SUMMARY]`、每目标一行 `[PLAN ERROR]` 写 **stdout** 并点名同级 plan 文件；每个目标**逐个结算**，不再只看总数 |
| **远程 helper 丢 plan 的 stderr**（2026-11-03） | 同一命令在主机上直跑能读到失败原因，经 `camel-remote.ps1` 就没那几行：0 计划那次丢 1 行 `[FAIL] this run selected no test at all…`；拼错路径丢 **5 行** `ENOENT … at walkPlans` | 主机侧 `$runPlan 2>&1`（在主机上就并进 stdout）。判任何"红得没理由"前先确认不是这条；新写的诊断尽量写 stdout |
| **形状不匹配 → 未初始化内存**（2026-11-03） | 同一晚两次：数组×标量转置 `d/ds = 6.5897671638891e-310`（应 6.0）；把下标律放宽到开秩后秩一 `tangent = 6.9084636812749e-310`（应 6.0）。`e-310` 是未初始化 double 的次正规数，**读两次可能不同**，比"确定的错数"更坏 | 见到 `~1e-310` 的十进制尾巴就当"类型/形状错了"而不是"算错了"。根因之一是写答案元组/lifted pair 用 `Fill`，而 `EdgeChecker::checkNode` 覆盖 `Copy/Gate/Cast/Join/Accs/Func`**漏了 `Fill`**（2026-11-03 已补，成员下标取 payload 的 `slots` 不是成员顺序） |
| **`seeded 0` 可能是对的**（2026-11-27，task-296a 前置） | `FACTS seeded core.permissions 0`，而同一份存储里 inspect 新半有 2 行、导出也有 2 条 —— 看起来像错数 | **Content 类的事实从不入存储**：`core.permissions` 注册为 `Class::Content`（每次从 view 读、永不存、永不 stale），于是 `computeAll` 跳过它、`store.forEach` 数不到它、`dump` 走另一个分支逐锚点从 view 读。`seeded 0` 是"存了 0 条"，值有 2 个，三处一致。**读数要问"这个类存不存"，不是"数对不对"** |
| **判据用例本身就是唯一证据** | 一条律里两个答案一个对一个错时，整条律不报错：`d/dx` 对、`d/ds` 悄悄变 0 | 新律至少两个方向的判据各一条；加用例后计划总数会变（`transforms` 80→81），**写出"差的就是这一条新用例"**，不要硬说"没变" |
| **用例看不到自己这次跑的日志目录**（2026-11-28） | 想在用例里把明细写进本次跑的 `test/results/log/<run>/`，好让 `-FetchFile` 取回：`CAMEL_TEST_RUN_NAME` 在用例的 env 里**不存在**，`os.environ.get(...)` 拿到空串、路径拼成垃圾（105 条读数的探针第一次就是这么白跑一趟的，只有 `sink=(none)`） | 运行器读完计划就把它删掉：`test/tools/run-tests.mjs:5941` `delete process.env.CAMEL_TEST_RUN_NAME`（这个变量只用来给本次跑命名目录，不是给用例的）。用例交读数**只有一个通道：它自己的 stdout**，跑完留在 `pass/<plan.id>/<test.name>/stdout.txt`（红的在 `fail/…`，plan.id 与 test.name 就是打印在 `[PASS]`/`[FAIL]` 行上的那两个），再用 `-FetchFile "pass/<plan.id>/<test.name>/stdout.txt" -FromThisRun` 取回；要取 `summary.json` 就直接 `-FetchFile summary.json` |
| **exit 0 的用例也会红：`timeout_ms` 是 CPU 的四倍下限**（2026-11-28） | 一条探针一次跑 105 个子进程、共 549.6 s、CPU 558.2 s，`timeout_ms = 1800000`，用例自己 exit 0、断言全过，运行器照样判红：`[INFO] used 558210 ms of CPU against a 1800000 ms timeout, below the 4x margin: the bound is the work's own time, not a bound (raise it with a stated reason, or make the test do less).` | `timeout_ms` 不只是"别挂死"，它是**用掉 CPU 的 4 倍下限**：一个用例的进程树 CPU 超过 `timeout_ms / 4` 就红，与 exit 码无关。长跑用例要把 `timeout_ms` 抬到实测 CPU 的 4 倍以上，并在头注释写清理由 —— 本仓现成的写法见 `test/plans/feat/mm/gc_collections.plan.toml` 里 `timeout_ms` 上面那两行（"CPU 15.06 s … 1.63x the busiest, rounded up"） |
| **没有 `serial` 字段；占槽写 `cores`（旧名 `processes`），独占才写 `parallel = false`**（2026-11-28） | ① 想给一条用例写 `serial = true` 让它吃满所有槽：`TEST_FIELDS`（`test/tools/run-tests.mjs:93`–`:114`）里**没有 `serial`**，`checkFields`（`:163`–`:168`）会当 `unknown key 'serial'` 拒掉整个计划，而且它的 `did you mean` 按编辑距离指向 `desc`/`kind`/`args`，**不会**指向正确的那个字段。② 反过来更常见：在 `fsh-dev ce83f1e24` 合进 integration **之前**，本树只认旧名 `processes`，写 `cores` 同样是 `unknown key 'cores'` —— 先 `git grep -n 'cores' test/tools/run-tests.mjs` 看名字在不在，再写 | 占槽（"这条同时让几个核在忙"）= `cores`（`ce83f1e24` 起；在那之前是 `processes`，本树 `:97`）：`tokens = serial ? options.jobs : Math.min(options.jobs, cores ?? 1)`（本树 `:5380`、`ce83f1e24 :5384`）。`${cores}` 在 `args` 里是**它实际拿到的槽数 `min(--jobs, cores)`、不是声明值**（`ce83f1e24 :3204`）：`-Jobs 2` 下写 `cores = 4` 的用例拿到 `${cores}` = 2。要让用例把池子调成它拿到的槽，写 `--threads ${cores}`（`ce83f1e24 docs/test-plans.md:347`–`:354`）；`--threads` 是真选项（`src/tools/camel-cli/config.cpp:809` `option("-t","--threads")`），但它是 **CLI 选项，必须写在目标文件 `${case}` 之前**，写在之后会被当成 pass 名。独占是另一条路：`parallel = false`（`isSerial` `:1019`–`:1023`）拿满全部槽、`[SLOT]` 把它算进 `serial N tests locking …` |
| **线程数 ≠ 在跑的线程：数到 33 个线程，CPU 只吃掉一个核**（2026-11-28） | 拿"进程树里 33 个线程"当"它用了 32 个核"：`test/plans/feat/mm/gc_collections.plan.toml:742`–`:745` 自己写着 `CPU 15.06 s, 15.1 s and 15.56 s`，而同一批用例实测 wall 14.8–15.5 s ⇒ **CPU ≈ wall，那 15 s 里基本只有一个核在真算**，另外 31 个 `std::prl` 工作线程在池里等（105 条探针的读数：`tasks=33` 的 27 条并行调度器用例，`procs=1`） | 判"这条会不会压满机器"要**两条读数一起看**：线程/进程峰值（`/proc/<pid>/task` 数）说明"池有多大"，`cpu_ms ÷ wall` 说明"真有几个核在跑"（这里 ≈1）。据此占槽该写 `cores = 4` 而不是整机独占：独占会把这 27 条慢用例排成一列，而它们的真实并发度只有一个核 |

## 传输

| 坑 | 表现 | 正确做法 |
|---|---|---|
| CRLF | `bash: line 27: exit: 0: numeric argument required` | 脚本作为文件发送，写文件前 `-replace "\r\n","\n"`，`UTF8Encoding($false)` |
| PowerShell 重定向 | `git diff > patch` 写出 UTF-16，主机上补丁无法应用 | `git diff --output=file`；写文件用 `[System.IO.File]::WriteAllText` |
| 管道进 `ssh bash -s` | 编码被管道改写，脚本损坏 | 传文件 + `ssh "bash /path/run.sh"` |
| 每次连接 ~0.35 s | 一次运行 5 次 ssh/scp 就是 2 s | 一次 `scp -r` 送整个暂存目录；暂存目录由主机脚本自己删 |

## 合并

| 坑 | 表现 | 正确做法 |
|---|---|---|
| 多人改同一张表 | `README.cn.md` 几乎必冲 | 先取"刚对账过"的那一版，再把另一侧真正新增的行补进去。稳妥做法：删掉冲突标记后按 `H\d+` 分组，同 ID **保留最长那行**（更长 = 更新过状态）；做完断言标记数 0、ID 无重复 |
| **"两边都留"留下的是旧行** | 某表里同一项被**修改**（不是新增）：并集式合并把 HEAD 的旧行与分支的新行都留下，于是 `re` 表项重复、`crypto` 与 `hash` 并存，工具去找已删除的 `signatures/re.cml` 而 ENOENT | 并集只适用于**新增**；同一 key 的**修改**必须取新弃旧。合并后跑一遍工具（`--verify-ops` 之类）就能暴露 |
| 代码两边各加 case | JIT 后端冲突 | 保留双方，各自补 `break` |
| 合并后没跑闸门就推 | 一个语法变化就让 AST 金标红 | 合并 → 闸门 → 推送，顺序不能反 |
| **改了生成物以为是改对了**（2026-11-03） | `diagnostics` 的 `semantic.cpp` 是生成物：直接改它，下一次 `diagnostics-catalog.mjs` 一跑就被覆盖，改动消失且没有任何提示 | 新诊断走 `diagnostics/registry.tsv`（唯一事实源）→ `--write` → 用例+计划条目 → `camel-for-ai --write`，**`--write` 在计划条目之后跑**；判据是"改生成物之前先在 registry 里找到那一行" |
| **husky 的格式化钩子整篇重排**（2026-11-03） | 本机 pre-commit 的 `scripts/format.js` 与树里的格式不一致：一条"只删一行探针"的提交被放大成 **+93/−89**（对未改动的 `builder_expr.cpp` 也会重排 700 行），于是那条提交的读数不可信 | 提交前看一眼 `git show --stat`；被放大就 `git reset --soft` 重做并 `--no-verify`。凡是"只改一行"的提交出现整篇 diff，就是钩子在改你的东西 |
| **diff3 的第三个标记**（2026-11-03） | 只数 `<<<<<<<` 与 `>>>>>>>`，漏了 `\|\|\|\|\|\|\|`，`rulesets/transpose.cml` 里留一行裸标记 ⇒ 整个模块解析失败，门禁 **155 = 92 过 / 63 红** 全是它的下游 | 解冲突后立刻 `git grep -n '^<<<<<<<\|^=======\|^>>>>>>>\|^|||||||\|'` **四种子串一次扫完**；`feat/docs_links` 现已有 `docs.no_unfinished_merge_left_in_the_tree` 用例，解完冲突先跑它 |
| **两份生成文档各自漂**（2026-11-03） | `stdlib-reference.mjs --verify-doc` 只报一行"out of date"、**不列条目**，缺的是 `may_be_rearranged`；同一笔里 `camel-for-ai --write` 没跑，于是另一份 `docs/reference/camel-for-ai-stdlib-signatures.md` 继续漂 | 标准库声明一改，`--write` 与 `camel-for-ai --write` **两条都跑**；缺什么只能从重生成后的 diff 反推（实测 +18/−0 单块、无重排，`--write` 是安全的） |
| 摘要有构建内 id | `rename.*_graph_identity` 钉了整个 jgir 文档的 sha256，而节点的 `origin` 是随构建/文件变化的内部编号，十几个合并后摘要自己漂了 | 摘要前把这类**构建内部 id**（`origin`）剔掉，只留结构；否则测的是整棵树而不是改名。H139 顺手把 DOT 金标里的 `origin=` 归一成 `origin=<ORIGIN>`（仍断言"有 origin"），文本金标不再因无关文件而红 |
| **摘要里有绝对路径** | `identity.mjs` 靠 `input.case_path` 把检出路径换成占位符，而运行器传的是 `undefined`（`JSON.stringify` 直接丢键），于是**绝对路径进了摘要**：在 `verify` 里绿、在任何 agent 工作树里必红，三个人先后以为是自己的锅 | H143：payload 真的给了 `case_path`（`path.resolve(dirname(plan_path), test.case)`），脚本缺字段要**抛错**而不是哈希路径；证法是在**第二个路径的检出**上跑同一计划 |

## 资源

| 坑 | 表现 | 正确做法 |
|---|---|---|
| 工作树越攒越多 | 17 个、D: 只剩 41 GB | 合并完立刻 `worktree remove`，顺带 `-Clean` 主机侧 |
| 主机检出目录 | 每个带 130–220 MB 的 `build/` | 脚本自动删"本机已无对应工作树"的目录；`-Clean` 删单个 |
| 清 pip 缓存 | 主机上不了 pypi，清了就装不上包 | 只 `pip cache purge`（安全，~4 GB），别 `rm -rf ~/.cache/pip` |

## 协作

| 坑 | 表现 | 正确做法 |
|---|---|---|
| 空等 | 问"你在等谁" | 我是审查者：没有 agent 在跑就补派，收到结果就审、合、推 |
| 只转发 agent 自述 | 报告说绿、实际没跑 | 看 diff、看数字、必要时自己重跑一个计划 |
| 任务书自己烂掉 | 56 行状态与代码不符 | 定期对账（H53 做过一次），并保留"派工前核对"一节 |
| git 历史 | 用户的硬要求 | 只提交有意义的整组改动；不提交本机限制（测试规则包装）、不提交草稿式的半成品 |
## 协调者自己

| 坑 | 表现 | 正确做法 |
|---|---|---|
| **向用户提问**（2026-11-01，代价半天） | 一条措辞冲突本可写成一页交给作者，却用 `ask_user_question` 问用户；用户不在，整轮停在等回复 | **永远不问用户**：能靠读数回答的自己答，答不了写 `docs/handover/questions/` 一页一问，写死默认建议，**同一轮按默认开工**。见 `SKILL.md` §0 |
| 把约定写进 `AGENTS.md` | 试过在仓库 `AGENTS.md` 加协调规则，用户明确否掉：**约定属于 skill，不属于仓库** | 约定写 `SKILL.md` §0；仓库文档只写语言与工程规则 |
| 全局禁用工具 | 为了让某个会话不问，改了 profile 的 `cordis.patch.yml` 把 `dsh-tool-ask-user` 关掉——**连累了其他会话** | 不要动共享 profile；靠 skill 铁律 + 定时提醒。真要按会话生效，只改该会话自己的东西 |

| **提交钩子会静默重排版**（2026-11-04，一夜两次） | 本机 `clang-format` 是 **22.1.0-rc3**（`G:\DevEnvs\LLVM\bin`），**不是**仓库树格式化时用的版本；`scripts/precommit-staged.js` 用 PATH 上的 `clang-format` 跑 `scripts/format.js`，于是**任何一次提交都会把车道的代码重排**——有一次合并把 `gradient.cpp` 改写了约 200 行，看上去像代码改动 | ①**合并提交一律 `--no-verify`**（车道分支的字节必须原样进来），或先钉死 formatter 版本；②核对合并是否只是重排：`git diff -w <lane>:<file> HEAD:<file>`，**非零 = 重排，不是内容**；③汇报 diff 行数前先跑一次这个判断 |
| **`--citations` 跑一小时，不是 `.venv` 的错**（2026-11-04） | 在**开发检出**上跑 `check-doc-links.mjs --citations` 会跑 1 小时级（实测 2,852 s CPU 仍在走、无输出），一直被当成"挂住"。真正的主因是 `vendor/` 里第三方头文件让 symbol/line 两个正则**灾难性回溯**：`nlohmann/detail/meta/type_traits.hpp` 单文件 208 s + 206 s、`taskflow/dsl/task_dsl.hpp` 83 s + 83 s，**全部 0 匹配**，profile 里两个正则占 99.5% 采样。`.venv`(29,926 文件) + `.cache`(15,481) 只让它更慢 | 量引用一律 `git archive HEAD` 到 `D:\Temp\` 再 `--citations --root <干净树>`（2.9 s）。`vendor/` 还要跳过：它被 git 忽略，且引用的是**别人项目自己的路径**，会报 2 条假红 |
| **本机 `out/latest/bin` 与树不同版**（2026-11-04） | 本机二进制停在 `2026-11-02 23:09`，而 `develop` 之后合了六支改源码的车道；拿它跑 `feat/compile` 得 `2238 = 2110/128 + 1 timeout`，**128 条红全是陈旧二进制的噪音**。同一棵树走主机闸门是 `2238 = 2235/2/1` | 闸门**只认主机读数**；本机跑出来一片红时，先看 `out/latest/bin` 的构建时间与 `git log -1 --format=%ci` 的树时间差，别去查那 128 条红。provenance 里有 `binary built …` 行，看它是不是每次重建递增 |
| **`[System.IO.File]::WriteAllText` 的相对路径会写进主检出**（2026-11-04） | .NET 用的是**进程工作目录**，不是 PowerShell 的 `cd`（`Set-Location` 只改 Provider 位置）。一条车道因此把 `scripts/headers.mjs` 写进了 `D:\Projects\Camel` | 写文件**一律绝对路径**；`[IO.File]::*` / `Out-File` / `Set-Content` 都按这条办。被写脏了先 `git -C <主检出> checkout -- <文件>` 复原，再在工作树里重写 |
| **验收写入必须与写入同一套路径解析**（2026-11-27，第二次污染主检出） | 车道用 `cd 'D:\Projects\Camel-wt\reuse'` 之后写 `$p='test/plans/probe/editview.plan.toml'` + `[IO.File]::WriteAllText($p, …)`：`Set-Location` 只改 **Provider 位置**，进程目录仍是会话工作目录，于是文件写进 `D:\Projects\Camel`（主检出）。随后它用 `Get-Content $p` / `git diff --stat`（都按 Provider 位置解析）验收 ⇒ 看到"什么都没发生"，实际主检出已被改。实测：`(Get-Location).Path` = `…\reuse` 而 `[Environment]::CurrentDirectory` = `D:\Projects\Camel`，`[IO.Path]::GetFullPath('test/plans/…')` 落在主检出 | ① .NET 写文件**只用绝对路径**（`(Resolve-Path …).Path` 拼，或先显式设 `[Environment]::CurrentDirectory`），写前打印一次 `GetFullPath` 的实际落点；② **验收要用同一套解析**：写用 .NET 就用 `[IO.File]::ReadAllText` 复核，写用 cmdlet 就用 cmdlet 复核，再用 `git -C <那棵树> status --porcelain` 确认改的是哪棵树；③ 文本文件优先用 `edit`/`write` 工具 |
| **golden 是阈值型资产：它的 0 只在"录它的那个尖端"上成立**（2026-11-27） | `dd7a87f190` 把 AST 记录录成 `0 stale`，`c3073972e1` 一合，同一份记录在 `36fc96b8b0` 上是 `4650 read, 3 stale`（同批别的枝改了三个 `.cml`）；更糟的是在旧尖端录完，改 `transforms.cml` 的那批一进就**立刻又 stale** | 录 golden 只在**将要成为下一批基点的尖端**上做，读数里写"量这笔时的尖端 sha"；`0 stale` 不带 sha 不算读数。谁改 `.cml` 谁负责让记录跟上 |
| **两个修复互相把对方的假设作废**（2026-11-27） | `1e97717d03` 给 `transforms.cml` 加 `import { is_same }` 是为当时**还没有自动 import**；`bfc5564a7c` 之后自由名字自动 import ⇒ 该行变多余且改变检查器绑定名字的路子，`transforms.cml:38` 报 `no diagnostic class`。两个父树各自 `0 of 734`，合并树 `1 of 734` | 这不是"谁写错了"：判据是**两个父树各自量都绿、合并树变红** ⇒ 去找"哪一行只对其中一个前提成立"，删/改那一行；别删断言、别改判据 |
| **推给 integration 的每一笔都必须是"枝 + merge"形状**（2026-11-27） | 合并位把一个单父提交（`4d4f90a1d2`，已编好、有 `camel-built` 记录）直接推，被钩子拒：`pre-push: (it has one parent) every arrival is a merge: merge the lane into integration and push that.` 改成"枝 + merge"（`49b3727d3a`，父 `124a145aa2 4d4f90a1d2`）才过；两棵树 tree 相同，读数照旧成立 | 推之前先看形状不看内容：**单父笔一律合成 merge 再推**；`git log --format='%H %P' -1` 看到两个父才算合法到达 |
| **一条类型写错的律体曾经把编译器打成 `SIGABRT`，当前树不可复现**（2026-11-27） | `lane-kinds-oper` 在 `zeros_like` 还是开形状 `(t: float[...]) => float[...]`、律体又写成 `zeros_like(one_hot(...))`（实参 `f32`）时得到：`Camel Invariant Violation: Location ../src/compile/src/gir/graph_encode.cpp(336)` / `Guarantee difference.empty()` / `node slots: draft has 1, frozen has 0`。签名改成 `::<T>(t: T) => T` 后**同一场景不再 abort**，而是先被类型检查挡住（`No matching function found for argument types`）；在 `publish()` 打点显示所有被 publish 的图 `liveNodes` 都非空（`draftNodes` 与它相等或差 1，正常死节点） | **不复现就不补**：本来要在 `rule_templates.cpp` 的 `publish()` 里加"`liveNodes` 空则拒绝"的补丁，前提没被证实，撤回。**绝不把 `graph_encode.cpp:336` 的不变量改松来"接住"它** —— 那道网是最后一道。复现配方（将来某组合重现时对照）：把 `zeros_like` 临时回退成开形状、律体写 `zeros_like(one_hot(labels, classes))`，跑 `-Plan test/plans/probe/t302_one_hot_law.plan.toml` |
| **golden 的差数会跟着尖端变，同一批活两小时后是另一个数**（2026-11-27） | promo55 在 `1c226f5d99` 上量 `3 stale`；`main-exit` 批次一进（改 `array.cml`/`prelude.cml`/`declared_int.cml` 并带进 5 个 `.cml` fixture），同一把尺在 `faa0167b1a` 上是 **`10 stale (5 mismatch, 5 missing)`** —— 差的不只是行数，是条目类型（多出 `missing`） | 让车道录 golden 时**不要给它一张旧差数表就完事**，要它"先 `-Check`、按尖端实际差数录、录完同树复检 `0 stale`"；我曾把 3 行的旧表当预期发下去，被现场纠正 |
| **表里有 `arity` 字段，但查表不看它 —— 字段存在，所以看起来是支持的**（2026-11-27） | `src/kernel/core/forward.cpp:159-163` 的 `ruleKeyOf(family, uri)` 只按 uri 命中即返回 `RuleKey{head, arity}`，`kRuleKeyExceptions` 里的 `arity` 从不参与比较 ⇒ 同一 uri 的第二条 arity（例如给 `:op/idx_arr` 的轴形式 `{":op/idx_arr", "index_into_axis", 3}`）是**死行**：同 uri 第一条先命中，3 个操作数的节点永远取到 2 端口的律，报 `RuleRefusal::Shape`（`walk.cpp:2547-2556` 用律的端口表比节点操作数） | ① 查表键必须带上区分维度（这里是 `operandCount`）：uri 命中但 `arity` 不等就 `continue`，不是 `return`；② 判"某族是否支持多形态"要看**查表函数用到了几个字段**，不看表里有几列；③ 兜底：没有任何一条匹配时行为与改前完全一致，不许"匹配不到换一种查法" |
| **后台 job 被回收 ≠ 远端 run 停了**（2026-11-27） | 车道的后台 job 包装进程被回收后，它判定"我这条车道没有任何在跑的进程，也不占槽"。实际 `camel-remote.ps1` 是"本地 `pwsh` → `ssh` → 远端 `bash run.sh`"三层：`pwsh` 死了，**`ssh` 与远端 `run.sh` 还活着**（实测 `ssh.exe` PID 74796 从 20:38:03 起一直活着、远端 `run.sh` 仍在编 `-O0 -g` 的 Debug 树），日志写进远端 `…/.remote-runs/*.out`，本地 log 停在最后一笔 | 判活按可靠度三级：① 本地 `Get-CimInstance Win32_Process` 里 `ssh.exe` 命令行含 `camel-remote-<树名>-`；② 远端 `ps -ef \| grep camel-remote-<树名>`；③ 远端 `node run-tests.mjs` 在不在。**只有 ①②③ 都空才算断了**；本地 log 的 mtime 会骗人。重启时先贴这三个读数，并把 `ssh` 的 PID 记进交回 |
| **构建记录必须落在第一父链上，落在第二父不算**（2026-11-27） | `scripts/hooks/pre-push` 沿 `git rev-list --first-parent "$remote_sha..$local_sha"` 走，遇到第一个有 `camel-built/<sha>` 记录的提交就 `continue 2` 整条放行；否则看该 commit 对**第一父**的 diff 碰不碰 `BUILD_INFO_ROOTS`。合并位曾以为"`2aec25ab88` 已编好"就能推 T5，实际 `2aec25ab88` 是 `a026b2df91` 的**第二父**、不在第一父链上 ⇒ 链条上的 `ec790e568a` 改了 `builder_call.cpp` ⇒ 没有尖端记录必被拒 | ① 每次 rebase/重挂之后**在尖端重编一次**；② 判"要不要编"看 `git rev-list --first-parent <remote>..<tip>` 里有没有 `camel-built` 记录，**不看两棵树 tree 是否相同**；③ 记录目录用 `git -C <任意树> rev-parse --git-common-dir` 定位（所有工作树共享一个 `camel-built/`） |
| **同一个"绿"还必须在同一个尖端上**（2026-11-27，接上一条） | 合并位自陈："我每批只贴了'该车道自己的读数 + `no new red against <sha>`'，但没有在集成后重跑那批碰过的计划" ⇒ `main-exit` 那批把 80 条期望留在旧语义上合了进来，直到整层晋级才暴露 | 成批合并后、推送前：① 在该批碰过的计划上跑一遍；② 与**同一个 integration 尖端**上同一批计划的红名单做差集；③ 差集非空 ⇒ **停下报协调者**判"预期变化（按原则重钉）/ 回归（`revert -m 1`）"，差集为空才编、才推 |
| **位置参数会把裸 token 静默吃成设置**（2026-11-04） | `camel-remote.ps1 -Path <wt> smoke` 里那个 `smoke` 会被绑到 `LocalConfig`——**一次看起来跑对了、其实读了另一个设置文件的运行** | 脚本加 `[CmdletBinding(PositionalBinding = $false)]`：按名绑定，裸 token 直接由 PowerShell 报"没有位置参数接受它"。**读起来对的运行比报错的运行危险** |
| **用 PowerShell 拼文档/代码字符串**（2026-11-03） | 双引号里写反引号包着的标识符时，反引号被当成转义（\b \f \t），标识符被吃掉几个字母（int→int、bool→ool、float→loat），肉眼几乎看不出来 | 用 `edit` 工具或单引号 here-string；写完用 `[regex]::Matches($t,[char]8).Count` 查一遍控制字符 | 含 sha/引号的句子一律用 `edit` 工具或单引号字符串（双引号里 `` `e `` 是 ESC，`e83fabea2` 会被吃成 `83fabea2`）。 还有：**给"不精确"写过理由 ≠ 不精确是对的** —— 凡是决定保留一个不精确的东西并给它写了理由，都当红灯看（2026-11-03 作者一句"a declaration is the contract"推翻一轮口径）。
| **碰一个文件的任何一行，都会让它里面历史的 ruling 引用重新变成"新增行"**（2026-11-27，`onnx-run` 推 integration 被钩子拒） | 钩子量的是"这批改动区间里的注释行"，不是"这次新写的注释"：`onnx-run` 只改了 4 条 refusal 用例与 `export.cpp`，但文件里**早就存在**的 `(D-1127-213, form 乙)` 之类括号被重新计入 ⇒ 6 处 `process traces in comments` 拒收。判词原文：`A comment says what the code does and why; drop the dated ruling, the handover path, the role, the host, the refactor step, the lane name, the work item number and the commit hash.` | 改动一个文件之前先扫一遍它里面的 `D-\\d{4}-\\d{3}` 与 `Lane-Reading`/车道名/主机名；**要改那个文件就顺手把越界的引用删掉**（只删括号、不动句子其余），否则会在推送时被计入"新增行"而拒收。文档里可以写编号，**源码注释里不写** |
| **读数是 0，先怀疑量具：三条老正则匹配不上新形状，被算成"没有"**（2026-11-27，`task-330`） | `check-arrangeable` 报 `read=0`，看起来像"语料里一个可调度的程序都没有"。真因是测具陈旧：三条老正则匹配不上 pass 现在的行形状，而脚本把"没匹配上但有输出"记成 `skipped` ⇒ **量具不认一种形状时，读数会以"零"而不是"错"的面貌出现**。修好正则后 `read 3056/4133`；顺带发现 `loop_forever.cml` 那 258 s 变成 132 ms（原来测的是错的东西） | ① 凡是 `0` / 空集 / 全部 `skipped` 的读数，先做**正例对照**：拿一条确定会被量具认出来的输入跑一次，量具不亮就是量具坏；② 统计口径里 `skipped` 必须带理由（`ARRANGEABLE_SKIPPED <path> <refused\|declined>` 逐行打印），理由不能是"没匹配上"；③ 判"覆盖率下降"之前先核分母（当时按全部 tracked `.cml` 算 68.7%，剔掉 350 个非用例程序后是 73.4%） |
| **静默跨区：一颗节点"从来没进过循环"，连探针都看不到**（2026-11-27，`task-339`） | 逆序循环的变换里 `bodyCotangent` 恒为 invalid、却**不报任何 `arm-stop`**（所有 `arm-stop` 都同时置 `armsOk=false`，而它是真）。探针显示 `litCount=2` 恰好等于两颗种子、一步未传播：走查只处理 `nodeRegion(ref)==oldRegion` 的节点，而 stop 端口在**外层 region** ⇒ 那两个端口从来没进循环体，`hasLocal` 也不会为它们置真 | ① "走查走完了、账还是空的"这类失败，第一刀切在"**它有没有进过循环**"，不是"它有没有被拒"：打印 `hasLocal` / 点亮的节点清单，看集合是不是恰好等于种子；② 修法是**只为 stop 端口开一个口**（判 `ref` 是某个 stop ⇒ 投递后 continue），**不是放宽 region 过滤**；③ 破例必须附"非 stop 的跨区节点仍被跳过"的计数，否则"破例"与"放宽"在读数上分不开 |
| **例外表缺的不是一条律，而是一个维度**（2026-11-27，`task-317` 轴形式读） | `:op/idx_arr` 一个 URI 有两种 arity（2=元素读 / 3=沿轴读），例外表只按 URI 答 key ⇒ 3 操作数节点去要一条 2 端口律，引擎认 3、变换侧不认，报"has no forward rule"。修法不是加一条律，是 `ruleKeyOf(family, uri, optional<size_t> operandCount)` 多一个维度 | 遇到"同一 URI 不同端口数"的拒绝，先看答 key 的函数**有没有接计数**；`rulesets.cpp` 这类不接计数的调用方传 `nullopt`，保持逐字等价 |
| **`bash -n` 通过是"一台机器一个答案"，宿主上跑的脚本要以宿主 bash 为准**（2026-11-27，一笔宿主脚本改动差点把宿主全部运行打断） | 一笔宿主脚本改动把 `X=$( … case "$n" in ''|*[!0-9]*) n=0 ;; esac … )` 写进每笔运行都要 source 的宿主脚本：本机 bash 5.2+/5.3 `bash -n` 放行，宿主 `bash 5.1.16` **exit 2**：`line 362: syntax error near unexpected token ';;'`。机制：**bash 5.2 之前解析 `$( … )` 是数括号找结尾**，命令替换里裸的 `pattern)` 那个 `)` 被当成替换结尾；`dash -n` 通过、单行写法通过、把 `case` 换成 `if` 也通过。⇒ 一旦合进去，宿主上所有车道 `exit 2`（实测最小计划 `build 20.1 s` 被打断） | ① 脚本里**命令替换内别写裸的 `case` 模式**：写成 `case "$n" in (''|*[!0-9]*) …`（前导括号，POSIX 允许、所有 bash 都认）或抽成函数 ② 判"脚本能不能跑"要在**宿主 bash** 上 `bash -n`，不在本机 ③ 判"是不是换行/传输问题"时，先比 `sha256`（这次逐位相同）、再比 `file`/`od -c`、最后才归因；**"CR 为 0"只能排除换行，不能排除解析** |
| **改一整段注释会把刚删掉的 ruling 引用引回来**（2026-11-27，同一天第二次撞同一道闸） | 上一条说的是"碰一行就把历史引用变成新增行"；这一条是它的复发形态：车道**重写一整段头注释**时，把前一天刚被删掉的 `(D-1127-213, form 乙)` 又写回去了 ⇒ 推被拒（`process traces in comments: 1 … bad_axis.cml:5`）。删括号的人不是写注释的人，所以"上次刚清过"这件事在文件里没有痕迹 | 规则从"推前看一眼"改成**动作级**：① 重写注释段落之后、提交之前，重扫本文件里的 `D-\d{4}-\d{3}`；② 合并位在推前对这批改过的注释行做一次同一正则的扫描；③ 清引用时**只删括号、保住句子其余**（判词允许删 ruling 编号，不允许删解释） |
| **节点必须取自 `open(p)` 那张 draft，不能取自 `graphs_of(p)`／发布态**（2026-11-27，`case_study` 8 条红） | `034436d3de` 把 `graph` 迁成"draft 就是它编辑的那张图"：`open` 交回 draft、根查询改吃 draft（`nodes(d)`/`graphs(d)`/`params(d)`/`exit(d)`）、`replace(old,new)`/`erase(n)` 去掉前导 `t`。`examples/case-study/edits.cml` 没跟着迁：每个 rewrite 自己 `open` 一次，但待改节点来自**外部对 `graphs_of(p)` 的遍历** ⇒ 两张不同的图，运行期报 `Invalid argument of 'graph.replace': the node names a published program, and no edit changes a program.`（`RuntimeDiag::InvalidArgument 0x04000034`） | ① 一次 `open(p)`，nodes/graphs 都从这张 draft 上取，编辑完 `commit(t)`；**只读路径不 commit**；② 判"是不是两张图"看节点来源与编辑目标是否同一张 draft，不看类型对不对（类型全对，错在身份）；③ 包编不过时程序侧只看到 `PassNotApplicable: … does not compile`，真实行号被包住（见 `task-336`），别把"pass 不适用"当成"库没问题" |

## 护栏必须改写待删列表本身，不能只打印"跳过"（12-06 实测）

`seat-merge-2` 清宿主 `/tmp` 残留时写了一道"目录必须为空才删"的护栏，但 `rm -rf -- "${list[@]}"` 用的是**护栏之前**的列表：护栏只 `echo SKIP`、没有把条目从 `list` 里剔除，于是 196 个目录**全部被删**（每个都 `SKIP`、每个都删，日志自相矛盾）。删除范围没越界（严格等于清单），但这行输出会让下一个人以为"护栏起作用了"。

两条：

- **护栏要在"造列表"这一步过滤**（`kept=()` / `shopt -s nullglob` + 循环里 `continue`），`rm` 只吃过滤后的数组；**打印"跳过"与真正跳过必须是同一处判断**。
- **清单的列格式是隐式契约**：`awk '{print $3}'` 依赖"mtime 路径"两列，改了格式就会删错路径。要在删除前**重新生成清单并核前缀**，别复用一份来历不明的文本。
- 顺带一条事实：`~/camel-work/.records/cleanup.log` **根本不存在**——"删树写固定日志"这件事从未落地过（卡在等字段与探针的设计）。

**更正（同日实测）**：上面那条"196 个是空壳、784 KB"的判断**作废**——`find -printf "%k"` 只报**目录 inode** 的块数（恒为 4 KB），不含内容；真实内容要 `du -s` 递归，单个 1~2 MB，**实际回收 46 M → 19 M（约 27 MB）**，差 35 倍。另 `find … -mindepth 1 -type f` 写在**深度 1 的目录本身**上下钻不下去，`-type f` 匹配不到任何东西，于是"没有文件"也是命令写错、不是事实。
护栏那 196 次 `SKIP` **不是误报**：那些目录**确实非空**，护栏判得对；错的只是让 `rm` 吃了护栏之前的列表。

## 量目录大小：`du -s` 递归，别用 `find -printf %k`

`find -printf "%k"` 对目录只给 inode 的 4 KB；`find -mindepth 1 -type f` 若写在 `-maxdepth 1` 的目录名上，永远匹配 0 个。**报"空壳 / 多少 MB"之前先跑 `du -sh <路径>` 与 `du -shc <集合>`**，两者差一个数量级就说明量错了。

## `rebase` 只报冲突的文件，静默自动合并的"不该带的文件"要靠收尾检查（12-06 实测）

一条车道枝里带了两个 `internal/` 文件（协调者所有）。换底时只有一处报 `UU`（用 `--ours` 解决即可），另一处**自动合并、没有冲突**，于是 `rebase` 一声不响地把它留在 diff 里——直到收尾数 `git diff --name-only` 的 `internal/*` 命中才看见。

判据三条：① 换底后**数 `internal/*` 命中数**（不是"有没有冲突"）；② 看 `git diff --stat` 的总增减（两处各一行，`+127/−128` 会变成 `+125/−126`）；③ 摘掉静默带入的文件用 `git checkout <尖> -- <path>` 后 `git commit --amend --no-edit`，别在 rebase 里指望它出现。

顺带：`check-process-traces-commits.mjs` 只按 `origin/integration..HEAD` 算，传 `--range` 它不采用——读它的 rc 时要按它自己的口径复核范围。

## 量行数：`Measure-Object -Line` 跳过空行（12-09 实测）

`Get-Content <file> | Measure-Object -Line` 数的是**有内容的行**，空行不算：`internal/archive/board-items.md` 用它是 **5032**，用 `(Get-Content <file>).Count` 是 **6722**，差 1690（正好是空行数）。字节数一样（`git cat-file -s` 566320），所以"字节对得上"**不能**排除行数错。

**判据**：报行数时**两种数法都报并注明**（`(Get-Content …).Count` = 含空行；`Measure-Object -Line` = 非空行）。要跟别人的数对账，先问对方用的是哪种。

## `-Clean` 是独立动作，与别的动作同行会静默只清理（12-09 实测）

`internal/tools/camel-remote.ps1` 里 `-Clean` 分支末尾是 `exit $cleanExit`（在任何构建/计划/取数之前）⇒ `-Clean -Build release -Plan … -Entry …` 写在同一行时，**只会删远端 checkout 然后返回**：`rc=0`、没有构建行、没有测试行、`test/results/fetched/` 无新目录、`run-registry.jsonl` 里没有那趟的行。

⇒ **一次 rc=0 的"什么都没量"，而且看起来像成功**。正确写法是先单独跑一次 `-Clean`，构建/读数另起一趟。

**判据**：① 起构建前确认这条命令里**没有** `-Clean`；② 拿不到 `BUILD_EXIT` 的那趟记第三态（"未取得"），**不许当快或慢**；③ 判"这一趟真的跑了吗"看 `run-registry.jsonl` 有没有那行、`fetched/` 有没有新目录——**不看 rc**。

## 取文件不是只读：`-FetchFile … -FromThisRun` 会起一趟 run

`camel-remote.ps1 -FetchFile <rel> -FromThisRun` 并不是"把上次的文件取回来"：它按 profile 起了一次运行（实测 `test-tiers-thin exit 2`、`transfer 31.2 s`、**`build 19.3 s`**、`total 52 s`），然后才报 `run … has no <rel> … nothing was fetched`。⇒ **回取要占一个构建/测试槽位，而且可能什么都没取到**。

**判据**：起 `-FetchFile` 之前先想清楚"这趟值不值一个槽位"；**"取不到读数"的处置是记第三态并写明来源，不是换个命令再试一次**。

## `-QueueOnTreeLock` 挡不住"被 kill 的远端 run"

本地 `kill` 掉一条 `camel-remote` 调用**不等于**远端那趟停了：远端 `run.sh`（自己的 pid）还活着，继续锁着 checkout（`/tmp/camel-tree-*.lock`），后续每次都被挡成 `this checkout is held by another run`（`-QueueOnTreeLock` 等满 300 s 后 `exit 4`）。

⇒ **两件事一起做**：① 结束自己起的远程运行时用工具自己的关法 `-Cancel -CancelCheckout '<tree>'`；② 真要清残留锁，**按远端 pid**（`ssh` 上宿主按 pid 结束**自己那趟**，不按名字、不碰别人的 run），看到 `nothing on this machine is attached to it any more` 才算清干净。

**判据**：下一次运行从 `state=noslot` 变成能拿到槽位，才算锁清了；**不要用 `-Clean` 去"顺手清锁"**（那是删 checkout，另一件事）。

## `moved-entries` 的 map 必须先进提交

`check-moved-entries --before <基> --after HEAD` 读的是**提交里**的 `test/selection/moved-entries.json`：map 改动还在工作树、没提交时，报告里没有 moved 行，看起来像工具坏了。

**判据**：先 `git add` 并提交 map，再拿 `--after HEAD` 跑；报告里缺 moved 行时第一步查"这份 map 在 HEAD 里吗"。

## 文档批也走 `merge-batch`，不手工合并（12-09 实测；更正 `D-1207-492` 的 `D-1207-493`）

`88e3b19a28` 上 `coverage-table --check` 报 rc=1（`files` 散列 `69edc2ab…`→`e45ee257…`，`selection` 相同）。当时的第一反应是"改了生成物 inputs 的批得自己重生成"，还据此派过一张"交给 `merge-batch` 自己补这一步"的卡（`D-1207-492`）。**`D-1207-493` 更正了它，因果是反的**：生成物步骤（非 host 条目 check → 必要时重生成）本来就在 `merge-batch` 里，推前 `gateTreeToPush` 还会再核再补，**docs-only 批也走**。那次尖红的根因是**我（协调者）手工 `merge --no-ff` 再手推、绕过了 `merge-batch`**——**是我的错，不是工具缺一步**。**工具不改，改做法**。

- **文档批（fsh-dev）也一律经 `merge-batch`**（它支持 docs-only、不构建）；**不手工 `merge --no-ff` 再手推**。
- "改了生成物 inputs 的批要自己重生成"**不是规矩**：那是绕过工具才需要补的动作；按上一条走，这一步由工具做。
- 那次现场的修法是 `node scripts/coverage-table.mjs --tier fast` 重生成，复检 `identical sha256:276f469d…`。
- 回归测试 `81d6dd1b7a` 锁住"文档批也走 `merge-batch`"，随下一批到达。

**判据**：文档批到达尖上的形态是 `merge-batch` 的合并提交；手工 `merge --no-ff` 后手推就是绕过（`Lane-Reading: docs-only` 那类手推也算）。看到 `coverage-table` 一类生成物 `--check` 红，**先问"这批是怎么到的尖"，再问"生成物要不要重生成"**——顺序反了就会去改工具，而工具本来就是对的。

## 记账闸门只报告，判词要自己贴全（12-09；临时口径，出处 `D-1207-491`）

测试增减的闸门现在**只报告**：`check-moved-entries` 只列新增/消失/挪动、**永远 exit 0**；pre-push 只打印不拒；`promote` 缺用例时记 `missing_cases` 照常发布，`--accept-missing` 已删。工具改动随下一批文档合并到达；**到达后本口径作废，以工具的实际行为为准**。

- 合并位出账**自己把 `added/removed/moved` 与 `before/after` 贴全**——"0 added"也要贴，那是"没动映射表"的证据，不是"没检查"；工具不再替你判红。
- `publish` **不许再带 `--accept-missing`**；晋级遇到缺用例**直接发布**，不再补名单。

**判据**：出账里找不到 `added/removed/moved` 或 `before/after` 就是没贴全；`git grep -n 'accept-missing' -- scripts/promote.mjs` 应无命中（已落：合并提交 `0a1f237f85`）。
