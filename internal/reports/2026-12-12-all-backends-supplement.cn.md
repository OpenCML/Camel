# 全后端补读（同一选择集，12 个后端）：`fa4f747b88`

**这份是补读，不是晋级记录。** 它不改变 204 号已发布这件事，也不构成新的闸门；它补的是 204 那趟没检查的一个方向——**非默认后端的副本上有没有新红**。

## 为什么补

204 那趟的 `backends.read = "fvm"`（`why: default (fvm)`）：用例与计划改动不涉及 `src/`，工具按默认只读了默认后端。于是 `new_reds 0` 只在"读到的 5610 条"上成立；基线红里 102 条属于其他后端的副本，**本趟未读**——而未读既不是红也不是绿，**新红必须读到才判得出**。

## 读数

```
job        20261212-024150-fa4f747b
tip        fa4f747b88d843e1bcdf97f001e1d70d25a8b188      （= 发版目标，与 204 同一棵树）
命令       internal/tools/camel-remote.ps1 -Path <座位树> -Plan test/plans -Backends all
           -Tier fast -Reserved -Kind promote -Build release -FetchFile summary.json -FromThisRun
           （promote.mjs 没有 --backends / --no-publish 两个参数，报错原文 unknown argument；
            改后端只能走 --layer 模板，--publish 是 opt-in，不带即不发布）
[SUMMARY]  total: 8287, pass: 7915, fail: 285, skip: 73, skipped by build: 46,
           known failures: 5, not run: 9
           无 `killed by a signal` 栏 ⇒ 崩溃 0；timeouts_rerun 0
readings   total 8287 / pass 7915 / fail 294 / skip 73 / known 5
红表       294 行（表头：`# 299 failed in this layer; 5 taken in as known; 294 left in this table`）
后端       backendsRead = fvm, gir, inline_fvm, inline_jit, inline_jit_hot_threshold0,
           inline_nvm, jit, jit_hot_threshold0, nvm, prl, prl_fanout_all, prl_no_bytecode（12 个）
           backEndsNotSelected = 0        ⇒ **未读 0**（204 那 102 条全部读过）
比较       against 2026-12-12-promotion-203-reds.tsv（203 的全后端表）；new_reds 1
           各后端组新红：fvm 0 / nvm 0 / jit 0 / prl 0 / gir 等 0
耗时       [SPLIT] build 15.1 s, test 144.0 s；gpu-plans 检查 transfer 21.0 s + build 21.7 s +
           plan 267.5 s；measure 5m54s
```

## 那一趟唯一的新红不是代码红

```
gpu.tiles  devices.omitted_prefers_device_zero  assertion
  compare_to target not found: devices.ordinal_runs_on_device_zero
对子      [SKIP] devices.ordinal_runs_on_device_zero
          [INFO] precondition not met (node test/tools/free-device.mjs): no idle CUDA device:
                 all 8 cards on this host are held by another process (card 0 23133/24576 MiB)
```

计划里这一对写的是**同一个前置、说好一起跳**（`test/plans/gpu/tiles.plan.toml:2001-2005` 的注释，`2006` 与 `2021` 各写 `skip_unless`），这一趟**只有目标跳了**，于是断言去找一个没跑过的对子。⇒ 红在"**一对没同跳**"，不在产品；它跑 `std::fvm`、无后端后缀，也不在 202/203/204 三张表里。宿主当时 `1m load 30.72 > 8`（摘要里也会打出"readings taken now are not comparable to quiet-host readings"）。已开卡（门控 + 安静宿主上点名复核）。

## 两处记录与读数不一致，写在这里免得下一个读者读反

1. **record 的 `backends.read` 由选择文件（`--changed --list-backends`）算出、不听 `--layer` 模板**：这一趟真读 12 个后端（`layer-summary.json` 的 `backendsRead`、`total 8287` 也是全读的形状），而 record 仍写 `fvm` 并附一句"其余副本没读"。**读数对、记录不对**，已开卡归元层。判"这趟读了哪些后端"要以 `layer-summary.json` 为准。
2. **作业目录与树**：这一趟不发布，所以只留下一份作业目录里的红表（`D:\Temp\camel-gate-state\promotion\20261212-024150-fa4f747b\reports\`），**没有进仓库的晋级记录**。这也意味着这份页里引用的绝对值只有"那一趟"这一个出处；引用时连同 job id 一起引。

## 一处过程中的偏差（判断正确，记下来）

第一趟用了默认 `--tip`（= `origin/integration` = 204 的记录提交），1 分钟内取消重起在第一趟的对照点上：**204 的窄表当基线时，所有旧的非 fvm 红都会以"新红"冒出来**，那是假读数。⇒ **换读法的对照必须同选择集、同基线口径**；**取消一趟的判据不是"它慢"，是"它的基线口径与这次对照不是一回事"**。