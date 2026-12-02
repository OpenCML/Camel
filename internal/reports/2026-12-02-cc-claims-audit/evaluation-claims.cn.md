# CC 论文评估章节（05-evaluation.tex）断言证据审计

审计对象：`ccpaper/05-evaluation.tex`，以及它引入的 tab-perf-matrix、tab-libraries、fig-local-rewrite、supplement。
只读。核对时间 2026-12-02。核对的树：`decision-tools/work-tree`（Camel，tip 约 `1e74c85176`）与 `Camel-Archive origin/main`。

状态四种：HAS-READING / HARNESS-ONLY / NO-HARNESS / GAP。
"prelim" 指 `window=prelim-not-quiet` 或旧树读数；"final" 指冻结夜净窗读数（目前一个都还没有）。
路径简写：`P/` = `internal/reports/cc-prelim/`，`R/` = `internal/reports/`，`A/` = Camel-Archive 的 `CC2027/eval/results/`。

已知事项（不再调查）：GPU/tiles 成熟度另审，目前只有 C2 前向上过设备；D 类 GEMM 将改为运行时加载 OpenBLAS，今天的读数都用自带内核；prl 归并排序约 5×（on time::timed）；主性能降级在冻结时换 SSA；N1/N4 将用 Lang 求导库与 onnx::run；C++ 对照改用 clang。

---

## 0 总览

条数不在此统计，以下表逐行状态与 §5 汇总为准。大意：

- 有读数且量级吻合：版本存活 44/5、500 程序（旧树 13 组）、ONNX 3732/135/59/2.4e-7（旧树）、94% 同构（旧树，自算）、N1 a/b/c 逐位一致、各配置输出一致、class D 三后端差 <1%。
- 有读数但与正文矛盾：机器 16 核、启动 41/95 ms、nvm 的 opt 2.1×、4.7× 行数、JAX 误差 2.5e-14。
- 多数其余只有程序与脚本，没有读数（HARNESS-ONLY）。

---

## 1 Setup

| # | 断言 | 状态 | 证据与来源 | 说明 |
|---|---|---|---|---|
| S1 | "16-core x86-64 + one GPU" | HAS-READING，**量级矛盾** | `P/*.meta.json` 的 machine_facts（prelim，12-02 只读查询）：i7-14700K，8P(16 线程)+12E=20 物理核 / 28 逻辑线程，RTX 4060 Ti 16GB；DEV-CHECKLIST B1 已承认要改 | 表注 "std::prl: runs on 16 threads" 同样不符：默认池 28 线程，perf-cores 用 -t 1..16，MLP 页用 -t 16/20 |
| S2 | "medians of ten interleaved runs" | **GAP**（协议对不上） | perf-matrix.meta：reps=3，取中位；crosslang-timing.mjs：1 次丢弃 + 5 次计时，轮转顺序；MLP 页：4 次丢第 1 次；perf-startup：每格 3 次 | 十次不是任何现有仪器的口径。a1 的 nvm 在 n=42 上一格 260.3 s（`R/2026-12-01-paper-readings-ledger` 行 8 引 overnight §4），十次也不可行。B2 说"按定版夜协议写"，但正文现在写死了十 |
| S3 | peers：CPython / Node / g++（现 clang）各自用 perf_counter / hrtime / chrono | HARNESS-ONLY | `benchmarks/cc/paper-data/crosslang-timing.mjs`（三种时钟、轮转、超时记缺项）；`benchmarks/rq1/crosslang/manifest.toml`。`P/perf-matrix.csv` 的 cpython/node/gxx 三列全空；crosslang README 写明"这里没有计时" | 覆盖范围见 R2、R3：集合只有 6 个程序（awfy-queens/permute/sieve/mandelbrot、clbg-nbody/spectralnorm）；Node 只有 4 个 AWFY 程序；fib、binary-trees 没有任何对照语言实现 |
| S4 | `time::timed` 返回结果与整数纳秒 | HAS-READING | `src/stdlib/time.cml:44`（`#op('time:timed')`），所有读数驱动在用 | 无问题 |

---

## 2 RQ1

| # | 断言 | 状态 | 证据与来源 | 说明 |
|---|---|---|---|---|
| R1 | perf-matrix 全部格子 | HAS-READING（部分）+ HARNESS-ONLY（其余） | `P/perf-matrix.csv`（prelim，tree `db6b366e65`，工作站，绑核 2,3，reps=3，12 程序 × fvm/jit/prl/cpp 纯运行）。空：nvm_s、nvm_opt、全部 opt 列、cpython/node/gxx、C3、D1–D3、tensor_peer | nvm 在另一棵树 `0e3220272705` 上读（八格 nvm_s/nvm_opt），不与本文件混。A1 fvm 30.4 s / jit 0.95 / prl 30.8 / cpp 0.60 |
| R1a | **矩阵定义本身的缺口**：每格是"对 nvm 同工作量的加速比" | **GAP** | ledger 行 8：nvm 行只能降档（a1 n=32、a3 n=12），段 1 的 fvm/jit/cpp/prl 是 n=42；`nvm 列不得与其它后端列直接作比值`；a1 nvm n=42 一格 260.3 s | 正文"first column gives absolute nvm times such as 12.4 s for fib"与此矛盾。要么所有后端降到 nvm 能承受的 n，要么 nvm 在同 n 上跑（每格 260 s 量级，冻结夜预算外）。不解决，表头"over nvm"无法成立 |
| R2 | class A：fvm+opt 比 nvm 快 5.0×，CPython 5.2× | HARNESS-ONLY | opt 列空；CPython 列空。旁证（跨树，台账禁止相除，仅作量级）：a1 nvm 260.3 s（`0e3220272705`）对 fvm 30.4 s（`db6b366e65`）≈ 8.6×，已高于 5.0× | CPython 对照只覆盖 class A 里的 queens、permute（manifest）；fib、binary-trees 没有 CPython 实现，"CPython 5.2×"对 class A 只有半数程序可测 |
| R3 | class B：jit 21× 对 Node 24× | **GAP** | `P/perf-matrix.csv`：B2 NBody fvm 25.95 / jit 25.74 s，B3 spectral-norm 17.0 / 13.8，B4 Sieve 0.947 / 0.943——**jit 与 fvm 在 3/4 个 class B 程序上无差别**；只有 B1 Mandelbrot 3.35 → 0.748（4.5×）。Node 只有 mandelbrot、sieve 两个 class B 程序（nbody、spectral-norm 的 CLBG 没有 JS 页） | "std::jit leads on class B ... repays its 95 ms start-up"在现有读数下不成立：jit 对 fvm 的赢面几乎只在 Mandelbrot。要么 jit 对热标量循环的能力还要补，要么正文改窄 |
| R4 | std::cpp 42× 对 g++/clang C++ 46×（A、B 类） | HAS-READING（部分，量级待比） | `P/perf-matrix.csv` cpp 列 12 格有值（prelim，仅生成程序的运行，编译 1.5–1.6 s 另列）。cpp/fvm：A1 50×、A3 16×、B1 26×、B3 59×、C 各格 6–57×，但 **B4 Sieve cpp 1.887 s 慢于 fvm 0.947 s** | 对 nvm 的 42× 不可算（nvm 空）。g++→clang 重测（已知）。手写 C++ 对照列（gxx）空。B4 为何 cpp 慢（疑似 per-run 固定开销）需在正文或补充里解释 |
| R5a | class D 各策略在大矩阵上与 nvm 差 1.0–1.15× | HAS-READING | `R/2026-12-02-perf-e-size-window.cn.md`（ledger 行 4，树 `865178d7ea`，04:41–04:51，绑核 0–15）：n=1024 三后端最小值 35.72 / 35.68 / 35.36 s，差 <1%，页内已写"三后端不可区分" | 支持"within 1.15×"，但 `std::cpp` 拒绝张量图（页 `:28`，cpp 列不跑），"every strategy"应写成"nvm/fvm/jit/prl"。台账不许据此排序，但"不超过 1.15×"可以引 |
| R5b | class D"接近 NumPy 与 eager PyTorch" | **GAP**（在 OpenBLAS 之前） | `R/2026-12-02-mlp-five-segments` 与 `R/2026-12-02-mlp-thread-window`（prelim，未静窗，自带 blocked GEMM）：n=1024 单线程 Lang 21.3 s 对 torch 15.3 s（慢约 1.4×，torch 81% 时间在 aten::mm/MKL）；n=1024 多线程 Lang -t16 加速 1.19–2.9×，torch 16 线程 2.74×，同窗比 6.9×（旧写法）；n=64 Lang 快 2.9×。D2 NumPy 对照 `image-pipeline.numpy.py` 已写，无读数 | 已知：定版改 OpenBLAS，单线程差距预计缩小；但多线程 Lang 的并行只在 GEMM 内部，扩展性低于 torch+MKL。原文"close to"到底成不成立，要等 OpenBLAS 终读。D2（图像流水线）、D1/D3 的 torch 对照格才有数 |
| R6 | 启动：fvm 41 ms、jit 95 ms、cpp 编译 2.9 s | HAS-READING，**量级矛盾** | `P/perf-startup.csv`（prelim，tree `28d89986de`，工作站，check 尺寸，12 程序 × 3 次中位，整进程墙钟 − main 体）：nvm 26.05 / fvm 25.9 / jit 26.1 / prl 31.9 ms；**带 std::opt 141–161 ms**；cpp 2397 ms（g++，三段之和）| jit 的启动与 fvm 相同（~26 ms），不是 95 ms；"fvm 41 ms"也对不上。g++ 数作废待 clang 重测（DEV-CHECKLIST §五）。旧 4.2/4.4 ms（`ledger` 行 6b）与 1381 ms（行 6）的口径已被台账作废 |
| R7 | std::opt 加速：nvm 2.1×、fvm 1.61×、jit 1.12×、cpp 1.04×、D 1.01× | HARNESS-ONLY；**nvm 2.1× 与现有读数矛盾** | opt 列全空（`P/perf-matrix.meta.json`："the sweep ran the plain run only"）。唯一读数 `R/2026-12-02-paper-window-perf-matrix-nvm`（ledger 行 3，`0e3220272705`）：八格 nvm_s/nvm_opt = 0.944 / 1.195 / 0.983 / 1.444，页内明写"2.1× 不成立"，且 opt 格是预算受限的 opt（`OptimizationStoppedShort`、growth_budget 4096、非不动点）| 要得到正文那种"opt 值 1.04–2.1×"的读数，需要修好 opt 的预算受限问题，或在正文里承认 opt 有时不赚。另见 Q6：热函数读数里整程序 opt 能到 fvm 6.2×、nvm 4.2×（构建机，不可引），说明收益强烈依赖程序 |
| R8 | prl 在 class C 领先 | HAS-READING（部分，混合） | `P/perf-cores.csv`（prelim，tree `0e3220272705`，prl -t 1…16，5 次中位）：C1 25.3→10.0 s（2.5×）、C2 303→81（3.7×）、C3 70.7→24.5（2.9×）、C4 366→178（2.06×，4 核后平）、C0 平（并行度为 1，符合预期）。perf-matrix 里 prl 在 -t2 的 A/C 格多半不优于 fvm（C1 prl 46.3 对 fvm 21.1 s） | prl 的 GC 污染缺陷（13/20 对、4 错值、1 SIGSEGV）读数不可用于结论（meta 原话）。归并排序 5× 已知，不重述 |
| R9 | 提交代价（10²–10⁶，选择性 vs 全检查） | HAS-READING（10²–10⁵）+ HARNESS-ONLY（10⁶）；**"全检查更贵"可能是空的** | `P/runtime-cost.csv` 行 1–2（prelim，树 `0e3220272705`，二进制 `243c52618bbb34f8`，06:24:23–37）：tiered 302–313 µs，all 299–304 µs，两者全规模无分离（差 −0.7…−2.8%，方向不一致），**cost 是 ≈0.30 ms 的平线**。10⁶：`e8-commit-cost.mjs --sizes 1000000 --reps 5`，但 10⁶ 时建程序约 1410 s（压倒提交的 18 s）| `R/2026-12-02-paper-window-commit-cost` 零节：`--commit-check all` 是否真检查了所有已提交的图"尚未核实"（缺计数器）。若不核实，"selective 对 full"的比较可能比的是两个同样便宜的路径。10⁶ 也要专门预算 |
| R10 | 版本存活：10⁴ 轮 opt::cse + with_grad，最多 ? 个版本存活 | HAS-READING | `P/runtime-cost.csv` 行 3（prelim 计数，tree `28d89986de`，build host）：graph_versions_max=44，final=44，graph_programs_max/final=5，graph_collections=19，graph_sweep_ms=122.2；DEV-CHECKLIST B3：10⁵ 轮同样 44/5；不可达版本到 64 MB 阈值才回收，10⁴ 轮时 10,044 个版本同时在、18.9 MB | 正文要写成 "reachable set stays at 44; unreachable reclaimed at the graph-space threshold"，不能写"至多 44 个版本 alive" |
| R11 | 新版本首次执行成本，大部分为编字节码 | HARNESS-ONLY | `std::profile` 的 exec:plan 与 fvm:bytecode 两行已落地；程序 `benchmarks/cc/probes/v1_version_live.cml`；行 4 读数缺（待静窗）。旧预读（DESIGN §16）：约 3 ms/版本，12000 个版本合计约 36 s | 方向与"主要是编字节码"一致，没有定版数 |
| R12 | 训练程序里 `loss->opt::cse->with_grad` 占一步与全程的 ? | HARNESS-ONLY | `benchmarks/cc/paper-data/train-timed.cml`；`P/runtime-cost.csv` 行 5 缺 | — |
| R13 | 编译器占 RQ1 程序一次完整运行的 ?–? | **NO-HARNESS**（按定义） | `P/runtime-cost.meta.json`："std::profile does not print a front-end stage line yet, so the reading cannot be taken in any window" | startup 列（整进程 − main 体）已含编译器+遍+提交+退出，可以退而求其次改写为"启动占比"；若坚持"编译器"一项要补仪器 |
| R14 | 500 个生成程序、13 组、除 2 组外第一个不一致前缀点名一个遍 | HARNESS-ONLY（新）+ HAS-READING（旧树） | 工具：`test/tools/e9diff/e9diff.py run --matrix full --n 500`（500 种子 × 99 格，约 1 小时），排冻结夜。旧读数：`A/29ea0a011/e9_summary.json`（prelim，旧树）：500 程序，486 进矩阵，54 个程序至少一格坏，13 组根因（archive e3-summary）| 13 组是历史数。tip 上当前钉住 35 个用例、68 项全绿（`R/2026-12-01-hot-function-retraction` §四）；在 tip 上重跑后组数大概率变化，"13 / 2"这两个数要等冻结夜读数再填。"11 个约简程序"不写（reread-plan §一.3）|
| R15 | 60 个无效注入全被拒；40 个改含义的注入全被差分找出 | **NO-HARNESS**（计数）| `P/stage-faults-injected.csv`：13 行（10 无效 + 3 改含义），`injected` 列全空，meta 说"the reading counts shapes and verdicts, not repeats"；prelim `summary-C-stage-faults`：class-1 五个靠仓库自带注入遍，class-2 三个自己注入、两个"没试，有结构原因"；n=100 洪水注入因生成器程序被前端拒而为 0 | 60/40 在仓库里没有注入器或生成器可以产生。要么新写一个注入驱动（对每个注入形状变化 N 次），要么正文改成"十类无效形状全部被拒、三类改含义形状全部被差分找出"（现有 13 形状的结论，量级也更小，更诚实）|
| R16 | RQ1 Answer：提交、版本管理、首次执行、程序内遍共占运行时间 ? | HARNESS-ONLY | R9–R12 全部读数之和 | 依赖 R12/R13 |

---

## 3 RQ2

| # | 断言 | 状态 | 证据与来源 | 说明 |
|---|---|---|---|---|
| Q1 | 训练程序 fvm 397 s；`jit::compile` 把标量部分 96 s → 11 s | HARNESS-ONLY + **GAP**（规模与效果）| 仪器：`benchmarks/rq2/ablation.py`、`four_stage.cml`、`four_stage_check.py`、`make_data.py`。`P/local-rewrite.csv` **全部空**（meta："the RQ2 ablation itself has no reading in this tree yet"）。已有读数在玩具规模：`R/2026-12-01-h2-row-reading`（prelim，工作站 12-01 干净窗口，绑核 2，High，verdict=ok）C0 的 read/scalar/train/eval 各约 57–93 ms，**总计亚秒级**，对正文 397 s 差三个数量级。C1（`#jit` 在 scalar）：scalar 59.4 / 88.9 / 69.0 / 63.7 ms 对 C0 57.7 / 57.5 / 66.0 / 68.8 ms，**没有可测增益** | 正文 96→11 s（8.7×）要求标量特征部分 ≥ 25% 的总时间且 jit 真有 8.7× 的增益。现在的仪器（256 样本、16 特征、200 步）既没有那个规模，也没有显示出增益。要么放大标量部分的规模并确认 jit 对其有效（呼应 R3：jit 对 3/4 的 class B 程序无效），要么改正文 |
| Q2 | `tiles::compile` 张量算子 251 s → 19 s，设备传输 +2.4 s | HARNESS-ONLY；GPU 已知 | `R/2026-12-01-n1-training-chain` c：C2 在主机上跑（构建机无 CUDA）；`P/local-rewrite.meta.json` machine_facts：工作站 RTX 4060 Ti 在；DEV-CHECKLIST §六：#gpu 反向上设备 12-02 才开工，今天只有前向在 GPU | 已知（GPU 另审）。要补一句：251→19 s 若反向仍在主机，则只会有前向那一半的收益；需要 tiles-backward 落地 |
| Q3 | ONNX Runtime 评估：推理 38 s → 9 s，交接 0.2 s | HARNESS-ONLY | `onnx::run` 已在 `src/stdlib/onnx.cml:119`，开发已核"CreateTensorWithDataAsOrtValue"零拷贝；现有 C3 读数是 Python 驱动的 ORT（`h2-row-reading` §五：C3 247.5 ms，含导出，logits 与 C0 逐位一致）；程序内 `onnx::run` 的计时读数尚无 | 已知：N1/N4 会改用 onnx::run |
| Q4 | 整程序 397 s → 54 s（7.4×），累加消融各自只缩目标段 | HARNESS-ONLY | 同 Q1–Q3 | 7.4× 是 mock 的乘积；任何一级不到位，这个数都不能写 |
| Q5 | 各配置输出一致（精确一致 / 浮点在声明容差内） | HAS-READING | `h2-row-reading` §四：params、logits 对 C0 `same`、max abs 0.0（C1 四轮 reuse=1 refused=0 jit_exec=yes）；C2、C3 同窗对 C0 逐值一致；`R/2026-12-01-n1-training-chain` b/c 同。prelim，12-01 工作站净窗（H2 行）与构建机 a238be3135 | 量级吻合（精确一致）。C2 当时在主机上跑 |
| Q6 | `std::jit` 自动选择：未打标程序 342 s，标量只降到 41 s | HARNESS-ONLY | `ablation.py` 的 C1 配置（`std::macro std::jit`，无标签）；无读数 | 与 R3 联系：自动 jit 对 3/4 的标量程序无增益，41 s（比显式 11 s 慢 3.7×）这个量级现在无法验证，也无法排除 |
| Q7 | HotSpot：#gpu 模板 188 s → 27 s，传输 3 s | **NO-HARNESS** | 仓库内没有 HotSpot 程序（`benchmarks/` 无 hotspot/rodinia；只有 `compile/hotspots.py` 是另一回事）。DESIGN §11：待办 "移植 HotSpot"；DESIGN §13 待办 "tiles::compile 能否编译二维模板计算（HotSpot 需要）" 未结 | 既要移植，还要先验证 tiles 能编二维模板。冻结前能否完成不明，建议同时准备降级句 |
| Q8 | 局部优化原始时间：`hot->opt::fold->opt::cse->opt::inline->opt::dce`；fvm/nvm 上 unopt / whole / hot 三个时间 | HARNESS-ONLY；**现有读数方向反了（GAP）** | 程序 `benchmarks/cc/hot/*`（`run_hot.sh`，a1/a3/a4/a5 的 plain/whole/hotstages）。`R/2026-12-01-hot-function-retraction`（prelim，构建机 load 22.8–25.3，非独占，tree `f4eb960813`）：fvm plain 133.2 ms / whole 72.4（优化）或 109.3（执行）/ hotstages 155.2；nvm plain 596 / whole 70.8 或 484.8 / hotstages 671——**局部优化的程序比不优化还慢**，旧 86%/101% 已撤回 | 在 tip 上"只优化热函数"不比整个不优化快；`D-1201-107` 新口径要在工作站重测。若重测仍如此，正文的 hot 一线要改写成"局部链路的收益依赖于整程序 opt 的收益是否被预算限制"，或换一个整程序 opt 确实贵的程序 |
| Q9 | 程序内链的时间对整程序 `std::opt` 的时间（"?" 对 "?"）| HARNESS-ONLY | 同 Q8 的 phase 表（`phase_ms.mjs`） | — |
| Q10 | N3：同构 ? / ? 函数，结果一致 ? / ? 程序 | **NO-HARNESS** | 仓库内没有 N3 的程序或脚本（`benchmarks/` 与 `test/tools` 无命中；只有 `internal/plans/2026-12-02-cc-paper-checklist` 第 13 项与 `18-to-06` 里的一行描述）。依赖：程序内 `std::run`（`a15116a2e4`，已落地）、jgir 导出丢循环状态端口（C11，在修，影响同构判定）| 同构比较可借 E3 的 `compareGirDotIsomorphic`/`cml_roundtrip.py`，但"命令行 std::opt 对程序内 std::opt"的驱动要新写 |

---

## 4 RQ3 与 Threats

| # | 断言 | 状态 | 证据与来源 | 说明 |
|---|---|---|---|---|
| L1 | 优化器 94% 的函数 DOT 同构 | HAS-READING（旧树，prelim） | `A/29ea0a011/summary.md`（旧树 29ea0a011，corpus `opt`）：函数级同构 fold 514/586、cse 558/586、dce 585/586、saturate 872/872（plain），after_inline 为 463/488/582/1062；**自算**四遍合计约 94.0%（plain+after_inline，5124/5450）。tip：`P/rewrite-native.csv` same_graph_pct fold 87.74 / cse 96.01 / dce 100.0 / inline 85.27 | 量级吻合。台账要求 DOT 与 canonical 检查分别报（N6）：旧树 DOT"同构"里有 cse 10/fold 4 个 canonical 判 unequal，94% 要注明是 DOT 口径 |
| L2 | 优化后程序运行差在 2% 以内 | HARNESS-ONLY | `P/rewrite-native.csv` 的 run_ratio 列空；`P/rewrite-native-timing-recipe.cn.md` 给了配方 | — |
| L3 | Lang 库行数少 4.7× | HAS-READING，**量级矛盾** | 旧树 `A/29ea0a011/summary.md`：Lang 134（cse 57 + dce 26 + fold 47 + saturate 4）对 C++ 617（102 + 81 + 423 + 11）≈ 4.6×。tip `P/rewrite-native.csv`（prelim）：fold 52/323、cse 131/120、dce 28/79、inline 87/1328；不含 inline 的三遍合计 211 对 522 = 2.5×；DEV-CHECKLIST C8 的"按函数计"Lang 211 对 C++ 655 ≈ **3.1×**；cse 一项 **Lang 比 C++ 更长**（131 对 120）| 正文 4.7× 来自旧树，tip 上同口径约 2.5–3.1×；含 inline 则 6.2×。要选定并写明哪几个遍；fold 的 407→456 行（ledger 行 1b，只许写 407→456）是另一个量 |
| L4 | Lang 比 C++ 慢 4.1–7.4× | HARNESS-ONLY | `P/rewrite-native.csv` 的 time_ratio 空；配方存在 | 旁证：fold 在 20001 对 10001 档耗时 3.14× 伸缩（ledger 行 1，判据 2.5× 未达，可引·条件），说明 Lang fold 有超线性项；4.1–7.4× 现在没有读数 |
| L5 | class D：贪心去 18% 节点、1.06×；饱和去 27%、1.14×；饱和每程序 0.4–1.2 s | **GAP** | `R/2026-12-02-paper-window-rewrite-eqsat`（prelim，构建机计数）：p1/p2/p3 的贪心与饱和得到**逐项相同的图**（节点 45/55/36，cost 0.978/1.100/0.947，12 项 GRAPH_STATS 全等）；spectral_norm、svm 的饱和路在 `rewrite::extract` 内部错（"sync chain forks"），未测；贪心 cost 比 spectral_norm 1.995（节点反而翻倍）。`P/rewrite-eqsat.csv` 时间列全"待静窗"。`P/libraries.csv`：优化器饱和端到端 1.00–1.26× 慢于贪心（旧树 04bb6db2cc）。DEV-CHECKLIST D8 标"待定" | 三个测得的程序里饱和 = 贪心；"节点 −18% / −27%、加速 1.06 / 1.14×"没有任何支持，而且这些程序不是 class D 的 D1–D3。要么找到饱和确实赢的程序（还要修 extract 错误），要么按 D8 把这段改写成"两条路径结果一致、饱和更贵" |
| L6 | 三个手写程序（含数据相关轮数的循环）：梯度对中心差分 3.1e-9、对 JAX 2.5e-14 | HAS-READING（旧），**2.5e-14 无出处，tip 的 JAX 是 7.2e-15** | 程序与检查器：`benchmarks/rq3/autodiff/{rnn_varlen,adaptive_ode,early_stop_train}.cml`、`check.py`、`jax_programs.py`。DEV-CHECKLIST C9 与 `hot-function-retraction` §四：3.1e-9 是旧记录，tip 重读在做；"2.5e-14 在归档里查不到出处"，tip 对应量 7.2e-15 | 现在的 `check.py` 通过判据是相对 1e-5 或绝对 1e-6，而正文给的是最大相对误差数值。冻结树重读后以读数为准，把 2.5e-14 改为实测值 |
| L7 | 以上梯度在 Lang 求导库路径上成立 | **GAP**（能力） | `P/libraries.csv`（prelim，旧树 ea778b18ec）：库对引擎在 20 个探针程序上 **9 个一致、10 个拒绝、1 个静默错**；`R/2026-12-02-vjp-migration-failures`：403 个 `.cml` 改导入后，autodiff* 五个计划仍有 145 条失败（缺规则 13、缺形状若干、数值不一致、断言）。DEV-CHECKLIST C10：两类静默错数（向量左乘矩阵的转置规则；以 with 传入被调函数的权重被当常数）没修好前不进任何读数 | 已知"N1/N4 将用 Lang 求导库"。能力缺口：被当常数的 with 权重正是 `step<p>`/`mlp<p>` 训练链的形状；10/20 拒绝里有没有数据相关循环要看冻结树。D6 规定冻结前删 C++ 引擎，若新路径落不了地，这一整套读数要退回引擎并明示 |
| L8 | 梯度代价是前向的 2.4–3.8×；残差内存是前向的 1.9× | HARNESS-ONLY；**内存定义不匹配** | `benchmarks/rq3/autodiff/timing.py`（梯度对前向的每轮比，Camel 与 JAX 同口径；"meant for the measurement host"，无读数）；残差：`check.py` 的 `rnn_residual.cml`，**比的是 Camel 残差字节对 `jax.vjp` 残差字节**，不是"前向内存" | 正文"residuals take 1.9× the forward memory"与量具的量不同；要么改口径，要么另写前向内存的读数 |
| L9 | N2 批处理：? 个程序，含循环轮数/分支不同的例子，一致且点名拒绝 ? 个 | **GAP**（能力）| `R/2026-12-01-n2-batching`（prelim，构建机，树 `8b023d4f2c`，不计时）：5 条探针全过；**但 `vmap` 的语义就是逐行调用**（`array.cml:419–425`，`range->map`），"把逐行换成一次 kernel 的批处理规则层没有实现"；P2（数据相关轮数）的 (iii) 真批处理记"无"。DEV-CHECKLIST D6：transforms 里的 vmap 是 854 行 C++ 遍历器，拒绝分支、调用和循环；reinterp+规则式批处理 12-02 才开工 | 今天"含循环/分支不同的批处理、与逐例一致"只有逐行语义（等于定义，恒等）而没有真批处理；和 Threats 里"批处理拒绝循环、分支与函数值调用"一句互相矛盾。dev-5 若在冻结前落地 reinterp 批处理，N2 才有意义；落不了地就按 DESIGN N7 的降级写："不得用 array::vmap 的逐行结果替代通用变换" |
| L10 | 量化：训练后权重的最大绝对误差 ? 在每元素界 s/2 内；网络输出误差 ?，分开报 | **NO-HARNESS**（权重一半）| N1 d（`R/2026-12-01-n1-training-chain` d）是三步玩具梯度得到 2×2 权重，`--arg` 绑定 + `std::opt` 特化 + `rewrite<[matmul_int8]>`；报的是**乘积输出**的逐元素误差 1.727e-2，**拿权重界 s/2=0.01833 比**（94.2%）。库只有 `rulesets/int8.cml` 7 行 1 条规则；`P/libraries.csv` 的量化只有 3 个 plan 条目通过，精度列"absent"。DEV-CHECKLIST D7：现有读数不支撑"训练好的网络、权重误差、输出误差分开"| 没有任何程序对训练程序的权重逐元素报量化误差；输出误差的读数有（玩具上），但被拿去比了权重的界，这一量级比较是错的。需要补 d，或把量化在正文里收窄成一个小例子（D7 待定）|
| L11 | ONNX：3732 个程序、导出 135、两侧均可运行 59、最大误差 2.4e-7 | HAS-READING（旧树，prelim）| `A/29ea0a011/summary.md` E6：3732 个程序，exported 135，agree 59（native_failed 28，not_mapped 47，ort_failed 1），max abs error 2.384e-07。tip：`P/libraries.csv`：onnx.plan 154 条中 148 通过，ort_core_slice 红（旧树 e871d115cf）| 量级吻合。tip 重读还要做（C9 标"旧数"）；脚本在归档（经 `camel-lanes` 容器跑），工作站上没有 docker |
| L12 | N1 链：? 次提交全部成功；cse 前后梯度差 ?；jit+tiles 训练对不开的差 ?；导出模型对基线差 ?；量化第二次运行界内 | HAS-READING（部分，prelim）| `R/2026-12-01-n1-training-chain`（构建机，tree `a238be3135`，不计时）：a 梯度 cse 前后相对误差 **0.0**（fvm、nvm，12 个元素）；b C1、C2 对 C0 的 params、logits 差 **0.0**；c ORT 对基线 **0.0**（Python 驱动）；d 玩具量化 1.727e-2（见 L10）。"没有任何一步被拒"是文字陈述，**没有提交计数** | "? commits"需要计数器。a 用的是 C++ 引擎的 with_grad，c 由 Python 驱动，正文 Threats 已写。N4（Lang opt::cse → Lang with_grad → onnx::model → 程序内 onnx::run）今天"从未串过"（DEV-CHECKLIST D1），预计首探后看断在哪步；主要风险：梯度图里有 ONNX 降级表未覆盖的算子；已知上下文不再展开 |
| L13 | N5 余图：std::macro → std::opt → std::run | HARNESS-ONLY | 命令行一半可测；程序内 `std::run` `a15116a2e4` 已落地；无读数 | 正文这一节没有直接引用 N5 数字，列出以防后补 |
| L14 | Threats：主降级不是目标 SSA 设计；C++ 快路径不测库版代价 | 已知 | DEV-CHECKLIST D3（SSA 冻结前成为唯一降级）、§六 | 冻结后要删 tab-implementations 的 Cell lowering 一行与此句 |

---

## 5 需要论文团队立即处理的矛盾与缺口（汇总）

NO-HARNESS：
1. Q7 HotSpot：没有程序，且 tiles 能否编二维模板未验证。
2. R15 60 / 40 注入计数：只有 13 个形状，没有计数驱动。
3. R13 编译器占比：`std::profile` 没有前端阶段行。
4. Q10 N3：没有程序，jgir 导出丢循环端口（C11）会影响同构判定。
5. L10 量化权重误差：没有逐元素权重误差读数，现有 1.727e-2 是输出误差拿权重界比。
6. L9 批处理的"含数据相关循环的真批处理"一半：今天只有逐行语义。

GAP（能力或定义问题，正文原样不太可能成立）：
1. R1a 矩阵定义：nvm 无法在与其它后端同尺寸上跑（a1 n=42 要 260 s 一格）。
2. R3 class B：jit 对 fvm 在 3/4 个程序上无增益，Node 只覆盖 2 个 class B 程序。
3. R5b class D 对 PyTorch：当前 GEMM 下大档位慢 1.4×–6.9×，要等 OpenBLAS。
4. Q1 训练程序规模与 jit 增益：现有仪器亚秒级，C1 的 scalar 段无增益。
5. Q8 局部优化：tip 上热函数局部链比不优化还慢（构建机读数，需工作站重测）。
6. L5 饱和对贪心：三个能跑的程序两路结果相同，另两个饱和路报错。
7. L7 Lang 求导库对训练链：10/20 拒绝、1 静默错、with 权重被当常数。
8. L9 N2：vmap 语义即逐行 map，真批处理拒绝循环与分支，正文互相矛盾。
9. S2 "十次交错中位"：没有任何仪器是这个口径。

与正文量级矛盾的 HAS-READING：
S1（机器 20 物理/28 逻辑，表注 16 线程）、R6（启动 jit/fvm 同为 ~26 ms，非 95/41；带 opt 141–161 ms）、R7（nvm opt 0.94–1.44×，非 2.1×）、L3（行数 tip 上 2.5–3.1×，非 4.7×）、L6（JAX 误差 tip 7.2e-15，2.5e-14 无出处）。

---

## 6 依赖的外部事项（来自 DEV-CHECKLIST 与已知项，只记不展开）

D4 `std::opt` 默认仍跑 C++ 版（RQ3 L1–L4 比的是 `opt.cml` 对 `std::cxx::*`，要保留"Lang 版是 opt::optimize"的写法）；D6 求导库迁移与 C++ 引擎删除目标冻结前；D8 库规模表三个未对上的格；C4 prl 在 (a)(b) 落地后的 17:00 窗口。
