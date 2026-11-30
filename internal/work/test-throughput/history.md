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

## 2026-11-30T15:35+08:00 三跑并列：install 装前/中段/装后（同计划、同宿主、`-Tier fast`、`jobs 16`）

计划 `test/plans/feat/modules/tiles`，三次都是 `[SUMMARY] total: 85, pass: 79, fail: 0, skip: 6`：
```
① 装前 5795fcc3fd（14:46, CAMEL_RUN cbfd59097）  1m load 74.74（loadAtStart 80.15）
   [TOKEN] pool peak=24, cases with a token 79, queued 79, tokenWaitSeconds=209.4
   wall 210.9 s           无 [PHASES] 行（旧 runner）
② 中段 e336f19ff9（14:55, runner 已是新版、宿主未装）  1m load 34.93（39.96）
   [PHASES] pre-spawn 58.1 s over 79 (token take 56.6 s over 79, of it on the pool 3.3 s, prep 1.2, spawn 0.4), validation 0.0 over 21, probes 10.8 over 7
   [TOKEN] queued 4, tokenWaitSeconds=3.3      wall 4.7 s
③ 装后 40486930f6（15:08, CAMEL_RUN 13625a1cf, taker b3674e3d…/78839 B）  1m load 63.28（62.42）
   [PHASES] pre-spawn 1214.2 s over 79 (token take 1212.1 s over 79, of it on the pool 76.9 s, prep 1.7, spawn 0.4), validation 0.0 over 26, probes 18.6 over 7
   [TOKEN] queued 52, tokenWaitSeconds=76.9     wall 77.4 s     [camel-remote] total 121 s
```
**判词：三条都不是静机读数（1m 74.74 / 34.93 / 63.28，门槛是 ≤ 8），wall 互不可比。**
- `210.9 → 4.7 s` **不能记成 install 的收益**：两次之间换了 runner（`[PHASES]` 行首次出现，说明 `pre-spawn` 的令牌预取路径改了）+ 负载差 40。
- 装后 `77.4 s` **不能记成退步**：1m load 63、池上另有 12 个 run（`queued 52`、`tokenWaitSeconds=76.9`，池上耗时 76.9 s 与 wall 同量级）。
- 能确定的是：`CAMEL_RUN` 从 `cbfd59097` 换成 `13625a1cf`；taker 换成这次合并的字节（两笔之间只有 `host-tokens.sh` 变、`camel-run.sh` 同字节 `cbbde8d8…` ⇒ `1 file(s) replaced` 只能是 taker；`version_check` 通过 ⇒ 盘上摘要 `b3674e3d…` 与记录一致，`seat-merge-2` 直读 `sha256sum` 逐字节确认）。
**还缺的那一条**：安静宿主（`1m ≤ 8`）下同树同计划的 `jobs 16` 读数。拿不到就按"不可比"记，不拿高负载读数冒充收益或退步。

## 2026-11-30T19:25+08:00 决策者：第一步已合入，第二步换底中

`dm/test-throughput` 已合入（13625a1cf9）。`dm/test-throughput-2`（令牌租约与自动扩缩）在换底、去掉只改生成物的提交，交回后进我的合并位。
