# 三张卡（`M6` / `R1` / `R3`）—— 06:00 报点可直接粘

树 `origin/integration` @ `2a70c813b9`；本页所有判断**没有跑任何计时**，也没有构建。

## 一、`RQ1-M6` 启动行：只做 `std::cpp` 两格，等窗

**规格**（`READINGS-SPEC.md` L94–100）：`column,ms,ms_opt` 一行；`std::cpp` −opt/+opt 报**三个部分与和**；另四列 CPython/Node/clang/tensor peer。

**现在的状态**
- 量具**已有且只在 cpp 侧**：`benchmarks/cc/paper-data/cpp-three-part.mjs`（417 行，出 `translate_ms / compile_ms / outside_main_ms / sum_ms`）；`benchmarks/cc/paper-data/startup-reading.mjs`（303 行）是 Camel 列的，规格要的 cpp 行不用它。
- 两个量具都带同一条警告：**2026-12-02 之前把嵌套相位重复相加**，曾量出「进程墙钟 1289–1294 ms、启动 1381 ms」这种不可能的数 ⇒ 旧行不可引。
- 清单现状 `READINGS-LIST.md` L15 = **prelim**，只有 `perf-startup-three-numbers.csv` 的 b1 一格。

**做**：`std::cpp` −opt/+opt 两格，10 轮丢首轮，median/min/n + 三个部分与和。
**不做**：另四列 —— 写 `not_measured`，理由写**“量具不存在（`drivers-cpp-timed`）”**，不写“没跑”。

**窗**：估 ≈15 分钟（12 行 × 2 模式编译合计 ≈48 s/轮 ⇒ 10 轮 ≈8 分钟纯编译，加 translate 与执行）。**排 `cap-probe` 的 `R7`/`M10`/`R5` 之后，等“窗”这个词。**
**驱动**：`D:\Temp\rq1m6\collect-startup.mjs --list cpp`（干跑已验：两格 + 四列 `not_measured`、exit 0、零执行零写盘；`--run` 才执行）。

## 二、`RQ1-R1` 提交代价：今晚不重读；10^6 不可引 —— 这是结论

- 可引（已有、10²–10⁵、窗口 06:24:23→06:24:37、`reps=5`）：`tiered` 302–313 µs、`all` 299–304 µs，**两 tier 无分离**（差 −0.7…−2.8%，方向不一致、无单调趋势），**`cost` 是 ≈0.30 ms 的平线**（`internal/reports/2026-12-02-paper-window-commit-cost.cn.md` sec.1）。
- **10^6 不可引**：`runtime-cost.csv` L6/L11 虽有 371,800 / 576,500 ns 两行（`status=ok`），但同批清单判 **void**（`READINGS-LIST.md` L19；`readings-map.json`：`--commit-check all` 只查已提交增量 1 张、不查程序最多 211 张，缺陷已下单重读），且 `runtime-cost.meta.json` 的 `ten_to_the_sixth` 说「10^6 只计次数（2,004,001 次提交），提交代价在该规模按裁定不计时」，claims audit L49 也记 10^6 = **HARNESS-ONLY**（建程序 ≈1410 s 压倒提交 18 s）。
- 因此：**今晚不重读**；要重读得先修 `--commit-check all` + 有一个能证明“真生效”的计数器 + ≈1.5–2 小时窗（生成占 ≈47 分钟）。
- 交付/留痕：`internal/reports/cc-prelim/runtime-cost.csv` 不动；本页只给结论。

## 三、`RQ1-R3` 每版本事实：今晚不出 —— `blocked`，三行理由

1. **事实存储没有字节计数器**：`git grep -i 'facts_bytes|factBytes|fact_store_bytes|facts_per_version' … -- src` = **0 命中** ⇒ 规格要的「bytes of fact entries per graph version, from the fact store's own counter」今天读不出来（需改代码 + 构建）。
2. **`leaks` 未修**：规格 L141 明写 R2 探针 **Blocked by: leaks**，而 R3「same run」用的就是那个探针。
3. **探针形状未改**：`benchmarks/cc/probes/v1_version_live.cml` 需按规格改成 `import { with_grad } from vjp` 且循环里 `f->opt::cse->with_grad`。
- **不占窗**：三件齐了之后 R3 与 R2 同一次跑，不另开窗口。

## 四、顺带的两处更名/更正

- 主机名更正：真实主机名 **`KOGLER-WORKSTATION`**；`prelim` 的 meta 与我先前 M7 meta 写的是截断的 `KOGLER-WORKSTAT`。M7 meta 已改并加一行说明。
  - 新 `D:\Temp\rq1m7\perf-matrix.meta.json` sha256 **`0edd0b815cd123671d41a47d6ec0e6ddaea61e25f41558ee3204bb03ccf88e34`**；`perf-sizes.csv` 与 `perf-matrix-ci.csv` 未变（sha 同前）。
  - 读数枝 `readings/rq1-m7` 新增一笔 `6cb9bc24738b906d8a452d2808bf6cad851555b1`（`facts.mjs` 记 `host` + 一行截断说明），过程自检干净。
- 车枝 `dm/core-edges-autodiff-cycle` 仍 `6b2f4af808`、`dirty=0`；三张读数枝（`readings/n2-corpus`、`readings/rq3-quant`、`readings/rq1-m7`）都未推。

## 五、一句话汇总（可作报点结尾）

> `M6` 只差一个 15 分钟窗（cpp 两格；另四列量具不存在，`drivers-cpp-timed`）；`R1` 结论是「10^6 不可引、10²–10⁵ 可引（≈0.30 ms 平线、两 tier 无分离）」，今晚不重读；`R3` 因缺事实存储字节计数器 + `leaks` + 探针改形，`blocked`，不占窗。