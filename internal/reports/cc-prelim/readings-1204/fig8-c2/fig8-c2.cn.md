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

| 段 | C0 组二 | C2 组二 | C0 组一 | C2 组一 |
|---|---|---|---|---|
| `read` | 5.962 [4.365..8.127] | 2.287 [2.239..2.604] | 5.860 [5.541..5.928] | 2.433 [2.204..7.078] |
| `scalar` | 5.257 [4.086..6.122] | 2.142 [2.121..3.172] | 4.918 [4.560..6.309] | 2.391 [1.913..2.886] |
| `train` | 34.584 [31.249..37.250] | 611.997 [576.035..705.902] | 33.248 [32.270..34.981] | 600.558 [579.705..701.100] |
| `inference` | 6.400 [5.621..6.858] | 251.460 [238.967..256.388] | 7.040 [5.391..10.628] | 239.401 [238.123..283.262] |

单位毫秒。`read`、`scalar`、`inference` 三段都在十毫秒以下、`train` 段在数十到数百毫秒，
所以表不换单位：换单位的列读者要来回换算。

### 表 2：L9 的 `C2 − C0`，同一轮配对

| 段 | 组二 差中位 [最小..最大] | 组二 比 | 组一 差中位 [最小..最大] | 组一 比 |
|---|---|---|---|---|
| `read` | **-3.358** [-5.887..-2.078] ms | 0.44× | **-3.108** [-3.682..1.150] ms | 0.44× |
| `scalar` | **-3.136** [-3.987..-0.914] ms | 0.40× | **-3.004** [-3.543..-2.169] ms | 0.46× |
| `train` | **575.523** [542.278..671.318] ms | 17.06× | **568.288** [545.709..666.119] ms | 18.61× |
| `inference` | **244.602** [232.109..250.242] ms | 39.51× | **232.731** [228.465..276.448] ms | 36.20× |

“比”是同一轮里 `C2 ÷ C0` 的五次中位。差与比都在同一轮内算，不跨轮、不跨窗口。

### 结论

- **训练段：C2 比 C0 慢 17.1 倍**（组二 575.523 ms；组一 568.288 ms、18.6 倍）。
- **推理段：C2 比 C0 慢 39.5 倍**（组二 244.602 ms；组一 232.731 ms、36.2 倍）。
- **`read`/`scalar` 两段 C2 反而快**：-3.358 ms（0.44×）与 -3.136 ms（0.40×）。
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

## 4. 数值：损失的末几位，不是“完全一致”

C0 五轮的 `loss_last` 恒为 `0.29990962848831626`；C2 五轮恒为 `0.2999096386390183`。
绝对差 1.015e-8、相对 3.4e-8，在 f32 的末几位内。**不写“与 C0 完全一致”一类说法**——
设备上的算子与宿主的算子求和次序不同，末几位本来就不会相同；写“同一次训练、差值在相对 3e-8 以内”即可。

## 5. 三层写法：C2 只有一种能跑

同一份程序、同一个 `#gpu` 行（都在 `with <m: Net>` 之上、紧贴 `func logits`），换 autodiff 的写法，
C2 的结局分三种；C0 三种都跑通。

**先说清哪一份文件是哪一份**（表 1、表 2 的 C0/C2 用的是**引擎形**那一份，不是下面第 1、2 行的）：

| 页内位置 | C0 文件 | C2 文件 | 是什么 |
|---|---|---|---|
| 表 1、表 2、第 3 节 | `benchmarks/rq2/four_stage.cml`，8749 B，`8beb8dcc3af823504217e8d52cd9227d1e13b2c2dbcce2e0c62ecce0c720078a` | 同树文件的副本 + 一行 `#gpu`，8755 B，`6cc979b0f8770a760aba86ddc2c4fd68378521b759432b6da6538c124cc84565` | 调用点 `with_grad`，`with_grad` 来自 `autodiff`（引擎形） |
| 表 3 第 1 行 | `D:\Temp\fig8-c2\four_stage.cml`（同一份文件的**派生件**，12854 B，`becc6a61a76c30ef8e1be373056e887ed11257732a06c380c121f7cd8dda8fb3`）：无 `#gpu`，`--devices cpu` 时全在宿主 | 同一份文件加 `--devices 0`（`tiles::compile` 把块放进设备域） | `with_grad` 来自 `vjp`，且在顶层 `let dloss = with_grad(cross_entropy)` |
| 表 3 第 2 行 | `D:\Temp\fig8-c2\four_stage_vjp_c0.cml`，8745 B，`f2207369d54f55f535ccfc40d4712871fda1f2443f0cc8dc19afc9957f8d0844` | `four_stage_vjp_c2.cml`，8750 B，`17220c1829f7256f7848b2640886af76367d1e1f39d7e1833f5d71dd028b3add`（= 表 1/2 的 C2 文件只把 `autodiff` 换成 `vjp` 一处） | 调用点 `with_grad`，`with_grad` 来自 `vjp` |

`D:\Temp\fig8-c2\four_stage.cml` 是 12854 B 那一族（`vjp` 顶层写法），**不是**表 1/2 的 C0（8749 B、
引擎形）；两族文件不是同一份程序，只是同一套四段结构。

| 写法 | C0 | C2 | 停在哪 |
|---|---|---|---|
| `with_grad` 来自 `vjp`，且在顶层 `let dloss = with_grad(cross_entropy)` | 跑通（多次 `exit 0`） | **停在 `train`** | 转置族：`tiles:exec_block` 无余切空间 |
| `with_grad` 来自 `vjp`，调用点 `with_grad(cross_entropy)<m>(x, y)` | 跑通（`exit 0`） | **停在 `train`，更早** | `jvp`：`logits` 的 `tangent` 读不出来，`TRANSPOSE` 一行都没有 |
| `with_grad` 来自 `autodiff`（引擎），调用点 | 跑通 | **跑通**：`cuda:0`、3809 kernels | — |

两段拒因都是**原样**（`train` 段，`--devices 0`，`std::macro jit::compile tiles::compile std::fvm`，
装 `fc-fetch/out/latest`，`bin/camel` sha256 前 16 `8df31f87b8d2325e…`，rev `f555af72e1`，`dirty=false`；
两段在同一次窗口、同一枚装上取，没有跨装拼接）。第一段：

```
TRANSPOSE function=split_of_jvp_of_cross_entropy__first_with_as_param_backward skip=rule uri=tiles:exec_block node=20 port=20 reason=no-tangent-space
error[RuntimeDiag::RuntimeError]: An error has occurred: transforms: transpose has no transpose for this function: a step of `split_of_jvp_of_cross_entropy__first_with_as_param_backward` (node 20, operator `tiles:exec_block`) is one the transpose family `rulesets.transpose` cannot turn around: the value it answers has no cotangent space, and the family holds no rule for the step.
    --> D:\Projects\Camel-wt\fc-fetch\out\latest\stdlib\vjp.cml:222:26
     |
 222 |         let cotangents = transpose(lin)(seed_of(value))
     |                          ^^^^^^^^^
help: The runtime has no diagnostic of its own for this fault: every fault falls back to this code, so the message is all there is.
```

第二段：

```
READING_REFUSAL {"transform":"jvp","function":"logits","cause":"tangent"}
error[RuntimeDiag::RuntimeError]: An error has occurred: transforms: jvp has no forward transform for this function.
   --> D:\Projects\Camel-wt\fc-fetch\out\latest\stdlib\transforms.cml:25:20
    |
 25 |     return reinterp<jvp_rules>(f)
    |                    ^^^^^^^^^^^
help: The runtime has no diagnostic of its own for this fault: every fault falls back to this code, so the message is all there is.
```

两行机器行是判因的关键：第一段的 `skip=rule … reason=no-tangent-space` 说的是转置族里**没有这条规则**、
原因是**没有余切空间**；第二段的 `skip=tangent` 说的是 `jvp` 在 `logits` 上**读不出切向**——不是没注册变换，
而是这个函数的 `tangent` 拿不到。`-->` 是运行时装自己的路径，照原样保留。

第三行就是表 1 与表 2 的那一档。第一行与图 8 另一条读数对得上：那一条预期点名诊断是
`transpose has no transpose for this function`，这里就是这一句，且被拒的步是 `tiles:exec_block`——
**设备块本身**没有余切空间规则。

这一节回答的是“图 8 的 C2 为什么只有一个数”：不是 C2 慢，而是**另外两种写法根本跑不到训练段**。
写成“C2 被拒”会把三种结局压成一句错话；正确的说法是“C2 只有引擎 + 调用点这一种写法能跑”。

顺带一条，放在这里只是因为它与“为什么图 8 用引擎形”有关：**`vjp` 形的 C0 自己也慢**——表 3 第 2 行那份
C0（`four_stage_vjp_c0.cml`）的 `train` 段 `pass[std::fvm]` 跨度 **668.5 ms**，而引擎形的 C0 同段是
33.248 ms（约二十倍），这一条不参与图 8 的任何比值，只是说清“C0 三种写法都跑通”不等于“三种写法一样快”。

## 6. 限制

- 每组 5 对，两组合计 10 对。表里的区间是这 5 个数的最小到最大，不是置信区间；表支持的差别是两个数量级的
  `train`/`inference`，不支持十毫秒以下的精度。
- 组二的窗口：0/40 次运行启动时另有 `camel` 在场、`load` 0–80%；
  组一：0/40 次、`load` 4–74%。
  两组同向、量级一致（两个窗口的最低 `load` 都是 0，但都有尖峰）。读数取组二。
- 脚注：另有同协议的一次 5 轮跑在 `load` 71–100% 的窗口里（工作站上的本地编译），同一配对给出 
  `train` 21.9×、`inference` 81.4×——方向不变、倍数更高；
  它只说明比值对负荷敏感，不进读数，也不进表。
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
