# 图 8：按段读的训练时间

图 8 现在只有整进程的 `train_ms`。这一页把同一份四段程序在同一窗口里按流水线跑一遍，取每段的
`time::timed` 跨度，取代整进程墙钟作为比较的根据：

> 跨流水线比较只比分段跨度、不比整进程墙钟——整进程墙钟含编译/加载/首次分配，分段跨度是
> `time::timed` 圈住的段。

程序、装、机器、参数与复跑命令都在 `fig8-segments.meta.json` 里；数在 `fig8-segments.csv` 里，
本页是它们的读法。

## 表：流水线 × 段

`read`、`scalar`、`inference` 用微秒，`train` 用毫秒；两列单位不同是因为 `train` 比其余三段宽两个数量级。

| 流水线 | passes | `read` | `scalar` | `train` | `inference` |
|---|---|---|---|---|---|
| C0 | `std::macro std::fvm` | 114.3 µs | 75.7 µs | **103.939 ms** | 263.5 µs |
| C1 | `std::macro jit::compile std::fvm` | 112.3 µs | 62.8 µs | **93.084 ms** | 247.3 µs |
| Rjit | `std::macro std::jit` | 121.6 µs | 70.8 µs | **91.940 ms** | 274.3 µs |
| C3′ | `std::macro jit::compile std::fvm`（推理走 ONNX Runtime） | 124.8 µs | 58.9 µs | **97.017 ms** | **13 741 µs**† |

† C3′ 的 `inference` 是七次重复里的一次（9.568–78.981 ms），见下节；其余三格各是一次读数。

`train_ms`：103.939 / 93.084 / 91.940 / 97.017。它与 `train` 是同一个 `time::timed` 区间的毫秒写法，
只是对照，不是第二份读数。

表的第二列把每行的流水线逐字写出来，名字与 passes 不靠记忆对：`C0`、`C1`、`Rjit` 是三档不开设备
的流水线，`C3′` 是 ONNX 那一档（下一节说它为什么是 `eval` 段变体而不是一条 `tiles::compile` 之外的
流水线）。四行的 `loss_first`、`loss_last`、`logits_sum`、`logits_mean` 逐位相同
（`1.2039867487005156`、`0.29990962848831626`、`-192.71596`、`-0.18819918`），所以四行跑的是同一份程序、
同一个训练。

## 结论：差别只落在 `train` 段

C0 与 C1 的 `read`、`scalar`、`inference` 三段差 2 µs 到 16 µs，Rjit 相对 C0 在 `scalar` 上少 5 µs、
在 `read` 和 `inference` 上多 7 µs 和 11 µs——都是微秒级的抖动，不能当流水线之间的差别。真正分开三个
流水线的是 `train`：C1 比 C0 少 10.855 ms（10.4%），Rjit 少 12.000 ms（11.5%）。

单次读数的重复性有界：C3′ 那一行的 `train` 段跑的是与 C1 完全相同的代码（变体只改了 `eval`），它读
97.017 ms，比 C1 的 93.084 ms 高 4.2%。这就是一次读数的抖动幅度——10.4% 和 11.5% 在它之外，微秒级
那几格在它之内。所以图 8 的结论写成"流水线差别只落在 `train` 段"，而不是"三段都有差别"。

四个 `train` 段与各自 `train_ms` 的对应关系，以及四行数值格的逐位一致，也说明 `train` 段不是被某个流水线
压掉或绕开的：它一直是程序里最宽的那段。

## C3′：先导出、不经 tiles 的那一档

`onnx::run` 是**算子**，不是流水线 pass：`src/stdlib/onnx/module.cpp:704` 在算子里注册
`{"run", &runKernel}`，模块注册的 pass 只有 `onnx::export_model`（`src/stdlib/onnx/passes/export.cpp:56`）。
流水线里写 `onnx::run` 会被拒：

```
error[RuntimeDiag::InvalidPassParameter]: Invalid pass specification 'onnx::run':
'onnx::run' is not one non-generic function.
```

所以 C3′ 是**同一份程序的 `eval` 段变体**：`read`、`scalar`、`train` 与 `main` 一字不动，只把
`section_eval` 的推理换成 `model(forward, xs)` + `v->run<model: md>`，流水线仍是 C1
（`std::macro jit::compile std::fvm`），**不打 `tiles::compile`**。取第二次（warm）`run` 作 `inference`
段，`build` 与第一次 `run` 单独印在另一行。

| C3′ 的三个数（本次） | ns |
|---|---|
| 打开会话的 `build` | 55 024 074 |
| 第一次 `run` | 48 272 717 |
| 第二次 `run`（= 表里的 `inference`） | 13 741 150 |

两条路的损失和 logits 逐位相同，所以这一格比的是同一次计算在另一台引擎上；`build` 的 55 ms 不进
`inference`，它是开一次会话，不是一次推理。

**这一格的重复性没有其余三档好，先把它量出来再读**：同样的 `eval` 段在这套装上重复七次，warm `run` 读
9.568 ms、13.741 ms、14.387 ms、22.715 ms、37.280 ms、42.838 ms、78.981 ms——**跨进程摆动约八倍**；
同一窗口里直调前向重复六次是 239.117 / 241.211 / 242.424 / 247.323 / 317.647 / 333.097 µs（1.4 倍）。
`build`（55.0–62.7 ms）与第一次 `run`（48.5–68.6 ms）是稳的，摆的只是 warm run。

所以这一档只能读到量级：**每次 `run` 至少是最慢直调（333 µs）的 28 倍，另一端到约 330 倍**；表里那个
13.741 ms 是这七次里的一次，不是这一档的稳定值。图 8 用它说的话是"经 ONNX Runtime 的一次推理是几十毫秒
量级，直调是四分之一毫秒量级"，不写一个精确倍数。

变体程序在树内：**`benchmarks/rq2/c3p_onnx_eval.cml`**——相对基准程序 +59/−57，其中大部分是它自己的头部
注释换了基准程序那份，函数体只有 import 行与 `section_eval` 变，`read`/`scalar`/`train`/`main` 仍是基准
程序的原文。用法与基准程序同一条命令、只把文件名换过去；树内文件的 sha256 与宿主上跑的那份（行尾不同、
头部注释更长）的 sha256 都在 meta 里，文件名换过去之后在宿主上跑过，损失与 logits 与此页一致。基准程序不动。

这一档正是 C3 导出被拒之后选定的替代：它先导出、不经 `tiles::compile`，因此不会碰到
`ExportUnsupported: impure operator 'tiles:download_block'`。旧装在同样位置导出成功，是因为那时 tiles
没把块放上设备（静默退回），不是因为那里的导出器更宽松——所以这一档与那条拒绝不是同一件事，页里不把
它们混成一个读数。

## C2 与 C3：没有 `train` 段

两档都带 `tiles::compile`，都停在 `train` 段、退出码 1：

```
error[RuntimeDiag::RuntimeError]: An error has occurred: nn.sgd: sgd: gradient shape differs from its parameter.
```

在这份装上，它们是**该流水线没有这一段**，不是"取了但取不到零"。含那条把静默的转置成员改成点名诊断的修
之后，预期它们停在同一位置、同一条流水线的这句上：

```
transpose has no transpose for this function
```

——退出码与缺失的格都不变，只是"静默的零"变成"点名的拒绝"。图 8 因此用 C3′ 作设备/导出侧的第三档，
C2 与 C3 在表里没有行。

## 复跑

```
CAMEL_HOME=<install> CAMEL_RQ2_DATA=/tmp/rq2data CAMEL_RQ2_OUT=/tmp/fig8/<pipeline> \
CAMEL_RQ2_STEPS=200 CAMEL_RQ2_CALLS=1 \
CAMEL_RQ2_STAGE=<read|scalar|train|eval> \
  <install>/bin/camel /tmp/rq2-c2.cml std::macro jit::compile std::fvm
```

`<section>` 按 `read`、`scalar`、`train`、`eval` 的顺序跑在同一个目录里，因为 `train` 与 `eval` 要读
`scalar` 那次写下的 `x_std.npy`；`CAMEL_RQ2_LR` 没有设，取程序默认的 0.05。C3′ 把程序换成树里的
`benchmarks/rq2/c3p_onnx_eval.cml`，其余不变。四档的日志与 `std::profile json=` 文件留在宿主
`/tmp/fig8/` 下，程序的两个 sha256 在 meta 里。

三个数之外还要知道的：`std::profile json=` 只写进 profile 文件，不改变任何跨度；`CAMEL_RQ2_EXPORT`
全程没有设——这张表里没有一行导出。

## 限制

- 每格一次读数，没有重复、没有区间：表支持的差别是 `train` 段那么大的差别，更小的（微秒那几格）不支
  持结论。唯一的例外是 ONNX 那一格，它在表取完之后被重复了，重复把它从 13.741 ms 变成了 9.6–79.0 ms
  的一段（见上）。
- 四档在同一个窗口里先后跑在同一个宿主、同一套装上；`train` 段的抖动以上面那 4.2% 为界。
- Release 装只用来核数值：四行的损失与 logits 与 profile 装逐位一致；它的跨度不是本页的表里的数，也不
  与表里的数相比。

## 引用须知（口径）

这一节的句子照抄自定版页收窄前的那一版：定版记录页现在只记定版本身，这些口径说明挪到读数自己的页与 meta 里，定版页不再转抄。引本页的数之前先读这几条（本页开头那条比较规则就是第一条的同一件事）。

- 「**结论只落在 `train` 段**：C1 比 C0 少 **10.855 ms（10.4%）**、Rjit 少 **12.000 ms（11.5%）**；`read`/`scalar`/`inference` 三段差 2–16 µs，是抖动」（来自定版页收窄前 §2.6）
- 「**只写量级**：至少是慢直调的 28 倍、另一端约 330 倍」（来自定版页收窄前 §2.6）
- 「`onnx::run` 是**算子**不是 pass（`src/stdlib/onnx/module.cpp:704`；模块唯一注册的 pass 是 `onnx::export_model`，`passes/export.cpp:56`），所以它是 `eval` 段变体、不是一条流水线」（来自定版页收窄前 §2.6）

（以上各条都是定版页收窄前的原文片段，照搬未改写；不改写、不新增判断。）
