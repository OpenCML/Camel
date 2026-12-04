# D 行对端比值（D1 n=2048、D2 steps=64）——prelim-not-quiet

## 0. 口径（与 M9 一致）

**工作站** `KOGLER-WORKSTAT`（不是构建机）、掩码 **`0x0FFF5555`**（P 核各取一逻辑 + 12 个 E 核 = 20 个物理核）、**High** 优先级、
**同一窗口内交替**（先 Lang，紧跟一次对端）。安装：**Release**、footprint `17df7db35fc5_promotion/130_776_gf555af72e1`、revision `f555af72e1`、
`out/latest/bin/camel.exe` sha256_16 **`97a9f3280297d7d0`**。

**两侧都取各自程序自报的工作段**（不拿墙钟对工作段）：D1 两侧都是 `train_ns`（一次 timed 框住 8000 步）；
D2 两侧都是 `pipeline_ns`（Lang 侧 `timed()` 框住 `passes(...)`；NumPy 侧 `bench()` 的 64 次前向循环），
且 D2 两侧输出校验和相同（`7b6436b0…`）⇒ 同工作段、同结果。

## 1. 表（单位 s；比值写死为 **Lang / 对端**，<1 表示 Lang 更快）

| 行 | 规模 | Lang | Lang 中位 | 对端 | 对端中位 | 比值 | 说明 |
|---|---|---|---|---|---|---|---|
| D1 | n=2048 | std::fvm | 47.500130 | PyTorch | 131.362971 | **0.3616** | 同一负载带的那一次交替（load 39.3 % / 35.9 %）；PyTorch 另一侧两次在 180 s 上限被停 |
| D1 | n=2048 | std::fvm | 54.605646 | PyTorch | 250.031682 | 0.2184 | 重试：对端在 **70.9–79.4 %** 负载下跑完，Lang 侧同一轮是 39–67 % ⇒ **负载偏差，只作样本不作格子** |
| D2 | steps=64 | std::fvm | 0.028950 | NumPy | 0.217664 | **0.1330** | 两侧各 5 次交替，全部完成 |

**min–max**（s）：D1 Lang 47.500130 / 56.287252；D1 PyTorch（pass1 唯一完成值）131.362971；D1 PyTorch 重试 240.228846 / 259.834518；
D2 Lang 0.028489 / 0.029994；D2 NumPy 0.204648 / 0.227935。

## 2. 这一格没凑满 3 次的地方（如实写）

- **D1 的 PyTorch 侧三次没凑齐**：同一台机、同一掩码，n=2048 的 PyTorch 在 36 % 负载下要 **131 s**，在 70–79 % 负载下要 **240–260 s**。
  第一次交替里 rep2/rep3 在 180 s 上限被停（记 **TIMEOUT**，不猜数）；紧接着的重试里 rep1/rep2 跑完、rep3 在 300 s 上限被停。
  ⇒ D1 可用的**同负载交替对**只有 rep1 那一对（0.3616）；其余值按原样列出，不合成一个"中位比值"。
- **D1 的对端为什么比 M9 慢一倍**：同一个 PyTorch n=2048，**36 % 负载下 131 s**、**70–79 % 负载下 240–260 s**——不是 PyTorch 变慢，是**机器被别的车道占着**。所以本页 D1 的绝对秒数不能与 M9 的 n=1024/2048 绝对值横向相比，比值只在**同一负载带内**成立。
- 这台机整段**不净**：逐次 load 见 meta 的 `load_per_run`，全窗 **35.9 % – 79.4 %**；`prelim-not-quiet`。

## 3. D2 为什么可信

五次交替全部完成，两侧都在同一段 0.6 s 内先后跑完，load 对两侧同等作用；Lang/NumPy = **0.1330**（Lang 约快 7.5 倍），
五次里单次比值 0.125–0.140，离散不大。两侧输出校验和逐位相同（`7b6436b0…`），**不是**拿墙钟对工作段。

## 4. 安装 / 机器

| 项 | 值 |
|---|---|
| 装 | Release，footprint `17df7db35fc5_promotion/130_776_gf555af72e1`，revision `f555af72e1`，`D:\Temp\cpp-column-tree\out\latest` |
| 装路径 | **`D:\Temp\cpp-column-tree\out\latest`**（`std::cpp` 列那棵）；与 `D:\Projects\Camel-wt\fc-fetch\out\latest` 那枚是**同一 revision 的两次构建**：同 `_g`、**不同 sha** |
| 二进制 | `out/latest/bin/camel.exe`，sha256_16 `97a9f3280297d7d0`（**实测**） |
| 机器 | 工作站 `KOGLER-WORKSTAT`，i7-14700K，20 物理 / 28 逻辑，Windows 11 Pro |
| 掩码 / 优先级 | `0x0FFF5555` / High |

> `8df31f87…` 是 **`fc-fetch`** 那枚 `bin/camel` 的 sha256；本页读数一律出自 **`cpp-column-tree`** 那枚 `camel.exe`（`97a9f328…`）。两者是**同一 revision `f555af72e1` 的两次构建**，sha 不同是正常的（构建不完全可复现），**不是同一枚二进制**。
