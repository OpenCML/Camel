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
