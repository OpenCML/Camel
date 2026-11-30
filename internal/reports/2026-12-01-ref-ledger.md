# 老 ref 的清理台账：123 条，判成三组，删掉 109 条、留 14 条

**一句**：`refs/heads` 下 `review/`、`seat/`、`archive/` 三个命名空间里 123 条老枝，每条按三行状态读一遍（最后提交、工作树、落后多少），判成"在做 / 已被取代 / 存档退场"；**已被取代 39 条与存档退场里的 70 条已"先打 tag 再删"**，留 14 条（在做 10、按名字闸跳过 2、按住待点头 2）。远端一条没动：这 123 条在 `origin/` 上**对应数为 0**。

## 判定口径（三行，照着重算）

1. **最后提交**：`git log -1 --format="%h %ci %s" <ref>` —— 表里的 `sha` 与 `时间` 两列就是它。
2. **工作树**：`git status --porcelain -uall` 的条数；只有被工作树持有的 ref 才实跑得起来，其余一栏写 `-`。工作树表由 `git worktree list --porcelain` 的 `branch refs/heads/<ref>` 行反查，`工作树` 列是该工作树目录名。
3. **落后多少 / 补丁在不在尖上**：`ahead` = `git rev-list --count origin/integration..<ref>`；`+N` = `git cherry origin/integration <ref>` 里以 `+` 开头的行数。**判法**：`+N = 0` 或 `ahead = 0` ⇒ **已被取代**（内容已在尖上）；被工作树持有，或 `+N > 0` 且最后提交在 12 小时内 ⇒ **在做**；其余 ⇒ **存档退场**。

## 结果与执行

- 判组：**在做 10 / 已被取代 39 / 存档退场 74**（10 + 39 + 74 = 123）。
- 执行：**已被取代 39 条全部**「`git cat-file -e <sha>` → `git tag archive/b-<名字>` → `git branch -D <ref>`」；**存档退场 70 条**同样处理（tag 前缀 `archive/c-`）；**存档退场里 2 条按住**——`seat/batch100`（a=70、+44）与 `seat/batch6`（a=32、+8）只打了 tag，等负责人点头再删；**按名字闸跳过 2 条**（`seat/merge-2`、`seat/merge-seat-doc`）；**在做 10 条一条没动**。
- 复核：`git for-each-ref refs/heads/review refs/heads/seat refs/heads/archive | Measure-Object -Line` = **14**（123 − 39 − 70 = 14）；新 tag `archive/b-*` 39 个、`archive/c-*` 72 个；每条删前都 `git cat-file -e <sha>` 验过对象在。
- 删除方式：只删本地 ref（`git branch -D`），不 `rm -rf`、不动工作树、不动远端。

## 台账（123 行；最后一列是勾选列"已删?"）

| ref | sha | 时间 | ahead | +N | 工作树 | 判定 | 已删? | 存档 tag |
|---|---|---|---|---|---|---|---|---|
| `seat/m1-varpaths2` | `b3e6910ee1` | 12-01 02:14 | 5 | 5 | - | 在做 | no | - |
| `seat/m1-varpaths` | `47512fb976` | 12-01 01:55 | 5 | 5 | - | 在做 | no | - |
| `seat/m1-diag-ssa` | `477c9902a3` | 12-01 01:46 | 4 | 3 | - | 在做 | no | - |
| `seat/m1-each-syntax` | `341dd53c1c` | 12-01 00:54 | 7 | 7 | - | 在做 | no | - |
| `seat/m1-access-atomic` | `879873f857` | 11-30 21:32 | 8 | 8 | - | 在做 | no | - |
| `seat/fix-2-1-reds2` | `54805b308a` | 11-26 16:22 | 1 | 1 | seat2 | 在做 | no | - |
| `seat/merge-tran` | `b36e90e907` | 11-25 01:05 | 1 | 1 | mergeff | 在做 | no | - |
| `seat/merge-vgi` | `dc505b6a53` | 11-24 22:52 | 1 | 0 | mergevgi | 在做 | no | - |
| `seat/instrument` | `9afc71882a` | 11-24 19:37 | 32 | 32 | merge1 | 在做 | no | - |
| `seat/merge` | `9cc2eeaa4b` | 11-24 17:18 | 14 | 10 | merge | 在做 | no | - |
| `seat/m1-cccover` | `31608b70dc` | 12-01 02:45 | 0 | 0 | - | 已被取代 | yes | `archive/b-seat-m1-cccover` |
| `seat/m1-editview2` | `584f5e6f7d` | 12-01 02:41 | 0 | 0 | - | 已被取代 | yes | `archive/b-seat-m1-editview2` |
| `seat/m1-startup2` | `2774fab82b` | 12-01 02:34 | 0 | 0 | - | 已被取代 | yes | `archive/b-seat-m1-startup2` |
| `seat/m1-editview` | `e24cdfebb8` | 12-01 02:15 | 0 | 0 | - | 已被取代 | yes | `archive/b-seat-m1-editview` |
| `seat/m1-step4` | `7c720c5c42` | 12-01 02:01 | 0 | 0 | - | 已被取代 | yes | `archive/b-seat-m1-step4` |
| `seat/m1-prl` | `e3463bc713` | 12-01 01:51 | 0 | 0 | - | 已被取代 | yes | `archive/b-seat-m1-prl` |
| `seat/m1-throughput` | `dd9dc3fb5f` | 12-01 00:55 | 4 | 0 | - | 已被取代 | yes | `archive/b-seat-m1-throughput` |
| `seat/m1-startup` | `f43372b5c4` | 12-01 00:54 | 7 | 0 | - | 已被取代 | yes | `archive/b-seat-m1-startup` |
| `seat/batch122` | `9c30ecd99d` | 11-30 04:51 | 2 | 0 | - | 已被取代 | yes | `archive/b-seat-batch122` |
| `seat/batch118` | `2f5a36fc28` | 11-30 04:37 | 1 | 0 | - | 已被取代 | yes | `archive/b-seat-batch118` |
| `seat/batch75` | `2504dad704` | 11-29 03:20 | 1 | 0 | - | 已被取代 | yes | `archive/b-seat-batch75` |
| `seat/batch74` | `84ecc2f681` | 11-29 02:40 | 1 | 0 | - | 已被取代 | yes | `archive/b-seat-batch74` |
| `seat/batch70` | `1197815f3a` | 11-29 01:49 | 1 | 0 | - | 已被取代 | yes | `archive/b-seat-batch70` |
| `seat/batch68` | `cd3238bf74` | 11-29 01:14 | 8 | 0 | - | 已被取代 | yes | `archive/b-seat-batch68` |
| `seat/batch66` | `1bb07a85fe` | 11-29 00:21 | 8 | 0 | - | 已被取代 | yes | `archive/b-seat-batch66` |
| `seat/batch65` | `f6b1939f64` | 11-29 00:14 | 1 | 0 | - | 已被取代 | yes | `archive/b-seat-batch65` |
| `seat/batch62` | `71d0bd4570` | 11-28 23:47 | 1 | 0 | - | 已被取代 | yes | `archive/b-seat-batch62` |
| `seat/batch57` | `f67ec55137` | 11-28 22:11 | 2 | 0 | - | 已被取代 | yes | `archive/b-seat-batch57` |
| `seat/batch52` | `3e469752e0` | 11-28 21:44 | 2 | 0 | - | 已被取代 | yes | `archive/b-seat-batch52` |
| `seat/batch50` | `817e79c362` | 11-28 21:01 | 1 | 0 | - | 已被取代 | yes | `archive/b-seat-batch50` |
| `seat/carrier-dtail` | `0070c131b0` | 11-28 10:06 | 1 | 0 | - | 已被取代 | yes | `archive/b-seat-carrier-dtail` |
| `seat/ic` | `c80efae34c` | 11-28 08:54 | 2 | 0 | - | 已被取代 | yes | `archive/b-seat-ic` |
| `archive/lane-opt-inline-89cfe650f5` | `ce80b542b3` | 11-28 04:47 | 6 | 0 | - | 已被取代 | yes | `archive/b-archive-lane-opt-inline-89cfe650f5` |
| `seat/golden18` | `f85f5a3752` | 11-28 02:13 | 6 | 0 | - | 已被取代 | yes | `archive/b-seat-golden18` |
| `seat/revert-merged` | `43b672be7d` | 11-27 23:20 | 1 | 0 | - | 已被取代 | yes | `archive/b-seat-revert-merged` |
| `seat/editview-tmp` | `ee6916ae40` | 11-27 23:06 | 1 | 0 | - | 已被取代 | yes | `archive/b-seat-editview-tmp` |
| `seat/revert-abort-fix-2` | `2ed987d1a6` | 11-27 20:00 | 1 | 0 | - | 已被取代 | yes | `archive/b-seat-revert-abort-fix-2` |
| `seat/revert-abort-fix` | `cc5d36a256` | 11-27 19:49 | 1 | 0 | - | 已被取代 | yes | `archive/b-seat-revert-abort-fix` |
| `seat/rec-ah` | `aeadbdc843` | 11-27 17:28 | 4 | 0 | - | 已被取代 | yes | `archive/b-seat-rec-ah` |
| `seat/onnx-tryrevert` | `bd9ab735ca` | 11-27 17:08 | 2 | 0 | - | 已被取代 | yes | `archive/b-seat-onnx-tryrevert` |
| `seat/rec-p` | `50ad435b19` | 11-27 13:15 | 1 | 0 | - | 已被取代 | yes | `archive/b-seat-rec-p` |
| `seat/rec-revert-ast` | `1a9b2e9d5e` | 11-27 13:05 | 1 | 0 | - | 已被取代 | yes | `archive/b-seat-rec-revert-ast` |
| `seat/rec-defun` | `d8319356a3` | 11-27 11:55 | 2 | 0 | - | 已被取代 | yes | `archive/b-seat-rec-defun` |
| `seat/cov-4` | `c54675ac1e` | 11-27 11:45 | 7 | 0 | - | 已被取代 | yes | `archive/b-seat-cov-4` |
| `seat/cov-3` | `d8cd5f67a2` | 11-27 11:44 | 7 | 0 | - | 已被取代 | yes | `archive/b-seat-cov-3` |
| `seat/cov-2` | `41311155ee` | 11-27 11:42 | 7 | 0 | - | 已被取代 | yes | `archive/b-seat-cov-2` |
| `seat/cov5` | `20e86eb2bb` | 11-27 05:58 | 3 | 0 | - | 已被取代 | yes | `archive/b-seat-cov5` |
| `seat/cov4` | `c71c532e20` | 11-27 05:57 | 3 | 0 | - | 已被取代 | yes | `archive/b-seat-cov4` |
| `seat/merge-5` | `ebc3dace51` | 11-26 05:46 | 2 | 0 | - | 已被取代 | yes | `archive/b-seat-merge-5` |
| `seat/batch132` | `962b869c92` | 11-30 09:56 | 4 | 1 | - | 存档退场 | yes | `archive/c-seat-batch132` |
| `seat/batch130` | `b9fab86787` | 11-30 09:44 | 4 | 1 | - | 存档退场 | yes | `archive/c-seat-batch130` |
| `seat/probe-e8` | `6dad388a54` | 11-30 09:29 | 16 | 13 | - | 存档退场 | yes | `archive/c-seat-probe-e8` |
| `seat/probe-ssa` | `2c1e7f2ec8` | 11-30 09:01 | 14 | 13 | - | 存档退场 | yes | `archive/c-seat-probe-ssa` |
| `seat/batch109-probe` | `7310c4ead4` | 11-30 07:55 | 14 | 5 | - | 存档退场 | yes | `archive/c-seat-batch109-probe` |
| `seat/car127` | `3e7c3b93c0` | 11-30 06:14 | 4 | 1 | - | 存档退场 | yes | `archive/c-seat-car127` |
| `seat/batch127` | `f05bc4a36a` | 11-30 06:12 | 3 | 1 | - | 存档退场 | yes | `archive/c-seat-batch127` |
| `seat/batch126` | `f871c6a819` | 11-30 05:59 | 3 | 1 | - | 存档退场 | yes | `archive/c-seat-batch126` |
| `seat/batch125` | `f153d891fb` | 11-30 05:36 | 3 | 1 | - | 存档退场 | yes | `archive/c-seat-batch125` |
| `seat/batch124` | `410b3c803a` | 11-30 05:16 | 2 | 1 | - | 存档退场 | yes | `archive/c-seat-batch124` |
| `seat/batch114` | `46427e45e5` | 11-30 03:53 | 2 | 1 | - | 存档退场 | yes | `archive/c-seat-batch114` |
| `seat/batch111` | `5f2f139b3b` | 11-30 03:17 | 2 | 1 | - | 存档退场 | yes | `archive/c-seat-batch111` |
| `seat/batch109` | `d9c6dbe47e` | 11-30 02:56 | 7 | 1 | - | 存档退场 | yes | `archive/c-seat-batch109` |
| `seat/batch108b` | `7d6cbb131f` | 11-30 02:39 | 2 | 1 | - | 存档退场 | yes | `archive/c-seat-batch108b` |
| `seat/batch105` | `c76af02129` | 11-30 01:51 | 2 | 1 | - | 存档退场 | yes | `archive/c-seat-batch105` |
| `seat/batch102` | `f3decbc6b6` | 11-30 01:10 | 2 | 1 | - | 存档退场 | yes | `archive/c-seat-batch102` |
| `seat/batch101` | `5012a942a3` | 11-30 00:34 | 2 | 1 | - | 存档退场 | yes | `archive/c-seat-batch101` |
| `seat/batch100` | `252a47e59e` | 11-30 00:23 | 70 | 44 | - | 存档退场 | no | `archive/c-seat-batch100` |
| `seat/batch99` | `6bd153256d` | 11-29 22:17 | 27 | 3 | - | 存档退场 | yes | `archive/c-seat-batch99` |
| `seat/batch96` | `d32db5dff1` | 11-29 10:51 | 3 | 1 | - | 存档退场 | yes | `archive/c-seat-batch96` |
| `archive/lane-rules-8` | `ce43361246` | 11-29 09:44 | 2 | 1 | - | 存档退场 | yes | `archive/c-archive-lane-rules-8` |
| `archive/lane-escape-page` | `8518d25879` | 11-29 09:39 | 1 | 1 | - | 存档退场 | yes | `archive/c-archive-lane-escape-page` |
| `archive/lane-backlog-receipts` | `c9fcdb72cc` | 11-29 09:35 | 2 | 2 | - | 存档退场 | yes | `archive/c-archive-lane-backlog-receipts` |
| `archive/lane-collab-rules` | `dbcc1c09c1` | 11-29 09:08 | 2 | 2 | - | 存档退场 | yes | `archive/c-archive-lane-collab-rules` |
| `archive/lane-each-tails-red` | `3602d507be` | 11-29 07:33 | 1 | 1 | - | 存档退场 | yes | `archive/c-archive-lane-each-tails-red` |
| `archive/lane-each-tails` | `461e599608` | 11-29 07:28 | 1 | 1 | - | 存档退场 | yes | `archive/c-archive-lane-each-tails` |
| `seat/batch86` | `a5d23815ff` | 11-29 05:53 | 12 | 8 | - | 存档退场 | yes | `archive/c-seat-batch86` |
| `archive/lane-progen-cut` | `87b32259ea` | 11-29 05:40 | 11 | 8 | - | 存档退场 | yes | `archive/c-archive-lane-progen-cut` |
| `seat/batch85` | `35177f6b7f` | 11-29 05:17 | 12 | 8 | - | 存档退场 | yes | `archive/c-seat-batch85` |
| `seat/batch81` | `b12fa68595` | 11-29 04:23 | 8 | 1 | - | 存档退场 | yes | `archive/c-seat-batch81` |
| `seat/batch80` | `e1744f7de2` | 11-29 04:17 | 8 | 6 | - | 存档退场 | yes | `archive/c-seat-batch80` |
| `seat/batch78` | `c0fa3eae58` | 11-29 04:01 | 16 | 1 | - | 存档退场 | yes | `archive/c-seat-batch78` |
| `seat/batch73` | `d28bbccdb6` | 11-29 02:31 | 22 | 3 | - | 存档退场 | yes | `archive/c-seat-batch73` |
| `seat/batch64` | `d8ef3ec991` | 11-29 00:06 | 6 | 2 | - | 存档退场 | yes | `archive/c-seat-batch64` |
| `seat/batch63` | `ce55c71979` | 11-28 23:51 | 23 | 5 | - | 存档退场 | yes | `archive/c-seat-batch63` |
| `seat/batch61` | `50dc2b8432` | 11-28 23:05 | 19 | 5 | - | 存档退场 | yes | `archive/c-seat-batch61` |
| `archive/enter-shape-wip` | `871a4f2615` | 11-28 21:16 | 3 | 1 | - | 存档退场 | yes | `archive/c-archive-enter-shape-wip` |
| `seat/batch40` | `91a90f0cdf` | 11-28 18:06 | 14 | 4 | - | 存档退场 | yes | `archive/c-seat-batch40` |
| `seat/batch39` | `d63cd15c42` | 11-28 18:04 | 6 | 5 | - | 存档退场 | yes | `archive/c-seat-batch39` |
| `seat/batch29` | `4125395530` | 11-28 16:53 | 4 | 1 | - | 存档退场 | yes | `archive/c-seat-batch29` |
| `seat/batch21` | `7a03db25d8` | 11-28 16:03 | 9 | 2 | - | 存档退场 | yes | `archive/c-seat-batch21` |
| `seat/batch12` | `f95983a23e` | 11-28 14:27 | 8 | 1 | - | 存档退场 | yes | `archive/c-seat-batch12` |
| `archive/modules-baseline-read` | `a47657e74b` | 11-28 13:25 | 1 | 1 | - | 存档退场 | yes | `archive/c-archive-modules-baseline-read` |
| `seat/probe-argp` | `9a0fb5fc57` | 11-28 11:39 | 12 | 3 | - | 存档退场 | yes | `archive/c-seat-probe-argp` |
| `seat/t1` | `1dd7e26c8c` | 11-28 11:05 | 17 | 4 | - | 存档退场 | yes | `archive/c-seat-t1` |
| `seat/batch7` | `fb01ea95ca` | 11-28 10:58 | 21 | 4 | - | 存档退场 | yes | `archive/c-seat-batch7` |
| `seat/batch6` | `86e61cb009` | 11-28 10:49 | 32 | 8 | - | 存档退场 | no | `archive/c-seat-batch6` |
| `seat/carrier-argp2` | `d3287fd4f4` | 11-28 09:50 | 11 | 3 | - | 存档退场 | yes | `archive/c-seat-carrier-argp2` |
| `seat/carrier-argp` | `60d35fa3a4` | 11-28 09:16 | 10 | 3 | - | 存档退场 | yes | `archive/c-seat-carrier-argp` |
| `seat/opt-inline-net` | `79cf0fb1e0` | 11-28 08:45 | 1 | 1 | - | 存档退场 | yes | `archive/c-seat-opt-inline-net` |
| `seat/carrier-ccl` | `224aeff25b` | 11-28 06:41 | 5 | 1 | - | 存档退场 | yes | `archive/c-seat-carrier-ccl` |
| `seat/merge-2` | `cd556ea725` | 11-28 05:12 | 1 | 1 | - | 存档退场 | no | `archive/c-seat-merge-2` |
| `archive/lane-opt-inline-pre-rebase` | `4fc2dcd735` | 11-28 04:22 | 6 | 1 | - | 存档退场 | yes | `archive/c-archive-lane-opt-inline-pre-rebase` |
| `seat/fshdev-tier4` | `eee4934328` | 11-28 04:16 | 1 | 1 | - | 存档退场 | yes | `archive/c-seat-fshdev-tier4` |
| `seat/fshdev-tier` | `904d78b98e` | 11-28 03:19 | 1 | 1 | - | 存档退场 | yes | `archive/c-seat-fshdev-tier` |
| `seat/doc3` | `407c7831dd` | 11-27 21:38 | 5 | 3 | - | 存档退场 | yes | `archive/c-seat-doc3` |
| `seat/doc2` | `f040803c04` | 11-27 21:37 | 3 | 2 | - | 存档退场 | yes | `archive/c-seat-doc2` |
| `seat/doc` | `9a2e44c82c` | 11-27 21:23 | 1 | 1 | - | 存档退场 | yes | `archive/c-seat-doc` |
| `seat/merge-seat-doc` | `9a2e44c82c` | 11-27 21:23 | 1 | 1 | - | 存档退场 | no | `archive/c-seat-merge-seat-doc` |
| `seat/rec-ag` | `b3fc86f904` | 11-27 17:19 | 8 | 3 | - | 存档退场 | yes | `archive/c-seat-rec-ag` |
| `seat/rec-af` | `863a2c2916` | 11-27 17:18 | 4 | 2 | - | 存档退场 | yes | `archive/c-seat-rec-af` |
| `seat/rec-ae` | `2263c24f47` | 11-27 17:17 | 2 | 1 | - | 存档退场 | yes | `archive/c-seat-rec-ae` |
| `seat/rec-ac` | `3f713f172e` | 11-27 16:52 | 4 | 2 | - | 存档退场 | yes | `archive/c-seat-rec-ac` |
| `seat/rec-x` | `ce78b98196` | 11-27 15:13 | 5 | 2 | - | 存档退场 | yes | `archive/c-seat-rec-x` |
| `seat/cov10` | `e133cb8592` | 11-27 07:45 | 3 | 1 | - | 存档退场 | yes | `archive/c-seat-cov10` |
| `seat/cov9` | `7130117a16` | 11-27 07:45 | 3 | 1 | - | 存档退场 | yes | `archive/c-seat-cov9` |
| `seat/cov3` | `eaa30c377b` | 11-27 05:56 | 3 | 1 | - | 存档退场 | yes | `archive/c-seat-cov3` |
| `seat/gen-artifacts` | `a248ce3716` | 11-27 05:37 | 2 | 2 | - | 存档退场 | yes | `archive/c-seat-gen-artifacts` |
| `seat/cov-table` | `ffad6f81b4` | 11-27 05:35 | 7 | 2 | - | 存档退场 | yes | `archive/c-seat-cov-table` |
| `seat/ast-batch8` | `94b44ce50b` | 11-27 05:35 | 5 | 1 | - | 存档退场 | yes | `archive/c-seat-ast-batch8` |
| `seat/ast-row4` | `b46c3c067f` | 11-27 04:28 | 14 | 2 | - | 存档退场 | yes | `archive/c-seat-ast-row4` |
| `seat/ast-row3` | `4d4150c3e6` | 11-27 04:26 | 12 | 1 | - | 存档退场 | yes | `archive/c-seat-ast-row3` |
| `seat/m3-ps2` | `e840db7ccb` | 11-24 21:40 | 1 | 1 | - | 存档退场 | yes | `archive/c-seat-m3-ps2` |
| `seat/promote` | `4e24187f7a` | 11-24 20:58 | 3 | 3 | - | 存档退场 | yes | `archive/c-seat-promote` |

## 重算与复核

```text
git for-each-ref --format="%(refname:short)" refs/heads/review refs/heads/seat refs/heads/archive
# 每条：git log -1 --format="%h %ci %s" <ref>；git status --porcelain -uall | wc -l；
#       git rev-list --count origin/integration..<ref>；git cherry origin/integration <ref> | grep -c "^+"
git for-each-ref refs/heads/review refs/heads/seat refs/heads/archive | wc -l   # 现在应为 14
git tag -l "archive/b-*" | wc -l   # 39
git tag -l "archive/c-*" | wc -l   # 72
```

**尖**：`origin/integration d589225dd4`（本页每条读数都在这个尖上取；`ahead`/`+N` 都相对它）。
