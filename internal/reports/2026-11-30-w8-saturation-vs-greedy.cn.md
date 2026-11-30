# W8：等价饱和与贪心改写的对照（对齐版）

- 日期：2026-11-30
- 裁定：本文按 `D-1130-216` 第 ② 条重做；**上一版读数作废**（见 §0）。
- 尖：二进制取自 **`04bb6db2cc`**（`origin/integration` 在我重 build 时的尖），`Camel v0.2.49 (Build cde2af247764_archive/2026_11_30_oper_selection_278_g04bb6db2cc)`，`out/latest/bin/camel.exe` 构建于 2026-11-30 13:54–14:00（本机 `node scripts/build.js` **一次**，产物未进仓库）。本页每个读数都出自这个二进制；若定版那夜尖又前进，需按 §5.1 的命令重跑（见 §5.3）。
- 一句结论：**对齐之后（两路除改写那一步外遍完全相同），饱和与贪心落到同一张图上（节点/算子/边/环逐字段相同），图的大小没有收益；代价只有饱和 + 提取自身那 70–80 ms 的编译时间，端到端配对比值 1.00–1.26×（中位），另有 2/5 程序在 `rewrite::extract` 上直接失败（`PassInternalError`）。**

## 0 作废声明

上一版比的是 `std::opt`（贪心那条生产管道，内部反复跑到定点，含 inline/specialize）与 `std::cxx::saturate rewrite::extract`（饱和那条，没有那些遍）。两路**流水线不同**，比出来的是流水线的差，不是改写方式的差。旧数存档如下，**不再作为结论**：

| 程序 | 旧"贪心" `std::opt` 节点/算子 | 旧"饱和" 节点/算子 | 旧时间比 |
|---|---|---|---|
| spectral_norm | 619 / 318 | 提取失败 | — |
| p1_matmul_chain | 62 / 23 | 45 / 17 | 3.26× |
| p2_mlp_forward | 72 / 31 | 49 / 16 | 1.60× |
| p3_elementwise_chain | 53 / 19 | 36 / 13 | 20.05× |
| svm | 641 / 336 | 提取失败 | — |

## 1 口径（两路唯一的差别是改写那一步）

| 项 | 贪心那路 | 饱和那路 |
|---|---|---|
| ① 改写 | `std::cxx::algebra`（把 `src/stdlib/rules.cml` 的定律贪心地应用一次） | `std::cxx::saturate`（同一规则库饱和出等价写法）→ `rewrite::extract cost=rules::nodes`（选一种写法） |
| ② 其后 | **完全相同**：`std::cxx::inline std::cxx::fold std::cxx::cse std::cxx::dce` | **完全相同**：`std::cxx::inline std::cxx::fold std::cxx::cse std::cxx::dce` |
| ③ 跑 | `std::fvm` | `std::fvm` |

完整命令行：

```
# 贪心
camel P std::cxx::algebra std::cxx::inline std::cxx::fold std::cxx::cse std::cxx::dce std::fvm <参数>
# 饱和
camel P std::cxx::saturate rewrite::extract cost=rules::nodes \
      std::cxx::inline std::cxx::fold std::cxx::cse std::cxx::dce std::fvm <参数>
```

- 饱和 `rounds=6`、`strict=false`（声明默认）；提取**计入端到端时间**。
- 规则库、`.opencmlrc`、任何期望都没动。
- 图大小用 `std::stats` 的 `GRAPH_STATS`，两路同一口径各取一次（`… std::stats std::nop`，`std::nop` 不掉图，只把运行摘掉）。

## 2 环境与窗口

| 项 | 值 |
|---|---|
| CPU | Intel(R) Core(TM) i7-14700K，20 核 / 28 逻辑核 |
| OS | Windows 11 专业版 Insider Preview 10.0.26340 |
| 绑核 | 逻辑核 **24–27**（掩码 `0xF000000`），每个进程显式设置 |
| 优先级 | **High** |
| 电源计划 | **高性能**（GUID `8c5e7fda-e8bf-4a96-9a85-a6e23a8c635c`，计时前已是） |
| 重复 | 每格 **9 次**（另 1 次热身丢弃），两路**逐次交错**（同一 rep 内先贪心后饱和），比值取同一 rep 的一对 |
| 窗口 | **不独占**：`msedge`、`MsMpEng`（Defender）、`Everything` 常驻；每次运行前后采样的整机负载 **min 0% / 中位 23% / max 62%** |

**按硬口径：绝对时间一律"不可比"，本页只给同 rep 交错的配对比值。** 没有关浏览器、没有停 Defender（那是负责人的机器，按 `D-1130-216` 第 ③ 条：定版那夜的独占窗口由决策者去约）。

## 3 读数

### 3.1 图的大小（`GRAPH_STATS`，同一口径）

| 程序 | 贪心 节点 / 算子 / 边 | 饱和 节点 / 算子 / 边 | 两张图 |
|---|---|---|---|
| `spectral_norm` | 415 / 208 / 601 | **提取失败** | —— |
| `p1_matmul_chain` | 45 / 17 / 57 | 45 / 17 / 57 | **逐字段相同** |
| `p2_mlp_forward` | 55 / 25 / 80 | 55 / 25 / 80 | **逐字段相同** |
| `p3_elementwise_chain` | 36 / 13 / 39 | 36 / 13 / 39 | **逐字段相同** |
| `svm` | 115 / 51 / 183 | **提取失败** | —— |

"逐字段相同"指整条 `GRAPH_STATS` 行（`graphs/nodes/edges/opers/direct_calls/indirect_calls/closures/branches/loops/eaches/bytes/specializations`）完全相同，不是只比节点数。明细见 CSV 的 `graph_identical_to_other_road` 列。

### 3.2 端到端（含饱和与提取，含整次进程启动）

| 程序 | 贪心 中位 [IQR] ms | 饱和 中位 [IQR] ms | 配对比值 中位 [IQR] | 退出码 贪心/饱和 |
|---|---|---|---|---|
| `spectral_norm` | 3625.0 [3616.1, 3636.1] | **失败** 273.1 [269.7, 281.4] | —— | 0 / 1 |
| `p1_matmul_chain` | 707.7 [705.5, 729.0] | 891.2 [814.5, 939.2] | **1.20** [1.10, 1.30] | 0 / 0 |
| `p2_mlp_forward` | 286.5 [281.6, 293.0] | 357.2 [353.0, 358.9] | **1.20** [1.20, 1.20] | 0 / 0 |
| `p3_elementwise_chain` | 5268.7 [5260.9, 5304.5] | 5420.4 [5386.1, 5429.1] | **1.00** [1.00, 1.00] | 0 / 0 |
| `svm` | 231.4 [229.4, 235.1] | **失败** 283.6 [281.6, 348.7] | —— | 0 / 1 |

失败两例照实记失败，没有为了凑比值跳过，也没有调上限。

### 3.3 判据①：两路输出逐值相同

- `p1` / `p2` / `p3`：**stdout 逐字节相同**（末行分别是 `671088640000000.000000`、`6926057472000.000000`、`22400000000.000000`，同一路 9 次运行的 stdout 哈希同一串）。
- `spectral_norm` / `svm`：饱和那路**没有输出**，`rewrite::extract` 抛 `RuntimeDiag::PassInternalError`（`sync chain forks at node … (kind 11) … lies on a cycle of inputs`）。这是缺陷证据，见 §4，已按裁定交给 `lane-ssa-residue`，本页不修。

### 3.4 代价分解：贵在哪一段（把运行摘掉，只留解析/编译与各遍）

| 程序 | 解析+编译 | + 贪心那路的遍 | + 饱和与提取那一路的遍 | 饱和 − 贪心 |
|---|---|---|---|---|
| `p1_matmul_chain` | 56.3 | 209.3 | 280.0 | **+70.7** |
| `p2_mlp_forward` | 55.2 | 205.9 | 287.7 | **+81.8** |
| `p3_elementwise_chain` | 59.8 | 226.6 | 303.1 | **+76.5** |
| `spectral_norm` | 85.2 | 235.9 | 284.0（提取即失败） | +48.1 |
| `svm` | 60.7 | 223.2 | 287.4（提取即失败） | +64.2 |

### 3.5 慢在哪一段

- **运行期：不慢。** 三张图逐字段相同，`p3` 两路 5268.7 / 5420.4 ms（比值 1.00），`p1` 707.7 / 891.2（1.20）——差异量级与 §3.4 的编译期差一致，说明差的是**编译期的饱和 + 提取**，不是跑起来以后。
- **编译期：贵 70–80 ms（约 +35% 的遍耗时）。** 与 `std::opt` 相比则相反：`std::opt` 的图更大（`p1` 62 节点、`p2` 72 节点、`p3` 53 节点）却快得多（同一个二进制上重测三次取中位：`p1` 140 ms、`p2` 131 ms、`p3` 151 ms，而本页对齐后的贪心那路是 707.7 / 286.5 / 5268.7 ms）。原因不在饱和，而在**这组命名遍拼不回 `std::opt`**：`std::opt` 内部反复跑到定点并在那一轮里把调用特化掉，`std::cxx::inline std::cxx::fold std::cxx::cse std::cxx::dce`（连排 4 轮也一样）留下的图仍带 1 个 `indirect_call`（两路的图都是 `indirect_calls=1`、`loops=1`），运行期每轮走间接调用。**这是另一个面，本页只记读数，不追**。

## 4 缺陷证据：`rewrite::extract` 在带同步链的图上造坏图

`rewrite::extract` 在这两个程序上失败；`cost=rules::nodes` 与 `cost=rules::default` **两种都失败**，所以不是 cost 函数选错，是提取本身在带 sync 链的图上产出了破坏边不变量的图。两条最小复现（构建机上以 `04bb6db2cc` 的二进制验证，均 ≤30 行）：

### 4.1 `spectral_norm` 的最小复现（4 行）

```camel
func main() sync {
    var a: float[] = (0 .. 4)->map<func (i: int) => float { 1.0 }>
    var b: float[] = (0 .. 4)->map<func (i: int) => float { 2.0 }>
}
```

```
$ camel repro.cml std::cxx::saturate rewrite::extract cost=rules::nodes std::nop
error[RuntimeDiag::PassInternalError]: Pass 'rewrite::extract cost=rules::nodes' failed with an
internal error: Runtime graph 'main' breaks its edge invariants (2 violation(s)):
  graph 'main': sync chain forks at node 6 (kind 11): statements 8, 17 follow it, and a block's
    statements are one chain (docs/design/effects/edges.cn.md 5.3)
  graph 'main' node 6 (11): lies on a cycle of inputs: 6(11) <- 8(10) <- 6.
```

与原始 `spectral_norm`（`statements 8, 16, 24`）同一个形状：**同一个 sync 结点、同一 kind 11、同一条 cycle**，只是消费者语句少了一两条。

**已排除的形状**（都实测通过、不触发）：单个 `(range)->map` 物化；物化 + 字面量数组；两条物化但**不在** `sync` 里；`sync` 里两个 `loop`；`sync` 里嵌套 `loop`；`sync` 里的标量累加循环；`sync` 里**单个**数组的循环写入；`sync` 里字面量数组 + 循环读取。触发的必要形状是：**`sync` 块里 ≥ 两次 `(range)->map<closure>` 的数组物化**（正文用不用它们都一样）。

### 4.2 `svm` 的最小复现（25 行）

```camel
import { matmul, ones, zeros, show, shape, concat, reshape, transpose } from tensor

func svm_train(X: f32[...], y: f32[...], lr: float, epochs: int) => f32[...] sync {
    let m = shape(X)[0]
    let n = shape(X)[1]
    let X_bias = concat<1>(X, ones::<f32>([m, 1]))
    let y_col = reshape<[m, 1]>(((y * 2.0) - 1.0))
    let w0 = zeros::<f32>([n + 1, 1])
    func epoch(k: int, w: f32[...]) => f32[...] sync {
        if (k >= epochs) then {
            return w
        } else sync {
            let margins = (y_col * matmul(X_bias, w))
            let grad = matmul(transpose(X_bias), margins)
            let step = (grad * f32(1.0 / float(m)))
            return epoch(k + 1, w - (step * f32(lr)))
        }
    }
    return epoch(0, w0)
}

func main() sync {
    let X1: f32[][] = [[1.0, 2.0], [2.0, 3.0]]
    let y1: f32[] = [0.0, 1.0]
    show(svm_train(concat<0>(X1, X1), concat<0>(y1, y1), 0.01, 3))
}
```

```
$ camel repro.cml std::cxx::saturate rewrite::extract cost=rules::nodes std::nop
error[RuntimeDiag::PassInternalError]: Pass 'rewrite::extract cost=rules::nodes' failed with an
internal error: Runtime graph 'svm_train' breaks its edge invariants (2 violation(s)):
  graph 'svm_train': sync chain forks at node 4 (kind 11): statements 6, 9 follow it, and a
    block's statements are one chain (docs/design/effects/edges.cn.md 5.3)
  graph 'svm_train' node 4 (11): lies on a cycle of inputs: 4(11) <- 6(11) <- 4.
```

与原始 `svm`（`svm_train`，`node 5`，`statements 7, 10`）同一个形状，只少了正文里的几条张量运算。**已排除**（都实测通过）：函数级 `sync` + 两个 `loop`；`sync` 里 `zeros`/`ones` 物化后直接相加；无张量运算的嵌套递归；`zeros`/`ones` + 嵌套递归但循环体只有加法。触发需要**函数级 `sync` + 嵌套 `sync` 递归函数 + 张量物化（`zeros`/`ones`/`concat`/`reshape`）与矩阵乘**。

两条最小复现在 `std::fvm` 下都跑得通（`repro-extract-sync-fork-nested.cml` 打印 `[[0.0], [0.0], [0.0]]`），只在饱和那路失败；两者在 `cost=rules::nodes` 与 `cost=rules::default` 下**都**失败。

文件（本页同枝的 `internal/reports/w8-instruments/`）：

- `repro-extract-sync-fork-main.cml`（4 行，`spectral_norm` 形状）
- `repro-extract-sync-fork-nested.cml`（25 行，`svm` 形状）

建议回归用例的判据：这两条命令**不再**报 `PassInternalError`，且程序能跑完（两条现在用 `std::fvm` 都跑得通，只有饱和那条路失败）。本页不把它们放进 `test/cases/`：那要动 `ast_hashes.txt` 与 `coverage-table.json`，属回归用例那一条面（`lane-ssa-residue`）。

## 5 复现与数据

### 5.1 程序

| id | 文件 | 参数 |
|---|---|---|
| `spectral_norm` | `benchmarks/rq1/spectral-norm/model.cml` | `--arg n=700` |
| `p1_matmul_chain` | `internal/reports/w8-instruments/p1_matmul_chain.cml` | `--arg n=320 --arg rounds=200` |
| `p2_mlp_forward` | `internal/reports/w8-instruments/p2_mlp_forward.cml` | `--arg n=128 --arg rounds=200` |
| `p3_elementwise_chain` | `internal/reports/w8-instruments/p3_elementwise_chain.cml` | `--arg n=1000000 --arg rounds=1600` |
| `svm` | `test/cases/modules/nn/svm.cml` | 无 |

### 5.2 数据

- `w8-saturation-readings-2026-11-30.csv`：每程序 × 每路一行（节点/算子/边/环/间接调用、端到端中位与 IQR、配对比值、退出码、遍耗时、基准耗时、输出、首条 stderr）。
- `w8-saturation-raw-2026-11-30.csv`：250 行逐次读数（`end_to_end` 与 `passes_only` 两组，含每次运行前后的整机负载与 stdout 哈希）。

### 5.3 尖的说明

二进制构建于 `04bb6db2cc`。我逐次运行的二进制版本行都是 `…_g04bb6db2cc`。若定版那夜尖又前进，需按同样口径重 build 重跑；在此之前本页读数对应的是 `04bb6db2cc`。

## 6 本页没做的事

- 没有修 `rewrite::extract`，没有调 `rounds` 上限，没有换程序凑比值（`D-1130-216` 第 ①③ 条）。
- 没有关浏览器、没有停 Defender（`D-1130-216` 第 ③ 条）。
- 没有把"对齐管道比 `std::opt` 慢"归因到饱和：§3.5 只记读数与一个已排除项（命名遍拼不回 `std::opt`），归因是另一条面。
- 没有动规则库、`.opencmlrc`、任何期望。
