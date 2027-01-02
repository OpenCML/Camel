# C6 — 变分自编码器（VAE）

一个最小的 VAE：二维点 → 16 维隐藏 → 均值/对数方差两个头 → 重参数化采样 → 解码回二维。
损失是重建误差加闭式 KL。它专门展示两件事：

1. **重参数化**：`z = mu + exp(0.5 * logvar) * eps`，采样写成对 `eps` 的普通张量运算，梯度
   可以正常穿过；
2. **两个头共享编码器**：`mu` 与 `logvar` 是同一隐藏层的两个线性输出，参数树里是四个张量，
   梯度树自然同型。

模型只有 198 个参数，数据是二维合成点；这是为了让整个“编码—采样—解码—KL”在几秒内跑完，
并且能和 PyTorch 逐项对照。

## 目录

```
showcase/c6-vae/
├── train.cml                 Camel 程序
├── baseline/train_torch.py   PyTorch 对照
├── baseline/keyed_normal.py  PyTorch 侧训练用的键式抽样
├── make_data.py              四团高斯点与初始化权重
├── compare.py                跑两边、比数值、量时间/内存、写 RESULTS.md
├── RESULTS.md                standard 配置的实测结果（脚本生成）
├── README.cn.md
└── README.md
```

## 数据与随机数

`make_data.py` 用固定种子生成四团二维高斯点（中心 `(-2,-1)`、`(1.5,2)`、`(-1.5,2)`、
`(2,-2)`），1024 行训练、256 行验证，以及初始化权重。

**eps 从哪里来**：两边都用 `random` 的键式生成器从种子抽。`train.cml#main` 在循环前把整轮
抽成 `normal::<f32><shape: [steps * batch, 2]>(fold_in(key(seed), 1))`，一步用范围下标
`eps_all[step * batch..step * batch + batch]` 取自己的行。块里第 `i` 个元素是
`fold_in(fold_in(key(seed), 1), i)` 的标量 `normal`：Philox4x32-10 加 Box–Muller，是种子与
位置的纯函数，所以每个后端抽到的数相同，分片也不改变它们。`--arg seed`（默认 7）是噪声
种子，`compare.py` 把同一配置种子交给两边。PyTorch 对照用 `baseline/keyed_normal.py` 里
同一套整数核逐位复现这些抽样（`normal_array`），因此 `make_data.py` 之后两边训练用的是
同一组 eps，不再需要预生成文件。

## 运行

```powershell
python showcase/c6-vae/make_data.py --out showcase/c6-vae/artifacts/small
$env:CAMEL_HOME = "out\latest"
$env:PATH = "$env:CAMEL_HOME\bin;$env:PATH"
camel showcase/c6-vae/train.cml --arg data=showcase/c6-vae/artifacts/small `
    --arg steps=200 --arg batch=32 --arg lr=0.005 --arg log_every=20 --arg threads=1 `
    --arg seed=7 std::macro std::nvm
python showcase/c6-vae/compare.py --profile small
python showcase/c6-vae/compare.py --profile standard   # 写 RESULTS.md
```

## 结果（standard，1000 步，单线程）

| 指标 | Camel | PyTorch | 差 |
|---|---|---|---|
| 初始验证损失 | 9.999570847 | 9.999571085 | 2.4e-08 |
| 首个记录步训练损失（第 0 步） | 11.179568052 | 11.179568291 | 2.1e-08 |
| 记录步最坏损失（第 700 步） | 2.830340147 | 2.830340862 | 2.5e-07 |
| 最终验证损失 | 1.919612288 | 1.919611752 | 2.8e-07 |
| 最终重建 MSE | 0.195143819 | 0.195143759 | 3.1e-07 |
| 最终 KL | 1.724468470 | 1.724467993 | 2.8e-07 |

训练时间 0.433 s vs 1.827 s，峰值内存 95.8 MiB vs 656.3 MiB，编译 1.147 s。完整表格在
`RESULTS.md`。

**性能说明**：这个模型只有 198 个参数，PyTorch 的每步时间主要是 Python/autograd/优化器
开销，Camel 的循环在 C++ 里解释；0.237 的比值说明小模型上框架开销占主导，**不是**“Camel
的矩阵内核快 4 倍”。C2 的 MLP（784→128→10）才是计算量占主导的对照，那里 Camel 慢
17–21%。峰值内存同理：656.3 MiB 主要是 PyTorch 运行时本身。

## 容差

- 初始损失 1e-05 相对（只差在矩阵乘与偏置加的顺序）；
- 第一个训练步的损失 1e-05 相对。两边从同一组权重出发、抽同一组 eps，所以这一步也只差
  同样的运算顺序；任何一边的噪声抽样不同，这一行就会大出几个量级——这笔抽样一致因此是
  对照的一部分，而不是假定；
- 每个记录步、最终损失、重建 MSE 都是 1e-02 相对。实测差都在 1e-6 以下，因为模型小、
  Adam 的偏差修正两边一致；
- 不是逐位相等：设计原则 8 只对同一后端的同一算法承诺逐位相等。

`compare.py` 任一界限越界即非零退出。

## 并排看

| 事情 | Camel | PyTorch |
|---|---|---|
| 编码器 | `relu(x @ ew1 + eb1)` 再乘两个头 | 两个 `nn.Linear`＋一个隐藏层 |
| 采样 | `mu + exp(0.5 * logvar) * eps` | 同式 |
| eps | `normal::<f32><shape: [steps * batch, 2]>(fold_in(key(seed), 1))` | `baseline/keyed_normal.py` 抽同一组数 |
| KL | `-0.5 * mean(sum(1 + logvar - mu² - exp(logvar), 1))` | 同式 |
| 更新 | `adam(m, gradient, opt, lr)`，优化器状态在循环里 | `optimizer.step()` |
| 循环 | `loop m, opt, step ... do sync { ... }` | `for step in range(...)` |

### 求导的写法

设计原则 12.1：`with <m: Vae>` 是最终形态，
`with_grad(loss)<m>(x, eps)` 对第一个 `with` 参数求导，返回与 `m` 同型的梯度；其余
参数是数据。本示例把 `with_grad(loss)` 绑定在循环外。

## 遇到的问题

- **键式随机数**：已闭合。`random` 有 `key(seed)`、`fold_in` 和纯函数 `normal`，两边都能从
  种子推出 eps，`make_data.py` 里的预生成 eps 文件已删掉。PyTorch 对照带着同一套整数核
  （`baseline/keyed_normal.py`），第一步损失那一行检查两边的抽样一致。
- **检查点**：这个缺口已闭合。`save_tree` 现在能整体替换目录（C2 在用）；C6 不需要检查点，
  所以不写。
- 采样用 `exp(0.5 * logvar)` 而不是单独的 `std` 头，少一个张量；这是写法选择，不影响语义。

## 测试

`test/plans/feat/showcase_c6.plan.toml`（`tier = "fast"`）在四个后端上跑
`compare.py --profile tiny --camel-only --backend <pass>`：64 行合成训练数据、32 行验证、
两步 Adam、batch 16、单线程。它钉住配置、初始验证损失、两个记录步的损失、损失的下降、
训练后的读数与参数个数，所以每个后端都能看到键式抽样与一步训练，单例远低于 1 秒。

`test/plans/perf/showcase_c6.plan.toml`（`tier = "milestone"`）跑 `--profile small`：1024 行、
200 步、batch 32，与 PyTorch 对照比数值；数值越界即失败。它的 `standard` 条目跑 1000 步的
`standard` 配置，也就是 `RESULTS.md` 记录的那一档；数值越界同样失败。

## 不提交的东西

`artifacts/`、`*.npy`、`__pycache__/` 被 `.gitignore` 排除；`RESULTS.md` 提交。
