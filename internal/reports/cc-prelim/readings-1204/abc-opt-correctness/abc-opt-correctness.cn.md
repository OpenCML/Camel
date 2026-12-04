# A1 / B1 / C2 的 `+opt`：图有界、输出一致，`exec` 计时同一次做

`D-1204-70` 的核对，也是矩阵 `A1/B1/C2 +opt` 三格能不能填的前提。**结论：三格都"有界且输出一致"⇒ 可以按初步数填（标 `prelim`、`prelim-not-quiet` 与装）。** 有一处必须跟着一起报：**A1 的副本有界，但 `std::opt` 让这一格变慢，不是变快。**

- 装：`F_0800` 的 **Release** install（矩阵同装），`257a01ced6cd_archive/bare_integration_20261128_7829_gf555af72e1`，revision `f555af72e116656057da9d51fd55aca1002e489b`，`builtAt 2026-12-03T23:30:33.386Z`，`dirty=false`。**没有用 profile 装**（这里没有 GPU 项）。
- 机：宿主 `88zjwei`，Linux 6.8.0-138，32 核；**量时 `load1 = 31.15`（不是安静机）**。
- 量法：`camel <prog> [std::opt] [std::stats] std::fvm --arg … [--time-phases=<json>]`。
  `exec` 取 `--time-phases` 里**调度段自己那一行**（`pass[std::fvm]`，depth=0）——即**程序体内的执行**，不是进程墙钟；每格 **5 rep**，报中位与 min–max。图数/节点数取 `std::stats` 当场打印的 `GRAPH_STATS` 原文。

## 一、正确性

| 格 | 变体 | 图数 | 节点数 | 边 | 算子 | 直接调用 | 特化副本 | stdout 字节 | 与参考一致 |
|---|---|---|---|---|---|---|---|---|---|
| A1 `a1_fib.cml` | plain | 3 | 18 | 18 | 5 | 3 | 0 | 8 | 是（3524578） |
| A1 | **+opt** | **9** | **423** | 525 | 196 | 201 | **7** | 8 | 是（3524578） |
| B1 `b1_mandelbrot.cml` | plain | 4 | 137 | 146 | 49 | 2 | 0 | 4 | 是（137） |
| B1 | **+opt** | **1** | **106** | 136 | 46 | 0 | 0 | 4 | 是（137） |
| C2 `c2_mandelbrot_rows.cml` | plain | 7 | 158 | 168 | 57 | 4 | 0 | 3 | 是（31） |
| C2 | **+opt** | **2** | **103** | 133 | 46 | 0 | 0 | 3 | 是（31） |

（A1 的上表用 `check n=20`；`bench n=33` 的 `GRAPH_STATS` **逐字相同**，见下节。）

**输出逐行 diff：plain 对 +opt，六对全部 `cmp` 相同**（零行差异，因此没有可贴的 diff 输出；sha256 每对完全相同）：

```
a1 check  a82da06df2e8b6f6db88f38375189ce0a5ad63030970f671fc82f5dbfd6f30da  (5 B, "6765")
a1 bench  9070ada597fc65ad43146cb36606cd34df31c734a65a7aa34448a16a137a136d  (8 B, "3524578")
b1 check  6482ae52f10140265c025d05fb3d563c175206738a67f9c844abeea5917de660  (4 B, "191")
b1 bench  e3b9c2844b5a5c2677b3a2279db2ec8487491dd9a23d6b22fac153391b3bb63c  (4 B, "137")
c2 check  6482ae52f10140265c025d05fb3d563c175206738a67f9c844abeea5917de660  (4 B, "191")
c2 bench  32c2643e0dc65524c9f1f6f9f00937322fd68d59986bc381d9ff2285d23e353d  (3 B, "31")
```

六对也都与 `benchmarks/rq1/matrix/expected/<id>-<size>.txt` 逐字相同（`cmp` + 上面的 sha256）。

## 二、自递归的副本是否有界（A1）

问的是：`std::opt` 会不会给递归函数按调用点复制，使副本随规模增长。**不会：是一个固定的 7 个特化副本，两个规模逐字相同。**

| 规模 | 图数 | 节点数 | `specializations` | 图名 | `std::opt` 自身耗时（同一次运行） |
|---|---|---|---|---|---|
| `n=20`（check） | 9 | 423 | **7** | `__root__`, `fib`, `fib$spec129/131/135/143/159/191/255` | 275.5 ms（中位） |
| `n=33`（bench） | 9 | 423 | **7** | 同上，逐字相同 | 282.7 ms（中位） |

`n` 是运行时 `--arg`，两个规模编译的是同一张图；7 个副本是优化器为这段递归选定的**有界集合**（不是每个调用点一个、也不是每个规模一个）。旁证：`std::opt` 自己的耗时在两个规模上同带（275.5 / 282.7 ms），**优化时间也不随 n 增长**。

## 三、计时（`exec`，5 rep，中位与 min–max）

| 格 | 规模 | plain 中位（min–max） | +opt 中位（min–max） | +opt / plain | `std::opt` 自身耗时 |
|---|---|---|---|---|---|
| A1 | `n=20` | 1.66（1.61–1.70）ms | 2.52（2.49–2.84）ms | 1.52× | 275.5 ms |
| A1 | `n=33` | **839.83**（773.78–944.31）ms | **964.82**（902.56–1006.67）ms | **1.149×（变慢）** | 282.7 ms |
| B1 | `size=500` | 1517.26（1467.07–1554.74）ms | 1412.42（1341.66–1454.12）ms | 0.931× | 91.1 ms |
| B1 | `size=400` | **891.31**（858.89–959.58）ms | **847.12**（840.10–867.71）ms | **0.950×** | 91.0 ms |
| C2 | `size=500` | 1407.06（1357.73–1409.59）ms | 1393.60（1365.34–1419.17）ms | 0.990× | 88.1 ms |
| C2 | `size=340` | **660.91**（638.24–692.51）ms | **621.99**（619.63–709.16）ms | **0.941×** | 86.4 ms |

**A1 那一行要照实读**：副本有界不等于有利——18 → 423 个节点、3 → 201 个直接调用，`exec` 由 839.83 ms 升到 964.82 ms（+14.9 %）。B1 −5.0 %、C2 −5.9 %。

## 四、这份读数能怎么用、不能怎么用

- **能**：同一格内 plain 与 +opt 的对照（同一台机、同一个装、相隔几分钟）；"有界且一致"这个判据；三格 `+opt` **可以按初步数填表**，行里标 `prelim` / `prelim-not-quiet` / 装 `_gf555af72e1`。
- **不能**：跨机比较；当论文计时（`load1=31.15`，宿主在同时跑别的活）；把 rep 的离散（见 min–max）之内的差当结论。A1 的 min–max 跨 170 ms（plain）/104 ms（+opt），方向（变慢）在 5 rep 里全部同向，结论成立。
- **不覆盖**：矩阵 `matrix-check.csv` 里那三格原有行（check 规模、只有 status）是另一次读数，本页不覆盖它，也不改它。

## 五、复现

```bash
INST=/home/zjwei/camel-work/f0800/out/install-Release-f555a
MX=/home/zjwei/camel-work/f0800/benchmarks/rq1/matrix
export CAMEL_HOME=$INST
$INST/bin/camel $MX/a1_fib.cml std::stats std::fvm --arg n=20                 # plain 图数
$INST/bin/camel $MX/a1_fib.cml std::opt std::stats std::fvm --arg n=20        # +opt 图数
$INST/bin/camel $MX/a1_fib.cml std::opt std::fvm --arg n=33 \
    --time-phases=/tmp/p.json                                                 # exec = pass[std::fvm] 行
```

原始产物留在宿主 `/tmp/abc-opt-correctness/`（每格的 `.out`、`.stats`、每 rep 的 `.json`）与 `/tmp/abc-opt-run.log`；脚本 `D:\Temp\cc-eval\abc-opt\abc-opt.sh`。CSV 与 meta 见本目录同名文件。