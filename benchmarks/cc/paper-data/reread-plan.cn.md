# 冻结夜重跑清单：13 份 CSV

这份清单只写**计划与命令**，不写读数：哪一列今天已有读数、哪一列必须在冻结尖重跑、用哪条命令、大概多久、
属于哪个窗口、要等哪条车道的读数。运行结果进各自的 CSV，不进这页。
同名同列的机器可读版是 [`reread-manifest.json`](reread-manifest.json)。

列名、列序、**单位与列含义**一律以 `internal/plans/paper-data-mock/` 里的 `make_mock.py` 与自己那一行 CSV 为准；
本页只在它没写清的地方说"它没写清"，不自造单位。两份原始记录（E3 与 E9）同在该目录的 records 子目录里。

## 一、开跑前必须先纠正的三处

1. **`rewrite-native` 的行数在页上，不是在页外。** **e3-summary-29ea0a011.md** 的
   "E3 lines and complexity" 表就是 fold 47/423、cse 57/102、dce 26/81；同一页 "E3 isomorphism"
   的函数级份额（plain 行）就是 87.7 / 95.2 / 99.8。所以这两样**都有记录**，重跑的理由**不是"缺"**，
   而是"**旧尖起数，`opt.cml` 之后被重新生成**"。重数口径用记录自己那条：**非空、非注释行**。
2. **E9 的 13 组根因在 **e3-summary-29ea0a011.md** 的 E9 一节，不在 **eval-readme.md**。**
   后者是更早一次（138 个程序、**6 组**根因）的干跑记录；前者是 500 个程序、**13 组**、54 个程序至少一格坏、
   每组带种子清单的那一版。清单按前者写。
3. **"11 个约简程序"不写。** 两份记录都只说约简"每组根因留一个代表"，没有给出个数；mock 里
   `root_causes` 一列加起来正好 11，那是占位数据的巧合。冻结夜写"**13 组各一个代表**"；
   若实测代表数与 13 不同，就用实测数并写明它从哪份结果来。

## 二、13 行

窗口：**夜1** = 12-03 晚工作站窗口（W1-3、H2、剖面，约 45 min）；**夜2** = 12-04 凌晨整段（约 150 min，
决策者已批）；**16 线程场地** = 夜2 最前面的独立场地，见第三节；**构建机** = 只读计数与对错、不读时间。

| CSV | mock 行×列 | 单位（按 `make_mock.py`） | 今天已有读数的列 | 冻结尖必须重跑的列 | 重跑命令（站点） | 估时 | 窗口 | 依赖 |
|---|---|---|---|---|---|---|---|---|
| `perf-matrix` | 16×19 | `nvm_s` **秒**；其余数值列是**相对 nvm 的加速比**；`prl`= fvm × 16 线程加速；`tensor*` 只在 D 行 | `id`、`expected`（`programs.tsv` 与 `expected/*.txt`） | 10 列：`nvm_s`、`nvm_opt`、`fvm`、`fvm_opt`、`jit`、`jit_opt`、`cpp`、`cpp_opt`；`prl`、`prl_opt` 两列归 16 线程场地 | 8 列：`pwsh benchmarks/rq1/matrix/run_cell.ps1 -Id <id> -Backend <nvm\|fvm\|jit\|cpp> -Size bench -Opt <0\|1> -Reps 3 -Cores 2`，聚合 `internal/tools/rq1-cell-reps.ps1 -Column exec_ms -Reps 3`（工作站）；`prl` 两列：`camel -t 16 <program> [std::opt] std::prl --time-phases=<f>`，取 `pass` 行 | 25 min（8 列）/ 15 min 里含（`prl` 两列） | 夜1（8 列）/ 16 线程场地（`prl` 两列） | W1-3 车；16 线程场地记录 |
| `perf-startup` | 9×3 | **毫秒**；从启动到第一次出结果的中位（前端、阶段、提交；cpp 含 g++） | — | `ms`、`ms_opt` 全 9 行 | 不另起一批：同一份 `matrix-bench.csv`，按后端取 `wall_ms − exec_ms` 的中位（工作站，零额外成本） | 0 | 夜1 | `perf-matrix` 同批 |
| `perf-b1-size` | 9×5 | **秒**；总时间（启动+编译+运行，含 `std::opt`）对图像边长 n；矩阵在 n=3200 | — | `nvm`、`fvm`、`jit`、`cpp` × 9 档（50…12800） | 缺驱动：`pwsh benchmarks/cc/paper-data/size-sweep.ps1 -Id b1 -Sizes 50,100,…,12800 -Backends nvm,fvm,jit,cpp -Opt 1 -Reps 3 -Cores 2`（工作站） | 15 min | 夜2 | 先写 `size-sweep.ps1` |
| `perf-e-size` | 7×6 | **秒**；MLP 对 n，核按 n³ 长、每算子开销不随 n 长；D3 = n64、D1 = n2048 | — | `nvm`、`fvm`、`jit`、`cpp`、`pytorch` × 7 档（32…2048） | 同 `size-sweep.ps1 -Id mlp`；`pytorch` 列由 `benchmarks/run.py`（张量台账，`latency_median_ms`）出（工作站） | 45 min | 夜2 | `size-sweep.ps1`；E 类行与台账模型的对应要论文侧确认 |
| `perf-cores` | 5×6 | 相对 **fvm 单核**（含 opt）的加速，1/2/4/8/16 核 | — | C0–C4 × 5 档（**五档同场**：`-t 1/2/4/8/16` 逐档） | `pwsh internal/tools/prl-window.ps1 -SelfTest` 先绿；`-Commands` 给逐档命令 `camel -t <P> <program> [std::opt] std::prl --time-phases=<f>`，取时间线 `pass` 行；`-Table` 成表 | 20 min（五档 + `prl` 两列同一场地一并取） | 夜2 最前·16 线程场地（**整份**） | prl 窗口车；程序集从 3 个扩到 5 个（C3 = `benchmarks/parallel/cases/kfold.cml`） |
| `perf-bounds` | 5×2 | 本行按新定义：**bound = T₁ ÷ T_serial**；T₁ = `-t 1` 下程序内框住的整段工作，T_serial = 其中串行段的程序内时间 | — | `bound` × 5 程序 | 需插桩：每程序两段 `time::timed`（整段、串行段），然后 `camel -t 1 <prog>_timed.cml std::prl --time-phases=<f>` | 40 min | 夜2 | 插桩 + 串行段裁定（见第四节） |
| `local-rewrite` | 10×8 | **每段秒数**（累积）；`row` 是图里柱子的位置（training 5..1、HotSpot 15..11，配置 C0/C1/C2/C3/std::jit 按调用次数）；HotSpot 的 C3 是 nan | `program`、`config`、`read`、`scalar`、`tensor`、`infer`、`handoff`（`benchmarks/rq2/matrix.csv` + `segments.csv`） | 五段数值列 | `pwsh internal/tools/rq2-h2-parts.ps1 -SelfTest` 后 `-Table -RunnerCsv <a,b,c> -Profiles <dir>`；原始读数 `python benchmarks/rq2/ablation.py --camel <camel> --out <dir> --reps 3` | 3 min | 夜1 | H2 行×3 那一批 |
| `rewrite-eqsat` | 3×7 | 成本**相对未优化程序**；`saturation_s` **秒**；`time_saturation` = 饱和耗时 ÷ 矩阵未优化运行时间；`time_greedy`/`time_eqsat` 的**分母 mock 注释没写** | `program`、`cost_greedy`、`cost_eqsat`（W8 的节点数） | 四列计时 + `saturation_s` | 计数：`node benchmarks/cc/paper-data/w8-field-equality.mjs --bin <camel>`；计时：`camel <D 程序> std::cxx::saturate --time-phases=<f>` + 阶段内 `time::timed` 段 | 12 min | 夜1 计数 / 夜2 计时 | 要写计时器；`time_saturation` 还依赖 `perf-matrix` 的 `nvm_s` |
| `rewrite-native` | 3×6 | 行数 = 实现源码行数；`same_graph_pct` = 函数级同构份额；`time_ratio` = 优化器时间（Lang/C++）；`run_ratio` = 优化后运行时间（Lang/C++）；**行数与份额是 E3 实测，两个比值是占位** | `stage`、`lines_lang`、`lines_cxx`、`same_graph_pct`（**e3-summary-29ea0a011.md**） | 重数行数 + 重读份额 + 两个比值 | 行数：按"非空非注释行"重数各 stage 的 Lang 与 C++ 文件（构建机）；对子：`node scripts/test.js test/plans/feat/opt`（构建机）；比值：两条路各跑一次 `camel <case> std::opt::<stage> --time-phases=<f>`（工作站） | 20 min（夜2 段）/ 计数在构建机并行 | 夜1 计数 / 夜2 比值 | 要写行数计数器（记录里的 `e3_loc.py` 不在本树） |
| `libraries` | 5×9 | `lines`/`rules` = 规则集的源码行数与规则数；`operators` = 算子词汇；后五列是论文对每个库的两组论断 | `lines`、`rules`、`operators`（`A-libraries-files.csv` 按文件、`w9-module-operators.csv` 按模块） | 三列按"五个库"重新汇总 | `wc -l <各库文件>` 汇总 + `node benchmarks/cc/paper-data/w9-module-operators.mjs --bin <camel>`（构建机） | 10 min（夜2 段） | 夜2（构建机计数，可与工作站并行） | 缺的**不是计数**，是"五个库各含哪些文件"这层映射（论文侧） |
| `stage-faults-roots` | 10×6 | 一行一组根因；`root_causes` = 该组背后的程序数；`caught_by` = 抓到的层（difftest/commit） | `group`、`where`、`symptom`、`root_causes`、`caught_by`（**e3-summary-29ea0a011.md** E9：13 组、每组带种子） | 13 行全部，在冻结尖重跑（**跑树里的 101 格**） | 长跑：`python test/tools/progen/progen.py diff --seeds <range> --matrix full --jobs 6 --out <dir>`（构建机，夜1 起跑）；收尾：`python test/tools/progen/reduce.py <该组程序>` | 65 min 长跑（夜1 跨夜）+ 12 min 收尾（夜2） | 夜1 起跑 / 夜2 收尾 | progen 车；**口径**：记录 99 格（9 pipeline × 11）是历史页口径，今天 `--matrix full` 是 101 格（25 改写 × 4 后端），**两套并列写、标明不可比** |
| `stage-faults-injected` | 8×5 | 计数：注入多少、提交检查抓到多少、差分抓到多少 | `kind`、`fault`、`injected`（`C-stage-faults.csv` + `src/stdlib/test/commit_checks.cpp` 的注入 pass） | `injected`、`caught_commit`、`caught_difftest` | `node scripts/test.js test/plans/feat/opt/commit_refusal.plan.toml`（构建机） | 10 min | 夜1（构建机线） | `caught_difftest` 是上一行那一跑的副产物 |
| `runtime-cost` | 9×9 | 无 mock：列是长表形状（8 个占位 + 合计句），`unit` 只在量具页写了的地方填 | `item`、`program`、`metric`、`take`、`meta`（骨架由 `paper-data.mjs` 写） | `value`、`unit`、`reps` | ① `pwsh benchmarks/e8-commit/run_e8_commit.ps1 -Before <camel> -After <camel>`；③④ `camel <10⁴ 轮 cse+with_grad 程序> std::profile gc_stats=1 std::fvm`（构建机计数）与 `std::profile std::fvm`（工作站读 `exec:plan`/`fvm:bytecode`）；⑤⑥ 训练程序的 `time::timed` 段；⑦⑧ `camel <训练程序> std::opt std::fvm --time-phases=<f>` 取深 0 的 parse+compile+encode ÷ `total_ns` | 20 min（夜1 取 ⑤–⑧）/ 夜2 15 min 取 ①②③④ | 夜1 / 夜2 | 训练程序要加 `time::timed` 段；⑦⑧ 不要补量具 |

## 三、16 线程场地（单独一块，不塞进 2 核窗口）

`perf-cores` 的 16 档与 `perf-matrix` 的 `prl`/`prl_opt` 两列都要 16 线程，而 2 核窗口给不了。
所以它们不进那个窗口，另记一块场地，**排在 12-04 凌晨最前面**（那时机器最静）：

| 项 | 值 |
|---|---|
| 绑核 | **0-15**（16 个逻辑核全绑） |
| 优先级 | `High` |
| 电源 | 高性能电源计划（记录 GUID，跑完恢复） |
| 窗口内负载 | load(1m) **≤ 8**，超了就顺延到下一次读数 |
| 线程 | `-t 1/2/4/8/16` 逐档（**`-Cores` 是 CPU 亲和掩码，不是线程数**）；五档连续跑，中间不改亲和、优先级、电源与 load 门 |
| 归属 | `perf-cores` 的**全部五档** + `perf-matrix` 的 `prl`/`prl_opt`（12 程序 × 2 列） |
| 时间预算 | **20 min**，排在夜2 第一项；紧跟其后才是 `perf-e-size` |
| meta 必写 | "**16 线程场地，与 2 核窗口不同场**"；"**五档同场**：亲和 0-15、`High`、高性能电源、`load(1m) ≤8`；`-Cores` 是亲掩码、线程用 `-t P`" |

## 四、要写出来的三样，与已写出的模板

`bounds-timed.cml` 已经写出（第五节之外单独一条）：头注释就是契约，三个 `<FILL>` 体是每份拷贝唯一要改的地方。它在构建机上 `std::fvm` 跑通、exit 0；占位体的三个 span 被常量折叠，**那些纳秒数没有意义**，只有形状有意义。

| 要写的 | 为哪几行 | 它做什么 |
|---|---|---|
| `benchmarks/cc/paper-data/size-sweep.ps1` | `perf-b1-size`、`perf-e-size` | 把矩阵自己的计时命令行套在尺寸表上循环（`--arg size=<n>` 覆盖 `programs.tsv` 的 `bench_args`） |
| `benchmarks/cc/paper-data/e3-lines.mjs` | `rewrite-native` | 按记录的口径（非空、非注释行）数一个 stage 的 Lang 与 C++ 源码行数 |
| `benchmarks/cc/paper-data/bounds-timed.cml`（每程序一份拷贝，只改三处 `<FILL>`） | `perf-bounds` | **已写出**：头注释写明 bound = T₁ ÷ T_serial、叶子段与合并段分开计、`T_serial` 取 `-t 1` 下占比 ≥95% 的那一段，**两段都不足 95% 时两段并列写出、不指名**；每程序 meta 记录取了哪一段与它的份额 |
| `benchmarks/cc/paper-data/eqsat-timer` | `rewrite-eqsat` | 用程序内的段给饱和路线计时——W8 那个脚本是**故意**不读时间的 |

## 五、两个夜的顺序

- **夜1（12-03 晚，约 45 min）**：`perf-matrix`（8 列）→ `perf-startup`（同批）→ `local-rewrite` →
  正文 ⑤–⑧（与 `perf-matrix` 同批）≈ **38 min**；构建机线并行跑 `libraries`（2）→ `stage-faults-injected`（10）→
  `rewrite-native` 计数（15）→ 起 `stage-faults-roots` 长跑（65，跨夜）。`rewrite-eqsat` 计数也在此取。
- **夜2（12-04 凌晨，整段约 150 min，不砍列）**，按这个次序：
  **16 线程场地 20** → `perf-e-size` 45 → `perf-bounds` 40 → `rewrite-native` 计数与比值 20 →
  `runtime-cost` 15（①②③④）→ `libraries` 10 → `stage-faults-roots` 收尾 12 → **余量 20 min 兜底**。
  - 这几项相加是 **162 min**（不含余量 20）。若窗口实际不到 150 min，**先砍 `stage-faults-roots`（12）与
    `libraries`（10）**（这两份今天已有部分读数），**不砍 `perf-e-size` 最大档、不砍 `perf-bounds`**；
    砍完是 140 min。
  - `libraries` 是构建机计数，可与工作站段并行，实际占用比 10 min 更少——但预算按 10 记，不拿它兜底。

## 六、读数纪律（与本目录 README 同一把尺）

- 时间只从程序内的读数搬：`time::timed`、`--time-phases` 的时间线、`std::profile`。**不拿进程墙钟做比值**，
  也不用 `time::now()` 相减（设计原则 3.4 判它测不准）。
- 构建机只出计数与对错；它的时间读数写进 CSV 也不行，因为那不是安静机。
- 16 线程场地与 2 核窗口**不同场**，两边的读数不放在同一句里比。
- 一列没读数就留空并在 meta 里写理由——冻结夜交出空壳可以，但必须说。