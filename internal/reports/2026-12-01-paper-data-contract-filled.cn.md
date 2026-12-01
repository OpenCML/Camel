# 论文数据契约：12 个 CSV 的"实验与配方"填表结果

决策者 `D-1201-103` 要我把契约页（`internal/plans/2026-12-01-paper-data-contract.cn.md`）§二 那张 12 行表的"实验与配方"栏填上，并把**缺配方、缺量具**的行单列出来。本页是填表结果与缺件清单；填表人在当尖 `f4eb9608137` 上核过每一处路径。

---

## 一、12 行（实验编号 / 现有配方页 / 判定 / 冻结夜批次）

批次用冻结夜计划自己的格子：**§二序1 / 1b** = 工作站 W1-3 三遍；**§二序2** = 工作站 H2 行 ×3；**§三之一 prl** = prl 窗口 90 次；**§三** = 构建机线（只计数与对错）；**需扩窗** = 现有排程里没有它；**不进** = 缺件。

| CSV | 实验编号 | 现有配方页（路径:行） | 判定 | 冻结夜批次 |
|---|---|---|---|---|
| `perf-matrix` | W1 `tab:perf-matrix`（+ W7 外部列） | `benchmarks/rq1/matrix/README.md:44-121`（口径与 13 列）、`run_cell.ps1`（工作站）/`run_cell.sh`（构建机）、`programs.tsv`、`expected/*.txt`；外部列 `benchmarks/rq1/crosslang/{README.md,compare.mjs,manifest.toml}` | **有配方**（Camel 五后端 × plain/opt 全有脚本，120 格已跑过）；`cpython/node/gxx` 三列与 `tensor/tensor_peer` 两列见缺件 5、13 | §二序1/1b |
| `perf-startup` | W1 同表启动行 | `benchmarks/rq1/matrix/README.md:111`（`startup_ms` 定义 = wall − exec − frontend − passes）；分布另有 `internal/tools/startup-samples.py`（gdb `at-main`，Linux） | **有配方**（同一批 cell 自带该列）；17 行对应哪 17 列见缺件 6 | §二序1（同批，零额外成本） |
| `perf-b1-size` | W1 `fig:perf-dynamics` | 无。`run_cell.ps1` 的 `-Size` 只认 `check\|bench`；`programs.tsv` 里 B1 只有两档 | **缺配方**（量具在、多档驱动不在） | 需扩窗（先补驱动） |
| `perf-e-size` | W1 `fig:perf-dynamics` | 无多档驱动；`pytorch` 列可由 `benchmarks/README.md:292-358` 的台账出，但模型是 mlp/lenet/gru/transformer，**与 E 类的对应页上没有** | **缺配方**（E 类尺寸档 + PyTorch 列的对齐规则） | 需扩窗 |
| `perf-cores` | W4 + W1 `fig:perf-dynamics` | `internal/reports/2026-12-01-w4-prl-window-recipe.cn.md`（T_S/T_1/T_P 三形；P = 1/2/4/8/16）、`internal/tools/prl-window.ps1`（90 次 = 3 程序 × 6 档 × 5 次） | **缺配方**：窗口页只点名 3 个程序（merge_sort / binary-trees / fib），表要 C0–C4 五个；且 rq1 matrix 没有 C3 | §三之一 prl 窗口 + 先把程序集对齐 |
| `perf-bounds` | 无（`fig:perf-dynamics` 上界线） | 无。全树 `git grep -i 'roofline\|bound='` 在 `internal/` 下只命中契约页自己 | **缺量具**（"上界"没有定义与算法） | 不进（等定义） |
| `local-rewrite` | W5 `fig:local-rewrite`（摘要 7.4×） | `benchmarks/rq2/ablation.py`、`benchmarks/rq2/matrix.csv`、`benchmarks/README.md:544`、`internal/tools/rq2-h2-parts.ps1`（H2 分段五段柱，缺剖面写 `not_measured` 退 2） | **有配方**（C0–C3 × 四段全有脚本与台账） | §二序2（H2 行 ×3 + 剖面 13 条） |
| `rewrite-eqsat` | W8 `fig:rewrite-quality` | **计数**：`internal/reports/2026-11-30-w8-saturation-vs-greedy.cn.md` + `benchmarks/cc/perf-w/w8-field-equality.mjs`；**计时**：无（脚本头注释写明"compilation cost 是计时读数，本脚本不取，等工作站窗口"） | **有配方（cost_ 两列）/ 缺量具（四列计时）**；另 `eqsat` 与树里 `saturate` 是否同一件事无页定义 | §三（计数）；计时四列需扩窗 |
| `rewrite-native` | W6/E3 `fig:rewrite-quality` | 对子判定：`test/plans/feat/opt/{camel_passes,cxx_isolation,figure1_pipeline}.plan.toml`（19 对 + 2 条差分，21/21 相同）；百分比：`internal/reports/2026-11-30-e3-the-opt-corpus-two-units.cn.md:29-49`（函数级 90.70%、文档级 74.44%）；行数/节点：`internal/reports/cc-eval-prelim/2026-11-28/{summary-B-rewrite-quality.md,B-nodes.plan.toml}`（552 对 8768/5504） | **缺配方**：契约引的 `47/57/26`、`423/102/81`、`87.7/95.2/99.8` **在本树零命中**；现有三处口径互相不同，凑不出五个 stage 行 | §三（对子判定与计数）；时间比需扩窗 |
| `libraries` | W9 `tab:libraries` | `internal/reports/cc-eval-prelim/2026-11-28/{make-A-files.ps1,A-libraries-files.csv,A-libraries.csv,summary-A-libraries.md}`（`wc -l` 口径、rule/func 分两列、逐类到文件）；`benchmarks/cc/perf-w/w9-module-operators.mjs`（运行时算子数 vs 声明面，27 模块） | **有配方**（lines / rules / operators 三样齐）；`contract/metric/value/metric2/value2` 五列含义见缺件 7 | §三（纯计数，秒级） |
| `stage-faults-roots` | W6/E9 `tab:stage-faults` | `internal/reports/2026-11-28-progen-findings/tab-stage-faults.md`（⑤ 根因表 3 行、② 2 个程序 14 格、③ 四后端 2400 格）+ 同目录 `README.md`/`seed39-cycle.md`/`seed71-branch-arm.md` | **有配方（记录页齐）**，但契约的"13 组根因、11 个约简程序"在这页上是 2 个程序/14 格，**数对不上**（缺件 8） | §三（核对，不重跑）→ 实为批 0 |
| `stage-faults-injected` | W6 `tab:stage-faults` | class 1 十种形状：`src/stdlib/test/commit_checks.cpp` 的注入 pass + `test/plans/feat/opt/commit_refusal.plan.toml`（14 条，13 过 1 红：`commit_loop_body_read` 渲染 `COPY`→`OPER 25 (:op/copy)`）；class 2 三种：`internal/reports/cc-eval-prelim/2026-11-28/{C-semantic-fault*.cml,summary-C-stage-faults.md}`；n=100 洪泛：同目录 `make-C-gen.py` | **有配方（class 1 + class 2 三条）/ 缺配方（class 2 另两条）**：丢掉效应顺序边、合法类型放宽——结构上不能由 rule 注入；n=100 在当尖 0/300，生成器与语言已漂移 | §三（构建机跑，不读时间） |

---

## 二、缺件清单

### 缺配方（有量具/有数据，缺"怎么读"或驱动）

| # | 行 | 缺什么 | 要谁补 |
|---|---|---|---|
| 1 | `perf-b1-size`、`perf-e-size` | 一个多档尺寸驱动（`run_cell*` 只认 check\|bench）；E 类尺寸档与 PyTorch 列的对应规则 | 测量线写 `benchmarks/` 下的驱动（新目录、不进 `test/`）；E 类定义由论文/决策者给 |
| 2 | `perf-cores` | C0–C4 五个程序与 prl 窗口三个程序的对应；**C3 在 rq1 matrix 里不存在** | 论文侧确认 C3 是哪个程序（或删列）；测量线扩窗口到 5 程序 |
| 3 | `rewrite-native` | `lines_lang/lines_cxx` 五列的 stage 划分，与 `87.7/95.2/99.8` 的落页；两套单位（函数级 90.70% vs 文档级 74.44%）选哪一套进论文 | 决策者指认"有记录"的页（可能在 CC2027）；否则冻结尖重读并定单位 |
| 4 | `rewrite-eqsat` | `eqsat` 与树里 `saturate` 是不是同一件事；四列计时的量具 | 决策者定名与口径；测量线加计时 |
| 5 | `perf-matrix` 的 `tensor`、`tensor_peer` | 两列列名的定义（PyTorch 台账里没有这两列） | 论文侧给定义（对应哪个模型、哪个配置） |
| 6 | `perf-startup` | 17 行是哪些行（列名与 15 个计时列不等） | 协调者取 mock 表头 |
| 7 | `libraries` 的 `contract/metric/value/metric2/value2` | 五列含义 | 论文侧 / `CC2027/eval/DESIGN.md` 第十六节原句（本树只有转述） |
| 8 | `stage-faults-roots` | 契约说的"13 组根因、11 个约简程序"那份记录页名 | 决策者指出页名；若在 CC2027 则不进冻结夜 |
| 9 | `stage-faults-injected` 的 class 2 两条 | 结构性不可注入（效应顺序边是图编辑、类型放宽要改签名）⇒ 写"—"还是做一个库内注入 pass | 决策者裁定 |
| 10 | 12 个 CSV 的**单位与列含义** | mock 文件（`CC2027/paper/data/mock/*.csv`）不在本树 | 协调者放一份只读表头进树；否则"同名同列"只到名字一层 |

### 缺量具（连读数的手段都没有）

| # | 行 | 缺什么 | 要谁补 |
|---|---|---|---|
| 11 | `perf-bounds`（8 行） | "上界"的定义与算法（核心峰值、指令吞吐，还是理想并行？） | 决策者定口径；定不出来就删这 8 格 |
| 12 | `rewrite-eqsat` 的 `time_greedy/time_eqsat/time_saturation/saturation_s` | 计时量具（W8 只出计数） | 测量线（脚本 + 窗口） |
| 13 | `perf-matrix` 的 `cpython/node/gxx` 三列 | 三个引用实现**不在本树**（`crosslang/README.md` 明写"只在 `--refs <dir>` 指到检出时跑"），且 `compare.mjs` 只比输出、不记时 | 负责人 / W7：取 AWFY、CLBG 检出（12-to-24 §四 已写"要负责人点头"）；测量线加计时 |
| 14 | `P1` 启动采样（正文 §4-1 的"300 次里 109 落用户代码"） | 驱动 `internal/tools/startup-sampler.*` **在尖上不存在** | 量具本身缺失（`audit` §5 B4 同结论）；正文只能写"Windows 工作站窗口内"或删 |

---

## 三、正文"运行时代价"8 个占位对到量具

量具页 = `internal/plans/2026-11-30-runtime-cost-probes.cn.md`。下表左四列全按它"测量"表与契约 §三 抄，未新造量具。

| # | 占位（正文要的数） | 程序 | 读法（对齐量具页） | 场地 |
|---|---|---|---|---|
| ① | 10⁶ 节点、选择性提交 | `benchmarks/e8-commit`（生成器造 10²–10⁶ 节点程序，受影响的图大小固定），一次固定 `replace` | `--commit-check tiered`；程序内 `time::now()` 框住这一次提交，取中位；整条曲线进 `runtime-cost.csv` | 工作站 |
| ② | 10⁶ 节点、全检查 | 同① | `--commit-check all`，其余同① | 工作站 |
| ③ | 版本存活上限 | 每轮对同一函数施加 `opt::cse` 与 `with_grad`，10⁴ 轮 | `std::profile gc_stats=1` 的 `graph_versions_max`；`graph_versions_final` 与回收次数一起写 | 构建机（计数） |
| ④ | 新版本首次执行代价 | 同③ | `std::profile` 的 `exec:plan` 与 `fvm:bytecode` 两行，按新版本计中位（ms/版本），写出字节码占比 | 工作站 |
| ⑤ | 阶段占一步训练 | 贯穿例子的训练程序 | 程序内 `time::now()` 框住 `loss->opt::cse->with_grad`，除以同样框出的一步训练时间 | 工作站 |
| ⑥ | 阶段占整次运行 | 同⑤ | 分母为程序内框住的 `main` 体全程（编译不在内） | 工作站 |
| ⑦⑧ | 前端占整次运行的范围（min、max） | RQ1 的全部程序 | 前端（源码到图）耗时 ÷ 整进程墙钟，取各程序最小值与最大值；前端耗时取 `std::profile` 的阶段计时，**没有单列前端那一行就补量具** | 工作站 |
| — | 合计比例（回答句） | 训练程序 | （提交耗时 + 新版本 `exec:plan` 与 `fvm:bytecode` + ⑤阶段耗时）÷ `main` 体全程，各项分列 | 工作站 |

**`runtime-cost.csv` 有名字、没有列名，也不在 12 个 mock 里。** 契约 §三 自己点了这个文件名，但 §二 的 12 行里没有它 ⇒ 冻结夜交出它也无法进稿（没有 mock 可对齐、没有列可检查）。**本页的默认处理**（待决策者确认）：按上表八个占位出一份 **9 行长表**，列 `item,program,backend,metric,value,unit,reps,take,meta`。

---

## 四、现状总账

- **能照抄就交的 5 行**：`perf-matrix`、`perf-startup`、`local-rewrite`、`libraries`、`stage-faults-injected`(class 1)。
- **计数 4 行**（`libraries`、`rewrite-eqsat` 计数、`rewrite-native` 对子、`stage-faults-*`）在构建机一夜可出，不占工作站。
- **要窗口的 5 族**（`perf-b1-size`、`perf-e-size`、`rewrite-eqsat` 计时、`rewrite-native` 时间比、外部三列）：冻结夜 §二 的 45 min 已被 W1-3（25 min）+ H2（2.5 min）+ 剖面 13 条占满，**放不下** ⇒ 需决策者拍"加第二个工作站窗口"还是"砍列"。
- **2 行数据本身不存在**：`perf-bounds`（无定义）、`rewrite-native` 的五个数（无落页）。