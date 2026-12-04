# HotSpot 的 C2 臂在尖上取到了：每步 7 个 kernel、9 次 sync、1 064 976 B 全 h→d —— 与旧装同形

**一句话**：A4 revert 落完之后，`benchmarks/rq2/hotspot/hotspot.cml` 在尖上**能过 `std::macro`**（`EXIT=0`），C2 臂（`std::macro jit::compile tiles::compile std::fvm --devices 0`）**取到了**：**每步 7 kernels、1 064 976 B 全 host→device、9 syncs、operators 12**——**与旧装 `f555af72e1` 那组一模一样**，所以"host 放置 + 每步重传 1 MB"这个缺陷**在尖上仍然成立**，不是旧装独有。

## 两装并排（同程序、`steps=2` 其中 1 步入统）

| | 旧装 `f555af72e1` | **尖 `b3dfabff9e`（装 `4256e579f29b8503`）** |
|---|---|---|
| C0 `std::macro std::fvm` `wall/step` | 2.43 ms（旧页） | **4.18 ms** |
| C2 `… tiles::compile …` `wall/step` | 5.44 ms（旧页） | **1.62 ms** |
| C2 `kernels per step` | **7** | **7**（`max 7`，`device kernels 14` / 2 步） |
| C2 `transfers per step` | **1 064 976 B，全 h→d** | **1 064 976 B（1064976 host->device, 0 device->host, max 1064976 bytes）** |
| C2 `syncs per step` | **9** | **9**（`max 9`） |
| C2 `operators per step` | — | **12**（C0 是 22） |
| C0 的三种计数 | 0 / 0 / 0 | **0.00 / 0.00 / 0.00** |

- **判读**：C2 的步**比 C0 快**（1.62 对 4.18 ms/step），但**快的代价是每步把 1 MB 从 host 推上设备、9 次同步**——页里写"它快，是因为它把每步的标量/元素遍历搬到设备上并为此重传，不是因为那趟搬运消失了"。
- **旧装那组的数是 2.43 / 5.44 与 7 / 9 / 1 064 976 B**；两装的绝对时间不可拼（不同树、不同窗），**但三个计数完全相同**——这一格要的是计数。
- 装：工作站自建 Release，`Camel v0.2.50 (Build e55d9aaa8dc2_promotion/130_1256_g0e89a0c5d4)`，`bin/camel.exe` sha256 前 16 **`4256e579f29b8503`**，`build configuration: Release`；计数取同尖 `npm run profile` 那枚（`build-info` 记 `0e89a0c5d4 (dirty: 2 file(s))`、`fingerprint 62f286b14b46`）。
- 窗口：工作站，`load` 20–30 %；`--arg steps=2 stats=true`（其中 1 步入统），输入 `temperature.npy` / `power.npy` 同前。
- `*_hotstages.cml` 那三支（`a1_fib_HotSpot` / `a3_queens` / `a4_permute`）**仍 `EXIT=1`**，判词换成"`opt::cse`/`opt::fold` 交出的值带 effect 而声明 `pure`" ⇒ 那三支**按未取**；**本页的 `hotspot.cml` 是另一支、已取到**。

## 复现

```
camel --devices 0 benchmarks/rq2/hotspot/hotspot.cml \
  --arg temperature=<...>\temperature.npy --arg power=<...>\power.npy \
  --arg steps=2 --arg stats=true --arg output=<...>.npy \
  std::macro jit::compile tiles::compile std::profile report=true std::fvm
```