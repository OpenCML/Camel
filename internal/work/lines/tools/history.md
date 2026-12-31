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
- **第 9 组**：删 `c456-base-install`/`c461-clean`/`c514`（313/313/316MB）；留 `6ed4-out` 316MB（20h，06:53 后）；**别的用户**一处 venv 目录（361MB）留/只列；精确目标目录不存在；`camel-remote-fn-values`/`small-ints` 现 **MISSING**（当时活跃 run 338MB each，本轮未删）。
- 容量：host `/` free 91,113,381,888 → 83,956,101,120（03:45，并发构建）；本卡 9 大项 du 合计 6,155MB；D: free 79.73GB→81.87GB（净增约 2.04GB）；证据 `D:\Temp\C-654-*.txt`、`C-654-handback.md`、`C-654-host-final-state.txt`；归档后无唯一读数丢失。
## 2026-12-25T03:46+08:00 关卡 C-1216-654（14fdf215fb）：groups 5/7/8/9 cleaned after owner/age/process/archive checks: g5 3128MB, g7 2085MB, g9 942MB, g8 113 of 115 items (65 reading logs archived first); kept aa2ff-out, 6ed4-out, c470, c366-base-size, an other-owner directory (别的用户); c603-after 4 listed; no unique readings lost

## 2026-12-25T04:49+08:00 关卡 C-1216-655（bebc381588）：一处**别的用户**的目录：birth 2026-12-17 17:25:52, 136 files/0.84GiB (124 npz Real3D-AD 5 classes, 6 png, 5 py, stats, pycache), no .git/README/remote, not Camel; 另一目标目录 absent (same as C-654); not deleted; 别的用户 to confirm

## 2026-12-25T05:05+08:00 C-655 关（只读查两目录；lane-stream-s3-fuse）
- **别的用户**一处目录：owner **别的用户**，birth **2026-12-17 17:25:52.348 +0800**，mtime 17:27:37；136 文件 + pycache，905,513,761 B/0.84 GiB；顶层 124 个 `.npz`（Real3D-AD 五类：seahorse/car/candybar/airplane 各 25、duck 24）、6 png、5 个临时脚本、`stats`、pycache；**无 `.git`、无 README/remote**；创建顺序像逐写临时脚本现场，非 clone/copy；无活进程；未读脚本/数据内容。
- 另一目标目录：**当前不存在**（C-654 03:45 同；C-603/C-654 名单无删除记录）；邻近**别的用户**一处 venv 目录（361MB，12-01）仍在，其他同前缀研究现场亦在；无我们删它的证据。
- 来源判断：**别的用户**名下两处研究目录（均非 git 仓库、无 remote）；两处及该目录搜不到同名源文件；**不是 Camel 产物**；不能证明具体命令（未打开个人内容）；其 home 不可读未绕过。处置：不删；需**别的用户**确认。已关（只读、未写仓库）。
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
## 2026-12-25T07:26+08:00 晋级 350 发布（pin 291da46064）、C-688 交回与快车道、C-667 扩圈、C-708 DEBT 五条裁、C-718 开
- **晋级 350 已发布（seat-1，job `20261224-225658-291da460`，pin `291da46064`，06:56:59→07:22:13，--publish --jobs 16）**：终态 `no new red`；develop=`291da46064d6eeebd16c22f69e6088069f57af16`、tag `promotion/350`；records `record/promotion-350-291da46064d6`@`d8477630767a` 落 integration `d50416e5cfdb`（现尖）；retention drop 348（keep 349/350）；`[records] 9826 cases, 118 red, 0 new, 0 new crash`，新表 118 行与 349 表逐行相同；`[tier] fast: 509 plan file(s), 9826 declared`；`[SUMMARY] total 9826, pass 9651, fail 118, skip 53, skipped by build 34, known 4`；三数 `build 45.7s / test 381.5s / total 427.2s`、CPU 9769/9826 (1854.1s)、`waited 706s`；load 53.97→55.29；missing 31 = C-607 撤掉的 counted-box probes（`probe.lease_width.*`、`probe.refleak.*`）。**GPU 段（report-only）**：`check=gpu-plans total=187 pass=123 fail=12 skip=51 refused=5`；7 红、7 new against 349（349 那次 160 skipped 读数弱，记录 reds=[]）；`softmax_operators` 已录；6 未录：`c2_training_cpu_cuda`（C-701 在办）、`private_pullback_host_observation`（C-639，C-702 落 `b94d236723` 已修，在 pin 后）、`static_loop_device`/`multi_state_loop_device`/`nested_loop_state`（C-641）、`loop_boundaries_faults_permissions`（gpu/tiles.plan.toml:863，原无卡 → **默认开 C-1216-718（red-tests）**）；5 refused=GpuScopeUnsupported。
- **C-688 交回**（lane-prl-each，`lane/C-1216-688-prl-bytecode`@`5b9abaf921`，3 笔 6 个 test 文件 +134/−5，无生产改动，C-689 并入）：profile 6 条 PASS run `20261225_070309_48756_cf39`（`commit_made_no_append`、`commit_made_then_edit_takes_int.{nvm,fvm,jit,prl}`、`wait.p2_blocking.prl_t2.counts.prl`）；`-Changed` vs 349 NEW=0（6319/6207/80/32，run `064626_49672_kb21`）；AST 6298 checked/0 stale（`072327_52592_m8gw`）；guards 0、traces 3/0、doc-links 0；规则 29 三条：`para.handoff/commit_made_no_append`（appended 0→4 + graphs=5，依据 D-1225-71；非放宽）、desc 挂 C-710、新增 `commit_made_then_edit_takes_int`（四后端，新覆盖）、`wait.p2_blocking.prl_t2.counts.prl`（fallback_other 0→2，依据 exec-relation.cn.md:89,91 + D-1225-65/71；非放宽）；规则 30 n/a。**交 seat-1 快车道单枝**（`no compile`；350 表基线）；落点后关 C-689；C-697 从 `d50416e5cf` 起新枝。
- **C-667 诊断改向、裁 A 扩圈**（lane-stream-s3-fuse，枝 `lane/C-1216-667-nested-transpose-rules`）：`--trace transforms` 实跑 nest_square（std::nvm，run `071149_34740_shuc`）**没有** `TRANSPOSE ... skip=call-value-missing`；墙在 split：`REINTERP split function=jvp_of___g_816____first_with_as_param skip=forward construct=a tangent of a call ... the value half hands the call's linear half on lifted, and this read is not that lifted type`（vjp.cml:185 的外层 grad `split_transpose(jvp(first_with_as_param(f)))`）；点名慢条目 `nested.nest_square.nvm` run `071348_52836_u3i9` 仍 XFAIL；同墙被负例 `autodiff.refuses_nested_grad`（`autodiff_library_reverse.plan.toml:576-584`）钉住；六条 `known_fail_reason` 的 transpose 墙是旧读数。**裁 A**：C-667 扩为“外层 cut 的 forward 规则（call 的 linear half 被 lift）+ 负例改判（规则 29，12-04 起那条“not built by this cut”限制解除→正例）+ 骨架 6.1 transpose 闭包捕获”，六条转绿为准；先①split 规则，翻绿的 C-668/C-669 条目在交回点名（不重做其活），③transpose 捕获，④负例与 known_fail_reason 按规则 29，⑤-Changed NEW=0、guards/AST/traces、规则 30。
- **C-694 第一版未命中**（lane-graph-fuse）：按“该值槽==loop 初始状态槽且 loop 结果 kept”判 value38 未命中（loop54 `slots[0]` 不是 value38 的 slot29；**loop54 begin=49/condEnd=49/pos=54，node39=39 在 loop54 之前**）；value38 vtopo37 Oper、value53 vtopo54 Loop/kept=1。指示：先打两事实（①value38 如何进 loop54：初始状态/entry copy/其它；②`value53 Retain(→2)` 前 count=1 的持有者是谁）→ 若是“原样传下”的已有值则 case 二在取值位置由计划生成 Retain；若是新造-交接链则查哪处多拿一份；不动 loopOwnsBase、value0 GiveBack、登记式 Retain、跨帧。
- **C-695 b3 改裁 B（D-1225-80 二）**（lane-reds-448）：先核已过——Count 下图空间催收在（`--gc graph_mb=1,kind=count` graph_space_vjp 300 轮 exit 0，major=10 全 by_other=10 图空间预算，graph_collections=11、live_max=1397/final=1107、peak 持平；host 同读数 `062436_50508_s04f`）；三处在 `gen.cpp:166-169`（elder 块）、`:488-492`（大对象）、`:512-516`（elder），共用判断 `valueVolumeAsksForCollection()`（`collectorMode()!=Count`），`checkHeapLimitUnlocked`（:452）不动。C-700 链完切 `lane/C-1216-695-…`（基 e2d9）落 B。另开 **C-1216-711（refcount-default）**：Count 下 `largeBytesSinceSweep_` 从不重置被 `oldBytesHeldUnlocked()` 计入 held → heap_limit 下可能提前拒；先测读数再按 C-518/S1 口径定；B 不动它。
- **C-708 backlog（D-1225-80 一）+ DEBT 五条裁**：582/587/588、580/591、794/795/797 已在卡表/历史里关或落 → 不开新卡，清单记“已关/已落”；330/331/333 合开 defects 卡 **C-712**（现尖 Debug 点名 run 跑着，绿即关）；227/228 开 defects **C-716/717**（仍红）。**DEBT 五条**：核 350 红表 118 行——`C-1123-1`、`C-1123-18`、`C-1124-56` 正则 0 行命中 → 删 `red-table.mjs` 这三条 DEBT 行不建卡（删后核 118 行分类计数不变）；`C-1124-69`、`C-1124-70` 只在散文（599/630 等）→ 改文去死编号；`C-1123-63` 命中 5 行无卡 → 默认 defects 开卡并把 DEBT 改指卡号（C-1123-64/56/33 也 0 行命中同删）；626 行 backlog 自指句改；red-table 改动逐行列清单。
- **C-685 stage2 进展**（lane-nvm-residual）：host 上 readers 例 8 行全对（末 1/3=2/1、4/1；fold 0/1/3=0/0、2/1、9/3；ending 0/1/3=1/1、2/1、4/1）；fold 边不变量修点=改写后的直接调用不再继承闭包外层 sync wait 作进循环体的 order 边（wait 归 region owner），不碰不变量、不弱化测试；Debug 打印清；点名重编跑选中 autodiff 条目中；随后 AST/-Changed/guards/traces/提交交回；落点后接 C-703。
- 队列：seat-1 快车道 C-688；seat-2 空；下一趟晋级 pin 默认=下一次编译批落点（或 ~09:15 兜底）时的尖、350 基线（118 行）。
## 2026-12-25T07:45+08:00 D-1225-81/82/83 回执：C-688/C-689 关、C-719 开、349 GPU skip 原因查清、C-694 撤回别名说、C-675 压着等键
- **C-688 落 `2e6db318b146`（seat-1，07:38 左右）**：`Merge the batch built at a1589ab1fbf3: lane/C-1216-688-prl-bytecode`，parents `d50416e5cfdb`+`5b9abaf9217f`；**merge-batch 判它进 build（4/6 文件是 `test/passes/test/**` build-input；build 147.8 s exit 0）**，非快车道；祖先 `5b9abaf921`、`a1589ab1fbf3` rc=0。**已关 C-688 与 C-689**；按“带 build-input 的落点=编译批落点”让 seat-1 起下一趟晋级（记录号 351），pin=`2e6db318b146`、350 表基线、`--publish --jobs 16`。
- **D-1225-81**：C-718 不进 GPU 例外表按缺陷查；**已核 348/349 GPU 段**：348 record 的 gpu reds 已含 4 条 tiles 循环红（`loop_boundaries_faults_permissions`、`static_loop_device`、`multi_state_loop_device`、`nested_loop_state`，另有 adam_three_rounds_cuda、private_pullback_host_observation、softmax_operators）；349 GPU 是弱读数（160 skipped，reds=[]，7 条全列 no_longer_red）→ 350 的 `new_reds` 7 条是对 349 空表的假新，**4 条是 348 起旧红、不二分**。C-641+C-718 合一包给 lane-reds-448（C-695 后连着做，同目录/同 GPU 环境）。GPU 段收口目标：C-701 落后只剩登记的 `softmax_operators`。晋级起法：下一编译批落点或 09:15 兜底；C-700+C-693/705/633 齐即并、一批只留一枝动 `src/kernel/runtime/program.cpp`/`exec_plan.cpp`（编译层 gir/program.cpp 不算——seat-2 问过已答）。
- **D-1225-82（349 GPU skip=160 查清，seat-2 在宿主读到原文）**：349 gpu run `20261225_045834_1286274`：`[SUMMARY] total 187 pass 26 fail 1 skip 160 back end not selected: 40 (jit,nvm)`；160 = **120 个 `cuda_free_device`/`skip_unless have-cuda-device.mjs 0` 设备用例 + 40 个 back end not selected（正常）**；26 pass 全是 `nofallback.*` CPU 用例；唯一 fail 是 `resident_loop_declares_its_blocks`（GpuScopeUnsupported refuse）。**原因：`free-device.mjs#noIdleCardReason`——当时无空闲卡（每张卡被别的进程占着 ≥1024 MiB）→ 设备用例 skip；不是可见性/选择器/预检，不是脚本 bug，不开 tools 卡**；旁证 350 同 187 条 175 s 那 120 条全 pass（load 更高）。读数缺口：`[SKIP]` 行无 reason（reason 只在 console detail）→ 已报决策者，默认不另开卡。**promote.mjs 的 GPU skip 记账缺陷决策者已修** `fsh-dev b04b0c8632`（跳过的比上次多时上次红记“没读到”、不算消失、不报新红；快车道带上）。
- **D-1225-83**：**C-664 补开 C-1216-719（red-tests）**：`exporter.cpp#keptStateShape` 改“两边都已知且相同才写数，否则留空（ONNX 允许未知维）”；加用例（初值长度未知且与循环体交回不同，跑 0/2 轮，导出后 ONNX Runtime 与 Camel 比对）；原绿两条若翻红报哪个算子必须要该维、不再往初值写；**原车道 lane-stream-s3-fuse 排 C-667 后接**。**C-710 排 lane-moved-witness（C-680 交回后第一件），先出“一图两表撞几次”计数读数**（第一步就报），C-675 等着它定键；C-675 压着不落点（p6-audit 仍换底+读数+交回）。
- **C-694 撤回别名说**（lane-graph-fuse，run `071531_40856_bptz`）：loop54 `begin=49, condEnd=49, pos=54, stateSlot=40, roundValueSlot=0, slots[0]=4294967281, stateSlots[0]=UINT32_MAX`，node39 在 loop54 之前（`node39InRange=0`）；value38 Handoff rb=1 before=1（move，无 give），callee `value1` Retain 1→2、node2 give 2→1、node4 give 1→0 → **value38 的 base 在 callee 返回时已释放**；value53 之后新分配在同址 `ffc70`（地址复用）→ **不是同对象别名，D-1225-74 前提作废**；改从头查 c0（`benchmarks.c0_markov_chain`，Count，fvm，139）：三处归属（枝/基/现尖 exit）+ 真栈（Debug/ASan）+ 计数自检第一个不平值/行（限 20 分钟报一行）。
- **C-680**（lane-moved-witness）：**交回=`8a1471662cbf`**（1 文件 `arena.h` +4/−4，`trackFinalizable` 按指针查集合）；`11b7cdaddc`（prune 后 root 放冷图 target 引用）**已弃**——ASan 读数与 8a1471 完全一样（49558B/673 allocs，SCC 仍在未缩小），按 (a) 记接受、不带。剩 SCC = root+程序内函数图（root `ensureRootGraph`、registerOrdinary×4、visitFuncNode×2、instantiateGeneric×4）经 `funcTargets_`/`drefTargets_` 强互持握根图，属 C-319 已接受类；8a1471 读数：ASan analysis 49558B/673、opt 92165B/1301；hot/C-594 六条/-Changed 350 表/guards/AST/traces 正在跑，齐即交回；随后开工 C-710。
- **C-700 换底**（lane-reds-448）：旧链（e2d9 基）counts 完（`070427_59024_5v4s` exit 0 27/27 reds 0；kind=9 只 `pass.cpp:1146 max_leak=3`、`graph_runtime_support.cpp:1735 max_leak=0`；并集与换底前一致）；ASan 卡 slot → 按我“停”**弃旧链 ASan/changed、立刻换底到最新尖**（`2e6db318b146`），旧读数留记录、最终交回只认新基全套（counts、ASan、27 Release、vjp 556、-Changed 350、guards/AST/traces）；冲突解法：applier 传 `tableForGraph(graph)`/`tableReachedByGraph(*program, graph)`，pullback `takeBindGraph` 搬 C-682 表链，primal 随新基。**C-695 B 枝已备 `de9e917427cb`**（基 e2d9，1 笔 gen.cpp/gen.h +26/−4，`valueVolumeAsksForCollection()` 三处守卫），C-700 新基后 stack 读齐；b3 前读数：n=80 11.58s major=0；n=90 90.76s major=12556/by_elder_exhausted=12556。
- **C-693/705**（lane-frontend-typing）：换底到 `291da46064` 得 `0c133b7581`（两笔 `=`，C-682 侧与加锁都在）；基上 21/21 PASS run `070125_4812_5yul`（新 slow 1/1 + 20×4000 20/20，`TREE_STATE=clean`，binary `b429afe67a9a`）；TSan build slot 3 run `072209_10052_v2ss` 跑着；**裁**：TSan 后把两笔换到 `d847763076`（promotion 350 记录；代码零变化、range-diff 两笔 `=`），`-ChangedBase d847763076` 树净对 350 表 NEW=0，交回写“代码基 291da、树/表基 d847”。
- **C-675**（lane-p6-audit）：现枝 `0138a9cf13ae`（3 笔，基 `562a748409`）对 349 有 35 条新红（FastVM `compileRuntimeGraph cannot resolve direct runtime callee`：vmap/rulesets 22、jax_alignment 4、opt.analysis 4、var.append 2、function_value_closure、mm.writings、autodiff 各 1）= 闭包无模块表时 `holdClosureOf` 不挂 owner 的 env table set；`0138a9cf13` 已修（rootTable 为空时闭包沿 `function.program()` 的 envTables）；job 43376 验证中；随后换底到现尖（保 C-699 侧 `gotovm.cpp`）、核与 C-682 表链相容、重跑新 profile 例/full mm.graph_space/-Changed 350/AST/树净、报新 sha；**键等 C-710 计数**。
- **清理**：已删本地已合进 develop 且无工作树占用的分支 183 条（docs-push-1224-96…252、已落点车道枝、fsh-dev、probe-c633-6556、docs-local-146），剩 0；工作树在用的与未合进 develop 的未动。主检出 `D:\Projects\Camel` 干净在 develop 上 fast-forward 到 `291da46064`。
- 队列：1224-52 等 C-680 交回（单枝；C-700 新 sha 齐可并）；C-675 压着等键；C-693/705+633 一批；C-641+C-718、C-711 排 lane-reds-448；C-719 排 lane-stream-s3-fuse（C-667 后）。**C-689/C-688/C-707/C-702/C-699/C-664/C-639 已关**。
## 2026-12-25T08:27+08:00 关卡 C-1216-708（f6e799a109）：旧事项机制清掉：work.mjs/items.js、backlog 与专属代码文档删净（53 文件 +395/−9045），README 只讲线与卡；引用清点/guards/traces/AST 绿；快车道落 f6e799a109（Owner-Rule-Change 重写）。

## 2026-12-25T08:28+08:00 C-708 落点/关闭；C-722 开；351 GPU 18 skip 归因
- **C-708 落**（seat-1 快车道，`no compile` 53 文件非构建输入；merged 1、builds 0、total 117.7 s、pushed yes）：落点 `f6e799a10929`（merge parents `28c2cd84a2`+`eb38d157f3c`，08:24:02；`is-ancestor(eb38d157f3c, tip)=0`、parent2==`eb38d157f3c`、diff 53 文件 +395/−9045 == 车道 diff）。**首推被 pre-push 拒**（exit 3、尖未动）：`changes the owner's rules without naming the rule it changes`（改 `internal/collab/owner-rules.md` 一行 `push-gates-relaxed` 无尾注）→ 车道树只改提交信息加 `Owner-Rule-Change: push-gates-relaxed`（树不变、53 文件 +395/−9045 不变），车道 sha `da15008a1a`→`eb38d157f3c`；**C-708 已关**（`--commit f6e799a10929 --remote origin`）。无编译 → 不是编译批落点、不触发 352。
- **C-1216-722 开**（tools 线，D-1225-88 一）：`free-device.mjs` 报“无空闲卡”时打出占卡进程（`nvidia-smi --query-compute-apps` gpu_uuid/pid/process_name/used_memory + `ps` 用户/启动/命令行开头；只读；1024 MiB 门槛不动）；快车道不进编译；排 lane-p6-audit 在 C-675 交回后接。
- **351 GPU 多出 18 skip 归因**（seat-1 原文）：全是 `no idle CUDA device: all 8 cards on this host are held by another process (memory.used >= 1024 MiB each): card 0 1584/24576 … card 7 1584/24576`（`free-device.mjs` busy 句；`tiles.plan.toml` `[defaults] cuda_free_device=true` 16 条 + 2 条 `devices.*` 的 `skip_unless free-device`）；18=15 条 350 PASS→SKIP + 2 条 devices PASS→SKIP + `static_loop_device` 350 红→351 SKIP（`no_longer_red` 里带它=红→未红=跳过，不是绿）；**static_loop_device 按“没读到”算**。351 GPU 实况 5 红=loop_boundaries/multi_state/nested（3 条未录）+c2（C-701 未落）+softmax（登记）；private_pullback 绿（C-702 生效）。
- **D-1225-88 二 构建机只读查（08:20:44–08:21:05）**：占卡全是**别的用户**——两批训练进程（4 个占卡 2/3/4/5 各 5784–5850 MiB、3 个各约 1562 MiB）+ 另一用户脚本（4 卡 474 MiB）；**无 camel/node**；我们的 camel 只瞬时占一张卡（08:21:00 出现一条，08:21:05 已消失）。"一个进程每张卡 1584"不成立 → 不是我们，不开"谁开八张卡"条目。
## 2026-12-25T10:26+08:00 C-722 交回（快车道）；C-728 排 C-729 后
- **C-722 交回**（lane-prl-each，`lane/C-1216-722-free-device-occupants`@`02a540cfcf`，基 `16d71057cd`，3 文件 +328/−20：`test/tools/free-device.mjs`、新 `test/tools/selftest/free-device/occupants.mjs`、`selftest/run.mjs`；`no idle CUDA device` reason 后追加 `Occupying processes: card N gpu_uuid … pid … process_name … used_memory … MiB; user …; started …; command …（截 160）`；门槛 1024 未动；只读；自测 24/0；guards 0；traces 1 commit 0；AST 换底那趟待补一行；runner.plan 整条 400s 超时是 load 67 环境、非卡面自测失败）→ seat-2 快车道合。
- **C-728 排 C-729 之后**（D-1225-110）；**D-1225-111**：fsh-dev `8341f93cb3` 选测补齐走快车道。
## 2026-12-25T10:23+08:00 关卡 C-1216-722（a592ae46f3）：快车道落 a592ae46f3：无空闲卡时列占卡进程（gpu_uuid/pid/process_name/used_memory + ps 用户/启动/命令，截 160）；只读、门槛 1024 未动；自测 24/0；AST 6303/0；guards 0；traces 1/0；runner.plan 整条 400s 超时属负载环境

## 2026-12-25T11:30+08:00 a411c54d51 快车道 selftest 读数（漏在落地后补跑；EXIT=1 两条元层旧红；a411 自身 26/0）
- **D-1225-118 a411c54d51**（显卡占用报告收紧：别人的进程只印账号+开始时间、自己的印命令；自测样例假名）：fsh-dev 快车道先落成 `ae9b7ad984`（11:09:19），落地前的构建机 selftest 来不及跑、在落成后补跑：`/tmp/camel-selftest-a411`（host 裸仓 `Camel.git` 共享 clone、checkout `a411c54d5194`；host `camel-work` 树被 host-slots guard 拒（“no slot is held”），改 /tmp clone + `out/latest` 指 retained Release install `refcount-rebase-test-3760964759/latest`；node v20.20.2）；输出 `/tmp/selftest-a411-run2.out`（177 行，`[calibration] child-runs=31 … wall=377.8 s`）；**EXIT=1**，结尾无 `runner self-test ok`，problems 两条：① `--changed: benchmarks/train.py selected a plan; perf/GC-stress must be unselectable and a progen plan edit must fall back`；② `plan-selection: allowlist entry matches no tracked file (the perf cases are run by perf plans only, and perf is manual)`。
- **两条均为旧红、非 a411 造成**（已核）：`benchmarks/train.py` 被 `autodiff.plan.toml`/`onnx.plan.toml` 以 `case = "../../../../benchmarks/train.py"` 引用（`eb8f84e208`、`55fe397e10`、`16d71057cd` 已在）；`test/cases/perf` 自 `6dcd8865216`（12-14 重组）后 0 tracked 文件而 run.mjs 里 `/^test\/cases\/perf\//` allowlist 条目仍在；`internal/work/tools/history.md` 12-03 的 8 问题表也列过同族两条。**a411 自身那条无 problem**：a411 树上 `free-device/occupants.mjs` → `26 passed, 0 failed`（OCC_EXIT=0）。环境提醒：scratch clone 子 runner 报 `GLIBCXX_3.4.31` 与 `timeout margin skipped: this host reports no CPU time on 31 test(s)`（symlink install 库路径，非树面）。
- **记**：D-1225-118 要“落地前在构建机上跑一遍 selftest”这一步**漏在落地之后**（快车道先落）；两条元层旧红按规则 24 归决策者，不派车道、不开卡；a411 不回退；`/tmp/camel-selftest-a411` 由 seat-2 清。
## 2026-12-25T13:12+08:00 C-728 交回（`d4b2f6f0fd`）；C-735 接（task-24，203 条显卡用例先量）
- **C-728 交回**（lane-exec-unify，`lane/C-1216-728-build-install-lock`@`d4b2f6f0fd`，基 `acadb6a35e`，12 文件 +366/−28，树净、未推）：修 `scripts/build.js`、`internal/tools/camel-remote.ps1` 三处：① host 直起 `node scripts/build.js` 并把 install-lock fd5 经 `installLockStdio` 传到 collect-out；② 安装次序 `kept_others` 提到 `.slots` 前，槽 out 只作最后退路；③ 等待计入构建槽、waiting 行印占用者（运行号、计划名、已多久）。
- **验证**（`3b7a29f869`，12 文件逐字节同 d4b2f）：① fd5 到锁文件非 pipe（`BUILD_NODE_PID=3194201`、`NODE_COLLECT_PID=3215533`，`/proc/…/fd/5 → …lock`）；② 等待行 `host-slots: waiting for 1 reading(s) of …/build-2/out/latest to finish: run 77777-20261225122500, plan test/plans/feat/consistency/runner.plan.toml, up 30s`；③ 改序后 `-NoBuild` 选留存（`retained/conv2d-shaped-2281073559/latest`）在 slot 前。
- **读数**：`-Changed` run `20261225_124907_57004_u4r2` 53/52/0/1（skip=pwsh），对 355 表 `[NEW] 0`；doc-links 0；guards 0；traces 1/0；AST 未跑（无 `.cml` 改动）；自测 PS install-lock 13/0、install-and-crash 8 cases、retained 29/0、run-script 34/0、wait-notice 50/0、build-clock pass、host 3b7 selfchecks 2/2。d4b2f 最终尖未重编（构建队列 12、load 108）→ 进下一编译批（63）`builds 1`；推前在合并树经 camel-remote 真跑一次不带计划的最小运行（D-1225-130 第 5 条）。规则 29：安装搜索顺序（`camel-remote-retained-install.test.ps1`）、install-and-crash 汇总计数 5→8（加 1h）。
- **C-735 接**：task-24 派 lane-exec-unify，枝 `lane/C-1216-735-gpu-card-rules` 自 `5335338e46`、工作树 `conv2d-shaped`，已绑 dev/C-1216-735；write_scopes 加 `docs/test-plans.md`（CUDA visibility 段）；先只读量 203 条显卡用例各 PID 显存峰值（晋级 gpu-plans total=203）报最大五条，>1 GB 先报决策者。
## 2026-12-25T13:20+08:00 D-1225-138 构建机磁盘：只读量（剩 58.1 GiB<60 → C-743 排 C-735 前）；卡 C-1216-743、task-25 派 lane-exec-unify
- **只读量（构建机 tangshan88，lane-exec-unify）**：`/dev/sdd2` 1.8T 用 1.6T，**剩 58.1 GiB（62,400,249,856 B，df 97%；/home 与 / 同盘同 97%）**；四类：**retained 136 GiB**、**camel-work/.readings 61.9 GiB**（63,356 MB）、**.slots 旧标签 11 项≈1.8 GiB**（4 个活跃槽 43.8 GiB 不算旧标签）、**.tmp 1.5 GiB**；四类全在上限外。**每类最大十项（MB，du -sm）**：retained：fn-values-r2 8958、refcount-base 8523、refcount-count 8495、debug-assertions 7646、small-ints 7383、outline-id-free 5468、tangent-tuple 4919、free-recorded 4888、prl-each 4675、s3-4-capture 4661；`.readings`：20261224_045225_14220_sop3 517、20261221_114538_58020_sub5 351、20261225_015033_33064_3z3v 323、20261224_174113_50348_i1a8 320、20261224_201254_58096_5z2k 318、20261225_035033_53800_nhvb 317、20261225_023101_39652_o4gc 317、20261224_130219_52300_qs0e 317、20261225_084131_62096_5lj6 316、20261225_074616_49520_xykd 316；`.slots` 旧标签：build-1/out/fe-step2 689、build-2/out/fe-step2 671、build-1/out/fe-0a-full-snapshot 252、build-2/out/fe-0a-full-snapshot 248、余 7 项 7.2/1.7/1.7/0.5/0.06/0.06/0.012；`.tmp`：fe2-snap 672、s1-3-syntax 396、node-kind-outside-261 357、余 8 项 ≤13。
- **排序裁定（D-1225-138 条件）**：剩 58.1 GiB <60 → **C-743 排到 C-735 前面**；C-735 停在只读阶段（task-24 保持 in_progress，C-743 首轮淘汰/机制落地后接回）；lane-exec-unify 已绑 dev/`lane/C-1216-743-build-disk-quota`（工作树 `conv2d-shaped`，自 `3b6d07ef1d`），旧枝 `lane/C-1216-735-gpu-card-rules` 留着。**C-743 步骤**：① 扫完每类最大十项（只读）；② 首次删除名单存档+逐条核四条（自家车道产生、无活进程或读者、无未推送或未归档的唯一副本、可重建或卡已关）→ 名单与"删后剩多少"先发协调者，不符只列不删；③ 装写入即按总量上限淘汰机制 + <120 GiB 提醒、<60 GiB 先淘汰再开构建 + 晋级后 lanes 视图四类可读；④ 自测覆盖淘汰次序；⑤ camel-remote 构建机验报 hostname。**只动 camel-work 与 retained**；`.cache` 非 ccache、projects、camel-eval、.conda 只列不动。
## 2026-12-25T13:33+08:00 C-743 首删名单核过（20 条 instrumented + 8 MB 重复，54.8 GiB）；照名单执行
- **首删名单** `D:\Temp\C-743-first-delete-list.md`（未删时存档）：**20 条 >1 天 retained Debug/sanitize 安装 + 对应 `.buildtree` = 56,104 MB（54.8 GiB）**（sanitize-address 7、debug 8、sanitize-thread 1 等：fn-values-r2-asan 4173、c366-83d-asan 4067、c366-aa8-asan 4066、debug-assertions-asan 3947、tree-asan 3946、s3-4-capture-debug 3295、small-ints-debug 3295、keyed-incremental-debug 3292、rules-actions-debug 3292、graph-504-debug 3286、has-aux-third-debug 3229、clock-arrival-debug 3218、debug-assertions-debug 3129、rules-residuals-debug 3092、refcount-asan 914、c518-asan 913、tangent-tuple-asan 911、s3-4-capture-asan 869、rules-residuals-asan 861、small-ints-tsan 697；`.buildtree` 33–116 MB/tag）；另 `.slots/build-2/out/fe-snapshot-baselines` 8 MB 重复（四份副本在 `/home/zjwei/fe-snapshot-baselines`）。四条逐项有据：team 构建、`/proc/locks` readers/writers 0、revision 在 `Camel.git`、可重建；`latest` 一个不动。
- **2.3 GiB vs 0.32 GiB 差**：retained 多 tag 套餐——`latest` 322 MB、debug 3.1–3.5 GB、asan 3.9–4.4 GB、tsan 0.7–0.9 GB、`.buildtree` 33–116 MB/tag；差几乎全在 Debug/sanitize，不是 buildtree。
- **列而不删**：`.tmp/s1-3-syntax`（脏源快照）、`.tmp/node-kind-outside-261*`（commit 未存档）、全部 `fe2-*`（FE-2 卡仍开、manifest 无 install 身份）、`.slots` 旧标签 `fe-step2`/`fe-0a-*`/`p0`/`fusion-golden`（无 install 身份或 FE-2 仍开）、`.readings` 首轮不动（dry-run 0 整目录/0 大文件；20 GiB 目标留给机制：成功留摘要+durations、报告/纸面/known 引用保护）。删后估算：free 58.29→**≈113.1 GiB**；retained 135.3→**≈80.5 GiB**；`.readings` 62.4 不变。
- **协调者核过，照名单执行**，四条执行条件：① 删每条前一刻再查 `/proc/locks` inode + `lsof`/`ps`，0 才删、命中跳过并点名；② `latest` 绝不删，`.buildtree` 只随被删 tag；③ 删后报实测 `df` free、retained 合计、跳过项；④ 随即装 40/20 GiB + 1 天淘汰机制（自测：最久未读先出、在读/晋级不动、报告/纸面/known 引用不删、成功留摘要+durations、失败留全、<120 提醒/<60 先淘汰再开构建、晋级后 lanes 视图四类可读）+ 构建机 hostname 验；交回写规则 29/30 自查与首删/跳过清单；进 63。C-735 待机制落接回。
## 2026-12-25T13:34+08:00 C-743 首删执行完：21 项 56,112 MB、跳过 0；free 58.29→110.59 GiB
- **执行**（`D:\Temp\C-743-first-delete-run.log`）：每条删前逐条复核 `/proc/locks` readers/writers=0、`lsof +D` install/buildtree、`ps` 路径 → **跳过 0**；删 20 个 >1 天 instrumented retained（fn-values-r2、c366-83d、c366-aa8、debug-assertions@asan、tree-2724、s3-4-capture@debug、small-ints@debug、keyed-incremental@debug、rules-actions@debug、graph-504@debug、has-aux-third@debug、clock-arrival@debug、debug-assertions@debug、rules-residuals@debug、refcount-asan、c518-asan、tangent-tuple@asan、s3-4-capture@asan、rules-residuals@asan、small-ints@tsan）+ 对应 `.buildtree` 56,104 MB，另 `.slots/build-2/out/fe-snapshot-baselines` 8 MB 重复，共 21 项 56,112 MB；每条 `latest` 未动。
- **实测删后**：`df` free **110.59 GiB（118,741,094,400 B，used 94%）**；`retained` 总 **82,426 MB（80.5 GiB）**：latest 31,519 / debug 31,231 / sanitize-address 12,550 / sanitize-thread 2,830 / promotion 644 MB（余为 buildtree 等）。free 仍 <120 提醒线但 >60。接着装 40/20 GiB + 1 天淘汰机制（checkout 不在立即删、报告引用保护、成功摘要、自测）并 hostname 验；C-735 待机制落接回；已报 DM。`df` 回 >60 → 63 可起。
- **C-743 sidecar 机制进展**（lane-exec-unify，`lane/C-1216-743-build-disk-quota`@`8f7e4ac6069`，D-1225-142 落实，非终交回）：retained/readings 上限与四类用量改读 `<item>.size` 旁记；无记录旧项首次补量一次并记下；写入时不再 du 整类。自测：host-slots 16/16、cleanup 118/0、retained-install 29/0、clean-readings 34/0、install/crash 5。**首次真跑 `retained-enforce`：9.22 s（读记录，满足 D-142 交回报秒数）；删 42 份安装（32 份 checkout 不在、1 份 instrumented 超 1 天、9 份超 40 GiB 上限），释放约 40.8 GB；余下 sidecar 记账 retained 40,831 MiB；free 现约 160 GiB。** `.readings` 首次补量在跑，删前给 dry list。终交回前还须：四类用量读数、`.readings` 删前 dry list、hostname 验、C-735 接回、规则 29/30；交回时把"淘汰检查秒数 9.22 s"写清。
- **纠正口径（lane-exec-unify 问）**："`latest` 绝不删"是**首删清单那一次**的四条执行条件（协调者给的），**不是机制规则**；机制按 C-743 卡面：retained≤40 GiB LRU 淘汰最旧（**只保护在读/晋级/报告/纸面/known 引用**；checkout 已不在的立即可删）。所以本轮删 32 份 checkout-gone 的 `latest` 与超 40 GiB LRU 淘汰 1 份仍在检出的 `docs-2126478941/latest` **均合规、不恢复不重跑、cap 候选不排除 latest**；`docs` 树下次 `-NoBuild` 重编一次（卡面 done "无 -NoBuild 因淘汰重编 >1 次/日" 仍要盯）。**前提与提醒**：淘汰前查在读锁/活跃 run/引用；`docs-2126478941/latest` 若当时无在读即合规（有则违规，报我）；以后 LRU 仍按最久未读先出，但记好每日重编次数。
- **C-743 流程偏差（lane-exec-unify 自报，14:xx）**：生成完整 `.readings` dry list 时，宿主上临时抽 `readings_cap` 的脚本 `sed` 引号问题致 dry 标志没替换成功，**以 non-dry 跑了**：删 **3,171 个 `nothing points at it` 的 unreferenced 目录、45,528 MB**；13:57 的正规 `-DryRun` 只列到前 108 条即被停，**完整删前名单未先给**（删后从同一实际日志得到完整 3171 行，`D:\Temp\C-743-readings-first-delete.log`）。安全性已核：3171 删名与 637 引用名 **overlap=0**；按 newest 升序停在 11:27，13:xx/14:xx 在跑目录未动；引用成功 trimming=0；保留 **761 个/20,443 MiB**（sidecar；`du` 20,446）；之后用字面 `True` 的 dry 调用以 8 GiB 上限验证：761→761、4.56 s、424 候选 12,571 MB 只列不删（`D:\Temp\C-743-readings-cap-dry-low.log`）。**处置（我的）**：不恢复已删（unreferenced 且卡面允许）；**偏差记入 tools 历史并报 DM**；机制侧修——dry/实删必须是显式两条路（dry 绝不删，自测覆盖"dry 0 删除"；删前名单先落盘再删，即使 non-dry 也先写名单文件）；以后首删流程照旧"先名单后删"。交回单列偏差原文/命令/安全性核对/保留数。
- **D-1225-149（C-1216-743，taken）**：① 3,171 个删掉的目录名**落成名单**归档到首批 21 项名单同一处（`D:\Temp\`）；② **"引用"来源写明**，拿名单对 **Camel-Archive 的 `CC2027/eval` 与 `paper-data`** 及 `internal/` 点名 run，有论文/报告引用的原始记录被删**逐条列出**并写明归档有无副本；③ **机制自测通过前构建机上不再手工实删**，424 候选 12.6 GB 先留（已在上限内）；结果随 C-743 交回，有论文引用命中**马上单报**。已转 lane-exec-unify。
- **D-149②/D-150 比对结果（lane-exec-unify，C-743 枝 `66effa7d97`）**：9 个 CC2027 run × 3,171 = 28,539 对 **0 命中**；`benchmarks/cc/paper-data`(88)、`benchmarks/cc`、`docs/`、`test/` 全 0；`internal/` 14 名/21 处全在 `history.md`（`internal/reports/` 0）→ 非论文/报告、不恢复、清单 `D:\Temp\C-743-reference-hit-report.md`/`C-743-internal-hit-context.txt`；本地无 CC2027/eval 与 paper-data、e3-archive 空骨架（完整副本在 DM 处）→ 0 命中/无副本。引用来源：删时 635 名（top 596+nested 39+archive 2）、dry 637；`git grep -E -o` 扫 tracked `internal`/`docs`/`test` 两形状 + archive 固定 2 名；与删除交集 0。**修**：旧 `\b[0-9]{8}_[0-9]{6}_[0-9]+_[a-z0-9]{4}\b`、`\b[0-9]+-[0-9]{14}\b` → 新 `[0-9]{8}_[0-9]{6}_[0-9]+(_[a-z0-9]+)?`、`[0-9]+-[0-9]{14}`（Git ERE 把中文标点当 word char）；自测 3 项 + cleanup 124/124；新图 668 名（top 628+nested 40，14/14 在列）、只多保护不多删（旧覆盖 3,123、新 3,143）。**更正**：`045834_1286274` 非删后竞态，旧 pattern 不匹配无尾段形状（`c96d9851705` 07:43 已在跟踪树）。**C-735 已放行**：C-743 最终交回后接回、先只读第一段（203 条按 PID 记显存峰值报最大五条、>1 GB 先报）。
- **C-743 最终交回（lane-exec-unify，枝 `66effa7d97`，基 `5062b13209`，4 笔）**：hostname `tangshan88`；引用 635/637 名（`git grep -E -o` tracked internal/docs/test 两形状 + archive 2 名）；9 CC2027 × 3,171 = 28,539 对 0 命中；paper-data(88)/benchmarks-cc/docs/test/本地 Camel-Archive/e3-archive 全 0；internal 14 名/21 处全在 history.md、reports 0 → 不恢复；pattern 去 `\b`（旧→新见前条），新图 668、14/14 在列、旧覆盖 3,123→新 3,143、只多保护；自测 3 项+cleanup 124/124；删除账：首批 21 项 56,112 MB、retained 42 项 9.22 s（RETAINED_AFTER 41,253、FREE 164,166）、`.readings` 3,171 目录/45,528 MB（14:19:07–14:26:05、trim 0）、`.slots` 旧 10、`.tmp` 0（17 目录 1,477 MB 为快照）；用时 retained 9.22 s、readings 首删 434.56 s、8 GiB 低帽 dry 424 候选 12,571 MB 4.56 s、usage 4.53 s；四类 usage retained 40,832 / readings 20,624 / slots_old 0 / tmp 1,477 / free 206,063（实际 du retained=44,266 MB，`prl-each-4071719635/latest` 实际 3,328 vs `.size` 321，旧宿主 04:29 版混用所致）；latest 均值 458 MiB（含 sanitizer/debug+buildtree 拉高）；验证 cleanup 124/0、clean-readings 34、retained-install 29/0、install-lock 9/0、host self-test 16/0、oversight 22/22、guards 0、doc-links 0、traces 4 笔 0；规则 29 三项（`st_retain_replaces` 入口计数含 `.size` sidecar、`partBChecks` 76→92、帮助/参数注释，basis C-743/D-142/D-149/D-150）；规则 30（size 每项一条、cap/usage 不整类 du、无记录首遇实测）；偏差（sed 把 dry 写坏致 3,171 实删、名单后补）已接受。**D-1225-152**：陈旧记录改法——**大小记录放进被整体替换的 `latest` 目录里面、随目录换掉；无记录量一次再写；不比时间戳**；自测照 321→3,328 例；落点后立刻装新宿主工具、不手工删。**C-735 等这一笔交回后接回**（先只读第一段）。
- **D-1225-152 补交（lane-exec-unify，C-743 最终，枝 `1cec85c04e`，基 `5062b13209`，5 笔，树净）**：retained 记录改为 **`<install>/.camel-size`**（buildtree 同理）放目录内、随整体替换消失、**不比 mtime**；读不到记录 → 只对该 item 量一次 `du` 并写回；`usage`/`retained-enforce`/cap 全走 `kept_tree_size_kib`→`install_size_kib`；`retain` 先删复制进来的记录再记新 size，写记录后恢复目录 mtime（保 LRU/instrumented 年龄）；旧相邻 `.size` 不再读、drop/retain 时清掉。自测 16→**18**（旧版整体替换 latest 4 MiB + 旧 `.size` 2 MiB 例；3 MiB cap 按实际 4 MiB 淘汰）；读数 18/0（16.02 s）、cleanup 124/0、clean-readings 34、retained-install 29/0、install-lock 9/0、traces 5 笔 0、guards 0/0、doc-links 60 文档 0；规则 29（新增 2 项 host 自测，`partBChecks` 仍 92/cleanup 124）、规则 30（记录由目录旁 `.size` 改目录内 `.camel-size`；缺失按 item 量一次；不比时间；retain 清记录；写回恢复 mtime；无整类 du）。**排 C-745 之后下一批**（与 fsh-dev 等；批在合并树上须经 `camel-remote` 真跑一次不带计划的最小运行；落点后立刻 `camel-run.sh install`，第一趟 usage/enforce 按刷新后记录淘汰到上限内、不手工删）。**C-735 已接回**：先只读第一段（203 条按 PID 记显存峰值报最大五条、>1 GB 先报）。
## 2026-12-25T15:54+08:00 关卡 C-1216-743（9f1e9a05f7）：C-743 落 66（合并提交 9f1e9a05f7，尖 06b4c055fe 之后）：6 文件全 internal/tools/（camel-remote.ps1、host-slots.sh、camel-remote-cleanup.test.ps1、camel-oversight/{client,index,measure}.js，+918/−60）；快车道 --no-build + 工具自测 + host-slots 18/0（宿主机 bash 原样）+ camel-remote 不带计划最小运行 exit 0；.ps1 两壳 124/0；记录落目录内 .camel-size（D-152）、旧相邻 .size 不再读；落点后立刻 install 新宿主工具、第一趟 usage/enforce 到上限内（不手工删）。
## 2026-12-25T15:56+08:00 66 落点（C-743）与自检链
- 66a 被平台自检挡：`camel-remote-cleanup.test.ps1` 3 行中文 fixture 存成 UTF-8 无 BOM → win32 merge-batch 用 Windows PowerShell 5.1 按 ANSI 读 → 251 行 ParserError；裁：保持纯 ASCII、运行时按码点拼串（不加 BOM），PS 5.1+pwsh7 两壳各 124/0（`e768a8dba9`）。
- 66b 被宿主 bash `host-slots.sh self-test` 挡（18 检查 7 红）：根因 `camel-remote.ps1` 宿主运行脚本全局 export `CAMEL_CHECKOUT_ROOT=$HOME/camel-work` + 每次 retain 后重跑 retained_enforce → 自检合成 key 被当"checkout 消失"删；修 `self_test` 造临时目录前清调用者环境变量、两处内联放回，不放宽检查（`980b528379`）；host 18/0、check-doc-links 0、.ps1 两壳 124/0。
- 66c 落 `9f1e9a05f7`（p1=`06b4c055fe`、p2=`980b528379`；6 文件 +931/−60 全 `internal/tools/`；no compile；host 最小运行 exit 0；moved-entries 9053→9053；builds 0、190.4 s）；C-743 关；落点后立刻 install 新宿主工具 + 第一趟 usage/enforce（不手工删）。

## 2026-12-25T16:30+08:00 C-735 ③④ 已提交待最终 selftest 读数（无交回）
- **C-735**（lane-exec-unify，`lane/C-1216-735-gpu-card-rules`）：③④ 实现与文档已提交、树净；runner 自测在 tangshan88 已覆盖锁与 OOM fixture；首跑仅两条自测期望错（锁等启动竞态、not-run-only 退 2 非 0），已修；第二趟被既有 400 s `runner.plan` 界切在负载 43→68（selftest wall 399.8 s、calibration 310.8 s，无产品失败）；现负载 83，等较静窗口取最终干净自测读数；C-743 侧已完；未交回。
## 2026-12-25T17:35+08:00 C-1216-725 派 lane-exec-unify（tools）
- **C-1216-725**（tools 常驻线）：磁盘与旧树清单——只读清点 worktree/旧树、磁盘占用、各树归属（谁的/什么线/最新尖/有无未提交/有无占锁或活进程）、可清与保留；先出清单报协调者，清理由协调者定。枝 `lane/C-1216-725-tree-inventory`，树 `conv2d-shaped`；C-612 交回后接。
## 2026-12-25T17:55+08:00 关卡 C-1216-735（f2fc07bf7b）：69b 落 f2fc07bf7b（C-735@7ae62bc8e75 入尖）；同批 C-571/C-739；moved-entries 9069→9088 加 19

## 2026-12-25T17:55+08:00 69b 落 `f2fc07bf7b`，关 C-735；fsh-dev 最小运行已补验
- **C-735 落 `f2fc07bf7b`**（69b；`7746d61f77e1`）；**关 C-735**；后置项（首趟晋级 card-busy skip 实数、task-24）已令 lane-exec-unify 补。
- **fsh-dev 最小运行补验**（规则 10）：seat-1 于 `96dad73a6b` 跑 `camel-remote.ps1 -Path …\merge-seat-1 -Build release -Kind merge -RunCamel test/cases/modules/graph_pass/typed_target.cml`：`RUN_EXIT=0`、`TREE_STATE=clean stage=after-plan`、`state=read`、`HOST_NAME=tangshan88`、取回 `run.exit=0`（21 s，日志 `D:\Temp\merge-seat-1\minrun-96dad.log`）；96dad 那批日志未找到。
## 2026-12-25T18:12+08:00 C-725 只读清单收（105 目录/19.1 GiB；22 host checkout/29.0 GiB）；开 C-1216-755 按清单清理
- **C-725 清单**（lane-exec-unify，只读、树净、无提交；数据 `D:\Temp\c1216_725_workstation_clean.tsv`（105 目录）、`D:\Temp\c1216_725_host.tsv`（22 host checkout））：worktree 31 = 主检出 `D:\Projects\Camel`（develop `76e27e97`，净，17,553 MiB）+ `Camel-wt` 25（18,143 MiB 注册）+ 晋级 gate 3 + `G:\Camel-validation` 2；`Camel-wt` 另 80 未注册旧目录（369 MiB，37 非零+43 零）+ 根散文件 5,297 个（1,029 MiB，>30 天 676 MiB，无 12/22 17:52 后新文件）；host 22 checkout 29,050 MiB（活 11 ≈20,010，非活 11 ≈9,040）；D: 70.95 GiB 空、G: 512.79 GiB 空、主机盘 200G 空；host-slots：retained 37,833 MB、readings 20,425、tmp 1,477、slots_old 0、free 202,831 MB。租约 119 条**全部过期**（25 对应当前树、94 对应不存在目录）；无 index.lock；活人看 host run（18:04 活 11：debug-assertions、fn-values、fn-values-r2、free-recorded、has-aux-third、outline-id-free、prl-each、refcount-rebase-test、rules-actions、tangent-tuple、merge-seat-2 构建）。5 个 merged 闲置注册树（c678/onnx-dynamic/refcount-rule/s3-4-capture/tools-722，1,276 MiB）；`frontend-typing` detached `48da1ceea6` 1,637 MiB（过期 lease、无活）；host 旧镜像 refcount-base 1,133（C-566 旧枝）+ refcount-rule 951 + tools-722 654（=2,738 MiB）；旧裸仓 `nopub2.git` 39 MiB；gate `bisect` 54.8 MiB 脏 930。
- **裁定（协调者）**：开 **C-1216-755（tools）**由 lane-exec-unify 执行——① 根散旧文件/旧非 git 目录先存档 `D:\Temp\camel-wt-archive-20261225` 再删；② 5 个已合闲置注册树、detached frontend-typing、host 旧镜像三个、94 条过期 lease 记录；**不碰**：主检出、25 注册树中的 active/reserved/在办、晋级 tree/tree-debug-info、G 两棵、`_quarantine-20261116-camel-wt-git`、`Camel.git`、gate `bisect`；`nopub2.git` 暂留。逐项存档→删除→复核，报释放量。
## 2026-12-25T18:12+08:00 D-1225-171：C-755 口径改；fsh-dev `2cd58bbf50` 修构建输入（十个 test/tools 编译目录）
- **C-755** 按 D-171 改卡（host refcount-base 不删；frontend-typing 与 5 闲置树逐核后无 --force remove；根散文件/80 旧目录先列页报 DM 再删、读数/补丁/bundle/唯一副本不删、可再生日志直删不存档；过期 lease 可清；nopub2.git/gate bisect 只列不动）。
- **fsh-dev `2cd58bbf50`**（决策者）：`camel-remote`/构建输入漏了十个 `test/tools` 编译目录 → 已修（自测 rc 0，指纹版本 +1，换底首编重编一次）；改构建输入，快车道不收 → **71 批**（与 C-752、C-750 同批）。
## 2026-12-25T18:25+08:00 C-755 事故记录：误 Clean host refcount-base（C-750 run 在跑）；根文件/目录已存档删；6 树未删
- lane-exec-unify 报：误对 host 镜像 `refcount-base` 走 `camel-remote -Clean`（D-171① 明说不删；当时 C-750 的 run `15508-20261225180614` 在跑；未杀进程）；删 1,137 MB、保存 1,329 条 readings。**已令：停余下 host 清理、记入 C-755 清单、不补镜像（下一趟 run 重建）；已通知 lane-reds-448 核探针读数/必要时重跑。**
- 已完成：根 5,292 个旧文件与 79 个旧目录存档 `D:\Temp\camel-wt-20261225`（原文 `D:\Temp\camel-wt-archive-20261225`）并删原物，durable 5 个根脚本保留；6 棵树打了 archive 标签、**未删**（逐核后 remove）；过期 lease 未清。
## 2026-12-25T18:24+08:00 关卡 C-1216-725（bee400ef91）：只读清单交回（无提交、树净；记录在 tools/history 18:12）：worktree 31（主检出+25 注册+gate 3+G 2）、Camel-wt 105 目录/19.1 GiB、host 22 checkout/29.0 GiB、租约 119 条全过期、5 merged 闲置树、frontend-typing detached 1,637 MiB、host 旧镜像 2,738 MiB、nopub2.git 39 MiB、gate bisect 54.8 MiB；清理另开 C-1216-755

## 2026-12-25T18:40+08:00 C-755 交回（lease 119→15；5 树 3 移 2 空目录留；frontend-typing 留）；exec-unify 转 C-743
- **C-755 交回**（lane-exec-unify）：根 5,292 旧文件（1,028.7 MiB）+ 79 旧目录（369.3 MiB）存档 `D:\Temp\camel-wt-archive-20261225` 后删原物（durable 5 留）；c678/onnx-dynamic/tools-722 无 `--force` 移除、分支留；refcount-rule、s3-4-capture 登记与内容已删、空目录被本地进程占着（未 force、未杀，列项）；frontend-typing 按 D-171② 留（`48da1ceea6` 不在 integration、无远端枝含它）；6 个 archive 标签在本地；host refcount-rule 951 MB、tools-722 654 MB `-Clean`（前核无活运行）、refcount-base 误删 1,137 MB（不补建，C-750 下一趟 run 已重建）；lease 119→15（清 104 = 原缺 94+旧目录 8+已移除树 2）；终态 `git worktree list` 26、Camel-wt 根 5 文件 23 目录；清单 `D:\Temp\c1216_725_cleanup.tsv`（27 行）。
- **裁定**：lease 104 认可（不再回填）；两空目录列着不 force；**存档不得删**，补按类型一页（扩展名计数/大小、最大 20 文件、目录 Top 10）`D:\Temp\c1216_725_archive_types.md` 报决策者。
- **C-735 已关**（69b 落 `f2fc07bf7b`），task-24 完成、非未办；exec-unify 余 **C-743/task-25**（磁盘四类上限，按 task-25 原文）与 C-755 收尾。C-733 已在 lane-p6-audit（task-23），未改派。
## 2026-12-25T18:44+08:00 关卡 C-1216-755（a43f8512a2）：清理完成：根 5,292 文件+79 目录存档后删、5 树 3 移 2 空目录留、frontend-typing 留、host 两镜像 -Clean、refcount-base 误删记明不补、lease 119→15；存档未删、按类型页已报 DM

## 2026-12-25T18:45+08:00 C-755 关（a43f8512a2）；存档按类型页已报；lease 104 认可
- 存档按类型页 `D:\Temp\c1216_725_archive_types.md` 已报决策者（根 5,292 文件 1,028.67 MiB：日志/文本 4,111=1,003.08 MiB（97.5%）、数据/表格 355=14.60、图转储 34=3.45、补丁 74=3.24、源码/脚本 621=1.94、归档 7=1.09、文档 60=0.82、临时/备份 30=0.45；扩展名 Top `.log` 3,026=849.46、`.txt` 1,048=153.60 等；79 旧目录 369.29 MiB：日志/消息 10=198.61（53.8%）、运行/审计 11=152.56（41.3%）、探针/草稿 18=15.63、源码/补丁/杂项 9=2.14、quarantine 4=0.35、空 27=0）；**存档未删**。
- C-755 关（`a43f8512a2`）。exec-unify 余 C-743 三天监看（A：只等/监看）与 359 card-busy skip 实数；转 C-747。
## 2026-12-25T18:50+08:00 D-1225-177：存档只删根散 .log（留引用），其余保留
- lane-exec-unify 执行：只删 `D:\Temp\camel-wt-archive-20261225` 根散 `.log`（3,026 个、约 849 MB），删前按文件名在 internal、reports、仓库归档查引用，被引用的留下；`.txt`/数据表/图转储/补丁/源码脚本/归档包/文档与 79 旧目录全保留；报删数/释放/留引用数。答复编号 D-1225-177。exec-unify 先做此小项再回 C-747。
## 2026-12-25T19:12+08:00 D-1225-181：C-747 不停；C-709/C-728 归决策者；C-723 留 tools 车道；tools 线 pause
- 照决策者：**C-747 不停**；**C-709（重启后派工未送达）与 C-728（装配锁）归决策者做**（卡面已注明）；**C-723（TSan 构建污染 test-modules 的 .cmo）留在 tools 车道，lane-exec-unify 交回 C-747 后先接它**；在此之前 **tools 线 `pause = "唯一席位借给 C-1216-747，交回即恢复"`**（按决策者令写；暂停期间提醒不响，每次汇报列出直到解除）。
## 2026-12-25T19:27+08:00 关卡 C-1216-709（84fa2f70e4）：fsh-dev 827a7ef83a + 0e841f8ffe（redeliver 检查先换 home 再载插件）走快车道落 84fa2f70e4（19:27）；重启后未送达派工自动补发（10 条全绿）。

## 2026-12-25T19:28+08:00 C-709 关（84fa2f70e4）；C-723 留 tools 车道
- **C-709 关**：fsh-dev `827a7ef83a`（重启后未送达派工自动补发）+ `0e841f8ffe`（redeliver 检查先换 home 再载插件）走快车道，19:27 落 `84fa2f70e4`（tip parent p1 `ae2d711504`、p2 `0e841f8ffe`；两笔均 ancestor rc=0）；`oversight-redeliver` 10 条全绿。**C-723**（TSan 构建污染 test-modules 的 .cmo）仍留 tools 车道；lane-exec-unify 交回 C-747 后接。
- tools 线 `pause`（唯一席位借给 C-1216-747）保持到 C-747 交回。
## 2026-12-25T21:40+08:00 构建机读数：D-191 只读量、D-192（debug-info 是晋级自己的 RelWithDebInfo 编）
- **D-191 只读量**（21:32–21:36；原始在宿主机 `~/camel-work/.oneshots/d191-20261225-213233/{survey.txt,vmstat.txt}`）：按用户 我们 10.3–12.0 核、其他用户合计 15.3 核（约 20 账号）、内核 5–9 核；32 核全饱和（load 103.5、vmstat 间隔两行 id 0、us 73/70、sy 27/30）；iowait 0、无换页（si/so 0、swpd 0、free 31 GB、cache 290 GB）。我们内部：编译+链接 7.9 核（clang++ 757+clang-23 25+ccache 6；采样无独立 ld/lld）、测试 2.1–2.5 核（camel 211–251+node 12）、显卡测试 ≈0.1 核、其余 0.2 核。四构建：build-0 `debug-info`（RelWithDebInfo，1071，675/1071）；build-1 `fn-values`（1072，616/1072）；build-2 `fn-values-r2`（1071，**build 完 hits=959 misses=12**）；build-3 `merge-seat-2`（73 批，1071，738/1071）。`outline-id-free`（C-727）hits=153 misses=818（换底+改广泛包含的头）；Release 工具构建 hits=969 misses=2。
- **D-192**：`tree-debug-info` 是**晋级 job `20261225-130130-f231d48d` 自己的 RelWithDebInfo 编**（`promote.mjs` 头注 + `compileRefusal`：发布闸要求同提交另编一次带调试信息、exit 0 才可前进；树 `D:/Temp/camel-gate-state/promotion/tree-debug-info`、枝 `camel-sha-f231d48d1380`、run `45072-20261225210534`、21:05:34 起）；占 0 号槽=晋级槽，合规；几乎全不命中是配置不同（RelWithDebInfo vs Release），非浪费；**停它=拒发**。**规则记给车道**：车道不许占 0 号槽；要 Debug/RelWithDebInfo 先看同尖已有安装能不能用。并行数、车道数不变；换底后的重编照旧。
## 2026-12-25T21:47+08:00 晋级 `20261225-130130-f231d48d` 判 new red 未发布；D-192/ D-190；73 批近落
- **晋级判定**（21:44:43）：`new red` → **未发布**（develop 仍 `76e27e97c352`；工具记 `promotion-358`：`9915 cases, 57 red, 3 new, 0 new crash, 2/2 re-run timeouts green`；gpu 4 红 0 new、6 未跑）。**3 新红全是同一例 `value.tail_value` 的跨后端对照份**（fvm/jit/prl 各 `differs from value.tail_value.nvm: exit_code`，三条 unattributed）；参照 `value.tail_value.nvm` `timed_out=True sig=SIGTERM wall=30098 ms cpu=6765 ms`（已重跑绿；fvm/jit/prl 自身 exit 0）。`not comparable: 1` = `transforms.jvp_lifts_a_call_through_a_value`（8000/570 ms）。load 78.96→88.12（not comparable to quiet-host）、`[SLOT] concurrency 10.89/16`；`[SPLIT] build 48.5 s, test 911.2 s, total 959.7 s`；`[compile] debug information (2353 s)`。**处置**：按规则 28 原文报 DM，没重跑/没开卡/没停跑，默认不自行重起，等 DM 定（负载放过/重起/开卡）；**不是 `waiting_case`，不是代码缺陷样**。日志 `D:\Temp\camel-gate-state\promotion\20261225-130130-f231d48d\worker.log`。
- seat-1 转 D-190：fsh-dev 已快车道落 `9813c58fef`（p2 `3952b8a17e`，`cpu_report_timeout_sleep.mjs`+`cpu_report_termination.plan.toml` 只动用例）；随后在 load 高时点名跑 `cpu_report_termination` 两条并报原文。
- 73 批仍在编（21:42 到 1049/1071）。C-741 第 1 笔换底 `82ca701f63` 排 73b；第 2 笔另枝 `lane/C-1216-741-graph-segments`（旧名 `-unit-graphs` 是 C-748 已合旧枝，不动）。
## 2026-12-25T21:52+08:00 D-193：三条新红归测试工具（不开卡）；留 DSH 重启空当；晋级等三样
- **D-193 裁**：`value.tail_value.nvm` 超时后 fvm/jit/prl 拿残缺结果比出"与 nvm 不同"，参照重跑绿后三份未重比 → **测试工具缺陷，归决策者修，不开卡、不查代码**。改法：只因对照失败而参照份第一趟超时的，跟在参照份后一起再跑一次、按新结果判。
- **顺序**：① 现在留 DSH 重启空当——seat-1 不起晋级、**各车道照常编和跑**、73 已落不等重启（`c19568288f`；其后文档批 `21628c2f3c`）；② **下一趟晋级等三样**：DSH 重启完 + 73 落地（已落）+ 决策者修复进 integration（他走快车道，推完给 sha）；三样齐从当时尖 `--publish`、不再问；晋级前点名**只跑 73 自己的**；③ 决策者修好快车道落点 sha 给协调者；④ **计数模式那趟仍排在发布之后**。
- **行动**：已令 seat-1 起 ① ②（D-190 两条 `cpu_report_termination` 点名照跑、报原文）；seat-2 的 73b 照起不等重启（被打断按枝上 WIP/规则 25 恢复，不重做已落 73）。文档批已推 `21628c2f3c`（rc=0；moved 9094→9094 0/0/0）。

## 2026-12-26T15:22+08:00 D-1226-12 腾空间手完（.readings 19.39 GiB）；D-1226-13 fsh-dev 快车道 failed→手动整枝合
- **腾空间手（D-1226-12，lane-nvm-residual，C-774）完**：tangshan88 `/home/zjwei/camel-work/.readings`：压前 du -sb 16,330,241,233 B（du -sh 20G，df avail 201G）→ 压后 15,609,479,213 B（du -sk 20,334,344 KiB = 19.39 GiB < 20 GiB cap；df avail 209G）。614 目录：437 旧（>2 天）/163 近两天未动/1 非 run；247 目录 338 文件（>1 MiB、非跳过名单）gzip -c -6→gzip -t→替换 .gz：省 939,448,944 B（≈895.9 MiB），0 失败 0 丢失；196 个跳过名单大文件（1,526,485,117 B）原样；247 个 `.size` 删（部分已重建）。前十 run 见回报（最大 sub5 358 MB 多小文件；其余最大为 ~17 MB plan-summary.sent）。361 保护：plan.out 与 run 60036 summary.json 复制到 host `.readings-keep-20261226/` + 本地 `D:\Temp\lane-nvm-residual\promotion-fc7d58544f\`（sha256 9595684b5452…/44b5db14e5bb…），未重跑；清单在 host `/tmp/lane-nvm-residual/`、本地 `D:\Temp\lane-nvm-residual\`。
- **D-1226-13**：fsh-dev@3e44978a6b 快车道 15:09:43 outcome=failed（改工具枝 node 自测 strictEqual 断言，nothing was pushed，atomic 未拆）；15:02 那趟为 overtaken（尖被 C-769/文档批动了，非失败）；watcher PID 55404 仍在。按裁令 merge-seat-2 手动整枝合 fsh-dev@3e44978a6b（先自测、再不带计划最小主机运行）；同一自测再红则抓失败测试名+原文报决策者，不绕检查。C-757 卡 after=["C-1216-768"] 已写入（待随文档批）。
- **362 晋级**（seat-1，按常规节奏）：job `20261226-070950-ee738559`，pin `ee738559f0d5`，backends `all -- all (because src/stdlib/std/fvm/fastvm.h (fvm)…)` → 9925 例；361 已发布 develop=`fc7d58544f56`（job `20261226-064924-fc7d5854`，no new red，记 359：6573 例 37 红 0 新，只读 fvm）。

## 2026-12-26T15:57+08:00 C-751 TSan 第一趟（漏 -Backends all，重跑）；批 77 落 79411771ec；363 仍未发
- **C-751 清理已提交** 9902855b3b「Name the program a hosted pc belongs to in one place」（hosted.h 私有 PcProgram + programAtPc，compileEntryAtPc/loopPcsOfAtPc 共用；graphs_ 改按 offset 排序 std::upper_bound 二分再回退跳过 length=0；program 由 start 反查）。
- **TSan 第一趟**（run 20261226_151938_36920_6h43，host tangshan88，tip 9902855b3b，binary sanitize-thread sha256 cc9d1cdcc24c，-Build release -Sanitize thread -Plan test/plans/feat/para -Jobs 8）：total 210 / pass 106 / fail 0 / skip 104（skipped by build 16，**back end not selected 88（jit,nvm,prl）**）、re-run 2 passed 2、[TREE] clean；TSan data race 原文 0 次、reds.txt 0 行。**漏给 -Backends all** → 88 条没跑，不算 para 面全绿；lane-prl-each 按 -Build release -Sanitize thread -Backends all -Plan test/plans/feat/para -Tier fast -Jobs 8 重跑。
- **批 77 落** 79411771ec（C-747/C-749/C-734-targets-members；3617d65726 为其 p1）；C-751 重跑换底到它。
## 2026-12-26T16:20+08:00 关卡 C-1216-728（27b0fd488c）：装配锁枝已合入（27b0fd488c2，批 da6fdbeb548a 里的 lane/C-1216-728-build-install-lock）；归决策者做，卡随 D-1226-26 收尾关闭


## 2026-12-26T16:24+08:00 C-1216-728 关（枝已合入 27b0fd488c2，D-1226-26 收尾）
- C-1216-728（装配锁，归决策者做）随 D-1226-26 收尾关闭：枝 `lane/C-1216-728-build-install-lock` 已合入（批 `da6fdbeb548a` 的合并提交 `27b0fd488c2`）。
## 2026-12-26T17:55+08:00 关卡 C-1216-774（b6cfbb5e2e）：6h 保护落 b6cfbb5e2e：最后写入在 CAMEL_READINGS_YOUNG_MIN=360 分钟内的一趟不进 cap 两规则、超 cap 照报并留下次；自带测试 12+ 行；量测 6h 内 139 趟均未动


## 2026-12-26T18:06+08:00 D-1226-36：C-1216-774 核后关（b6cfbb5e2e）；开 C-1216-785 旧读数按趟打包 → lane-nvm-residual
- **C-1216-774 已满足判据，关**（commit `b6cfbb5e2e` "camel-remote: the readings cap leaves a run alone until its summary can be fetched"，06:51Z，在 integration）：`readings_cap` 的 `young_min=${CAMEL_READINGS_YOUNG_MIN:-360}`：最后写入在 6 小时内的一趟不进两条规则（trim 与 whole）；超 cap 仍照报 "…referenced failures and runs written in the last 360 minutes are kept whole"，老化后下一次 cap 再动；`camel-remote-cleanup.test.ps1` 12+ 行同笔测试。量测佐证：6h 内 139 趟无一有 .gz、未被清仓动（D-1226-34）。判据「进行中/未取回的 run 的读数不再被并发 run 回收」由该保护满足（mtime 在 6h 内）。
- **D-1226-36**（决策者）：读数仓处置不取四选项，改「旧读数按趟打包」不删证据（6h 前 594 趟 18.59 GiB；压缩 16 倍；全仓纯文件只 8.83 GB，多出的是 239 万小文件块与目录开销；只压大文件不够）。开 **C-1216-785（tools）**，派 lane-nvm-residual 马上做：① 写入超 24h 且无进程在读的一趟整目录打成同名+后缀压缩包放原处（先临时名，核包内文件数与总字节同原目录一致、能完整解出，再改名，最后删原目录；任一步不符留原目录报名字）；② 取读数、清仓计量、点名保护三处认得包（取名时包内解到临时处给；点名对包与目录相同）；③ summary 与 durations 除包另留一份在包旁（常用查询不解包）；④ 每次清仓只包有限几趟（时间上限，不拖慢在跑测试），存量一次单独后台任务做完、单线程低优先级；⑤ 自测四类（内容逐字节一致；打包中途打断原目录仍完整、重来能成；两个清仓并发不互踩；被点名的失败读数打包后仍取得到）。存量先最旧 20 趟试、报 du 前后与用时，数对了再做全部；做完前 cap 照旧、不放宽、不手工删。另：从 integration 尖起一趟晋级、不等 C-781（红已有卡不挡发布）；C-593 换底后与 C-781 一起进批（80 已在编 703+773 → 实际为批 81）。

## 2026-12-26T18:35+08:00 C-1216-785 已派 lane-nvm-residual
- 枝 `lane/C-1216-785-readings-archive` 自现尖；bind slot dev card=C-1216-785。五项见上（D-1226-36）；先最旧 20 趟试报 du 前后与用时再全量；存量为一次性后台单线程低优先级任务；改 camel-remote 的批推前最小编译无计划运行；做完前 cap 照旧。C-781 第二笔等批 81 落点。

## 2026-12-26T19:30+08:00 C-1216-785 交回（卡留开等 backlog job 完）：readings pack/keep 保护
- 枝 `lane/C-1216-785-readings-archive@469d36d265bcd1a240c6455d9fc3df42f447d0a5`（base 8c6bd8c323；3 笔 `b7193ef994` pack、`e6c818173d` keep 保护+repair、`469d36d265` staging 出 readings 根；6 文件：`internal/tools/camel-remote.ps1` +~520、`camel-remote-fetch.ps1` +79/−40、`camel-remote-readings-pack.test.ps1` 新 415 行、`camel-remote-fetch.test.ps1` +54、`internal/tools/README.md` 2 行、`test/plans/repo/tools/selfchecks.plan.toml` 新条目 selfchecks.camel_remote_readings_pack）。
- 要求→码：整目录原地打包（tmp→verify 提取比文件数/字节和/path+size 排序→改名→`<run>.size`→删目录；不符不动目录、`readings pack: FAILED <run>, <why>`、pass 返回 2；中断态先重候选）；读侧/cap/reclaim 认包（fetch dir→.keep→archive 成员到 .records/.readings-extract/<run>/ 共享锁 fd 21；cap 按 run id 计 `.tar.gz` 单元、整包回收不裁剪、reclaim 清单含 archive、引用 run 留包、失败读数整包保留）；摘要/时长旁置 `<run>.keep/` + `<run>.keep.size`；每次 cleanup 限额（CAMEL_READINGS_PACK_MAX 默认 2 / CAMEL_READINGS_PACK_SECONDS 默认 20s）+ `-PackReadings [-PackLimit]` 独立 pass（nice -n 19，du 前后）；cap 本身不变（20 GiB）。自测：pack 72 / cleanup 127 / fetch 76 / args 181 / run-script 34 / clean-readings 34 / run 80 / scratch-ref 24 / plan-inventory rc=0 / selfchecks 入口 1/1。
- 试跑最旧 20（18:40–18:43）：20 打包 0 失败，`du -sk .readings` 24,117,736→23,665,704 KiB（−452,032 KiB），host 148 s/ssh 214 s；dirs 813→801、archives 0→20；每 archive `tar -tzf` OK。过渡发现：旧代码 cap 在 18:44:36 拿走 20 个 `.keep` 及两个 `.keep.tmp` → 远前保护 2100 + `<run>.keep.size` + `readings_keep_repair` 从 archive 修回；20/20 修回（2 个需二遍）；修后 cleanup.log 无 `.keep` 删行（105 archives/105 keeps，19:27）。
- **backlog**：host 脱管 `nohup setsid nice -n 19` 单线程，19:10:48 起（pid 2591241），脚本 `/tmp/camel-readings-pack-backlog.sh`，日志 `/home/zjwei/camel-work/.records/readings-pack-backlog.log`，至多 3 遍到 `0 packed`；19:27 archives 105（85 backlog packed）、keeps 105、dirs 756。**卡留开等 job 完**（完时 log + 计数是完成证据）。已进合并队列：seat-2 在 fsh-dev 落点后按工具批（含 camel-remote 最小真实运行）落。
## 23:12 802 批 91 起；804 草稿备好
- 802（lane/C-1216-802-format-type-when@3325e21dc5）批 91 单枝（23:11 seat-2，base 8c3e967fab）。
- 804（lane-exec-unify）：草稿在 D:\Temp\c804\check.py + frontend.plan.toml——format_roundtrip_verdict/guard（FMTCHECK 摘要 files/changed、CHANGED 行；changed≠0/摘要缺/files 不符/非零退出 → 不写记录并点名）；snapshot(update=True) 在 drop_guard 后写记录前对 chosen+unrecorded 跑 fmtcheck；_self_test 加三例；镜像里 self-test OK。等 802 落点起 lane/C-1216-804-parsecheck-format-roundtrip。
## 23:40 fsh-dev 快车道：775-7 与 3eff17d08f 落成；锁事件结论
- 775 第 7 批（纯测试）seat-1 手工批 23:14:50–23:24:35（591.5 s）落 7776b538b3；期间 23:17:19 watcher 的 fsh-dev pass 撞上同树重并的 index.lock 失败。seat-1 只读查：无锁文件残存（瞬态）、无 git 在用、无进程占树；是 watcher 与手工批争 fast-lane 树（我此前让 seat-1 用 fast-lane 树）。定：fast-lane 树只给 watcher，手工快车道批改用 merge-seat-1 树。seat-1 清 fsh-dev failed 行（备份 camel-fast-lane.json.bak-merge-seat-1），23:29:49 pass 重试（fsh-dev 尖已动到 3eff17d08f）→ 23:34:23 落 4d35c1ed72（is-ancestor 3eff17d08f rc=0）。
## 2026-12-27T00:19+08:00 关卡 C-1216-804（acf51f7fed）：批 96 落 acf51f7fed；snapshot(update=True) 加格式往返门（CHANGED 拒绝写）；自测三例；-Changed 2/2 NEW=0；-UpdateAstHashes 走新门

## 05:16 C-1216-785 关、枝存档（被 D-1227-47⑤ 取代）
- 785（读数旧趟打包不删证据；枝 lane/C-1216-785-readings-archive@469d36d265bcd1a240c6455d9fc3df42f447d0a5，base 8c6bd8c323，3 笔 b7193ef994 pack、e6c818173d keep+repair、469d36d265 staging 出 readings 根；6 文件 camel-remote.ps1 +~520、fetch.ps1、两 test、selfchecks.plan、README）19:30 交回后等 backlog job 未进批，已落后 integration 427 笔、10h 无人接。决策者 D-1227-47⑤ 改"删已有结论的旧记录（留论文/发布测试）"→ 打包路线被取代：枝打本地存档 tag **wip/C-1216-785-readings-archive**（=469d36d265）后删 lane 枝；785 关（无提交，读 commit 记现尖）；测试记录清理由 seat-2 按⑤做。
## 2026-12-27T05:17+08:00 关卡 C-1216-785（95c0f3c8ca）：785 被 D-1227-47⑤ 取代（改为删已有结论旧记录、留论文/发布）：打包枝 3 笔（469d36d265 等）存档 tag wip/C-1216-785-readings-archive 后删 lane 枝；卡关，无提交。

## 2026-12-27T06:36+08:00 C-1216-846 交回（lane-stream-s3-fuse，只读量；host tangshan88）
- **结论**：05:20→05:59 少的 17 GB 是构建期间临时占用，06:06–06:14 还回约 9 GB；窗口内留下的净增约 1 GB。读：run 日志 05:11:37 空 163 GB、05:37:44 空 163；.remote-runs 06:06:05 157→06:13:25 158→06:14:48 160→06:19:45 155→06:23 156；06:36 df 156（/dev/sdd2 1759G，用 1514G，91%）。不用写“其余不在我们名下”（camel-work 之外除 retained 外没看）。
- **我们名下现有（du -B1，06:15–06:17）**：camel-work 83,443 MB（.slots 30,920：4 槽树 out/ 27,048 = build-1 10,188(含 out 8,989)/build-3 9,020/build-2 6,531/build-0 4,479，含 latest ~327 MB、debug 3.2–3.5 GB、sanitize-address 最大 4.4 GB；每槽 .git ~590 MB（205 MB pack+380 loose）+ build ~0.5 GB；31 棵 checkout（29 车道+2 merge seat）≈33,460，单棵 .git 0.45–0.53 GB，**test/results 16,779 MB**（rules-actions 1,970、fn-values 1,946、free-recorded 1,883、has-aux-third 1,704、prl-each 1,242、tangent-tuple 1,157、debug-assertions 1,157、refcount-count 1,047、refcount-rebase-test 967…）、.readings 17,424、.tmp 1,477）；~/retained 19,476；我们 /tmp 31,900（6,921 目录；/tmp/c* 探针 17.5 GB，/tmp/c827 10,609 含 05:01 tree-final 10,220 MB；camel-remote-* 12.4 GB 其中 **27 个遗留 slot-tree.tar 10.4 GB**（12-22 1/0.3、12-23 2/0.4、12-24 3/0.5、12-25 13/6.2、12-26 3/1.8、12-27 5/1.2）；camel-* 1.2）；ccache 不在 camel-work（~/.cache/ccache-camel 30.76→30.81 GB，上限 40、cleanups 715 两次相同，窗口无长无清理）。合计 ≈165 GB。
- **窗口 [05:20,06:00] 现存写下 5,865 MB / 700,457 文件**：5,220 MB 在 29 棵 checkout .git = pack 1,540 MB（gc/repack 重写=churn）+ loose 4,371 MB（409,648 对象里 709,648? 硬链接共享，links=18 同 inode；两棵新 checkout 硬链接克隆刷 ctime）+ .readings +0.3 GB + build 0.2 GB → 净增 ≈1 GB（2 新 checkout 各 ~205 MB pack + readings 0.3 + build 0.2；今日共新建 11 棵 checkout 02:13…05:57）。
- **临时占用**：slot-tree.tar 每次构建 run scratch 里打（0.2–1.16 GB，sync 完 rm）；build-N.come-in ~1.15 GB/slot；retain .new 拷贝（debug 3.4 GB，换入后旧删）；每 run scratch 跑完删。05:59 前后同挂 ~10 GB 出头，06:06–06:14 随 run 结束还 ~9 GB → 对得上 151→160；churn 5.9+还 9≈15 对 17±2（整 GB 取整）一致。
- **留存增长 → 该管的规则为何没管到**：① 新 checkout pack ~205 MB/棵（今日 11 棵）：cleanup_host_checkouts 只删本地 worktree 已不存在的，reclaim_idle_checkouts 要 6h 闲且 free<120 GB（现 156）→ 不触发；常驻 31×~0.5≈15 GB。② Camel.git 33,415 loose（322.59 MiB）+62 packs（265.52 MiB）；cleanup_camel_scratch 只清 1440 分钟前 staging refs、**从不 gc/prune**；checkout gc --auto 只在 gc.log 写 unreachable loose 警告（87 B；prl-584b 04:16、loop-effects 05:16、fixture-caliber 05:51），没人 prune。③ 槽树 out/ 四安装 27 GB：cleanup_labels（host-slots.sh:563）明确跳过 latest|debug|sanitize-address|sanitize-thread；文档 55–57 行“Nothing sweeps a slot's tree” → 设计常驻。④ **checkout 的 test/results 16,779 MB 没有规则看它**（reclaim_readings 只管 .readings；cleanup_host_checkouts 只在 worktree 没了时删整棵）；窗口未长，是前几天遗留；文档“checkout 只放源码”与实测不符。⑤ .tmp 1,477 MB：cleanup_tmp 管（24h 没写+lsof 无占用），现在是今天的。⑥ /tmp 遗留 27 个 slot-tree.tar 10.4 GB：camel-remote.ps1:6584–6594 对别的 run 的 scratch 按 rule 12 只打印 leaving old scratch 不删（且只点名 camel-remote-* -mmin +1440；/tmp/c* 探针 17.5 GB 连点名都没有）；跑挂/被杀/Cancel 的 run 留下的无人收尾。⑦ .readings 17,424 MB：785 打包 12-26 21:11–21:13（cleanup.log kind=readings-pack），上限 20 GiB，窗口 +0.3 GB 符合。
- 证据：host /tmp/c846/（top.txt、slots.txt、slot-trees.txt、retained.txt、recent-camel.txt、win-camel.txt/win-tmp.txt/win-tmp-newdirs.txt、tars.txt、tmp-sizes.txt、tmp-dirs.txt、progress*）；本地件 D:\Temp\d1226\c846-*.sh。host 上只在 /tmp/c846 写，camel-work/retained 未写，未进 camel-work 之外。**846 关**。
## 2026-12-27T06:38+08:00 关卡 C-1216-846（4543dba136）：只读量完：17 GB 是构建期临时占用 06:06–06:14 还回 ~9 GB，窗口净增 ~1 GB；报告列 camel-work 83.4 GB/slots 30.9/retained 19.5//tmp 31.9/ccache 30.8 GB；留存项 test/results 16.8 GB、/tmp 遗留 tar 10.4 GB 无规则管；host tangshan88。

## 2026-12-27T06:58+08:00 D-1227-58：846 报告收下；留存清理缺口立卡 C-1216-851 走任务池（随后放行）；Camel.git 不 gc/prune
- **D-1227-58（taken）④**：磁盘报告收下；立卡走任务池（随后放行）：**C-1216-851**（tools）——checkout test/results 16.8 GB 无规则管；/tmp 27 个遗留 slot-tree.tar 10.4 GB 与 /tmp/c* 17.5 GB 是跑挂/被杀/Cancel 的 run 留下的、camel-remote 只打印不删（/tmp/c* 连点名都没有）；造清理规则（按龄/占用回收、点名、日志可查、只删我们名下的）。**Camel.git 不做 gc、prune，照旧**。
## 2026-12-27T07:00+08:00 D-1227-59（tools，C-1216-851 放行）
- **D-1227-59（taken）**：按各线次序排、不停在做的活，有车道空出来时再接（当时 16 个活跃子代理满了）。C-1216-851 卡面按原文补全：① test/results（06:36 读数 16.8 GB）与 .readings 合算 20 GB 上限；删前核无在跑运行、未被 paper/release/internal/reports 引用；同一次运行 .readings 已有副本先删，没有副本按时间旧→新。② /tmp 的 camel-remote-*：结束/取消/被杀由发起调用删自己目录；每次清理另删我们账号、对应运行已不在、>1 天的（遗留 tar 10.4 GB）。③ 车道探针改 camel-work/.tmp/<卡号>、关卡删；旧 /tmp/c*（17.5 GB）只删归我们账号+卡已关+无进程+>1 天，不满足的列出。删前 stat 核归属、不是我们的不碰不记；Camel.git 不 gc/prune、槽树 out/ 与 ccache 不动。判据：先只列不删报清单大小，再按条件删、报删前删后可用空间；改现有清理函数、净行数小、不另起脚本。待空车道（lane-kernel-tidy 待命）接。
## 2026-12-27T09:17+08:00 关卡 C-1216-851（ae5f64dffa）：851 随快车道落 ae5f64dffadc（08:20:39；p1=c2ea9c0c、p2=e8a2f789c7；3 文件 +178/−15：SKILL.md、camel-remote-cleanup.test.ps1、camel-remote.ps1；no compile；合并树自测全过（cleanup 142/0 等）、camel-remote 不带计划最小运行 exit 0）

## 2026-12-27T09:58+08:00 C-1216-851 关：随快车道落 ae5f64dffadc（08:20:39）
- 851（清理三处无规则管的留存）：p1 c2ea9c0c1ccf + p2 8a2f789c7；diff 3 文件 +178/−15（SKILL.md、camel-remote-cleanup.test.ps1、camel-remote.ps1）；--no-build 自判 no compile；合并树自测全过（camel-remote 全套 ps1/mjs，cleanup 142/0、orphan、slot-sync、install-lock、check-tail、install-and-crash 等）；camel-remote 不带计划最小运行 host run exit 0；guards/checks 0；moved-entries 9200→9200；traces 0 with traces；日志 D:\Temp\merge-seat-1\b851.log。落点 e5f64dffadc345b1a3392c464d10d288bf02fc4，is-ancestor e8a2f789c7 rc=0。851 关。
## 2026-12-27T13:55+08:00 D-1227-107：开 C-1216-867（重记语法树快照时当场查格式化往返）
- 决策者：`test/tools/parsecheck/check.py` 重记快照（**窄重记与整批重记**）时，对**新增和变动的那几行所指的文件**跑一次 format 检查：**changed、unstable、dropped、duplicated、unplaced 任一非 0 就拒绝写入，逐个点名文件**。**判据**：自测里一个会被格式器改掉语法树的小文件被拒、一个正常文件照写；**拿 820a3f09a3 那两个用例在格式器修好之前的安装上试，必须被拒**。**不改快层与慢层的条目。**
- 卡 **C-1216-867**（tools，do 199 字 / done 109 字）；**排队：各线次序、空位再接**（当前各车道都忙）。
## 2026-12-27T15:35+08:00 871 构建机磁盘增长排查（决策者 11:08 派）
- 构建机空闲盘一小时少 20GB（174→164→154），保留安装与读数两处合计没动。经 camel-remote 只读查一次：camel-work 各顶层目录大小与 df 总量对照、hostname、增长在哪里；是我们的且按清理四条可删就删，其余列出。派 lane-nvm-residual。
## 2026-12-27T17:05+08:00 871 构建机磁盘读数（lane-nvm-residual；tangshan88 / 88zjwei，11:13–11:38 只读 ssh；df 源 /dev/sdd2、根 1.8T）
- **没有持续的 20G/h 净降，是构建尖峰涨落**：free 11:13 152G → 11:19 146G → 11:23–29 150G → 11:35 154G → 11:38 153G（91–92% used）。6.5 分钟采样（11:24:04→11:30:38）used −2.72G = retained 被剪 −3.22G、.slots +0.73G、.readings +0.12G、ccache +0.04G、/tmp +0.13G、别人 0；94 秒采样 used +0.76G 全在 .slots +0.69G（正在构建）。
- **增长在哪里（证据，均自家）**：① `camel-work/.slots` **32G**（build-0..3=4.4/9.5/6.7/11G），其中 **26.6G 各槽 out/<配置> 安装**（latest 0.33G 每次覆盖、debug 3.5G、sanitize-address 4.4G、sanitize-thread 0.7G；跑 debug/TSan/ASan 的车道就在槽里写 3.5–4.4G），build/ 0.3–0.55G、.git 0.24–0.56G/槽；② **git pack 累积**：1108 个包 8.6G，**今日 530 个 6.18G**（>1 天 0.98G）；11:08 一次尖动 9 检出各拉 205MB=1.8G；③ **ccache-camel 34G**（186,288 文件，+1–2G/h）；.cache 共 52G（huggingface 16G、ccache 1.4G 未动）；④ **.readings 19G**（932 趟，近 90 分钟 1.11G）；retained 19.5–22.7G；⑤ **/tmp 49.6G**：c827 11G（活跃探针）、f741survey 3.6G、c739h 1.7G、c624-snap/final 1.4G、f741probe 0.65G、343 个 camel-remote 暂存 3.6G（2 个在跑）。
- camel-work 顶层 71G（11:34）：.slots 32G、.readings 19G、.tmp 1.5G、检出 40+ 共 ~16G（merge-seat-2 2.9G、rules-actions 1.5G、prl-each 1.1G、free-recorded 1.1G、has-aux-third 0.9G、debug-assertions 0.8G、wait-fallback 0.8G…）、Camel.git 104M。自家 $HOME 242G（.cache 52、camel-work 75、retained 22.7、camel-eval 28、.conda 9.1、.local 8.5；旧探针 h604 1.5G、verify/verify2 各 217M、tmp-809 352M、c482-fe-snapshot 398M、tensorflow-master 411M、camel-install 374M 等）。**不是我们/没动**：别的用户合计约 404G；docker 静态（images 173G/可回收 114.6G、containers 8.9G、volumes 13G、build cache 85G，最新镜像 12-09）；/var/log syslog 3.7G+auth 1.9G+kern 0.45G；du 1012G vs df 1.51T 差 ~500G 是 zjwei 读不到的 /var/lib/docker(~280G)、别人 0700 home、/root，均静态。
- **删了（四条核过：zjwei 所有、卡已关、无进程用、>1 天、专用根）**：`/tmp/c726-base-sanitize-thread` 709M（C-1216-726 done=并入 C-727，12-25 树，ps 无引用）、`/tmp/camel-remote-test-447` 4K；共 709M（df 152→153G）。**留**：.slots/.readings/retained/.cache/检出 全留；342 个 <1 天暂存 3.6G（四条要 >1 天）；c827/f741survey 活跃探针、c739h/c624 未满 1 天；/tmp 下 29,362 个 >1 天的 zjwei 旧条目（大者 h303-m 222M、torchinductor_zjwei 187M、h303-step 153M、srC.tar 80M、h49a 67M，共 ~0.7G，无清单）；$HOME 旧探针 ~5G（无清单）；docker/别人的 home/root 不碰。
- **若要再省（待决策者定）**：①四槽 out/ 的 debug+sanitize 安装 26.6G 是否每槽都留；②$HOME 旧探针 ~5G 与 /tmp 旧探针 ~0.7G 可开清理卡；③docker build cache 85G/reclaimable 114.6G 共享非我们；④/var/log 6.8G 要 root。**871 关**（读数报决策者）。
## 2026-12-27T11:40+08:00 关卡 C-1216-871（89a82a0c3f）：871：构建机 tangshan88/88zjwei 无持续 20G/h，是构建尖峰涨落（free 146–154G）；增长=自家构建：.slots 32G（26.6G 是 debug/sanitize 安装）、git pack 8.6G、ccache 34G、.readings 19G、/tmp 49.6G；别人/docker 静态；删 709M、其余留。

## 2026-12-27T17:30+08:00 D-1227-135：磁盘清理 → 新卡 C-1216-874（tools），空车道顺手做不占构建
- 派工（决策者 11:56）：① **/tmp 自家探针目录逐个对卡**（c624、c739h、f741survey 这类）：卡已关、没有进程在用、超过一天、里面没有唯一一份读数的，删；有读数的先收进归档再删；c827 等活跃的不动；/tmp 一天以上旧条目**同一口径、只删属主是我们的**，`pointcore` 开头与 `duckview` 不碰。② **$HOME 旧探针只列清单、不删**；docker、/var/log、别的用户一律不动。③ 四个构建槽 debug 与 ASan 安装先留着，空闲低于 80 GB 时再删最久没用的那份（下次用会重建）。④ git 包一天 530 个、同一批对象九个检出各拉一份：检出已共用一个对象库的话不该如此 → **列出是哪九个、为什么没有共用，先不改**。经 camel-remote 在构建机上做，**报删前删后的 df 与 hostname**。**空了的车道顺手做，不占构建。**
- 派 **lane-nvm-residual**（871 手熟；869 在做，874 在其读数等待时顺手做、不打断 869）。
## 2026-12-27T19:35+08:00 874 读数交回（待补"九个检出"点名即关）；869 在跑
- lane-nvm-residual 报 874（D-1227-135）：host tangshan88（88zjwei uid 1015）df /dev/sdd2 删前 12:02:11 用 1,627,584,143,360、空 164,413,018,112（91%）；删后 12:09:50 用 1,631,187,701,760、空 160,809,459,712（92%）；窗内别车道写 ~5.7GB、df 净降 3.6GB；自家 /tmp 旧条目（>1 天）14.78→12.67GB、实删 2.11GB（freed_kb=2,068,591 du）。删（每条：属主 uid 1015、卡不在卡表、无进程 /proc cwd/exe/fd/cmdline、>1 天；skipped 0）：255 个关卡片探针目录（读数型文件先拷归档）、1,225 个关卡片散文件 mv 归档、7,695 个工具自动临时目录直接删。归档 `~/camel-work/.readings-keep-20261227/tmp-probes/`（308MB）。留：活跃/开卡片 55 目录+237 文件；<24h 探针（c624*~2.2GB、c739h 1.66GB、f741probe 666MB、f741survey 3.69GB、c827 10.9GB 今天 11:55 仍在写）；无卡证据 3,597 目录+180 带号无记录目录只列不删（清单 D:\Temp\c874-rest-dirs.txt、c874-e.out、c874-lists\c874-{del-dirs,del-files,scratch-dirs}.txt）；$HOME 旧探针 131 条只列（c874-home-probes.txt）；四槽 debug/ASan 留（空 160.8GB ≥ 80GB；.slots 32.75GB 等）；git 包：camel-work 38 检出、31 今天写包、总 1,025 包（今天 447 包 6.05GB：build-3 75、call-record 32、build-2 31、build-1 30、wait-fallback/tangent-tuple/refcount-rebase-test 各 23、tree-debug-info/tidy-775 各 22、tree 21、prl-620 19、loop-effects 7…）；无共用：每个检出从本地 bare 全量克隆（无 alternates、pack 硬链接数=1、与 Camel.git 无同 inode）→ 每次 fetch/push 各自重打包；按指示未改。未动 docker、/var/log、别的用户、pointcore*/duckview、锁、tmp.*。**差 D-1227-135 要的"九个检出是哪九个"（11:08 那次）→ 已请与 869 交回一起点名，补上即关 874。**
- 869：已提交 e096d15e5d（规则）+ b10a27e8d2（AST 记录）；新用例 tools.arrangeable/facts.arrangeable_loop_space 在 run 120744_20760_6ody 通过；-Changed Release run 121315_45012_* 在跑；guards 发现 facts→runtime 公共头 include 使 check-layer-includes 26→27 → 已告先尽量避掉 include，真须改 baseline 则单列"改了什么/为什么/先例/只放这一项"（铁律 23）。
## 2026-12-27T21:05+08:00 D-1227-143 备用 HTTPS 推送通道；D-1227-147 每天一趟慢层自动化开卡 C-1216-878
- **D-1227-143（备用推送通道）**：只在 SSH 推 GitHub 连续失败、确认是连不上（非被拒、非落后）时用，SSH 恢复换回；只推 `https://github.com/OpenCML/Camel.git` 的 integration 分支（别的分支/仓库、develop 发布都不走）；git 自取工作站已存凭据，**不打印、不读出、不写进脚本/日志/环境变量/远端地址、不拷构建机**，取不到或弹登录就停等 SSH；钩子与推送前检查照常、不带 --no-verify、不强推、推后核远端==本地尖；每次用了在报点说清起止时间与推了哪笔。现 SSH 通不用做；merge-batch 自动切换暂不改，断了由合并位照此手动推。已转 seat-1 并记档。
- **D-1227-147（每天一趟慢层自动化）**：负责人 12-16 长期批准每天一趟完整慢层（D-1216-30），实际只 12-16 跑过一次。做：promote.mjs 发布成功后判断离上一份慢层记录满 20 小时就在刚发布提交上起一趟 slow（快层用本次晋级读数不重跑、不含 stress；批准号固定 D-1216-30；单独后台任务、不占晋级、不影响退出码）；跑完用现成红表写法落 `<日期>-daily-all-<sha>-reds.tsv` 与 record、和上一份比只列新增红与转绿、报协调者开卡、不挡合并/不挡发布/不加闸；measure.js 的 dailyAll 匹配带提交号的记录名、满 30 小时没有新记录提醒一次。判据：promote 与插件自测各加一例（满 20h 起/不满不起/起跑失败不影响发布；带提交号记录能认出）。**开卡 C-1216-878（tools）**，按线的次序排、不停在做、空车道接。**今天先手动起一趟**：晋级发布后在它发布的提交上跑（没发布成也在 8826c7d331 跑），经 camel-remote 在构建机，报 hostname、用时、与 12-16 那份比新增几条红——已转 seat-1。
## 2026-12-27T21:35+08:00 874 的"九个检出"已补（869 交回附）：11:08–11:13 同一 pack 205,137,108 B 落 9 个仓；无共用机制、按指示不改
- 11:08–11:13 同一包 `pack-f3b05ee16be5a4a35b620eecfaf8e95619446998.pack`（205,137,108 B，11:08）落在 9 个仓路径：`~/camel-work/{tree, tree-debug-info, tidy-775, prl-620, frontend-typing, call-record, count-mode}`（7 个 home 检出）+ `~/camel-work/Camel.git`（裸源）+ `~/camel-work/.slots/build-3`（槽检出，11:13）= 9 份 = 9×205,137,108 B = 1,846,233,972 B（1.72 GiB）；没有共用：每检出独立 clone（url=/home/zjwei/camel-work/Camel.git）、无 alternates、pack 链接数=1、无 inode 重叠；camel-remote 每笔 push 到 Camel.git、各检出再 fetch（git 协议各存一份，不用硬链/--shared/--reference），故每次尖动 9 份同包；**按指示未改动**。
- **874 清账已齐**（此前：自己 >1 天旧探针清 2.11 GB、255 探针目录+1225 散文件归档 308 MB、7695 工具临时目录删；未动 docker/日志/他人；df 前后已报；四个构建槽保留；git 包 1025/447 today 6.05 GB 已点 9 检出）。**卡 874 关**（commit=本节文档批）。
## 2026-12-27T12:50+08:00 关卡 C-1216-874（bda5f17c2f）：874 完：自己 >1 天旧探针清 2.11 GB（255 探针目录+1225 散文件归档 308 MB+7695 工具临时目录）、清单留档；未动 docker/日志/他人；9 检出 205 MB×9 无共用已点名、按指示不改。

## 2026-12-27T24:20+08:00 D-1227-157：慢层被 30 分钟截断 701 项 → 点名补跑（同提交同安装 -Jobs 16、截断不放宽）；两趟合一份表与记录；卡 878 面改
- 今日整树慢层（seat-2，8826c7d331，run 20261227_132657_36352_e2o4，8 并发、-NoBuild）**被 30 分钟截断、未跑 701 项** → 不能当 daily 读数写 record。
- 决策者令（D-157）：① **点名补跑这 701 项**：同一提交 8826c7d331、同一安装、**并发 16**、照样受 30 分钟截断；**两趟合成一份 daily-all 表与记录、写明是两趟**；截断不放宽。② 自动起跑卡（878）照此写：并发 16；截断后剩下隔一趟点名补一次，补完仍有剩逐名列在记录里、不当作通过。③ 报：两趟各用多久、**CPU 时间最多的 20 条**（并发 8 跑 30 分钟还剩三分之一多，看哪些条目占着）。已令 seat-2 不整树重跑、改点名补跑；卡 878 do/done 已改（并发 16、隔趟点名补一次、两趟合表写明、剩的逐名记录不算通过；done 加两趟用时与 CPU 前 20）。
## 2026-12-27T25:15+08:00 车道写文件落主检出：插件按绑定 worktree 设会话工作目录（卡 892）
- D-1227-172 查：12-27 那次命令是 lane-graph-fuse 06:50:48Z `Set-Location 'D:\Projects\Camel-wt\rules-actions'; … [IO.File]::WriteAllText('test\cases\compile\stream\tailrec_producer_collect_fault.cml', …)`（同条 nocatch/plan）→ 同一原因（.NET 相对路径落进程 cwd＝会话默认目录＝主检出；`Set-Location` 不改进程 cwd）。DSH 能力：per-session 持久 `workingDirectory`（`dsh-working-directory` 服务，`ctx.workingDirectory.set(agent,dir)`；`dsh-tool-pwsh:636` 默认 workdir=`workingDirectory.ensure(agent)`）；`spawn_teammate` 现无 cwd 参数（子会话继承父 header.cwd）；`tools/pre-execute` waterfall 与 `ctx.tools.guard` 可拦执行前（文本认命令有漏有误）。
- D-1227-173：**只做一**（插件在绑定/换树/重绑时把该会话工作目录设为绑定行 worktree；解绑不改回、留原树），**不做二**；判据加一条「绑定后同会话相对路径写文件落工作树」；要重启才生效先合入、等自然重启。**卡 C-1216-892**（短卡）已开，等车道空位派。
## 2026-12-27T17:25+08:00 关卡 C-1216-892（e96d78f134）：oversight 插件绑定/重绑设会话工作目录为绑定行 worktree、解绑留在原树；子代理单测过、node --check 过；落 e96d78f13437；moved 9100→9105；traces 0。

## 2026-12-27T29:15+08:00 宿主 build slot 1 无声 exit 2 事故（17:18–17:27，11 个 run；元层工具；lane-graph-fuse 定位并清场）
- 现象：17:18–17:29 多车道（prl-each、refcount-rebase-test、slot-scan-close、debug-assertions、rules-actions）camel-remote run 在「build tree: /home/zjwei/camel-work/.slots/build-1」后约 10 s 无声 exit 2，`.err` 0 字节；各 lane 重试 2–4 次。**不是负载、不是各自树**。
- 原因：`.slots/build-1/tmp/test/run-…/…/stdlib/__cmc__` 是只读（dr-xr-xr-x，某趟干净缓存/555 实验残留）且 `.slots/build-1.come-in` 有同名只读 `__cmc__` → 工具清空 slot 树（`find … -exec rm -rf {} +` / `rm -rf come-in`）失败 → exit 2；而 `slot_tree_is_mine` 里 `exec 8<"$slot_lock_file" 2>/dev/null` **把 shell 的 stderr 永久重定向**，失败信息全吞，所以看起来无声。
- 清场：lane-graph-fuse 手动 `chmod -R u+w` 并删 `.slots/build-1/tmp` 与 `.slots/build-1.come-in`；slot 1 恢复；各 lane 已通知重试（失败 run 没编没跑）。
- **报决策者（元层）**：① `exec 8<… 2>/dev/null` 改成只对该命令定向（先 `[ -r ]` 再 exec，或 `{ exec 8<…; } 2>/dev/null`），别吞整壳 stderr；② slot 树清空时对只读残留先 chmod 再删、删不掉报文件名；③ 只读 `__cmc__` 残留来源要查（干净安装 555 实验或测试工具写的只读缓存）。
## 2026-12-27T30:10+08:00 构建机磁盘读数（应答决策者 17:33 的询问；hostname tangshan88；只读）
- `df -h /home`：1.8T 用 1.6T、剩 122G（93%）。**/home/zjwei 236.8 GB**：camel-work 76.3；.cache 51.6（ccache-camel 34.7、huggingface 15.3、ccache 1.3、vllm 0.2、node-gyp 0.1）；camel-eval 27.6；projects 27.2；retained 21.7（39 个安装）；.conda 9.0；.local 8.4。
- **camel-work 前十**：.slots 31.0（build-1 10.0、build-3 6.8、build-0 6.5、build-2 6.2、build-2.come-in 1.2、build-0.come-in 0.2）｜.readings 17.9（2564 目录）｜merge-seat-2 3.0｜.tmp 1.5｜rules-actions 1.4｜free-recorded 1.1｜prl-each 1.0｜has-aux-third 0.9｜wait-fallback 0.9｜jvp-split-forward-rules 0.9（其后 fn-values-r2/debug-assertions/outline-id-free 各 0.7）。
- **其他用户**：24 个其他用户 home 合计 **530.0 GB**（不写账号名）；`/tmp` 合计 44 G（各户混合，未拆分）。都不是 Camel 协作链的。
- **17:33 前 55–70 分钟内新写**：retained +7.9 GB（新 run 的保留安装，如 tree-debug-info-1926087135 等）、camel-work +6.2 GB（.slots 构建树、4 个 slot 的 .git pack 各 0.19 GB、.readings）、.cache +0.8 GB；retained 39 个、readings 2564 个（未见条数变）。**没有看到 22 GB 的净删除痕迹**。
- **判断（推算，供决策者核工具日志）**：16:59→17:29 少 22 GB 更像 **slot 的 build/ 被清**（camel-remote 换树时印 "this slot's build belongs to another tree … clearing it and building from scratch"，一槽 build/ 约 6–10 GB；17:00–17:29 多车道换枝/换槽可清 2–3 次 = 12–20 GB）加 **retained/readings 清理扫过** 的可能；两项常驻（retained 21.7/39、readings 17.9/2564）之外 .slots 31.0 是最大的可回收项（build 会话结束即可清）。**属我们链接的**：.slots 31.0、.readings 17.9、retained 21.7、ccache-camel 34.7（40G 上限内）；**非我们的**：其他用户 530 GB、/tmp 44 G、huggingface 15.3、camel-eval 27.6、projects 27.2。谁清/何时清：slot build 由 camel-remote 清（换树时）；retained/readings 的清理扫由工具按保留策略清——两次都在 17:00–17:30 段，请以工具日志为准。
## 2026-12-27T30:35+08:00 已合本地枝清理（杂项，seat-2）；812 旧枝已判（无需再动）
- **已合枝清理**（seat-2，清理铁律 18）：共享仓库本地 `develop` ref 仍停 c2ea9c0c1c（主检出 checkout 在它上面，未动）；已合真相用 **origin/develop=3f4bcd88a4**；在 seat-2 自己的工作树（HEAD=eba0ea50d1，含全部 develop 提交）跑 `branch -d`（无 -D/--force）。已合清单 60 = 被工作树占 13 + 排除 2（tmp-docs-2/6）+ 候选 45；**删 20（最旧 06:58→12:22，20/20 rc=0）**：568-s5-wrap、838-resource-forward-dataflow、853-tidy-closeout、835-array-length-type、857-closure-program-key、834-open-resource-tuples、847-type-position-static-error、649-host-side-values、859-py-cache-root、864-negative-index-constant、844-work-pool-stats、854-loop-stream、794-written-bodies、858-cpp-export-callbacks、860、809-compile-regression、868-index-refusal-messages、863-order-check-counts、842-engine-fix、869-arrangeable-loop。删后已合 40 = 被占 13 + 排除 2 + 剩候选 25（12:50 后新枝，下轮再删 20）。主检出工作树/索引/develop ref 未动（前后 status 0 项）。本地 refs/heads 833→814。
- **812 旧枝**（`lane/C-1216-812-741-graph-references@cdca422f2d`）：24:45 已四问判——不是交付、停在半路（8 单位探针终稿未取），退给 module-cache 线，lane-fmt 882/883 后 rebase 重做；不排批不删枝（`merge-tree` 对现尖有冲突：builder_cache.cpp、module-cache-invalidation.test.mjs）。现尖已到 1c7508457b，待 lane-fmt 882 后重做。
## 2026-12-27T37:20+08:00 开 929：stdlib 参考页列算子声明（排杂项后）
- **D-1227-211⑤**：参考页应当列算子声明、使用者要查得到 → 开 **929（tools）**：`scripts/stdlib-reference.mjs` 现无条件跳过 `func operator` 声明（`==`、`===` 等不列）；让参考页列出算子声明（列法/分组/链接与现页一致），不动声明语义；`--verify-ops` 仍过；点名前后条目数；规则 29/30；guards/AST/doc-links；树净 sha。**排在杂项之后**（低优先，暂不派）。
## 2026-12-27T73:00+08:00 929 交回（stdlib 参考页收算子声明；入队）；lane-loop-delivery 转 920
- **929 交回（lane-loop-delivery，tools 线）**：枝 `lane/C-1216-929-reference-operators`@**`a7e68dd9b8`**（1 笔 7 文件；基 79cf837de4，树净；HEAD tree ab3bdea33e = merge-tree 对 0cced694ae3f，rc=0；现尖比基前 15 笔只有 plans/cards/internal、无 .cml/docs/scripts/ast_hashes）。改动：`scripts/stdlib-reference.mjs` 把 `func operator` 声明读成条目（按 token 命名、例子无导入/实参绑定）；`--verify-ops` 按 URI+计数+纯度/访问把每条原生算子声明对其保留算子组的规则核（206 条）；缺说明的算子名补 docs/示例；17 条标量 `===` 声明补说明+`@example 1 === 1`（仅文档、无语义）；`docs/stdlib-reference.md` 与 `docs/reference/camel-for-ai-stdlib-signatures.md` 由 -Generate 重生成（无手改）；AST 3 行重记。**前后**：页条目（`#### ` 标题）700→898（189 operator decls/197 组，来自 prelude+graph+state，+17 `===` 组），页例子 633→671，signatures 页 700→898 条目。**读数** run `20261227_223304_55588_kw1o`（tier all、17 条）：14 pass / 3 fail；`--verify-ops` exit 0——"the declarations agree with the 871 registered operator overloads"、"the signature of 273 built-in operator overload(s) is the declaration itself"、新行 "the 206 operator declaration(s) answer a registered rule of their reserved operator group…"、page "0 problem(s) in all"、`guard-count: stdlib-reference 0`；self-test "passed (15 checks)"；reference_is_generated up to date；audit 43 entries（639 names/1224 entries、noDoc 20、noExample 29、fragments 68 不变 0 新债）；signatures/result/parameter/purity 全过。3 红全旧：docs_complete 64/17（base 760 例时同 64/17、新增 9 例 0 新问题行）、migrations_stay_migrated 6、declaration_load_failure_is_an_error 同 stderr/path。无 plan/test 改动。设计：算子声明不进 verify-ops 的按模块描述/例子环（非可导入名），由 --verify-docs 逐名查。检查：ast-hashes 6472 文件 0 stale；doc-links 1222/1222、60 docs 无断；camel-for-ai pass；guards 0；traces 1 commit 0。**规则 29 无、规则 30 无退路。接收，转 seat-1 入队（merge-batch 判编否）。** 926 枝未动；`gct/builder.cpp→builder_expr.cpp` 一条归 887/邻卡。
- **lane-loop-delivery 转 920（defects）**：新枝 `lane/C-1216-920-mirror-direction` 从当时尖起、bind dev/920/defects；do「镜像方向仍拒：`let a: int[] = loop for n in stream([1,2,3]) do n+1` 与 `loop i=0 while i<3 do i+1` 四后端 exit 1，报 `int.. pure` 非 `int[]`；按 repetition.cn.md:100 应得 [2,3,4] 与 [1,2,3]。」done「两例四后端点名输出绿（[2,3,4] / [1,2,3]），或给出规格依据指明不该如此；新用例+AST golden；-Changed NEW 0；规则29/30、guards/AST/traces、树净 sha。」先读规格与现状、报定位/计划再改。
## 2026-12-27T98:00+08:00 867 交回（parsecheck 重记时查 format 往返；快车道）；723 派 lane-p6-audit
- **867 交回（lane-p6-audit）→ seat-1 快车道**：枝 `lane/C-1216-867-parsecheck-format`@**`7c7953288c09e8805cbb4e7ef9fe0a8f1b6b2682`**（1 笔 +195/−58 仅 `test/tools/parsecheck/check.py`；基 4913a2f6a3；树 127ace20ae47；树净；对当尖 dbdc60a580 merge-tree 干净 cf9642272ef6；原 0373da3cc1 换底后树内容同）。**门集合**：`snapshot(update=True)` 在 drop_guard 后 `touched_files(was, merged, canonical, probe_names)` = record 顺序里 `merged.get(path) != was.get(path)` 的行所指文件、排除 probes；窄/整批同一算法；删除行/未动行不查；无变动行不过门（打印 `snapshot: no recorded line is added or changed; no format check is asked` 后照写）。**判定**：`format_roundtrip_verdict` 读 FMTCHECK 摘要须含 `files, changed, unstable, dropped, duplicated, unplaced` 六项（缺任一拒并列缺项）、`files == len(files)`、五项全 0、exit 0；任一不满足拒写；五项非 0 逐项点名（取对应 CHANGED/UNSTABLE/DROPPED/DUPLICATED/UNPLACED 行，去重保序；非 0 无线点名写 `no <MARKER> line named the file`）；五项全 0 但 exit 非 0 从 BROKEN 行点名。**自测**：`--self-test` 本地+host OK（16 块：原 drop_guard 4 例、坏 AST 拒+点名、clean 照写、五项各非 0 拒+点名+计数、touched_files 选择、缺字段/exit 非 0/BROKEN 点名/计数非 0 无线点名各拒）。**host 实测**（`/tmp/c867-tree` 副本；golden 暂删两行测后还原；真实检出未动）：旧 install `.slots/build-1/out/sanitize-thread`（12-26 21:43，post-820/pre-802）窄重记与整批重记均 rc=1、FMTCHECK changed=2、点名 `test/cases/compile/generic_function_values/{jit.cml,when_at_application.cml}`、golden 未动；现 install（retained 22:27:15）窄重记 rc=0 写回 6472 行、sha 还原；`--only 'test/cases/parse/*'` 无变动行 rc=0 打印不过门句。**读数**（tip 7c7953288c / tree 127ace20ae47，binary built 23:33:45 sha256 3495206000ca）：parse 前台 plan `-Tier all -Build release -Backends all -Jobs 8` run `20261227_232828_55332_hw2q` 12/12 PASS reds 0（ast_snapshot、ast_snapshot_drop_guard、format_keeps_ast、fuzz_lossless_tree 全 PASS）；-Changed base 4913a2f6a3 run `20261227_233448_6148_w98s` 2/2 PASS、**NEW 0 vs 366**；traces 1 commit/1 read/0 with traces、moved 9119/9119 0、doc-links 60、guards 0、AST-changed 0/0 stale、plan-fields 638 files/9119 entries findings 0 delta 0；规则 29 无（0 plan/条目改动）；规则 30 不适用（src 0）。**已转 seat-1 快车道（merge-batch 判 no compile）；到前对当尖重核 merge-tree；落点报我。**
- **723 派 lane-p6-audit（tools）**：新枝 `lane/C-1216-723-tsan-build-isolation` 从当时尖起、bind dev/723/tools；do「TSan 构建把主检出 build/test-modules/*.cmo 写成带 TSan 符号，随后 release 跑出 4 条假红（impl_body_effect）：按构建种类分目录，或构建种类变了他就重编，二选一；别靠人记得重置。」done「换构建种类不再污染 test-modules（TSan→release 直跑 0 假红）；自测/读数；guards/AST/traces；规则 29/30。」先读构建种类怎么选、test-modules 路径从哪来给一句计划；改法选小的、不引入人工重置；若改构建机运行链路（camel-remote.ps1、internal/tools/host* 等）推前经 camel-remote 真跑一次不带计划最小运行；本卡不挡发布，先本地改+自测，host 读数等 940 落+探针定（D-231）再排，交回后等发布尖钉住再入队（D-228）。
## 2026-12-27T105:00+08:00 723 换底交回（fb21d8148e）→ 快车道等间隙；改 camel-remote.ps1 需合并树无计划最小运行；867 同线等间隙
- **723 交回（lane-p6-audit）**：枝 `lane/C-1216-723-tsan-build-isolation`@**`fb21d8148e`**（旧尖 b0970ae2b9 → 新基 a4f191ecd2；`range-diff` 1:1 原样重放）；树净；2 文件 `internal/tools/camel-remote.ps1` + `camel-remote-retained-install.test.ps1`，+40/−16。改：`restore_build_products()`——`-NoBuild` 安装搜索找到的安装带 `buildtree` 时其保留产物一律换入（rm 再 cp，与 `plan_from_kept` 同形），不再「已有不动」；无 buildtree 树原样（旧构建种类的 `build/test-modules` `.cmo` 不再残留→4 条 impl_body 假红）。自测：retained-install 32/0、run-script 33/0（含 bash -n）、args 181/0、run 80/0、install-lock 13/0、restore-tree 35/35。traces exit 0（1 commit 0 trace）、moved 0、doc-links 60/0、guards 0、plan-fields delta +0。规则 29：无计划/用例改动，仅自检新增两 check 期望（PRODUCTS_REPLACED、PRODUCTS_LEFT_WITHOUT_BUILDTREE）；规则 30 n/a。merge-tree 对 a4f191ecd2 = f888a2b8a9（rc 0）。**待合并位：本枝动 camel-remote.ps1，请在合并树用 camel-remote 无计划最小运行一次**。**快车道**（internal/tools 无 src/plan）；host 读数（TSan→release -NoBuild 直跑 impl_body 0 假红）等发布尖钉后。**lane-p6-audit 下一张：929（stdlib-reference 列算子声明）**，新枝 `lane/C-1216-929-stdlib-reference-ops` 从当尖起、bind 929/tools。
## 2026-12-28T00:36+08:00 关卡 C-1216-723（2c0bd37967）：落 e8b9921f14（merge，p1 88504e3df69f + p2 b985f9c5b8d9；fb21d8148e is-ancestor rc=0；2 文件 +40/−16；builds 0）；合并树无计划 camel-remote 最小运行 REMOTE_EXIT=0（run 20261228_003346_45996_ez8p；restored build/camel-module-links-* 等 9 条新行为生效、RUN_EXIT=0、TREE_STATE=clean）。

## 2026-12-28T00:45+08:00 723 落 e8b9921f14 + 最小运行绿；关 723
- **723（lane-p6-audit）落**：`e8b9921f14a797345b5c968f8b654db222914e40`（00:28:11，EXIT=0；p1 88504e3df69f + p2 b985f9c5b8d9；fb21d8148e is-ancestor rc=0；diff 2 文件 +40/−16；builds 0；total 189.4 s；moved 0；traces 3（1 read）；快车道 no-build，internal/tools 非 build 输入）。**合并树无计划 camel-remote 最小运行**（`-NoBuild -RunCamel 'inspect --facts'`，无 -Plan，release）：REMOTE_EXIT=0，run `20261228_003346_45996_ez8p`（transfer 19.3 s、build 4.4 s、total 24 s；load 29.24）；tool version e8b9921f14a7；**723 新行为生效**：`restored build/camel-module-links-{Debug,Release,RelWithDebInfo}.txt / camel-module-outputs-* / camel-staticcheck.map / compile_commands.json / test-modules from the build that made this install`（9 条无条件覆盖）；RUN_EXIT=0；TREE_STATE=clean。**关 723**（按落点）。
## 2026-12-28T01:22+08:00 关卡 C-1216-867（5b24e331a9）：落 5b24e331a9b（批 d667eab4e41）：parsecheck 重记快照（窄/整批）对新增与变动行跑 format 往返，changed/unstable/dropped/duplicated/unplaced 任一非 0 拒写并点名；自测（坏文件拒、好文件照写、旧格式器上 820a3f09a3 两例被拒）；快慢层条目未改；规则 29/30；guards/AST/traces；树净。

## 2026-12-28T01:22+08:00 关卡 C-1216-929（d2cddf83d6）：落 d2cddf83d63（批 d667eab4e41）：参考页列算子声明（scripts/stdlib-reference.mjs 不再跳过 func operator 声明）；--verify-ops 过；规则 29/30；guards/AST/doc-links；树净。

## 2026-12-28T09:46+08:00 D-1228-154（tools）：单摘 c2efd6e345（槽同步按内容比对）→ 快车道；新开 C-1216-1054
- 决策者：整树重编是 camel-remote 缺陷（同步前清空槽源码 → 每个文件新时间 → 1085 目标全编；同车道第二次也全编）。已修于 fsh-dev `c2efd6e345`（只动 internal/tools 三个文件，32 项自测过）：按内容比对、相同文件留原处、build/ 不删、只编有变化的；晋级（-Kind promote）仍从零编。**要求当轮单摘到 integration 尖的枝、走快车道先合**；合后报 2–3 次编译实数（"slot tree: N of M file(s) differ"、编了几个目标、BUILD_SECONDS）；见“未定义符号”而源码里有立即报。另：readings 21.2 GB 超帽 1.2 GB 属正常，不处理。
- 核实：`git diff c2efd6e345^ origin/integration -- 三个文件` 为空（三文件自其父未变，cherry-pick 应无冲突）；`buildTouch` 判三文件 **无构建输入** → 快车道可收（按规则 10 改 camel-remote 的仍先跑一次不带计划的最小运行）；`test/cases/modules/tiles/transformer_training_step.py` 是 build-input（1038 要和编译批一起走，seat-2 实测）。
- 派：merge-seat-2 在 `lane/C-1216-1054-camel-remote-slot-diff`（自 integration 尖）cherry-pick c2efd6e345、跑两份自测、快车道合（含最小运行）；开卡 C-1216-1054 于 tools 线。

## 2026-12-28T09:58+08:00 D-1228-154 快车道落 `7a7c1171c48f`（camel-remote 槽同步按内容比对）；1048 ref 落 `2a64ce1f8820`；1038 裁随 1052 批
- **D-1228-154（tools，C-1216-1054）已落**：枝 `lane/C-1216-1054-camel-remote-slot-diff@0fef124768`（自尖 `bc0bb81473f1` 起，1 笔 = cherry-pick fsh-dev `c2efd6e345`；只 3 文件 `internal/tools/camel-remote.ps1`、`camel-remote-slot-sync.test.ps1`、`camel-remote-restore-tree.test.ps1`，65+/41−；树净）。自测 68 项：slot-sync 33 checks/0 failed、restore-tree 35/35 hold（决策者说 32 项，实跑 68 项）。规则 10 最小运行：`-Build release -Kind merge -RunCamel test/cases/modules/graph_pass/typed_target.cml` → exit 0（stdout/stderr 0 字节），run `20261228_165014_38680_foz5`，总 40 s。快车道落点 **`7a7c1171c48f`**（父 `bc0bb81473f1`+`0fef124768`；3 files 65+/41−；`no compile`；`moved-entries 9091→9091`；无被拒）；16:52:49。**效果**：槽同步按内容比对、build/ 不删、只编有变化的（晋级 -Kind promote 仍从零编）；构建日志多 `[camel-remote] slot tree: N of M file(s) differ`。**生效条件**：车道跑的是自己树里的 `internal/tools/camel-remote.ps1`（日志 `tool version:` = 其 HEAD），所以已通知 14 条车道下次构建/读数前换底到 ≥`7a7c1171c48f`；在跑的趟不停。**待报**：合后 2–3 次主编译实数（slot tree N of M differ / 目标数 / BUILD_SECONDS），若“未定义符号”而源码有立即报决策者。
- **1048 ref 已落**：`2a64ce1f8820`（fast-lane；父 `e2a0d57a90`+`62c88e53af2f`；2 files 215+/818−，净 −603；`62c88e53af2f` is-ancestor ✓；`no compile`；无被拒）。卡 1048 继续（第三份 nn 进行中）。
- **1038 裁定**：seat-2 实测 `buildTouch(['test/cases/modules/tiles/transformer_training_step.py'])` → build-input（test/cases 下 native 测源根）→ **不能走快车道**；**随 T 之后那趟编译批（与 1052 同批）**，不单起编译批（不抢 host 与 T）。枝 `38e5b40c1f` 保留；对现尖 `bc0bb81473f1` merge-tree rc=0（1 文件 +7/−1）。
- **1052**：枝 `lane/C-1216-1052-docs-030-switch@3b9383863b`（=fsh-dev 尖，基 449274c7a2，2988 文件 +9232/−52406，对 `bc0bb81473` merge-tree rc=0），lane-exec-unify 还在重录/重生成，未交回。
- **1047 中途读数（lane-frontend-typing）**：impl SIGSEGV 真链 `walkExec→…→nativeUriOf→Builder::implTagOf→tagNamed→resolveTagUse(*module_)` 检查期 `module_` 空；改法 `nativeUriOf(owner)` 在候选源里 `resolveTagUse(*owner, owner->context()->programExports(), use.name)` 取 `nativeOperatorUri`，`implTagOf` 离开检查路径、不 try/catch；小 plan impl 74/74 全过；rebase 到 `bc0bb81473` 后枝尖 `2e04c34ce0`（10 files +115/−82，**src/compile 净 +33**）；-Changed fast 在跑。**净 +33 已接受**（规则 30 不看行数；要求交回写清一处/旧路真没了/快照比，不为行数压注释）。
- **批 T（seat-1）**：16:27:25 起于 `81fd554217d6`，16:46 在 [452/1087]，仍在编；尖现 `7a7c1171c48f`（基已动，T 推前自重合并）。

## 2026-12-28T17:17+08:00 关卡 C-1216-1054（7a7c1171c4）：快车道落 7a7c1171c48f；自测 68 项过、最小运行 exit 0；10 趟新脚本编译 113–887 目标/32–441 s（旧 1087/2011.5）、exit 0、无未定义符号。

## 2026-12-28T10:18+08:00 D-1228-154 收尾：新脚本 10 趟编译实数（113–887 目标/32–441 s，全 exit 0，无未定义符号）；关 C-1216-1054
- **决策者问的 2–3 个实数（已回通道）**：16:55–17:14 共 10 趟带 `slot tree:` 行的编译，全部 `BUILD_EXIT=0`、0 个 undefined symbol/error；`slot tree: N of M differ` 后目标数 **113–887**（旧脚本整树 1085–1087）；BUILD_SECONDS **32–441 s**（批 T 旧脚本 1087 目标 2011.5 s）。逐条：165524 255/11734→113/32.3 s（1037）；165550 423/11884→195/441.7 s（1047，槽原属别树）；165737 159/11596→789/62.7 s（1030）；165741 13053/24528→121/214.4 s（1013）；170212 4434/15736→857/47.0 s（1049）；170305 858/12274→849/48.8 s（1048）；170414 30372/41772→854/184.1 s（1044）；170516 4091/15522→481（在编）；170532 2184/13663→119/62.4 s（1014）；170721 172/11462→856/49.2 s（949）；171029 1730/13497→887（在编）。每趟都有一次 `configured for another tree; configuring again`（槽前属别树）。
- **关 C-1216-1054**（tools）：快车道落 `7a7c1171c48f`（父 bc0bb81473f1+0fef124768，3 文件 65+/41−）；自测 68 项（slot-sync 33/0、restore-tree 35/35）；规则 10 最小运行 exit 0；`no compile`；10 趟实数如上。（决策者通报的“32 项自测”实为 68 项。）
- **提醒处理**：落地卡 1018/1033/1005 已关（S 批）；`lane/C-1216-808-static-function-constant`、`lane/C-1216-825-moving-with-callee` 的卡已关、内容已随 959/990 进集成分支、无树占用 → 删枝（was e99f95b46a / d8ec0ec76d）；`lane/C-1216-883-template-units-readback` 保留（卡 883 开着、等 970 余步，prl-each 1017 交回后接）。fsh-dev 5 笔 = 1052 文档切换枝（现 `fdb252b334aa`，换底到 2a65ac861f；1052+1038 为下一趟编译批），不整枝合。
- **网络**：17:08–17:17 github ssh 间歇 `Connection closed by UNKNOWN port 65535`（https 也 TLS 失败），docs 推多次 FETCH FAILED；seat-1 17:10 的关卡记录 `b4656bb57a` 已推成；docs 枝已 rebase 到 `b4656bb57a`（解 defects/cards.toml 冲突：取我方关 1018/1033）后重推。

## 2026-12-28T10:24+08:00 D-1228-155（tools）：槽同步不再带 test/results（fsh-dev `6289f82cb0`，2 文件 +9/−3）→ 单摘快车道；新开 C-1216-1055
- 决策者：1044 树 41772 文件（仓库本体 ~1.2 万），多出的应是检出里历次运行留下的 test/results；每次编译都打包/复制/比对它们。已修 fsh-dev `6289f82cb0`（`internal/tools/camel-remote.ps1` 8 行、`camel-remote-slot-sync.test.ps1` 4 行，+9/−3，自测全过）：不再带 test/results。**照 1054 的办法单摘走快车道**（不急、顺路）；合后回一行：1044 或 1013 树下一趟编译的 `slot tree: N of M`。GitHub：照旧只重试；SSH 连不上时只推 integration 可用 12-27 定的 https 备用路。
- 核实：`git diff 6289f82cb0^ origin/integration -- 两文件` 为空 → cherry-pick 应干净；`buildTouch` 两文件无构建输入 → 快车道可收（改 camel-remote 仍先做一次不带计划的最小运行）。
- 派：merge-seat-2 起 `lane/C-1216-1055-camel-remote-slot-skip-results`（自届时尖）cherry-pick、跑自测、最小运行、快车道合；开卡 C-1216-1055（tools）。

## 2026-12-28T10:36+08:00 D-1228-155 落 `dd3719e7629b`（槽同步不带 test/results）；1048 nn 落 `d553748c760e`；949 换底重取；1014 新红判别中；1044 补充；1028 冲突中间态白编
- **D-1228-155（tools，C-1216-1055）落 `dd3719e7629b`**（17:33:00，seat-2，快车道 no compile）：枝 `lane/C-1216-1055-camel-remote-slot-skip-results@3aee83a430`（父 d553748c760e），cherry-pick `6289f82cb0` 干净，2 文件 +9/−3（`internal/tools/camel-remote.ps1` 8 行、`camel-remote-slot-sync.test.ps1` 4 行）；自测 `34 checks, 0 failed`（原 33，+1）；规则 10 最小运行 exit 0（run 20261228_172739_69792_uk7a，build 8.5 s，总 48 s）；父=[df896fcf47bd, 3aee83a430]；`is-ancestor` True；vs 父1 2 files 9+/3−；`moved-entries 9104→9104`；无被拒；merge-batch 自己在合并树上跑了全部 camel-remote 自测（全 exit 0）。**待回一行**：17:33 后 1044/1013 树下一趟编译的 `slot tree: N of M`（旧：17:12 的 1013=13058 of 24546、1043=53401 of 64813；修后应少 test/results）。
- **1048 nn 落 `d553748c760e`**（17:25:40，seat-2 快车道；父 20b3df55ecb7+125c3d0ee4；2 文件 273+/531−：`A test/cases/modules/nn/verify/nn.mjs`、`M test/plans/feat/modules/nn.plan.toml`；no compile；无被拒；中途被 stale-tool 拒一次：seat 在 7a7c1171c4 与尖 20b3df55 有 2 个 tool 文件不同，checkout 到尖后重跑即成）。**tiles 原枝**：`lane/C-1216-1048-onnx-scripts` 现 `1262b98793`（基 nn 落点，ahead 1，只 tiles 一笔：2 文件 +382/−503）；实测 `test/cases/modules/tiles/verify/tiles.mjs` 是 build-input（`test/cases/modules/tiles` native 测源根）→ **tiles 属编译批**（1052+1038+tiles），读数 lane 换底后补。
- **949（refcount-default）步骤交回 → 换底重取**：`lane/C-1216-949-uncovered-zero@de6ccf566f`（只 `src/stdlib/std/exec/slot_rows.cpp` +173/−34）；sweep cases=5798 graphs=178152 checked=178009 passed=178009 failed=0 uncovered=186→143（loop-nested 62 清：43 checked、19 改归）；-Changed 1406/1387/0/19（对 373 表）；但基 `47917deb46` 离尖 297 笔、test/plans 34 文件已变、判词还是 373 而最新是 376 → 令 rebase 到届时尖、重跑 sweep + -Changed 对 376 表；`graphs −4` 归属缺口照记卡、不改工具；**卡 949 保持开着**（余 uncovered 族续做）。
- **1014 刀3 终检**：`-Changed`（底 5451243e26，尖 eb3c1316cc，run 20261228_170511_51376_s0se）4806/4785/9/12；8 旧 + **NEW 1 `compile.array_shape :: range_subscript_value`**（prelude.cml:1958:48 `No matching function found for argument types: <> (int[?, ?], int, int?, int?, int)`，`operator []<int>` 里 slice 组 3 条规则不接）；判别：纯底 5451243e26 跑 array_shape——底红则归 S 批/1005（376 测树 759f 早于 1005 16:02；1047 在同含 1005 的 7a7c1171c4 上 4806 总/8 红全在 376 表、无 array_shape → 线索指 1014 自己的 resolver 改动），底绿则自己的、回退/收窄。lane 自判中（18:20 前交回）。
- **1044 补充**：对 545124 整趟 4815/4795、fail 8、NEW 2（binary_roundtrip、tiles returned_closure_captures）归 C-1216-1049；已换底 b4656bb57a → `fd8a23321b` 等槽做最终 -Changed/ast-hashes/traces。
- **1028 白编**：17:05 fn-values 树编译 BUILD_EXIT=1/949.2 s（`commit_checks.cpp:137 no member named 'tableForGraph' in Program`）是 72 项未提交含 UU 冲突（builder_cache.cpp、graph_encode.cpp）的中间态快照，非槽/工具；已提醒 lane：树净再起编。
- **1028/1047/1030/974/1010 在候**；**1052 未交回**（lane-exec-unify 在做 host -Generate → 重录 ast → 四处+smoke；`test/plans/feat/compile/check_command.plan.toml` 已加 `run.library_without_main`）。

## 2026-12-28T18:12+08:00 关卡 C-1216-1055（dd3719e762）：快车道落 dd3719e7629b（2 文件 +9/−3）；自测 34/0；规则 10 最小运行 exit 0；1055 后 1013 树编译 slot tree: 41 of 11515（旧 24546）。

## 2026-12-28T11:20+08:00 D-1228-155 收尾：1013 树 1055 后第一行 `slot tree: 41 of 11515`（旧 24546）；关 C-1216-1055
- **D-1228-155 要的那一行**（18:12:09）：1013 树（debug-assertions，`lane/C-1216-1013-choice-records`，run `20261228_174106_69016_fhsr`，.out `20261228-174126-2568624`，18:11:25 拿 slot1、等了 1792 s）：**`slot tree: 41 of 11515 file(s) differ from what the slot held`** → M=11515（1055 前该树是 24546；17:43 的 1044 树 42039 是 1055 前旧跑）。新脚本；build 阶段中。
- **关 C-1216-1055**（tools）：快车道落 `dd3719e7629b`（2 文件 +9/−3、父 df896fcf47bd+3aee83a430）；自测 34/0；规则 10 最小运行 exit 0；1055 后 1013 树 slot tree 如上。
- **1047 第 1 步交回**（lane-frontend-typing）：`214299afba`（底 b4656bb57a，10 文件 +115/−83、src/compile 净 +32），4816→4806/4786/8/12、re-run 7/7、NEW 0 vs 376；规则 30：`#impl` 核 URI 移到候选源 `OverloadCandidates::nativeUriOf`、candidateCount 清零、selectedImplBody/kernelOfGroup/noMatchUnanswered 删、builder implTagOf/tagValueOf 只剩构建期；对 16b86dd568 merge-tree 干净 4bf06dff26；入 1052 之后那批；下一步 3 参数绑定用新枝。

## 2026-12-28T11:28+08:00 1055 生效对照（M 列）：debug-assertions 24546→11515
- merge-seat-2 只读汇总（`.remote-runs` 现 20 个 .out 里有 slot tree 的 8 趟）：调试信息树 1013 新脚本 `41 of 11515`、旧脚本（17:12 run 171258-640815）`13058 of 24546` → **M 掉 13031 ≈ test/results 文件数**；tree-debug-info 11511、slot-scan-close 12905、晋级 tree 11512、call-record 12295（旧 12274 基本没变，那树 results 本来就小）、prl-584b 11749、fn-values-r2 11902、wait-fallback 42039（17:15 起跑早于 1055 落地 17:25:40，预期）。1013 编中（configured for another tree → configuring again）。

## 2026-12-28T11:34+08:00 D-1228-158：abf89742dc 摘出快车道（卡 1057），编完即还 build 槽
- 决策者已修（fsh-dev `abf89742dc`，父 06b55b6019；2 文件：internal/tools/camel-remote.ps1 +28/−16 与它的自测 +16/−2）：`sourcesOnly` 换成 `buildTree` 标记——只有 clang-syntax、node-kind-switch、layer-symbols、autodiff-parity、nojit-compile 五项仍"buildTree"占槽；ast-hashes、process-traces、plan-debt、plan-fields、check-doc-links、gate-static 等只读源码或已留存安装的检查不再占槽（编完即 `build slot returned`；日志原行为 slot1 编 8 分钟、占 30 分钟）。自测全过。
- **照 1054/1055 的办法**：开卡 **C-1216-1057**（tools），派 merge-seat-2 从 fsh-dev 单摘该笔走快车道当轮合（两文件不编整树 → 自测+最小运行，推前）；合完通知各车道下次跑前换底、在跑的不动；随后回两行：带 -Check ast-hashes,process-traces 的运行的 `build slot returned` 行 + 两项检查结果（照常）+ 当时 build 队列长度；有检查报读不到东西立刻点名。
- （只读快照 18:16）build 槽 0 晋级 tree-debug-info、1 free-recorded/1043 的 AST 记录步刚拿槽、2 call-record/1048 plan、3 slot-scan-close/949 check-plan-slots；1013 的 run BUILD_EXIT=0、BUILD_SECONDS=187.0、BUILD_UPTODATE=1、`slot tree: 41 of 11515`，但这次没定读数（无 summary.json）且其 host 树 HEAD 24b43d3e1a 带 2 个未提交文件（builder_diagnostics.cpp +43、builder_resources.cpp +44，lane 自己的 dirty）；load 149。

## 2026-12-28T11:47+08:00 1057 落 `d3eeecd952`（槽回退修，快车道）；最小运行没编故无 build slot returned，等真编译那行；各车道已广播换底
- **落点** `d3eeecd952d7e5c3ed8d6d2ffba0de40d968632c`（18:29:36，父 a9c5afa607+8920239866d4；merge-batch `no compile`、单枝、一条推、ls-remote 回读一致；2 文件 internal/tools +28/−16；19 个自测全 exit 0、retained-install 34 checks 0 failed，PASS 原文含 only a check that reads the build tree keeps the slot / every check that needs the build tree is marked so / the checks a lane hands back with give the slot back；guards 0/0；moved-entries 9104=9104）。
- **规则 10 最小运行**（合并树 8920239866、不带计划、-Check ast-hashes,process-traces）：exit 0（82 s）；checks 3 run, 0 failed, 1 report-only red——ast-hashes exit 0、check-doc-links exit 0、process-traces exit 1（report-only 既有 1575 条、非缺输入）；**命中保留安装没编没取槽**（nothing is compiled，BUILD_SECONDS=0.0）→ 无 `build slot returned` 行；还槽条件由自测覆盖。**推时 build 队列**：起批前 4（prl-each、debug-assertions(1013)、tidy-775、2109382），推完 4（tidy-775、2109382、prl-each、call-record）；四槽全占：0 tree-debug-info(晋级)、1 debug-assertions(1013)、2 fn-values(1028)、3 jvp-split-forward-rules(1052)。
- **换底广播**：全 14 条车道收到"fetch 换底到含 d3ee 的尖，在跑的不动；下一趟真编译且 -Check 含 ast-hashes,process-traces 报 `build slot returned` 行原文+两项结果+当时 build 队列长度"；**1047 第 4 步**已换底起枝 `lane/C-1216-1047-user-overload-2@978b87af01`（@d3ee；overload_resolver fitCandidate 去 decorated 早退、builder_call graph_vec 分支读记录，builder_call −61、resolver ±1；正跑真编译+10 plan、-Check ast-hashes,process-traces）；**1034** 枝 `lane/C-1216-1034-resnetbn-model` 已起（18:29 起 -Check ast-hashes exit 0）；**1028** run3 18:06 起、18:26 拿槽在建；**1052** 的 -Generate run（jvp-split-forward-rules，18:03 起、18:28 拿槽）在建。

## 2026-12-28T11:44+08:00 1034 交回（生成器修，model-generators 转绿）；1051 派 lane-rule-engine-b
- **1034 交回**（lane-rule-engine-b）：`lane/C-1216-1034-resnetbn-model@6e5587d3c0`，基 `2ed96367a2`，1 笔，1 文件 `benchmarks/resnetbn/tools/gen_model_cml.py` +91/−27，树净，对 2ed96367a2 merge-tree rc=0；`src/compile` 0 行。根因：不是 model.cml 该重生成，是生成器停在旧口径（main() => int、return if、conv2d(...)、打包字段）；改生成器 6 处，`--check` → `model.cml is what this generator produces (472 lines)` exit 0，model.cml 字节未变。读数：`-Check model-generators,ast-hashes,plan-fields,check-doc-links` 4 run 0 failed（21 s），model-generators 由 exit 1 转 exit 0；`-Plan frontend.plan.toml -Tier fast` 8/8（换底前尖 70022b1135）；guards 0/0/0/0；traces 1 commit 0；规则 29 无改期望；规则 30 生成器仍唯一产出者。`-Changed` exit 2（生成器在 rule-less allowlist、model.cml 未变 → 选不出计划，按工具口径不是读数）；未加 selection 规则（plan-selection.json/coverage 属元层，已转决策者）。枝交 seat-2 试快车道（no compile 当轮合；判要编译则进 1052 批）。
- **C-1216-1051 派 lane-rule-engine-b**（defects；绑 dev/枝 `lane/C-1216-1051-fvm-indirect-entrypc`/卡 1051/工作树 count-mode）：fvm IndirectSite 缓存（callee graph、closure program）的 entryPc；读卡全文。
- **abf 内容核**：`git diff abf89742dc origin/integration -- internal/tools/camel-remote.ps1 internal/tools/camel-remote-retained-install.test.ps1` 空 → 与 integration 逐字相同（1057 的 cherry-pick）；fsh-dev 与 integration 差 2995 文件 = 0.3.0 文档切换 = 1052 枝。

## 2026-12-28T12:04+08:00 1057 验证齐（真编译 run 有 build slot returned + ast-hashes exit 0 + process-traces report-only）；1047 第 4 步 22 红不过；1039 起
- **D-1228-158 验证运行**：run `20261228_183444_63504_iozi`，lane=fn-values-r2、branch lane/C-1216-1047-user-overload-2、tip `978b87af01`（基 d3ee），`-Plan <10 plans> -Check ast-hashes,process-traces`；build-slot-wait 713 s；slot tree 15/11511；BUILD_SECONDS=234.8、BUILD_EXIT=0；`build slot returned: the plan reads /home/zjwei/retained/fn-values-r2-3186336508/latest from /home/zjwei/camel-work/fn-values-r2`（先还槽再跑 plan）；ast-hashes exit 0（6567 checked 0 stale）、process-traces exit 1 但 `findings=1570 mode=report`（report-only 不决定，1570 in comments 0 in commit messages）、check-doc-links exit 0；无检查缺输入。当时 build 队列：起跑时在排 5 趟（tidy-775/1014、1013、wait-fallback/1053、prl-each/1017、call-record，加本趟 6），四槽全占（tree-debug-info 晋级、fn-values/1028、jvp-split/1052、debug-assertions）；18:33:05 推 1057 时队列 4（tidy-775、2109382、prl-each、call-record）、四槽全占；本趟 18:47:02 拿槽。两行已发决策者。
- **1047 第 4 步读数**：同 run，10 plan 261 项 `pass 239 fail 22`：`ambiguous_literal`、`ambiguous_composite`、`exact_over_entering`、`context.composite_holes_positions.nvm/fvm/jit/prl`、`when.with_name`、`partial_application.values.nvm/fvm/jit/prl`、`when_overloads.ambiguous_call` 等 → 按 D-159 判据不过、不改期望；已让车道列全 22 红、归因（fitCandidate 去 decorated 早退 / graph_vec 分支读记录选图）、收窄或回退成最小绿子步。
- **1039 起**（lane-reds-448）：枝 `lane/C-1216-1039-vjp-parity-stream@739d7245c3`；`vjp-parity.mjs --strict` 复现 `engine-only stream: std:op/stream builtin_rules.cpp setRule:792, no rule files the key`；查 682 后批次哪笔加了注册、按卡修一处。

## 2026-12-28T12:30+08:00 gate-static 底带 5 子检查（974 的 -Check all 查出）→ 开 C-1216-1060（tools）；按 D-1227-24 report-only 不挡批
- 974（lane-graph-fuse，枝 bc86640a2e，底 d3ee）的 `-Check all` 28 项：2 failed（deciding）= model-generators（1034 已修）、gate-static；5 report-only red（process-traces 1570 旧账；node-kind-switch exit 124 超时 = 读数没回来；diagnostic-ownership 48+1 底行；layer-symbols exit 2 = -NoBuild 无 build 树；operator-uses 75/1201 底数据）。全部逐条指底文件，不在其 36 文件里。
- **gate-static** `[gate] static 8/13`，5 失败子检查（974 逐条本地核）：① document links：11 条断链全在 internal/work history（core-brch-regions、core-no-publish、core-node-kinds、lines/function-value、lines/release、perf、prl-parallel、tools）；② citations：docs/test-plans.md:600 引 src/kernel/core/mm/gen.cpp:123，b0d503da19a（旧底）；③ document snippets：2a65/6669 的 docs 提交改过页内 Camel 围栏；④ stdlib declarations：迁移检查，输入全不在 974 diff；⑤ std includes：src/stdlib/transforms/transpose/members/call_func.cpp:639 用 std::sort 缺 <algorithm>、each.cpp:271 用 std::function 缺 <functional>，b5f869c500（2a65 T 批）引入。
- **处置**：按 D-1227-24 gate-static report-only 不挡批；开短卡 **C-1216-1060**（tools）：先修 2a65 两处新账（std includes 2 行 + snippets），三处旧账逐条归因。口径不一致（974 的 -Check all 把它记 deciding；D-1227-24 写 reportOnly 不在 guards 清单）已报决策者裁。974 只按 -Changed 无新红交回、不再为 gate-static 跑。

## 2026-12-28T12:50+08:00 1060（gate-static 修底）：协调者先修 11 条断链；其余派车道
- 按 D-1228-161：gate-static 是发版前必须全绿的一组检查；车道与合并批只看比底多了哪几项，底红不挡、report-only 记账；不改工具、不加关卡。**1060 一次做完、排 A、B 两批之后**。
- 断链 11 条（docs 分支直接修，已过 `check-doc-links --all`）：`worklist-from-backlog.md` 链接 7 处去链接留文字（core-brch-regions:67、core-no-publish:71、core-node-kinds:52、perf:453、prl-parallel:707、tools:1079/1085）；function-value 283 的 `passes[0](10)=11`/`passes[1](10)=9`、function-value 289 与 release 476 的 `passes[1](main)` 加反引号（方括号圆括号连写被当成链接；function-value 284 原文已带反引号，未动）。
- 未做（等/派）：`docs/test-plans.md:600` 行号引用改 `文件#符号`——等 1052 文档切换落后改，免得冲突；文档代码块（snippets）等 1052 落后在新文档上重读、旧页红不修；`scripts/check-std-includes.mjs --fix` 补两处缺头文件（`src/stdlib/transforms/transpose/members/call_func.cpp` `<algorithm>`、`each.cpp` `<functional>`）与 stdlib declarations 逐条归因（漏迁就迁、规则过时带例子报决策者）——派车道（tools 线 1060），src 改动走 C 批。

## 2026-12-28T19:30+08:00 关卡 C-1216-1057（d3eeecd952）：摘 fsh-dev abf 快车道落 d3eeecd952；工具自测过；验证 run 20261228_183444_63504_iozi 有 build slot returned 行（ast-hashes exit 0、process-traces report-only）；1048 ad 快车道 33cd2f6f0a 带同脚本。

## 2026-12-28T13:35+08:00 关 1057（快车道落 d3ee）；宿主 ssh 间歇断致 A 批两趟 EXIT=2；1039 豁免一行入快车道；1060 分工
- **C-1216-1057 关**（commit d3eeecd952，在尖）：摘 fsh-dev abf89742dc 快车道；工具自测过；D-158 验证 run 20261228_183444_63504_iozi 有 `build slot returned` 行、ast-hashes 6567/0 stale、process-traces report-only；1048 ad 快车道 33cd2f6f0a 带同脚本。
- **宿主（构建机）间歇断**（19:12–19:19、19:23–19:25:43、19:28–19:29+ 三段，每段 2–7 分钟；主机 up 70 天、load 87–161；19:29:4x 我手测 rc=255）：A 批首趟 build 4 条 exit 0、641.7 s（slot tree 62/11524、build slot returned 行正常），在宿主重生成步 staging 同步超时 → merge-seat-1 exit 2（未推、atomic 未拆）；19:26 重起（batchV，cb67a71190）在起跑 staging 读超时 → exit 2（未进 build）；等恢复起第三趟（batchW），第三趟再撞即停手报决策者。1048 graph_facts（ffc912b51a）两趟被 scp/ls-remote 断；1014 探针、974/1047/1052 读数同样待恢复。我起后台探针每 15 s，恢复后各车道重发；期间 docs 推暂停，恢复前不推。
- **1039 交回**（e555d9f7ed，仅 `scripts/vjp-parity-exemptions.tsv` +8；详见 red-tests history）→ seat-2 快车道（scripts 非 build-input）。
- **1060 分工**：11 断链已修（docs）；缺头文件 `check-std-includes.mjs --fix` 两行 + stdlib declarations 逐条归因由 lane-p6-audit（C 批）；`test-plans.md:600` 与 snippets 等 1052 落后做/重读。

## 2026-12-28T13:42+08:00 1039 落 53c08095ae0（快车道 exit 8 仅镜像未推进）；断点三测=构建机整机不可达
- **1039 落** `53c08095ae0`（seat-2 快车道；no compile；`scripts/vjp-parity-exemptions.tsv` +8；is-ancestor `e555d9f7ed` rc=0；第二父=枝尖；`check-vjp-parity` 6/6 PASS（对照 33cd 树 exit 1/3 readings FAIL）；pushed:true）；merge-batch 退出码 8：宿主 staging 镜像未推进（ssh 19:28/19:32/19:36–19:37 连续超时）——批次已在 integration、不算失败，下次 camel-remote run 的 Sync 带前（或 seat-2 在 A 批落点后补推）。**卡关**（commit 53c08095ae0）。
- **断点三测（D-1228-162，19:33:06 同分钟）**：网关 ping=True；**构建机 ping=False、port22=False**；github.com:22=True；ssh 88zjwei rc=255（8 s）。→ 断在构建机整机不可达（IP 层），不是工作站全局断网；只测不改网络/网关/防火墙；下次断同分钟三行报决策者。
- **恢复后次序（D-1228-162）**：先 A 批（1010/1044/1030/1049）build，再 1052、974、1047、1014 的读数。起跑连不上整趟退出是决策者工具将改（开头等链路恢复），我不动工具。

## 2026-12-28T13:47+08:00 工具改 d5b5bc9732 卡 1061；断段累计；1060 裁定；A 批三趟皆因链路未落
- **卡 C-1216-1061**（tools）：摘 fsh-dev `d5b5bc9732`（internal/tools 4 文件：camel-remote 起跑三步读镜像/推/拷脚本连不上时不退出、等构建机恢复 ≤30 分钟再重试该步、已在宿主跑的本就续读；自测过）走快车道：枝 `lane/C-1216-1061-remote-startup-wait` 由 lane-fmt 从 `34e70b85cd` 摘、自测、不编译；seat-2 快车道合（D-163：最小运行要宿主，恢复后第一趟真运行补读数）。
- **断段累计（D-162/164 三测）**：19:12–19:19、19:23–19:25:43、19:28–19:36:55、19:38–19:39:41、19:40:12–19:41、19:44 起仍抖（19:39:41/19:40:12/19:42:18 ssh 成功；19:42:08 三测：网关 ping 通、构建机 ping 通、port22 8 s 不通、github:22 通；19:33:06 三测：ping 不通/22 不通）。host up 70 天 8:41（未重启，19:42:18 load 28.07）。断在构建机 sshd/22 或到它那段，非工作站；只测不改网络。
- **A 批（1010/1044/1030/1049）三趟全倒链路、无一次构建被否**：① 19:10 起（80104967a6）build 4 条 exit 0 641.7 s（slot tree 62/11524），宿主重生成步 staging 同步 ssh 超时 → exit 2；② 19:26 重起（cb67a71190）起跑读镜像 ssh 超时 → exit 2 未进 build；③ 19:37:58 起（34e70b85cd）19:39:38 进 build(4)、19:41:33 读到 origin 34e70b85cd≠staging cb67a71190、staging 同步 140 s 未完 → exit 2 未进 build、无推送、atomic 未拆。**D-165：再撞即停手、等链路连续通 ≥5 分钟再起（不在刚通那一刻起）**；seat-1 已布连续 ≥300 s 探针（20 分钟窗口、batchX）。
- **fsh-dev 两提醒判定（D-163/164）**：1052 落后由决策者先把 integration 合进 fsh-dev（冲突取尖）推好，再告合并位合一次（树与尖同、不白编）；此前不合不动；工具改 d5b5bc9732 不等它。**883 merge-stalled 判**：卡 after=970、探针 `5d96e04358`、落后 110——等 970、非停摆，不合不删。
- **1060 两条裁定（D-165，都在 1060 做完不留红；等 1052 落后换底再交、compile 批）**：甲 tensor 按定义表给名字导出——检查器认不全：`scripts/stdlib-declarations.mjs` 认出 `X->name` 取名记 loopVariable，同核「外面先问 `isDeclaredOperator(同一名字)`」与「名字都在 tensor 计算签名记录里」两件，缺一仍报错；加两条自测（有跳过判断通过、无则报错）；不改 tensor 源码、不抄字面量。乙 para 空模块——整删模块不给空模块开关：src/stdlib/para.cml、src/stdlib/para/、cmake/layout-blocks.cmake 行、scripts/stdlib-reference.mjs para 行并重生成 docs/stdlib-reference.md、src/stdlib/tiles/README.md 提及、test/plan-selection.json 与 selection/coverage-table.json 行、resources/names.cml、interface_rows_all.cml、registry_all.cml import 与期望、module_cache_interface_rows 计划与 module-cache-graph-compare 自测名单、ast_hashes 行；`test/plans/feat/para` 不动。
- **1060 漏迁四处**（lane-p6-audit 已交 6df8f448b2 + 5ef6b06a0e，本批只记）：nn 循环优化器组字面名、tensor `fuse` 补进 kDeclaredOperators、transforms 删导出循环+工厂、jit 去 passes_only；local checks 6→2；gate 读数在跑。

## 2026-12-28T19:56+08:00 1061 快车道在跑；check-tail「基红」更正为跑法差异
- **1061**：seat-2 19:52 起快车道合并（`lane/C-1216-1061-remote-startup-wait@944bffdafc`），等落点；落点后补「合后第一趟真运行」最小运行读数。
- **1048 落点** `90441281a9`（seat-2 快车道 exit 0，staging 镜像随之到 90441281a9；1039 exit 8 镜像债清）。
- **check-tail「基上 67/1 红」更正**：是跑法差异不是基红——`pwsh -NoProfile -File` 下 PS7 `ConvertFrom-Json` 把整数读回成 Int64、`-is [int]` 不成立（67/1）；**Windows PowerShell 5.1**（`powershell -NoProfile -ExecutionPolicy Bypass -File`，即 `scripts/lib/self-tests.mjs` 在 win32 走的一支）exit 0、67/0。`merge-batch` 自测门走后者、绿；不拦、不改测试。两处复现记录 `D:\Temp\merge-seat-2\checktail-base*.log`。

## 2026-12-28T20:03+08:00 关卡 C-1216-1061（8ec4148d2b）：快车道落 8ec4148d2b11；自测 20 个全 exit 0（含 check-tail 67/0、壳差异更正）；合后第一趟真运行：合并树 host run -RunCamel test/cases/modules/graph_pass/typed_target.cml exit 0、正常收尾（builds 0、不带计划）；无回归。

## 2026-12-28T20:03+08:00 关卡 C-1216-1061（8ec4148d2b11）：快车道落；1061 关；合后第一趟真运行读数补上
- **1061** 快车道落 `8ec4148d2b11`（seat-2 19:57:14 exit 0；起跑尖 `90441281a938`；parents `3e7d5d7afb60` + `d27c6b6ea715`；首合 `d27c6b6ea715` 第二父=枝尖 `944bffdafc`；批 diff 4 文件 +72/−1：camel-remote.ps1 +13/−1、attach.ps1 新 30、attach.test.ps1 新 27、push-retry.test.ps1 +3；`no compile`、guards 全 0/0、moved 9104→9104、total 273.9 s）；跑中尖被推前 `90441281a938`→`3e7d5d7afb60`（docs 2 笔、无 build 输入）→ 自动 re-merge 重推。
- 自测 20 个全 exit 0（含 attach 6 s、push-retry 5 s、check-tail 74 s 67/0——印证「基上 67/1」是 pwsh7 `ConvertFrom-Json` 整数读回 Int64 的壳差异，winps 5.1 下 67/0 绿）；**`host run on the merged tree: exit 0, the program ended with 0`**（`-RunCamel test/cases/modules/graph_pass/typed_target.cml`）= 合后第一趟真运行读数（builds 0、不带计划）；staging 镜像随推到 `8ec4148d2b11`；**1061 关**。

## 2026-12-28T20:44+08:00 fsh-dev 有 8 笔未合（提醒）：不是 docs-only、有实冲突 → 不走快车道；开 1065 把未落 4 笔 cherry-pick 后随编译批落
- 20:41 seat-2 核：`origin/fsh-dev`=`d5b5bc9732`；`merge-tree` 对 `da6c46ad90` **rc=1**（`CONFLICT test/plans/feat/modules/graph_facts.plan.toml`：`60a2686d1a` 8 行 vs 1048 的 331 行收短版）；base..fsh-dev 2992 文件 +9305/−52409，含 src 685/test 1838/scripts 31（build 输入）→ **非「只碰文档/internal/工具」，停手未合、未推**。
- 8 笔自有提交：4 笔内容已 cherry-pick 在 integration（`d5b5bc9732`→1061 `d27c6b6ea7`、`abf89742dc`→1057 `d3eeecd952`、`6289f82cb0`→1055 `dd3719e762`、`c2efd6e345`→1054 `7a7c1171c4`）；**未落 4 笔**：`aceca5afcb` docs 重组（275 文件 +1459/−41092，全 docs/）、`60a2686d1a` 全仓引用改写（2820 文件 +7962/−11499；test=1839 src=685 docs=210 scripts=31；`graph_facts.plan.toml` 8 行、`vjp-parity-exemptions.tsv` 6 行）、`e95e642cb7` comments（34 文件）、`a1db112c8f` test plans（`graph_pass_function.plan.toml` 1 行）；`git cherry`：7 `+`、`d5b5bc` `-`。
- **决定**：整枝合不做（重叠 4 笔+冲突）；**开 1065**（tools）派 **lane-p6-audit**（等 1052 落点空档）把未落 4 笔 cherry-pick 到届时尖、解冲突（1048 331 行版+套 `60a2686d1a` 引用改法）、跑读数，**随下一个编译批（B 之后）落**；已报决策者（加塞，规则 5：10 分钟无回按默认开工）。
- 378 晋级（20:36:24，pin `f62b2529219d`）未受影响。

## 2026-12-28T20:45+08:00 不做 C-1216-1065：D-1228-174：不开；fsh-dev 剩余几笔全在 1052 里，决策者把 integration 合进 fsh-dev 后自然无差

## 2026-12-28T20:48+08:00 D-1228-174：1065 撤单关掉；fsh-dev 由决策者合尖后自然消差；lane-p6-audit 回 1060
- 决策者：**不同意开 1065**——fsh-dev 剩下没合的几笔（文档切换两笔、注释引用、`graph_facts` 引用）全在 1052 里，再摘一遍是 2992 文件做两遍且与 1052 冲突；照原定：1052 落地 → 他把 integration 合进 fsh-dev、冲突取尖那边、推好告知 → fsh-dev 与尖无差、提醒自消；此前 fsh-dev 提醒一律不处理不报。**1065 已 --drop 关**；lane-p6-audit 回 1060（等 1052 落点→fetch+rebase→`-Generate`/`-Changed`+`-Check gate-static,ast-hashes`→交回）。

## 2026-12-28T21:02+08:00 D-1228-176：工作站剩 40 GB，开 tools 卡 1069 清理（lane-p6-audit 在等 1052 落点空档先做；1060 仍优先）
- 决策者：只读先列、再删；四条全满足才删（我们车道/合并位/晋级建的；无活进程或会话在用；树净且无未推/未归档唯一副本；可再生或卡已关/枝已合）；一 最大十目录与大小 + 今天涨最快；二 已关卡工作树、合并位与晋级旧树/安装、`D:\Temp` 超一天批次日志与拆树、旧拷回读数；三 主检出/别的项目/唯一副本/在跑的 378 与 B 批只列不动；不 gc/prune；报删前删后余量、删的类、还问什么；不停合并晋级。
- 派 **lane-p6-audit**（1060 仍等 1052 落点；落点一到先停清理做 1060）；卡 1069 已开。

## 2026-12-28T21:14+08:00 1069 清理追加：已合进 develop 却没删的本地枝 29 条（上限 20）一并清
- 插件读数：**29 条已合进 develop 的本地枝未删**（上限 20）→ 交 lane-p6-audit 在 1069 一并处理：① 先按 D-176 四条剥干净树（378 已发布、**379 在跑 `20261228-131020-1bcc742a` pin `1bcc742abd`、seat-2 树 `merge-seat-2` 在用的只列不动**；主检出 `D:\Projects\Camel`、别的项目、唯一副本只列不动）；② 对已合 `origin/develop` 的本地枝（删前 fetch）：确认无工作树占着、无活会话/无未推唯一副本 → `git branch -d`（不 `-D`；不删跑道/下批候选/未合枝）；③ 报删前/后条数、删了哪些（名+sha）、保留哪些及为何。先找干完活的树、再找已合的枝。只读清单（最大十目录与大小、今天涨最快）先发我。

## 2026-12-28T21:36+08:00 1069 交回（tools）：删前 D:\ 余 39.92 GB → 删后 65.48 GB（+25.56 GB）；未 gc/prune、未停合并/晋级
- 读数：删前 39.92 GB / 用 280.0 GB（21:16）；删后 65.48 GB / 用 254.5 GB（21:29）；同法 `EnumerateFiles` 单遍；期间有在跑构建/晋级（379 PID 70540 等），余量略波动；来源 `Get-PSDrive` + `D:\Temp\1069\{ours.tsv,worktrees.tsv,branches-deleted.txt,delete-c.log,delete-cr.log}`。余量：D:\Temp 51.67→27.74；Camel-wt 36.66→35.31；camel-gate-state 2.39→1.53；主检出 21.29 未动。
- **逐类删**：A 已关卡工作树 `frontend-typing` 1 个/1.38 GB（C-1008 @a520002e73 已合 develop e6bfc09351、树净、无进程、仅 ignored 产物；`git worktree remove`；空壳 0 字节被进程 cwd 占着只列）；B `camel-remote` >24h 草稿 **7516 个/12.22 GB**（per-run scratch，host 端 1440 分钟自清、workstation 无清理；留 2816 个/1.70 GB）；C 旧拆树 9 个 **7.98 GB**（c584-measure 2.12、c584b 1.66、fe2-snap-cmp 0.98、fe2-harness 0.93、docs-push-1832 0.57、c584 0.44、c461-a1-base 0.42、c461-a1-b 0.42、plan4-out 0.42；**c827 0.61 未删**——PID 48040/free-recorded-1043 在写 run6.log）；dsh 旧会话输出 203 个/2.53 GB；merge-batch 旧测试位 194 项/0.11 GB；读数/lane 旧目录 64 项/0.26 GB（26 空读数壳、6 merge-readings-cache 旧位、camel-readings 27.7M、fe5-readings 5.8M、fe-0a-readings 17.6M、arrangeable2-readings 1.3M、host-readings-1224.tgz 15.1M、promotion-265/268-reading 2 个共 35.5M、旧 lane 7 个 ~153.5M）；E 晋级旧 run 目录 61 个/1.03 GB → 删 49 个/0.86 GB（52 个有记录里的；3 个被进程引用未删：20261226-081802-44f3e2c5、20261226-100828-7b2af036、20261226-104810-46b9269a；9 个无记录未删；按裁剩 12 个/~0.17 GB 全留）；壳 s3-4-capture 已删；**已合 develop 本地枝删 27 条（819→792，全 `git branch -d`；910 在 origin/develop 尖 detached `-d`）**。
- **枝 27 条（名@sha）**：1000-each-transpose@b5f869c500、1008-jvp-lifted-closure-with@a520002e73、1011-closure-in-body@0c606777c6、1013-interface-rows@20bf13eb0c、1016-module-rule-identity@cb67a71190、1016-rule-head-pool-module@e188480280、1018-macro-projection-input@dd06c9d6a6、1019-instruction-position-release@976851404f、1020-batch-rank@a1dc283235、1026-loop-reader-defaults@42fabf2714、1034-resnetbn-model@6e5587d3c0、1036-tiles-loss-pullback@ba247307ca、1037-gpu-reshape@7e3e96d7e9、1039-vjp-parity-stream@e555d9f7ed、1042-graph-encode-func-callee@f42e20db5f、1046-source-digest@56a83b339d、1048-autodiff-scripts@a2aec20b96、1048-graph-facts-scripts@ffc912b51a、1048-onnx-nn@125c3d0ee4、1054-camel-remote-slot-diff@0fef124768、1055-camel-remote-slot-skip-results@3aee83a430、1057-camel-remote-slot-return@8920239866、1061-remote-startup-wait@944bffdafc、910-jgir-loop-parts@c244fea0fb、946-nest-lambda-closure@65077dde06、958-jvp-pick-at@34e70b85cd、982-nested-captured-lambda@d157666de8（均 `lane/C-1216-` 前缀）。
- **保留**：1045 @dbb1c3b47d（停卡下批候选）；1064 @305d65fe25（tidy-775 工作树占着，loop-delivery 1070/1071/1072 在用；工作树当时已 21 个 plan.toml 有未提交改动）；c827（1043 在写）；E 剩 12 个；archive 2.72 / e3-archive 1.00 / camel-wt-archive-20261225 0.54、842-*/_quarantine、lane-1262-rescue 待决策者；DiagOutputDir 0.62、C-1052、c922、c972、lane-reds-448 0.70（今日写）、lane-924 0.037；5 个 0 字节壳；只列不动：主检出、别的项目（Forks 111.85 等）、379、seat 树、唯一/未推枝、G:\Camel-validation 两树。
- **未做**：`git gc`/`git prune`、remote 枝、未停/未碰 379 与 B 落点、未动主检出与别项目。待定项：E 12 个全留；archive 三件待决策者；5 壳等进程退出后可删；c827 等 1043 停后可删 0.61 GB。**卡 1069 待 docs 推上 integration 后关**（D-178 前攒着）；1060 仍 `@f35f0c4cb5` 等 1052 落点。

## 2026-12-28T22:18+08:00 D-1228-183 构建机磁盘：空 67→85G；清 5 处旧草稿 17.6G（无进程、龄>30min、逐个记录）
- 审计：/ 1.8T、已用 1.6T；zjwei home 224G（camel-work 90G：build-0 14G/build-1 13G/build-2 13G/build-3 6.8G、.readings 20G 到帽、宿主检出约 25G/约 25 棵、Camel.git 0.6G；retained 15G、projects 28G、camel-eval 28G、camel-installs 2.7G、h604 1.5G、fe-snapshot-baselines 1G、h597 0.86G）；/tmp 52G 中 zjwei 顶层 46.7G（别家只报合计约 5G）。25 分钟掉 17G 是 1052 编译槽 + 保留安装 3.5G，非漏。
- 清理：/tmp/c827 10686MB、/tmp/f741survey 3601MB、/tmp/f741probe 651MB、/tmp/c624-snap-tree-T 833MB、/tmp/c739h 1820MB → 空 68486→86142 MB（68.5→86.1G）。未动 .slots/.readings/retained/在用检出。留报 /tmp/camel-static-link-VmCR0A 905M（今 06:15）。低于 40G 停新编译（合并/晋级除外）已记。

## 2026-12-28T22:25+08:00 D-1228-184 /tmp 清理补核（如实）：先删五目录的龄；第二次误删满一天的全部 6,642 条 17.67G
- 规则更正（决策者）：满一天、且确认不是读数唯一副本（不是 30 分钟）。先删五个删时龄：c827 28.98h、f741survey 47.7h、f741probe 49.9h、c624-snap-tree-T 53.5h 均满一天；**c739h 1.55h 不满一天**（用了 30 分钟规则，违反）。删前未逐个打开查读数副本；正式读数在 .readings/<runid> 与 test/results/fetched。
- **第二次清理出错**：awk 未收到模式变量（空模式匹配一切）→ /tmp 下 zjwei 名下满一天 6,642 条 17.67G 全删（含本欲保留的 c791-snap-before/after/tree、c624-snap-*、c624-final-tree*/c633-facdiag*、promo13/promo14 旧晋级结果副本、gs6-jgir-*、module-cache-graph-compare-* ~50、camel-holder-table-wait-fallback.stats 等）。不可恢复；名单 D:\Temp\host-tmp-deleted-20261228.txt（6642 行）。root 拥有文件残留：/tmp/p904copy、/tmp/c893s2、/tmp/camel-vjp-FGvNc2。空 84→103.6G（102G）。此后不再碰 /tmp（要清给名单）。

## 2026-12-28T22:35+08:00 D-1228-185 名单归类与副本查找（只读）；清理从此只按写死的名单文件逐条删
- 6,642 条 / ~17.7GB 归类：明细 D:\Temp\host-tmp-deleted-classified.tsv；拿不准 1,196 条 / 1,657MB 全名 D:\Temp\host-tmp-deleted-uncertain.txt。**无 pointcore*、无 duckview**。可疑非 Camel：torchinductor_zjwei、hsperfdata_zjwei、paper-1127-255、docs/docsx-work、home-*/fakehome、corpus 类（census/ssa4/corpus/mnist-probe/poison4）、nread*、value-repr-readings-*、eval*/funnel-order*/l52*/l73bad*/gw.*、tr.NJ25dX、tmp.* 13 个、zjwei-* 等，等负责人判。家族最大：module-cache-graph-compare 590/2115MB、c<数字> 154/2090MB、misc-scratch 24/1935MB、nc_/nocmc 5/1510MB、gs6-jgir 12/1284MB、camel-* 1667/1182MB、h<数字> 128/1065MB、multi-word 2291/595MB、base* 6/484MB、promo* 4/232MB 等。
- 副本（只列不搬）：D:\Temp 无同名（有相关工作集 c791probe、c624-diag、c624-final、c633-tool-f917、c633-tsan30、promo13-safe(空)、promo132-fail-raw(空)、c608_snapshot、h183-jgir(空)）；fetched（Camel-wt 深 4）0；归档仓库 5 处 0；宿主 .readings（2317 个 runid 目录）按名 0。未做内容比对。
- 在跑任务无因它坏：1052 批在本地阶段；1028 run8 完成（8007/7911/41/53/skipped 35/known 2、NEW 0 vs 377、16 SIGSEGV PASS，ENOENT 是 fn-values 工作树自己的 377 表旧红）；1013 诊断 run exit 1 属预期；晋级无在跑。三残目录不动。
- 新规矩（D-185 四）：宿主不再用临时脚本按模式删；只按写死的名单文件逐条删，空/通配/相对路径/.slots/.readings/etained/他人路径拒绝；默认只列不删。**卡 C-1216-1075（tools）** 派 lane-p6-audit 写脚本（默认只列 + 空名单/通配拒绝自测）；写好前 /tmp 不动。

## 2026-12-28T22:46+08:00 关卡 C-1216-1069（8c60021806）：cleanup audit: list, classify, copies; the rule: only a hard-coded list, item by item; three residual dirs untouched

## 2026-12-28T22:50+08:00 D-1228-189：1075 挪 scripts/（internal 零新增）
- 1075 的 2 个新文件（internal/tools/host-cleanup-list.sh、自测）致 internal 300/300 超 2；不抬上限、reports 未满 14 天、晋级记录留最近 2 次、旧 work 目录退役要核引用 → **挪 scripts/host-cleanup-list.sh（+ .test.ps1 或内嵌 --self-test），撤回 internal/tools/README.md 改动**；仿 scripts/host-slots-guard.sh（规则 10 把 scripts/host-* 与 host 工具并列为运行链路）；自测 88 项照跑；核不进 build（仍快车道）。1069 关（8c60021806）。

## 2026-12-28T22:50+08:00 1075 交回（lane-p6-audit；按 D-189 裁挪 scripts/）
- 枝 lane/C-1216-1075-host-cleanup-list @ 3578495cac（基 8c60021806，未推）；git diff --stat origin/integration..HEAD：scripts/host-cleanup-list.sh | 519 +（唯一改动，100755；自测 --self-test 内嵌；SPDX 头；用法在文件头+--help）；删 internal/tools/host-cleanup-list.sh 与 internal/tools/host-cleanup-list.test.ps1，internal/tools/README.md 回退到基线 → **internal 零新增**。
- 自测（88zjwei，脚本 scp 到 /tmp/camel-cleanup-list-selftest-* 跑完 rm；假 home/假 tmp-root；真 /tmp 未碰）原文：88 checks, 0 failed / RC=0（全文 D:\Temp\1075\selftest-scripts.log）；guards 原文（rc=0）：guards: 0 guard(s) above the baseline, 0 over a cap, 0 unreadable, 0 without a baseline、check-internal-files: 300 files ... at the cap 300、check-internal-lines: 82867 ... under the cap 85000 by 2133；fast-lane 判词：uildTouch(['scripts/host-cleanup-list.sh'])={hits:[],unreadable:[]}、eachesBuild=false、eachesMachinery=true、docsOnly=false → no-compile 合并（D:\Temp\1075\classification.log）；traces rc=0（1 commit，0 traces）、doc-links 0 断链。卡面原写「用法说明入 internal/tools」，现按裁落 scripts/ 文件头。
- 排入快车道：**等 1052 落点 + docs 推（卡 C-1216-1075 进树）后由合并位快车道合**；1060 换底进行中（ebase --onto 915bb9114a b781c70c8f 4 笔；第 4 笔两处冲突已解：src/stdlib/para/module.cpp 取删、	est/selection/coverage-table.json 重生成；尖 a017dbd31；下一步 -Generate/-Changed/-Check）。

## 2026-12-29T00:01+08:00 关卡 C-1216-1075（3578495cac）：落 3578495cace（scripts/host-cleanup-list.sh 与用法说明；自测 88 checks 0 failed；快车道、不编译）。

## 2026-12-29T00:03+08:00 1075 关（3578495cace）
- C-1216-1075 关（落点 3578495cace；scripts/host-cleanup-list.sh 与用法说明；自测 88 checks 0 failed；快车道不编译）。卡面原写「用法说明入 internal/tools」，按裁落 scripts/ 文件头。

## 2026-12-29T00:13+08:00 1060 交回（批 4）；1080 归 p6-audit
- 1060 交回（lane-p6-audit）：`lane/C-1216-1060-gate-static@0734768f1e`（底 14b09，5 笔，27 文件 +190/−153；对 4d23dd8353 merge-tree rc=0 树 bb196fa444）；-Changed 2516/21/1713/1（21 红=20 条 378 表+1 漏改期望已改成 52→51、单 plan 重跑 1/1）；gate-static 12/13（只 document snippets 19/935 红→1080；citations 已 PASS）；-Generate exit 0、guards/traces 绿；规则 29 九条（含 test-plans.md:600 占位 `<file>:<line>` 依据：采集器印 file:line、不能写 #Symbol）/30（declaration→export 判定只在一处；旧路删）。→ 批 4；1080 归 p6-audit 后接（自绑、新枝、逐条规格依据、真缺口停手）。
- 1075 关（3578495cace）；1077 关（5c28758c17）。

## 2026-12-29T00:55+08:00 批 4 两次被拒（1060 would-revert；1066 guard ratchet）；1060 已授权 → 批 5
- 批 4 第一次 EXIT=2：1060@0734768f1e would revert `src/stdlib/transforms/transpose/members/call_func.cpp`（keptTip；单公共祖先 14b08；merge-tree rc=0 树 70caaceb0893；diff 尖..合并树=26 文件、不含 call_func.cpp；因共享准备笔 8deba88ccd 的 include 行尖已有）。**D-1229-9 授权 `--allow-revert` 只 1060 只 call_func.cpp，放批 5，不换底**；落点后核该文件仍等于合并前尖。
- 批 4 第二次 00:27:03 停前守卫 ratchet：`check-operator-uri-literals` 143→144（1066 的 `operator_rules.cpp` `std:op/stream` 字面量）；1066 出批，已问决策者豁免/改写法。
- **974+1060 冲突**：`module_cache_interface_rows.plan.toml`（974 by-name vs 1060 删 para）→ 方案：1060 先单落（批 4 落点后；快车道若 no-compile 则快车道；--allow-revert 只此枝；核 call_func.cpp blob==合并前尖），然后 974 换底解冲突、-Changed 重读，再进批 5 主批。

## 2026-12-29T00:59+08:00 关卡 C-1216-1060（f0eaa4b5dd）：落 f0eaa4b5dd：gate-static 12/13（只 document snippets 19/935 红→1080）；-Changed 2516 项、21 红全既有；26 文件 +189/−153（call_func.cpp 一枚 include 尖已有、blob==合并前 1dd0a3be）；Generate/guards/traces 过。

## 2026-12-29T01:10+08:00 1060 落成 f0eaa4b5dd（AG）；1080 rebase 到它
- 1060 单枝（AG，`--allow-revert`）00:52:2x 起、00:58 推 `f0eaa4b5dd`（父 47f00d71de+29320930e6；0734768f1e ancestor rc=0）；**call_func.cpp blob==合并前尖 `1dd0a3be69f5…`**；26 文件 +189/−153（call_func.cpp 如预期不在）；尖移动时并入我 3 笔文档后重并、只跑 doc-links；关 1060 卡。**1080 已 rebase 到 f0eaa4b5dd（`01fa6c340e`）**，-Generate→gate-static→-Changed→交回中。

## 2026-12-29T01:40+08:00 D-1229-27 构建机负载四问（只读手查出；报告 D:\Temp\host-probe\D-1229-27-report.md）
- 一：01:33 load 74.76（5m 89.5）；top 第二帧 us 43.1/sy 30.6/ni 25.2/id 0.8/wa 0.3 → 整机 31.6/32 核忙；**zjwei 合计 ≈9.9 核、其他账号合计 ≈21.7 核**（ps 生涯均值 6.5 vs 12.9）；free 503/171/11/320/305（avail 305G）、Swap 0、si/so 0、wa 0.3–1% → 无内存/换页压力。
- 二：**收掉 2 个**（3746794 grep/3746795 head，ppid=1 孤儿 bash 3746793 的叶子，etime 3d03:38，找 12-25 run 46724 的早已结束运行；kill 后 ps 复核消失）。只报不杀：3692523+2 子（2d）、3657875/3726954+3 子（19h tangent-tuple 监视）、81412/82008/82010（21m vprobe.sh）、4 个 /mnt/data3/zjwei/scope_stage2 python（19–40% CPU，是账号但非 Camel 运行）。在册：61500/19476/54824 与各车道；01:38 槽位持有者 count-mode/call-record/tidy-775。
- 三：ccache 4.5.1，CCACHE_DIR=~/.cache/ccache-camel 稳定、40G、分片在写；不是清缓存/换目录。merge-seat-1 slot2 Release [1080/1081] 985 TU 355+381 miss 249 → 74.7%（01:33:54 完）；tree-debug-info slot0 RelWithDebInfo [1084/1085] 987 TU 589+6 miss 392 → 60.3%（build 1592 s，01:33:04 完；debug 不可复用 Release 缓存）；rules-actions slot3 Release [1080/1081] 985 TU 355+27 miss 603 → 38.8%（01:35:17 完）；jvp-split slot1 Release [747/748] 652 TU 648+1 miss 3 → 99.5%（还在收尾）；prl-each 96.3%。慢因=整机饱和（31.6/32、load 75–94、61 GPU 锁等待、4 构建互抢）+ slot tree 头文件有差（1028 含 func.h/draft_session.h/env_table.h/pass.cpp → 依赖全图重走），无需改缓存。
- 四：晋级 checks 卡 **gpu-plans**：`node scripts/test.js test/plans/gpu --jobs 8 --tier fast,slow`（run 54824，pid 3535918）；layer 1267 s 于 01:24:35 结束进 checks，gpu 阶段 01:26:04 后静默 600 s。根因全机每用例一把 `/tmp/camel-gpu-case.lock`，`lslocks` 61 个 flock 排队（晋级 884140、wait-fallback 961486 都在等，holder 轮转：01:34:56 晋级自己 gpu.c2/c2_training_cpu_cuda → 01:38:09 modules.tiles/narrow... 961486）；非死锁、非等构建槽，GPU 用例被串行化 + 整机饱和（`gpu-plans-comparability {"comparable":false,"load1":93.86}`）。另有 `[INFO] precondition not met ... CUDA profile counters require a profile build` 非阻断。**GPU 用例锁争用属元层，未动，报决策者。**

## 2026-12-29T02:32+08:00 关卡 C-1216-1092（df9f332de0）：两个 selftest 在构建机各 exit 0（run.mjs: runner self-test ok，含一条 timeout-margin SKIP 如实记；gpu-lock: two runners did not overlap）；首趟仅因临时树无 Release 安装 exit 1，非用例红；读数见 tools/history。

## 2026-12-29T02:36+08:00 1092 两个自测在构建机绿并闭卡（卡面 close）
- lane-moved-witness（D-1229-28 的构建机验证）：树 `/home/zjwei/camel-work/.tmp/C-1216-1092/repo` @ `f9e192c91aad`（树净），安装链 `/home/zjwei/retained/tree-2724191469/latest`（camel --version `gebr866255e7`，源差 `eb866255e7..f9e192c91a -- src` 为空；该 retained 路径 02:30 后被清理只剩 `.camel-size`）。**`node test/tools/selftest/run.mjs` exit 0**：`runner self-test ok`；含 `[SKIP] self-test: three claims about the timeout-margin reading are not judged on this host`（平台无 per-process CPU，**SKIP 非 pass，如实记**）；[red-reason] 3 classes；[load-class] quiet host 1/1；[calibration] child-runs=31、width=fixed(4) wall=549.8 s；run.err 空。**`node test/tools/selftest/gpu-lock/check.mjs` exit 0**：`gpu-lock: two runners did not overlap; the waiter named the holder case and pid`；gpu.err 空。首趟失败仅因临时树无 Release 安装 exit 1（非用例红）。**卡 C-1216-1092 已 close（--commit df9f332de02 --remote origin）**；未打断在跑 run、未改缓存、未减车道。

## 2026-12-29T06:20+08:00 D-1229-66 [tools] 构建机磁盘只读读数（merge-seat-1 经 camel-remote 只读，05:35–05:44；未删未改）
- **hostname `tangshan88`**；df `/dev/sdd2` 1.8T、1.6T used、**84G avail（96%）**（05:40:56 avail 92,842,799,104 B=86.5 GiB）。
- **camel-work 顶层（05:35，MB）**：**`.slots` 50798（3 槽）**、**`.readings` 21598**、**`.tmp` 12143**、merge-seat-2 3107、rules-actions 1664、prl-each 1423、free-recorded 1255、wait-fallback 1166、prl-584b 995、call-record 917、tree 916、fn-values 913、debug-assertions 894、tidy-775 879、slot-scan-close 871、agree-red 850、fn-values-r2 843、jvp-split-forward-rules 842、refcount-base 823、tree-debug-info 794、count-mode 776、Camel.git 767、tangent-tuple 692、merge-seat-1 443、`.readings-keep-20261227` 301、nopub2.git 39、`.records` 37、`.readings-keep-20261226` 13、`.remote-runs` 12、其余 ≤2；**checkout 合计 ≈21.8 GB**、Camel.git 0.77 GB。大头：.slots 50.8 GB、.readings 21.6 GB、.tmp 12.1 GB、checkouts 21.8 GB。
- **近 60 min 新写（mtime 字节、非净增）**：**.slots 26.57 GB**（编/链重写含覆盖）、.readings 0.91 GB、agree-red 360 MB、jvp-split 275 MB、tree 86 MB、.tmp 78 MB、merge-seat-1 62 MB、其余 checkout 37–54 MB（fn-values 54M、tree-debug-info 53M、rules-actions 50M、refcount-base 50M、wait-fallback 49M、tangent-tuple 49M、fn-values-r2 48M、prl-each 48M、free-recorded 47M、tidy-775 47M、count-mode 45M、call-record 43M、debug-assertions 42M、.records 37.6M、Camel.git 18.9M、.remote-runs 11.7M）。净增看 df：一小时 103→84–86 GiB（−17~19 GB）。
- **ccache**：`~/.local/bin/ccache -s` Cache size **1.43/5.00 GB（28.51%）**；`~/.cache/ccache` du 1362 MB；Hits 184/5182（3.55%）、Misses 4998（Primary storage 1560/10444，14.94%）。
- **别的用户合计**：约 646 GiB，只读、未动。
- **原始记录 21.3 GB 超 20 GB 上限为何没压回**：① 上限步每次 gate reclaim 在跑：readings_cap 上限 20480 MB（CAMEL_READINGS_CAP_MB 默认）；05:22 原文 `"readings cap 20480 MB (was 22351 MB): released …; 22351 MB remains over 20480 MB; referenced failures and runs written in the last 360 minutes are kept whole"`（03:36 20768、03:52 21242、04:02 21802、04:19 21337、04:33 21147、05:12 22021）。规则：**6h 内写过的运行整份保留（CAMEL_READINGS_YOUNG_MIN=360）、失败读数整份保留、被引用成功只裁大文件、无人引用且过 6h 的顶层目录才整份删（旧于 2 天）**；夜间连跑多在 6h 内→卡 21+ GB、每次只放几十 MB（05:33–05:39 放 179/180/4/1 MB 的 readings-cap-whole）。拆数（05:43）：.readings 21529 MB，**mtime<6h 619 目录=8890 MB、≥6h 384 目录=13166 MB**（后者失败/被引用/checkout test 结果并存；单目录最大 226–273 MB，多为 22:36–05:17 的 -Changed/promotion）。② 半天自动清理为何没触发：`D:\Temp\camel-cleanup-state.json` lastStartedAt 2026-12-28T12:55:12Z（本地 20:55）、lastTrigger low-disk、lastReading localFreeGb 40/hostFreeGb 78.51；策略 cleanupIntervalHours 12→下次 08:55；alertFreeGb 40（host 84、local 40）未低于；**且策略 apply:false → report-only，runHostCleanup 返回 skipped:'report-only'，不调 camel-remote -CleanupOnly**；主机侧只靠 gate 每次 30 分钟节流 reclaim（.last-reclaim 05:05）。**要压回 20 GB 内需：调小 CAMEL_READINGS_YOUNG_MIN、或删失败读数（按现规则不删不可能）、或 apply=true/告警线触发**——未动配置未删。

## 2026-12-29T06:26+08:00 D-1229-72 [tools]：记录没落根因=git 把删旧增新认成改名（两边改成不同名字冲突）；修在 fsh-dev 1f93a6b9dc；385 手工补用 -X no-renames
- 决策者：**386 的记录没落**，原因是 git 把「删最旧的记录、加新记录」认成改名，两边各改成不同名字就冲突。**已修并推上（fsh-dev `1f93a6b9dc`）：以后不再找改名；被拒时也会写出是哪个文件冲突。** 这次手工补的那笔：`git merge --no-ff --no-commit -X no-renames record/promotion-385-ed76295d4b4b`，**逐次耗时表照旧不带进树**。**387 用的是旧工具，它的记录多半也落不了，发布后照同一条命令补。**
- 已转 seat-2（385 手工补、387 发布后同法补）；磁盘只读读数 06:20 已交（hostname tangshan88 等），余「别的用户合计」du 待 seat-1 补报。

## 2026-12-29T06:28+08:00 D-1229-66 [tools] 补报「别的用户合计」：可读 16 用户合计 ≈646 GiB（只记合计）；df 05:48 88G avail
- seat-1 只读 du /home/*（05:57）：**可读的 16 位用户合计 ≈661,289 MB（≈646 GiB）**；另有 3 位无权限未计入；/home/admin_user_* 软链未计入（只记合计，不写账号名与各自占用）。
- 对照：zjwei 的 ~/camel-work 05:48 共 94,475 MB（.slots 50.8G+.readings 21.6G+.tmp 12.1G+checkouts 21.8G+其余）；**df 05:48：1.6T used / 88G avail（95%）**。.slots 明细：build-3 12678、build-2 12181、build-1 12053、build-0 7503、build-1.come-in 712 MB。.tmp 大头：C-1216-913 6048、c948 1663、fe2-snap 672、938 660、C-1216-959 420 MB（均未删）。已转决策者。

## 2026-12-29T06:32+08:00 D-1229-73：磁盘件结（余量 95 GB，不动配置、不清理）；公开仓库只写合计
- 决策者：磁盘读数收到，余量已回到 95 GB，**这件结了，不动配置、不清理**。**一条要守**：仓库是公开的，**别的用户的账号名、目录、各自占用都不许写进 history、记录、提交说明，只写一句合计**。D-1229-66 补报已推上（`b66a0110f7`，05:57:45）→ 已用新提交 `ba9c09e1bc`（05:59:09）把 tip 里两处（06:26 补报、12-27 旧条）改成只写合计、删掉账号名与各自占用；`git grep` 别的用户账号名在 internal/docs 为 0；**旧提交仍在 git 历史里，未强推**（由决策者/负责人定是否改写）。此后只写合计。

## 2026-12-29T06:55+08:00 D-1229-74：旧账号名已在 c3c4eb1d08 推上；fsh-dev e710c39de6 改只写合计；docs 两行改同文（7049bc7dfa0）
- 决策者：查到别人的账号名已推上去（tools/history.md 两处，`c3c4eb1d08` 那笔）。**已在 fsh-dev 改成只写合计（`e710c39de6`），快车道会合**。本地 docs 枝先并进最新尖再推，别把旧行带回来；补报那份明细只留在会话里、不要入库。**以后派只读查磁盘时就写明：交回只给别的用户合计、不列名字。**
- 已办：docs 枝并到最新尖后推 `7049bc7dfa0`（06:09）；两处（12-27 旧条、05:55 补报条）改成与 `e710c39de6` 逐字相同的只写合计文（「别的用户合计约 404G」「别的用户合计：约 646 GiB，只读、未动。」——原文如实见仓库）；`git grep` 别的用户账号名在 internal/docs 为 0；旧提交仍在 git 历史、未强推。**补报明细未入库。**

## 2026-12-29T07:28+08:00 D-1229-77 [tools]：386 只测 fvm，其红表不含 nvm/jit/prl→别的后端早有的 8 条会被误当新红；修 fsh-dev d524d19e02；基线口径=「最近一份红表，工具自己补齐」
- 决策者：**386 只测了 fvm（6711 条），它的红表不含 nvm、jit、prl**。照它比，别的后端早有的 8 条会被误当新红。**已修并推上（fsh-dev `d524d19e02`）：红表没测的后端从最近一份「全后端」的表补；留存也总留住那一份。** 所以**基线说法改成「最近一份红表，工具自己补齐」，不要手工拿 386 表比；还没合到这笔的车道，非 fvm 的红对 385 表核。**
- 已转两合并位与 13 条在飞车道（lane-fmt/kernel-tidy/loop-delivery/moved-witness/exec-unify/stream-s3-fuse/prl-each/nvm-residual/fact-layer/frontend-typing/rule-engine-b/reds-448 等）。
- 另 [function-value] 1118：只补表重建没奏效→**下一步先查键本身**（`@stdlib#2/prelude.cml` + `range_count`；表里没有？还是表里有但模块身份/签名写法与键不同？），**把那张图自己的表、它的来源图的表各打印一次，对键比，半小时内报哪一种**；已转 lane-graph-fuse。

## 2026-12-29T08:02+08:00 D-1229-79 [tools]：981 是晋级工具，决策者认领，不派车道
- 决策者：**981 是晋级工具，我认领，不派车道。**（卡 C-1216-981 留在 defects；不派任何车道做；空槽另选 1101 已办。）

## 2026-12-29T07:14+08:00 D-1229-83 回报与 D-1229-85：读编译目录的检查改到放编译位前跑（fsh-dev@bdebf77f7b）
- **D-1229-83 只读查（hostname `tangshan88`，07:05–07:06 快照）**：07:00 时 1 号=run `62080`（call-record / 1106，编译，06:46:24–07:02:23）；2 号=run `61152`（prl-each / 1103，06:40:31 起，已出 plan，跑 `check-node-kind-switch`）；3 号=run `43452`（refcount-base / 1088，06:38:24 起，跑 `check-plan-slots`）；0 号空。**无已结束未放槽**（holder pid 均活）。排队等的是宿主编译位（build-1..3 锁），非工作站锁；原文 `[camel-remote] waiting for a free build slot (/home/zjwei/camel-slots/build-<n>.lock, every slot this run may take is held)`。debug-info 走 0 号保留位（run `68116`，06:43:15–06:49:33）。
- **D-1229-85 答**：原因是工具——**要读编译目录的检查让整趟运行占着编译位，连测试和别的检查也一起占**。已改并推 `fsh-dev` **`bdebf77f7bf45f4a47cd72622a35929ffe1f9dc3`**（提交 `facf46ecd1` "camel-remote: a check that reads the build tree runs before the build slot goes back" + 并入 integration `1d24c2a862`）：这类检查改到**编译刚完、放位之前**跑，跑完就放，测试不再占编译位；各车道换底或从尖更新工具后生效。
- 已请 merge-seat-1 按快车道（改 camel-remote：推前不带计划最小运行一次）落 fsh-dev@bdebf77f7b 并报落点；落点后要看**头一趟带 `check-node-kind-switch` 的运行**：占位多久、那几行检查结果是否照常出现在汇总里，回决策者。

## 2026-12-29T07:30+08:00 fsh-dev 修复已落 `c2234dbe6f`/`33d4bcd2e20d`；先合者=fast-lane watcher；带 check-node-kind-switch 的运行仍待观察
- 决策者 D-1229-85 的修复（`facf46ecd1`，读编译树的检查改到编译刚完、放位前跑）已进 integration：`06e8d02f54e6`（07:14:03）→ `c2234dbe6f`（07:19:15）；后 seat-1 重并空合并 `33d4bcd2e20d`（树同 `a8f82fd7f2ab`）。**先合者不是席位而是 fast-lane watcher**（pid 67352，`scripts/fast-lane.mjs --seat fast-lane --watch`，自动合 fsh-dev），不是 2 号位（2 号位在跑 390）。
- **头一趟带 `check-node-kind-switch` 的运行还没看到**：批次 AW 的最小运行没带 `-Check`（`slotCheckList` 空），所以没跑；等下一趟正常批或点名带该检查的车道；到时记占位多久、那几行检查结果是否照常出现在汇总里，回报决策者。

## 2026-12-29T07:34+08:00 D-1229-87：不等换底，用含 bdebf77f7b 的工具 + -Path 跑自己的树；先由 lane-prl-each 试一趟
- 决策者（07:30）：**仍有 4 条车道在排编译位、最久 15 分钟**——各车道用的是自己树里的旧工具，编完仍占着位跑测试。**不用等换底**：从下一趟起用**已含 `bdebf77f7b` 的那份 `camel-remote.ps1`（合并位或主线尖的检出）加 `-Path` 指向自己的树**来跑，马上能编完放位；**先由一条车道试一趟**，确认读的是自己的树和提交、检查结果行照常出现，再告诉其余车道；若 `-Path` 这样用不成，贴报错原文；**在跑的不要停**。
- 我：已派 **lane-prl-each** 试（其下一趟 `-Changed`）：`pwsh -NoProfile -File "D:\Projects\Camel-wt\docs\internal\tools\camel-remote.ps1" -Path "D:\Projects\Camel-wt\prl-each" -Build release -Changed -Tier fast -Check …`（备选 `merge-seat-1` 检出；两份检出都含修复：docs 尖含 `33d4bcd2e20d` 内容，merge-seat-1 检出于 `33d4bcd2e20d`）；要它贴：读自己的树/提交原文、`check-node-kind-switch` 等检查结果行是否照常进汇总、编译位拿到→放出时长与放位时测试是否已起、-Path 报错原文（若有）。成功即广播其余车道。
- **07:32:47 快照**：build 0=tree-debug-info（390，保留位）、1=agree-red（1090，07:28:41 起）、2=fn-values（1115，07:30:34）、3=fn-values-r2（1024，07:29:36）；test 1=debug-assertions（1098 中间读数）、2=call-record（1106，07:31:43）；队列已消化。带 `check-node-kind-switch` 的一趟仍未出现（prl-each 试跑即第一趟）。

## 2026-12-29T14:50+08:00 D-1229-119：878 形状定死并由 lane-rule-engine-b（1126 交回后）接
- 决策者答：**878 由协调者派，下一条空车道就接，不再往后排**。**形状定死**：起跑、合表、比上一份全放**一个独立小脚本**；`promote.mjs` 只在发布成功后调它一句，它起不来只记一行、不影响发布；「满 20h」从已落 daily-all 记录**文件名与其中时间**读，**不另存状态**；读红表/比新增**复用 `slow-reds.mjs`、`known-reds` 现成函数**，不另写解析；**11 条 profile 用例也由它在后面点名跑**；上报缺席：30 小时无新记录提醒，提醒读同一判据。今天整树与 1029 裁 A 都同意。
- **卡面已改**（do 200 字 / done 186 字）：do="promote 发布后调一句独立小脚本（失败记一行）：满 20h（读已落 daily-all 记录名与时间、不存状态）在发布提交起整树 slow（无 stress、并发 16、D-1216-30、11 条 profile 跟后）；截断剩项隔趟 -Jobs 16 点名补、两趟合表、剩的逐名录；落表/比新增用 slow-reds.mjs、known-reds 现成函数；30h 无新记录提醒读同一判据。"
- **派 lane-rule-engine-b**：1126 交回后立刻接（枝 `lane/C-1216-878-daily-slow-auto`，worktree count-mode），不另等空位；已把形状与判据发它（今天 seat-2 手动起的 935fe06ca0 落表后脚本要认得出、11 条 profile 跟后）。

## 2026-12-29T15:40+08:00 878 代码/自测全绿（`7ff421ccf59a`）；不换底、两趟真读数等新会话
- lane-rule-engine-b：枝 `lane/C-1216-878-daily-slow-auto@7ff421ccf59a`（树净）；promote publish 46/46、daily-all 24/24、slow-reds 29/29、插件 13/13、self-check 11 files/0 failed、guards 0/0、AST 0 stale、traces 0、doc-links 0、internal 299 files/84983 lines；merge-tree 对 `e446edeb19` rc=0。**裁**：① 不换底——留 `7ff421ccf59a` 作 pin；批 28 pin 时按当刻尖核 merge-tree（现 rc=0；若当刻落后 >100 或有冲突再换底并重跑必要自测）。② 今日 `935fe06ca0` 的整树两趟真读数**等新会话**：先由新会话补完今天整树第二趟（cappedRows 525 名）＋合表＋落 `2026-12-29-daily-all-935fe06ca0-*` 记录，878 再据该记录做/补读数；**现在不起**。收尾期间待命。；**新卡 C-1216-1136**（tools）：取消路径未清 host checkout 的 `out/latest` 符号链接（run `44776-20261229150038`、`736-20261229152324` 取消后仍在）→ 下次 `-NoBuild` 走 mtime 守卫 exit=4；取消时按正常退出清（只 unlink、retained 不动）；自测覆盖。另：runner 的 `-Entry` 只过滤不改序（`run-tests.mjs#executePlans` 按 plan/test 序），串行用例（`parallel=false`、要全宽许可）排在 -Entry 里会队头卡死全队——属元层（决策者侧），已报。

## 2026-12-29T19:15+08:00 关卡 C-1216-878（93baa30a91）：快车道落 93baa30a91f0（lane/C-1216-878-daily-slow-auto @b6dddd07e043，no compile，第二父 78db72a1ba）

## 2026-12-29T23:15+08:00 C-1216-1136 交回（lane-p6-audit；枝 25134fda77，底 0705a42fa9）
- 2 文件 +165/-4：camel-remote.ps1（guard 加 orphan_drop_out_link；run 顶写 note、两处建链写 note、orphan_watch/orphan_end/-Cancel 两分支四处清；只 unlink 符号链接不动 target/retained）+ 测试；树净；merge-tree 对 bef9111650 rc=0。
- 复现（改前）：取消残留 out/latest → 下一 -NoBuild exit 4（-NoBuild refused: ... newer than out/latest/bin/camel, state=build-not-requested）。修后：取消 run 61004_n3nt 清链接（kept 在、scratch/锁清、exit 10）；紧接正常 -NoBuild run 65984_ylu5 无拒绝、check-doc-links exit 0、RUN_EXIT=0、TREE_STATE=clean、out/ 无 latest。
- 自测 51 检 2 失败皆既有计时用例（I i_gone 已知基线、A 负载下 4.2–5.0 s vs 6 s 窗口，隔离 3/3 过；未改既有用例/窗口）；run-script 33/0、retained-install 37/0、args 183/0、run 81/0、attach 18/0；guards 0、traces 0、diff-check 净。
- 改运行链路 → fast-lane 批推前在合并树跑不带计划最小运行（按 lane 四点清单核）。
## 2026-12-29T23:32+08:00 关卡 C-1216-1136（22c86bd8cb）：快车道落 22c86bd8cb（与 1147，no compile）：camel-remote guard/取消/早退清 out/latest 残留符号链接（只 unlink 链接、不动 target/retained）；自测 51 检 2 失败皆既有计时用例；合并树最小运行 RUN_EXIT=0/TREE_STATE clean、out/ 无 latest、安装仍在、无 -NoBuild refused；19 条 camel-remote 自检 exit 0。

## 2026-12-30T03:23+08:00 关卡 C-1216-1173（3ad13035d1）：ccache 报告两行点名缓存目录（版本行 cache $CCACHE_DIR、build 后行 (cache …)）+ 注释，无中间档、阈值不动；自测 22/23 .ps1+2 .mjs（1 条既有 pwsh 7.7 Int64 失败）、最小运行 CAMEL_REMOTE_EXIT=0；快车道落 3ad13035d192。

## 2026-12-30T03:28+08:00 关卡 C-1216-1173（快车道落 3ad13035d192）
- 两处 print 点名 ccache 目录：版本行 `ccache: …, cache $CCACHE_DIR, bound $CCACHE_MAXSIZE`；build 后行 `ccache after build (cache ${CCACHE_DIR:-}): …`；+6/−3 一文件，无中间档、阈值不动。自测 22/23 .ps1 + 2 .mjs（1 条既有 pwsh 7.7 `ConvertFrom-Json` Int64 失败，5.1 下 68/0）；最小运行 `CAMEL_REMOTE_EXIT=0`、`[camel-remote] ccache: ccache version 4.5.1, cache /home/zjwei/.cache/ccache-camel, bound 20G`；自测/最小运行在合并树上重跑全绿（`check-tail 68 s`）；快车道 `3ad13035d192`。真实缓存 91.12%（裸 `ccache -s` 读默认缓存 3.55% 是量错）。

## 2026-12-30T03:42+08:00 1171 交回（删 -AsMerge 与合并选测试读法）→ 快车道
- 枝 `lane/C-1216-1171-remove-as-merge` @ `5d94bcc44dc`，底 `308f20a622`，17 文件 +119/−1082（净 −963）；树净；merge-tree 对 `a5016fb1a7` rc=0（树 `062deb6dd1`，只差 `internal/work/lines/defects/cards.toml`）。
- 删：`camel-remote.ps1` 的 `-AsMerge` 开关/帮助、base+reading-tree 块、`Get-CamelAsMergeBase/Layer/SelectionVerdict/CheckoutDrift/Restore-CamelCheckout/AsMergeArgRefusal` 及 `Get-CamelLayerKey`、只服务它的 `-Entry/-GcMode` 拒绝与 push refspec/注释；`camel-remote-args.ps1` 上列 helper；`scripts/lib/merge-selection.mjs`；`test/tools/as-merge-args.test.mjs`；`runner.mjs` 的 `--as-merge` 解析与选择分支、`asMergeBackends`、`asMerge` 选项、`--relevance-order` 条件。留：`-Changed` 基与快层、`-Plan/-Entry`、`--changed --list`、`--list-backends`、`CAMEL_READING_MODE=merge` 记录机制；`-Kind` 缺省 lane、`-Kind merge` 显式仍可。
- 拒绝：camel-remote `-AsMerge` → 参数绑定「找不到与参数名称 'AsMerge' 匹配的参数」exit 1；runner `--as-merge --list` → stderr「--as-merge was the merge-selection reading, which is gone; …」exit 2、stdout 空（在 --list 短路之前拒）。
- 读数：PS 自测全绿（`camel-remote-args` 154/0、`internal/tools/camel-remote-*.test.ps1` 23 个 + new-worktree + 其余 12 个 internal/tools/*.test.ps1、check-tail 68/0；`hook-integration.test.ps1` 12/4 是尖上既有、相关文件不在本枝 diff）；merge-batch 自测 18/18（61 checks）；node multi-backend-records 6/0、selection-ast-scope 7/0；宿主 selfchecks run `20261230_031340_9012_nonz`：`total 36, pass 35, fail 0, skip 1`；最小运行 run `20261230_030716_50000_h5vn` exit 0；guards/plan-fields/plan-dir-markers/doc-links/traces 全 0；规则 29 逐条列出、30 n/a。
- 处置：工具/测试批 → 快车道（含 `camel-remote.ps1`，合并树上跑一次不带计划的最小运行再推）。

## 2026-12-30T03:59+08:00 关卡 C-1216-1171（3e7a572763）：删 -AsMerge 开关/选读法/merge-selection.mjs 与自测；-Changed/-Plan/-Entry 照常，--as-merge 按名拒（runner exit 2）；自测全绿、合并树最小运行 exit 0；快车道落 3e7a572763。

## 2026-12-30T04:04+08:00 1171 落 3e7a572763（快车道）；fsh-dev（D-1230-27）落 16daa4b565；卡关
- **1171**（merge-seat-2，快车道，`--no-build --atomic --push`）：落 **`3e7a572763`**（base `83b140845a`；推中尖移到 `16daa4b565`，`the tip moved … 12 new commit(s) touch no build input`；merged 1：`lane/C-1216-1171-remove-as-merge` 17c3e2cbaccf；builds 0、0.0 s、total 514.4 s、pushed yes；`is-ancestor 5d94bcc44dc` rc=0；树净）。moved-entries 9058→9057：−`tools.selfchecks/selfchecks.as_merge_args`（随删的 as-merge-args 用例）；traces 0。自测全绿（camel-remote-args 86 s、run-tests-gate 77 s、camel-remote-install-and-crash 36 s、run-tests-diagnostic-file 80 s…）。**最小运行原文**：`merge-batch: host run on the merged tree: exit 0, the program ended with 0`、`RUN_EXIT=0`、`__CAMEL_REMOTE_EXIT__=0`。**卡 C-1216-1171 关**。注：头两趟没成（03:38 推前被拒→原子复位；03:49 `this tool is stale` 因 merge-batch 自身在 `5646cf3e245b` → detach 到钉的 `83b140845a` 才成）。
- **fsh-dev**（D-1230-27）：**`16daa4b565`**（`Merge the batch built at 2e8caa5f3891: fsh-dev`），含 `f60de03b4e`/`e27ce96821`（`-Changed` 名单按后端算），is-ancestor rc=0；由 fast-lane watcher 落。

## 2026-12-30T10:00+08:00 1174 交回（974ce38eb0）；排批 47 打头
- 枝 `lane/C-1216-1174-build-check` @ `974ce38eb0`（合并 `8b911acc15` 进枝；13 文件；merge-tree vs 8b911 rc0）。`-CompileCheck` 走 `-O0 -DNDEBUG`、工具去 `-O3 -g3`：冷编 59736 exit 0（2118 s，hits 0/misses 990，装 1.2G，990 条 RelWithDebInfo 全 -O0）；402 同层 debug-info 编译 29504 为 1558 s（hits 660/misses 74，装 3.6G）；**热缓存 55448：BUILD_SECONDS=153.5、hits 990/misses 0、装 1.2G**；编译错 26712 exit 1（1055.8 s）；链错 71588 exit 1（1870.6 s）。自测（合并树）：promote 46/0、217/0；args 170/0（25/24 失配原为旧枝缺 `040def3bf9` 的 4 个工具测试文件）。规则 29/30 齐。**批 47 起批前已复跑两份自测在合并树上：promote 46/0、217/0；args 170/0**；并跑 no-plan 最小运行核 `CAMEL_COMPILE_CHECK_ONLY`/stamp/profile。403 将用它并报 `[compile]` 秒数与命中数（DM D-1230-46）。

## 2026-12-30T10:30+08:00 关卡 C-1216-1174（4c0b0e7399）：批 47 落 4c0b0e739915（含 1174 合并 5af9e305c748）；is-ancestor 974ce38eb0 rc=0；-CompileCheck 入 promote，热缓存 153.5 s/1.2G；自测与起批前置全绿。

## 2026-12-30T13:20+08:00 D-1230-67（tools）：开 1215 编译检查改 Release 参数；tools 席位恢复（747 已关，pause 清空）
- 决策者稿：发布测试里的编译检查（-CompileCheck）用 -O0，与别的构建对不上缓存；RelWithDebInfo 改用与 Release 完全相同的编译参数（-O3 -DNDEBUG、无调试信息、模块与工具目标同），只差 CAMEL_PROFILE_BUILD；CMakeLists.txt 75–79/351、libcamel_tool.cmake、camel_module.cmake 与配置名目录/依赖头路径一并量；检查排主体构建之后；判据：同提交先 Release 再检查，报 BUILD_CCACHE hits/misses 与秒数（目标未命中 ~50、三分钟内）；自测钉参同改；测量用 profile 不改；走工具快车道赶 405。1215 开卡，交 lane-tools（工作树 rules-actions，枝 lane/C-1216-1215-compile-check-release-params）。

## 2026-12-30T13:57+08:00 报点（06:00 UTC）
- **1215**（编译检查参数 Release 化）仍未开工：团队 16 人满、常驻线优先（1217 排最前，1215 次之，均在 1206/1211 前）；计划 lane-loop-delivery 在 1199 交回后接（枝 `lane/C-1216-1215-compile-check-release-params`，树 `tidy-775`）。tools 线现 0/1 条车道（插件提醒）。
- **D-1230-69** 只读统计进行中：本机 `run-registry.jsonl` 只保留最近 300 条（今天 06:59 起，`KeepRuns=300`）；12-26..29 需从 `D:\Temp` 下各运行日志重建（合并位日志完整 01:53 起；车道日志散落）；host 负载用只读快照（13:47:37：load 1m 78.18，全体 12348 线程/63 R/1 D/2341% CPU；我方 zjwei 335 线程/22 R/643% CPU，其他用户 41 R/1698% CPU；不写账号名）。

## 2026-12-30T18:00+08:00 报点（10:00 UTC）
- **1215**（lane-loop-delivery）：run `42500` exit 0、BUILD_CCACHE **0 hits/991 misses**、BUILD_SECONDS 2262.3；**根因**：`-DCMAKE_INTDIR=\"Release\"`/`\"RelWithDebInfo\"` 触发 `-Winvalid-pp-token` 警告文本 + `-MT`/`-o` 配置目录都进 ccache key → **Release 与 RelWithDebInfo 永不共享条目**（405 的 384 hits 是 check-vs-check 旧条目）；**D-1230-109 认 B**：检查改 Release 配置 + `CAMEL_PROFILE_BUILD=1`，**前提**：检查用自己的构建目录（或跑完作废槽里 Release 对象）、自测钉「检查后接普通 Release，装的二进制无 profile 宏」、检查产物不安装不留存、测量 profile 不动；改 `scripts/profile.js`/`CMakeLists.txt`/`collect-out`/自测，同 `d938` 底 amend 重跑。

## 2026-12-30T19:08+08:00 关卡 C-1216-1215（69e4bef49a）：批 59 落点 69e4bef49a03（pin e82a05dcefd0）

## 2026-12-30T19:20+08:00 清理：已落/被替代的车道枝删除（批 57/58/59 落定后；删前核对已合入 origin/integration 或无树占用）
- 删：lane/C-1216-1155-clock-donor（23be5ac6d3，旧枝、被 resource-rules 替代；120 分钟提醒对象）、1155-resource-rules（de2a85c5ea）、1159-call-choice（3c1413cf5b）、1204-math-jvp-rules（cb6000c00d）、1210-loop-stream-count-leaks（e6de5f2378）、1215-compile-check-release-params（e82a05dcef）、1223-opt-switch（26d21b37ae）、1232-graph-names（e506f15e55）。
- 未动：1217-probe-*（待 1217 交回后清）、1227-benchmarks（未落）、1228、850、1219 等未合枝。


## 2026-12-30T19:55+08:00 补位（1236）
- **C-1216-1236（tools）预派**：lane-nvm-residual 交 1213 后接、或 lane-fact-layer 交 1217 第二段后接（谁先空谁接）；新枝 `lane/C-1216-1236-…` 从届时尖；卡面：四处测试自起 camel 缓存目录→源旁 `__cmc__`、默认指 `CAMEL_TEST_TMPDIR`、LSP 无缓存参数另查。
- 常驻线 tools 0/1 已空 1 小时 30 分；补位次序 1221（已派 kernel-tidy）→1236→1227→1220。

## 2026-12-30T20:08+08:00 1236 开工
- **1236（tools）交 lane-nvm-residual**（1213 交回后）：新枝 `lane/C-1216-1236-…` 从 `e7530d49a2`、自绑 C-1216-1236；分段打算：A 读四处与 `CAMEL_TEST_TMPDIR` 定义处（cppexec/run.py 六个启动、debugger/client.mjs 三个 start、lsp/client.mjs、transformer_training_step.py 空 cache_root；确认带显式缓存参数的不动、run-tests 如何注入默认 tmpdir）；B 改四处默认指到 `CAMEL_TEST_TMPDIR`（派生每用例独立子目录、不落源旁 `__cmc__`；`dap_cache_origins` 显式说明源旁缓存处；LSP 无缓存参数→查清另报、不顺手改语义）；C 验证：-Changed（四处涉及计划）后 `test/` 下 `__cmc__` 计数 0；树净/底/尖/merge-tree、规则 29/30。

## 2026-12-30T20:30+08:00 1236 与 1243
- **1236** 计划收下（lane-nvm-residual）：A cppexec/run.py 七处（`default_cache_args`，env 非空才加，插入 `[CAMEL]` 后；已有 `--cache-dir`/`--no-cache` 原样）；B debugger client 三处 `cacheArgs` + `dap_cache_origins` 显式 `cache:'source'`；C 只报不动（LSP 无开关→**C-1216-1243**）；D transformer_training_step.py 基上已合规（env 未设保持旧行为）。验证：`-Changed` 四处 7 计划 + `test/**/__cmc__` 计数口径。构建排 1230 step4 后。

## 2026-12-30T20:35+08:00 1236 整建（工具装被回收）
- **1236**（lane-nvm-residual）改完提交：`lane/C-1216-1236-test-cache-dirs` 新尖 `04298a6aaf4`（父 e7530d49a2，3 文件 +66/−15，树净）：A `cache_arguments` + cppexec 7 处 `[CAMEL]`；B `cacheArguments` + debugger client 三处 start（模式词后、`options.args` 前）、`dap_cache_origins` 显式 `cache:'source'`；D 不动；C 归 1243。`-NoBuild` 没跑成：`tools-buildcheck` 的 `out/latest/bin/camel` 被回收（`RUN_EXIT=2`，不算红）→ **准它整建**（409 已收场、1219 未到构建）；**② 的 slow 点名 `-Entry` 读已准**（规则 27 允许的点名口径）。

## 2026-12-30T21:10+08:00 1236 交回
- **1236 交回**（lane-nvm-residual；枝 `lane/C-1216-1236-test-cache-dirs` @ `04298a6aaf4`，底 `e7530d49a2`，3 文件 +66/−15，树净；merge-tree 对 `bf3571e0ef` `f76b871283f9…` rc=0）：`-Changed` fast 四后端 `18/18`、`[NEW] 0`；点名 slow 10 条 8 过 2 红（`every_fault_program_says_what_fvm_says` 旧慢红；`agree_with_fvm` 基上新慢红 → C-1216-1247）；③ `http_gateway` 1/1；`__cmc__` 0；C 归 1243；D 未动。**pin `04298a6aaf4`，merge-batch 判 no compile 则快车道，否则批 61**。

## 2026-12-30T20:58+08:00 关卡 C-1216-1236（6b68bcafbb）：测试工具缓存目录：run.py/client.mjs 三处 cache-dir 可配；-Changed 18/18、__cmc__ 0

## 2026-12-30T21:55+08:00 C-1216-1243 派 lane-moved-witness（camel-ls 缓存根/开关）
- 1243（`do`：camel-ls 分析用户源时把 `__cmc__/<stem>.cmc` 写源旁、无 `--cache-dir`/`--no-cache`；给最小开关）派给刚交回 1247 的空闲 lane-moved-witness：枝 `lane/C-1216-1243-lsp-cache-dir`；先只读方案（字段/开关名/默认值——默认不写源旁、既有 lsp 用例不改期望；调用点；用例与点名计划；camel-ls 自身读数），我过一眼再动。

## 2026-12-30T22:36+08:00 重启前交接快照（tools）
- **1243** `lane-moved-witness`：`lane/C-1216-1243-lsp-cache @ 5a87dccba0`（底 84e3；`cmake/components.json` lang-server uses += camel-cli，guard 0 findings，amend 后尖）；重编+`lsp.plan -Tier all`+点名 `compile.diag_options`/`lsp.code_and_related`+`-Changed`（会选 smoke/linear/para/modules）中；docs `docsgen/1243-lsp-cache @ fe4126cc73`（`docs/editor-support.{cn,en}.md`）已交，等落点合。
- **内存/重启空当**：DSH 堆 22.6/31.4 GB（72%）；410 判词已出（22:35 发布）、批 62 在编（22:31 起）——**批 62 落点后、批 63 起前为重启空当**。

## 2026-12-30T23:38+08:00 收工前记录（tools）
- **1243 交回并 pin 批 63**（lane-moved-witness；`lane/C-1216-1243-lsp-cache-dir @ ebdaa284fd`，底 `d42ea3eb5f`，8 文件 +231/−15）：`-Changed -ChangedBase d42ea3eb5f` 3667/2115/16/1536、NEW 0（16 红全 410 表内）、RUN_EXIT=1；点名 `compile.diag_options/lsp.code_and_related` 1/1 PASS、`__cmc__` 检查、tree clean；`--cache-dir` 默认开、`--no-cache` 优先、`--cache-root-only` 例外，server 子进程同开关；client.mjs 默认 cache-dir、cache.test 20 检查；docs `docsgen/1243-lsp-cache @ fe4126cc73` 已由我 `6fe9bdfb99` 并入 `a526bc7391`。merge-tree 对 a526 `7ec49b2fa1bc`。
- **D-159 归因**（merge-seat-1 只读，23:05–23:09）：槽位排队，不是 ssh/GPU/算量——车道测试槽只有 2（test-1/2），test-0 留给 `-Reserved`（merge/promotion/bisect）；22:36–23:05 被 daily-all 慢层整树（30 min）与 1249 `--Changed`（29 min）占满；其余 run 编完在 `queue-test-lane` 等（0% CPU）；23:04 排 9 张→23:07 4→23:08 3；宿主 32 核 load 19.8–47.2；我们只有 3 个 camel ~100%（tree 慢层 --jobs 16 均 4.75 核，`gc_pacing.churn_prl` 522.84 s）。**D-1230-160：车道槽 2→4 + 1 保留**（DM 走快车道改 `camel-remote`/`host-slots`；fsh-dev 枝 `1dfc7c1f8c`：`last_slot_of()` test→4、其它→3，`held()` 用 `seq 0 $(last_slot_of k)`）。
- **收工 CI**：`gh workflow run ci.yml --ref develop` on develop@`84e3abcefc` → **run 52782055380**（23:35+08；https://github.com/OpenCML/Camel/actions/runs/52782055380）；merge-seat-2 只读盯到出数，结论与红名报我、红逐条进红表或开卡。
- **fsh-dev 快车道红（D-1230-162/163）**：候选 `camel-sha-3ca195453fad`（fsh-dev@e35e22ca2e 合到 a526bc7391）的 checks 里 `host-slots` 自测 20 项 1 红 `FAIL the waiting line names the run, its plan and its age`（`check=host-slots-tail exit=1 lines=21`；其余 19 ok；check-doc-links 绿；run `20261230_232132_31784_y6f8`，宿主日志 `~/camel-work/.remote-runs/20261230-232148-1551104.out`）；DM 定：自测本身等 2 秒太短，已改读到为止（≤30 秒、读不到打实际说的话）并推 fsh-dev 新尖，快车道自愈；再红贴 "the writer said" 行。

## 2026-12-30T23:51+08:00 关卡 C-1216-1243（ebdaa284fd）：落批 63（T=67fc5a6af9，枝尖 ebdaa284fd）：LSP --cache-dir 默认开（--cache-root-only 例外）、server 子进程同开关、cache.test 20 检查；-Changed 3667/2115/16/1536 NEW 0（16 红全 410 表内）；规则 29 无改、30 一处。

## 2026-12-31T00:03+08:00 重启前交接快照（tools；批 63 已落）
- **当前**：批 63 T=`67fc5a6af9`（1243 落、卡已关）；文档批 `7aa359a68b`（关 1243/1253/1128/1177/1239）；**tools 线现 0 张卡、无绑定车道**（1243 的 lane-moved-witness 已改绑 architecture 1257）。批 64 **按住等负责人重启 DSH，00:40 未重启照常起**（D-1230-167）；各车道长跑命令在宿主，重启后 `-Attach` 接回、不重跑；DSH 堆 26.1/31.4 GB（83%，23:58），负责人找空当重启。
- **daily-all（归决策者修）**：410 后 22:36 自动起，slow-1 整树 slow 层 58 红 → `scripts/daily-all.mjs` L326-333 要求 exit 0 而抛错、写表/建 record 前 exit 2，记录没落；**保留 run `20261230_223609_30912_6e17` 的 summary.json 与红表别清**，决策者修好后直接拿它补今天的记录、不重跑（D-1230-167）；原件 `D:\Temp\merge-seat-2\forensic-report-1230.md`。
- **host-slots（D-166 取证，merge-seat-2）**：`writer-e.err` 非空 124 B `(holder not named)`；日志无 "the writer said" 是 `st_check` 吞了整条检查输出（L787-796）；根因=旧 `install_reader_owners` 根为外层 run 壳，`6b56669fb3` 修；修正版自测 20/20 绿（17.9 s）、候选 `88e17305bc` 1 红；23:42:50 run（尖 aee13a9a07）已绿。**宿主已按 `7aa359a68b` install：host-slots `7115210eb209`、camel-run `d404b9f5c9eb`（未变）**；`host-slots status` 新布局 test-0 保留 + test-1..4 四槽。
- **CI run 52782055380**（develop@84e3，23:35 起）：merge-seat-2 只读盯；23:57 时 3 leg Build and test 运行中，ASan/UBSan、linux-x64-nojit queued；出数进报告/卡。


## 2026-12-31T00:15+08:00 关卡 C-1216-1258（6c83187402）：记录落 integration 6c831874021d（2026-12-30-daily-all-84e3abcefc.record.json + -reds.tsv 58 行 = reds.txt 58/58；较 12-29 新增 8、转绿 10）；先 --no-land 核表再正式落；原件未动；树净。

## 2026-12-31 00:32 协调者（重启交接更新；接 00:04 快照，若重启照此续）
- **411 已发布**：develop=`7aa359a68b`、tag `promotion/411`、record 枝 `record/promotion-411-7aa359a68bc6`（record `d2a2fca168c4` + durations `38cad6f4c9c6`）、records 落 integration `b4cf26cafeb5`；3 条 new red 由 12-30 卡表认领（`autodiff.int_array_state_last.{nvm,fvm}`→C-1216-1260、`registry.no_env_switches`→C-1216-1259）；发布后 daily-all 记 `not due`（记录 1.2 h < 20 h，没白跑）。
- **12-30 daily-all 记录**：`2026-12-30-daily-all-84e3abcefc`（reds 58 行 = reds.txt 58/58；较 12-29 的 60 行新增 8、转绿 10；落 `6c831874021d`）；C-1216-1258 已关；8 条新慢红复核卡 C-1216-1264（tools，lane-rule-engine-b：安静宿主点名复跑，分 load 噪声/真红、核已有卡）。
- **现尖（docs 批后）**：`cd62cd5d47` = `b4cf26cafe` + 1262/1263/1265/1266 四卡（**没有 12-31 promotion-reds-cards.tsv**；411 起算用 `promotion/411` 与 12-30 卡表）。
- **新卡与派工**：C-1216-1261→lane-loop-delivery（T 上 4 页文档片段编译 Invariant Violation；**根因=1248-P1 `0221fcacd8`**，`builder_support.h(236) linkNodes`；等 kernel-tidy 核 P2a 是否已修，不混 1260）；C-1216-1260→lane-moved-witness（1177 `4a57b807ae`/`b49e86a7ac` 后 autodiff 两条 new red；先判期望更新/回归）；C-1216-1259→lane-exec-unify（去 `test/passes/test/plan_refs.cpp` 的 `CAMEL_PLAN_ROWS` env 读，不动 LEDGER）；**C-1216-1262 / C-1216-1263→lane-p6-audit**（D-1231-2：先一类一笔 1262，再四 1263，排 C-1216-1218 前；先收尾 1233 交回；只动 `slot_rows.cpp`/`slot_check.cpp`，fuse 写后端不重文件）；C-1216-1265（module-cache）/C-1216-1266（defects）排队等空位；C-1216-1264→lane-rule-engine-b。
- **批 64 待起**（等重启或 00:40）：pin = C-1216-1257 `351970ad53`（lane/C-1216-1257-stdlib-example）、C-1216-1252 `f775dd6835`（lane/C-1216-1252-subscript-element-type）、C-1216-1241 `07ad971f3a`（lane/C-1216-1241-opt-reds）、C-1216-1248-P2a `9149a3bd7a`（lane/C-1216-1248-compile-path-p2a）、C-1216-1214 `bed5985d88`（lane/C-1216-1214-with-args-enter）、C-1216-1249 `772aa04d30`（lane/C-1216-1249-header-stage3，已换底到 `6c83`，待交回确认）、C-1216-1220 `e902bc4612`（lane/C-1216-1220-cache-loaders，待交回）。P3 `c7e7a3d99d` 等 P2a 落点再换底；1154 仍 WIP1 `0f748e1288`（已催继续 iii）。
- 进行中：1233（p6）、850-② step2（graph-fuse，已催继续、边做边提交）、1250（prl-each）、1251（call-record）、1255（fmt）、1225（stream-s3-fuse）、1249/1220 交回在途。
- 本地已合 develop 的枝清掉 30 条（merged 9 ≤ 20）；CI run 52782055380 linux-x64、win-x64 两腿红，红名归属待 merge-seat-2 抓。

## 2026-12-31T02:00+08:00 1271 裁 B（不等 1262）；卡面 done 改
- 1262 未进批 65（1233 交互待修 + 重读）→ 1271 不等它：落点 `429e51cddd` 后换底，取 `-Changed` 对 412 表、plan_refs 4/4 + TREE clean、**`-Check plan-slots` 真读数**（修后 regex 真覆盖 spread 列；旧表债 12 条应现形，不是 1271 缺陷；silent 0；1262 落点后同检查 +62→1263）；交回 pin 批 66。卡面 done 由「0 failed/silent」改为「有真检查、failed 逐类列出、silent 0；既有 12 条→1263 表债」。
## 2026-12-31T03:34+08:00 关卡 C-1216-1271（5cb76974b5）：批 66 落（merge 5cb76974b5）：checker-cache-dir；0 new 对 412；check-plan-slots 适配 plan_refs spread 列。

## 2026-12-31T03:36+08:00 关卡 C-1216-1270（8a3a3ac39b）：单条小车落（merge 8a3a3ac39b，基 c30d5bf817）：slow/milestone 期望与 runner pin、verifyOps 计数、规则 29 单列；-Changed 对 412 表 0 new；merge-tree 无冲突；builds 0（只改 test，5 文件 +40/−31）。

## 2026-12-31T04:02+08:00 不做 C-1216-1264：复核已于 01:00 交回：12-30 daily-all 8 条新慢红逐条点名复跑并分清，开 1270、1272 两卡且均已合入；卡未删，现关卡（不需要代码落点）。

## 2026-12-31T04:35+08:00 DSH 堆观测（C-1216-1290）：停步/结束会话后回落；04:12–04:35 一轮与 02:12 对照
- **04:12–04:35 一轮**：DSH JS 堆 28.0/31.4 GB（04:22，89%）→ 26.0（04:27，83%）→ **25.5（04:32，81%）**；node ws 26.51 → 25.44 → 25.5 GB；期间车道停手/Idle、宿主 0 unfinished / panel 0 running、load 21 → 11。
- **02:12–02:13 对照**（卡面所记）：WIP 提交并停步的会话结束后 JS 堆 94%（29.5/31.4）→ 73%（23.0/31.4 GB）、node ws 29.5 → 23.9 GB。
- **判据**：结束/停步会话后 heap 回落 → 说明结束闲置会话能放内存，供是否定期结束闲置会话参考。
- 只记观测；不改 DSH/工具；无代码。卡未删（仍开）。

## 2026-12-31T04:50+08:00 关卡 C-1216-1290（f2768e0446）：落快车道（合并 f2768e0446be，integration cbe189d7276b）；tools/history.md 记 04:12–04:35 DSH 堆 28.0→26.0→25.5 观测

## 2026-12-31T05:34+08:00 C-1216-1302 会话结束与 DSH 堆观察（D-1231-43/44/45/46）
- 交回/停步车道结束旧会话、解绑（实际有行 3 条：exec-unify 1298 / stream-s3-fuse 1273 / fact-layer 1300）；WIP 留本地 lane 枝（曾按 D-1231-43 推 7 条 `wip/C-1216-*`，收到 D-1231-44 更正后删，D-1231-46 核过接受；本地 7 条提交在）。
- 堆：插件 05:12 27.8 → 05:17 26.3 → 05:22 **26.4/31.4（84%）**；node 工作集 05:22:57 26.29 → 05:23:14 26.38 GB。**结束会话能放内存**（1288 会话结束 27.8→26.3）；**解绑只改记账不放内存**（3 条解绑前后 ws 只噪声）。
- **Team 名册上限 16 已满**：`dsh-experimental-agent-team` DEFAULT_MAX_MEMBERS=16、member 账不可移除、无移除工具 → `spawn_teammate` 拒 `Team member limit 16 reached`；不改 maxMembers、不催重启，下一张卡用旧会话、优先历史最短（压缩分量：merge-seat-1 37→merge-seat-2 43；车道 1286 107、1154 115、1269 115、1303/tools 117、1288 125、1276/1300 126、1298 127、1275 129、850 131、1295 132、1263 136、1273 140；最长的 1273/1263/1295/850/1275/1298 不再给新卡）。
- 远端 `wip/release-0-3-0-*` 两条是负责人自己的（Zhenjie Wei，提交 12-06 / 12-20），不是今晚车道推的，不动。

## 2026-12-31T05:52+08:00 关卡 C-1216-1302（ca0ff209db）：结束交回且不复用的会话能放内存（27.8→26.3）；解绑只改记账不放内存；读数与判据进 tools/history

## 2026-12-31T05:52+08:00 关卡 C-1216-1303（ca0ff209db）：只读清单交回：33 树/29 lane 枝/15 wip 枝/408 标签/1 孤儿已退；可回收清单与风险进 tools/history

## 2026-12-31T05:52+08:00 1303/1302 交回（只读清单与堆观察）
- 清单 `D:\Temp\lane-tools-clean\inventory.md`（216 行）+ `heap-observation.md`（23 行）+ raw/脚本；33 树全净 62.7 GB（主检出 22.6；lane 12 树 29.9；detached 14 树 7.9 其中 tidy-775 1.3G、debug-assertions 2.6G、fn-values 0.9G；gate 3 树 2.0；G: 2 树 0.2）；lane/* 29 条：已合 4、空枝 1（1289 账实不一致）、本卡 1、在跑 2（1263/850）、交回待批 4（1154/1275/1286/1288）、停步 WIP 5（1269/1273/1295/1298/1300）、无树卡开 4（1193 最老 6h+/1225/1265/1279）、旧尝试 2、卡关 6；wip/* 15 全未合无树（最老 12-20、最新 wip/850-B）；标签 408（promotion 281、v* 98、archive 18、parked 6、wip 3、其他 2）。
- 进程（05:34 快照）：cmdline 含 Camel-wt 13（node 7+pwsh 6）；孤儿仅 PID 41128（tangent-tuple 活 run，06:05 已自退，未杀）；fast-lane watcher PID 40320（15.4h 活守卫，不杀）；无要杀遗留。
- 占用：构建机 / 95%（余 97G）：retained 23G/29 项、camel-work 114G（readings 34–35G/2907 项、29 检出 ~25G、Camel.git 833M）、.cache 25G（ccache 7.6G）；D:\Temp 34529 项（camel-* 2700、TCD 391、camel-gate-state 3.3G）；本机 D 余 50G、C 余 151G、G 余 514G；`D:\Temp\c1250` 80M（本车道 1250 旧探针，可清）。
- 可回收时序：A 构建机（陈旧 readings→retained→ccache）→ B 本机 detached 空闲池树（先池工具释放，别 rm）→ C 占树停者（属各 lane，未动）→ D 枝（已合 4 可删；wip/旧尝试/卡关先 archive-tag 再删；交回/停步不动）→ E 标签 → F `D:\Temp\c1250`、camel-tools → G 主检出 ff；风险：先清树再删枝、未合枝会丢提交、树可能被借、孤儿≠可杀。
- 1302：结束已交回且不复用会话放内存（1288 后 27.8→26.3，05:12→05:17；05:22 26.4）；解绑只改记账不放内存（26.29→26.38）；判据进 heap-observation.md。

## 2026-12-31T06:25+08:00 关卡 C-1216-1308（66a90b5029）：只读：上限 20 GiB 在 camel-remote.ps1::readings_cap L6027（每 run 跑），压不回因受保护内容自身 >20 GiB：被 tracked 引用的失败读数 448 个/23.4 GB 整目录保留（主因），6h 内年轻 546 个/10.5 GB；清单见 D:\Temp\lane-tools-clean\readings-cap.md；未删

## 2026-12-31T06:26+08:00 C-1216-1308 交回（只读报告 `D:\Temp\lane-tools-clean\readings-cap.md`；未删；关卡）
- 上限在 `internal/tools/camel-remote.ps1::readings_cap()` L6027，默认 20480 MB（`CAMEL_READINGS_CAP_MB`），**每次 run 结尾都跑**（L8501），不是没跑；`-CleanupOnly` 与半日自动清理不调它（只有 2 天规则的 `reclaim_readings`）。
- 压不回 20 GiB 的原因：**受保护内容本身 >20 GiB**（06:02–06:09：.readings 34.3–35.1 GB）：
  - **被 tracked 文件引用的失败读数 448 个 / 23.4 GB，整目录保留**（地图 1,478 名，比 12-29 的 ~719 翻倍；445 个 >6h = 22.76 GB）——主因，单这一项 >20 GiB；
  - 6h 内年轻未引用 546 个 / 10.5 GB（到龄后每次 cap 会收；夜跑高峰必然超限）；
  - 被引用成功 206 个 / 0.38 GB（已 trim）；`.keep` 86 个 / 0.35 GB（`.size` newest=2100 年→永不“到龄”；785 遗留）；`.tar.gz` 86 个 / 0.09 GB（不计数）；未引用已到龄 8 个 / 0.59 GB（下次 cap 收）；检出 `test/results/log` ~0.84 GB。
- 半日自动清理 policy `apply:false`（report-only，host sweep 记 `skipped: report-only`）；state 12-30 23:32 一跑，host 101 GB / local 51.7 GB 都没到 40 GB 告警线。
- 其他：host `/` 95% 满余 94–95 GB；`~/camel-work` 118.1 GB（`.slots` 49.0、`.readings` 34.3、`.tmp` 17.1、31 检出 ~16.5、Camel.git 0.55、tree 0.60）；`~/retained` 23.9 GB/32；`~/.cache` 25.4 GB（ccache-camel 8.0 GB）；`/tmp` 33.3 GB。
- 地板：只靠现有规则 ≈24.5 GB，**到不了 20 GiB**；要到只能改规则/人工点名（调小 `CAMEL_READINGS_YOUNG_MIN`、把引用失败读数点名移出/归档 ~5 GB、或改「失败整目录保留」）。**不删，转决策者。**
- 另记异常（未动）：86 个 `.keep`+86 个 `.tar.gz` 为 785 旧趟遗留；cleanup.log 06:02:00/06:02:07 同目录各删一次（两个 run 并发跑 cap，rm 幂等）。
- **C-1216-1307（接着做）**：安全档清理清单 `D:\Temp\lane-tools-clean\cleanup-plan.md`：四条条件=dead-and-live-trees 判据①–④（①闲置>6h ②不在 panel.running ③host /proc cwd 与本地 cmdline 无进程 ④不在不动名单）；点名清单脚本 `scripts/host-cleanup-list.sh` 只管 /tmp 与 tmp（本卡四项不在其根下）；动作：`D:\Temp\c1250` 80.1 MB 精确删；ccache `-c`（8.46→≤5.00 GB，不清空）；池树 8 棵**只还位不删**（compile-path-s4、dailyall-1230、debug-assertions、fold-split、fsh-dailyall、lang-cache-dir、base-54b0835336、fn-values）；本地枝 6 条（1250/1275/1290/1294/1296/1303）已合+树空+卡关；1289 不删；不动 tags/readings/retained 等。执行中。

## 2026-12-31T06:32+08:00 关卡 C-1216-1307（3551db8dcd）：照四条条件与点名清单：c1250 80.12 MB 删；构建机 ccache -c 8.46→5.00 GB（不清空）；池树还位 8 棵（free 8→10，未删）；本地枝删 6 条（1250/1275/1290/1294/1296/1303；837→831）；1289 不删；tags/readings/retained 未动

## 2026-12-31T06:40+08:00 C-1216-1307 交回（安全档清理；报告 `D:\Temp\lane-tools-clean\cleanup-report.md`，清单/四条条件 `cleanup-plan.md`；关卡）
- 四条条件=dead-and-live-trees 判据①–④（①闲置>6h ②不在 panel.running ③host /proc cwd 与本地 cmdline 无进程 ④不在不动名单）。
- 动作与前后：本机 D: 余 49.72→49.77 GB；**`D:\Temp\c1250` 80.12 MB 已删**（4,419 文件/526 目录；删前清单 `raw/c1250-manifest.tsv`）。构建机 `/` 余 94→96 GB（06:22→06:30）；**ccache `-c`：8,089→4,787 MB（−3,302 MB）**，统计 8.46→5.00 GB/5.00 GB（99.95%），cleanups 825→841；未 `-C`、未 `-M`。**池：还位 8 棵、一棵未删**（free 8 of 25→10 of 25；池树 4,534.4→4,540.2 MB，+5.8 MB 是 tracked 更新；build/ 保留）：compile-path-s4(73e555ba8e)、dailyall-1230(6c83187402)、debug-assertions(8d35c9fa16)、fold-split(d0cecfcc81)、fsh-dailyall(9992b2ae49)、lang-cache-dir(ebdaa284fd)、base-54b0835336、fn-values（租约过期清了）；现 HEAD 均 `1ccdb18e40`，原 HEAD 已记，`-Reuse -Detach` 可回。**枝：删 6 条**（`camel-remote-cleanup.ps1` 先 plan 再 `-Apply`）：1250@71cb2ae79d、1275@fbce734d13、1290@f400ee7383、1294@74a76878db、1296@a2d95d7189、1303@4c422172a5；本地枝 837→831、staging refs 2,571→2,571；逐条 `show-ref` 确认已无。
- 未动：tags（409，零 tag 命令）、readings（1,266 目录/35.2 GB、`.keep` 86、`.tar.gz` 86 不变）、retained（23,896 MB/32）、`.slots`/`.tmp`/`/tmp`、主检出、G:。
- 未删清单：1289（已合树空但卡开）；1263/1288/1306/1308（有 worktree）；develop/docs-local/docsmerge/seat/merge-2/wip 15 条/其余未合旧枝；header-stage3（4.1h<6h）、tidy-775（1.9h）；merge-seat-1/2、fast-lane/publish；14 棵 busy/leased。tmp-1300-before/after 06:08→06:29 被别人收走（非本卡）。
- 点名脚本 `scripts/host-cleanup-list.sh` 未调用（四项都不在 /tmp、camel-work/tmp 根下）；异常记着未动：`.keep`/`.tar.gz` 785 遗留（349+91 MB）、06:02 并发 cap 重复 rm 账。
- 剩项：1289 卡关后可删；header-stage3 约 08:07、tidy-775 约 10:19 到龄可还位；还位 8 棵≈6 GB 仍在盘上（真删要 free>16 或你/负责人点头）；ccache 更多用 `-C`/`-M`；readings 回不到 20 GiB（地板≈24.5 GB）。**接着做 1318（readings 压缩试压/实现）**。

## 2026-12-31T07:11+08:00 C-1216-1318 第 2 步交回（枝 `lane/C-1216-1318-readings-compress` @ `e6d36ecda8`，底 `11eec5cd2d`；1 笔 6 文件 +649/−44，树净；**等决策者看 diff 后合**）
- 改：`camel-remote.ps1`（cap 打包/侧车/reclaim/usage/读包）、`camel-remote-fetch.ps1`（同名 run 拒绝、读包、清理）、`host-slots.sh`（usage 计包）、`clean-readings.mjs` 未改（注明）；自检三份 `camel-remote-cleanup.test.ps1`（181 checks 0 failed，原 143）、`-fetch`（81 PASS，原 66）、`clean-readings`（43 PASS，原 34）、`host-slots.sh` self-test 21/0（原 20）。
- 规则：先原清理仍超限才打包；只打「被引用+非成功+最后写入>1天」整目录；按 `.size` 大→小、一个一打到 ≤cap 停；`tar -czf <root>/<run>.tar.gz -C <root> <run>`；校验条目/文件数/字节和/链接对 `tar -tzf(v)` 不等/失败 ⇒ 删包、原件不删、打印一行；同名包已存在不动；包写 `<run>.tar.gz.size`=`<du -k>\\t<原目录 newest>`（cap/usage 按侧车计，旧包首次量一次并写侧车）；移除清单先写再 rm；日志 kind=readings-cap-pack；汇总加 `packed N`。
- 读处：`-FetchFile` 先 `<run>/{plan,late,root}` 再 `<run>.tar.gz`（解到 `<workroot>/.tmp/camel-reading-fetch/<run>/`，调用方 scp 后清）；红字先目录、无则只解 `<run>/plan` 到临时选红字再清；`host-slots.sh usage` 加扫顶层 `*.tar.gz`；`reclaim_readings` 只删「未引用+过 2 天」的包、被引用包永不删、`*.keep` 显式跳过；trim 只对目录。
- 同名 run 再出现：**拒绝保存 + exit 2**（不覆盖）；`-Clean` 先扫包、checkout 有同名目录报 `refusing to save the checkout as well` exit 2；普通 run 查 `READINGS/<run>.tar.gz` 再目录（含 post-stage）命中 exit 2、不 mkdir。
- 旧 86 包/`.keep`：旧包同形可直接读、首次量一次计 cap/usage；cap 不再打包/不删包；reclaim 下 65 被引用保留、21 已过 2 天未引用可删；`.keep` 原样（按原 `.size` 计）；旧目录读法不变。
- 交回材料：`D:\Temp\lane-tools-clean\packing-report.md` + 逐文件 diff（`packing-diff-*.diff`）；探针临时目录 `/home/zjwei/camel-work/.tmp/C-1216-1318/`（5 文件 26 MB）卡关时删。
- **合并要求（提醒合并位）**：① `camel-remote.ps1` 有改 → 并入前经 `camel-remote` 在宿主跑一次 `-NoBuild` 最小无 plan run；② `host-slots.sh` 需 `camel-run.sh install` 部署（装上前宿主 usage 不计包、oversight 哈希可能报不一致，预期）。

## 2026-12-31T07:31+08:00 1318 第 2 步：决策者口径（D-1231-58）与要改两处
- 同意：同名 run 再出现拒绝保存 exit 2；`.keep` 不动。
- 要改：① 打包后**读回整个包**（解出到临时目录与原目录比条目/文件数/字节和/链接，全等才删原目录；现版仅 `tar -tzf(v)` 列清单不合格）；② **旧包默认不动**：新包带标记（侧车第三列 `packed=1`），reclaim 只删「带标记+未引用+>2 天」；旧 86 包不写侧车不删、cap/usage 现量；列出未被引用的 21 个旧包（run 名、大小、最后写入时间）给决策者看；「旧包首次量一次并写侧车」撤掉。
- 决策者看不到 D 盘：交回需把 updated diff 的打包段/reclaim 段原文 + 21 名单文本贴进回信；看过 diff 放行后发合并位（合前宿主 `-NoBuild` 最小无 plan run；装后 `camel-run.sh install`）。

## 2026-12-31T08:16+08:00 1318 第三笔交回（D-1231-60 三处）与 D-1231-62 两处
- `288a38aebd`（第 3 笔，2 文件 +226/−106；底 `11eec5cd2d`；树净；对 `c8aa46f20d5d` merge-tree `8289301607` rc=0）：删目录后包永不删；.partial 先写再 mv、flock 判活写者；	ar --compare 逐字节 + 条目数闸；旧清单三项/解包/四项全删；构建槽仍在本 run 时不打包；自检 cleanup 213/0、fetch 81、clean-readings 43、host-slots 21/0、host-slots.test 6/0。答复「何时跑、占不占名额」：run 收尾/低盘守卫/半日清理三处，均不占构建/测试槽（残留槽情形已闸），只占本车道 checkout 锁；首次 20–25 min；策略 apply:false 未动。
- D-1231-62 再改两处（改完只贴收尾段与删目录几行，当轮批）：①先写带 packed=1 的 .size 再 .partial→最终名；删目录先整改名同级 .removing-<run> 再 rm；收尾只做「清 .removing-*（有标记包）」+「有标记包旁完整目录改名再删」；无标记包旁有目录两样不动只报名字；计量/存档判断/读取不认 .removing-*。②每次调用 2 分钟额度，过了不再开始压下一个、报还剩几个；策略 apply 不改、不挪每日清理。自检改/补三例。

## 2026-12-31T08:00+08:00 1318 第 5 笔（纯整理）与快车道起批
- 第 5 笔 `042b6339e52a`（父 `5c57693684`；底 `11eec5cd2d`；树净；对 `6917e291db` merge-tree `5ffbca991e` rc=0）：把收尾 A/B 与打包后「取锁/改名/删/写两处日志」收成一个函数三处调用，行为不变；自检 cleanup 230/0、fetch 82/0、clean-readings 43/0、host-slots 21/0、host-slots.test 6/0。D-1231-64 批合（C 留）；已向 merge-seat-2 起「1318 快车道」（合前宿主 `-NoBuild` 最小无 plan run → 快车道推 → 推后 `camel-run.sh install`）。合后第一次真压（输出行：压了几个/前后/还剩几个）与已压读数取回核对等堆回落后由 lane-prl-each 做；卡关删宿主 `/home/zjwei/camel-work/.tmp/C-1216-1318/`。
- 同时：1246 第一笔（`ed6727b94a`，去 Context 槽改显式传参、29 处调用点、21 文件 +566/−404）12 计划+4 检查读数出（252/216/3/33；3 红全是既有 `runtime.block_body` 行；checks 4/0；只差 `-Changed`）；1301 到 `28df654561`（trans/cpp 67/0/3、linear/loops 71/0、`loops.grad_struct_array_name_types` PASS）；1254 修法在树待验证；1320 第一笔 `0133f90248` + 基线 896 TU；1316 设计/探针落 notes。

## 2026-12-31T08:18+08:00 关卡 C-1216-1318（5338573cf0）：打包在配置上限以上时按 2 分钟额度封包：先标 packed=1 再改名、目录原子改名后删、下次 cap 清 .removing-* 与孤儿记录、失败留包；合前宿主 -NoBuild 无 plan run 过，合后 install host-slots，自检 230/82/43/21/6 过

## 2026-12-31T08:18+08:00 1318 落 integration 并关；host-slots 已 install
- 落点 **`5338573cf0`**（快车道：`no compile`；`merged 1`；`moved-entries 9221`；parents `d3d6e3b8ff` + `49a4772e7f`〔1318 第六笔〕，树 `cdbbab337543`）；`is-ancestor` pin 与起批尖均 rc=0。
- 两次痕迹检查被拒：第一次两笔提交消息（`D-1231-58/60 on C-1216-1318…`）→ 改写消息（新 pin `c93194a306`，树逐字节同 `042b6339a`）；第二次 5 行注释含 `C-1216-785`（`camel-remote.ps1` 6020/6160/6182/6594/6595）→ 改注释（新 pin `49a4772e7f`，第六笔，检查器 rc=0、自检 230/82/43/21/6 全过）。**教训**：痕迹检查也扫注释里的旧卡号。
- 合前（新合并树 `cdbbab337543`）宿主 `-NoBuild` 无 plan run：`RUN_EXIT=0`、`TREE_STATE=clean`（host run `20261231_081246_32412_idyj`，总 172 s）。推后 `camel-run.sh install`：`installed 5338573cf`（host-slots `272b6f60`，旧 `8cea3400`），self-test 5/0。
- 卡 **C-1216-1318 关**（result：封包规则 + 自检）。合后第一次真压（输出行：压了几个/前后/还剩几个）与已压读数取回核对由 lane-prl-each 做；宿主 `.tmp/C-1216-1318/` 交回后删。
- 同轮：**421 已发布**（job `20261230-234504-6917e291`，verdict `no new red`，层=仅 fvm〔规矩，不另起全读〕，develop `6917e291dbde`、tag `promotion/421`、records 落 `5a12ad405cf5`；details 在 release history）；**1246** 第一笔 `a7c3d65a92`（去空白与已量 `ed6727b94a` 同）+ 12 计划读数（252/216/3/33，3 红全既有 `runtime.block_body`；checks 4/0），待重跑与 `-Changed`；**1301** `28df654561`；**1320** 两笔 `0133f90248`+`eb18bfb5d4`（基线 896 TU），待换底；**1321** 扩围（D-1231-65）开工；**850** 交接 lane-reds-448（D-1231-66）；**1269** 两层 WIP `7aaf9990d3`。

## 2026-12-31T08:30+08:00 1318 合后真压与取回核对（正常）
- 触发均为 run 收尾自然 cap（未另起 run、未手删旧包）。**合后第一次真压** run `20261231_081246_32412_idyj`（预合试合树 `ecaabe4b6b`，readings guard 与落点 `5338573cf0` 逐字同）：`packing stopped after 30 pack(s) in 121 s (the time budget is 120 s per cap); 384 referenced failure run(s) still to pack`；`readings cap 20480 MB (was 31406 MB): released 3 whole director(ies) (3 MB) … packed 30 referenced failure run(s) into .tar.gz (151 MB)`；`readings cap: 26608 MB remains over 20480 MB` → **30 个 / 31406→26608 MB / 还剩 384**。首次 `20261231_075551_45764_sis3`（预合试合树 `4fd897d179`）：14 个 / 34722→31405 MB / 剩 414；`20261231_082151`（wait-fallback）：20 / 26172→23772 / 剩 343；`20261231_082305`（prl-584b）：21 / 26107→23571 / 剩 344（并发）。08:26:54：packs=171（旧未标记 86 + 新标记 85）、marks=85、total 20707 MB、keeps=86、removing=0、partials=0。
- 异常 0：`could not remove|could not be renamed|has no packed=1` 0；40 行 `not packing … already exists` 全是新标记包且同名目录已不在（并发 cap 竞态，`unmarked_among_not_packing=0`、`with_dir=0`）；pack 旁同名目录 0。
- 取回：包 `20261229_035827_67848_3jwk`（dir 不在、包 6,788,785 B、mark `packed=1`）经同一 `New-CamelReadingFileCommand` 取回 `plan/summary.json` 18,331,054 B、scp rc=0；临时目录已删。
- 旧 86/21 包不动：86 未标记合计 95,400,790 B 不变、old_modified_today=0、sidecar=0、旧包名在 `readings-cap-pack` 记录 0 次；21 未引用旧包 21/21 在、mtime 12-26 未变。宿主 `/home/zjwei/camel-work/.tmp/C-1216-1318/` 已删（`PROBE_DIR_DELETED`）。数据卷 `D:\Temp\lane-tools-clean\post-merge-real-cap-1318.md`。

## 2026-12-31T09:44+08:00 DSH 堆停手读数（27.5→25.7 GB）
- 09:37 读 27.5/31.4 GB（87%）：令 8 条开发车道把手上一步提交到本枝后停、seat-1 读完 422 publish 后停；09:42 读 **25.7/31.4 GB（82%）**（回收约 1.8 GB）：**结束已交回、不再复用的会话（850 会话、seat-1 会话等）能放内存**；仍 >80% 暂不放行，继续等到 <80% 再隔 2 分钟放一条。开 **C-1216-1325**（tools）把「≥85% 先停手+结束已停并交回的会话、隔 ~5 分钟复读、仍不降请负责人重启」写成可照做的做法。

## 2026-12-31T10:00+08:00 报点（02:00 UTC）
- **堆**：09:37 27.5/31.4（87%）→ 停手+结束已交回会话 → 25.7（82%，回收 1.8 GB）→ 放 7 条干活 5 分钟回 26.7（85%）：停手只买到一次回收；**C-1216-1325** 记「≥85% 先停+结束已交回会话、隔 ~5 分钟复读、仍不降请负责人重启（上限不调小）」；6 空槽不补（D-1231-69 ≥26 不加）。
- 主检出快进 develop `d0978ea746`；活跃会话绑定要用会话 id（用名字在「不在活」时只留旧行）。

## 2026-12-31T09:56+08:00 堆复读 25.7（82%）+ 补 1282/1218 两条
- 09:47 26.7（85%）→ **09:52 25.7/31.4（82%）**（8 条在跑时常在 25.7↔26.7 起伏；停手只买到一次性回收约 1.8 GB）。按 D-1231-82 在 **<26** 时补位：`lane-loop-delivery` → **C-1216-1282**（树 compile-path-s4，枝 `lane/C-1216-1282-loop-empty-last` @ `1a7b19f6c1`，底 `6917e291db`，换底 `ae04ab8efa`）；`lane-graph-fuse` → **C-1216-1218**（树 free-recorded，枝 `lane/C-1216-1218-construction-scratch` 无本卡提交，从 `ae04ab8efa` 新开）。现 10/14 在跑；1286 仍等负责人两文件答复不派；**10:00 报点时 8+2=10**。
- 09:52 读数：main 检出干净在 develop `d0978ea746`（behind 0）；build 队列 4 条在跑（1320 构建、1154 checks、1301 构建、1269 starting）；strays 0（绑定已对）。

## 2026-12-31T09:56+08:00 不做 C-1216-1325：决策者令撤卡：不占车道；堆停手做法记 release 线 history

## 2026-12-31T10:02+08:00 1325 撤卡（做法记 release 线）
- 决策者令：1325 不占车道、撤卡；「堆停手做法」记到 `release/history.md`（见 10:02 条），要改插件提醒文字由决策者改。

## 2026-12-31T09:58+08:00 D-1231-83 执行与提醒冲突
- 已令 1320/1154/1301/1282/1218 停（1301、1282 已回执；1320/1154/1218 收尾中），留 1326/1324/1269/850/1246。**插件 09:57 提醒「8/14 在跑、空槽 6 个、按线序派」与 D-1231-83「4 空位重启前不补」相反** → 按 D-1231-83 留空并报决策者。`origin/integration`=`5b0221f576`（1325 撤卡 + 堆做法进 release history + 10:00 报点）。

## 2026-12-31T10:05+08:00 插件 02:02 UTC 提醒（空槽 10、按线序派）与 D-1231-83 相反
- 提醒仍催派空槽（开发槽在跑 4/14）；**按 D-1231-83 第 1 条：4 空位重启前不补**，以停手线为准（决策者已明示「插件催补空位的提醒与 27 停手线相反，以停手线为准」）。

## 2026-12-31T10:07+08:00 1324 落点+423 起；堆 25.46（81%）
- `origin/integration`=`538e21dc31`（1324 编译批 1 条落）；`origin/develop`=`d0978ea746`；**423** `20261231-020556-538e21dc` 钉 `538e21dc31`、基准 422、层 all、known 预期 52；起于 D-1231-83 第 4 条（1324 合入+尖上有编译器改动）。
- 10:06 进程 WS 25.46/31.4（81%），4 车道+席位 1 在跑；空位仍留空。

## 2026-12-31T10:10+08:00 内树撞行帽（85001/85000）→ 按留存清 12-29 认领表
- pre-push 拒：`check-internal-lines: 85001 lines under internal/ OVER THE CAP 85000 by 1`（文件 298/300）；按 `internal/README.md`「留存」：认领卡表只留当日一份、往日份拷进 `Camel-Archive/internal/reports/` 再删。已拷 `2026-12-29-promotion-reds-cards.tsv`（134 行）进归档并删；该表 6 条独有认领（C-1216-1158 的 `opt.screens`/`modules.nn`/`modules.tensor.shape_inference`）不在 422 红表里、12-30 表未列，删之无损。12-30 表暂留（423 在读）。清后 ≈ 84867 行。

## 2026-12-31T10:14+08:00 堆 22.7（72%）；放 1218、p6 复核；850 阶段④ 中途
- 面板 10:12：堆 22.7/31.4（72%），停手+结束已交回会话回落 ~3 GB；4 车道+席位 1 在跑；`origin/integration`=`9a0ac7b364`。按 D-1231-86 放 1218（lane-graph-fuse，绑 dev），p6 复核以 buffer 位起（只读，不占 dev 位）；1282 等下一次心跳确认 <26 稳住再放。空位 4 个仍留空（D-1231-83）。
- 850 阶段④：修 `e17784af4f`（filter 漏条件 SIGSEGV）；新 SIGSEGV c1（counted k=2 delivering hasCond）归 850 修；d1/f1（k>1 plain delivering）归 850 阶段④、等 p6 P5/P8 结论；P1–P8 转 p6。

## 2026-12-31T10:17+08:00 D-1231-88 执行：放 1282；10:18/10:20/10:22 依次放 1320/1154/1301
- 绑 lane-loop-delivery→1282（compile-path-s4）；排三个检查（每次先读堆、<26 才放）；规则：最多 9 条开发车道、≥26 不加、≥27 减回 5、空位 4 个留 14:00。
- 1269 进度：split 侧通，transpose 侧连修 3 层（`tangentArgumentsOf` 用 `callValueSignatureOf`、`linearHalfTypeOf(...)->exitType()`、深层 staged 同错位）。423 measure 中；850 阶段④ 待 p6。

## 2026-12-31T10:20+08:00 423 发布 no new red；解绑 1324 会话；放 1320
- 423：`no new red`、对 420 表（层 all、422 只读 fvm）、tag `promotion/423`=`538e21dc31`、develop=`538e21dc31`、record 枝落 `48137c2859`（integration 尖）。10:17 面板堆 **24.5/31.4（78%）**。
- 解绑 `2f6bdfe2`（1324 车道，已合入 `538e21dc31`、卡已关；会话仍活，待决策者/负责人结束）；放 1320（lane-moved-witness→agree-red `42d080f078`），换底到 `48137c2859`、`-Changed` 对 423 表。10:20:40 检查点放 1154、10:22:40 放 1301（各先读堆）。

## 2026-12-31T10:23+08:00 D-1231-89 更正：堆降 3 GB 原因未定；插件提醒改动下次 DSH 重启生效
- 我**没有**发过关闭/结束会话请求（无此工具）：09:58–10:04 停手是各车道自己结束回合，**没有会话被结束**（1218 10:16 仍能唤醒；1324 会话 2f6bdfe2 10:17 仍在跑）；10:12 的 22.7 与停手/结束会话无法建立因果，10:17 又回到 24.5 → **原因未定**，不写进做法（上一条 tools 记录里「停手+结束已交回会话回落 ~3 GB」作废，见 release history 更正）。
- 决策者：两端都没有结束会话的工具（coord.sh/插件只能派话、绑定、解绑）；1324 会话 2f6bdfe2 先解绑留着，下一张求导或缺陷类卡就给它接，不另开新会话。插件提醒已改（堆 ≥83% 起不催补空位、「记进一条卡」删），**下次 DSH 重启时生效，不为它重启**；当前提醒仍按旧文字、按 D-1231-88 执行。

## 2026-12-31T10:25+08:00 堆 24.5（78%，10:17 读数）→ 放 1154
- 放 lane-frontend-typing→C-1216-1154（fn-values-r2，`003603ae2f`，基 `6e279c412a`）：换底到 `48137c2859`（含 1324/423 记录）；H2/H3/H4 探针最小修（设计判断按 D-1231-41 报决策者）、A/D 6 条旧底归因、AST 规则 29、整理 1–2 笔、`-Changed` 对 423 表、四后端、规则 29/30。
- 下个检查点 10:22:40（1301）：先读堆，<26 才放；之后 dev 达 9 条（1246/1269/1326/850/1218/1282/1320/1154/1301）。

## 2026-12-31T10:23+08:00 放 1301；dev 达 9 条上限
- 堆：最近插件读数 24.5/31.4（78%）@10:17；10:22:50 进程 WS 25.5（<26）。放 lane-fmt→C-1216-1301（compile-path-s3，`3481636385`，基 `6756115f81`）：换底到 `48137c2859`，余 8 条续做，`-Changed` 对 423 表，四后端，规则 29/30。
- 现 dev 9 条（1246/1269/1326/850/1218/1282/1320/1154/1301）+ 席位 1 待命 + p6 buffer；**4 空位仍留到 14:00**；堆 ≥26 不再加、≥27 减回 5 条（D-1231-88）。排 10:28 堆/交回检查。

## 2026-12-31T10:30+08:00 堆 25.8（82%）@10:22；9/9 开发位满；主检出 ff 到 develop=538e21dc31；fsh-dev 快车道合
- 10:22 读数：堆 **25.8/31.4（82%）**（24.5@10:17 → 25.8，3 条新车道起来后）；<26、未到 27；dev 9 条满（1246/1269/1326/850/1218/1282/1320/1154/1301）+ 席位空闲 + p6 buffer；空位 4 个留 14:00。≥26 不加（已无位）、≥27 减回 5 条照 D-1231-88。
- 主检出 `D:\Projects\Camel` dirty 0、在 develop、落后 22 → `merge --ff-only origin/develop` 到 `538e21dc31`（干净）。
- **fsh-dev** 1 笔（`4de394f50`，插件提醒文字）→ 交 merge-seat-1 走快车道（不编译、不跑计划），落点判据 `ls-remote` 尖 == 合并提交 sha、第二父 == `4de394f50`；不起晋级。
- daily-all-new-red 提醒的 8 条 12-30 新慢红：已有卡（exemplars/08、gpu.tiles_transfer、modules.stdlib_registry×2、smoke.core gir/rgir、trans.cpp/agree_with_fvm 等，早先已开），非新事。

## 2026-12-31T10:31+08:00 fsh-dev 已由决策者侧并完（10:22/10:26），尖 `3cb14ce5a9`
- merge-seat-1 核：`origin/integration`=`3cb14ce5a96f`（`Merge fsh-dev into integration`，p1 `30ff71d6b5`、p2 `17fb5f28ab`）；`30ff71d6b5` = p1 `48137c2859` + p2 `4de394f50f`；fsh-dev 又长出 `bd5d5454ba`（`oversight: the memory reminders claim only what was measured`）并入 `3cb14ce5a9`；全部 `internal/tools/camel-oversight/`、无编译输入；`is-ancestor origin/fsh-dev origin/integration` rc=0、`integration..fsh-dev=0`、`fsh-dev..integration=2`（这两笔并合），merge-base `17fb5f28ab`。seat 未跑 merge-batch、未起晋级、树净待命。**无待合**。
- 以后派快车道前先 `git ls-remote`/`is-ancestor` 看是不是已被并（这次 10:28 派时人家 10:22/10:26 已并完）。

## 2026-12-31T10:38+08:00 10:38 检查：堆 25.1（80%）@10:32；1282 落；1246 第二笔 `28632ab42c`
- 读数（10:32）：堆 **25.1/31.4（80%）**（25.8@10:22 → 25.1；<26）；dev 9/9 满（1246/1269/1326/850/1218/1282→已交回/1320/1154/1301）+ p6 buffer 已结束；`origin/integration`=`ed26f6fe68`（1282 落）、`develop`=`538e21dc31`、主检出干净在 develop 落后 0；fsh-dev `17fb5f28a` 已并（`notLanded 0`）。
- 1282：落 `ed26f6fe68`（p1 `593d2de89f`、p2 `603c87a139`、builds 0、no compile、moved 9227→9227）、卡关、解绑 lane-loop-delivery（会话 `8dd95a96` 请决策者结束）。
- 1246：第二笔 **`28632ab42c`** 在枝 `lane/C-1216-1246-one-builder`（树净），run `7508-…` 10:31:34 构建中；1218 `-Changed` run `26688-…` 10:30:19 plan 中；1326 run `46656-…` 10:32:50 starting；1154 run `45816-…` 10:32:43；1301 run `15316-…` 10:32:33；850 读 c1（D-1231-90）中。
- 排 10:50 检查（堆/850 读数/1246 第二笔/1218 `-Changed`/1326 交回）。

## 2026-12-31T10:45+08:00 补 2 条到 9 条上限：1256（p6-audit）、1314（exec-unify）；堆 25.4（81%）
- 10:42 提醒：dev 7/14（1218/1282 交回后）、堆 25.4/31.4（81%）、空槽 7。按 D-1231-88「最多 9 条 dev、≥26 不再加」补 2 条到 9：**lane-p6-audit→C-1216-1256**（count-mode 树，新枝 `lane/C-1216-1256-label-block-body`）、**lane-exec-unify→C-1216-1314**（prl-each 树，新枝 `lane/C-1216-1314-agree-with-fvm`）；均起自 `ed26f6fe68`。**4 个原空位逻辑不变（≤9 条，不追到 14）**。
- architecture 第 4 条暂无就绪卡：1297 要安静宿主（现负载 30、不可定论）、1316 等 1326 的 stack 首笔落、1317 在 1316 后、1286 停着等决策者答复；tools 线 `cards.toml` 0 张开卡（所以「tools 该有 1 条」无卡可派）。等 1326 首笔落 → 1326 落定即派 1316。
- 在跑 9 条：1246/1269/1326/850/1320/1154/1301/1256/1314 + 1218 编译批（merge-seat-1）+ 席位待命。

## 2026-12-31T10:50+08:00 D-1231-91：architecture 先 3 条；tools 暂不开卡
- 决策者：architecture 先 3 条，1326 首笔合入就派 1316；**tools 线现在不开卡**（堆只容 9 条时名额先给编译器的活；恢复 14 条后他把工具侧待办放进任务池再补）；1256、1314 接得对。

## 2026-12-31T10:50+08:00 文档批前留存清理：internal 85017→84668
- 检查 `check-internal-size`：85017 lines **超帽 17**（1201 早先清到 84942，后续条目涨上来）→ 按 `internal/README.md`「留存」清理：① `internal/reports/2026-12-30-promotion-reds-cards.tsv`（153 行；423 已发布、发布时已读卡表）复制到 `D:\Projects\Camel-Archive\internal\reports\` 后删；② `2026-12-29-daily-all-935fe06ca0-{compare-vs-12-27.txt,reds.tsv,record.json}`（186 行；12-29 旧日，archive 已有同件、record 以树内版覆盖）归档后删。清后 **84668**（297 文件），余 332 行。
- 文档批（histories 6 文件）随即合并推到 `90a0e58d6f` 上。

## 2026-12-31T10:50+08:00 1218 落 `90a0e58d6f`；文档批推 `e23ee690ea3`；1269 请裁
- 1218：M=`90a0e58d6f`（p1 `ed26f6fe68`、p2 `d583676dba`、builds 1 24.8 s、MERGE_EXIT=0、moved 9227→9227、guards 0/0、traces 0）；卡关（55 open/782 closed）、解绑 `33ca92cd` 请决策者结束会话。详见 refcount-default history。
- **文档批**：一次自己失误记下来——`docs` 树在 `tmp-docspush` 上提交（1d0090888d）后又 `checkout -B tmp-docspush origin/integration` 把提交顶掉（`git reflog` 找回、未丢）；改为按既有配方 `docsmerge=1d0090888d → tmp-docspush=origin/integration → merge --no-ff → check（lines 55 open/782 closed、内部 84676/85000、traces 0）→ push`：`90a0e58d6f..e23ee690ea3`。docs 树现停 `docsmerge` 于 `e23ee690ea3` 干净。教训：提交在 `docsmerge` 上做，`tmp-docspush` 只在推时从 origin/integration 重建。
- 1269：请裁 → 分两段（code-known 三例先落；余三形开 **C-1216-1327**「追值到码」），已令 lane-kernel-tidy 照裁做；决策者可推翻默认。

## 2026-12-31T10:52+08:00 10:47 读数与绑定修正（1314→af1ded8c）
- 10:47（02:47 UTC）：堆 **25.4/31.4（81%）**（<26、<83%）；dev **9/9**（1246/1269/1326/850/1320/1154/1301/1256/1314）；宿主 load 29.13/32/35.45，5 个 run 在跑：`agree-red` 1320 `tmp-1320-nbase4`（run 29408 10:46:36 building 65 s）、`compile-path-s3` 1301（run 13160 10:47:00 building）、`prl-each` 1314（run 26796 10:47:25 plan）、`refcount-base` 1326（run 35820 10:47:36 starting）、`fn-values-r2` 1154（run 19100 10:47:38 starting）；主检出干净在 develop 落后 0；`origin/integration`=`e23ee690ea3`（docs 批）、`develop`=`538e21dc31`。
- **绑定修正**：`lane-exec-unify` 的会话 id 是 **`af1ded8c`**，其旧行还挂在已撤的 1254 上（所以按名 bind 出的是 stale 行、`defects 在做` 少算一条）→ 用会话 id 重绑 **1314**（worktree prl-each），row 到位。
- **frontend-dedup 1/2 的原因**：1154 是 language 线（不在 frontend-dedup）；frontend-dedup 只有 1301；另两张 1235 等 one-builder S5（未开卡）、1279 等 1301 落定 → **没有就绪卡**，等 1301 落定再补 1279（或 S5 开卡后补 1235）。9/9 已满，不再加。

## 2026-12-31T11:00+08:00 卡片批推 `248e1738676`（1327/1328 开卡）；1269 交回未落地
- 文档批（cards 1327/1328 + histories）推：`e23ee690ea3..248e1738676`；lines 57 open/782 closed；internal 84709/85000；traces 0。docs 树停 docsmerge@`248e1738676` 干净。
- 1269 交回：三例 code-known 未修动，枝 12 红不进批；改交 lane-rule-engine-b 同枝接（等槽）。1328 已派（lane-graph-fuse）。dev 现 8 活 + 1328=9。

## 2026-12-31T10:56+08:00 堆 26.2（83%）@10:52；10 条在跑（1269 结束行未落）；不加车道；1269 续修暂缓
- 02:52 UTC 读数：堆 **26.2/31.4（83%）**（10:47 25.4 → 26.2；事件最多 5b64a862 29964、fff4f0eb 8035、2c36b3fd 2425）；dev 列表显示 **10 running**（aa676bf0 1269 交回后仍在跑着收尾+33ca92cd 1328 新起）；主检出干净在 develop 落后 0；5 个 run：1246 checks（30252）、1314 plan（8552 on 84e3 旧底）、1326 starting（40364）、1154 building（30792）、1301 checks（17564）、1256 starting（40488）。
- **按规则：≥83% 不再加车道**（≤26 不加、≥27 停回 5 条留 1326/1269/850/1246/1218）。**1269 续修（lane-rule-engine-b）暂缓**——现 10 条在跑且堆 26.2；等 1320/1154/1301/1328/1326/1246 交回使活数降、堆回落 <26/<83% 再派。11:00 检查点按读数判（不满足就只报读数）。
- 1301 未落前 frontend-dedup 无就绪卡（1279 等 1301；1235 等 S5）；architecture 第 4 条等 1326 首笔落（1316）。

## 2026-12-31T11:03+08:00 关 1314；1269 续修改绑 lane-exec-unify（af1ded8c）
- 1314 关（转绿；卡 1314 on defects，--commit 90a0e58d6f；枝 0 提交，无合入需要），解绑 af1ded8c 后立刻把 **1269 续修**绑给 af1ded8c（树 wait-fallback、枝 `lane/C-1216-1269-nested-capture-tangent` @ 024cab6ac3）——**槽复用，dev 不增**（仍 9：1246/1326/850/1320/1154/1301/1256/1328/1269）。
- 堆 26.2（83%）@10:52 后没再加新车道；1327 等槽（lane-rule-engine-b 或 lane-fact-layer）；frontend-dedup 等 1301 落定补 1279；architecture 等 1326 首笔落补 1316。

## 2026-12-31T11:05+08:00 堆 27.1/31.4（86%）urgent：全部 9 条车道暂停令（做完手上这步、提交、停 ~10 分钟等回收）
- 02:57 UTC 读数：堆 **27.1/31.4（86%）**（10:52 26.2 → 27.1；5b64a862 30062、fff4f0eb 8260、2c36b3fd 2649、36677ad1 1839、402139a1 1062）；宿主 load 39.4/35.2/35.6、32 核；在跑 3 run（1301 plan、1320 building、1154 building）、build 槽 holder fn-values-r2；dev 9/9（1246/1326/850/1320/1154/1301/1256/1328/1269）。
- **按插件 86% 令**（「全部车道做完手上这一步就提交到自己的枝上，停约 10 分钟等回收，降到八成以下再隔两分钟放一条；停了还不降就请负责人重启 DSH，堆上限照旧」）：给 9 条车道都发了暂停令（含 D-1231-88 原 keep 名单 1326/1269/850/1246）——当前 run 能一两分钟收尾就等它，否则中止；提交已完成；报 HEAD/树净/停点；停 ~10 分钟，等我逐条放行。
- 下一步：~11:07 读堆；<80% → 每 2 分钟放一条（顺序：850 c1 修 → 1328 → 1246 → 1326 → 1269 → 1320 → 1154 → 1301 → 1256；按读数/交回调整）；仍 ≥83%/86% → 报决策者请负责人重启 DSH（堆上限 31.4 不调小）。

## 2026-12-31T11:02+08:00 暂停回执汇总（9 条中 7 条已报；挂起中：1256、1301）
- 1246 lane-nvm-residual：`c3345dd555`（第二笔即最后一笔）树净；trip7 254/139/82/33，残红根因＝共享单位图 outer 停在旧根（详见 architecture）。
- 1269 lane-exec-unify：`024cab6ac3` 树净，基线 run 46932 在跑（~2 分钟）→ 跑完报原文停。
- 850 lane-reds-448：`ecc2ecc531`（仅 slot_exec.cpp +45/−17）树净；c1dt/c1m count 修好、mv13/mv6 干净；stress 下余 loop-owned base 一处（详见 refcount-default）。
- 1320 lane-moved-witness：`92cad7dba4`（4 笔待折 2）树净；`-Changed -ChangedBase 48137c2859`（423 表）**`[NEW] 0`**，total 10397/pass 10265/fail 34/skip 46/known 52；四检查 4 run/0 failed/1 report-only；before 计数 func 587/rtdata 563/handle 54/resource_semantics 742/resource_types 0/units 896 failed 0；新底 clean before 计时构建在 283/922 中止（CancelRun 18532，checkout 已释放）→ 无干净计时；`tmp-1320-nbase4` 留 `09b580490c`。
- 1154 lane-frontend-typing：`4f1d79cfd9`（48137c2859 + 6 commits：rebase 后 5 + 1 fix）树净；12-plan p2 集 `-Backends all` 1351 total/1350 pass/1 fail（loop_grad_zero_rounds 旧已知）；两条新红已清；H2 提前把 call 的 readers 重定向到 bodyExits 的那行删（4f1d79cfd9）；待：折 2 笔、A/D 6 条旧底归属、新尖全量 `-Changed` 对 423 NEW 0、AST 29/30、guards、交回。
- 1326 lane-stream-s3-fuse：`f57b71fe13`（WIP：`stack` 算子+`StackOf`+jvp/transpose/vmap 三条规则；构建成功 32 s）跟踪净、`?? probe1326/` 待删；probe 全过（jvp 数值/结构体/元组、transpose、vjp、vmap）；待：`test/cases/modules/array_stack/` 计划与用例、fvm/jit/prl、stdlib-core array 表加行+生成、rulesets 195→196/675→676、vmap golden、ast_hashes、`-Changed`、交回。
- 1328 lane-graph-fuse：`248e173867` 未改码、树净；改前两例不撞槽（详见 refcount-default）。
- 未回报：1256（lane-p6-audit，run 40488）、1301（lane-fmt，run 20924 plan）——它们手上 run 收尾即报。
- 堆仍 27.1/31.4（86%）@10:57；~11:07-11:10 再读（schedule c4aaf359）。<83% 才考虑放；<80% 每 2 分钟一条。

## 2026-12-31T11:12+08:00 D-1231-93 回执；放行顺序：1269 最前
- D-1231-93（850 改法 moveSlot）已 ack；改法原文在 refcount-default history；放行 850 时把这版原文作为派工转给 lane-reds-448（其暂停前提交 `ecc2ecc531` 是旧方向 += −+ 的改法，要按 moveSlot 重做）。
- 放行次序（DM 令）：**1269 续修第一**（已绑 af1ded8c、暂停中）；其后 850→1328→1246→1326→1320→1154→1301→1256。

## 2026-12-31T11:21+08:00 D-1231-94：堆 24.3 放行；常跑最多 6 条（850/1269/1246/1326/1154/1301，隔 2 分钟一条）；阈值 26/27/28
- 决策者：插件读到堆 **24.3** 可放；「9 条每次撑不到一小时就全停，不划算，重启前改成**最多 6 条常跑**：**850、1269、1246、1326、1154、1301**，隔两分钟一条」；**1320 只等读数，读数回来由它收尾交回**；**1328、1256 等空位**；**到 26 不加；到 27 先停 1301、1154 两条、不全停；到 28 才全停**；插件旧提醒与此冲突以本条为准。
- **1328**：不必再找能撞槽的形，**两例留作回归**，次序改好、`rootSlot` 删掉就交回，说明里照实写「**现有布局下不触发**」。
- **新卡 C-1216-1329（defects）**：空数组取 `last` 段错误（1328 顺带碰到，nvm/fvm 都崩）——合法程序不该崩；最小程序用**普通空数组**和 **void 元素**各试一次，四后端；应为**按名的运行期报错**（照现有「空数组取最后一项」说法）；**先核 423 上普通空数组是否也崩**，若崩**排在 1256 前做**并立刻报决策者。1328 那条枝不再改码。
- 放行次序与时间：850（含 D-1231-93 `moveSlot` 改法）现在；1269 +2 min；1246 +4；1326 +6；1154 +8；1301 +10；1320 同时放去取 after 读数后交回。每步先读堆：≥27 则 1301/1154 不发，≥28 全停并报。

## 2026-12-31T11:30+08:00 1329 派 lane-rule-engine-b（树 prl-each）；1301 让位停；1320 交回排合并位 1；1154 已放
- D-1231-95：1329 提到最前（致 1301 让位）。**派 lane-rule-engine-b → C-1216-1329**（树 `prl-each`、新枝 `lane/C-1216-1329-void-loop-last` 起自现尖；开工先自查绑定、报 status/log；按 repetition.cn.md §2 三判据 + 另查 println(xs)/for/返回值/两个外层 var/while；用例进 `loop_value_states`/`loop_value_stateless` 或 loops 计划；修在产出错的一处、不加 last/len 判断）。1301 改「停手让位」：提交本地 `overload_resolver.cpp` 收窄改动后等我再放（其 11:14 放行 schedule 已删）。
- 1154 已按 11:12 放行（换底到届时尖 + A/D + 全量 `-Changed`）。现常跑：850/1269/1246/1326/1154/1329（+1301 收尾让位、1320 已交回）。
- **1320 交回 → 发 merge-seat-1 单枝编译批**（枝 0858706ea3；落点判据见上）。落定后关 1320 卡、解绑 83b8e0dd；随后空位/次序：1328（等位）→ 1256（等位）。

## 2026-12-31T11:38+08:00 1320 落 `559236fcc3`；关 1320 卡、解绑 83b8e0dd；常跑 6 条未变
- 1320 落定（M=`559236fcc3`，真编译 203.3 s，无到达冲突）；卡已关，lane-moved-witness 解绑。现常跑 6 条：850/1269/1246/1326/1154/1329；1301 让位候放（1329 落定后回位）；1328、1256 等「常跑」完成空出的位（1328 先）。各在跑枝换底目标现在是 `559236fcc3`。

## 2026-12-31T11:50+08:00 插件报 1193 旧枝等 12.1 h：按四问判（不排批/不删枝/不换底，挂起等换底重读）；见 language history
- 1193 结判（①交付齐 ②尖上不取代、merge-tree 干净 `0ea9d52f29` 但落后 441 笔 ③卡仍要 ④只有旧 410 表读数）→ 挂起等换底重读；排位在 1328、1256 之后（默认）。已告知决策者。docs 批已推（含 1320 关、1329 改卡面、各 history）。

## 2026-12-31T12:05+08:00 D-1231-96：1193 → merge-seat-2（换底+一次 -Changed，NEW 0 单枝合入；不改码）；已交回未合清单只 1193
- merge-seat-2 派工（读堆 ≥26 等回落；rebase 不冲突；`-Changed -ChangedBase 48137c2859` 对 423 表；NEW 0 单枝 `merge-batch --atomic --push`，落点判据二父=换底后枝尖；有新红退回 defects 线）。以后交回未进批的枝隔一轮发布就没合 → 同法（merge 位换底重读，不占开发名额）。
- 清单（现尖 `07aee892fd` 逐条核 24 条 `lane/*`，1286 除外）：已交回未合＝1193 只此一条；在跑/让位 7（850/1269/1326/1256/1154/1301/1246）；重做已合旧枝 4（1248-P2a/P3→a2591540cd、1220-pre64→c59f8175af、1288→ca0ff209db）；WIP/探针 8（1279×2、1265、1281、1225、1316、1248 三探针）。已告决策者。

## 2026-12-31T12:25+08:00 850 ④第一项（moveSlot）报告已判：继续 ④，c1 家族每步重读；plain Move 无行种（Word 行）；同字守卫已转报；给 423 装补基上 counts
- 阶段交回（非完整交回）：HEAD `07dc28ffae`、c1 默认+计数对、mv13 `([2,3,4],1)`、counted Move 探针 0/0；未绿：c1b 非 stress count leak=6、stress+counts c1dt/c1m premature=1/leak=1、c1t 垃圾+premature=2/leak=1（残差在 6 个手写交接）。判：继续 stage ④，⑤ 后仍不 0/0 即停下；不新增行种；423 装路径 `retained/tree-2724191469/latest`（538e21dc31）给车道补 base counts。已告知决策者（含 plain Move、同字守卫两点）。

## 2026-12-31T12:35+08:00 D-1231-97：同字守卫只临时、交回前删；形参改由行写（有行的不预填、没行的进 Word 行），删预填+守卫，d1/f1 前；已转 850

## 2026-12-31T12:45+08:00 1326：唯一新红 verify_ops 是读者缺口（when 守卫/嵌套类型函数）；问决策者 A 扩读者 vs B 改声明（默认 A）；要求 -Changed 对 423 表、首笔只含 stack 源码

## 2026-12-31T12:55+08:00 D-1231-98：1326 (A) 扩读者（只许更准、不松；守卫逐字、展开逐 case、读不了仍红；4 探针含 2 应红）；197/677 可；首笔单独对 423，registry 红在首笔就两笔一起合

## 2026-12-31T13:05+08:00 850 423 基 c1 counts 补量：c1b leak=6/3/9 基上既有（非守卫所致）；本枝 stress premature=1/2 是新引入过释放类；c1b 旧 leak 仍在 850 清（已问决策者是否另卡）

## 2026-12-31T13:20+08:00 1329 根因定死（builder 按 declaredStates）；发现块尾赋值规格/实现冲突 → 开 C-1216-1330（language，next 卡号 1331）；③ stream 体值≠状态（得 3 应 30）判归 1329 按产生处修、先报 scope

## 2026-12-31T13:35+08:00 D-1231-99：1330 按规格改实现（块尾赋值→void，五处块同规则，诊断加提示）；排 1329 后同车道；先报旧用法处数；1329 用例不含 `{n=n+1}` 有值体

## 2026-12-31T14:00+08:00 1193 关（落 c88795f9dd）；424 暂缓等 1328；删 3 条已由重做合入的旧枝（patch-id 相同）
- lines close：docs 树 gh/integration 原停在旧点 → `git fetch origin integration:refs/remotes/gh/integration` 更新到 `c88795f9dd` 后关卡成功（C-1216-1193，language）。
- 插件 12h 提醒（`lane/C-1216-1248-compile-path-p2a` 等 12 h）：四问已判＝已被同卡重做合入。**patch-id 实证**：P2a `9149a3bd7a`=`18a9c5198e`（在 a2591540cd）、P3 `c7e7a3d99d`=`ffc0a5b876`、1220-pre64 `e902bc4612`=`dc2b082df7`（在 c59f8175af）→ 删这三条本地旧枝；其余 WIP/探针枝（1248×3、1225、1265、1281、1279×2、1288、1316、1286×2）仍留待各自卡。
- 1301（lane-fmt）已换底到 `a05ff84843`（5 笔，base `c88795f9dd`，树净），仍候放；放行后 `-Changed -ChangedBase 48137c2859 -Backends all` 对 423 表。

## 2026-12-31T14:10+08:00 D-1231-100：合成状态退回；开 C-1216-1331（LOOP 每轮分交出/带去下一轮两部分，等 850 后做）；1329 流改按名报错；1193 RangeRounds 迭代器/越界断言下次动到时清

## 2026-12-31T14:20+08:00 D-1231-101：424 现在起（钉现尖 c88795f9dd、423 表、all 层、--publish）；1328 不再挡 424；已令 merge-seat-1

## 2026-12-31T14:30+08:00 1326 用 tmp 枝 `lane/tmp-1326-first` 被插件报“不是任何卡”；已令改 `lane/C-1216-1326-first`、换底 c88795f9dd 再读、首笔绿先合/registry 红就两笔一起合

## 2026-12-31T14:05+08:00 1301 压成 1 笔 `1b0696053a`（树净、未构建）；仍候放；1329 在 1329 位

## 2026-12-31T14:15+08:00 1301 候放 55 min：报决策者问是否提前起第 7 条（默认守 6 条上限）；1329 未交回

## 2026-12-31T14:20+08:00 D-1231-102：常跑上限 6→8；放 1301（先 165 定向→-Changed→余红归类）、1328（≥2 分钟后起读数）；1256 等下一空位；堆 26 不加/27 先停 1328、1301；424 job `20261231-035500-c88795f9` 已回

## 2026-12-31T12:12+08:00 424 落定（develop `c88795f9dd`、integration `6a0d853799d0`）；本地已合 develop 的旧枝清 23 条；主检出快进到 `c88795f9dd`
- 清枝（先核工作树在占的枝不删）：按 `git branch --merged origin/develop` ∩ 非工作树枝，删 23 条：`docs-local`、`lane/C-1216-1193`、`1218-construction-scratch`、`1254`、`1263`、`1273`、`1288`、`1289`、`1295`、`1298`、`1300`、`1304`、`1306`、`1308`、`1309`、`1314`、`1315`、`1318`、`1319`、`1321`、`revert/row-wise-each-lift`、`seat/merge-2`、`tmp-docspush`。工作树在占的 `1282/1320/1324/1328/1329` 不动。注意 `git branch -d` 只对照本地 develop（还停在 538e21dc）会误拒 1193/1218/1314/seat/merge-2 这 4 条 → 用 `merge-base --is-ancestor … origin/develop` 核过后 `-D` 删。
- 主检出 `D:\Projects\Camel`：干净停在 develop `538e21dc31` → `git merge --ff-only origin/develop` 快进到 `c88795f9dd`（dirty=0）。

## 2026-12-31T14:35+08:00 424 后基线统一换 424 表（36 行）；已广播在跑 8 条车道（850/1269/1246/1326/1154/1329/1301/1328）：交回对 424 表、换底当前尖 `6a0d853799`、已跑读数对 423 表的只补核 4 行 loop_gradient 与 423 有而 424 无的行、不重跑整层
- 1154 环修折进 commit-1，two_call_sites 绿；余 4 新红（budget_bound×2、两超时）。

## 2026-12-31T14:40+08:00 1301 165 定向已起（run `20261231_121445_37260_47sw`，底 c88795f9dd，163?/165 条=8 旧红+157 新红，不含 loop_gradient 4 行）；后换底 6a0d853799 再全量 -Changed 对 424 表

## 2026-12-31T12:25+08:00 1301 165 定向 195/10（同因：with pack void 位被回填），已修换底 `5d417fa4be` 重跑；850 ④(a) 交回步（`621c00ee1c`）：c1dt/c1t/c1m count 0/0、c1b leak=6 同 423 base→开 C-1216-1332，stress premature + counted capture/两跳新回归留 850 定位

## 2026-12-31T12:40+08:00 1225 WIP 枝改名存档 `wip/C-1216-1225-nested-capture-tangent`（3 笔 CAMEL_CUT_DUMP 诊断，主件随 1177 `4a57b807ae` 落、余步在 1269 枝）；卡 1225 留开待决策者

## 2026-12-31T12:50+08:00 1328 交回（`e7331a31`，1 笔 7 文件 +52/−12，对 424 表 NEW 0、merge-tree 净）→ 令 merge-seat-1 单枝编译批；424 已落（develop `c88795f9dd`、integration `6a0d853799`）

## 2026-12-31T12:55+08:00 1256 放（lane-p6-audit，count-mode，8 条常跑满：850/1269/1246/1326/1154/1329/1301/1256）；读：堆 25.1/31.4（80%）、develop c88795f9dd（39 min）、integration 6a0d853799、本地已合而未删枝 3、未合 21；build 队列 holder tools-buildcheck（1246），test 队列 holder refcount-base（1326），1154/1329 在编

## 2026-12-31T13:05+08:00 1328 落 `947a94816889`（integration 尖；build 26.1 s 源已构复用、regen 66.2 s 无变化、guards 0/0、moved +2）；C-1216-1328 关；1256 换底基确认为 `947a94816889`

## 2026-12-31T13:10+08:00 1154 换会话接手已派（lane-graph-fuse；树 fn-values-r2，枝 `lane/C-1216-1154-read-dependency` @ `f8fcb6ba9f`，不增车道）；原车主 lane-frontend-typing 已令段内交回停手（不换底 424）；并入 4 新红根因（DCE 不收敛、setSyncInputs 换手）

## 2026-12-31T13:25+08:00 堆 26.7/31.4（85%，插件提醒）；不加第 9 条；1248 三条探针枝存档 `wip/`；1154 绑定按全 id force 到 language（refcount-default 剩 lane-reds-448 1 条，1332 等空位补）
- 堆 26.7/31.4（85%）：按决策者 26 不加、27 先停 1301（1328 已收工）执行，不加新车道；1301 全量在跑不主动打断，到 27 再停；已报决策者（插件建议“全部车道停 10 分钟/不降请负责人重启 DSH”，默认按 27 规则，是否全停/重启由他定）。
- 1248 三探针枝（12h 提醒 `lane/C-1216-1248-probe-2`）：`lane/C-1216-1248-probe-2`（`f694ebf8ee`，probe-1261/ 4 文件 +8）、`lane/C-1216-1248-attrib-find`（`e6b573c3cd`）、`lane/C-1216-1248-compile-path-s3-redo-probe`（`9d61375d1b`）——均诊断/重构旧底（P2a 已重做合入 `a2591540cd`；`docs_page_snippets` 用例含 `streams_take.cml` 已在 integration；卡 1248 已不在任何线）→ 全部改名存档 `wip/C-1216-1248-*`，不合并。无工作树占用。
- 绑定：1154 交 lane-graph-fuse 后其 `oversight_bind` 被拒（会话 `33ca92cd` 还占 refcount-default 2 名额之 1，走后剩 1）；我用全 id `33ca92cd-9d5d-4dd8-8af1-fcd4a528a6d0` + `force` 绑到 dev/language/1154/fn-values-r2（理由：常跑 8 满、堆 85% 不加第 9 条；refcount-default 暂剩 lane-reds-448，C-1216-1332 等空位补）；顺手清掉我早先用短 id 误建/误改的 2 行（`33ca92cd`、`2f6bdfe2`）。教训：`oversight_bind` 的 `agent` 要全 id（短 id 只建 stale 行）。

## 2026-12-31T13:30+08:00 D-1231-103：不全停；到 27 先停的两条改为 **1256 与 1154**（刚起步损失最小）；**1301 整层不停**；绑定 force 获认可
- 已通知 1256（lane-p6-audit）/1154（lane-graph-fuse）：每步提交到枝上、随时可停；现在继续。阈值口径：26 不加（已满 8 条）、27 停 1256+1154（不再停 1301）。

## 2026-12-31T13:35+08:00 1301 整层（10935 started）：46 红=32 表内+14 NEW（rules_picking with 回填 8、autodiff.loop_collect 4、si_* 2）；已收窄回填仅 function-typed 位，定向 14+4 中，绿后再跑整层对 424 表

## 2026-12-31T13:40+08:00 D-1231-104（1301）：窄化只作验证；位置类型/实参类型两格分开记（检查器写）；先查谁盖住实参自身类型（建图器 vs 检查器），定向绿后整层一次

## 2026-12-31T13:45+08:00 堆回落到 25.9/31.4（82%，前读 26.7/85%）；未加车道（8 条满）；按 D-1231-103 到 27 停 1256+1154；未向决策者报（回落了）

## 2026-12-31T13:55+08:00 1326 交回 → merge-seat-1 单枝编译批（三笔一起，D-1231-98）；1316 放（同车道）；850 ④(b) 根因报决策者（返回协议两种形状，默认先验证最小改法）

## 2026-12-31T14:00+08:00 D-1231-105：850 返回改跨帧搬动 `returnInto`（否决“被调还+调用者取”）；验收加返回一次计数 0、fib/alloc_small 计数≤423；c1b leak→1332 切默认前修完（已写 1332 卡面）

## 2026-12-31T14:05+08:00 插件提醒：850 枝 20 笔 → 已告 lane-reds-448：读数前按 camel-lane 第6节把中间态合成 1–2 笔，整理后重建并在最终尖重读（旧尖读数只作过程证据）；读数已做过的枝原样进批。8/14 槽在跑（常跑 8 满、堆 82%）→ 不加车道，38 张没人做的卡排队。

## 2026-12-31T14:10+08:00 1326 落 `419305c76c0e`（三提交一起合，build 75.3 s 真编译、regen 42.1 s 无变化、guards 0/0、moved 9233→9241 +8）；C-1216-1326 关；1316 放（换底 M）；integration 现 `419305c76c0e`

## 2026-12-31T14:15+08:00 插件三读数：常驻线欠员（architecture 2/4 5h15、tools 0/1 4h35）→ 默认不破 8 上限、空位优先补 architecture/tools；lane-stream-s3-fuse 绑定改 1316（全 id、树 refcount-base）；"1193 卡还开着" 是因 docs 批未推、插件读 develop 旧态（1193/1326/1328 的关都在待批枝，14:00 推后 425 快进即清）

## 2026-12-31T14:20+08:00 常驻线欠员再提醒（architecture 2/4 5h20、tools 0/1 4h40）：`line.toml` 席位 architecture seats=4、tools seats=1、refcount-default seats=2；占用的是 lane-nvm-residual(1246)+lane-stream-s3-fuse(1316) 两条，其余 5 条架构类车道（lane-kernel-tidy/lane-fact-layer/lane-loop-delivery/lane-prl-each/lane-moved-witness）此刻空闲未绑；**按决策者常跑 8 上限 + 堆 82%（8/14 在跑）不加**；已两次报决策者（默认维持 8、空位优先补 architecture/tools；放宽到 11 由他定）。空位优先序：architecture 2 条（四席里 ③一个单位一个建图器、④求导/std::opt 切 Camel 版等清单）/tools 1 条。

## 2026-12-31T14:25+08:00 1269 交回未完成（1/3）：令继续（同车道修两红+4 卡外 NEW）；洞入 1327 卡面；插件 8/14、37 无人卡：按 8 上限不加；绑定漂移：1329 名字行 stale、活 id 行 e679c6d8 挂 1279/call-record → 令 lane-rule-engine-b 自绑 1329 并报原文

## 2026-12-31T14:30+08:00 绑定：e679c6d8（lane-rule-engine-b）实做 1329，行误挂 1279/call-record；自绑被 frontend-dedup 名额拒 → force 改绑 dev/C-1216-1329/prl-each，清名字旧行；1279 回没人做队列；frontend-dedup 现 1/2。850 形状报备（D-1231-105 前提不成立：站点在被调帧释放后）→ 先验同账搬动，已报决策者（含尾调用/常量 Copy 补读数）

## 2026-12-31T14:35+08:00 D-1231-106（1269）：卡外 4 新红+guard_capture_closure 必须修（同根）；guard_vjp_pullback 一次定位拿不下则留按名拒+known_fail+移 1327，1269 先合；绑定跟值走（源头记、读端查）

## 2026-12-31T14:40+08:00 D-1231-107（850）：takeSlot 形状通过；补三条（交回字自带一份引用·五种去向/宿主列入口、takeSlot→写入间不分配不回收+断言、出错还字用例）入 call_result.h 与 history；850 卡 198 字不动

## 2026-12-31T14:45+08:00 D-1231-108：425 起（钉 `419305c76c0e`、基准 424 表、不等 1329）；merge-seat-1 晋级位、merge-seat-2 留作 1329 交回后的优先合并；424 表在 integration（`internal/reports/2026-12-31-promotion-424-reds.tsv`）不在 develop

## 2026-12-31T14:50+08:00 槽位提醒（8/14、空 6、37 无人卡，05:02 UTC）：仍按决策者常跑 8 上限 + 堆 80–82% 不加（8 条在跑：850/1269/1301/1256/1316/1154/1246/1329）；空位出现时优先 architecture 2 + tools 1；425 晋级在跑

## 2026-12-31T14:55+08:00 425 起：job `20261231-050256-419305c7`、钉 `419305c76c0e`、层 all、measure 约 14–15 分、记录枝 `record/promotion-425-419305c76c0e`

## 2026-12-31T14:55+08:00 插件：integration 28 分未动（`419305c76`）+ 8 车道在跑 → 问合并位在等什么。答：**当前没有交回在排**（1326 已落 12:43、1328 已落 12:29；850/1269/1301/1256/1316/1154/1246/1329 都在做/读数，未交回）；integration 停是因为 **425 晋升级（merge-seat-1，钉 `419305c76c0e`、measure 中）**，不是合并位闲着——merge-seat-2 空闲待 1329 交回即合。常驻线：architecture 2/4、refcount-default 1/2（lane-graph-fuse 改绑 language/1154 后剩 lane-reds-448）、tools 0/1；常跑 8 满、堆 80–82% → 仍不加（已问决策者是否放宽到 11，默认不加）。

## 2026-12-31T15:00+08:00 D-1231-109：重启前不放宽、守 8；空位补员次序 **1332 → 1330 → 1279 → architecture → tools**；常驻线欠员提醒重启前不逐次报
- 已告知：lane-reds-448（850 交回/落地后同车道接 1332，现在不开）；lane-rule-engine-b（1329 交回/落地后同车道接 1330，现在不开）；lane-fmt（1301 交回/落地后若无别的令，同车道接 1279——第一空位优先级）。1332/1330/1279 均为同线接续，不增常跑数；architecture 2 + tools 1 排在其后。

## 2026-12-31T15:30+08:00 **425 发布**：判词 `no new red`（10980 cases/32 red/0 new/0 new crash，红表 424→425 逐行同 36 行）；develop=`419305c76c0e`（tag `promotion/425`）、integration=`a10218cdc596`（records 落）；新基准表 `2026-12-31-promotion-425-reds.tsv`；主检出快进到 develop；插件"1193/1328 卡还开着"＝docs 批未推（14:00 推 integration，下次晋级 develop 快进即清）

## 2026-12-31T15:45+08:00 850：④b 尾调用类修好（rd-tail-split/inv-all 全 0/0×4）；loop 家族 c1dt/c1m stress rc=139、c1t/c1b leak 是相对 423 base 回归 → 判 (a) 850 内定位修 ③ loop-row give-back、不叠 P2+、不交回带 stress 回归；1332 只收 c1b count leak=6

## 2026-12-31T15:50+08:00 D-1231-110（850）：走 (a)；循环状态交接只由行表做、删手写 loopEnd/bindLoopState（只限循环一族，余留阶段⑤）；最小形逐行加减表随读数交；最小形收用例；c1t 中途 leak=1 也算未过；尾/返回先单独提交一笔

## 2026-12-31T13:52+08:00 1256 交回（NEW 0）→ merge-seat-2 单枝编译批（尖判据：第二父==`644767dbf2`）；lane-p6-audit 解绑空闲；1279 派给 lane-kernel-tidy（自绑 dev/call-record；前端去重 2/2 恢复，补员次序第一张 1279 到位）；下一空位→architecture（1286/1297 待选）→tools

## 2026-12-31T14:00+08:00 D-1231-111：下个空位 1332/1330（1330 在 1329 落点后）→ architecture 1248 余项；**1286 不派不合（等答复：往检查名单加两文件）；1297 现不派（要安静机器）**；lane-p6-audit 空闲备用不派这两张

## 2026-12-31T13:58+08:00 1269：4 卡外新红修（nvm 单跑绿，fvm 待全层）；guard_capture_closure 根因在 jvp lift `emitForwardBind`/flatten 布局——判允许动（D-1231-106 产生处记捕获绑定；1269 卡面点名 jvp lift），范围限定、既有面不回归

## 2026-12-31T14:00+08:00 1256 批推前报：落点 `8159fab714f67f0a431316ed026f5612b981ad16`（tree `9c74caf896`=merge-tree；p1 `a10218cdc596`、p2 `644767dbf2`；is-ancestor pin rc=0）；merge-seat-2 13:49:45 起、已 pushed camel-sha-8159fab714f6、进生成物/检查

## 2026-12-31T14:05+08:00 文档批前留存清理：internal 85284→84641（归档 test-tidy 已结线 history）
- pre-push 拒：`check-internal-lines: 85284 lines under internal/, OVER THE CAP 85000 by 284`（文件 293/300）→ 按「留存」与守卫判词（已结线的 history 归档到归档仓库、树里留指针）：`internal/work/lines/test-tidy/history.md`（644 行；线已结线 2026-12-29 D-1229-52）全文复制到 `D:\Projects\Camel-Archive\internal\work\lines\test-tidy\history.md`（sha256 一致 `3E794F9ECE0A…8EA1`），树里改留一行指针；逐字内容在提交 `8159fab714f6` 及更早（blob `2e8627e2a781`）。
- 本批首次推被拒两次原因记下：commit message 带 `D-1231-…` 编号（process-traces 拒）；卡 1327 do 写到 225 字（lines check 拒）→ 缩到 190 字；均不需改上限。文档批（11 线文件 + test-tidy 指针）随即合并推到 `8159fab714f6` 上。

## 2026-12-31T14:00+08:00 文档批推 `4f5f7dbf1bd1`（p1 `8159fab714f6`、docs 提交 `938fb0ad15`）：425 发布、1256 落点、1329/1279 派工、850/1269/1329 进展、D-1231-100..111 裁定、绑定与留存放宽记录；同批归档已结线 test-tidy history（644 行 → 指针）
- 推前两次被拒并修正：① commit message 带 `D-1231-…`（process-traces 拒）→ 改写成不含裁定编号的说明；② 卡 1327 do 225 字 >200（lines check 拒）→ 缩到 190 字。③ 改后 pre-push 又拒 `check-internal-lines 85284/85000 超 284` → 按留存把 `test-tidy/history.md` 全文归档到 `D:\Projects\Camel-Archive`（sha256 一致）后树里留指针 → 84646。
- checks：lines 12 线 55 open/741 closed；internal 293 文件 84646/85000；traces 2 commits 0 traces；moved 9247→9247（docs 无 moved-entries 变化）；push 落 `4f5f7dbf1bd1`。docs 树 docsmerge 已 reset 到 `4f5f7dbf1bd1` 干净。

## 2026-12-31T14:08+08:00 1329 交回（NEW 0 对 425 表）→ merge-seat-2 优先单枝编译批（枝 `dabb86ec7c31`，落点判据：尖==合并提交 sha 且第二父==`dabb86ec7c31`）；落点后关 1329 卡 → merge-seat-1 钉 426 → lane-rule-engine-b 接 1330（换底新尖、新枝 `lane/C-1216-1330-*`、prl-each 树）

## 2026-12-31T14:10+08:00 1329 批推前报：落点 `a61c8d2efea43ff2ef9b63b83a25b7fc9e50af2e`（tree `ce2e4656d806`=merge-tree；p1 `4f5f7dbf1bd1`、p2 `dabb86ec7c31`；is-ancestor pin/底座 rc=0）；merge-seat-2 14:09:22 起、已 pushed camel-sha-a61c8d2efea4，堆 25.3/31.4（80%）

## 2026-12-31T14:15+08:00 1329 落 `e7f53b8bd2`（merge `a61c8d2efe`，rangen `81ea297897` regen 只改 camel-for-ai 诊断参考）；1329 卡关；**426 令 merge-seat-1 起**（先重 ls-remote 钉当时尖，基准 425 表、层 all、`promote.mjs start --publish`，报 job/pin/基准/层）；1330 开工（lane-rule-engine-b，`lane/C-1216-1330-void-tail`、`prl-each` 树）。dev 8/8、heap 81%。

## 2026-12-31T14:15+08:00 426 起：job `20261231-061420-e7f53b8b`、钉 `e7f53b8bd2`、基准 425 表、层 all；记录枝 `record/promotion-426-e7f53b8bd210`；起时堆 25.0/31.4（79%）、dev 8/14、merge 1/1（seat-2 在跑）、host load 35.68/32、disk free 105 GB

## 2026-12-31T14:20+08:00 1279 裁：不恢复“记录不符回旧绑定”守卫；(b) 本枝修检查器记录产生处（泛型调用 bindings 按实参实际实例化类型；lift 函数值资源承诺按实际）；各一次定位、属别卡/别子系统就停下报证据；#3 已确认在底（`6196e28fa8`）

## 2026-12-31T14:25+08:00 D-1231-113：1286 可派；1286 卡面改写；派 lane-p6-audit→1286（count-mode 树、枝 `lane/C-1216-1286-ledger-never-rises` @ `ba6bc465d7` 换底 `e7f53b8bd2`；旧枝 `-graph-draft-ledger` @ `657d7b9d13` 看有无可取 hunk）；删 never_rises 检查（check.mjs/baseline/plan 条）、留 handle_and_region_invariants；枝上留/退逐条列；对 425 表 NEW 0。口径：新卡不默认带扫源码检查。

## 2026-12-31T14:38+08:00 **堆 26.6/31.4（84%）**（06:17 83%、06:12 79%）；不加车道，常跑 9；默认到 27 停 1154（1256 已落）、28 停全部（已报决策者）；**尖 `65251e9381`** = `Merge fsh-dev into integration`（14:32:31；内容 `ba4988cf17` “test: one reading per property, and the unread coverage table is gone”：删 `test/selection/coverage-table.json` 2589 行、`test/tools/check-no-algo.mjs`、`scripts/check-*.mjs` 各减 8、plan-inventory +3、selfchecks 118 行、stdlib_registry 57 行等，21 文件 +33/−3103）；**426** phase 仍 measure（14:34:50 plan `feat.modules.autodiff_library_reverse`，14:36 起 gpu-plans 等宿主 60/120 s 无新行，compile 97 s 已过）；已告 1301/1246/1154/1286 换底新尖重读，1279 视需要。

## 2026-12-31T14:42+08:00 **D-1231-114 已转**：27 GB 停车次序＝**先 1286、再 1330**（刚起步；停时先本地提交、枝和树留着），**不停 1154**（它在最终整层读数里）；28 GB 全停照旧；**426 发布后 DM 会请人重启 DSH，重启前各车道把未提交改动先提交在本地**。已发 1286、1330、1154、850、1269、1301、1316、1246、1279。现堆 84%（26.6/31.4）；426 phase measure（gpu-plans 等宿主）；尖 `65251e9381`。

## 2026-12-31T15:10+08:00 **D-1231-116 各车道就绪（9/9）＋两合并位，已回决策者可重启**：850 `cb92cd82e5`、1269 `a472845d49`、1279 `56b954957b`、1301 `4a4f2b6142`、1316 `c74a58e3fb`、1330 `2513710e49`、1286 `e704926ad7`、1246 `554bdee2a7`（换底 `e2494d6933a5`，merge-tree rc=0）、1154 `7b3759f65a`；全部本地提交、树净、未推；构建机读数照跑；merge-seat-1 seat `e2494d6933a5` 净、merge-seat-2 seat `e7f53b8bd2` 净，无批无 job。重启后先报 status/log 原文，按恢复次序（合并位→挡人车道→其余）。

## 2026-12-31T15:30+08:00 **C-1216-1336 开卡（tools）**：两台机器系统清理——先盘点归属（本地与构建机 `/tmp`、`camel-work`、`retained`、`readings`、旧工作树/旧分支），只删自己的并留清单，再把定期清理做成工具/定时任务；等空位派一条 tools 车道。
- 15:26 插件提醒 fast-lane watcher 已 10 分钟未跑；已按提示以 `--seat D:\Projects\Camel-wt\fast-lane --watch` 起后台（当前无 Fast-Lane 枝）。

## 2026-12-31T15:37+08:00 **D-1231-120：C-1216-1336 立刻收窄为只读盘点，本卡不删任何东西**；卡源=tools 线 `next` 原话“两台机器系统清理：先盘点归属，再删自己的，最后把定期清理做成工具”（协调者 15:30 据此开卡）。
- 规则：构建机 `/tmp` 一概不清，只走 `scripts/host-cleanup-list.sh` 点名清单、先列后等确认，不用模式/通配；`camel-work` 与安装存放处之外不碰；四条全满足才算可删（我方建、无活进程/会话/读者、树净且非唯一副本、可再生或卡已关），其余只列；负责人的主检出、个人文件、别的项目/账号、读数/论文唯一副本、refcount-base、在用树/安装、Camel.git 永远只列。不装定时任务、不改系统设置；别的账号只写合计。盘点交回决策者逐条点。
- 已通知 `lane-tools-cleanup`；它回复：至今未删任何东西、未装定时任务、未改系统设置，已停掉对 `D:\Temp` 顶层的递归体积只读扫描；构建机 `tangshan88` 连通（`/` 余 104.9 GiB）。`line.toml` 的 `next` 已改为“两台机器归属盘点，只列不删”。

## 2026-12-31T16:02+08:00 **C-1216-1336 只读盘点交回（零删除）**：lane-tools-cleanup 交回，task-13 completed。报告 `D:\Temp\lane-tools-clean\inventory-1336.md`，候选 ready 33 / pending-confirm 91 / hold 2。本地 33 树 61.87 GiB（主检出 22.15）；ready 33＝11 条已合无树旧枝、8 棵空闲树 5.68 GiB、14 个本地暂存；构建机 `/tmp` 35.12 GiB（zjwei 29.20，>1 天 21.39，本卡不清）、`~/camel-work` 102.29 GiB（`.readings` 19.06 cap 生效、`.tmp` 16.71 其中 91 个卡关探针 16.4 GiB 不在 `host-cleanup-list` 根内、`retained` 21.45）。缺口：本地 `%TEMP%\camel-remote-*` 无 sweep、`.tmp` 点名门盖不到、auto-cleanup `apply:false`；工具半部按 D-1231-120 未做，另开卡。**`header-stage3` 已是 P170 活树，从 ready 剔除**；tools 槽空出，按 D-1231-124 留给 850 落地后的 1331；`line.next` 已更新。未删/未移/未改系统/未起整层。
## 2026-12-31T16:03+08:00 关卡 C-1216-1336（15579c037b）：只读盘点交回（零删除）；ready 32 与 .tmp/本机暂存清单留待构建机低 50 GB 时逐条点；不另开清理工具卡

## 2026-12-31T20:40+08:00 清理：已合 origin/develop 的本地枝删 33 条（19 条 -d + 14 条核过 origin/develop 已合后 -D）；余 5 条被工作树占
- 提醒读数 35 条已合 develop 未删（上限 20）；核 `git branch --merged origin/develop`（fetch 后 = `9da9f85ca2`）后共 39（除 develop/integration），其中 33 条无工作树占用：`-d` 19 条直接删；另 14 条因主检出 HEAD 仍停旧 `15579c037b`（本地 develop 未快进）`-d` 拒，逐条已确认在 `origin/develop` 上后 `-D` 删。均先核主检出 clean（porcelain 0）、无工作树占着；**主检出未动**（仍 `15579c037b`，归负责人）。剩 5 条被工作树占着（不动）。已删含 lane/1356-stdlib-sync-waits、lane/1348-nested-grad-regression、lane/1338-condition-enums、probe/revert-1279、seat/merge-2、tmp-docspush 等。

## 2026-12-31T20:50+08:00 1291 交回 @76165dd724（T 基 1 笔，-Changed NEW 0；41=38/0/3）→ 批十三；无需再换底
- lane-tools-cleanup：枝 `lane/C-1216-1291-cache-read-verdict` @ **`76165dd724`**（T `9da9f85ca2` 上 1 笔“Judge a unit cache record once, when it is read”；`5655b38fbd` 换底、range-diff `=`）；3 文件 `builder.h +25`、`builder_cache.cpp +809/−429`、`module-cache-declared-facts.test.mjs +139/−1`；树净未推；merge-tree vs T `d7d60eaebb`、vs `9a31304a87` `b32515061b`（rc 0）。**不用再换底**（T→9a31304a87 只 records 一笔；合并按尖 merge-tree 走）。
- 做了什么：`Builder::ProgramState::recordProblem`（经 `recordVerdict` 按 module 缓存）一处判读（行↔类型表、imports closure+importsKey、声明接口与指纹、graphs/effects/body 段对齐）；`declareUnitBeforeParse`/`declareUnitFromCatalogueFacts`/`readDeclarationRecord`/`readUnitFromTheCache` 只读结论；facts/body 旧自检与 `prepareCachedGraphEffects` 的 `(moduleKey, iface)` 删；坏≠过期（键/指纹不匹配不进 verdict）；两处附带修（kernel 规则检查只对 `implrun=1` 行要求规则行；`decodeEntry` 文案加 `type table entry N:`）；每模块读进判一次（`cache.record.reads` 不随命中增长）。
- 读数：26 计划 run `20261231_200833_43632_pw1u` **41=38/0/3 skip**（container_readback 13.38s、imports.three_runs 40.97s、unitcache 2/2）；`-Changed` run `20261231_202302_48536_j4wa` **6464=6446/5/12、`[NEW] 0`** vs 427（5 红全 427 旧已知且逐名在 430 表 → 对 430 亦 NEW 0；非 1356 族）；`-Check` run `20261231_203226_8092_zogj` exit 0（ast 6764/0、doc-links 0、process-traces exit 1 report-only 1083 既有）；guards 0 above baseline（294/300、84612/85000）；热命中 RUNS=7 交错：clean 墙钟基→尖 64.5→64.1 / 264.9→264.8 / 164.6→164.3 / 64.1→65.0 / 114.3→114.3（±1ms 不升），hot CPU +3.7~+8.8ms（读进一次判读），off 持平。
- 规则 29（无放宽）：`cache.miss.facts.declined >= 1` → `cache.miss.facts.record >= 1`（依据 cache.cn.md:59、modules-units.cn.md:62）；新增 4 check（坏记录两路一次未命中→下一跑 hit；bad signature 同上；value row 类型不匹配两路 refuse once + 重写后 hit；helpers `cacheRowsOf`/`refusedRun`/`healedRun` 加严），依据 cache.cn.md:59、modules-units.cn.md:68。规则 30：判读从多处收进 `recordProblem` 一处、旧路删净、产出不变（26 计划与 -Changed 对照无 golden 变化）。D-145 无 -Cancel/截断。
- 残余：导入前不可判类型（Other/Native 钩子）跳过该行类型判断；body 路独有失败（trial load/exitType/操作数）仍自愈不进 verdict。**入批十三（seat-1 起）**；`D:\Projects\Camel-wt\cache-verdict-base` 临时检出留着（不删目录，按规则回收）。
