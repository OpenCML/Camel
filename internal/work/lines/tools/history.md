# 工具与杂项 线 记录

## 2026-12-24T18:05+08:00 归档覆盖事件与 C-604 验收追加（D-1224-123）
- 事件：D-115 归档 `D:\Temp` 顶层旧日志时，第一批 `temp-2026-12-001.tar.gz`（6 个顶层文件 1.739 GB，压后 0.345 GB，已校验）被重跑失败批 010 时同名覆盖（脚本 batchNo 从头；原件此前已删；无卷影；不可恢复）；其余 9 批与 010 重跑（5374 文件，排 3 个 § 名）完好。已停删原件。
- C-604 验收追加四条：① 归档名带时间戳、同名即拒；② 先写临时名，entries/extract/hash 通过后再改名；③ 失败批不复用名、不删原件；④ 删原件前重新打开**最终**归档文件核对清单（不是核对临时写的文件）。用“重跑失败批”的自测钉住。
- D-1224-123 一至五：报 6 文件名单/大小/最后写入/生成者（从日志与清单取，不全写明）；逐个查副本（DSH 会话目录+C 盘原件、构建机 run 目录、归档仓库、卡 history）；余下归档逐包复核（条目/大小/整包解开）+包外清单，复核前不删原件；archive-push 克隆删前无未推 commit/stash 凭据。

### 2026-12-24T20:20 C-611 交回（moved-witness，`lane/C-1216-611-unitcache-order` @ `f2b038671b`）
- 只改 `test/tools/unitcache/main.cpp` +3/−2（门求值先于拼消息）；无 .cml/golden/plan 改动；规则 29 无期望改动。
- 四例点名绿 run `20261224_201020_58864_fw1v`（host tangshan88，-Build release，load 15.36 注记；build 复用）：`tools.facts/facts.self_check`、`tools.unitcache.record_survives_a_write_and_a_read`、`tools.unitcache.body_bytes_survive_a_write_and_a_read`、`modules.op_record/op_record.cpp_registration_states_panic` 全 pass；run 行原文 `[camel-remote] result: run 20261224_201020_58864_fw1v exit 0; host tangshan88; reds: 0`。
- `-NoBuild -Changed`（表 345）run `20261224_201447_14896_0t8w`：`[SUMMARY] total: 2, pass: 2, fail: 0`；`[NEW] 0 new red(s) against promotion 345, 0 more owned by a standing card`；exit 0。
- guards 0 above baseline；traces 1 commit/0 traces；AST 0 个 .cml 改动（本机缺 python3 未读，非 stale）。
- 前两次非读数：run2 12752 被断线截短；run3 绝对路径 `-Plan` 致 PLAN ERROR exit 2。
- 卡待落点后关。

### 2026-12-24T21:06 C-604 交回（快车道）；C-611 已交回
- 枝 `lane/C-1216-604-auto-cleanup` @ `53b0c179f8`（基 130c；10 文件 +1102/−20：camel-auto-cleanup.mjs/.test、camel-cleanup-policy.json、camel-log-archive.mjs/.test、camel-oversight/{cleanup,index}.js、package.json、camel-remote.ps1、selfchecks.plan.toml；无编译文件）；`camel-remote.ps1` 新增独占 `-CleanupOnly`（跳过 Publish-Run/Set-Holder、不取 checkout/build/test slot、复用 host sweeps；临时 .sh 经 scp 送 host 跑后删），`camel-auto-cleanup.mjs` 在 apply 时调用并把 `hostCleanup` 写进记录，report-only 记 `{skipped:'report-only'}`。host `-CleanupOnly` 实测 exit 0（244 s；staging refs 2570/removed 1/kept 2569、scratch 578/0、readings 回收 4 目录 14 MB+1 文件 2 MB、无 checkout 被删）。本地：auto-cleanup 12/0、log-archive 12/0、cleanup guard 105/0（78 skip）、remote-args 175/0、oversight self-check 12 files 0 failed、guards 0 above baseline。已知限制：先过 staging sync/push（~82 s）；idle checkout reclaim 仍只在低空间分支；expiredArchives 90 天未单测。
- 与 C-605-tmp 同改 `camel-remote.ps1`、并集 rc=0 → 同批快车道（seat-1 起，改该文件先最小运行）；C-604 已按 misc/tools 重绑。
- C-611 `f2b038671b` 交回已接受（四个用例 4/4；`-Changed` `0t8w` 2/2 `[NEW] 0`；规则 29 无期望改动）→ 1224-26 编译批候选。

## 2026-12-24T21:12+08:00 关卡 C-1216-604（f4a3a30606）：快车道落 integration 70985250a4（21:09）；自测 5 项+最小 host 运行 exit 0；-CleanupOnly host 实测 244s；guards 0；C-605-tmp 同批

## 2026-12-24T21:19+08:00 关卡 C-1216-611（078a7c015e）：1224-26 批落 177ab30b5a；读数为 [NEW] 0

### 2026-12-24T21:18 1224-26 批落 177ab30b5a；C-604 已关
- C-611（078a7c015e46）、C-604（f4a3a306064d）已合；两卡已关。C-604 卡关 --commit f4a3a306064d。

### 2026-12-24T21:50 C-603 派 graph-fuse（C-544 交回后）；C-604/C-611 已关
- tools 常驻线 0 条 30 分钟 → C-603（两台机器先盘点后删、一页）由下一条交回车道接：graph-fuse 在 C-544 交回后就地切 lane/C-1216-603-…；若 reds-448/rule-engine-b 先交回先给它们。

### 2026-12-24T22:15 C-603 卡面依据原文（D-1224-114 三 照录 + D-1224-126 补；卡面 200 字上限放不下，原文存此节，卡面引本节）

D-1224-114 三原文：

“三、甲的做法，两台机器一样，先盘点后删：
（1）D 盘列到二级目录、构建机列 ~/camel-work 与 /tmp 里属于我们账号的，每项写大小、最后改动时间、谁建的、有没有活进程或会话在用、能不能重新生成。
（2）可直接删的只有同时满足这四条的：Camel 的车道、合并位或晋级自己建的；没有活进程、活会话；git 树干净、没有未推或未存档的提交；内容能重新生成（build、out、旧安装、旧晋级树、旧日志、缓存），或对应的卡已关、枝已合。撤树用 git worktree remove，能不带 --force 就不带；删目录前先看一眼里面有什么。
（3）不删，只列名字和大小报我：负责人主检出和个人文件、别的项目、别人账号的东西、归属说不清的、有未提交改动的、读数或论文数据的唯一副本、refcount-base、正在用的树、构建机 camel-work 之外的一切。
（4）现有 14 条车道不停。构建机的在用安装库和 Camel.git 暂存库不动。
（5）交回：两台机器清前、清后的空闲各多少，删了哪些类、各多大，剩下最大的十项和归属。先把盘点结果报我一次，第（2）类不用等我回复就删。”

D-1224-126 对（3）末句的补充：构建机 /tmp 里我们账号自己的，满足四条且一天以上没动的整类可删，删前存名单；/tmp 里其余的仍只列。

执行注（协调者）：四条里有一条核不出来，就归（3），不删。

### 2026-12-25T23:05 工作站 git 三处慢/超时已定位（D-1224-157）：commit-graph 旧 + C-603 三个孤儿 du 扫 D:；C-634 关

- 工作站（22:54 采）：`git for-each-ref --no-merged=…` rc=0 但 **80.17 s**（不是失败，是慢）；`git fetch` 三次 25.0/22.0/22.7 s（rc=0）；CPU 35%、内存 16.7/63.7 GB 空闲、磁盘队列 0、D: 空闲 35.05 GB（未满）；TOP CPU 是 pwsh/WmiPrvSE/git；TOP IO 是 Code.exe 122 MB/s。
- 根因① **commit-graph 停在 12/03**（1.8 MB，verify rc=0 但旧）；② **C-603 三条孤儿 `du.exe` 并发扫 `/d/Projects`**（56020 自 22:09:24、32300 自 22:16:42、21268 自 22:41:19，父 shell 已退）压 D: 元数据 IO。
- 处置：`git -C D:\Projects\Camel commit-graph write --reachable`（106 s，rc=0）→ `for-each-ref` **1.78 s**；`fetch` 17 s；graph-fuse 结束三条 du + Robocopy 53344（其自己记录 PID），改串行单目录扫描。另在跑 git 全是车道 `camel-remote` 的 staging/scratch（正常）。
- C-603 清理进度：host `/tmp` 旧类（cml* 4.8G、merge* 618M、tmp* 196M、guards* 31M、child* 2.9M 共约 5.6G）+ 旧安装（c300-inst 3.3G + c359_lm_* 5.4G）已删，host `/` 空闲 69.5→85.3 GB、/tmp 38→27G；D:\Temp 旧 camel-remote-* 20,457 项/30.6G 单进程删中（名单 D:\Temp\c603-d-temp-remote-delete-list.txt）；Camel 32.38G、Camel-wt 18.41G 已量。
- C-1216-634 关（原因见上；非偶发）。
## 2026-12-24T23:28+08:00 关卡 C-1216-634（b3d41a7dae）：根因: commit-graph 旧(12/03)+C-603 三条孤儿 du 扫 D:；for-each-ref 80.17s->1.78s、fetch 25/22/22.7->17s(网络)；commit-graph write --reachable 106s、multi-pack-index write 2.3s

## 2026-12-24T23:28+08:00 关卡 C-1216-603（368d984725）：D 35.47->65.53GB、host / 69.5->94.7GB（/tmp 38->27G）；删 41.7G（第2类四条+名单先存）；第(3)类只列；三条 du/Robocopy 已清

### 2026-12-24T23:30 C-603 交回关单；C-650 开（每日清理加两条 git 维护）；D-158 收尾

- C-603 关（--commit 368d984725）：D 35.47→65.53GB、host `/` 69.5→94.7GB（/tmp 38→27G）；删 41.7G（第 2 类四条：host /tmp 旧类 5.65G、旧安装 5.38G、D:\Temp 旧 camel-remote 20,457 项/30.63G；名单先存）；第 (3) 类只列未删（Camel 32.38G、Camel-wt 18.41G、/tmp 余 27G、~/camel-work 119G 等）。三条 du（56020/32300/21268）+ Robocopy 53344 按 PID 结束。
- D-157/158 收尾：`count-objects -v`（约 10 分钟）count 484975、in-pack 771575、packs 70、prune-packable 2119、garbage 19（4B）；`git multi-pack-index write` 2.3 s rc=0；此后 `for-each-ref` 1.84 s、`fetch` 17 s（网络）。`commit-graph write --reachable` 106 s（只增；无 gc/repack/prune）。
- **C-650 开**（tools）：每日清理工具（C-604 那个）加两条只增不删 git 维护（单线程）：`git commit-graph write --reachable --changed-paths`；packs>50 时 `git multi-pack-index write`；不 gc/repack/prune；记前后 for-each-ref 耗时。
- C-634 关（--commit b3d41a7dae）。
## 2026-12-25T00:13+08:00 关卡 C-1216-660（e3d1af842a）：不用做：决策者已在 fsh-dev 改宽度（只 -Kind promote 到 16；合并位/车道仍 8；GPU 观测段最多 8），随 fsh-dev 快车道；本卡取消

## 2026-12-25T00:57+08:00 关卡 C-1216-662（82ab8f72f1）：快车道落 82ab8f72f1（f1210f2390）：camel-remote 注释与 cdbe861dd9 行为一致；无行为改动；最小运行 host 收尾 exit 0；guards 0 above；自测过

## 2026-12-25T00:57+08:00 关卡 C-1216-663（82ab8f72f1）：快车道落 82ab8f72f1（5f0641838c）：cpu_ms*4<=child_ms（原 *10）；规则 29 旧/新/依据在交回；waiting 例点名 PASS、busy 例为 345 既有环境红；guards/AST 0

## 2026-12-25T01:03+08:00 关卡 C-1216-650（1949e243cd）：快车道落 1949e243cd；主仓实跑（干净 develop 177ab30b5a2e，dry-run/--no-host）：commitGraph ok 3695ms；packs 81→MIDX ok 274ms；forEachRef 353→345ms（独立量 532→449ms，1764 refs）；无 gc/repack/prune，主仓干净

## 2026-12-25T01:16+08:00 关卡 C-1216-659（422dcda0d2）：1224-29 落 422dcda0d2：lane/C-1216-659-build-info-test-sources @07627a03be 把编进 install 的 test/cases 源纳入 BUILD_INFO_ROOTS 指纹；test-only 改动触发重建、其余 test 不纳；自测过

## 2026-12-25T02:18+08:00 C-1216-681 现场：fast-lane 检出被 C-569 车道的 -Changed 读数占 27 分钟
- run `58560-20261225014710`（01:47:04/01:47:10 起，`-Changed -ChangedBase origin/integration -Jobs 8 -QueueOnTreeLock`，cwd `D:\Projects\Camel-wt\fast-lane`，输出 `D:\Temp\c569-clean-changed.log`；fast-lane 是被分离的 `ae2d2c8fa32b` 文档提交）；发起者 = **C-569 车道（lane-p6-audit）**，本机父链 `33552 node dsh-subprocess-local/runner.js` → `18512 pwsh -Command Set-Location fast-lane; pwsh -NoProfile -File internal/tools/camel-remote.ps1 -Path fast-lane -Build release -Changed …` → `58560`。
- 宿主 ps：`4043230 4043188 27:18 bash /tmp/camel-remote-fast-lane-58560-20261225014710/run.sh`；父链 `4043188 sshd: zjwei@notty` ← `4043131 sshd: zjwei [priv]` ← `1790 sshd -D` ← 1；子 `4043240/4043923/4044466 run.sh` → `4084189 node scripts/test.js --changed --changed-files …/changed.txt --jobs 8 --build release --camel /home/zjwei/retained/s3-4-capture-1895705068/latest` → `4084644 run-tests.mjs` → camel `1728852`（`-t 4 --cache-dir …/fast-lane/tmp/test/run-4084644…`；**用的是留存 s3-4-capture 安装，不是 fast-lane 安装**）；`changed.txt` 18 行（program.cpp/reachable.*/gotovm.cpp/jvp_operator.cpp/vmap.cpp 等）。
- 栈：宿主**无 gdb/pstack**（`which gdb pstack` 空）；`/proc/<pid>/stack` 需 root 未取 → **未采到栈**。`plan.out` 已 27 分钟，feat/para 多例 TIMEOUT/重跑 FAIL（load 26.9–43.1），`grain.four_threads` 重跑 SIGSEGV；`keep_keeps_every_round.fvm` 自带超时却 24 分钟没被收走（C-681 查）。占检出期间 seat-2 的 C-638 快车道两次 `noslot`（不是它撞批）。
- 处置（D-1225-32）：只撤 run 58560 与 pid 4043230 的进程树（`-CancelCheckout fast-lane`），C-569 该趟读数作废、改在自己树重跑；**以后 fast-lane 检出只有快车道批能用**。
**02:22 补充（发起者落名）**：run 58560 的发起者**自认是 lane-kernel-tidy**（想拿当前尖的干净基线，错在 fast-lane 检出发起；该趟已作废；已告知以后只用自己两棵树）。同日它用 `frontend-typing` 做 **C-569** 的 16 个 NEW 对 347 归因；C-624 收尾后接着 C-569。**fast-lane 检出只有快车道批能用**。
## 2026-12-25T02:42+08:00 关卡 C-1216-605（cf8dcb2587）：12 check tools switched to tempDir with failure-path self-tests; 10 selfchecks added; remaining list 186 files; -Changed NEW=0; guards/AST/traces 0; rule 30 single source

**C-605 落点 `cf8dcb2587`（02:41:47，seat-2 快车道，`no compile` 16 文件）**：`lane/C-1216-605-temp-dir-tools` 换底后尖 `a609c65fdb`（基 7e006d341f，16 文件 +289/−58）→ 合并提交父 `ca8cb1f336` + `bd6599426d`。12 个检查工具切到 `tempDir` 并各带失败路径自测（9 新增 `--self-test`、3 既有扩展）、10 条 `selfchecks.tool_temp_dir_*` 入计划、`review-tools.test.mjs` 补拷 temp-dir 夹具；剩余清点 186 文件/223 提及/213 调用（`D:\Temp\C-605-mkdtemp-audit.tsv`）。读数：点名 17/17 PASS；换底后 `-Changed` fast `20261225_022248_52196_tfyu` 36/0/1（skip=host 无 pwsh）NEW=0；guards 0、traces 0、无 `.cml`/AST 变；规则 29 不涉、30 一源 `scripts/lib/temp-dir.mjs`。**C-1216-605 已关**；lane-fmt 转 C-656（tools，119G 分类）。**过程账**：首推两次被拒（我的 docs 推尖 0a3b→36427→6c506→ca8cb 移动了尖），02:41 从 ca8cb 重起后落；教训=during fast-lane push 不推 docs。
**C-1216-656 交回（lane-fmt；宿主活，无源码提交；枝 `lane/C-1216-656-camel-work-space` @ 0a3b4360f7 无提交）**：`camel-work` 四类第二层：旧安装 `retained` 普通 54 个/124G（0 删，仍被引用；>24h 的 22 个/25.3G 未删）；旧编译产物 `.tmp` 70→66 项、2.5G→1.5G（删 4 个 FE2 install 快照 `fe2-s3-snap-install`、`fe2-s3-loop-snap-cKRWTv`、`fe2-s3-loop-snap-EzpKrv`、`fe2-s3-loop-snap-ZfIgu9`，共 1,096,474,173 B；名单 `D:\Temp\C-656-delete-list.txt`；四条核对过：名单先存/无读数唯一副本/无活进程或链接/>1 天且 build-info revision 在 `Camel.git`）；缓存 `.readings` 3612 项/61G、`.slots` 4 活跃槽/26G、ccache 16G（只记大小）；旧晋级树 `retained/promotion` 2 个/639M 均 <1 天不删。未删：`.tmp` 余 64 项读数快照、`s1-3-syntax`（脏）、`node-kind-outside-261`（提交 `d32b56c72d` 未存档）、`.slots` 旧标签 11 项/1.9G。容量 02:40→02:44 df 79→90G free、`camel-work` 119→109G（本车 1.10GB，其余并发）。证据 `D:\Temp\C-656-handback.md`。**判：4 个 `.tmp` 快照属旧编译产物不属 `retained` 安装库，照卡判据过；C-1216-656 关卡（以本记录提交）**；lane-fmt 转 C-607（test-tidy）。
## 2026-12-25T02:53+08:00 关卡 C-1216-656（b58d65021d）：host-only: four-class table; 4 old .tmp FE2 install snapshots (1.10GB) deleted under four checks; retained libs and caches untouched; evidence in D:\Temp\C-656-handback.md

## 2026-12-25T03:22+08:00 C-684 完成（已合 develop 的本地枝清理；lane-nvm-residual）
- **删 34 / 留 1**（名单 `D:\Temp\C-684-delete-list.txt` 每条 sha、证据 `D:\Temp\C-684-evidence.md`、`worktrees-before/after.txt`）：34 条均 `^(lane|b)/` 且 `--merged=origin/develop`（7c0e306920；内容在远端 develop，lane 枝按规矩不推 origin）；`git branch -D` 全成功、不碰远端、不建 archive 标签、不切树；留 `lane/C-1216-633-exit-heap-corruption`（6556c96ae8f5，outline-id-free 占用、树脏 8、C-633 活车道）。本地枝数 844→811（期间他枝新增 1）；工作树集合前后一致（28 棵）。
## 2026-12-25T03:21+08:00 关卡 C-1216-684（a525953e8a）：34 of 35 merged branches deleted after checks (content on origin/develop, no worktree using them); 1 kept in outline-id-free (C-633 active, dirty); list D:\Temp\C-684-delete-list.txt; no remote or archive touched

## 2026-12-25T03:58+08:00 关卡 C-1216-654（清理：host /tmp 与 D:\Temp；lane-fmt）
- 枝 `lane/C-1216-654-cleanup` @`4ac14c937f`（原 55cd7a06d5 已 amend 去掉说明里的卡号）（空提交记四组/名单/容量）；C-607 工作先落 `lane/C-1216-607-fault-bounds` @`327421c423`（未推，暂缓待回）。
- **第 5 组**：删 `/tmp/vr-before/vr-before2/vr-after/vr-after2` 四目录 3,128MB + 同组 `vr-*` 小文件 10 项；顶层读数/探针先归档 `D:\Temp\archive\2026-12\c654-host\c654-host-readings.tar.gz`（130 文件）与 `c654-vr-extra.tar.gz`；owner=zjwei、age≥348h、无活进程、revision 均在 Camel.git。
- **第 7 组**：删 `camel3bd-2` 782MB、`c516` 632MB、`c1216_539` 671MB（满 24h 后核无进程删）；留 `aa2ff-out` 632MB（20h，下一轮 06:24 后）；顶层 58 读数先归档。
- **第 8 组** `D:\Temp` 旧 `c[0-9]*` 115 项（名单 `C-654-g8-items.txt`，1,995.6MB）：删 113（65 项读数日志先归档 `D:\Temp\archive\2026-12\c654-g8` 65 tar/196MB；47 项无读数；2 旧 install `c461-pos-a/b` 857MB）；留 `c366-base-size`（git 无 HEAD、1912 staged A，脏则留）、`c470`（9 文件 11.4MB，`ast.err.log` 被进程占用，已归档）；C-603 后新增 4 项另列 `C-654-g8-after-c603.txt` 未并。
- **第 9 组**：删 `c456-base-install`/`c461-clean`/`c514`（313/313/316MB）；留 `6ed4-out` 316MB（20h，06:53 后）；`/tmp/pointcore-nonconform-venv-RHfk4H`（hyzhen 361MB）留/只列；精确 `/tmp/pointcore` 不存在；`camel-remote-fn-values`/`small-ints` 现 **MISSING**（当时活跃 run 338MB each，本轮未删）。
- 容量：host `/` free 91,113,381,888 → 83,956,101,120（03:45，并发构建）；本卡 9 大项 du 合计 6,155MB；D: free 79.73GB→81.87GB（净增约 2.04GB）；证据 `D:\Temp\C-654-*.txt`、`C-654-handback.md`、`C-654-host-final-state.txt`；归档后无唯一读数丢失。
## 2026-12-25T03:46+08:00 关卡 C-1216-654（14fdf215fb）：groups 5/7/8/9 cleaned after owner/age/process/archive checks: g5 3128MB, g7 2085MB, g9 942MB, g8 113 of 115 items (65 reading logs archived first); kept aa2ff-out, 6ed4-out, c470, c366-base-size, pointcore (other owner); c603-after 4 listed; no unique readings lost

## 2026-12-25T04:49+08:00 关卡 C-1216-655（bebc381588）：/tmp/duckview: hyzhen owner, birth 2026-12-17 17:25:52, 136 files/0.84GiB (124 npz Real3D-AD 5 classes, 6 png, 5 py, stats, pycache), no .git/README/remote, not Camel; /tmp/pointcore absent (same as C-654); not deleted; hyzhen to confirm

## 2026-12-25T05:05+08:00 C-655 关（只读查两目录；lane-stream-s3-fuse）
- `/tmp/duckview`：owner `hyzhen(1026):hyzhen`，birth **2026-12-17 17:25:52.348 +0800**，mtime 17:27:37；136 文件 + pycache，905,513,761 B/0.84 GiB；顶层 124 个 `.npz`（Real3D-AD 五类：seahorse/car/candybar/airplane 各 25、duck 24）、6 png、5 py（get/pick/sea/final/show）、`stats`、pycache；**无 `.git`、无 README/remote**；创建顺序 get.py→all.png→pick.py→stats→sea.py→…→final.py/show.py→png，像逐写临时脚本现场，非 clone/copy；无活进程；未读脚本/数据内容。
- `/tmp/pointcore`：**当前不存在**（C-654 03:45 同；C-603/C-654 名单无删除记录）；邻近 `pointcore-nonconform-venv-RHfk4H`（hyzhen，361MB，12-01）仍在，其他 `pointcore-*` 研究现场亦在；无我们删它的证据。
- 来源判断：`hyzhen` 名下 `/mnt/data3/admin_user_4/hyzhen/Simple3D`（Real3D-AD__duck 等）与 `PointCore`（`p0e/mapping/starfish/*_bulge_cut.npz`）均非 git 仓库、无 remote；两处及 `/tmp/duckview` 搜不到 duckview 命名源文件；**不是 Camel 产物**；不能证明具体命令（未打开个人内容）；`/home/hyzhen` 不可读未绕过。处置：不删；需 hyzhen 确认。已关（只读、未写仓库）。
## 2026-12-25T05:32+08:00 C-681 交回（否掉卡前提；改 camel-remote 拒绝 fast-lane 检出的 plan 运行）
- 枝 `lane/C-1216-681-timeout-collection`@`3046b818c1`（基 f2c2c02295；+58/−0 两文件；未推、树净）。**超时器与用例没挂**：run 58560 日志 `stream.out` 第 6004–6005 行 `keep_keeps_every_round.fvm killed ... after 60190 ms cpu 58358 ms (97%)`，紧接 `[PASS] ... timed out on the first pass, passed in 67.33 s on re-run`；整趟是 21 个 plan 的 `-Changed`、12 条 `[TIMEOUT]`+双倍界重跑、load 26.9–43.1，取消时在 `[PLAN] feat.modules.json_value`、无 `[SUMMARY]`；24–27 min 是整趟占座。**谁起**：C-569 车道这一趟（history 首记 lane-p6-audit；02:22 发起者自认 **lane-kernel-tidy**），在 `D:\Projects\Camel-wt\fast-lane` 用 `-Changed -ChangedBase origin/integration -Jobs 8 -QueueOnTreeLock` 起跑；camel-remote 按检出叶名记成 lane `fast-lane`，看似无主。
- **修**：`internal/tools/camel-remote.ps1` 在 trace/transfer/build 前按 `scripts/fast-lane.mjs#writeState` 写的 `camel-fast-lane.json` seat 拒 plan/check/record 运行；`-Reserved -Kind merge/promote` 的快车道自身 host check 豁免；不硬编码路径。不改 timeout、计划、用例。规则 29 无期望改动；规则 30 n/a（未动 src/compile）。
- **读数**：`args.test.ps1` 177/0；`run-tests-gate.test.mjs` 40/40（含 silent.killed）；真实 `fast-lane -Plan smoke -Build release` **exit 2** 报“fast-lane watcher's checkout…recorded as lane 'fast-lane'”；guards 0、traces 0、doclinks 0；主树泄漏 0。详情 `out/handback-681.md`、`out/rule29-681.md`、`out/rule30-681.md`。
- 排最前（规则 10 工具/闸门修复；只动 internal/tools → 快车道单独成批；推前须在合并树经 camel-remote 真跑一次不带计划的最小运行）；lane-rule-engine-b 接 C-699。
## 2026-12-25T06:55+08:00 1224-44 C-691 落 `1bc7e3c08d`（关）；1224-45 C-681 等真补丁；C-692 本地尖 `8059ca96b5d9`
- **C-691 关**（1224-44 落 `1bc7e3c08d`；parents `f7bcb17219` + `f1821ad299`；`5efbc20c7d` 祖先 yes；基 03a4b9a44ffb；no compile 1 plan；moved-entries 9026→9026）。交回：1 文件 +8/−2 仅 `test/plans/feat/runtime/cost_probes_profile.plan.toml`（`opt::cse` 后显式 `rewrite::extract cost=rules::nodes`）；profile 2/2 PASS；`-Changed` 2 skip 0 fail；profile `-Changed` 2/2；rulesets+smoke 125/125；guards/AST/traces/doc-links 0；规则 29 未改期望、规则 30 仍只 rewrite::extract 一处；其观察开 C-704。
- **C-681**：`ls-remote` 该枝无新尖、本地仍 `e5de1081c3`（旧内容）；等 lane-rule-engine-b 真提交两处（豁免两种 `-Reserved -Kind merge` 活 + 拒绝语“用自己的工作树”）后给新 sha，seat-2 做规则 10 最小运行起 1224-45。
- **C-692**：本地尖 `8059ca96b5d9`（原 `212c8fce003b` 又变）；等换底读数（349 表 NEW=0、四 entry_capture、点名 `feat/modules/module_resolution` 的 `camel_home_that_names_nothing_is_an_error` PASS+树净）确认后 1224-46。
## 2026-12-25T06:58+08:00 C-681 真补丁 `5ad9f03a34`：两处已上，实跑读数待发
- 枝 `lane/C-1216-681-timeout-collection` 新尖 `5ad9f03a34`（基 `c1c58870fa`；2 文件 +20/−5：`internal/tools/camel-remote.ps1`、`camel-remote-args.test.ps1`）：① seat 检查也拒非 `-Reserved -Kind merge/promote` 的 `-RunCamel`；豁免仍管 merge/promote 两种活（自测补 `-Build release -RunCamel` 与 `-NoBuild -Check host-slots` 各一条 + 非 merge `-RunCamel` 拒跑对照）；② 拒绝语 `use your own worktree for this run: …`。自测 `camel-remote-args.test.ps1` 181/0（`out/c681-args-test4.log`）。两趟实跑（fast-lane 检出上两种 merge 活）在起；读数到后交回。已把新 sha 给 seat-2（核差→规则 10 最小运行→1224-45）。
## 2026-12-25T07:10+08:00 C-685 第一段交回 `d14fb58c34`；C-681 实跑齐（两趟 exit 0）；排 1224-45/47
- **C-685 第一段**（lane-nvm-residual，枝 `lane/C-1216-685-stream-value-run`@`d14fb58c34`，只含第一段）：新增负例 `test/cases/modules/autodiff/stream_param_call_refused.cml` + plan 条目（expect_exit=1、line=14、RuntimeError、四条 expect_output_contains、stdout 不含 loss；描述“传被调函数的流依赖被微分参数且被调函数用计算型 EACH 读它 → 拒绝并点名调用”）；单绿 run `052911_53380_l9hg` PASS；`-Changed`（349 表）`052...` run `051322_34700_gcxx` total 492/pass 354/fail 11/skip 127，`[NEW] 0 new red(s) against promotion 349`；11 = 9 在 349 表（loop_grad_tuple_state、loop_grad_struct_state.fvm、loop_grad_zero_rounds、loop_grad_iterable_length、loop_grad_in_place.fvm、loop_grad_composite_read.fvm、loop_grad_closure_in_body.fvm、loop_residual_grad.runtime.nvm、loop_residual_grad.macro.nvm）+ 2 归属既有卡（benchmark_gradients_vs_torch→C-682、loop_residual_grad.tape→C-685）；guards 0、traces 0、AST 6298/0 stale（`2bf023af96` 记 AST 行）；规则 29 新增负例非放宽。第二段：该负例 reader `last`→`first`（计算型 EACH）+ 按 D-1225-61（不加规则/native/#vjp；last=collect 再 last_arr、collect 恒等回传、fold 走 rewriteLoop、ending 终值四判据、判据用例 ×0/1/3 轮）；排 **1224-47**（C-681/C-692 后）。
- **C-681 交回齐**（`5ad9f03a34` 基 c1c58870fa，2 文件 +20/−5）：两趟实跑（fast-lane 检出，`-Reserved -Kind merge`）——① `-Build release -RunCamel typed_target.cml` exit 0（放行句、`RUN_EXIT=0`、`TREE_STATE=clean stage=after-plan`，run `052931_15876_v818`）；② `-NoBuild -Check host-slots` exit 0（`host-slots: exit 0`、`check-doc-links: exit 0`，checks 2 run 0 failed，run `053019_54640_r4mr`）；自测 181/0。seat-2 用 `5ad9f03a34` 作 **1224-45**（已在做规则 10 最小运行）。
## 2026-12-25T05:39+08:00 关卡 C-1216-681（b8ce953d08）：handback 5ad9f03a34: rejects plan/check/record/bypass runs on the fast-lane watcher checkout (seat from camel-fast-lane.json); merge/promote -Reserved exempt for -Build release -RunCamel and -NoBuild -Check host-slots (both exit 0); rejection names the user's own worktree; args test 181/0; no compile; rule 29 no expectation change

## 2026-12-25T07:30+08:00 1224-45 C-681 落 `b8ce953d08`（关）
- 1224-45 落 `b8ce953d08`（parents `9894fc8303` + `9e3f650628`；`5ad9f03a34` 祖先 yes；基 7a4ecba72f51；no compile 2 文件：`camel-remote.ps1` + args 自测；guards 0 above；moved-entries 9026→9026）。交回：fast-lane watcher 检出（`camel-fast-lane.json` 的 seat）上拒 plan/check/record/bypass 运行；merge/promote `-Reserved` 豁免两种活（`-Build release -RunCamel`、`-NoBuild -Check host-slots` 实跑各 exit 0）；拒绝语 `use your own worktree for this run: …`；自测 181/0；规则 29 无期望改动。**座位后续用新 `camel-remote.ps1`**；宿主 camel-run/host-slots 未动无需 install。C-681 关。
- 下一步：seat-2 等 C-692 换底读数（本地 `8059ca96b5d9`）→ 1224-46；C-685 第一段 `d14fb58c34` → 1224-47（起前核换底）；C-693 换底 `0c5ddc7c60` 读数中 → 1224-48。
## 2026-12-25T06:30+08:00 D-1225-72：tools 三卡 707/708/709（甲同车道一趟、乙清事项机制、丙重启未送达）；C-625 归 test-tidy 空车道；C-705 并入 C-693
- **tools 线（常驻线空）开三卡**：**C-707**（甲）构建机同车道只留一趟运行：`camel-remote` 起新一趟时同工作树、同分支、进程还活着旧一趟先 `-CancelRun` 收掉再排并打印收了哪趟；两趟并行须显式参数；登记里进程已不在的行不再列成“起步中”（现撤回的挂 20 分钟）。验收：自检两条用例、真实车道各试一次。**C-708**（乙）清旧事项机制：删 `scripts/work.mjs`、插件 `items.js` 及只被它们用的代码与文档；`internal/work/README.md` 改写成只讲线与卡；`internal/backlog.md` 先列尚未转成卡的未完成条目交决策者看、点头后再删；删前逐个查引用。**C-709**（丙）DSH 重启时未送达的派工正文：重启后补投或状态里标未送达。按序甲→乙→丙，同一条车道连做。
- **派工**：C-707 → 空闲的 lane-exec-unify（`lane/C-1216-707-one-run-per-lane`，从 048ea56b7587 起）；C-625（test-tidy，整段文字断言改验语义，分批交、一批一合、纯测试快车道）→ 接下来空出的一条车道，**普通线往后排**；C-572 段二先挂起（等 lane-fmt 段一落点/接口名）。C-705 卡面写“并入 C-693（同枝）”；lane-frontend-typing 绑定已改 C-693。C-685 第一段与 C-607 决策者抽查通过、收（C-607 已关；C-685 两段一卡留开）。
- **C-706 已落** `048ea56b7587`（merge `08ab5b366a34`，parents `3391d695d3`+`7f13255bf5`，no compile 1 file +2/−1；读数 run `055945_36784_oq5y` PASS 1/1）→ 关；C-692 换底到现尖重跑 `-Changed` 对 349 表 → 1224-48；C-682 → 1224-49；C-569 → 1224-50；C-702 换底后 → 1224-51。
- **C-702 交回**（lane-fact-layer，`lane/C-1216-702-run-closure-captures`@`9c21a4947da`，1 文件 `graph_walk.h` +10/−0：`forEachRunTarget` 跟 `graph.staticGraphRefs()`，即 `Program::traceGraphs` 读的同一张 `kGraphRefStatic` 表；未回退 `reachableGraphs`、未动 `resources.cpp`/`resident_capture.cpp`；`-Changed` run `055748_42220_z6lz` 2220/869/7/1344，7 红全 349 表内 NEW=0；host_mirror 单点 1/1、`host mirror captures verified`；06bba0bfa9 三例 3/3；直测得 h0 9 图/2 dl/0 captures → 18/4/1；`-Check all` 28 跑 25 绿，3 决定位红（conformance/model-generators/gate-static）与 walk 无关，model-generators/gate-static 在基 f2c2c02295 同红同文；规则 29 未改、规则 30 同一张表）。已令换底 048ea 重跑 -Changed → 1224-51；C-702 落点后关 C-639。
## 2026-12-25T07:00+08:00 C-707 交回（快车道）；C-682 ⑤ 未做到、开 C-710 不拦；C-667 只读 prep 完
- **C-707 交回**（`lane/C-1216-707-one-run-per-lane`@`5e24346432`，基 `cf8dafb85a`，2 笔，5 个工具文件）：同车道收旧趟（`same lane ... -CancelRun` 打印、旧 G cancelled/新 H done）、死进程行关 abandoned 带 finishedAt（panelIsLiveRun=false/statusOpen=false）、`-AllowParallel` 实测；`run-registry.test.ps1` 19/0（新两例四条：latest 每 run 一行、死行 abandoned、lane 只选同树同分支活趟）、`camel-remote-args.test.ps1` 181/0；guards 0、traces 0、doc-links 60、PS1 解析 0；规则 29 未改期望（README 14→19 实测 19/0）、规则 30 n/a。**含 `camel-remote.ps1` → 快车道前先规则 10 最小运行**；seat-1 起。落点后关。
- **C-682 ⑤（未做到，不拦 C-682；开 C-710）**：提交未改被调图时入口 `main` 函数值仍指旧程序——`Builder::buildEntryCall` 放 root 图静态槽的 `Function`（常量/静态槽，`src/compile/src/gir/builder.cpp`）带旧 `Program*`，`rebindProgramFunctionValues` 只按 program 图集走、没走到入口值；`para.handoff/commit_made_no_append` 实测 `appended=4`（`graphs=5 bytecodes=75 calls=1 interpreters=1 appended=4`，release run `20261225_025838_51808_2tqa`，C-688 卡原文；7efa 上没另起重读数）。**C-710**（function-value）记此余项：入口 main 值随新程序重绑、appended 回 0、C-688 期望改回 0。C-682 现起 1224-50（`7efa5efcd903`，基 `5f9808ad24`，慢红 benchmark 54.64s/vjp 7.38s PASS，range-diff 5 笔全 `=`），落点后关（不因⑤拦）。
- **C-667 只读 prep**（lane-stream-s3-fuse）：六条 nested/transforms 红原文（nest_square/nest_cube/nest_quartic nvm；nested_grad_min/nested_grad_through_a_binding/hessian_of_a_quadratic 四后端）均 `transpose has no transpose for this function`、cause `param at position 3 reads a value this call does not carry`；缺的是骨架 6.1 闭包规则没做全（`call_func.cpp:131-321` 只有 carrier 是 Port 才按 `transpose(v)(ct)` 转，体内有捕获的闭包走不到；`signature.cpp:331-339` 自述；`transforms.plan.toml:1205-1206` 自述缺“捕获作转置后被调的额外参数”）；端口机制已在（`signature.cpp:250-273`、`walk.cpp:366-377`），不另造；依据 `transforms/README.cn.md:46-48`、`skeleton.cn.md:122,130-140`、旧稿 `nested-transforms.cn.md:65-77`；`forwardCore` 对 Call 无复制支路（`walk.cpp:1179-1187`）待诊断一趟确认。建议绑定后先点名诊断一趟抓真实 `TRANSPOSE ... skip=` 行；等 C-664 落点（1224-53）后绑。
- 队列：1224-50 C-682（seat-2 编中，compile 19/24；起时撤了 refcount-count 活 run `39708` plan 阶段）；**C-707 快车道（seat-1，最小运行）**；1224-51 C-702、52 C-699、53 C-664、55 C-700。351 seat-1 watcher（C-693/C-700/C-682 任一落或 07:15）。
## 2026-12-25T07:05+08:00 C-699 换底收（排 1224-52）、C-571 开工（rule-engine-b）；C-708 范围裁；旧枝 589/626 存档后删
- **C-699 换底交回**（`2ba69f3975`，基 `d63fc41539`，2 笔 7 文件 +117/−42；range-diff 2 笔 `=`；profile 2/2 PASS run `061725_52388_25qm`；`-Changed` 对 349 表 NEW=0（1350/718/8/624，8 红表内）；AST/guards/traces 0；合现尖 clean `0aae1b4f21`）→ **排 1224-52**。
- **C-571（不是 C-574）**：开放资源判定沿类型成员统一递归 + `holder_field_write`/`write_handle_via_slot` 期望 + 旧路真删 = C-571（C-557 第二段）；C-574 是 Python 宿主传回调（卡面“不排本轮”）。已改绑 lane-rule-engine-b 到 C-571，枝 `lane/C-1216-571-open-resource-types` 从 `3e26cccdd3` 起（C-699 枝 `2ba69f3975` 留）。现状：`isOpenFunctionValueType` 只看顶层 FunctionType 资源 Generic；`functionTypeHasOpenFunctionSlot` 只扫 with/norm 直接参数；`fillOpenFunctionParameters` 只填直接槽；compile 的 `builder.h#isGenericHere`、`overload_candidates.cpp#genericFunctionNode`、`type_checker.cpp#functionIsGeneric`、`overload_resolver.cpp#genericNode` 仍旧直接参数口径；`forEachTypeMember` 尚无（C-577 的 type-var 缺口不在本卡）；按 D-1224-87 改。
- **C-708 范围裁**（lane-exec-unify）：backlog 全列（A 有状态未完成 1194 + B 状态读不出 890，每条 编号/状态/原文）成文件交我转决策者，**点头后才删**；读 backlog 的代码逐处列（`scripts/backlog-open-rows.mjs`、插件 measure/rules、`red-table.mjs`）：只服务旧机制的删、兼作他用的只剥 backlog 支，改闸门判断的先停报；旧 `internal/work/<编号>/` 27 个与 `bindings.md` 不整删（规格页被引用，待归档另议）；只按引用清 `lines-spec.cn.md`、`bindings.md` 无人引用才删。
- **旧枝存档后删**：`lane/C-1216-589-loop-rounds`@`bc3a559861`（2 独有：可拆 LOOP 收集数组用例+AST）、`lane/C-1216-626-leak-side-table`@`058a13b105`（3 独有：根图值最后用处归还、counts leak 死持有者形态、judge 前清零计数持有者）——均无工作树、>105 落后、无人在做；打本地 `wip/` 存档标签后删本地枝（远端无同枝）；卡 C-589/C-626 仍开。
- **351**：按 D-1225-76 二——截至 07:05 C-693/C-700/C-682 均未落，seat-1 挂 watcher，一落即起或 07:15 无落也起（develop 落后 131 笔的插件提醒按此裁定不动）。
## 2026-12-25T07:12+08:00 D-1225-79：C-710 加两处（一图两表、bindInstanceTable/attachProgramTable 收一处）；C-675 键等计数；C-667 开工；C-695 裁 A；C-633 TSan 归 C-694；C-571 口径
- **C-682 抽查过、收、不撤，351 照跑**（351 job `20261224-225658-291da460`，pin `291da46064`，06:56:59 起，baseline 349 表 118 行，--publish --jobs 16）。
- **C-710 加两处**（一图两表 + 抽查两处 + ⑤ 一起做，卡文已改短）：① 一张图被两个不同模块的图拿着时归哪张表看遍历先后（`program.cpp` 的 offer 与函数值处都是 `it->second = table`，后到覆盖先到）→ **两张表不同就先看这张图里按名字的调用在两张表里是否解析到同一目标，相同则任取，不同报错并点名两个持有者**；**先加一次计数报全部计划里撞上几次**，为 0 就只留报错一支。② `rule_templates.cpp#bindInstanceTable` 与 `definitions.cpp#attachProgramTable` 同一段抄两遍（取入口程序表集、给每张图配表、rebind）→ **收成 runtime 里一个函数、两处都调**（规则 30 给代码行）。**C-675 的键（闭包程序由图版本与环境表唯一确定）与①是同一件事两面：先做 C-710 计数，再定 C-675 键**（p6-audit 补 C-675 读数照旧）。
- **C-667 改绑 lane-stream-s3-fuse 开工**（空出车道接；red-tests 与 defects 两条线现在没人做）：从现尖 `291da46064` 起 `lane/C-1216-667-nested-transpose-rules`（不用旧空枝 `44cc3a432d`）；先一趟点名诊断抓真实 `TRANSPOSE ... skip=` 行，再按骨架 6.1 闭包捕获作转置后被调额外参数，六条转绿摘 known_fail，规则 29/30、-Changed、guards/AST/traces。C-664 在 1224-51 批内，不挡 667。
- **C-695 b3 裁 A**（lane-reds-448）：Count 分支收尾不 sweep → sinceSweep 不清零、预算不重算（`gen.cpp:664-676` vs `:1029-1041/:1094-1100`），过 32MB 后 `:513` 永真→每 safepoint 收一次（by_elder_exhausted=12556）；把“预算=地板或 growth_percent×存活”提一份小函数、Count 分支与 sweep 共用（清零+重算），Count 不扫值、不改语义；B 不取。归 C-695 修。
- **C-633**：TSan 30 后 19/30 race、34 条全计数家族（`applyRefActions`20/`retainTracedCount`9/`giveBackTracedCount`3，站 `applyRefEntriesAtCallForTail`/`applyRefEntriesForLoopExit`，main 普通写 vs worker 原子读、值未标共享），非 count 家族 0；容器/handoff 最小证明 20/20 0 race → 归 **C-694**（落点后 lane-loop-delivery 回 TSan 30 应 0）；C-633 按“600/600 0 崩+根因 C-693/C-705+计数家族留”交回，不扩修；C-693 落点后去重复两笔换底，无自己提交则随落点关。
- **C-571 口径**（已审 evaluation.cn.md :166/:175/:186）：`write_handle_via_slot` 取 A 精确（`uses f` 按实参回调资源、模板实例化；若现状已精确只改 desc/注释）；`holder_field_write` 字段开放函数→Holder 模板、经字段调用精确；`err_atomic_unknown_footprint` 属本卡要翻负例（字段开放函数由构造处实参填上→足迹可定→不再拒，改编译/行为正例；定不全才拒），-Changed 里逐条带依据报。
- **C-707/C-625**：快车道（seat-1）合并批 C-707@`5e24346432`+C-625 第一批@`a559852249`（含 `camel-remote.ps1`，先规则 10 最小运行）。**C-689** 定因并进 C-688（wait 0→2，exec-relation.cn.md:89,91），C-688 落点后关 C-689；lane-stream-s3-fuse 的 C-689 枝零独有已删、wait-fallback 树已释放。
- **C-701** 修向收（D-1225-78）：按读者分、按一条规则（现有“交回操作数一部分”的登记）、只改该下载后必经它的读者；验收 to_host=407,080+960+8、每轮 8 B、加“一叶同时被设备段与主机读只下载一次”小用例。
- 队列：1224-51（seat-2，06:57 起）三枝 C-702+C-699+C-664；C-700 读数约 07:35 齐、下批；C-675 读数 lane-p6-audit 补；C-680 lane-moved-witness 做；C-694 lane-graph-fuse 裁“循环结果别名 + 实参交接”在 planRefRows 判 rb 处改；C-633 lane-loop-delivery 读数收尾。
## 2026-12-25T07:09+08:00 关卡 C-1216-707（f917c2b26b）：handback 5e24346432 landed af375c2ba4 (fast lane with C-625 batch1; 5 tool files; no compile; rule10 minimal run on merge tree 20261225_065408_54556_jrsc rc=0): run-registry 19/0, args 181/0, old-run end and dead-row abandoned proven in real lane

## 2026-12-25T07:20+08:00 D-1225-80 回执与落点：1224-51 三枝落 b94d236723（关 702/699/664/639）；C-707 关；C-708 backlog 处理法；C-695 改 B；C-633 收；C-571 同意
- **落点 `b94d2367231e2d`（07:10:4x，1224-51 三枝一批，seat-2）**：parents `f917c2b26b`+`18bf9832c8`（合并提交 built at 18bf9832c8：C-702@`a4b3a23e2d`、C-699@`2ba69f3975`、C-664@`9d94e38925`；compile 8/10 文件；build ~5min；到达重合并两次；`moved-entries 9019→9019`）。三枝祖先 rc=0。**已关 C-702（red-tests；顺关 C-639：C-702 落点即 host_mirror 1/1 run `062015_57716_o082`）、C-699（prl）、C-664（defects）**。C-707 落 `af375c2ba4`（快车道含 C-625 第一批；no compile；规则 10 最小运行 `20261225_065408_54556_jrsc` rc=0）→ **已关 C-707**；C-625 留开（还有后续批）。
- **C-695 b3 改裁 B（D-1225-80 二）**：Count 下 major 只扫图空间、不释放值（gen.cpp:660 起），“分配了多少值”不代表垃圾，A 只少白跑几趟。**Count 模式下三处按值体积催收都不发请求**（elder `:513`、elder 块 `:166-169`、大对象 `:488-492`），**写成一个共用判断** `valueVolumeAsksForCollection()`（`collectorMode() != Count`），三处都先过它；**图空间照 `--gc graph_mb` 催；堆上限（`checkHeapLimitUnlocked :452`）不动**。lane-reds-448 先核已过：Count 下图空间催收在（`--gc graph_mb=1,kind=count` graph_space_vjp 300 轮 exit 0，major=10 全 by_other=10 图空间预算，graph_collections=11、live_max=1397/final=1107、graph_peak_kb=1562、peak 持平；同读数 host `20261225_062436_50508_s04f`）。C-700 读数链跑完再切 `lane/C-1216-695-…`（基 e2d9）。
- **另开 C-711（refcount-default）**：lane-reds-448 观察——Count 下 `largeBytesSinceSweep_` 也从不重置，`oldBytesHeldUnlocked()` 把它计入 held（`largeLiveBytes_+largeBytesSinceSweep_`）→ `--gc heap_limit_mb` 下把已释放大对象累计字节算进 held、可能提前拒；先测一条读数再按 C-518/S1 口径定修法；C-695 的 B 不动它。
- **C-633 收，并进 C-693 那一批**（600/600 零崩，与 C-705 同因）；34 条计数家族竞态是真竞态：**C-694 落点后回跑 TSan 30，若不归零单开一张卡**查“值交给别的线程前没标共享”是哪个交接点，不留在 C-694（lane-loop-delivery 跟）。
- **C-571 口径决策者同意**（以 evaluation.cn.md 为准；足迹能由构造处实参定出来就不拒）：write_handle_via_slot 取 A 精确、holder_field_write 字段模板后精确、err_atomic_unknown_footprint 翻成正例，-Changed 新翻逐条带依据报。
- **C-708 backlog 处理法（D-1225-80 一）**：决策者已看 backlog，不逐条转卡，按下列处理后可删、清单文件不入库（Git 历史可查原文）：① C-1210 及以后未完成约 16 条逐条过：582/583/585/587/588/589 认卡（560/583/584/585/586/589 是卡），没有的补开 prl 卡；330/331/333 合开一张 defects 卡，先现尖 Debug 点名跑，绿了就关；C-1210-794/795/797、C-1216-227/228 点名跑或读现状，已好写一句关、没好开卡。② 更早一律过期；例外：编号被 known_fail 或红表引用的改指现有卡再删。③ 读 backlog 的代码逐处剥。lane-exec-unify 照办，做完删 `internal/backlog.md` 与清单。
- **C-667 已改绑 lane-stream-s3-fuse 开工**（D-1225-79；空出车道接；从 `291da46064` 起）。**C-689 已并 C-688**（C-688 落点后关 C-689）。