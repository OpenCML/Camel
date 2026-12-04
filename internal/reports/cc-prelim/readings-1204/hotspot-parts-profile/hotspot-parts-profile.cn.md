# HotSpot 四段（Read / Scalar / Tensor / Hand-off）：**分段来自 profile 装、Total 来自 Release**

> **两个源，写在表头**：四段与 profile 的 Total 取自 **profile 装**（`out\profile-f555a`）；**Total 一列的主值是 Release 装的同定义读数**（`time::timed` 围炉栅那段，见 `../hotspot-release/hotspot-release.cn.md`）。两装毫秒**不可互换、不与另两页拼表**。

**`prelim-not-quiet`** · 2026-12-04 10:44–10:53 · 窗口程序（`measure.py` 的 `stage_source()` 生成，`time::timed` 围住炉栅）· 四档 × 512²×2 步 × 5 次，每次**冷跑**（`warmup=false`，算子表恰好覆盖一遍炉栅）与**热跑**（`warmup=true`）各一发。
**profile 装**：`RelWithDebInfo`、`_gf555af72e1`、`dirty=false`、`bin/camel` sha256 **`004913a23676467b…`**（`builtAt` 2026-12-04T00:53:15）。`bin/camel` 实测 `004913a2…` 是本机这枚；`e3986880…` 是构建机同 revision 的另一枚，两者不可互认。

## 表：四段 + 两个 Total（ms，5 次中位）

| 档 | 设备 | **Read** | **Scalar** | **Tensor** | **Hand-off** | **Total（Release 装）** 冷/热 | Total（profile 装，本页）冷/热 |
|---|---|---|---|---|---|---|---|
| **C0** | cpu | 8.10 | 0.134 | 12.38 | 0（0 次） | **9.94 / 9.19** | 12.47 / 10.00 |
| **C1** | cpu | 8.12 | 0.131 | 12.43 | 0（0 次） | **11.51 / 9.07** | 12.51 / 9.58 |
| **C2** | cuda:0 | 7.29 | 0.146 | **340.07**（`exec_block` 228.94 + `retain_block` 111.13） | **0.915 ms ／ 34 次**（上传 3.03 MiB、下载 1.00 MiB） | **81.49 / 5.40** | 102.04 / 5.93 |
| **Rjit** | cpu | 8.82 | 0.122 | 15.38 | 0（0 次） | **11.46 / 10.45** | 15.67 / 12.13 |

**设备编译单列**：`device_compiles` = **5**、`device_compile_ms` = **127.04**（取自分段页 `readings-1204/hotspot/`，同一棵树、同一 512² 两步、plain 程序）。**Release 页那两列是空的**——Release 不打印这一行，这条只能来自 profile 装；本页窗口程序自己的同类读数是 `device compiles 5 (207.69 ms)`，与 127.04 不是同一格子（窗口把炉栅包进 `time::timed`，首调记账不同），两个数都留着，不合并。

## 段 → PROFILE 行（对应关系，照这个口径读）

| 规格的段 | 取的 PROFILE 行 | 备注 |
|---|---|---|
| **Read** | `tensor:load_npy_f32`（2 次：temperature、power） | 四档一致 |
| **Scalar** | 名字以 `:` 开头的行（`:op/*`、`:struct/*`、`:range/*`、`:io/*`）之和 | 真正的标量/控制开销 |
| **Tensor** | host 三档：`tensor:*` 去掉 `load_npy` 与 `save_npy`；C2：`tiles:exec_block` + `tiles:retain_block` | C2 的 `retain_block` 主要就是设备编译 |
| **Hand-off** | `transfers` 行（次数与字节）；毫秒只能取 `tiles:download_block`（C2 0.915 ms） | 上传时间裹在 `exec_block` 里，PROFILE 没有单独的"上传毫秒" |
| **Total** | `HOTSPOT_NS`（`time::timed` 围炉栅）——Release 页同定义 | **不用整进程墙钟** |
| 未入四段 | `tensor:save_npy`（写输出，C0–Rjit 2.5–3.4 ms）、`other`（≈0.02 ms） | 页里单列，不塞进四段 |

## 读数

- **读比算贵**：512² 两步时 Read 8.1–8.8 ms，而 timed 区间只有 9.6–12.5 ms——**读两个 npy 就吃掉整支程序的一大半**；四档的 Read 几乎一样（7.3–8.8），说明它不在被改的那条路上。
- **Scalar ≈ 0.13 ms，四档一样**：HotSpot 没有多少标量控制可编译走，与 Release 页 `C1−C0` 配对中位 +0.39 ms 对得上。
- **C2 的 Tensor 340 ms 远大于 timed 的 102 ms**：算子表按**整进程**计，首调 `retain_block`（设备编译）算在 Tensor 名下，而 timed 区间只覆盖两轮炉栅。
- **Hand-off**：host 三档 0 次；C2 34 次（上传 3.03 MiB + 下载 1.00 MiB），毫秒侧只有 0.915 ms 的 `download_block`。
- **陷阱**：`operators` 表里有一行 **`time:timed`**（C0 12.48、C2 106.83 ms），它**包含内层所有算子**——所以表头自己会说 `time inside them 116.6–131.8% of the run`。求四段之和时**必须把这一行拿掉**，否则重复计数。

## 未声称

- 不拿 profile 装毫秒与 Release 装毫秒比大小（同义不同值：C0 Total 12.47 vs 9.94，差的正是量具开销）；两列并排只为看清源。
- 不声称四段之和等于 Total：C0 的 Tensor(12.38) ≈ Total(12.47) 是因为炉栅就是 timed 那一遍；C2 里两者差一个数量级，原因见上（整进程 vs timed 区间）。
- `device_compiles=5 / 127.04 ms` 是**分段页的数**，本页只引用与单列；本页窗口程序的 5 次 / 207.69 ms 另记。
- 标签 `prelim-not-quiet`：窗口 CPU 20–80 %。

## 三页互指

- [`../hotspot/hotspot.cn.md`](../hotspot/hotspot.cn.md)（**已进尖**）——profile 装的 startup/compile/exec 分段与 exec 内热区；本页的四段与它同一枚装、不同切法。
- [`../hotspot-release/hotspot-release.cn.md`](../hotspot-release/hotspot-release.cn.md)——Release 装的四档 Total 与 `C0` 对 `C2` 扫描；**本页 Total 的主值就取自那里**，它那两列 `device_compiles`/`device_compile_ms` 留空，指回本页。
- 本页——profile 装上的 Read/Scalar/Tensor/Hand-off。三页同一支程序、同一网格，**装与量各不相同，任何两页都不拼表**。

数据：`hotspot-parts.csv`（20 行逐次：四段、`handoff_count`/字节、`device_compiles`、`device_compile_ms`、两个 Total、`exec_pass_ms`、`wall_per_step_ms`）；meta 记装、哈希、窗口、逐次 load、映射与陷阱。