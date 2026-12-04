# `D2`（`image-pipeline`）在新常数表下的各档时间

**这一页只回答一件事**：`D2` 那一行**换了常数表之后**（新的输入表 `eye*0.5 − 0.015625`，见 `benchmarks/cc/paper-data/image-pipeline.cml` 文件头），在 `std::nvm` / `std::fvm` / `std::jit` 三档上各是多少毫秒，与 NumPy 对端的 `107.39 ms` 差多少倍。**`cpp` 那一档给的是拒收原文**，不是时间——`std::cpp` 翻译不了这一行。

**为什么要换表**：旧常数表下整条流水线的输出恒零（`conv1` 全负、ReLU 后 `nnz 0`），四方打印的是 320 个 0 的摘要，**任何跳过流水线吐零的实现都能过**；新表下图像均值 +1/448、两种符号都在，ReLU 留下 11136/37632 个值，摘要才取决于整条流水线。旧表下的时间一律不可用（旧实现可能被整段约掉）。

## 1. 时间（每格 5 次，首轮丢弃，取中位）

| 档 | 无 `std::opt` | 带 `std::opt` |
|---|---|---|
| `std::nvm` | **29.33 ms** | **29.44 ms** |
| `std::fvm` | **29.10 ms** | **29.63 ms** |
| `std::jit` | **28.92 ms** | **29.10 ms** |
| `std::cpp` | **翻译拒收**（原文见 §3） | **翻译拒收** |

**换装前后差多少（挡住拿旧数对账）**：`D2` 这三格上一版取自主检出 `D:\Projects\Camel\out\latest`（sha16 `e978d7715bf3f63e`），那是不该取数的装；换成本车道从定版尖 `478091964e` 自建的装后，同程序同口径的差是 **`nvm` 28.16 → 29.33 ms（+4.1 %）、`fvm` 28.02 → 29.10 ms（+3.9 %）、`jit` 28.14 → 28.92 ms（+2.8 %）**，即 **2.8–4.1 %**；**页取新装的数**，旧数不再使用。

口径：程序自报的 `pipeline_ns`（`timed(...)` 包住 `steps=64` 那一段，初始化不在里面），单位已换成 ms。
- 论文正文要引的那一格是 **`std::nvm` = 29.33 ms**（不挂 `std::opt`）。
- 本窗（定版装的窗）六格都在 `28.92–29.63 ms` 之间，散度小；上一窗里 `nvm/opt1` 曾有两轮 `57.85`/`57.89 ms` 的抖动，本窗没有复现。原始行在 `d2-raw.csv` 里，不剔除。

## 2. 与 NumPy 的比值

**NumPy 参照 `107.39 ms` 的出处**：`internal/reports/cc-prelim/readings-1204/peers-identity/peers-identity.cn.md` §4（D2 行的新数），那里记的是 NumPy 对端在同一进程内自报的 `pipeline_ns`：`107.39 / 107.07 / 109.11 ms`，**中位 107.39 ms**，`1 warmup + 3`，与 Camel 侧同一驱动形状、同一段计时（不是墙钟）。本页沿用这个数，不重测对端。

| 比 | 值 |
|---|---|
| `std::nvm` 29.33 ms 对 NumPy 107.39 ms | **3.66×**（Lang 快） |
| `std::fvm` 29.10 ms 对 NumPy 107.39 ms | **3.69×** |
| `std::jit` 28.92 ms 对 NumPy 107.39 ms | **3.71×** |

> 早前 `peers-identity` 在另一窗里记的 Camel 侧 `std::fvm` 是 `22.79 ms`（load 37 %）。**本窗是另一个窗口**（见 §4），所以这里是 `29.10 ms`；两窗的数只在本页内相互比较，不与 `88` 主机读数并列。

## 3. `cpp` 那一档为什么是拒收

```
camel benchmarks/cc/paper-data/image-pipeline.cml --arg steps=64 std::cpp
EXIT=1
error[RuntimeDiag::TranslationRefused]: Translation pass 'std::cpp' refused the graph: function 'main' uses the operator 'tensor:eye', whose result of type 'f32[28, 28]'
  --> benchmarks\cc\paper-data\image-pipeline.cml:98:44
   |
98 |     let image = reshape<[1, 1, 28, 28]>(eye::<f32>(28) * f32(0.5) - f32(0.015625))
   |                                            ^^^^^^^
help: A translation pass only translates the graph the preceding passes left. Run the passes named in the message before it, or remove the construct it cannot express.
```
这是**翻译层的拒收**，不是时间慢：`D` 类三行（`d1`/`d2`/`d3`）都不进 `std::cpp` 列（同早前那条“`std::cpp` 列（a–c 类，d1–d3 翻译拒收）”）。所以本页 `cpp` 列没有数，也不该有。

## 4. 装置、窗口、负载

| 项 | 值 |
|---|---|
| 装 | Release，`D:\Temp\tip-478091964e\out\latest`（**车道从定版尖 `478091964e` 自己建的**，`node scripts/build.js`），`bin\camel.exe` sha256 **`723d5c0415a603a39ea2d6f98f2b5b1a1b4bcca4d4846e602cceb0893489cc51`**；`--version` 首行 `Camel v0.2.50 (Build 15c37d686ecd_promotion/131)`；`revision` `478091964eb39bffd6f0dc48d62b2798ec71f906` |
| 为什么不用旧的 | 上一版这一页用的是主检出 `D:\Projects\Camel\out\latest`（sha16 `e978d7715bf3f63e`），那是**违规取数**；本页的数全部换成本车道从定版尖建的装重跑，旧数不再保留 |
| 机器 | 工位 `KOGLER-WORKSTAT`，Intel Core i7-14700K，Windows 11 Pro（**不是**构建机） |
| 线程 / 优先级 | 单线程（`OMP/MKL/OPENBLAS/NUMEXPR=1`），绑核 **`0x4000`**（核 14），**High** |
| 遍数 | **6 次，首轮丢弃**（与 M0 同口径：`--reps 6`，第一次付加载与首次分配） |
| 负载 | **窗口不净**：每次跑前/后各采一次，配对的 `load_before→load_after` 记在 `d2-raw.csv`，最低 5.4 %、最高 52.8 %；表里的中位只作**本窗内相对比较** |
| 为什么自备 runner | `matrix-run.mjs` 调 `benchmarks/rq1/matrix/run_cell.sh`，后者要一行 `camel-time`（这台 Windows 装上不写），实跑结果是 `d2/nvm/opt0 rep 1/6: no-output exec undefined ms`、`6 not 'same'` ⇒ 改用 `run-d2.ps1`，**口径与 M0 相同**（同一程序、同一 `--arg steps=64`、同一 ±opt、同样的丢首轮与中位） |

## 5. 这一页不能证明什么

- 不证明 `D2` 的四实现数值一致（那是 `peers-identity` 页的事，判据在卷积段与线性尾要分开看）。
- `nvm` 与 `fvm`/`jit` 的差（28.16 / 28.02 / 28.14）在**本窗的抖动范围内**，本页不据此说哪一档更快；要分开需要净窗。
- 不与 `88` 构建机上的读数并列（机器不同）。

## 6. 复跑

```powershell
pwsh -File benchmarks\cc\readings\d2-new-constants\run-d2.ps1 -Reps 6
```
原始行：`d2-raw.csv`（本目录）；程序与常数表：`benchmarks/cc/paper-data/image-pipeline.cml`。