# 图 8：按段读的训练时间

图 8 现在只有整进程的 `train_ms`。这一页把同一份四段程序在同一窗口里按流水线跑一遍，取每段的
`time::timed` 跨度，取代整进程墙钟作为比较的根据：

> 跨流水线比较只比分段跨度、不比整进程墙钟——整进程墙钟含编译/加载/首次分配，分段跨度是
> `time::timed` 圈住的段。

程序、装、机器、参数与复跑命令都在 `fig8-segments.meta.json` 里；数在 `fig8-segments.csv` 里，
本页是它们的读法。

**本页的表是修后的装 `_gf555af72e1` 上的读数。** 修前那一套装（`_g550498a39c`）上的同一段读数、以及
那时 C2/C3 停在旧诊断上的原文，都在 meta 的 `before_fix` 段里；两套各自标装，不混。

## 表：流水线 × 段

`read`、`scalar`、`inference` 用微秒，`train` 用毫秒；两列单位不同是因为 `train` 比其余三段宽两个数量级。

| 流水线 | passes | `read` | `scalar` | `train` | `inference` |
|---|---|---|---|---|---|
| C0 | `std::macro std::fvm` | 90.5 µs | 74.2 µs | **81.382 ms** | 249.0 µs |
| C1 | `std::macro jit::compile std::fvm` | 111.1 µs | 83.2 µs | **97.531 ms** | 228.6 µs |
| Rjit | `std::macro std::jit` | 133.9 µs | 60.7 µs | **84.618 ms** | 240.4 µs |
| C3′ | `std::macro jit::compile std::fvm`（推理走 ONNX Runtime） | 143.4 µs | 74.4 µs | **88.714 ms** | **29 728 µs**† |

† C3′ 的 `inference` 是这一档重复读数里的一次（9.568–78.981 ms，见下节）；其余三格各是一次读数。

`train_ms`：81.382 / 97.531 / 84.618 / 88.714。它与 `train` 是同一个 `time::timed` 区间的毫秒写法，
只是对照，不是第二份读数。

表的第二列把每行的流水线逐字写出来，名字与 passes 不靠记忆对：`C0`、`C1`、`Rjit` 是三档不开设备
的流水线，`C3′` 是 ONNX 那一档（下一节说它为什么是 `eval` 段变体而不是一条 `tiles::compile` 之外的
流水线）。四行的 `loss_first`、`loss_last`、`logits_sum`、`logits_mean` 逐位相同
（`1.2039867487005156`、`0.29990962848831626`、`-192.71596`、`-0.18819918`），所以四行跑的是同一份程序、
同一个训练。

## 结论：修后的装上，三档 CPU 流水线的 `train` 段互相不可分辨

先说读法：表里每格是一次数，**一次读数分不开这几档**。把 `train` 段单独重复五次（同一套装、同一窗口、
同一批参数），三档分别是

| 流水线 | 五次 `train`（ms） | 中位数 | 极差 |
|---|---|---|---|
| C0 | 84.076 / 82.551 / 86.133 / 84.622 / 87.133 | **84.622** | 82.551–87.133（5.5%） |
| C1 | 84.394 / 79.619 / 82.380 / 83.769 / 82.710 | **82.710** | 79.619–84.394（6.0%） |
| Rjit | 81.481 / 86.759 / 99.456 / 92.512 / 85.000 | **84.995** | 81.481–99.456（22%） |

C1 的中位数比 C0 低 1.912 ms（2.3%），Rjit 比 C0 高 0.373 ms（0.4%）——**两处都在各自的极差之内，
挡不住"没有差别"这个读法**。三档的五次读数落在同一片 79.6–99.5 ms 的抖动里，任何两档的区间都相交。
所以这张表在修后的装上支持的结论是：**`train` 段分不开 C0、C1、Rjit**；`read`、`scalar`、`inference`
三段差 20–43 µs，本来就是抖动，更不能当差别。

**连跑那五次可能吃自己的热态**，所以再做一轮交替：同一窗口内按 `C0 C1 Rjit` 轮着跑五轮（15 次），逐次记
宿主 `load`（8.61 → 11.29，见 `fig8-train-interleaved.csv`）：

| 流水线 | 五轮交替的 `train`（ms，按轮次） | 中位数 | 极差 |
|---|---|---|---|
| C0 | 92.565 / 84.259 / 88.236 / 92.012 / 87.372 | **88.236** | 84.259–92.565（9.4%） |
| C1 | 90.933 / 92.900 / 90.081 / 86.401 / 85.458 | **90.081** | 85.458–92.900（8.3%） |
| Rjit | 89.547 / 93.278 / 89.126 / 89.043 / 86.116 | **89.126** | 86.116–93.278（8.0%） |

按事先写下的判据：中位两两差 C1−C0 = 1.845 ms、Rjit−C0 = 0.890 ms、Rjit−C1 = −0.955 ms，**都小于各自
极差的一半**（4.153 / 3.721 / 3.581 ms），且三档区间两两相交 ⇒ 判**分不开**。C1 也不是"稳定低 5%"：交替
这一轮它比 C0 高 2.1%。交替窗口整体比连跑那轮慢（中位 88–90 对 83–85 ms），说明绝对值随宿主状态漂，
**但档间关系两轮一致：分不开**。

**与修前那套装对照，读法变了，但两套不是同一次实验的前后。** `_g550498a39c` 上一次同形状的窗口里，C1 比
C0 少 10.855 ms（10.4%）、Rjit 少 12.000 ms（11.5%）——那是**每格一次的单次样本**，本页已注明。修后的装上
这个差**不复现**：C0 从 103.939 ms（修前单次）到本窗口单次 81.382 ms、五次中位数 84.622 ms；C1 从 93.084 ms
到单次 97.531 ms、中位数 82.710 ms；Rjit 从 91.940 ms 到单次 84.618 ms、中位数 84.995 ms。**两边样本量不同、
装不同、窗口的宿主状态也不同，所以这里不写"修后把差抹平"**——只说修后的装、按每档五次（连跑与交替两轮）
读，三档分不开；修前那个单次样本里的 10% 在修后的装上没有再现。

**写进论文的那句**：在定版装上，分段 `time::timed` 的三档（C0/C1/Rjit）在 `train` 段分不开——每档五次的
中位数 84.6 / 82.7 / 85.0 ms（连跑）与 88.2 / 90.1 / 89.1 ms（交替），区间两两相交；**"jit/tiles 让训练快
10%"这个说法没有装支撑，不写**。整进程 `train_ms` 只作旁证，而它自己也不支持这个说法：RQ2-1 那份里
C1 `91.31`、C0 `95.67`、**Rjit `101.33`**——Rjit 反而最慢。

单次读数的重复性还有一个旁证：C3′ 那一行的 `train` 段跑的是与 C1 完全相同的代码（变体只改了 `eval`），
本窗口读 88.714 ms，落在 C0/C1/Rjit 的同一片抖动里。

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

| C3′ 的三个数（本窗口） | ns |
|---|---|
| 打开会话的 `build` | 61 442 856 |
| 第一次 `run` | 43 795 571 |
| 第二次 `run`（= 表里的 `inference`） | 29 727 927 |

两条路的损失和 logits 逐位相同，所以这一格比的是同一次计算在另一台引擎上；`build` 的 61 ms 不进
`inference`，它是开一次会话，不是一次推理。

**这一格不能当稳定值读，先把它量出来**：同样一档重复八次，warm `run` 读 9.568、13.741、14.387、22.715、
29.728、37.280、42.838、78.981 ms——**跨进程摆动约八倍**；同一窗口里直调前向重复六次是 239.117 /
241.211 / 242.424 / 247.323 / 317.647 / 333.097 µs（1.4 倍）。`build`（55.0–62.7 ms）与第一次 `run`
（43.8–68.6 ms）是稳的，摆的只是 warm run。

所以这一档只能读到量级：**每次 `run` 至少是最慢直调（333 µs）的 28 倍，另一端到约 330 倍**；表里那个
29.728 ms 是这八次里的一次，不是这一档的稳定值。图 8 用它说的话是"经 ONNX Runtime 的一次推理是几十毫秒
量级，直调是四分之一毫秒量级"，不写一个精确倍数。

变体程序在树内：**`benchmarks/rq2/c3p_onnx_eval.cml`**——相对基准程序 +59/−57，其中大部分是它自己的头部
注释换了基准程序那份，函数体只有 import 行与 `section_eval` 变，`read`/`scalar`/`train`/`main` 仍是基准
程序的原文。用法与基准程序同一条命令、只把文件名换过去；树内文件的 sha256 与宿主上跑的那份的 sha256 都在
meta 里，文件名换过去之后在宿主上跑过，损失与 logits 与此页一致。基准程序不动。

这一档正是 C3 导出被拒之后选定的替代：它先导出、不经 `tiles::compile`，因此不会碰到
`ExportUnsupported: impure operator 'tiles:download_block'`。旧装在同样位置导出成功，是因为那时 tiles
没把块放上设备（静默退回），不是因为那里的导出器更宽松——所以这一档与那条拒绝不是同一件事，页里不把
它们混成一个读数。

## C2 与 C3：停在点名诊断上，仍然没有 `train` 段

两档都带 `tiles::compile`，在修后的装上（`_gf555af72e1`）都停在 `train` 段、退出码 1，诊断是点名的：

```
error[RuntimeDiag::RuntimeError]: An error has occurred: transforms: transpose has no transpose for
this function: a step of `split_of_jvp_of_cross_entropy__first_with_as_param_backward` (node 20,
operator `tiles:exec_block`) is one the transpose family `rulesets.transpose` cannot turn around:
the value it answers has no cotangent space, and the family holds no rule for the step.
```

修前的装（`_g550498a39c`）上，同样两条流水线在同一位置停下来，但诊断是：

```
error[RuntimeDiag::RuntimeError]: An error has occurred: nn.sgd: sgd: gradient shape differs from its parameter.
```

两句放在一起看就是这一档的证据形态：**同一处缺失，修前静默成"形状不对"，修后点名说"这一步没有转置"**；
退出码与缺失的格两边都不变——它们**是该流水线没有这一段**，不是"取了但取不到零"。图 8 因此用 C3′ 作
设备/导出侧的第三档，C2 与 C3 在表里没有行。

## 复跑

```
CAMEL_HOME=<install> CAMEL_RQ2_DATA=/tmp/rq2data CAMEL_RQ2_OUT=/tmp/fig8b/<pipeline> \
CAMEL_RQ2_STEPS=200 CAMEL_RQ2_CALLS=1 \
CAMEL_RQ2_STAGE=<read|scalar|train|eval> \
  <install>/bin/camel /tmp/rq2-c2.cml std::macro jit::compile std::fvm
```

`<section>` 按 `read`、`scalar`、`train`、`eval` 的顺序跑在同一个目录里，因为 `train` 与 `eval` 要读
`scalar` 那次写下的 `x_std.npy`；`CAMEL_RQ2_LR` 没有设，取程序默认的 0.05。C3′ 把程序换成树里的
`benchmarks/rq2/c3p_onnx_eval.cml`，其余不变。四档的日志留在宿主 `/tmp/fig8b/` 下，程序的两个 sha256
在 meta 里。

表里的影子不能在窗口里顺手拿到：`std::profile json=` 只写进 profile 文件，不改变任何跨度；
`CAMEL_RQ2_EXPORT` 全程没有设——这张表里没有一行导出。

## 限制

- 表里每格一次读数；`train` 段另做了两轮重复（连跑五次、交替五轮，逐次 `load` 与顺序在
  `fig8-train-reps.csv` 与 `fig8-train-interleaved.csv` 里），其余三段没有重复。**一次读数分不开的档，
  本页不当作有差别**；微秒那几格同理。
- ONNX 那一格重复了八次，摆动八倍，只支持量级；`build` 与第一次 `run` 稳定，摆动只在 warm run 上。
- 四档在本窗口里先后跑在同一个宿主、同一套装、同一批参数上。窗口期内宿主 load 从 22 降到安静水平，
  构建刚刚结束，`train` 段的绝对值与修前那个安静窗口不完全可比——这正是上面"三档一起下移"的一部分
  原因，读跨装的差时要算进去。
- Release 装只用来核数值：四行的损失与 logits 与 profile 装逐位一致；它的跨度不是本页的表里的数，也不
  与表里的数相比。

## 引用须知（口径）

这一节的句子照抄自定版页收窄前的那一版：定版记录页现在只记定版本身，这些口径说明挪到读数自己的页与 meta 里，定版页不再转抄。引本页的数之前先读这几条（本页开头那条比较规则就是第一条的同一件事）。

- 「**结论只落在 `train` 段**：C1 比 C0 少 **10.855 ms（10.4%）**、Rjit 少 **12.000 ms（11.5%）**；`read`/`scalar`/`inference` 三段差 2–16 µs，是抖动」（来自定版页收窄前 §2.6）
- 「**只写量级**：至少是慢直调的 28 倍、另一端约 330 倍」（来自定版页收窄前 §2.6）
- 「`onnx::run` 是**算子**不是 pass（`src/stdlib/onnx/module.cpp:704`；模块唯一注册的 pass 是 `onnx::export_model`，`passes/export.cpp:56`），所以它是 `eval` 段变体、不是一条流水线」（来自定版页收窄前 §2.6）

（以上各条都是定版页收窄前的原文片段，照搬未改写；不改写、不新增判断。）
