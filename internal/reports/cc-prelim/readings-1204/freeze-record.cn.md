# 定版记录（2026-12-04 夜间读数）

**这一页的用途**：决策者与论文**只引这一页**。页内每个数都指向仓里某个文件的一行，页面本身不产生新读数、也不做二次计算；数之间的口径差异写在对应的行上。

引用约定：`文件:行` 指**该文件当前版本**的行号（本页写下时的尖见第 1 节）。行号对不上时以文件内容为准，并把这一页当过期处理。

## 1 定版尖

| 项 | 值 |
|---|---|
| 定版尖 | `{{TIP_SHA}}`（11:50 填，不猜） |
| `develop` 快进后的 sha | `{{DEVELOP_SHA}}`（11:50 填） |
| 定版时间 | `{{FREEZE_TIME}}`（11:50 填） |
| 定版时的整树 fast 判定 | 见第 3 节 `{{RED_TABLE}}` |

**与本页各节的关系**：第 2 节的读数分别取自各自那一页自述的树，**不要求**都与 `{{TIP_SHA}}` 相同——所以每行都写明它取自哪一页/哪个源；跨尖混算在第 5 节第 3 条里禁止。第 2.4 节那页**已并入尖**（`readings-rq1-r4.md`，随 `docsgen/readings-fixes` 并入）；填 `{{TIP_SHA}}` 时顺手核一句 `git cat-file -e {{TIP_SHA}}:internal/reports/cc-prelim/readings-rq1-r4.md`。

## 2 今晚可直接引的数

### 2.1 R7（并集口径，`D-1204-90`(4)）

- **工作站 6.386 %**（分子 16.729 ms ÷ 分母 262.659 ms），逐轮 6.257–6.559 % — `internal/reports/cc-prelim/readings-1204/r7/README.cn.md:53`（并排表同一行在 `:29`）。
- **宿主 5.447 %**（19.130 ms ÷ 350.093 ms），逐轮 5.176–5.919 % — `…/r7/README.cn.md:54`。
- `commit` 的 **14** 个相位里：**2** 落在 `pass[std::macro]` 段、**12** 在 `std::opt` 段、0 段在别处；7 轮每轮都是 2/12/0 — `…/r7/README.cn.md:60-66`（表列"14 相里 macro/opt/其它"），相位数两台相同见 `:33-44`。
- `std::opt` **30.69 %** 单列（7 轮中位 80.613 ms）：它是"编译流水线里的优化"，**不进 R7 分子** — `…/r7/README.cn.md:113`，口径原话在 `:107`。
- 并集口径的定义（分子 = `commit` 各相 ∪ `first_execution` 各相 ∪ `pass[std::macro]` 的区间并集 + `graph_sweep_ms`，逐轮算再取 7 轮中位）— `…/r7/README.cn.md:49`。
- 逐轮明细：`…/r7/r7-union-workstation.csv`、`…/r7/r7-union-host.csv`（各 7 轮，表在 README `:56-78`）。
- **两套各自标机、不混算** — `…/r7/README.cn.md:13`。本页照此只给两套并列，不给"平均"。

### 2.2 启动行（同窗 `w-034505`，一把尺）

- **nvm 44.03 / fvm 44.32 / jit 47.17 / prl 48.15 ms**（12 程序 × 10 轮 = 每格 120 行取中位）— `internal/reports/cc-prelim/readings-1204/m6-peers/startup-peers.csv:122-125`。
- 带 `std::opt` 的那一列（**不是启动**）：**165.26–175.95 ms**（nvm 166.52 / fvm 167.28 / jit 165.26 / prl 175.95）— 同文件 `:126-129`，`status=ok-opt-row`。它与上面四行不是一个量，不得并成一列。
- 对端同窗：**python 28.36 / node 68.48 / cpp 7.83 ms**（4 程序 × 10 轮，各 40 行取中位）— 同文件 `:130-132`。
- 窗与可比性：窗口 `2026-12-04T03:45:05+08:00`–`03:56:23+08:00`，绑核 `0x0FFF5555`、threads 20、High 优先级；每列都由同一个驱动进程 spawn 被测程序、从外面计时 ⇒ **列间含同一份 spawn 成本**，这是窗内可比的原因，也是不能与别处读数并列的原因 — `…/m6-peers/startup-samewindow-w-034505.meta.json`（`window` 段、`comparability` 段）。
- 逐条明细：Camel 四引擎 960 行 `…/m6-peers/startup-camel-window-rows.csv`；`std::cpp` 三段 `…/m6-peers/startup-cpp-three-part-window-rows.csv`（plain 合计 4360.9 ms / opt 合计 2459.8 ms，绝大部分是编译器那一段，不是 translate）。
- **旧四行 26.05 / 25.90 / 26.10 / 31.90 标 `superseded`，不得引用** — 同 CSV `:133-136`。

### 2.3 RQ1-R3 每版本事实数

- median **2** / max **4**（图谱内容组各算一行；`FACT` 行 14、带版本的 7 行）— `internal/reports/cc-prelim/readings-rq1-r3.md:38-39`。
- 严格"每版本"口径：**1.5 / 3**（10 条 stamped 事实落在 6 个版本：3,2,2,1,1,1）— 同页 `:58-60`。两个数都写、因为前者是 dump 的行、后者是严格的每版本 — `:59-61`。
- 同一次运行的探针：**`graph_versions_live_max = 10 006`**（`graph_versions_max=0`）、`graph_peak_kb = 18 757`、`graph_collections = 1`；默认预算与 `--spaces graph_mb=64` 逐字段相同 — 同页 `:69-73`，解释在 `:82-85`。
- 这是**计数类**读数，不依赖时间；尖若移动只需看输入是否变 — 同页 `:7-9`。

### 2.4 RQ1-R4 首执行

- 新版本首执行（**建图 + 编译 + 首次跑**）**0.1039 ms**（240 样本中位）；**编译 + 首次跑 0.0212 ms**；**后续 0.000641 ms**；比值 **162× / 33×** — `internal/reports/cc-prelim/readings-rq1-r4.md:36-38`、`:52-53`。
- 新进程第一轮 **0.186 ms**（12 样本）— 同页 `:35`；这个 0.186 与 0.1039 的差是进程首次碰到建图/编译器，不是每版本成本 — `:46-50`。
- **并入状态**：该页**已在尖上**（`internal/reports/cc-prelim/readings-rq1-r4.md`，随 `docsgen/readings-fixes` 并入），本节的数可直接引作尖上读数。核对：`git cat-file -e {{TIP_SHA}}:internal/reports/cc-prelim/readings-rq1-r4.md`（返回 0 即在）。
- 它与 R7 的 `first_execution`（0.688/0.770 ms）**不是一个量**：不同构建、不同计时器、不同分母，不得相除或相加 — 同页 `:57-72`。

### 2.5 RQ2-2（ONNX 与直接调用）

- **`ratio_first = 718×`（区间 154–1524）** — `internal/work/cc-eval-readings/history.md:738`（Release 正本，run `20261204_040639_4968_bwny`：`[PASS] onnx_vs_direct`、`total 1 / pass 1 / fail 0`）。
- 一致性：7/7 reps `max_abs=0.0`、`logits_sum=-192.71596`、same-digest — 同条 `history.md:738`；逐次 C3 明细 20 行全为 `-192.71596` / `0.0` — `internal/reports/cc-prelim/rq2-c3-onnx-run-prelim.csv`（`logits_sum`、`max_abs_diff` 两列）。
- `direct` 的**区间** 0.0963–0.3696 ms（6/7 在 0.096–0.135，一次 0.3696，中位 0.1119）— `internal/reports/cc-prelim/readings-1204/rq2-2-onnx-vs-direct.csv`（7 行，仓内转录；仓外原件的 sha256 在 `rq2-2-onnx-vs-direct.meta.json`）。**区间要写全、不藏 0.3696**：删了会让读者以为 `direct` 稳在 0.1 级。
- **`746×` / `470×` / `0.1093 ms` 是 profile 构建的数**（run `20261204_033810_5556_2xva`、同 tree `719a4b0f4cde`、profile 二进制 `bf3f6878…`），与 Release 正本同一 tree、两个二进制；Release 对 profile 的首调用差 3.9%（`745.948 / 717.784`）— `rq2-2-onnx-vs-direct.meta.json` 的 `profile_comparison`。**两者不混引。**
- **`ratio_warm` 不引点值**：两侧都明确"不单独引用"（Release 8.87–52.15 ms / profile 9.76–117.15 ms），只写"暖调用比首调用快、仍比直接调用慢两个数量级以上" — `history.md:738`。
- 两处口径写死：claim 里的 "2.1 ms for the direct call" **不是本程序的 direct**；"慢 N 倍"一律按**本程序配对的 direct** 算 — `history.md:738`。

### 2.6 设备（C2，图 8）

- **图 8 现在按段给**（提升版 §5.3 那个程序，profile 装 `_gf886ae41e65f`，同一窗口）：`read` / `scalar` / `train` / `inference` 四段，C0 `std::macro std::fvm` = 114.3 µs / 75.7 µs / **103.939 ms** / 263.5 µs；C1 `std::macro jit::compile std::fvm` = 112.3 / 62.8 / **93.084** / 247.3；Rjit `std::macro std::jit` = 121.6 / 70.8 / **91.940** / 274.3 — `internal/reports/cc-prelim/readings-1204/fig8-segments/fig8-segments.csv`，页 `fig8-segments.cn.md`。
- **结论只落在 `train` 段**：C1 比 C0 少 **10.855 ms（10.4%）**、Rjit 少 **12.000 ms（11.5%）**；`read`/`scalar`/`inference` 三段差 2–16 µs，是抖动。**抖动上界有实测**：C3′（同 C1 代码、只改 `eval` 段）的 `train` 读 97.017 ms，比 C1 高 4.2% ⇒ 10.4%/11.5% 在界外 — 同页结论段。
- **C3′（`C1` 加 `onnx::run`，先导出、不经 `tiles::compile`）**：`inference` 取 warm `run`，重复七次 `9.568 / 13.741 / 14.387 / 22.715 / 37.280 / 42.838 / 78.981 ms`（**八倍摆动**）、直调六次 239–333 µs ⇒ **只写量级**：至少是慢直调的 28 倍、另一端约 330 倍；`build 55.0–62.7 ms` 与首次 `run 48.5–68.6 ms` 稳定、单列。变体程序在树内 `benchmarks/rq2/c3p_onnx_eval.cml`（sha256 `34f2d713…`）。`onnx::run` 是**算子**不是 pass（`src/stdlib/onnx/module.cpp:704`；模块唯一注册的 pass 是 `onnx::export_model`，`passes/export.cpp:56`），所以它是 `eval` 段变体、不是一条流水线。
- C2 / C3（带 `tiles::compile`）**仍未取到**：`train` 段 `exit 1`；在 `F_c2`（早于 `65c57258a1`）上读作 `nn.sgd: sgd: gradient shape differs from its parameter.`，**含该修的装上**预期变为 `transpose has no transpose for this function` 的点名诊断（`65c57258a1` 已进尖）——两档都不给图 8 的行。
- **C2 的 ONNX 那格：经 `tiles::compile` 后导出被正确拒收**（`ExportUnsupported: impure operator 'tiles:download_block'`，`exporter.cpp:4647`/`module.cpp:1048`）——**不是缺陷**：旧装 `_g9e62d629ed` 能导出（3890 B）是**那时 tiles 没把块放上设备（静默退回）**。⇒ 图 8 与 RQ2-3 的 ONNX 档用 `C1` + `onnx::run`（即 C3′），**静默退回 vs 点名拒收**是本页要讲的例子 — 卡 `C-1204-86`、`rq2-3.cn.md`。
- `tiles` 手写反向对照：同一训练步在设备上跑得起来，**`kernels 4012`**、RTX 4060 Ti — `internal/work/tiles-backward/history.md:34`。该读数取自树 **`rev 0fdf7459b9`（不是尖）** — `internal/reports/cc-prelim/tiles-c2-standard-b100-20261203-203346.meta.json:3`（`source_commit`）与 `:13`（`revision`）。定位：**存在性证据**，**不是 `with_grad` 路线**，**不进图 8** — `history.md:34`。
- C2 `eval` 段（前向）：`device cuda:0`、`kernels 8`、`compiles 1`、`logits` 13 块 `body:"device"`，两次运行 8/8 一致 — `internal/work/tiles-backward/history.md:31`。C2 `scalar` 段：`exit 0` 但 `device cpu / kernels 0`（不调 `logits`）— 同条 `:31`。

### 2.7 RQ2-3 一致性（93 格，冻结树上重读）

- **93 格 = 87 逐位相同 / 5 不同 / 1 未测**：`C0`/`C1`/`Rjit` 与 `C0` 差 **0**；**5 个不同的全在 `C2`**（带 `tiles::compile` + `#gpu` 变体），数值面 max_abs **`9.5367431640625e-07`（`2^-20`，在 `max|logit|=6.244156` 处正好 2 ulp）**、max_rel **`8.286606316687539e-05`**（落在 `|logit|≈0.0115` 的元素上）；**1 格未测** = `C2` 的 ONNX（被正确拒收）— `readings-1204/rq2-3-consistency.csv`、`rq2-3.cn.md`、`rq2-3-consistency.meta.json`。
- **两把极值必须分开**：**印出来**的最大差是 `logits_sum` 的 `4.0000000012696546e-05`（`-192.716` vs `-192.71596`，**位数不同**，量的是打印精度）；**数值面**最大差才是 `9.5367431640625e-07`。
- **配置名按论文**：`C0 = std::macro std::fvm`、`C1 = std::macro jit::compile std::fvm`、`C2 = std::macro tiles::compile std::fvm`（`#gpu` 变体）、`Rjit = std::macro std::jit`；页里旧名（`C1/C2/C3/auto`）有对照表。`C2` 那档 `device=cpu`、`kernels=0`（Linux 构建机无设备，**设备列对这次读数不适用**）。
- **93 怎么数**：四配置各 21 标量/离散键 + 2 数组 = 23，`C2` 多 ONNX 一格 = 24 ⇒ `23×3+24 = 93`；`extra_printed_keys` 为空 ⇒ 程序 `vjp`→`autodiff` **没有增删任何一格**。驱动已入库：`benchmarks/cc/paper-data/rq2-3-consistency.py`。
- **5 格差异的定因**：同一驱动、同一程序在旧装 `_g9e62d629ed` 上是 93/93 ⇒ 差不是程序改名造成的，是 `F_c2` 这条 tiles 路径。

### 2.8 R1 规模阶梯（工作站）

- `tiered`：**316 200 / 316 900 / 319 200 / 373 100 / 937 700 ns**（10² 到 10⁶）；10⁵ 只 1.18× 10²、10⁶ = 2.51× 10⁵；重复性 1.6–5.9% — `readings-1204/r1-tiered-workstation.csv`、`r1-tiered.cn.md`。
- **这一版的装是 `_g0fdf7459b9_dirty`（30 路径），不是尖**：它的 `tiered` 列不受 `edeb13fe0b`/`bc3078205b` 两笔影响，`all` 列不能读作完整检查（`all/tiered` 那组 `0.97/1.00/0.99/0.99/3.65` 带拒绝原文）。**08:00 读数轮在干净 F 上重取**；在重取回来之前，本页引 `tiered` 必须同时写这句。

### 2.9 RQ1-M10：`std::opt` 有没有把梯度图变小（按图数）

- 三条只差一样（同一程序、同一窗口）：A `std::opt std::run`、B `std::macro std::opt std::run`、C `std::macro std::run` — `readings-1204/rq1-m10-contrast/`（`m10-contrast-graphs.csv`、`contrast-step-time.csv`、页）。
- **结论：没有变小。** B 与 C 只差 `std::opt`，反向图 **59 → 62 节点（+5%）**（`mlp_backward` 22→46 被内联放大、`loss…backward` 37→16 被合并），前向图整体并进 `__root__`（4 张 52 节点 → 0 张）；**是内联与合并**，步时只快 **9.9%**（195.0 → 175.6 µs）。
- A 没有 `std::macro` 时前向/反向图 **运行时才有**（静态图无 forward 图；`root` 490 节点里是通用 `opt::merge_rounds` 411 + loss 15）。
- **现页 `m10/` 那组 `1278→3208`、`65→3` 是整程序合计**，不能当“`std::opt` 优化了梯度图”的证据 — `readings-1204/m10/m10.cn.md` 与新页并存、meta 互相点名。
- 方法：`std::stats` 只出合计；按图数取自 `std::jgir canonical=true` 的每个 `graph.nodes`，按索引配对并自检“每图之和 = 同次运行合计”（A 978 / B 139 / C 359 全相等）。

### 2.10 M13 的 D 类三行与 BLAS

- **三行不经过 BLAS**：每次 MLP 都打 `GEMM gemm=openblas@…0.3.20 threads=32 budget_threads=32 **lib_threads=0**` — `readings-1204/rq1-m13/m13-classd.cn.md`（CSV 与 meta 同目录）。
- 中位：D1-large-MLP `n=2048` **106.53 s**（min 103.78 / max 118.32）、D3-small-MLP `n=64` **0.6905 s**、D2-image-pipeline `steps=64` **102.65 ms**（`F_c2` 宿主 EPYC 7343、5 rep）。**D1 与旧工作站 41.75 s 跨机不可比**；**比值不写**（宿主无 torch、不装包）。
- **为什么够不到**：两道门 —— `tensor:matmul` 只在该节点带 `tensor.kernel="library"` 时走库（属性由 `tensor::fuse` 写），这三行是 `std::fvm`、没有 fuse；即便有属性，`M*N*K < kLibraryMinProducts = 2^30` 退回 canonical（隐藏层 `32×2048×2048 = 1.34e8`，batch=32 时阈值要 `n ≥ 5793`）。
- **更要紧：现行构建根本没链上 CBLAS** —— configure 原文 `CAMEL_TENSOR_BLAS: no CBLAS found …; the builtin GEMM is the library path`，产物 `tensor.cmo` 无 `cblas`/`openblas`、运行期自报 `builtin-avx2` ⇒ **D 类用不上 BLAS 与门槛无关，改常量是空操作** — 卡 `C-1204-87`、`readings-1204/gemm-threshold.cn.md`。
- **门槛为什么不改**：21 档（`40^3`…`1536^3`、`-t 1`/`-t 20`、5 rep 交错）里 OpenBLAS **全程比 canonical 慢**（`-t 20` 1.20–6.18×；`512^3`=`1.34e8` 慢 1.48×）⇒ **没有交叉点**，`kLibraryMinProducts` 保持 `2^30` — `gemm-threshold.csv`/`.meta.json`。

### 2.11 `prl` 单线程地板

- 尖上 `-t 1`：`prl/fvm` 的 `fib(30)` = **1.002×**（exec 1.007×；每调用 35.02 vs 34.76 ns，差 **0.26 ns**）、`binary_trees` = 0.984×（exec 1.015×）；修前 `0c881ecfad` 是 **1.854× / 1.314×**（exec 2.115× / 1.247×）— `readings-1204/prl-floor-tip.csv`、`prl-floor.cn.md`。收掉它的是已在尖上的 `1d4dfcd7c7`；`make` 层原文 `0 run as task graphs (0 tasks)` / `is serial: runs as bytecode`。
- 两个树分属两个窗口（尖 6%、对照 34% `% Processor Time`），**比值在各自窗口内成立、绝对毫秒不逐格比**；不与 12-01 页逐格比。

## 3 定版时的红

`{{RED_TABLE}}`（11:50 由我填：整树 fast 的 `[SUMMARY]` 与逐名）。填法：原文照贴那一份输出，不裁剪、不改写、不挑行。

## 4 不得引用的东西

| 不得引 | 为什么 | 出处 |
|---|---|---|
| 旧尖 `183 / 1204 / 1331` 那组计数器 | 是旧尖 `8ea5191831`（改前）/ `169b04d46d`（改后）的数；现尖两台都是 `programs_max 41 / versions_max 146 / live_max 860` | `…/r7/README.cn.md:87`、`:91-93` |
| 启动四行 26.05 / 25.90 / 26.10 / 31.90 | 另一窗口、另一驱动（12 程序 × 3 轮，树 `28d89986de`），已标 `superseded` | `…/m6-peers/startup-peers.csv:133-136` |
| `first_execution 0.738 ms` | 旧尖宿主 profile 读数（13 相 `commit` 28.893 ms 那条）；本晚同机同窗工作站是 0.688、宿主 0.770 | `internal/work/cc-eval-readings/history.md:730`；对比 `…/r7/README.cn.md:28` |
| `ratio_warm` 点值 | 两侧都不单独引用，只写量级 | `history.md:738` |
| `43.07 % / 41.78 %` | 旧口径：把 `std::opt`、`std::fvm`、`std::profile`、`defunctionalize` 都当"程序内的遍"直接相加，与 `D-1204-90`(4) 不符，已废 | `…/r7/README.cn.md:30`、`:82` |
| `--old-shape` 的 `1189.95 ms` | `not_a_reading`：workload 形状不同，只作"旧写法明显更慢"（≈22.9×） | `history.md:739` |
| 启动行的 `check_args` 数与矩阵列 `bench_args` 数并排 | 两个规模，不得并成一列 | `…/m6-peers/startup-samewindow-w-034505.meta.json`（`comparability.sizes`） |

## 5 口径纪律三条

1. **构建机只判对错，时间只在工作站。** 对错取构建机的 `[SUMMARY]` / `RUN_EXIT`；毫秒数取工作站。例外只有一个、且写死：R7 是**相位分解**读数，按页内自述用 profile 构建（宿主 `internal/tools/camel-remote.ps1 -Build profile`、工作站 `node ./scripts/profile.js`，均 `RelWithDebInfo`）— `…/r7/README.cn.md:162-163`；R7 的 profile 是为了**相位分解与版本计数**，不是为了时间，它的时间**不与 Release 读数相除、不并列同一张表**。
2. **读数一律 `-Build release`。** profile 构建会往 stderr 打 `[camel] live-version-holders: …` 一行，会把"比对 stderr"的检查拖红；R7 那套不受影响的前提正是"它从不比 stderr" — `internal/reports/cc-prelim/readings-1204/r7/four-classes-host.meta.json:118`，样例行 `…/r7/README.cn.md:140`。
3. **同一类读数一天一页、不跨尖混算。** 每节写清取自哪一页/哪个源；两台机、两个尖、两种构建的数只并列不合并（"平均"、"合计"这类词不进本页）— 依据 `…/r7/README.cn.md:13` 与 `history.md:738`（"Release 与 profile 不混比"）。