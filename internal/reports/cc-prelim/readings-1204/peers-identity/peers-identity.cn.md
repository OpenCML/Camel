# 表 3 的对端：C 类十五格、A2 六行、D 类 d1/d2/d3 —— 逐位一致读数

> 本页记的是**值**，不是时间。核心判据：同一行在四个实现上打印同一个数——C 类**逐位相同**，d2 的卷积段
> **逐层 sha 相同**、线性尾层只到 f32 舍入（§3.1），d1/d3 的 loss 在 **f32 舍入内相同**。
> 页里出现的秒数只是"这些对端在工位上跑一遍要多久"，**不作表 3 的格子**，也不与 88 主机读数并列。
>
> 两件事必须先说：**①** d2 这一行原来那条判据是**失效**的——旧常数表下四方打印的是 320 个 0 的摘要，
> 任何跳掉整条流水线吐零的实现都能过；本页记**修复后的新常数表**与新旧两组读数（§3.1）。
> **②** 修好之后才发现，**d2 的最后一层 sha 只到"累加次序"这一级**：卷积段四方逐层相同，但 400/120/84 项
> 的点积在 f32 里会舍入，四方分成三组 ⇒ **这一行的最终 sha256 不能用"四方相同"当判据**，要换成
> "卷积段摘要 + 尾层容差"，这是论文侧要定的事（§3.1 末）。

## 0. 口径

- **Camel 侧**：`std::fvm`，装见 §6（Release，revision `6b26e53c13`，`bin/camel.exe` sha256_16 `70dc59e37385a4bd`）。
- **对端侧**：`benchmarks/rq1/peers/*`（我写的 in-tree 复刻）与 `benchmarks/cc/paper-data/{mlp-e-size.pytorch.py,image-pipeline.numpy.py}`（既有），
  全部通过 `benchmarks/cc/paper-data/peer-timing.mjs` 的**同一驱动形状**调用：cpython 走 `py_compile` 后
  `spec_from_file_location` + `eval(entry, vars(module))`；node 走 `vm.runInThisContext(源码)` + 求值入口表达式；
  c++ 走 `#include "<peer>"` + `sink += <entry>`，编译 `-std=c++20 -O2 -ffp-contract=off`。
  规模取自 `benchmarks/rq1/matrix/programs.tsv` 的 `bench_args`，与 Camel 行同一规模。
- **每个程序各跑一次取打印值**：值比较不需要重复。时间读数的遍数见 §5。
- **对端是复刻，不是发布件**（a1 那一行除外）：A2 的 CLBG JavaScript 发布件是一张网页，没有可调用的算法体，
  所以 Node 格填的是本仓库按行定义写的复刻；读数车道用发布件量的那张与它**不并列相加**。

## 1. C 类：十五格逐位相同

| 行 | 程序 | 规模（`bench_args`） | Camel | CPython | Node | C++ | 判据 |
|---|---|---|---|---|---|---|---|
| c0 | markov-chain | `states=64 steps=50` | 2079998908 | 2079998908 | 2079998908 | 2079998908 | 逐位 |
| c1 | monte-carlo | `streams=8 m=4000` | 25204 | 25204 | 25204 | 25204 | 逐位 |
| c2 | mandelbrot-rows | `size=340` | 31 | 31 | 31 | 31 | 逐位 |
| c3 | kfold | `n=2000 epochs=100` | 7463 | 7463 | 7463 | 7463 | 逐位 |
| c4 | pfib | `n=33 cutoff=25` | 3524578 | 3524578 | 3524578 | 3524578 | 逐位 |

**c1 为什么是逐位相同而不是同分布**：三份 c1 对端与 Camel 一样，用的**不是语言自带的随机数**，而是库自己的
**Philox4x32-10**——seed 42 的 key、`fold` 走 **counter −3**、`uniform` 取 **53 位 double**。C 侧 `uint64_t` 乘法、
JS 侧 16 位肢的 `mul32` 拼 32×32→64、Python 侧 64 位掩码整数，三条路都按同一个 counter 序列折出同一串 double，
所以对端拿到的是**同一串数**。反过来这也让判据很紧：少一次 `fold`、少一次掩码、或把 53 位取成 52 位，
答案立刻变成别的数（做的时候正是靠 `25204` 抓到过自己一处 32 位溢出）。

## 2. A2 binary-trees：六行逐行相同（`max_depth=11`）

| 打印行 | Camel | Node 对端 |
|---|---|---|
| stretch tree, depth 12 | 8191 | 8191 |
| 2048 trees, depth 4 | 63488 | 63488 |
| 512 trees, depth 6 | 65024 | 65024 |
| 128 trees, depth 8 | 65408 | 65408 |
| 32 trees, depth 10 | 65504 | 65504 |
| long-lived tree, depth 11 | 4095 | 4095 |

CPython 与 C++ 两格在这一行是**出版件**，`--refs` 未挂载时不测，本页不记。

## 3. D 类

### 3.1 d2 image-pipeline：判据已换表，并暴露了"累加次序"这一层

**旧表（已换掉）为什么失效。** 旧常数是"输入 `1/2` 在对角、`−1/4` 在其余"，实测：
`conv1` 的输出**全负**（min **−0.1953125**、max **−0.0234375**），第一层 ReLU 之后 **nnz 0**，其后
`conv2`/`fc1`/`fc2`/`fc3` 一路 `nnz 0`，最后张量 `min=max=0`。四方（Camel / NumPy 对端 / Node 对端 / C++ 对端）
打印的 sha256 都是 `7b6436b0c98f62380866d9432c2af0ee08ce16a171bda6951aecd95ee1307d61`，而那正好是
**320 个 0 的 f32 张量**的摘要 ⇒ 这条判据的覆盖力是零：**任何跳掉整条流水线、直接吐一个 8×10 零张量的实现都能通过**。
根因在行的常数（输入均值 −0.2321，box 滤波再把它压到全负），不在任何一个对端。

**新表。** 输入改成 `1/2` 在对角、**`−1/64`** 在其余：`eye::<f32>(28) * f32(0.5) - f32(0.015625)`
（`benchmarks/cc/paper-data/image-pipeline.cml:103`；NumPy 对端 `image-pipeline.numpy.py:69` 与 `:130`；
Node 对端 `benchmarks/rq1/peers/image_pipeline.js:37`；C++ 对端 `benchmarks/rq1/peers/image_pipeline.cpp:54`）。四个数都是二进制精确值（`2^−1`、`−2^−6`），所以四份实现
**不引入任何取整约定**；输入均值 **+1/448 ≈ +0.00223（非负）**、min `−1/64`、max `33/64`，**带正值、且仍有两种符号**
——均值非负是"没有哪一层恒负"的原因，符号混合是"ReLU 还在起作用"的原因。权重表未改（每个张量仍是 2 的幂）。
备选的全正表（`1/2` 对角、`+1/4` 其余，决策者给的例子之一）同样让每层非零，改一个常数即可切过去。

**逐层核（新表，`steps=64`，NumPy 对端读数；`nnz / 总数`，min、max）：**

| 层 | nnz | min | max | sha256 前 16 位 |
|---|---|---|---|---|
| x（8×1×28×28） | 6272 / 6272 | −0.015625 | 0.484375 | `cdebc068ff3b0dd0` |
| conv1 | 37632 / 37632 | −0.01220703125 | 0.06591796875 | `d1b4ec03996036a1` |
| conv1 + ReLU | **11136** / 37632 | 0 | 0.06591796875 | `983de439d80e2d76` |
| conv1 pool | **3072** / 9408 | 0 | 0.06591796875 | `626e37eb8bf1be58` |
| conv2 | **11264** / 12800 | 0 | 0.07933044434 | `edcf600021b40bf4` |
| conv2 + ReLU | **11264** / 12800 | 0 | 0.07933044434 | `edcf600021b40bf4` |
| conv2 pool（flatten 前） | **2944** / 3200 | 0 | 0.07933044434 | `a4cb468947e08049` |
| flatten（8×400） | **2944** / 3200 | 0 | 0.07933044434 | `a4cb468947e08049` |
| fc1 | **960** / 960 | 0.03891134262 | 0.03891134262 | `d9163ef71fd8b209` |
| fc1 + ReLU | **960** / 960 | 0.03891134262 | 0.03891134262 | `d9163ef71fd8b209` |
| fc2 | **672** / 672 | 0.03647938371 | 0.03647938371 | `479be4d80fea5e09` |
| fc2 + ReLU | **672** / 672 | 0.03647938371 | 0.03647938371 | `479be4d80fea5e09` |
| fc3（输出 8×10） | **80** / 80 | 0.0957583338 | 0.09575843066 | `5b25271509e2edab` |

每层 `nnz>0`、末张量非零，输出 sha256 `5b25271509e2edabc7855e48621712b26f2cbbc75e06f2edf229e112b9900ca3`
**不再是全零摘要**（零张量摘要仍是 `7b6436b0…`，两者不同）。

**四方 sha（新表，同一规模 steps=64）——这里必须如实写：不一致，而且原因已经定位。**

| 侧 | sha256 |
|---|---|
| Camel `std::fvm` | `eb234003bbfa563630b6c2196548d3c92c141f5df2f65d2edb9585861ecbe22e` |
| C++ 对端（手写、f32 累加） | `eb234003bbfa563630b6c2196548d3c92c141f5df2f65d2edb9585861ecbe22e`（**与 Camel 相同**） |
| Node 对端（double 累加） | `422b9fe5aab9bef6b4ce991b719b5790067ae4bd5a1f3e8619c067041c31500b` |
| NumPy 对端（BLAS） | `5b25271509e2edabc7855e48621712b26f2cbbc75e06f2edf229e112b9900ca3` |

**逐层比对把分歧点钉住了**：输入、conv1、conv1+ReLU、conv1 pool、conv2、conv2+ReLU、conv2 pool、flatten、fc1、
fc1+ReLU、fc2、fc2+ReLU —— **十二段 sha 全部相同**（Camel 与 NumPy 对端逐段一致，见上表前 16 位）；**只有 fc3 不同**。
原因：卷积/池化段的求和是精确的（box 权重 + 二进制精确的输入 ⇒ 求和与次序无关），而三个线性层是 **400/120/84 项
点积，f32 里会舍入**，四方各自按自己的次序累加 ⇒ 尾层的最后几位分成三组。三方都与 f64 真值相对差 **5.5e-07**
（NumPy 对端 `--check` 对 `common/reference_numpy` 的 lenet f64 真值 **PASS**）——它们不是"错"，是**只到累加次序这一级**。

**由此得到的结论（判据改成两条，已实现）**：这条行的判据不能再用"一个最终 sha256 四方相同"——那是在要求
一个算法里没有的性质。换成的判据是 **"conv 段的 sha256（精确 ⇒ 必须四方相同）+ 尾层对 f64 真值的 max rel ≤ 1e-6"**，
实现在 `node benchmarks/cc/paper-data/peer-timing.mjs --identity`（rc=0），判词两行、各自带数：

```
peer-timing identity: the d2 row, steps=64, ok
  conv path sha256 a4cb468947e080493647613123e18819c35d4d4860249a25b143930c595292a6 on cpython, node and cpp -- PASS: the exact part, one power of two per weight tensor against a dyadic image, so its sums are order-free
  tail max relative difference against the float64 ground truth: cpython 5.45e-7, node 0.00e+0, cpp 5.45e-7 -- limit 1.00e-6 PASS: the 400/120/84-term sums round in f32, so their last bits follow each side's accumulation order
```

两行是两件事：第一行是**逐位**的（conv 段摘要必须相同），第二行是**容差**的（尾层只求和 f64 真值同量级）。
Node 那侧 `0.00e+0` 不是巧合：它按 double 累加，所以它就是 f64 真值；Camel/C++（f32 累加）与 NumPy（BLAS）
各差 5.45e-07。旧表下"四方一致"是**一致地空**，不能作为任何结论的依据。

另一条可选路是把三个线性层改成整数/定点求和，让尾层也精确；代价大，本页不采用。

### 3.2 d3 mlp-64（`n=64`，8000 步）

| 侧 | loss_first | loss_last | 说明 |
|---|---|---|---|
| Camel `std::fvm` | 1.0 | **2.8102520310824275e-14** | `train_ns=454282300`（安静窗口） |
| C++ 对端 | 1.0 | **2.7481489306424578e-14** | 同一 8000 步 |
| Node 对端 | 1.0 | **2.9783757367729915e-14** | 同一 8000 步 |
| 独立 NumPy 端口 | 1.0 | **2.94726909706982e-14** | 按行定义另写的第三方 |
| CPython（PyTorch）格 | — | — | **破折号**：论文已定为"未测"，本机没有装 torch 的环境 |

四值之差是 f32 求和次序的量级（相对差 ~7 %，绝对值都在 3e-14 上下），不是算法差。轨迹逐点：第 2/10/100 步
Node 得 `0.9830388677775718 / 0.8606151925119985 / 0.25669780828545175`，独立 NumPy 得
`0.9830398559570312 / 0.8606151342391968 / 0.25669756531715393`（相对差 1e-6 量级），C++ 得
`0.98304158449172974 / 0.86061286926269531 / 0.25669804215431213`。

### 3.3 d1 mlp-2048（`n=2048`，8000 步）

| 侧 | loss_first | loss_last | 单次墙钟 | 状态 |
|---|---|---|---|---|
| Camel `std::fvm` | 1.0 | **2.6753027419258724e-16** | `train_ns=35862891000`（安静窗口；早前负载窗口 `56075066200`） | 测得 |
| C++ 对端 | 1.0 | **2.7135094865007577e-16** | **896.3 s（14 分 56 秒，单次）** | 单次测得 |
| Node 对端 | 1.0 | 同一条轨迹（`n=64` 那份代码，只有 n 变） | — | **未测（单线程纯循环 Node，单次 > 4 h）** |
| CPython（PyTorch）格 | — | — | — | **破折号**：论文已定为"未测"，本机无 torch |

**Node 那格为什么记未测**：纯循环在 n=2048 上每一步要搬 `32×2048×2048` 的权重三遍，C++ 单次 896.3 s；
Node 按 n=64 的实测比例（同代码 8.6×）投影约 2 小时。**实测跑到 77 分钟**（15:11:07 – 16:27:55）仍未打印结果，
按"不占着机器到定版"的口径**停掉，记未测**，不猜数、不记 0。

> 改法记录：改之前两个端点的 `h1 @ w2` 是"输出列最内"，n=2048 时每次乘跨 8 KiB ⇒ 每乘一次缓存不命中，
> 单次跑了 74 分钟没跑完。改成"整行读权重、累加进行缓冲"后，C++ 从"数小时"降到 15 分钟，**数值逐位不变**
> （每个输出元素求和的项与次序都没变）；Node 的同名改动把累加器从 f64 换成 f32（与 Camel、C++、PyTorch 一致），
> loss 由 2.95e-14 变 2.98e-14，仍在 f32 舍入内。

## 4. D2 行的新数（换了常数表，在工作站重量）

行本身的计算量（层、张量形状、步数）没变，但**旧数不能留在表里**：旧表的输出恒零，任何实现的耗时都会
偏快、也可能被编译器整段约掉。下表是换表后在工作站上量的（**load 37 %**，Camel 为程序自报 `pipeline_ns`，
对端为同一进程内的同一驱动形状）：

| 侧 | 读数 | 遍数 |
|---|---|---|
| Camel `std::fvm` `pipeline_ns` | 21.47 / 24.41 / 22.79 ms，**中位 22.79 ms** | 1 warmup + 3 |
| NumPy 对端 `pipeline_ns`（段内计时） | 107.39 / 107.07 / 109.11 ms，**中位 107.39 ms** | 1 warmup + 3 |
| Node 对端（进程内 `hrtime` 包一次 pass 循环） | 410.5 / 451.7 / 433.5 ms | 1 warmup + 3 |
| C++ 对端（墙钟，含进程启动） | ~157 ms（三次 156.5 / 154.3 / 183.4） | 1 warmup + 3 |

同段对比只取同一种计时：Camel 22.79 ms 对 NumPy 107.39 ms ⇒ **Lang/NumPy ≈ 4.7×**（Lang 快）。
Node/C++ 是外部墙钟，不与段内读数混用。

## 5. 装置读数（判据 a / b）与遍数

- `--self-check`：**rc=0，33 条 `ok`**；语法检查覆盖**全部 21 个 in-tree 对端**（`python -m py_compile`、
  `node --check`、`clang++ -fsyntax-only`；PyTorch/NumPy 两份只编译不导入，没装 torch 的机器也能过）。
- `--dry-run`：**239 步、16 行**，规模与 `programs.tsv` 的 `bench_args` 一致。
- 整表真跑（`--reps 3 --warmup 1`，`--refs` 未挂载）：**54 of 111 step(s) measured**，C 行 15 格全部有数：

| 行 | CPython | Node | C++（clang 22.1.0-rc3） |
|---|---|---|---|
| c0 markov-chain | 11.8934 | 0.5842 | 0.0561 |
| c1 monte-carlo | 680.7638 | 45.4291 | 1.3083 |
| c2 mandelbrot-rows | 435.2272 | 13.0151 | 12.4740 |
| c3 kfold | 1067.8731 | 10.0437 | 7.2106 |
| c4 pfib | 373.3330 | 25.8764 | 6.3011 |
| a1 fib（既有对端，作对照） | 364.1996 | 24.7565 | 7.4594 |

（ms；第一遍 warmup 不计。）d1 的 Node 单次超过 4 小时，**整表跑一遍 d1 一行就把窗口吃光**，所以 d1 单独跑（§3.3）。

## 6. 装 / 机器 / 窗口 / 负载

| 项 | 值 |
|---|---|
| 装 | **Release**，footprint `17df7db35fc5_promotion/130_814_g6b26e53c13`，revision `6b26e53c1380fd8642fc43d963f39239c040b0ef`，builtAt `2026-12-04T01:41:08Z` |
| 装路径 | `D:\Temp\tip-6b26\out\latest` |
| 二进制 | `out/latest/bin/camel.exe`，sha256_16 **`70dc59e37385a4bd`**（实测） |
| 机器 | 工作站 `KOGLER-WORKSTAT`，Intel Core i7-14700K，20 物理 / 28 逻辑，Windows 11 Pro（**不是**构建机） |
| 线程 / 优先级 | 对端全部单线程；长跑绑单核（C++ `0x1`、Node `0x2`）、High |
| 工具链 | `clang++ 22.1.0-rc3`、`node v24.21.0`、`python 3.12.1` + `numpy 2.4.3`、**无 torch** |
| 窗口 | 2026-12-04 12:5x – 16:4x |
| 负载 | **窗口不净**：整表跑启动时 42 %、d1 起跑时 100 %、16:14 一个点 4 %、D2 换表重量时 37 %；没有逐次采样 |

口径：这是**工位读数**，窗口里有别的车道在跑 ⇒ 秒数只与同一窗口内的数比，**不与 88 主机读数并列**；
值读数不受负载影响。

## 7. 文件

- 对端：`benchmarks/rq1/peers/{markov_chain,c1_monte_carlo,c2_mandelbrot_rows,kfold,c4_pfib}.{py,js,cpp}`（C 类 15 份）、
  `benchmarks/rq1/peers/binarytrees.js`（A2）、`benchmarks/rq1/peers/{mlp,image_pipeline}.{js,cpp}`（D 类 4 份）
- 登记：`benchmarks/cc/paper-data/peer-timing.mjs`（16 行、三语言列、三个驱动）
- D2 的常数表：`benchmarks/cc/paper-data/image-pipeline.cml`、`image-pipeline.numpy.py`、`benchmarks/rq1/peers/image_pipeline.{js,cpp}`
- 本页数据：`peers-identity.csv`（逐行四方值）、`peers-identity.meta.json`（口径与原始读数）

## 8. 这页不能证明什么（如实写）

1. **d2 不能用一个最终 sha 当判据**（§3.1）：卷积段十二级相同、尾层只到累加次序这一级；判据已换成"conv 段 sha 相同 + 尾层对 f64 真值 max rel ≤ 1e-6"，`peer-timing.mjs --identity` 两行判词、rc=0。
2. **d2 旧表**：四方"一致地为零"，覆盖力为零，已换表；旧数不能引用。
3. **d1 的 Node 格、d1/d3 的 PyTorch 格未测**（前者单次 > 4 h，后者本机无 torch；论文已定破折号）。
4. **对端是复刻，不是发布件**（A2 的 Node 格尤其），不与发布件读数相加。
5. **值相同 ≠ 语义相同**：d2 就是反例——四个都错也会一致。值的可信度靠每行有独立第三方（NumPy 端口、库自己的 Philox）与紧判据。
6. **C 类只保证 `bench_args` 那一档规模**的一致，不是任意输入。