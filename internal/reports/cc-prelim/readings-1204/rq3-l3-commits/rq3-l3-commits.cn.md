# RQ3-L3（提交数）：四条流水线各提交几次、是否全部成立

决策者 `D-1204-130`(4)：L3 改成"提交数"规格。程序 `training-chain-n4.cml`（§5.3，sha256 `18c337b9…83074c`，逐字 `18c337b9a35934b10197440ec876a04d57c2ac3a0e7f2cf52520941dab83074c`），四条流水线各跑一次，只取计数，**不计时**。

- 装：**profile 装** `/home/zjwei/camel-work/f0800/out/install-Profile-f555a`（`RelWithDebInfo`，footprint `fcad783bbe20_archive/bare_integration_20261128_7829_gf555af72e1`，revision `f555af72e1…`，`bin/camel` sha256 `e3986880c75b9751bbd30eca91e131c22e65341330c16d36c069c7f1a6af0458`）；`commit_check_counts` 只在 profile 装编译进去（`camel::profile::kProfile`），所以用它——**这里没有任何时间是读数**。
- 窗口：`2026-12-04T10:03:52` – `10:03:56`（+08:00），宿主 `88zjwei`，32 核，`load1 = 34.47 24.93 26.41` ⇒ 标 **`prelim` / `prelim-not-quiet`**（提交数不随负载变）。
- 遍序列里带 `std::profile commit_check_counts=true`；`tiered` 是默认，`--commit-check all` 另跑一组作对照。

## 四条流水线（默认分档 `tiered`，四行即主读数）

| # | 遍序列 | 提交数 | `asked` 合计 | 全部成功 | `rc` |
|---|---|---|---|---|---|
| P1 | `std::fvm` | **6** | 4 | **是** | 0 |
| P2 | `std::macro std::fvm` | **7** | 6 | **是** | 0 |
| P3 | `std::macro std::opt std::fvm` | **14** | 19 | **是** | 0 |
| P4 | `std::macro jit::compile tiles::compile std::fvm` | **8** | 10 | **是** | 0 |

**四条都跑完了程序，没有一次提交被判失败**，也没有 `*_stated` 那类失败。四条打印的答案一致（`loss=1.150550022088423`、`rows=256 maxabs=0.0 maxout=5.2761245`）；P3 的第一行不同是当然的：`std::opt` 在程序跑之前就把图改了（`cse nodes_before=18 nodes_after=18`，其余三条是 `6 → 6`）。

### `commit_check` 计数原文（逐行）

```
P1  [commit-check-count] tier=tiered committed_graphs=206 before_graphs=206 encoded=1 asked=1
    [commit-check-count] tier=tiered committed_graphs=2 before_graphs=2 encoded=1 asked=1
    [commit-check-count] tier=tiered committed_graphs=1 before_graphs=1 encoded=1 asked=1
    [commit-check-count] tier=tiered committed_graphs=1 before_graphs=1 encoded=0 asked=0
    [commit-check-count] tier=tiered committed_graphs=1 before_graphs=1 encoded=1 asked=1
    [commit-check-count] tier=tiered committed_graphs=1 before_graphs=1 encoded=0 asked=0

P2  206/206 encoded=2 asked=2 | 178/178 encoded=1 asked=1 | 2/2 encoded=1 asked=1 |
    1/1 encoded=1 asked=1 | 1/1 encoded=0 asked=0 | 1/1 encoded=1 asked=1 | 1/1 encoded=0 asked=0

P3  206/206 e=2 a=2 | 178/178 e=2 a=2 | 12/12 e=5 a=5 | 8/8 e=2 a=2 | 5/5 e=3 a=3 |
    5/5 e=0 a=0 | 5/5 e=1 a=1 | 4/4 e=0 a=0 | 4/4 e=1 a=1 | 4/4 e=1 a=1 |
    1/1 e=1 a=1 | 1/1 e=0 a=0 | 1/1 e=1 a=1 | 1/1 e=0 a=0

P4  206/206 e=2 a=2 | **180/178** e=4 a=4 | 14/14 e=1 a=1 | 2/2 e=1 a=1 |
    1/1 e=1 a=1 | 1/1 e=0 a=0 | 1/1 e=1 a=1 | 1/1 e=0 a=0
```

（`committed_graphs / before_graphs / encoded / asked`；完整逐字在 csv 的 `counter_lines_verbatim` 列。）P4 第二行是 **180 / 178**：`jit::compile` 与 `tiles::compile` 那次提交发布的图比提交前多 2 张，属正常，不是失败。

## `--commit-check all` 对照组：四行全在同一处失败

为了不留"是不是分档把检查省掉了"这个疑问，同一批命令加 `--commit-check all` 又跑了一组：**四条流水线全部 `rc=1`，都停在第一个提交**，计数原文只有一行，随后同一个诊断：

```
[commit-check-count] tier=all committed_graphs=206 before_graphs=206 encoded=<1|2> asked=206
error[RuntimeDiag::PassEffectBeyondType]: '<std::fvm 或 std::macro>' committed a graph that reaches past the effect its own type declares: node 4 of graph 'opt::merge_round<<m: Net> (x: f32[...], y: f32[...]) => float pure>' (a call), in a graph whose type declares nothing, makes an access no clause can name (write unknown): the function value it runs publishes no resource clause (its type promises nothing), so nothing says what it reaches -- the commit would publish a body that reaches past its own declared effect
```

- 判据：`RuntimeDiag::PassEffectBeyondType`；点名处：**`node 4 of graph 'opt::merge_round<…> (x: f32[…], y: f32[…]) => float pure>'`**（一句原文见 csv 的 `diagnostic_first_sentence`）。
- 四条的区别只在诊断首词是 `'std::fvm'`（P1）还是 `'std::macro'`（P2/P3/P4）——就是当场失败的那个提交所在的遍。
- **这不是把 0 提交当成功**：这一组一行都没少记，`all` 档就是第一提交即失败；主读数的 6/7/14/8 是默认分档下真实发生的提交，四条都 `rc=0`。

## 读这份东西时不要做的四件事

1. 不要拿它当计时：profile 装会在 stdout 打自己的耗时表与 hints，本页一个都没读。
2. 不要把 `all` 档的 `asked=206` 与 `tiered` 的 `asked=1/2/5…` 混算：一个是"每图六项检查"，一个是"只问本次重新编码的图"。
3. 不要说"四条全绿"而不说分档：默认分档全绿，`all` 档四处全红，同一处。
4. 不要把这 206 张图与 R7 那套的 `programs=41` 对照：不是同一个计数对象。

## 复现

```bash
cd /home/zjwei/camel-work/f0800
export CAMEL_HOME=$PWD/out/install-Profile-f555a
P=benchmarks/cc/paper-data/training-chain-n4.cml
out/install-Profile-f555a/bin/camel $P std::profile commit_check_counts=true std::fvm
out/install-Profile-f555a/bin/camel $P std::macro std::profile commit_check_counts=true std::fvm
out/install-Profile-f555a/bin/camel $P std::macro std::opt std::profile commit_check_counts=true std::fvm
out/install-Profile-f555a/bin/camel $P std::macro jit::compile tiles::compile std::profile commit_check_counts=true std::fvm
# 对照组：每条前面加 --commit-check all
```

原始产物：宿主 `/tmp/rq3-l3/<p{n}-{tier}>.out|.err` 与 `/tmp/rq3-l3-run.log`；脚本 `D:\Temp\cc-eval\rq3-l3\rq3-l3.sh`。