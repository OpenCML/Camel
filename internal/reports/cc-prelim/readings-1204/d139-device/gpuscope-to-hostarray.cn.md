# 从 `GpuScopeUnsupported` 到 `HostArrayAccess`：两笔提交把停点推到哪

**一句话**：同一条命令（`four_stage_gpu_v2.cml`、`std::macro tiles::compile std::fvm`、`--devices 0`、
`train` 段）在**旧装**上停在"反向图还是主机码、转置族转不动 `tiles:exec_block`"；在**新装**上不再停在那里
——反向图本身进设备（51 块），然后停在"主机算子 `nn:softmax_cross_entropy_labels_grad` 要读设备数组"。
**这两笔解掉的是 `GpuScopeUnsupported`，不是 `HostArrayAccess`。**

数在 `gpuscope-to-hostarray.csv`，装与命令在 `gpuscope-to-hostarray.meta.json`。

## 1. 出处：那句话是谁在什么时候说的

`lane-backend-speed` 的交回，枝 `lane/tiles-backward-c2`（基 `e8d13dd9cf`），写在**第一笔的提交说明**里
（本机副本 `D:\Temp\c2-prog\msg-tiles-backward-v2.txt`；同一份判定也在 `internal/backlog.md` 的
`C-1204-96` 卡与 `D:\Temp\c2-prog\gpu-window-plan-1200.md` 第 9 行）。读数窗口 `12-04` 上午
（09:50–12:00），装是宿主 `/home/zjwei/camel-work/backend-speed/out/latest`（gate 每跑自建，版本戳带
`g<sha>`；当时即 `e8d13dd9cf` 枝上的装）。原文：

```
error[RuntimeDiag::UnhandledError]: … GpuScopeUnsupported: `#gpu` scope
'split_of_jvp_of_logits_backward': operators 'tensor:matmul_stated'×4, 'tensor:add_stated'×3,
'tensor:where', 'tensor:mul_stated', … cannot run on the device
```

提交说明自己写的判定：`met` 的是 body tags 那半（`split_of_jvp_of_logits_backward` 63 节点、
`blocks:{"device":51,"host":0}`），`not met` 的是"跑不到训练"——就是上面这句。

## 2. 两笔提交各改了什么

| 提交 | 文件与规模 | 它做的事（按 diff） |
|---|---|---|
| `a5db40957c` | `src/stdlib/transforms/jvp.cpp` +26、`src/stdlib/transforms/split.cpp` +16 | 把 `gpu` 的 body 事实写到 lift/cut 出来的 split 图上：派生图因而自己带设备事实，不再只能整体当主机码 |
| `7127d2232e` | `src/stdlib/tiles/src/compiler.cpp` +21/−1 | 给 `matmul_stated` / `add_stated` / `mul_stated` / `subtract_stated` / `div_stated` 加设备侧的基算子核，并处理 `typeOnlyOperands` |

两笔都不加打印语句；页里的 `TILES_*` 与 `device*` 行都是这棵树原本就会打的。

## 3. 同一条命令，两套装上的停点

命令逐字（宿主，cwd `/home/zjwei/camel-work/f0800`）：`CAMEL_RQ2_STAGE=train`，
`camel --devices 0 /tmp/rq3-c2-train/four_stage_gpu_v2.cml std::macro tiles::compile std::fvm`。
程序 `four_stage_gpu_v2.cml` sha256 `fbaa3ce62577b6f41a48424ac2a57a074388d59a8e7438989d8fa69b90e7af51`。

| | **旧 Release 装** `f555af72e1` | **新 Release 装** `a8f5b4a4b8` |
|---|---|---|
| `exit` | **1** | **1** |
| `stderr` 首条 | `TRANSPOSE function=split_of_jvp_of_cross_entropy__first_with_as_param_backward skip=rule uri=tiles:exec_block node=20 port=20 reason=no-tangent-space` | `error[RuntimeDiag::HostArrayAccess]: Host operator 'nn:softmax_cross_entropy_labels_grad' cannot access the elements of an array on CUDA device 0.` |
| `error[...]` 那条 | `error[RuntimeDiag::RuntimeError]: … transforms: transpose has no transpose for this function: a step of `split_of_jvp_of_cross_entropy__first_with_as_param_backward` (node 20, operator `tiles:exec_block`) is one the transpose family `rulesets.transpose` cannot turn around: the value it answers has no cotangent space, and the family holds no rule for the step.`（+ `--> …/stdlib/vjp.cml:222:26`） | `help: Download the array to the CPU before using its elements in this host operation.`（`stderr` 共 2 行，无别的） |
| `split_of_jvp_of_logits_forward` | `blocks:{"device":0,"host":22}`，`body:"host"` | `blocks:{"device":20,"host":0}`，`body:"device"` |
| `split_of_jvp_of_logits_backward` | `blocks:{"device":0,"host":51}`，`body:"host"` | `blocks:{"device":51,"host":0}`，`body:"device"` |
| `logits`（两装相同） | `blocks:{"device":13,"host":0}`，`body:"device"` | 同左 |
| `kernels` 行数（两流合计） | 0 | 0（Release 装不打 profile 报告，也没有别的 `kernels` 行） |

**这一格是本页的全部证据**：`logits` 在两套装上都是设备体（13 块），差别只在**派生图**——旧装里
`split_of_jvp_of_logits_*` 是 `host`（`device:0`），新装里是 `device`（20 / 51 块）。

## 4. 读法：解掉了什么，没解掉什么

**解掉了 `GpuScopeUnsupported`。** 旧装的失败是"设备体被夹在主机反向图里，转置族没有一条律能转
`tiles:exec_block`，所以这个值没有余切空间"——也就是派生图根本上不了设备。新装的派生图自己进设备，
于是不再需要跨那个边界做转置，`GpuScopeUnsupported` 与 `no-tangent-space` 两句话都不再出现。

**没解掉 `HostArrayAccess`。** `stated` 拼写现在在设备体内按操作数回落，而不是整段被拒：

```
TILES_PLACEMENT_FALLBACK {"graph":"split_of_jvp_of_cross_entropy__first_with_as_param_backward","operand":3,"operator":"tensor:mul_stated","placement":"host","reason":"runtime_shape_dependency"}
TILES_PLACEMENT_FALLBACK {"graph":"split_of_jvp_of_logits_backward","operand":3,"operator":"tensor:matmul_stated","placement":"host","reason":"runtime_shape_dependency"}
```

于是反向真的跑在设备上，走到"梯度进 `nn:softmax_cross_entropy_labels_grad`"那一步——那是个**主机算子**，
它要按元素读数组，而在设备 0 上的数组读不了。**这是下一层的缺口，不是同一层的缺口**：`C-1204-76` 的
第 ② 条（缺设备核的算子清单）就是它。

## 5. 写法依赖：这两笔不改变"哪种写法才上设备"

这一节是页的关键限定，**不是附注**。

- **`v2` 形**（`import { with_grad } from vjp`，顶层 `let dloss = with_grad(cross_entropy)`，`step` 里
  `dloss<m>(x, y)`）**在 C2 上仍然 `exit 1`**：新装停在 `HostArrayAccess`（上表右列），旧装停在
  `no-tangent-space`（上表左列）。在工作站 Release 装 `f555af72e1` 上，用加了 `time::timed` 的同一形
  （`four_stage_gpu.cml`，sha256 `B168B2E8EE370002A0C82339D01C8C8D46AC7D9161CEBAD162F51A35A67E8E78`）跑同一条
  遍序列，结果同样是 `exit 1`、首条 `TRANSPOSE … reason=no-tangent-space`。
- **调用点形**（`import { with_grad } from autodiff`，`step` 里 `with_grad(cross_entropy)<m>(x, y)`）
  **两套装上都 `exit 0`**：宿主上 `four_stage_gpu.cml`（sha256
  `6cc979b0f8770a760aba86ddc2c4fd68378521b759432b6da6538c124cc84565`）在新、旧两套装上都跑完
  `train` 段、`loss_last=0.2999096375505472`、`stderr` 空；工作站 profile 装上同程序 `std::profile` 报告
  `device cuda:0` / `device kernels 3809`（见设备证据页）。

所以这两笔的边界要说全：**它们让"派生图能进设备"这件事成立，但不改变"派生图是哪种写法生成的"**——
`v2` 那一形（求导值在顶层建一次、`m` 作参数传入，派生图名因此是
`split_of_jvp_of_cross_entropy__first_with_as_param_*`）仍然停在同一类问题上，A3 那条根治才管它。
图 8 的 C2 一档能测，靠的是调用点形。

## 6. `loss` 口径（三次都记下来，别写成"逐位一致"）

| 跑 | `loss_last` |
|---|---|
| C0（任何装，`std::macro std::fvm`） | `0.29990962848831626` |
| C2 调用点形，宿主新装 / 旧装 | `0.2999096375505472` |
| C2 调用点形，工作站（全程序一次跑） | `0.2999096386390183` |

C2 与 C0 差 `1.0e-8` 量级（相对 `~3.4e-8`），而且 C2 两次之间也不逐位相同（末两位 `…3755` vs `…3864`，
是设备侧归约次序而不是程序不同）。**正确写法是"f32 末几位内、相对 ~3e-8"，不是"逐位一致"。**

`loss_first` 也一并记下，因为它把"差在哪一段"指出来：C0 两台机器都是 `1.2039867487005156`；
宿主上的 C2 也是这个值，而工作站的 C2 是 `1.2039867466210383`。第一损失在训练之前算，**宿主上它与 C0
逐位相同**，工作站上不同——所以差异不在"程序不同"，而在设备侧那一段（`logits` 的前向）的求值次序。

## 7. 口径与限制

- 这是**正确性读数**，不是性能读数：两套装各跑一次，`exit` 与诊断原文是判据；表里没有时间列。
- 两套装都是 Release，`dirty=false`；装的身份（`_g`、revision、`bin/camel` sha256）在 meta 里逐字。
- 程序 `four_stage_gpu_v2.cml` 当时不在仓库里；`lane-backend-speed` 已把它作为 A3 复现用例放进
  `benchmarks/rq2/`。本页跑的是宿主 `/tmp/rq3-c2-train/` 下那份（sha256 见上），与它同字节。
- 宿舍负荷：两跑之间宿主 `load1` 21–34（`lane-backend-speed` 自己的窗口），**本页不因此标 `prelim-not-quiet`**：
  诊断与 `exit` 不受负荷影响，页里也没有时间数。
- 原始输出在宿主 `/tmp/rq3-c2-train/v2-{new,old}.{out,err}`、`c2-{new,old}.{out,err}`；工作站
  `D:\Temp\fig8-c2\probe-timed-C2.{out,err}`、`D:\Temp\rq3-c2\c2-profile.{out,err}`。原始日志不进仓库。