# rewrite-eqsat：`time_greedy` / `time_eqsat` / `time_saturation` 的口径

这一页说明运行时代价表里 rewrite（greedy vs eqsat）三列各是什么、由谁量、量不到时怎么填。驱动是
`rewrite-eqsat.mjs`，被测程序是本目录的 `rewrite-timed.cml`，两者都在本目录。

## 三个数各是什么

| 列 | 量的是什么 | 谁量的 |
|---|---|---|
| `time_greedy` | 贪心改写之后，程序**工作段**的时长：`time::timed` 框住"对改写后的 loss 做一次带梯度求值" | 程序内 `time::timed`；改写由 `std::opt` 在运行前做 |
| `time_eqsat` | eqsat 改写之后，同一个工作段的时长 | 同上一格，改写换成 `std::cxx::saturate` |
| `time_saturation`（论文里的 `saturation_s`） | **饱和阶段自己**的时长 | profile 构建的 `--time-phases` 阶段计时 |

两条规矩：

- **改写本身不在前两列里**。改写遍在 `main` 之前就跑完了，程序里的 `time::timed` 框不住它；所以
  `time_greedy`/`time_eqsat` 比较的是"改写后的程序跑这一段工作各要多久"，不是"改写各花了多久"。
  两者是同一个程序、同一个工作段，唯一不同的是运行前那条管线——这正是"两条线"该比的。
- **`time_saturation` 程序内框不住**，所以取 profile 构建的阶段计时；profile 构建的优化参数与
  Release 相同，阶段时长才是同一个量级下的时长。阶段文件里没有饱和那一行时，该格**留空**并在
  `note` 里写明（本目录的规矩：没有读数就是空，绝不补猜）。

## `eqsat` 指什么

`eqsat` ＝ 饱和（saturate）＋ 提取（extract）。`opt::saturate`（Camel 库）与 `std::cxx::saturate`
（C++ 遍）都是一次调用做完这两步，所以"`eqsat`"与表里"`saturate`"两行是**同一件事**；驱动里
`time_eqsat` 用 `std::cxx::saturate` 那条管线，`time_saturation` 也读同一遍的阶段计时，两者不混。

## 怎么跑

```bash
node benchmarks/cc/paper-data/rewrite-eqsat.mjs --camel <profile 构建的 camel> --out <csv>
node benchmarks/cc/paper-data/rewrite-eqsat.mjs --smoke      # 只验跑得动、字段出得来
```

输出三行 `REWRITE item,value,unit,status,load_pct,note`。窗口归调用者：每次运行前记 CPU%，不自己
开窗。计时不是脚本读的时钟——前两列是程序内 `time::timed` 的跨度，第三列是阶段计时，脚本只搬运。