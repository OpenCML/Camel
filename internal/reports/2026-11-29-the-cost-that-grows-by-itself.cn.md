# 一条自己会长大的成本：`plan_launch.probe_and_selection` 的 8 s，而不是 45 s

车道 `lane-backend-speed`，工作树 `D:\Projects\Camel-wt\backend-speed`，宿主 `88zjwei`，树尖
`a5a17d76da`，量于 2026-11-29 17:25–17:35（`[load]` 40–62 且从不静）。全部是只读取数与对照实验：
没有改 `src/`、没有改计划、没有改预算。

这一页是给**下一条被它越线拦住的车**看的：`44.76 s`（过）与 `50.74 s`（越线）**不是两个性能点，
是同一条贴在线上走的曲线在两种争用下的两个样本**。没有这一页，下一个人会拿 `50.74` 当基线去
"修慢"，或者直接抬 `timeout_ms` 再把同一件事延后几天。

## 一、三次单跑（按闸门的形式：`--jobs=1 --entry=`）

```
run1 17:29:10  [PASS] plan_launch.probe_and_selection  7.82 s   [load] 62.37 -> 56.96 (1m)
run2 17:29:20  [PASS] plan_launch.probe_and_selection  7.89 s   [load]             57.29 (1m)
run3 17:29:29  [PASS] plan_launch.probe_and_selection  8.48 s   [load]             55.54 (1m)
[SUMMARY] total: 1, pass: 1, fail: 0        （三次同）
[provenance] tip a5a17d76dad2e2949f71918b12acd9f239b1a8d0 | binary built 2026-11-29T16:53:52 | tier fast | jobs 1
整份 plan 过一次闸门：plan_launch.probe_and_selection **9.40 s**，[load] 55.46 -> 58.11，total: 3, pass: 3
```

**这块对不上，而且是这一页最值钱的一句**：今晚早些时候同一条用例的读数是 `44.76 s`（过）与
`50.74 s`（越线，`[load] 37.5`），而这里在**更高的负载**（55–62）上只有 `7.82–9.40 s`。
差的 4–5 倍只能来自主机争用：这条用例**串行启动 6 个 `node` 进程**（见第三节），任何争用都被放大
6 倍。

> **`44.76 / 50.74` 是"争用 × 曲线"的乘积，不是这条用例的稳态成本。**
> 拿 `50.74` 当基线去比较以后的读数，比不比较更糟。

## 二、因果对照：那 8 s 里 7.6 s 不是这条用例的活

同一条树、同一份 binary、同一份用例代码，**只换结果根**（`CAMEL_TEST_RESULTS_ROOT`）：

```
结果根指向空目录（N=0）：  2.53 s   2.75 s        ← 这条用例真正的工作：6 次嵌套启动 × 0.1 s 的测试
真实结果根（N=100 目录）：10.41 s  10.06 s        ← 同一件事，多出 7.6 s
```

⇒ **−73%**。多出来的部分是每次启动都要把 `test/results/log` 下**每一个 run 目录的 `summary.json`
读一遍**（`pruneRunnerOutput` 的保留判定），6 次嵌套启动就是 6 遍。

## 三、它由什么构成：6 次嵌套，不是 10 次

`test/tools/plan-launch.test.mjs` 在 `:75 / :79 / :85 / :87 / :90 / :92` 处 `spawnSync` 六次
`test/tools/run-tests.mjs`（各带一份极小的 fixture plan）。单次嵌套实测：

```
nested1 2.04 s    nested2 2.48 s    nested3 2.49 s      （另一次 --jobs 1：2.05 s）
其中 [SPLIT] build 0.0 s, test 0.1 s  ⇒  >90% 是启动开销，不是测试本身
```

一次启动的 `node --cpu-prof` 自耗时（合计 1782 ms）：

```
  715 ms  failuresRecorded    test/tools/runner-output.mjs:213      ← 每个 run 目录读一次 summary.json
  288 ms  readFileUtf8 / 286 ms readFileSync
  144 ms  spawnSync           （git rev-parse / git status）
   86 ms  idle / 71 ms GC / 27 ms readdir
```

**`git` 已排除**：本树 `git status --porcelain --untracked-files=no` 只要 0.01–0.02 s；把 `git`
换成立即失败的假二进制，整次启动仍是 1.63 s（对照 1.60–1.70 s）——git 不是这根曲线。

## 四、为什么不换 sha 也能证明"树在长"

源码树不是自变量：`9ac769731d` 是 9777 个 tracked 文件 / 487 个 plan 文件，`a5a17d76da` 是
9769 / 487，差 **0.08%**；启动 profile 里也没有任何 `test/plans` 扫描。换 sha 只会得到两个噪声点。
把自变量换成**结果树**，得到的是一条能重复的斜率：

```
合成的结果根（每个目录放一份真实 summary.json），同一条用例整跑：
  N=0    2016 ms
  N=25   2153 ms
  N=50   6141 ms
  N=100  9823 ms        ⇒ 从 2.0 s 到 9.8 s；斜率 ≈ **76 ms / 目录**（对整条用例）
直接量读这 100 个 summary.json：**1296 ms**
```

## 五、为什么结果树无界

```
test/tools/runner-output.mjs:67   export const RUN_DIRS_KEPT = 20
test/tools/runner-output.mjs:184  "a directory whose summary.json records failed tests is kept
                                   whatever its age"
实测（2026-11-29 17:27，宿主）：test/results/log 下 **100 个 run 目录、3.4 GB**；
其中 **82 个 summary.fail > 0 ⇒ 永久保留**，只有 18 个受 RUN_DIRS_KEPT 约束；
按名字里的日期：**11-28 的 65 个、11-29 的 37 个 ⇒ 今天一天长了 37 个**。
summary.json 共 **244.3 MB**（均 2.5 MB、最大 14.7 MB）；最大的那个里
`test_timings: array[9920]` —— 一个 15 MB 的文件，只为了读出其中一个整数 `summary.fail`。
```

⇒ 任何**含红**的 gate 跑都会永久留下一个目录（今晚每条车道每跑一次都留一个），而这条用例每次启动
都要把**全部**目录的 `summary.json` 读一遍。**这就是"树在长 ⇒ 启动在长"的那棵树。**

## 六、判词

**越线不是某处变慢**：这条用例的稳态成本是 8–9 s，4× 线在 45 s（`timeout_ms = 180000`），
它离红线还有 5 倍。**它是把「结果树无界增长」翻成了秒**：斜率 76 ms/目录、今天 +37 个目录
⇒ **+2.8 s/天**。**提预算只会把同一件事延后几天**（今天 8 s，一周后 28 s，两周后回到线上）；
要动就动两处之一：

1. **给保留判定一个小账本**：写 run 目录时另写一个几十字节的 `verdict.json`（只含 `fail` 数），
   `failuresRecorded` 读它而不是读 2.5–14.7 MB 的 `summary.json`。一处改动，砍掉 7.6 s 里的绝大部分，
   且不改"保留谁"的语义。
2. **给失败目录也设上限**（例如"最近 N 个 + 今天"），否则结果树仍然无界。

另外：这条用例**串行 spawn 6 个 node**，天生不适合快层——即使成本降到 2 s，争用仍会把它推上去，
`timeout_ms` 抬到多少都只是挪线。

## 七、能反驳这一页的读数（三条，原样留着）

- **若它其实恒定**：三次单跑应相差 <5%。实测 `7.82 / 7.89 / 8.48`（+8%），而**空结果根 2.0–2.8 s
  vs 100 目录 9.8–10.4 s** ⇒ 不恒定。
- **若多出来的 7.6 s 不是 prune**：把 `CAMEL_TEST_RESULTS_ROOT` 指向空目录后它应仍 ~10 s。
  实测 2.5 s ⇒ 这一条反驳不成立。
- **若源码树才是那根曲线**：启动 profile 里应出现 `test/plans` 扫描，或两个 sha 的源树规模应差到
  能解释 13%。实测：没有扫描、两 sha 差 0.08% ⇒ 这一条反驳也不成立。

## 八、什么时候该重读这一页

- 这条用例**再次越线**时：先看 `test/results/log` 的目录数（`ls -1 test/results/log | wc -l`），
  再决定是"主机争用"还是"曲线又长了一截"；**不要**先怀疑用例变慢。
- 有人提议**抬 `timeout_ms`** 时：这一页给的是斜率与每天增量，抬之前先算能撑几天。
- `RUN_DIRS_KEPT` 或 `summary.json` 的形状被改动时：第三节与第五节的数字会变，判词要重算。