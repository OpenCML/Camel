# 设备证据：`four_stage.cml` 的 C2 变体在工作站 profile 装上确实跑了设备核

**一句话**：同一个程序（`four_stage.cml` 的 C2 变体，`#gpu` 只在 `logits` 上）在工作站 profile 装上，
`train` 段报 `device cuda:0`、**3809 个 kernel**、**5 次设备编译**、**2215 次传输**；`eval` 段报 8 个 kernel、
1 次编译、12 次传输。这些是**计数**，不是时间；它们回答的是"设备上到底跑没跑"，不是"跑多快"。

数在 `device-evidence.csv`，装、程序、命令在 `device-evidence.meta.json`。

## 1. 装与程序（逐字）

| 项 | 值 |
|---|---|
| 装 | `D:\Projects\Camel-wt\fc-fetch\out\profile-f555a` |
| 配置 | `RelWithDebInfo`（profile 装：`camel::profile::kProfile` 为真，报告才打） |
| `_g` | `ddfbb9900d5e_promotion/130_776_gf555af72e1` |
| revision | `f555af72e116656057da9d51fd55aca1002e489b` |
| `dirty` | `false`（`dirtyCount 0`） |
| `bin/camel.exe` sha256 | `004913A23676467BF449EE932F078DC609A40AD26A2D16D77EE1DA5AD3C0E6D3` |
| `libs/libcamel.dll` sha256 | `61AEBE859BC768E9D7FA1528FBC103B8CD489EBB694E6F6B29545CBE8457C981`（23307776 B） |
| GPU | `device_count 1`、`driver_version 13040`、`nvrtc_version "12.6"`、`status "available"` |
| 程序 | `four_stage_gpu.cml`，sha256 `6cc979b0f8770a760aba86ddc2c4fd68378521b759432b6da6538c124cc84565` |
| 程序写法 | 仓库 `benchmarks/rq2/four_stage.cml` + 一行 `#gpu`（紧贴 `logits` 上方）；`import { with_grad } from autodiff`、`step` 里 `with_grad(cross_entropy)<m>(x, y)`；**不是** `v2` 那形 |
| 数据 | `x_std.npy` 16512 B，sha256 `daf119a25265d48f52b3dfc244d155e2a122c7c9dc21f5a4b4e4c66ecd1ef920a`（`scalar` 段产物，`train`/`eval` 都读它） |
| 环境 | `CAMEL_HOME=<装>`、`CAMEL_RQ2_DATA=…\benchmarks\artifacts\rq2`、`CAMEL_RQ2_OUT=D:\Temp\fig8-c2`、`CAMEL_RQ2_STAGE=<段名>` |
| 命令 | `camel.exe --devices 0 <four_stage_gpu.cml> std::macro jit::compile tiles::compile std::profile std::fvm` |

## 2. 表：四段各自看到的设备

| 段 | `device` | `kernels` | `device compiles` | `transfers` | `pass std::fvm` |
|---|---|---|---|---|---|
| `read` | `cpu` | 0 | —（设备没被进入） | 0（`host->device 0 B`、`device->host 0 B`） | 未取（本页不记时间） |
| `scalar` | `cpu` | 0 | — | 0 | — |
| `train` | **`cuda:0`** | **3809** | **5（250.14 ms）** | **2215（`host->device 4.46 MiB`、`device->host 1.30 MiB`）** | `716.30 ms` |
| `eval` | **`cuda:0`** | **8** | **1（69.68 ms）** | **12（`host->device 37.3 KiB`、`device->host 8.0 KiB`）** | `300.20 ms` |

`train` 段的原文块：
```
  device               cuda:0
  device kernels       3809
  transfers            2215 in all: host->device 4.46 MiB, device->host 1.30 MiB
  device compiles      5 (250.14 ms)
```
`eval` 段：
```
  device               cuda:0
  device kernels       8
  transfers            12 in all: host->device 37.3 KiB, device->host 8.0 KiB
  device compiles      1 (69.68 ms)
```
`read` 段：
```
  device               cpu
  device kernels       0
  transfers            0 in all: host->device 0 B, device->host 0 B
```

**`read`/`scalar` 报 `cpu` 是对的，不是异常**：这两段根本不调用 `logits`，`#gpu` 圈住的那个体在它们里
没有执行到，所以连一次设备进入都没有（`kernels 0`、`transfers 0`）。设备证据只在 `train`/`eval` 两段成立，
而这两段正是"前向 + 反向"与"前向"的地方。

## 3. 关于 `compiles` 的两个数（250.14 ms 与 302.13 ms）

同一套装、同一程序、同一条命令，`train` 段两次跑各得到：

| 跑 | `kernels` | `transfers` | `device compiles` | 出处 |
|---|---|---|---|---|
| 2026-12-04 10:5x（本页表格那次） | 3809 | 2215 | **5（250.14 ms）** | `po-prof-C2-train.out` |
| 2026-12-04 10:2x（更早一次单独跑） | 3809 | 2215 | **5（302.13 ms）** | `c2-profile.out` |

**计数三次都对（5 次编译、3809 个 kernel、2215 次传输），毫秒数不同**：编译毫秒是 NVRTC 现编的墙钟，
随机器负荷变（那两次机器上还有别的车道在跑）。所以本页的 `device compiles` 只能按"**次数**"作证据，
毫秒只作附注，**不能当成性能读数**，也不能拿 250 与 302 相比。

## 4. 借这页说清一个会被误读的字段：`TILES_PLACEMENT` 的 `"gpu":0`

`TILES_PLACEMENT` 的 JSON 里 `logits` 那一行是
`{"body":"gpu-required","body_fact":"gpu","gpu":0,"gpu_required":15,"host":0,"nodes":15,…}`。
有人会问"`gpu` 是 0，是不是没落设备"。**不是。** `src/stdlib/tiles/src/placement.cpp` 把节点分三类
（`Counts`，`:99-116`），分类函数是 `:63-66`：

```cpp
Placement classify(attr::AttrValueId value, bool bodyGpu) {
    if (value == attr::symbol("gpu")) {
        return bodyGpu ? Placement::GpuRequired : Placement::Gpu;
    }
    return Placement::Host;
}
```

即：**落在函数体（region 0）里的 `gpu` 事实记 `GpuRequired`，只有落进内层 region（block/arm/loop）的才记 `Gpu`**。
`#gpu` 写在 `logits` 的**函数体**上，所以打印必然是 `"body":"gpu-required"`、`"gpu":0`、`"gpu_required":N`
（`entry["gpu"]` / `entry["gpu_required"]` 在 `placement.cpp:121-122` 写入）。这是函数体级 `#gpu` 的应有形状。

**"设备真的跑了"要另找证据，本页给三条：**
1. profile 报告自己打 `device cuda:0`、`device kernels 3809`、`device compiles 5`、`transfers 2215`；
2. `TILES_RESIDENCY` 里 `logits` 是 `blocks:{"device":13,"host":0}`、`body:"device"`，且**跨界调用点**
   写的是"被调方在设备"——`{"callee":"logits","callee_at":"device","caller":"host","transfers":1}`，
   反向同理 `{"callee":"logits.fwd","callee_at":"device","caller":"host","transfers":1}`；
3. 同一程序、同一条遍序列换成 `--devices cpu` 跑，报告就是 `device cpu` / `kernels 0` / `transfers 0`——
   两相对照，计数只可能来自设备执行。

## 5. 口径

- **本页没有性能读数**：`kernels` / `compiles` / `transfers` 是计数，取它们不需要安静机器。表里
  `pass std::fvm` 两格是随手记下的同一次运行的遍跨度，**不参与任何比较**，也不引用为性能数。
- 每段各跑一次（没有重复），profile 装、`--devices 0`、`CAMEL_RQ2_STAGE` 四段各一跑。
- 跑这几跑时工作站上还有别的车道的构建在收尾（`load` 一度到 100）；**本页的计数不受影响**，故不标
  `prelim-not-quiet`；但同一时刻的毫秒数不可引用。
- profile 装的 stderr 恒打一行 `[camel] live-version-holders: …`（`C-1204-97` 登记的现象），不是错误；
  四跑 `exit` 都是 0。
- 原始输出：`D:\Temp\fig8-c2\po-prof-{C0,C2}-<段>.out|.err`、`D:\Temp\rq3-c2\c2-profile.out|.err`；
  原始日志不进仓库。