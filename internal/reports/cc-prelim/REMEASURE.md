# 重测清单（`REMEASURE.md`）——按"论文引不引"排序，不按"好不好测"

**为什么要这一页**：读数是一次一次在**当时的窗口、当时的装**上取的；论文引的是数，不是条件。凡下面五类情形之一的读数，定版前必须重测或明确标注"此数不作引用"。

**五类的定义**

| 类 | 判定 | 为什么要重测 |
|---|---|---|
| **a** | 窗口 `load` 峰值 **> 50 %** | 同一条命令在 20 % 与 60 % 负载下能差出一倍；这种数不能进正文 |
| **b** | 单次跑（`reps=1` 或 meta 里没记 `reps`） | 单次没有中位数，抖动与真实差同量级 |
| **c** | 跨窗口相比（两个数不在同一窗口，却在页里并排） | 并排读＝把窗口差读成实现差 |
| **d** | 旧装上量的（装 sha ≠ 定版尖要用的那枚） | 与尖无关的数不能给尖的结论 |
| **e** | 同一对照两车道数对不上 | 一处对数不上，页里两边都不能写 |

**每项七列**：事项/页路径｜类｜现在的数（+ 装 sha16 + 窗口 load + reps）｜重测要什么（哪枚装、哪条命令、几轮）｜论文重要度｜状态｜备注。

**装的口径（全页统一）**：重测一律在**工作站自建 Release 装**上；每页记 **尖 sha + 装 sha 前 16 + 窗口 `load` + reps**；**尖在动**（合并位在落 `ef7b6efec9`、`949a14e674`、`179-peers`、`c5ceaa0a2e`），所以**一页测完就记当时尖，不跨尖并排**。旧数**保留并标 `superseded`**，不删。

---

## 一、高优先：表 3 与图 8 / 图 9 / 图 10 的格（论文直接照抄）

| # | 事项 / 页 | 类 | 现在的数（装 sha16 · load · reps） | 重测要什么 | 重要度 | 状态 | 备注 |
|---|---|---|---|---|---|---|---|
| 1 | **TILES-1**（`readings-1204/tiles-b100-tip/`） | a | 旧 671.6 / 新 667.0 ms（装 `ac20eca092b56727` · `load` **66–72 %** · 5 对交替） | 尖上**同窗 20 对**交替（`out/latest` 旧装副本 vs 当尖 Release），中位与逐对比值都记 | **高（表 3）** | **待测** | 决策者点名；现在那组是交替对、窗口偏吵 |
| 2 | **`RQ3-C1-COST`**（`readings-1204/rq3-c1-cost/`） | a | camel 13.48 / 80.56 / 8.05 ms（`--rounds 70`；那趟 `load` **40–59 %**） | 同一命令 `--rounds 70 --warmup 10`、5 进程 × 60 轮入统，**低载窗口**重测 | **高（表 3 旁边的成本格）** | **待测** | 决策者点名 |
| 3 | **M13 对端**（`readings-1204/rq1-m13/`） | a·b | 表里只有**一对**同 `load`；`reps` 1–5 不等（装 `99bfc0c2cd9aedf4` · 峰值 **52.2 %**） | 补齐同 `load` 的对，每格 ≥5 轮 | **高（表 3）** | 待测 | 决策者点名 |
| 4 | **表 3 矩阵高负载格**（`readings-1204/matrix/`、`rq1-matrix/`） | a | `matrix` 峰值 **59.59 %**（装 `fce4ff099816fe48` · reps 10）；`matrix-resized-prelim-b1` 峰值 **65.13 %**（装 `e89386c34beba449`） | 这两页里 `load`>50 的格逐一重测，其余保留 | **高（表 3）** | 待测 | 决策者点名"`load` 到 69 % 的那些格" |
| 5 | **fig9（并行）**（`readings-1204/fig9-parallel/`、`prl-threads/`） | a·c | `prl-threads` 峰值 **100 %**（装 `8df31f87b8d2325e`）；`fig9-parallel` 四个窗口 `12–51 / 6–41 / 11–43 / 3–35 %` | **定版尖上**重测 C1 宽度与 `t=1..8` 扫描，同窗 | **高（图 9）** | 待测 | 决策者点名；图 8(c) 的 t=20 也在这页 |
| 6 | **图 8 两页**（`fig8-c2/`、`fig8-segments/`） | a·c | `fig8-c2` 峰值 **80 %**（装 `8DF31F87B8D2325E`）；`fig8-segments` 峰值 **62 %**（装 `e3986880c75b9751`） | 定版尖上重测，窗口 <50 %，各 ≥5 轮 | **高（图 8）** | 待测 | 与 #5 同窗做最佳 |
| 7 | **图 10 三档 + C1 格**（`mnist-jit-f1/`） | d | 修前：真程序标量段 **C0 182.3 / C1 208.6**（装 `62857516a8709799`、计数 `ac20eca092b56727`）；三 `var` 形修后 **C0 2773 / C1 1217 = 2.28×**（甲.1 已取） | 等 `ef7b6efec9` + `da01878ebe` + `949a14e674` 都落完的**同一枚尖自建 Release**，测三组：①`var` 标量形 C0/C1 的 `features_ms` 与 `scalar ms`；②尖上张量算子形 C0/C1（"无可赢之处"的证据，不是结果）；③逐位一致 + `fvm_jit_entries` + 机器码行；各 3 轮中位、绑核、High、记 `load` | **最高（图 10，明天论文最要紧）** | 等装 | **口径已改**：结论写"机器码路径本身没问题；无循环的函数体上没有可赢之处，有循环的 `var` 标量形赢 2.28×"；修前那组留作对照并标 `superseded` |
| 8 | **图 10 四组裁定**（`mnist-jit-f1/`） | a | 元组 181.0/188.5、三 `var` 2839.5/3007.9（`ac20eca092b56727` · `load` 29→23 % · 3 轮） | 当尖 Release 上 5 轮复核 | **高（图 10）** | 待测 | 结论已采纳（2.50× 撤），补复核 |
| 9 | **MNIST 四档**（`mnist-c2-f1/`） | a·d | 尖 `b3dfabff9e` 那枚 `4256e579f29b8503`：C0 392.4 / C1 369.1 / Rjit 377.4 / C2 416.6（`load` 19–21 % · 5 轮） | 若尖再动则重读；现这组已合规 | **高（图 10 旁）** | **已合规，可留** | 唯一一组现尖 5 轮低载 |
| 10 | **HotSpot C2**（`hotspot-tip/`） | b·d | 尖 `b3dfabff9e`：7 kernels / 1 064 976 B h→d / 9 syncs；`wall/step` 4.18 与 1.62（单次 `steps=2`） | `steps=` 加大到 ≥5 步入统、3 轮 | **中（表 3 的 C2 格）** | 待测 | 计数已稳（与旧装同形），墙钟要重测 |
| 11 | **MNIST `train_gpu` C2**（`mnist-c2-f1/`） | b | 3816 kernels；训练段 164→732 ms（单次） | 3 轮中位 | **中** | 待测 | 结论"更慢"要在 3 轮上站稳 |
| 12 | **N3 45 格**（`rq2-7-n3/`） | d | 装 `?`→ 45 格分类（39/2/4） | 当尖复跑一遍分类（计数类，不吃窗口） | **中** | 待测 | 只看分类是否变 |
| 13 | **SUP-1**（`sup1/`） | — | 读一次已取；三段未取（两条检查） | 检查放行后补 | **低** | 未取 | 不属 a–e |
| 14 | **表 3 的 C/D 三列**（`peers-batch-final6/`） | — | 未取 | `179-peers` 合入后 `peer-timing.mjs --refs D:\Temp\crosslang-refs\awfy` | **高（表 3）** | 等合入 | 决策者已点名 |

## 二、`(e)` 同类对照两车道数对不上的（必须先裁定再引用）

| # | 事项 | 两边的数 | 现状 | 要什么 |
|---|---|---|---|---|
| e1 | **图 10 C0/C1** | 本车道：元组形 C0 `features_ms` **181.0**、C1 **188.5**；另一车道：**3457.2 → 1383.3（2.50×）** | **已裁定**：2.50× 撤；三 `var` 形在 C0 上就 2839–2968 ms，与臂无关 | 已写进 `mnist-jit-f1/`，不再重测 |
| e2 | **图 8(c) C4** | 本车道：`t=20` C4 **0.89×**（t16 1.03×、t8 0.99×）；旧页读作"并行退化" | **已裁定**：无并行活时线程池只是开销 | 随 #5 同窗重测后再定稿 |
| e3 | **TILES-1 671.6/667.0 与更早的"回退 48 %"** | 本车道：同尺 671.6 / 667.0（比 0.993）；更早说法 593.7 ms 与 CSV `395.6–432.5` 是第三档 | **已裁定**：三档不可合，"差在噪声内" | 随 #1 的 20 对重测再定稿 |

---

## 三、机械清单（从 129 份 meta 逐条抽出，只列 meta 里有的字段）

> 抽法：遍历 `internal/reports/cc-prelim/**/*.meta.json`（含 `readings-1204/`），取 `load*` / `reps*` / `*sha256` / `window*` 字段；**没记的写"未记"**，不推断。
### (a) 窗口 `load` 峰值 > 50 %（28 条）

| meta | 峰值 load | 记到的 load 范围 | reps | 装 sha16 |
|---|---|---|---|---|
| `readings-1204/fig5-rejected-commit/fig5-rejected-commit.meta.json` | **155.11** | 96.6–155.11 | 未记 | 未记 |
| `readings-1204/rq3-l6-probes/rq3-l6-probes.meta.json` | **138.25** | 108.1–138.25 | 未记 | 未记 |
| `readings-1204/mnist-training/mnist-training.meta.json` | **100.5** | 0–100.5 | 未记 | 未记 |
| `readings-1204/m6-peers/startup-samewindow-w-034505.meta.json` | **100** | 1–100 | 10 | 未记 |
| `readings-1204/prl-threads/prl-threads.meta.json` | **100** | 100–100 | 未记 | 8df31f87b8d2325e |
| `tiles-c2-resident-cuda-timeline-20261203.meta.json` | **96** | 3–96 | 未记 | a13633dda393d8d4 |
| `lib-compare/redo/lib-compare-batching-redo-rev.meta.json` | **82.2** | 55.55–82.2 | 未记 | 未记 |
| `lib-compare/redo/lib-compare-quantization-arg-rev.meta.json` | **82.2** | 55.55–82.2 | 未记 | 未记 |
| `lib-compare/redo/lib-compare-residual-redo-rev.meta.json` | **82.2** | 29.8–82.2 | 未记 | 33c90e43a607d4df |
| `readings-1204/fig8-c2/fig8-c2.meta.json` | **80** | 0–80 | 未记 | 8DF31F87B8D2325E |
| `lib-compare/redo/lib-compare-big-grad-rev.meta.json` | **76.5** | 12.9–76.5 | 未记 | 未记 |
| `matrix-protocol-prelim.meta.json` | **74** | 61.48–74 | 3 | e89386c34beba449 |
| `readings-1204/rq3-rewrite-quality/rq3-rewrite-quality.meta.json` | **70.7** | 40.84–70.7 | 11 | fce4ff099816fe48 |
| `readings-1204/fig6-and-rq1s1-mechanics/README.meta.json` | **65.22** | 31.38–65.22 | 未记 | 未记 |
| `rq1-matrix/matrix-resized-prelim-b1.meta.json` | **65.13** | 21–65.13 | 未记 | e89386c34beba449 |
| `readings-1204/fig8-segments/fig8-segments.meta.json` | **62** | 15.27–62 | 未记 | e3986880c75b9751 |
| `lib-compare/lib-compare-autodiff.meta.json` | **61.7** | 41.6–61.7 | 3 | 未记 |
| `readings-1204/matrix/matrix.meta.json` | **59.59** | 23.93–59.59 | 10 | fce4ff099816fe48 |
| `readings-1204/rq3-c1-cost/rq3-c1-cost.meta.json` | **59** | 0–59 | 300 | 未记 |
| `readings-1204/r5/r5.meta.json` | **57** | 17–57 | 未记 | 6A14E64C48A1AEBA |
| `lib-compare/redo/lib-compare-autodiff-redo-rev-lowload.meta.json` | **55.55** | 37.2–55.55 | 3 | 未记 |
| `lib-compare/redo/lib-compare-autodiff-redo-rev.meta.json` | **55.55** | 23.4–55.55 | 3 | 未记 |
| `lib-compare/redo/lib-compare-autodiff-redo.meta.json` | **55.55** | 11.6–55.55 | 3 | 未记 |
| `lib-compare/redo/lib-compare-quantization-redo.meta.json` | **55.55** | 8.3–55.55 | 未记 | 未记 |
| `readings-1204/rq1-r7/runtime-share.meta.json` | **55** | 15–55 | 未记 | 53F8695637CB3C16 |
| `readings-1204/rq1-m13/m13-classd.meta.json` | **52.2** | 1–52.2 | 5 | 99bfc0c2cd9aedf4 |
| `perf-cores-raw-0e32202727.meta.json` | **51** | 51–51 | 5 | 未记 |
| `perf-cores.meta.json` | **51** | 51–51 | 5 | 未记 |

### (b) 单次跑（meta 里没有 `reps` 字段，或 `reps=1`）（89 条）

| meta | 峰值 load | 装 sha16 | 备注 |
|---|---|---|---|
| `fault-injection/fault-b2.meta.json` | 未记 | 未记 | 需要 ≥3 轮或 ≥5 轮 |
| `fault-injection/fault-stages.meta.json` | 未记 | 未记 | 需要 ≥3 轮或 ≥5 轮 |
| `fault-stages.meta.json` | 未记 | 未记 | 需要 ≥3 轮或 ≥5 轮 |
| `four-stage-instrumented.meta.json` | 未记 | fa53e767db3e73c6 | 需要 ≥3 轮或 ≥5 轮 |
| `lib-compare/deriv.meta.json` | 未记 | 46622f2f5984f264 | 需要 ≥3 轮或 ≥5 轮 |
| `lib-compare/lib-compare-onnx-check.meta.json` | 48.1 | 未记 | 需要 ≥3 轮或 ≥5 轮 |
| `lib-compare/lib-compare-quantization.meta.json` | 33.8 | 未记 | 需要 ≥3 轮或 ≥5 轮 |
| `lib-compare/redo/lib-compare-batching-redo-rev.meta.json` | 82.2 | 未记 | 需要 ≥3 轮或 ≥5 轮 |
| `lib-compare/redo/lib-compare-big-grad-rev.meta.json` | 76.5 | 未记 | 需要 ≥3 轮或 ≥5 轮 |
| `lib-compare/redo/lib-compare-quantization-arg-rev.meta.json` | 82.2 | 未记 | 需要 ≥3 轮或 ≥5 轮 |
| `lib-compare/redo/lib-compare-quantization-redo.meta.json` | 55.55 | 未记 | 需要 ≥3 轮或 ≥5 轮 |
| `lib-compare/redo/lib-compare-residual-redo-rev.meta.json` | 82.2 | 33c90e43a607d4df | 需要 ≥3 轮或 ≥5 轮 |
| `lib-compare/redo/void-old-binary/lib-compare-quantization-redo.meta.json` | 9.9 | 未记 | 需要 ≥3 轮或 ≥5 轮 |
| `local-rewrite.meta.json` | 未记 | 未记 | 需要 ≥3 轮或 ≥5 轮 |
| `opt-run-cells.meta.json` | 未记 | 未记 | 需要 ≥3 轮或 ≥5 轮 |
| `perf-b1-size-cpp.meta.json` | 未记 | 未记 | 需要 ≥3 轮或 ≥5 轮 |
| `perf-cores-ratio.meta.json` | 未记 | 未记 | 需要 ≥3 轮或 ≥5 轮 |
| `perf-e-size-refill.meta.json` | 未记 | 未记 | 需要 ≥3 轮或 ≥5 轮 |
| `perf-e-size.meta.json` | 未记 | 未记 | 需要 ≥3 轮或 ≥5 轮 |
| `perf-opt-interleave-rerun.meta.json` | 未记 | 未记 | 需要 ≥3 轮或 ≥5 轮 |
| `perf-startup-three-numbers.meta.json` | 未记 | 未记 | 需要 ≥3 轮或 ≥5 轮 |
| `readings-1204/d-row-counterparts/d-row-counterparts.meta.json` | 未记 | 未记 | 需要 ≥3 轮或 ≥5 轮 |
| `readings-1204/d139-device/device-evidence.meta.json` | 未记 | 004913A23676467B | 需要 ≥3 轮或 ≥5 轮 |
| `readings-1204/d139-device/gpuscope-to-hostarray.meta.json` | 未记 | fce4ff099816fe48 | 需要 ≥3 轮或 ≥5 轮 |
| `readings-1204/fault-826/fault-b3.meta.json` | 未记 | d43a744adaea1e5f | 需要 ≥3 轮或 ≥5 轮 |
| `readings-1204/fig5-rejected-commit/fig5-rejected-commit.meta.json` | 155.11 | 未记 | 需要 ≥3 轮或 ≥5 轮 |
| `readings-1204/fig6-and-rq1s1-mechanics/README.meta.json` | 65.22 | 未记 | 需要 ≥3 轮或 ≥5 轮 |
| `readings-1204/fig8-c2/fig8-c2.meta.json` | 80 | 8DF31F87B8D2325E | 需要 ≥3 轮或 ≥5 轮 |
| `readings-1204/fig8-segments/fig8-segments.meta.json` | 62 | e3986880c75b9751 | 需要 ≥3 轮或 ≥5 轮 |
| `readings-1204/fig9-parallel/fig9-parallel.meta.json` | 12 | 未记 | 需要 ≥3 轮或 ≥5 轮 |
| `readings-1204/grad-expand-device/grad-expand.meta.json` | 0 | 004913a23676467b | 需要 ≥3 轮或 ≥5 轮 |
| `readings-1204/hotspot/hotspot.meta.json` | 未记 | 004913a23676467b | 需要 ≥3 轮或 ≥5 轮 |
| `readings-1204/hotspot-parts-profile/hotspot-parts-profile.meta.json` | 未记 | 004913a23676467b | 需要 ≥3 轮或 ≥5 轮 |
| `readings-1204/hotspot-release/hotspot-release.meta.json` | 未记 | 8df31f87b8d2325e | 需要 ≥3 轮或 ≥5 轮 |
| `readings-1204/hotspot-segments/hotspot-segments.meta.json` | 未记 | 未记 | 需要 ≥3 轮或 ≥5 轮 |
| `readings-1204/l3-commit-recount/l3-commit-recount.meta.json` | 30 | 004913a23676467b | 需要 ≥3 轮或 ≥5 轮 |
| `readings-1204/lib-compare-onnx/lib-compare-onnx.meta.json` | 未记 | 未记 | 需要 ≥3 轮或 ≥5 轮 |
| `readings-1204/m10/m10.meta.json` | 未记 | 未记 | 需要 ≥3 轮或 ≥5 轮 |
| `readings-1204/m12/rq1-m12-b1.meta.json` | 未记 | 未记 | 需要 ≥3 轮或 ≥5 轮 |
| `readings-1204/m45/perf-jit-opt.meta.json` | 未记 | 未记 | 需要 ≥3 轮或 ≥5 轮 |
| `readings-1204/m45/perf-prl.meta.json` | 未记 | 未记 | 需要 ≥3 轮或 ≥5 轮 |
| `readings-1204/m6-peers/startup-peers.meta.json` | 未记 | 未记 | 需要 ≥3 轮或 ≥5 轮 |
| `readings-1204/m9-pytorch/m9-pytorch.meta.json` | 未记 | 未记 | 需要 ≥3 轮或 ≥5 轮 |
| `readings-1204/macro-chain/macro-chain.meta.json` | 未记 | 未记 | 需要 ≥3 轮或 ≥5 轮 |
| `readings-1204/mnist-grad-vs-jax/mnist-grad-vs-jax.meta.json` | 未记 | 未记 | 需要 ≥3 轮或 ≥5 轮 |
| `readings-1204/mnist-training/mnist-training.meta.json` | 100.5 | 未记 | 需要 ≥3 轮或 ≥5 轮 |
| `readings-1204/peers-pins/peers-pins.meta.json` | 未记 | 未记 | 需要 ≥3 轮或 ≥5 轮 |
| `readings-1204/prl-threads/prl-threads.meta.json` | 100 | 8df31f87b8d2325e | 需要 ≥3 轮或 ≥5 轮 |
| `readings-1204/r2-diagnosis/three-regimes-20k.meta.json` | 未记 | 未记 | 需要 ≥3 轮或 ≥5 轮 |
| `readings-1204/r2-lifetime/v1-100000-rounds.meta.json` | 未记 | 未记 | 需要 ≥3 轮或 ≥5 轮 |
| `readings-1204/r5/r5.meta.json` | 57 | 6A14E64C48A1AEBA | 需要 ≥3 轮或 ≥5 轮 |
| `readings-1204/r6-frontend-share/r6-frontend-share.meta.json` | 未记 | 6e38f00d7d3a5e7e | 需要 ≥3 轮或 ≥5 轮 |
| `readings-1204/r7/four-classes-host.meta.json` | 28.88 | 未记 | 需要 ≥3 轮或 ≥5 轮 |
| `readings-1204/r7/four-classes-workstation.meta.json` | 未记 | 未记 | 需要 ≥3 轮或 ≥5 轮 |
| `readings-1204/rq1-m10-contrast/contrast-f0800.meta.json` | 12.57 | e3986880c75b9751 | 需要 ≥3 轮或 ≥5 轮 |
| `readings-1204/rq1-m10-contrast/m10-contrast.meta.json` | 未记 | 未记 | 需要 ≥3 轮或 ≥5 轮 |
| `readings-1204/rq1-r7/runtime-share.meta.json` | 55 | 53F8695637CB3C16 | 需要 ≥3 轮或 ≥5 轮 |
| `readings-1204/rq1m7/perf-matrix.meta.json` | 未记 | 未记 | 需要 ≥3 轮或 ≥5 轮 |
| `readings-1204/rq1m8/perf-bounds.meta.json` | 45 | 未记 | 需要 ≥3 轮或 ≥5 轮 |
| `readings-1204/rq2-1/rq2-1-c2-eval.meta.json` | 37.58 | 未记 | 需要 ≥3 轮或 ≥5 轮 |
| `readings-1204/rq2-3-consistency.meta.json` | 未记 | 99bfc0c2cd9aedf4 | 需要 ≥3 轮或 ≥5 轮 |
| `readings-1204/rq2-5-6/rq2-5-6-v2.meta.json` | 未记 | 未记 | 需要 ≥3 轮或 ≥5 轮 |
| `readings-1204/rq2-5-6/rq2-5-6.meta.json` | 未记 | 未记 | 需要 ≥3 轮或 ≥5 轮 |
| `readings-1204/rq2-7-n3/n3-opt-cases.meta.json` | 未记 | fce4ff099816fe48 | 需要 ≥3 轮或 ≥5 轮 |
| `readings-1204/rq2-7-n3/superseded-crossinstall/n3-opt-cases.meta.json` | 未记 | 未记 | 需要 ≥3 轮或 ≥5 轮 |
| `readings-1204/rq3-jax-rewrite/jax-rewrite.meta.json` | 未记 | 未记 | 需要 ≥3 轮或 ≥5 轮 |
| `readings-1204/rq3-l2-reread/rq3-l2-reread.meta.json` | 未记 | 658df854102a2336 | 需要 ≥3 轮或 ≥5 轮 |
| `readings-1204/rq3-l3-commits/rq3-l3-commits.meta.json` | 34.47 | e3986880c75b9751 | 需要 ≥3 轮或 ≥5 轮 |
| `readings-1204/rq3-l3-counts/rq3-l3.meta.json` | 14.26 | e3986880c75b9751 | 需要 ≥3 轮或 ≥5 轮 |
| `readings-1204/rq3-l6-probes/rq3-l6-probes.meta.json` | 138.25 | 未记 | 需要 ≥3 轮或 ≥5 轮 |
| `readings-1204/rq3-l8-paper/count-library-lines-paper.meta.json` | 未记 | 未记 | 需要 ≥3 轮或 ≥5 轮 |
| `readings-1204/rq3-o3/o3-opt-cases.meta.json` | 未记 | 未记 | 需要 ≥3 轮或 ≥5 轮 |
| `readings-1204/rq3l2/n2.meta.json` | 未记 | 未记 | 需要 ≥3 轮或 ≥5 轮 |
| `readings-1204/rq3l4/n1-quant.meta.json` | 0 | 未记 | 需要 ≥3 轮或 ≥5 轮 |
| `readings-1204/startup-row/startup-peers.meta.json` | 未记 | 未记 | 需要 ≥3 轮或 ≥5 轮 |
| `readings-1204/sup1/macro-reads-config.meta.json` | 未记 | ccbf60ecc5642fa4 | 需要 ≥3 轮或 ≥5 轮 |
| `rewrite-eqsat.meta.json` | 未记 | 未记 | 需要 ≥3 轮或 ≥5 轮 |
| `rewrite-native.meta.json` | 未记 | 未记 | 需要 ≥3 轮或 ≥5 轮 |
| `rq1-matrix/alt-lang-table.meta.json` | 未记 | e89386c34beba449 | 需要 ≥3 轮或 ≥5 轮 |
| `rq1-matrix/matrix-resized-prelim-b1.meta.json` | 65.13 | e89386c34beba449 | 需要 ≥3 轮或 ≥5 轮 |
| `rq1-matrix/matrix-resized-prelim-b2.meta.json` | 未记 | e89386c34beba449 | 需要 ≥3 轮或 ≥5 轮 |
| `rq2-programs.meta.json` | 未记 | 未记 | 需要 ≥3 轮或 ≥5 轮 |
| `tiles-c2-paired-cuda-timeline-20261203.meta.json` | 未记 | 未记 | 需要 ≥3 轮或 ≥5 轮 |
| `tiles-c2-resident-cuda-timeline-20261203.meta.json` | 96 | a13633dda393d8d4 | 需要 ≥3 轮或 ≥5 轮 |
| `tiles-c2-standard-b100-20261203-174345.meta.json` | 未记 | 未记 | 需要 ≥3 轮或 ≥5 轮 |
| `tiles-c2-standard-b100-20261203-203346.meta.json` | 未记 | 未记 | 需要 ≥3 轮或 ≥5 轮 |
| `tiles-c2-standard-b100-20261203-221734.meta.json` | 未记 | 未记 | 需要 ≥3 轮或 ≥5 轮 |
| `tiles-c2-standard-b100-20261203-225936.meta.json` | 未记 | 未记 | 需要 ≥3 轮或 ≥5 轮 |
| `tiles-hotspot-512-two-steps-preliminary.meta.json` | 49 | 未记 | 需要 ≥3 轮或 ≥5 轮 |

### (c) 窗口跨度过大（同一页里两个数可能不在同一窗口，峰值与低值差 > 20 点）（28 条）

| meta | load 范围 | 装 sha16 |
|---|---|---|
| `lib-compare/lib-compare-autodiff.meta.json` | 41.6–61.7 | 未记 |
| `lib-compare/redo/lib-compare-autodiff-redo-rev.meta.json` | 23.4–55.55 | 未记 |
| `lib-compare/redo/lib-compare-autodiff-redo.meta.json` | 11.6–55.55 | 未记 |
| `lib-compare/redo/lib-compare-batching-redo-rev.meta.json` | 55.55–82.2 | 未记 |
| `lib-compare/redo/lib-compare-big-grad-rev.meta.json` | 12.9–76.5 | 未记 |
| `lib-compare/redo/lib-compare-quantization-arg-rev.meta.json` | 55.55–82.2 | 未记 |
| `lib-compare/redo/lib-compare-quantization-redo.meta.json` | 8.3–55.55 | 未记 |
| `lib-compare/redo/lib-compare-residual-redo-rev.meta.json` | 29.8–82.2 | 33c90e43a607d4df |
| `perf-startup.meta.json` | 0–31.39380025993235 | 未记 |
| `readings-1204/fig5-rejected-commit/fig5-rejected-commit.meta.json` | 96.6–155.11 | 未记 |
| `readings-1204/fig6-and-rq1s1-mechanics/README.meta.json` | 31.38–65.22 | 未记 |
| `readings-1204/fig8-c2/fig8-c2.meta.json` | 0–80 | 8DF31F87B8D2325E |
| `readings-1204/fig8-segments/fig8-segments.meta.json` | 15.27–62 | e3986880c75b9751 |
| `readings-1204/fvm-opt-column/fvm-opt-column.meta.json` | 2.4–41 | 8df31f87b8d2325e |
| `readings-1204/m6-peers/startup-samewindow-w-034505.meta.json` | 1–100 | 未记 |
| `readings-1204/matrix/matrix.meta.json` | 23.93–59.59 | fce4ff099816fe48 |
| `readings-1204/mnist-training/mnist-training.meta.json` | 0–100.5 | 未记 |
| `readings-1204/prl-floor-tip.meta.json` | 6–34 | 未记 |
| `readings-1204/r5/r5.meta.json` | 17–57 | 6A14E64C48A1AEBA |
| `readings-1204/rq1-m13/m13-classd.meta.json` | 1–52.2 | 99bfc0c2cd9aedf4 |
| `readings-1204/rq1-r7/runtime-share.meta.json` | 15–55 | 53F8695637CB3C16 |
| `readings-1204/rq1m8/perf-bounds.meta.json` | 22–45 | 未记 |
| `readings-1204/rq3-c1-cost/rq3-c1-cost.meta.json` | 0–59 | 未记 |
| `readings-1204/rq3-l6-probes/rq3-l6-probes.meta.json` | 108.1–138.25 | 未记 |
| `readings-1204/rq3-rewrite-quality/rq3-rewrite-quality.meta.json` | 40.84–70.7 | fce4ff099816fe48 |
| `rq1-matrix/matrix-resized-prelim-b1.meta.json` | 21–65.13 | e89386c34beba449 |
| `tiles-c2-resident-cuda-timeline-20261203.meta.json` | 3–96 | a13633dda393d8d4 |
| `tiles-hotspot-512-two-steps-preliminary.meta.json` | 0–49 | 未记 |

### (d) 旧装上量的（装 sha16 ≠ 现尖自建 Release `4256e579f29b8503`）（41 条）

| meta | 装 sha16 | 峰值 load | reps |
|---|---|---|---|
| `four-stage-instrumented.meta.json` | fa53e767db3e73c6 | 未记 | 未记 |
| `lib-compare/deriv.meta.json` | 46622f2f5984f264 | 未记 | 未记 |
| `lib-compare/redo/lib-compare-residual-redo-rev.meta.json` | 33c90e43a607d4df | 82.2 | 未记 |
| `matrix-protocol-prelim.meta.json` | e89386c34beba449 | 74 | 3 |
| `readings-1204/cpp-column/cpp-column.meta.json` | 97A9F3280297D7D0 | 未记 | 5 |
| `readings-1204/d139-device/device-evidence.meta.json` | 004913A23676467B | 未记 | 未记 |
| `readings-1204/d139-device/gpuscope-to-hostarray.meta.json` | fce4ff099816fe48 | 未记 | 未记 |
| `readings-1204/fault-826/fault-b3.meta.json` | d43a744adaea1e5f | 未记 | 未记 |
| `readings-1204/fig8-c2/fig8-c2.meta.json` | 8DF31F87B8D2325E | 80 | 未记 |
| `readings-1204/fig8-segments/fig8-segments.meta.json` | e3986880c75b9751 | 62 | 未记 |
| `readings-1204/fvm-opt-column/fvm-opt-column.meta.json` | 8df31f87b8d2325e | 41 | 6 |
| `readings-1204/grad-expand-device/grad-expand.meta.json` | 004913a23676467b | 0 | 未记 |
| `readings-1204/hotspot/hotspot.meta.json` | 004913a23676467b | 未记 | 未记 |
| `readings-1204/hotspot-parts-profile/hotspot-parts-profile.meta.json` | 004913a23676467b | 未记 | 未记 |
| `readings-1204/hotspot-release/hotspot-release.meta.json` | 8df31f87b8d2325e | 未记 | 未记 |
| `readings-1204/l3-commit-recount/l3-commit-recount.meta.json` | 004913a23676467b | 30 | 未记 |
| `readings-1204/matrix/matrix.meta.json` | fce4ff099816fe48 | 59.59 | 10 |
| `readings-1204/matrix-workstation/matrix.meta.json` | 8df31f87b8d2325e | 未记 | 6 |
| `readings-1204/prl-threads/prl-threads.meta.json` | 8df31f87b8d2325e | 100 | 未记 |
| `readings-1204/r1-tiered-workstation.meta.json` | 92b8a4448a12d64b | 18 | 10 |
| `readings-1204/r5/r5.meta.json` | 6A14E64C48A1AEBA | 57 | 未记 |
| `readings-1204/r6-frontend-share/r6-frontend-share.meta.json` | 6e38f00d7d3a5e7e | 未记 | 未记 |
| `readings-1204/rq1-m0-reread/rq1-m0-reread.meta.json` | 56FDC04323B1051B | 未记 | 6 |
| `readings-1204/rq1-m10-contrast/contrast-f0800.meta.json` | e3986880c75b9751 | 12.57 | 未记 |
| `readings-1204/rq1-m13/m13-classd.meta.json` | 99bfc0c2cd9aedf4 | 52.2 | 5 |
| `readings-1204/rq1-r7/runtime-share.meta.json` | 53F8695637CB3C16 | 55 | 未记 |
| `readings-1204/rq2-2-onnx-vs-direct.meta.json` | 9e619e7fc3672ec4 | 24.3 | 7 |
| `readings-1204/rq2-3-consistency.meta.json` | 99bfc0c2cd9aedf4 | 未记 | 未记 |
| `readings-1204/rq2-7-n3/n3-opt-cases.meta.json` | fce4ff099816fe48 | 未记 | 未记 |
| `readings-1204/rq3-l2-reread/rq3-l2-reread.meta.json` | 658df854102a2336 | 未记 | 未记 |
| `readings-1204/rq3-l3-commits/rq3-l3-commits.meta.json` | e3986880c75b9751 | 34.47 | 未记 |
| `readings-1204/rq3-l3-counts/rq3-l3.meta.json` | e3986880c75b9751 | 14.26 | 未记 |
| `readings-1204/rq3-rewrite-quality/rq3-rewrite-quality.meta.json` | fce4ff099816fe48 | 70.7 | 11 |
| `readings-1204/sup1/macro-reads-config.meta.json` | ccbf60ecc5642fa4 | 未记 | 未记 |
| `rq1-matrix/alt-lang-table.meta.json` | e89386c34beba449 | 未记 | 未记 |
| `rq1-matrix/matrix-resized-prelim-b1.meta.json` | e89386c34beba449 | 65.13 | 未记 |
| `rq1-matrix/matrix-resized-prelim-b2.meta.json` | e89386c34beba449 | 未记 | 未记 |
| `rq2-rescale-final.meta.json` | 8fa6d06838f42ec5 | 未记 | 2 |
| `rq2-rescale-hoisted.meta.json` | 8fa6d06838f42ec5 | 未记 | 2 |
| `rq2-rescale-partial.meta.json` | eb457cc9e6b55841 | 未记 | 2 |
| `tiles-c2-resident-cuda-timeline-20261203.meta.json` | a13633dda393d8d4 | 96 | 未记 |

## 四、这一版已勾掉的（每项一行：更新到哪一页 + 新数）

| 项 | 更新到 | 新数一句 |
|---|---|---|
| #1 TILES-1 | **定版改到 `readings-1204/tiles1-four-arms/`** | 四档同窗五轮中位：**CPU 322.6 / 原生 427.1 / Lang 727.2 / HotSpot 155.6 ms**；计数原生 **4808 内核 / 806 同步 / 824 传输**、Lang **5008 / 812 / 834**、HotSpot **14 / 21 / 21**；原生内核 **5208（融合前，他处报）→ 4808（本车道量）**；装 `6f6c858db145856d`（profile）、尖 `4119182dec`。旧 20 对（`tiles-b100-tip/`）留作对照：`0.994`、装 `b062376e521ccff7` |
| #7 图 10 / 图 7(d) | **`readings-1204/fig7d-tenrounds/`**（`D-234` 新目录） | 十轮轮流排、钉 P 核 `0x5555`、High、batch 100、装 `c08b1d4a926fa7ee`、尖 `c97323d5b7`：`scalar` 中位 **3493.8 / 1666.6 / 1632.0**、逐轮配对 C1/C0 平均 **0.49**（中位比 **2.10×**）、Rjit 与 C1 同档；`train` 三档 **310.6 / 310.5 / 315.1**；`+tiles::compile` 档 **train 144.8 → 468.2**、`eval 29.6 → 140.8`。**旧 5 轮组已整组 `superseded`** |
| 图 7(c) C4 | **`readings-1204/fig7c-threads/`**（C4 行已换 + §3 计数） | 原来跑错程序（`fib.cml` 普通递归）⇒ 换成 `benchmarks/rq1/matrix/c4_pfib.cml`（`n=33 cutoff=25`）重测六档：`fvm -t1` **408.90**，`t1…t20` **413.07 / 431.99 / 439.84 / 426.41 / 422.60 / 432.63**，比 **0.99/0.95/0.93/0.96/0.97/0.95**；`t8` 计数 `taken=calls=offered` **27–29**、`inlined=0`、`task_graphs=0`、`fork_ceiling=4`、发起线程 `busy≈wall` ⇒ **交出去了但活没摊开**，不改调度 |
| HotSpot C2（尖上重读） | **`readings-1204/freeze-two-items/`** | `transfers per step` **0.00**（h→d 0 B）、`syncs per step` **0.00**、`kernels per step` **7.00**、`wall per step` **573.7 µs**（profile 装）⇒ **`557ebda413` 生效** |
| `train_gpu_lib.cml` 四段 | **`readings-1204/freeze-two-items/`** | C0/C2 **都 `EXIT=0`**（不再 `HostArrayAccess`）；`train` **333.08 → 1271.01**、`eval` **28.24 → 188.40**、`read` 402.64 → 423.23、`scalar` 568.87 → 511.77；`loss_last` 差 4.2e-9 |
| TILES-1 对 PyTorch CUDA | **`readings-1204/tiles1-vs-pytorch-cuda/`** | 同窗 10 对交替（`standard`、batch 100、129 步）：整环 **542.64 对 1086.23 ms（2.00×）**、启动 227.19 对 2389.78；**驱动判 `whole_loop_comparable: false`**（syncs −5、to_device_bytes +814 204）⇒ 有保留可引，每步分布未取 |
| RQ1-M10 | **`readings-1204/m10-tip/`** | 一步时间（`STEPS=1`、batch 100、5 轮）：有 `std::macro` **1.76 ms** 对无 **2.83 ms（0.62）**；`std::macro std::stats` 得 `graphs 50 / nodes 1248 / opers 612`；**`std::macro std::opt` 取不到**——`PassInternalError`（`std::opt` 单独同句）⇒ 未取，判词原文入页 || #7 图 10 C1 定版组（旧写法） | `readings-1204/fig10-var-scalar-final/`（独立目录 + meta） | `var` 标量形三臂 5 轮：`scalar ms` C0 **3441.5** / C1 **1524.9** / Rjit **1546.5** ⇒ **C1/C0 = 2.26×**；`features_ms` 3022.4 → 1206.1（2.51×）；机器码 `sample_features (1137 bytes, pc 119 length 56)`（修前 551/38）；`fvm_jit_entries` **0 / 1 / 16**；三臂 `features_sum`/`loss_first`/`loss_last`/`logits_sum` **逐位相同**；装 `c08b1d4a926fa7ee`、尖 `c97323d5b7`、`load` 35.1→27.5 % |
| MNIST 两格（原 #11 及其邻） | `readings-1204/mnist-c2-final/` | `train_gpu` C2 跑通：`train` **151.8 → 437.0 ms**（更慢，照实写）、`device kernels 3816`；`train_gpu_lib` C2 **仍 `EXIT=1`**，判词 `HostArrayAccess`（`nn:softmax_cross_entropy_labels_grad` 读设备数组）⇒ 未取 |
| #10 HotSpot C2（计数） | `readings-1204/hotspot-tip/` | 尖 `b3dfabff9e` 上取到 **7 kernels / 1 064 976 B h→d / 9 syncs**，与旧装 `f555af72e1` 同形 |


