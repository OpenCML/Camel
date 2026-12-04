# 启动行：三档对端的进程启动开销（12 格）

**一句话**：同一份钉点、同一副 harness，**Node 的进程启动 137–148 ms**、**CPython 51–58 ms**、
**手写 C++ 15–17 ms**；三档的**主体**都在毫秒级甚至亚毫秒（0.03–5 ms），**所以这一行量的几乎全是
"把进程拉起来"**，不是算法。

## 数（10 轮中位，启动 ms；区间是同 10 轮的最小–最大）

| 程序 | 列 | 启动中位 | 区间 | 主体中位 | 主体/启动 |
|---|---|---|---|---|---|
| a3 | cpp | 16.88 | 15.37–29.88 | 0.07 | 0.4 % |
| a3 | node | **147.69** | 127.33–168.29 | 4.92 | 3.3 % |
| a3 | python | 53.79 | 50.05–91.42 | 2.30 | 4.3 % |
| a4 | cpp | 16.60 | 15.23–18.49 | 0.06 | 0.4 % |
| a4 | node | **146.94** | 134.69–203.69 | 4.19 | 2.9 % |
| a4 | python | 58.27 | 47.19–169.63 | 4.06 | 7.0 % |
| b1 | cpp | 16.06 | 14.22–19.84 | 0.03 | 0.2 % |
| b1 | node | **137.05** | 122.69–151.94 | 4.43 | 3.2 % |
| b1 | python | 56.03 | 50.84–169.08 | 1.11 | 2.0 % |
| b4 | cpp | 15.43 | 14.21–17.53 | 0.05 | 0.3 % |
| b4 | node | **139.64** | 129.24–253.06 | 4.58 | 3.3 % |
| b4 | python | 50.64 | 47.18–98.52 | 2.20 | 4.3 % |

- **档间**：Node 对 C++ 约 **8.4–9.0 倍**；CPython 对 C++ 约 **3.2–3.6 倍**；CPython 对 Node 约 **0.36–0.40**。
- **格间**：同一列的四个程序几乎不动（Node 137–148、CPython 51–58、C++ 15–17）——**启动开销是档的属性，不是程序的属性**。
- **离散**：Python 与 Node 的上界都吃过一次冷启（`a4 python` 169.63、`b4 node` 253.06）；中位不受影响，区间照留。

## 怎么量的

```
node benchmarks/cc/paper-data/startup-peers.mjs \
     --refs D:\Temp\crosslang-refs\are-we-fast-yet --rounds 10 --window <标签>
```

- 每格跑的是**收藏自带的 harness**：`python benchmarks/Python/harness.py Queens 1 1`、
  `node benchmarks/JavaScript/harness.js Queens 1 1`、`benchmarks/C++/harness.exe Queens 1 1`
  （`1 1` 是收藏自己的内/外迭代数，**这一行不按 Camel 行的尺寸变**——启动开销与尺寸无关，
  按尺寸改反而会把主体算进来）。
- `startup_ms` 是驱动在自己进程里读到的"子进程从 spawn 到 harness 打印第一行"的墙；
  `body_ms` 是 harness 自己报的主体；`wall_ms` 是驱动侧墙（**含它付的启动成本**，只与同一趟内的列比）。
- **导出件**：harness 是**复制到临时目录后插两行**再跑的（插入的哪两行在 meta 的 `insertions` 里，
  原钉点文件不动）；被测对端文件从钉点原样读取。

## 装置

| 项 | 值 |
|---|---|
| 宿主 | 工作站（28 逻辑核 / 20 物理核） |
| 亲和 / 优先级 / 电源 | `0x0FFF5555` / `High` / 高性能 |
| 窗 | `load` 43 % → 58 %（起跑前后各记一次），窗标签见 meta |
| CPython | `G:\DevEnvs\Python\Python312\python.exe`，3.12.1 |
| Node | `G:\DevEnvs\NodeJS\node.exe`，v24.21.0 |
| C++ | `clang++` 22.1.0-rc3（`harness.cpp` 由它编出来） |
| 钉点（对端来源） | `D:\Temp\crosslang-refs\are-we-fast-yet`，`23a67e76d396e0e28e877dbe3cff766f61b1b523` |

**钉点的关键发现（写下来供别处引用）**：这一行能跑，**只因为这个钉点带着收藏自己的 harness**
（`benchmarks/Python/harness.py`、`benchmarks/JavaScript/harness.js`、`benchmarks/C++/src/harness.cpp`）。
另两份挂过的树——`D:\Temp\peers-scaled` 与 `D:\Temp\refs\awfy-23a67e76`——**都没有 harness**，
所以拿它们做 `--refs` 时 dry-run 把 12 格全判成 `not_measured (the checkout has no harness.py / harness.js)`。
**"钉点在手"不等于"这个读数能跑"，差的就是 harness 这一层。**

## 限制

- 12 格是"该行有对端"的格；其余 36 格是"清单没有配参考实现"（`not_measured` 理由逐格记在 CSV/meta），不是缺测。
- 一轮 10 次、单窗；启动开销对后台负载敏感，`load` 已记，**别跨窗平均**。
- 与 `RQ1-M1/M2/M3` 的**稳态**读数不是一回事：那三行量的是主体，这一行量的是**把进程拉起来**；两处不可相除。

## 复跑

```powershell
node benchmarks\cc\paper-data\startup-peers.mjs --refs D:\Temp\crosslang-refs\are-we-fast-yet --rounds 10 --out <目录>
```
