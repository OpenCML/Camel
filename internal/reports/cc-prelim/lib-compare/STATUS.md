# 库对照读数：四格的现状（哪格到了、口径是什么、哪格空着、数出自哪里）

本页是 `D:\Temp\cc-eval\lib-compare\` 那四批读数的索引页：**每一格到了就写清口径与出处，没到的写"未测 + 原因"**，不写估计值。四份 `csv + meta` 已随文档批 `db2ed04b2d` 进仓库（`internal/reports/cc-prelim/lib-compare/`），数在本页不重复，只列状态与口径。

## 共同身份（四批同一份）

| 项 | 值 |
|---|---|
| 树 | `D:\Projects\Camel` HEAD `bc2e48ee6e`（读时 32 个脏文件 = 负责人的 WIP） |
| 二进制 | `out/latest/bin/camel.exe`，sha256 `46622f2f5984f264e6d2abc57958f863c38be899d8beaea27119126af6a27a6a`，mtime `2026-12-03 01:03:34` |
| 机器 | 工作站（不是构建宿），win32 10.0.26340，本机 `camel.exe` 直跑 |
| 负载 | win32 无 1m/5m/15m loadavg（meta 里三值写"不可得"）；记录的是 `\Processor(_Total)\% Processor Time` 三样本均值：autodiff 38.9%→43.4%（复核轮 61.7%→41.6%）、batching 33.4%→43.0% |
| 计时 | 一律程序内 `time::timed` 包工作段；编译、读入、数据生成都在区间外 |
| 读数级别 | **全部 `prelim-not-quiet`**：工作站当时什么样就什么样，没有等静窗，也没有作废 |

## 四格

| 格 | 状态 | 到了什么 | 口径 | 出处 |
|---|---|---|---|---|
| **① 求导**：`f(x)=sum(x*x)`，`f32[1024]`，`std::fvm` 与 `#jit` | **到了** | 前向与梯度的中位+范围（1 预热 + 10 计时 × 3 进程 = 30 样本/臂）；残差（f32 与 f64 两腿）；前向内存峰值 | 计时 `time::timed`。**对读臂是 `std::fvm` vs `jit::compile std::jit`**：`std::fvm` 单独跑 `#jit` 函数被拒（`RuntimeDiag::JitExecHasNoKernel`，后端没提供 `jit:exec` 的算子），不是我们选了别的臂，是它跑不了。`#jit` 只覆盖 `loss`/`fwd` 的调用，**梯度腿两臂是同一段库变换**，其差是噪声。内存峰值取整进程 `PeakWorkingSet64`（5 ms 轮询），因为本构建 `--time-phases` 的 `peak_rss_kb=0`、`alloc_shim=false`，该列不可读 | `lib-compare-autodiff.csv` + `.meta.json`；脚本 `gen_ad.ps1`/`run_deriv.ps1`，原始 stdout 与 time-phases 在 `raw\` |
| **② 批处理 vs 逐例**：N=1024，`y_i=sum(relu(x_i@w))`，`w:f32[8,8]` 模块级 | **到了** | 整批一次调用 vs 逐例 1024 次的中位+范围；加速比；**元素级一致性** | `time::timed`；计时循环把每例结果累加进标量（不物化数组：append 1024 次是数据结构代价，不是每例调用代价），另有一个**不计时**的循环物化 1024 个结果做元素级比较 | `lib-compare-batching.csv` + `.meta.json`；脚本 `gen_batch.ps1`/`run_batch.ps1` |
| **③ ONNX 对 Lang 基线** | **到了（只核对，未重跑）** | `max_abs_diff = 0.0`（逐位相同）四处一致 | 每行的数都带 `文件:行`；**"12 次一致"更正为 `compared=12`（一轮里 12 个比较），4 轮重复是 h2 那行**，报决策者时照此口径 | `lib-compare-onnx-check.csv` + `.meta.json`；源：`2026-12-01-h2-row-reading.cn.md:63-78`、`2026-11-30-w5-rq2-ablation-readings.cn.md:116/278/332`、`2026-12-01-n1-training-chain.cn.md:25-26,60` |
| **④ 量化 s/2 定点**（`D-1202-261`） | **到了** | 两种规模（8-16-2、64-128-32-10）的最大权重误差与网络输出最大误差（对原 f32 输出） | **公式经负责人裁定**：`round(w/s)*s`，`s=max|w|/127`，`|q-w| ≤ s/2`（本树 `test/cases/modules/rules/quant_int8.cml` 的容差写法）；bias 留 f32（只问权重）。"最大相对误差"给两个读法：逐元素最大值 **1.0**（权重小于半步舍到 0，构造性为 1，计数在 csv 列 `weights_rounded_to_zero`）与按张量 `max|w|` 归一 **3.94e-3 = 1/254**。实测 `max_abs_err/(s/2) ≤ 1`，与界吻合 | `lib-compare-quantization.csv` + `.meta.json`；脚本 `quant.py` |

## 未测项（都写了原因，没有留空）

| 项 | 状态 | 原因 |
|---|---|---|
| **`pmap` 臂**（批处理一侧的并行 map） | **未测** | 本树没有 `pmap`：`git grep pmap` 零命中，`para` 模块只导出 `unordered_foreach`/`unordered_reduce`。批处理臂是"整批一次调用"（one-call 形状）。臆造一个 `pmap` 名字去测不是读数 |
| **归档模型上的量化** | **未测** | 树里没有已训模型（`git ls-files` 无 `*.onnx/*.ckpt/*.npz`）。量化那一格的两个网络是脚本自训的（固定种子 20261203、numpy 2.4.3、合成两团数据、softmax CE、1200 步全批量 SGD）：是"训练过的权重"而不是随机数，但**不是归档模型的权重**。若论文指定某个 checkpoint，给路径即可重出 |
| **前向腿的"精确值"** | **不可给** | 前向只有 3.7/5.1 µs、范围 2.9–18 µs，量级太大本身就说明它贴着计时器与噪声地板。`meta` 已写"中位别当精确值"；论文只引梯度与批处理那两个大数（负责人的判断） |
| **单格内存（只前向腿）** | **不可给** | 本构建的 `--time-phases` 没有 RSS（`peak_rss_kb=0`、`alloc_shim=false`），已给的口径是整进程峰值工作集（含 parse/compile/run），不是前向腿独占。要单腿峰值需要分配器 shim，那是另一次改动 |

## 出处与复现

- 程序：`ad_fvm.cml`、`ad_jit.cml`、`batch.cml`（由 `gen_ad.ps1`、`gen_batch.ps1` 生成，输入字面量由固定种子产生）；`quant.py`（numpy）。
- 驱动：`run_deriv.ps1`、`run_batch.ps1`（3 轮进程、解析被测行、轮询峰值工作集）；元数据：`make_metas.ps1`、`make_metas2.ps1`。
- 复现一条命令的样子（autodiff，`#jit` 臂）：`camel --time-phases=<raw>\deriv-jit-runN.time-phases.txt D:\Temp\cc-eval\lib-compare\ad_jit.cml jit::compile std::jit`。
- 原始输出（每轮 stdout / stderr / time-phases）全在 `raw\` 下，csv 的每一行都能对回某一轮的某一次 `time::timed`。