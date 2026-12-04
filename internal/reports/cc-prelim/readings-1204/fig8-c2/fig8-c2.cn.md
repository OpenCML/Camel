# 图 8 的 C2 一档：四段用时、L9 的配对差，与设备的代价

图 8 的三个不开设备的流水线在 `readings-1204/fig8-segments/`；那一页里 C2 没有 `train` 段——当时那套装停在
`nn.sgd: sgd: gradient shape differs from its parameter.`，并预期那条静默的转置成员改成点名诊断之后停在
`transpose has no transpose for this function`。这一页把 C2 一档补上：能跑的只有一种写法（第 5 节那张三行的表），
在能跑的那一档上给出四段用时、L9 的 `C2 − C0` 配对差，并把代价指到随跑计数上。

> 比较规则与图 8 的另外三档相同：跨流水线只比**同一段、同一窗口、同一套装**上的调度段跨度，
> 不比整进程墙钟。C2 的 `read`/`scalar` 两段比 C0 快，但那是 `jit::compile` 的收益，
> 不是设备的——第 3 节把这两件事分开。

## 1. 程序：C0 与 C2 只差一行

| 角色 | 路径 | sha256 | 写法 |
|---|---|---|---|
| C0 | `benchmarks/rq2/four_stage.cml`（树内原文） | `8beb8dcc3af823504217e8d52cd9227d1e13b2c2dbcce2e0c62ecce0c720078a` | 调用点 `let vg = with_grad(cross_entropy)<m>(x, y)`，`with_grad` 来自 `autodiff`，无 `#gpu` |
| C2 | 同一份 + 一行 `#gpu`（在 `with <m: Net>` 之上、`func logits` 之前） | `6cc979b0f8770a760aba86ddc2c4fd68378521b759432b6da6538c124cc84565` | 同上，多 `#gpu` 一行；遍序列多 `jit::compile tiles::compile` |

两文件之间 `git diff --no-index` 只有一处增行：`+#gpu`（另一处是末行换行）。`#gpu` 只写在 `logits` 上——
不是 `cross_entropy`、不是 `step`、不是 `train_loop`——所以进设备域的只有前向的那两个矩阵乘与 ReLU，
训练的其余算子仍在宿主帧上。

## 2. 四段的取法

`read`、`scalar`、`train`、`eval` 各是一次独立进程（`CAMEL_RQ2_STAGE` 选段）。段用时取该进程
`--time-phases=<file>` 文档里 `pass[std::fvm]` 那一行的 `wall_ns`——即调度遍跑完这一段图的跨度，
与矩阵页的 `exec_ms` 是同一个取法；同一次文档里还有 `std::macro`、`jit::compile`、`tiles::compile` 三行，
它们不进表（它们量的是编译，不是段）。

每轮 C0 四段后接 C2 四段，掩码 `0x0FFF5555`、优先级 High 由运行器进程设一次、子进程创建时继承；
逐次记 `load` 与“启动那一刻有没有别的 `camel` 在场”。两组在不同窗口里各跑一遍，窗口与负荷在 meta 里。

计时装在 `fc-fetch/out/latest`（Release，`8df31f87b8d2325e…`）；
第 3 节的计数在 `fc-fetch/out/profile-f555a`（RelWithDebInfo，`004913a23676467b…`）。
两枚装都是 `f555af72e1` 的 promotion 装，`dirty` 均为 false。

### 表 1：四段用时（每组 5 次的中位，方括号内是最小..最大）

| 段 | C0 组一 | C2 组一 | C0 组二（高负荷窗口） | C2 组二（高负荷窗口） |
|---|---|---|---|---|
| `read` | 5.860 [5.541..5.928] | 2.433 [2.204..7.078] | 6.135 [5.925..11.405] | 3.791 [3.405..4.576] |
| `scalar` | 4.918 [4.560..6.309] | 2.391 [1.913..2.886] | 6.752 [5.949..10.501] | 3.550 [3.416..4.608] |
| `train` | 33.248 [32.270..34.981] | 600.558 [579.705..701.100] | 67.288 [55.824..429.605] | 1571.306 [1294.244..1939.125] |
| `inference` | 7.040 [5.391..10.628] | 239.401 [238.123..283.262] | 8.699 [7.402..10.678] | 708.313 [381.876..973.678] |

单位毫秒。`read`、`scalar`、`inference` 三段都在十毫秒以下、`train` 段在数十到数百毫秒，
所以表不换单位：换单位的列读者要来回换算。

### 表 2：L9 的 `C2 − C0`，同一轮配对

| 段 | 组一 差中位 [最小..最大] | 组一 比 | 组二（高负荷窗口） 差中位 [最小..最大] | 组二（高负荷窗口） 比 |
|---|---|---|---|---|
| `read` | **-3.108** [-3.682..1.150] ms | 0.44× | **-2.730** [-7.818..-1.852] ms | 0.56× |
| `scalar` | **-3.004** [-3.543..-2.169] ms | 0.46× | **-3.336** [-6.899..-2.399] ms | 0.51× |
| `train` | **568.288** [545.709..666.119] ms | 18.61× | **1403.040** [1141.701..1882.643] ms | 21.85× |
| `inference` | **232.731** [228.465..276.448] ms | 36.20× | **699.614** [371.197..965.252] ms | 81.42× |

“比”是同一轮里 `C2 ÷ C0` 的五次中位。差与比都在同一轮内算，不跨轮、不跨窗口。

### 结论

- **训练段：C2 比 C0 慢 18.6 倍**（组一 568.288 ms；组二（高负荷窗口） 1403.040 ms、21.9 倍）。
- **推理段：C2 比 C0 慢 36.2 倍**（组一 232.731 ms；组二（高负荷窗口） 699.614 ms、81.4 倍）。
- **`read`/`scalar` 两段 C2 反而快**：-3.108 ms（0.44×）与 -3.004 ms（0.46×）。
  这两段是**不执行 `logits` 的段**，设备上什么都没有发生（第 3 节的计数里它们是 0），
  差来自 C2 的遍序列比 C0 多了 `jit::compile`——**是 JIT 的收益，不是设备的收益**。
  图 8 里把这一格算给 C2 就等于把 C1 的收益记在设备账上。

## 3. 代价在哪：`device compiles` 与随跑计数

这几行只有 profile 装会打（Release 装跑同一条命令一行都不打），所以计数在 profile 装上取、
与四段计时的 Release 装分开；计数与机器是否安静无关。

| 流水线 / 段 | device | device kernels | device compiles | transfers | 上 / 下 |
|---|---|---|---|---|---|
| C2 / train | `cuda:0` | 3809 | 5（206.21 ms） | 2215 | 4.46 MiB / 1.30 MiB |
| C2 / eval | `cuda:0` | 8 | 1（58.17 ms） | 12 | 37.3 KiB / 8.0 KiB |
| C0 / train | `cpu` | 0 | 0 | 0 | — / — |
| C0 / eval | `cpu` | 0 | 0 | 0 | — / — |

`device compiles` 那一列就是报告文本里的 `device compiles N (T ms)`——C2 只在 `train` 与 `eval` 两段有
（`read`/`scalar` 不执行 `logits`，计数为 0，与 C0 同形）。计数文档的 `device_work` 里还有两项本表没列：
200 轮训练段 `syncs` 807、推理段 `syncs` 4。

`--gpu-info` 在本机是：

```json
{"device_count":1,"driver_version":13040,"nvrtc_version":"12.6","reason":null,"status":"available"}
```

结论写成一句：**慢的不是算力，是每一次算子都要过设备与同步**。训练段 200 轮里 3809 次 kernel、
5 次 device compile（合计两百余毫秒）、2215 次传输、807 次同步；推理段一次前向 8 次 kernel、
1 次 compile（五十八毫秒）、12 次传输。`logits` 只有 15 个节点，每一次算子都单独上传、单独等——
这是逐算子的设备形态，不是 region 级的一次提交。表 1 里 `train` 段的两个数量级就是它。

## 4. 数值：损失的末几位，不是“逐位一致”

C0 五轮的 `loss_last` 恒为 `0.29990962848831626`；C2 五轮恒为 `0.2999096386390183`。
绝对差 1.015e-8、相对 3.4e-8，在 f32 的末几位内。**不写“与 C0 逐位一致”**——
设备上的算子与宿主的算子求和次序不同，末几位本来就不会相同；写“同一次训练、差值在相对 3e-8 以内”即可。

## 5. 三层写法：C2 只有一种能跑

同一份程序、同一个 `#gpu` 行（都在 `with <m: Net>` 之上、紧贴 `func logits`），换 autodiff 的写法，
C2 的结局分三种；C0 三种都跑通：

| 写法 | C0 | C2 | 停在哪 |
|---|---|---|---|
| `with_grad` 来自 `vjp`，且在顶层 `let dloss = with_grad(cross_entropy)` | 跑通（多次 `exit 0`） | **停在 `train`** | 转置族：`tiles:exec_block` 无余切空间 |
| `with_grad` 来自 `vjp`，调用点 `with_grad(cross_entropy)<m>(x, y)` | 跑通（`exit 0`） | **停在 `train`，更早** | `jvp`：`logits` 的 `tangent` 读不出来，`TRANSPOSE` 一行都没有 |
| `with_grad` 来自 `autodiff`（引擎），调用点 | 跑通 | **跑通**：`cuda:0`、3809 kernels | — |

前两行的原样拒因（`train` 段，Release 装，`--devices 0`，`std::macro jit::compile tiles::compile std::fvm`）：

```
error[RuntimeDiag::RuntimeError]: An error has occurred: transforms: transpose has no transpose for this function:
a step of `split_of_jvp_of_cross_entropy__first_with_as_param_backward` (node 20, operator `tiles:exec_block`)
is one the transpose family `rulesets.transpose` cannot turn around: the value it answers has no cotangent space,
and the family holds no rule for the step.
```

```
READING_REFUSAL {"transform":"jvp","function":"logits","cause":"tangent"}
error[RuntimeDiag::RuntimeError]: An error has occurred: transforms: jvp has no forward transform for this function.
--> stdlib/transforms.cml:25:20
25 |     return reinterp<jvp_rules>(f)
```

第三行就是表 1 与表 2 的那一档。第一行与图 8 另一条读数对得上：那一条预期点名诊断是
`transpose has no transpose for this function`，这里就是这一句，且被拒的步是 `tiles:exec_block`——
**设备块本身**没有余切空间规则。

这一节回答的是“图 8 的 C2 为什么只有一个数”：不是 C2 慢，而是**另外两种写法根本跑不到训练段**。
写成“C2 被拒”会把三种结局压成一句错话；正确的说法是“C2 只有引擎 + 调用点这一种写法能跑”。

顺带一条，放在这里只是因为它与“为什么图 8 用引擎形”有关：**`vjp` 形的 C0 自己也慢**——同一 `train` 段的
`pass[std::fvm]` 跨度 668.5 ms（引擎形的 C0 同段是 33.248 ms，约二十倍），这一条不参与图 8 的
任何比值，只是说清“C0 三种写法都跑通”不等于“三种写法一样快”。

## 6. 限制

- 每组 5 对，两组合计 10 对。表里的区间是这 5 个数的最小到最大，不是置信区间；表支持的差别是两个数量级的
  `train`/`inference`，不支持十毫秒以下的精度。
- 组一的窗口：0/40 次运行启动时另有 `camel` 在场、`load` 4–74%；
  组二（高负荷窗口）：1/40 次、`load` 71–100%。
  **静窗组没有取到**：工作站上有一个不属于本车道的本地 `clang++` 编译在跑（`load` 100%、没有 `camel` 进程），
  等不到 `load` 低于 25 的窗口。因此读数取组一，组二只作“高负荷下方向不变、倍数更高”的重复：
  负荷压在宿主侧的等待上，C2 比 C0 更吃亏（`train` 21.9× vs 18.6×）。
- 计时在 Release 装上取；profile 装只用来取第 3 节的计数，profile 装的时间不引用。
- `read`/`scalar` 的差值很小（三毫秒量级），它的来源是遍序列而不是设备；引用时按“JIT 的收益”说。

## 7. 复跑

```
CAMEL_HOME=<Release install> CAMEL_RQ2_DATA=<the rq2 artifacts> CAMEL_RQ2_OUT=<scratch> \
CAMEL_RQ2_STEPS=200 CAMEL_RQ2_CALLS=1 CAMEL_RQ2_STAGE=<read|scalar|train|eval> \
  <install>/bin/camel --devices cpu --time-phases=<file> four_stage.cml std::macro std::fvm

CAMEL_HOME=<Release install> ... \
  <install>/bin/camel --devices 0 --time-phases=<file> four_stage_gpu.cml std::macro jit::compile tiles::compile std::fvm
```

四段按 `read`、`scalar`、`train`、`eval` 的顺序跑在同一个输出目录里：`train` 与 `eval` 要读 `scalar` 那次
写下的 `x_std.npy`，`eval` 还要读 `train` 写下的 `params/`。`CAMEL_RQ2_LR` 没有设，取程序默认的 0.05。
计数复跑把遍序列换成 `std::macro tiles::compile std::profile std::fvm`（C0 用 `std::macro std::profile std::fvm`）、
装换成 profile 装，其余不变。
