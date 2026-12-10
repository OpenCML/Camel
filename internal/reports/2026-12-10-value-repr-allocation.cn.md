# 值表示的分配计数（V1 前后并排）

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