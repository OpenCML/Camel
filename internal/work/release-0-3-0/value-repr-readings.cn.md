> 本页并入旧页 `2026-12-10-value-repr-allocation.cn.md`（旧名保留，供检索）。

**原文页与行数**：`work/release-0-3-0/value-repr-readings.cn.md`（60 行，其中正文 59 行） + `reports/2026-12-10-value-repr-allocation.cn.md`（71 行，其中正文 70 行） = 131 行；本页 140 行 = 各旧页正文照搬 129 行 + 结构 11 行（页头、标题、行数对照、每节的节标题与导语、空行）。

# 值表示统一：读数页


量具是 `benchmarks/value-repr/readings.mjs`，一条命令读整组程序（规格第 5 节的程序集）并打一页表：

```powershell
node benchmarks/value-repr/readings.mjs --bin out/latest/bin/camel --repeat 9 --twice
```

它读墙钟（每程序中位）与峰值常驻内存（`/usr/bin/time -f %M`），并把每一次运行散布、以及同一构建读两遍的中位差一并打出来。

## 判据：分配次数与字节数（唯一判据）

这一节写的是"为什么这个数够用、另两个为什么不在判据里"，后来人照它复算，不必再猜门槛是从哪来的。

**分配次数与字节数 —— 唯一判据，构建机上量。**
值的分配、复制、释放就是这一系列改动本身：V 系列的每一张卡都在改"一件事分配几次、复制几次、什么时候释放"。所以判据与改动面同轴——**分配次数涨了，就是这次改动真的多做了活**。分配计数是运行时自己数的（`gen.cpp` 的小对象分配计数、`growable.h` 的每空间分配计数，经 `[camel] spaces:` 行与 profile 的 JSON 读出），**确定、与机器无关、同一份输入两次跑必然相同**，所以它能在构建机上取，且任何人都能复算。

报法（纪律）：**报绝对数，不只报倍数**；**同一程序集、同一构建、同一配置下逐条比**，逐条列 `程序 | 后端 | 分配次数 基线→本卡 | 字节 基线→本卡`。倍数与几何平均只是表尾的合计，不能替代逐条。

**墙钟：未量。** 这一格**不是参考读数、不进判据、不带负载标注**。缺的原因：**构建机不跑计时读数（负责人的硬规矩），工作站没有这条线的 Windows 构建、且不许在工作站构建** ⇒ 墙钟等某个里程碑在**工作站有了正式安装**（晋级产物装到工作站那种）**再一次性补对照**。

**指令数：读不到。** 构建机上 `perf_event_paranoid` 拒绝非特权 CPU 事件；脚本打 `not read` 与原因，不写成 0。这是宿主策略，不归我们改，也不给它另编门槛。

## 怎么取

- 程序集照规格第 5 节：逻辑 `fib_recursive`、`queens`、`permute`、`collatz`；小对象 `alloc_small`、`build_tree`、`map_chain`、`binary_trees`；数组与原地 `dependency_chain`、`mlp_step`、`transformer_step`、`nbody`、`merge_sort_pure`；并行 `monte_carlo_pi`、`map_heavy`；JIT `jit_const`。各在适用的 `nvm`、`fvm`、`jit`、`prl` 后端上跑。
- 配置：Release、Debug、profile 各一份，**三份都取分配计数**（计数是运行时自己数的，三份应逐条相同；不同就是有一档的代码路径不一样，这本身是读数）。
- 命令：`node benchmarks/value-repr/readings.mjs --alloc --twice`（不写 `--bin` 时读 `CAMEL_HOME/bin/camel`；`--alloc` 只读分配、不读墙钟）。
- 同一提交读两遍（`--twice`）：分配计数两遍**必须逐字相同**，不同就是计数本身没读对，量具直接报错退出。

## 今天的读数状况

| 读数 | 状态 | 为什么 |
|---|---|---|
| 墙钟 | 未量 | 构建机不跑计时读数；工作站没有这条线的构建 ⇒ 等装机里程碑补（见上） |
| 峰值常驻内存 | 能读，但不进判据 | `/usr/bin/time` 的 `%M`，只作描述 |
| 分配次数（每空间） | 能读 | `[camel] spaces:` 行的 `*_allocs=`、`growable.h` 的每空间计数 |
| 分配字节总数 | 部分能读 | 各空间在用/高水位字节有；"一共分配过多少字节"要 V2 的对象层计数 |
| 值的移动次数 | 读不到 | 这一版构建里没有计数器；`--gc-check moves` 已随移动本身删去 |
| 指令数 | 读不到 | 构建机 `perf_event_paranoid` 拒绝非特权 CPU 事件 |

三栏写 `not read` 是有意的：一个 0 会被读成"什么都没发生"，而这里的真相是"还没有人在数"。

## V0 基线：范围与状态

- **不再有两份基线**（`--gc kind=generational` 与 `mark-sweep` 各一份）：V1 删掉了年轻代与 `--gc kind=`，只剩一个不移动的标记清除空间。基线是**这一个堆的一份**。
- 基线必须**读在一个指定的提交上**：读数属于那个构建，不引别的车道的构建。
- **状态：未取得**。缺的是**三配置（Release/Debug/profile）的分配计数**与**工作站墙钟（待装机）**这两项——不是安静窗口。

## 冒烟读数（不是基线）

只用来证明量具能跑，不是基线：构建机上用的是别的车道已有的构建，每个程序 3 次，主机同时在跑别的车道。

| 程序 | 类别 | 后端 | 墙钟中位 s | 散布 | 峰值 MB |
|---|---|---|---|---|---|
| fib_recursive | logic | fvm | 0.212 | 11.1% | 27.8 |
| queens | logic | fvm | 0.125 | 57.7% | 35.0 |
| nbody | arrays | fvm | 1.332 | 35.8% | 93.8 |

主机负载高、次数少，散布几十个百分点；它的用处只有"量具能跑、列能出"，任何判据都不拿它当基线。

## 值表示的分配计数（V1 前后并排） —— 旧页 `reports/2026-12-10-value-repr-allocation.cn.md`（71 行，下文原文照搬）
同一量具的另一张表：V1 前后的分配计数并排，判断堆换区域有没有改变分配行为。


这份读数的用途只有一个：判断 V1（把值堆换成区域）有没有**改变分配行为**。判据是三样数——分配调用次数、数据块数、数据块字节数——**它们是运行时自己数的，不是量出来的时间**：同一次构建、同一个程序，在任何机器上数出来都一样，所以能当判据；墙钟不能。

## 读法（这一段本身就是结论的一半）

```
camel prog.cml 'std::profile json="/tmp/a.json"' std::fvm
```

`std::profile` **要写在程序之前**、目标指向调度 pass。旧的写法是写在调度之后（`camel prog.cml std::fvm std::profile …`）：调度 pass 把程序跑完、交回一张空图，写在它后面的 `std::profile` **不会运行** —— 管线当场报

```
warning[RuntimeDiag::PassesNeverRun]: Pass 'std::fvm' answered with an empty graph,
  so 'std::profile json="…"' written after it will not run.
```

**并且不写 json**。退出码仍是 0，stdout 是程序自己的输出：把"没有文件"当成"没有分配"，就会得到一张全零的表。

**一个 0（或者一份不存在的 json）和"真的没分配"分不开。** 这正是今晚反复出现的那件事：**"读数是 0"与"没读到"需要一个自己的名字**，否则报表里就是一个假的好消息 —— 而且这一次**工具其实说了**（它报了 `PassesNeverRun`，还给了怎么办的 help），**只是没人听**。

新跑法把 `std::profile` 写在程序之前、目标就是调度 pass，profile 看见完整的图，`.allocations` 才有 `calls/blocks/bytes`（同一个 `nbody`：旧跑法**没有文件**，新跑法 `3615268 / 140000 / 24000000`）。

读数程序在 `benchmarks/value-repr/readings.mjs`。`--twice` 不是取两次平均：两次的 `{calls, blocks, bytes}` **逐条相等**才打出 "the two passes agree"，任一条不等就报错退出。

## 两张表（同一程序集、同一台工作站、同一个跑法、各两遍）

| 程序（类别 = 它为什么在这张表上） | V1 之前 `54b0835336` | 当前 `06a0731d5e` |
|---|---|---|
| fib_recursive（logic） | 2 / 0 / 0 | 2 / 0 / 0 |
| queens（logic） | 49786 / 0 / 0 | 49786 / 0 / 0 |
| permute（logic） | 2596355 / 0 / 0 | 2596355 / 0 / 0 |
| collatz（logic） | 1000006 / 0 / 0 | 1000006 / 0 / 0 |
| alloc_small（small-objects） | 7000002 / 0 / 0 | 7000002 / 0 / 0 |
| build_tree（small-objects） | 1023921 / 0 / 0 | 1023921 / 0 / 0 |
| map_chain（small-objects） | 2073602 / 300 / 9600000 | 2073602 / 300 / 9600000 |
| jit_const（jit-const） | 0 / 0 / 0 | 0 / 0 / 0 |
| binary_trees（small-objects） | 1572878 / 0 / 0 | 1572878 / 0 / 0 |
| dependency_chain（arrays） | 4013 / 2004 / 32833536 | 4013 / 2004 / 32833536 |
| transformer_step（arrays） | 10737 / 758 / 388096 | 10737 / 758 / 388096 |
| nbody（arrays） | 4655268 / 370000 / 45000000 | 3615268 / 140000 / 24000000 |
| merge_sort_pure（arrays，n=50000） | 979260 / 116963 / 10021636032 | 879276 / 66978 / 22484552 |
| monte_carlo_pi（parallel） | 10 / 1 / 400 | 10 / 1 / 400 |
| map_heavy（parallel） | 5 / 1 / 512 | 5 / 1 / 512 |

（`mlp_step` 在两棵树上都在 `test/cases/perf/mlp_step.cml:57:24` 报 `NoMatchingFunction`，读不到 —— 既有问题，不是 V1 引起的。）
（`merge_sort_pure` 的 perf plan 默认 `n=8000000`；在有移动堆的树上前两档都在 30 分钟上限被掐，所以这一行按 `n=50000` 读，两棵树同尺寸。）

## 怎么读这两张表

16 个程序里 **14 个逐字相同**。标量类程序一个数据块都不分配（`blocks`/`bytes` 都是 0），数组类里 `dependency_chain`、`transformer_step` 与两个 parallel 程序完全一致。

改动只在两行，都是"数组不再先铺一层值堆再搬进块里"的结果：

- `nbody`：调用 −1,040,000 / 块 −230,000 / 字节 −21,000,000
- `merge_sort_pure`：调用 −99,984 / 块 −49,985 / **字节 10,021,636,032 → 22,484,552** —— V1 之前那棵树读到的是"每次合并都复制整段"的旧数组行为

## 未量（如实标，不掺）

- **Release / Debug 两个配置**：未量（本轮时间全在批枝的闸上；profile 两个 sha 各两遍齐全）
- **墙钟 / 指令数**：未量（工作站无此构建；`perf_event_paranoid` 挡住指令数）
- **其余三后端**：未量（本轮只读 fvm；`--backends` 已支持，扩表是同一个脚本再跑一遍）

## 静态读数（当前树 `cbf3588f1d`）

```
check-layer-includes   50 upward includes / 33 files；7348 project includes；58 unresolved；1566 files
check-edge-kind-layer  49 calls / 7 files
check-layer-symbols    863 objects / 14177 uses / 0 findings
code-size              core 309.0k lines
```

