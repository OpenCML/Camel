# 测试吞吐：减少开跑前的等待

## 2026-11-30T14:07+08:00 决策者：阶段

立项，当前阶段：开发。

## 2026-11-30T14:39+08:00 决策者：交接

子代理交回 dm/test-throughput@b93f139cd0（三笔：runner 的 [PHASES] 分相、serve 的等待改读输入与保留令牌、热路径去 fork）。读数：池 18/24 被占时每例取令牌 848→121 ms，474 例墙钟 61.3→16.1 s；改前偶发的永久挂住（半行被丢）已修。容器 /proc/locks 为空，按内核锁跳过的收益要在构建机上量。由本机合并位合入；落地后杂项车道在构建机 install 并取 [PHASES] 前后对照。

## 2026-11-30T17:20+08:00 阶段：决策者把 `dm/test-throughput` 合进 integration

`origin/integration@13625a1cf9`（他的本机合并位，读 `6 计划 / 76 例 / 0 红`）。三笔实质改动在尖上：`6cb8236fe4`（runner：取令牌成为 pre-spawn 窗口自己的一个阶段，`[PHASES]` 因此多一行）、`7307bcb700`（`host-tokens serve`：归还的令牌留给下一次 take、等待在调用方写时结束、split 请求算一次请求）、`b93f139cd0`（take 不再 fork 去数自己持有的或去探内核说锁着的令牌）。
**下一步（决策者在做）**：租约式取令牌、自动伸缩；落地后再量一次。本次读数由杂项车道在构建机 `install` 后取 `[PHASES]` 原文，与装前最近一次同层读数的"取令牌"项并列。

## 2026-11-30T17:45+08:00 读数：runner 新版给 `[PHASES]`，但宿主上的 `camel-run` 准入仍是旧的（install 待合并位出手）

同计划（`test/plans/feat/modules/tiles.plan.toml`）、同机、`-Tier fast`、`jobs 16`：
- 合并前 `5795fcc3fd` 14:46（旧 runner）：`[TOKEN] pool /tmp/camel-tokens peak=24, cases with a token 79, queued 79, tokenWaitSeconds=209.4`，`[SUMMARY] 85/79/0/6`，`wall 210.9 s`，**无 `[PHASES]` 行**。
- 合并后 `e336f19ff9` 14:55：`[PHASES] pre-spawn 58.1 s over 79 (scratch 0.0 s, token take 56.6 s over 79, of it on the pool 3.3 s, prep 1.2 s, spawn 0.4 s), validation 0.0 s over 21, probes 10.8 s over 7, serial 0 tests locking 0`；`[TOKEN] queued 4, tokenWaitSeconds=3.3`；`[SUMMARY] 85/79/0/6`；`wall 4.7 s`。
**两条必须并列说明**：① 这一对不是同一套字节——runner 已是新版，而宿主上的 `camel-run` 准入还是 `cbfd59097`（10:18 `Merge dm/token-funnel into integration`），`git merge-base --is-ancestor 13625a1cf9 cbfd59097` = rc 1；② 案例侧取令牌走 `internal/tools/host-case.sh:41` 的 `host-tokens.sh`，**已是合并后的新 taker**，所以"取令牌"那一项是新的；③ `queued 79→4` 里有相当部分是宿主负载差，不能当 install 的收益。
**install 是合并位的活**（`internal/collab/merge-seat.md` §6：推了构建机要读的工具，推的那一刻从干净检出跑 `bash internal/tools/host/camel-run.sh install`，再 `status`/`self-test`）。这次合 `dm/test-throughput` 的是决策者本机合并位，而 `camel-remote.ps1` 没有跑任意宿主命令的开关、杂项车道没有宿主 shell ⇒ 已报决策者；待 `installed <sha> …` 与 `selftest` 落地后，同树同计划 `jobs 16` 再跑一次取两行，才作"装前/装后"对照。
