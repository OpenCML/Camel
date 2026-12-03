# `RQ2-2` — handing the trained network to ONNX Runtime against calling it directly

**一行结论：** 同一个跑完训练的程序里，`onnx::run` 的**第一次**推理比直接调用慢 **718 倍**（逐轮比的中位；
7 次独立进程，区间 154–1524），直接调用本身是 **0.1119 ms**；两侧的答案**逐位相同**（7/7 `max_abs=0.0`，
`logits_sum=-192.71596`）。

## 量的是什么

`benchmarks/rq2/c3_onnx_vs_direct.cml`，用 `std::fvm` 跑，7 次独立进程（7/7 全部有效，无丢弃）。三处计时都在
程序里用 `time::timed` 圈住，报的是毫秒：

| 项 | 含义 | 中位 | 区间（7 次的最小–最大） |
|---|---|---|---|
| `direct_ms` | 训练好的 MLP **直接调用**一次 | **0.1119** | 0.0963 – 0.3696（7 次里 **6 次落在 0.096–0.135**，一次 0.3696） |
| `build_ms` | `onnx::model` **开 session**，单列、不算进推理 | 71.21 | 66.07 – 88.40 |
| `onnx_first_ms` | 刚建好的模型上**第一次** `onnx::run` | 69.13 | 36.86 – 183.46 |
| `onnx_warm_ms` | 同一个模型上**第二次** `onnx::run` | 24.98 | 8.87 – 52.15 |

比值是**同一次运行内配对**算出来的（分子分母来自同一个进程的同一轮），不是把两个中位数相除。

**这七行现在也在树里**：`readings-1204/rq2-2-onnx-vs-direct.csv` 是仓外那份 CSV 的逐字转录（源文件 sha256
记在 `readings-1204/rq2-2-onnx-vs-direct.meta.json`），`0.1119 ms` 这个单点因此可核对；**原始 `stdout.txt`
仍不入库**（定版前不动），它和四份仓外源文件一起留在 `D:\Temp\rq2-2-batch\`。树内另有程序
`benchmarks/rq2/c3_onnx_vs_direct.cml` 与计划文件，所以这条读数在仓库内可复现。

## 两条口径（写死，防止被混用）

1. **`718×` 是逐轮比的中位，不是中位数之比。** 7 次的比值是 419.0 / 1365.5 / 851.3 / 373.4 / 1524.0 / 154.1 /
   717.8，中位 **717.8 → 718×**（区间 154–1524）。把两个中位数相除是 `69.13 / 0.1119 = 618×`。**两者不可互换**：
   718× 说的是"典型一轮里慢多少倍"，618× 是"中位数的比"，口径不同、数值差 16%。
2. **`ratio_warm` 不当点值引用。** 热态那一侧的比值随每个进程的状态抖动很大（7 次之间跨一个数量级），
   引用任何一个单值都会把抖动当成读数。本页只把它记在 CSV 里，论文里不写它的点值。

## 与 claim 的关系

claim 写的是「`std::fvm` 上 `\mock{?}` ms，直接调用 2.1 ms」。**claim 里的 "2.1 ms direct" 不是本程序的
direct**（本程序的 direct 是 0.1119 ms）——两者不是同一个调用、也不是同一个程序，不能拿 2.1 ms 当分母。本页
只给本程序的配对读数，不向 claim 的数做任何折算。

## 答案一致

7/7 次都是 `agreement=same-digest`、`max_abs=0.0`（两侧输出**逐位相同**，1024 个输出）、
`logits_sum=-192.71596`、`logits_mean=-0.18819917738437653`。这三个数字与更早那份独立程序
（`benchmarks/rq2/c3_onnx_run.cml`，`internal/reports/cc-prelim/c3-onnx-run-phases-prelim.csv`）打印的
`logits_sum / logits_mean` **是同一组数字**——所以两份读数可以当"同一张网络、同一份数据"对照，但它们是
不同程序、不同二进制上的两次测量，不是重复测量。

## 命令、run、出处

```
internal/tools/camel-remote.ps1 -Path <tree> -Build release \
  -Plan benchmarks/cc/paper-data/rq2-2-onnx-vs-direct.plan.toml -Tier all -Jobs 2 -NoGpuWatch \
  -FetchFile 'pass/rq2-2-onnx-vs-direct/onnx_vs_direct/stdout.txt' -FromThisRun
```

- run `20261204_040639_4968_bwny`，输出取自 `pass/`（即该用例通过），程序自己打印
  `RQ22 tree=719a4b0f4cde166b0d1d719ff7707ce0dd0aea08 reps=7/7 exit=0`
- 尖 `719a4b0f4cde166b0d1d719ff7707ce0dd0aea08`，`dirty=false`；二进制
  `/home/zjwei/camel-work/wt-witness/out/latest/bin/camel`，sha256 `9e619e7fc3672ec4d23289cafcc38af99f11e33b661a896629e48cbd4af92dba`
- 宿主机 `tangshan88`（Linux 6.8.0-138，32 核），起跑前 1 m 负载 `23.55 38.42 49.47`、跑完 `24.30 38.33 49.38`
- 开始 `2026-12-04T04:07:06+0800`，结束 `04:07:15+0800`
- 树外留档：`D:\Temp\rq2-2-batch\onnx-run-vs-direct.csv`（7 行逐次）、`meta.json`（定义、出处、区间）；
  程序与计划在树内 `benchmarks/rq2/c3_onnx_vs_direct.cml` 与 `benchmarks/cc/paper-data/rq2-2-onnx-vs-direct.plan.toml`
- 该计划文件的注释里写的是 `-Build profile`——那是 profile 构建那次对照用的命令；**本页这三组数取自 Release 构建的那一次**
  （run `20261204_040639_4968_bwny`）。两次不能混：profile 构建的数字另有一次读数，不在本页。

## 限制

- **这是负载下的读数**（1 m 负载 23–49），不与安静窗读数比较；`onnx_first` 的区间（36.86–183.46）主要就是
  这一段负载与 ONNX Runtime 会话首次执行本身的抖动，本页不把它当精度。
- 7 次是 7 个独立进程，不是同一个进程里跑 7 遍：每次都要重开 session（`build_ms` 就是这个开销），
  所以 `build_ms` 与 `onnx_first_ms` 都含"冷"的部分，**不拆**成两张表。
- `direct_ms` 的 0.1119 是本程序的直接调用；它与 claim 的 2.1 ms 不是同一个东西（见上）。