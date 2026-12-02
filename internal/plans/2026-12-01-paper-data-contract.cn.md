# 论文表图的数据契约与冻结夜产出

CC 稿目前引用 620 个数字，其中 600 个是排版用的占位：表和图读归档仓库 `CC2027/paper/data/mock/*.csv`，正文的数多半也指回这些文件。冻结夜的读数要以**同名、同列**的 CSV 交出，论文才能整份换上、重新生成表图。这一页定契约，并把正文"运行时代价"一段的 8 个占位逐个对到量具上（这部分就是 W3 的口径）。

## 一、契约

1. **同名同列**：冻结夜在冻结尖上为下表每个 CSV 产出一份，文件名、列名、列序、单位与 mock 文件一致（单位以 mock 文件头为准），放归档仓库 `CC2027/eval/results/<冻结尖>/paper-data/<名>.csv`。
2. **四件套随文件走**：每个 CSV 旁边一份 `<名>.meta.json`，写树 sha、二进制 sha256、每一列的命令原文、后端与层、机器与窗口（绑核、起止负载、重复次数与取法）、计时口径。没有 meta 的 CSV 不进稿。
3. **计时口径**：一律用程序内 `time::timed` 量被测部分（原则 3.4：不用两次 `now()` 相减），编译、读入、数据生成都在区间外，全程序墙钟只作备查（负责人 12-01，D-1201-099）；计数类读数在构建机，计时类在工作站。前端占比一项例外（见第三节），它量的就是整次运行里前端那一段。
4. **读不到就空着**：哪一格读不到就留空，在 meta 里写原因，不填估计值，也不沿用 mock。
5. **脚本进仓库、冻结前干跑**：产出每个 CSV 的脚本放 `benchmarks/cc/paper-data/`，冻结前在当尖上干跑一遍，用一个表头检查脚本比对产出与 mock 的列，对不上就红。

## 二、CSV 一览（“实验与配方”一栏由协调者填）

| CSV | 列 | 论文用处 | 占位个数 | 实验与配方 |
|---|---|---|---|---|
| `perf-matrix` | id, name, class, nvm_s, nvm_opt, fvm, fvm_opt, jit, jit_opt, prl, prl_opt, cpp, cpp_opt, cpython, node, gxx, tensor, tensor_peer, expected | 表 perf-matrix | 204 | |
| `perf-startup` | column, ms, ms_opt | 表 perf-matrix 的启动行 | 17 | |
| `perf-b1-size` | n, nvm, fvm, jit, cpp | 图 perf-dynamics | 63 | |
| `perf-e-size` | n, nvm, fvm, jit, cpp, pytorch | 图 perf-dynamics | 44 | |
| `perf-cores` | cores, C0, C1, C2, C3, C4 | 图 perf-dynamics | 34 | |
| `perf-bounds` | program, bound | 图 perf-dynamics 的上界线 | 8 | |
| `local-rewrite` | program, config, row, read, scalar, tensor, infer, handoff | 图 local-rewrite（摘要的 7.4× 由它算出） | 112 | |
| `rewrite-eqsat` | program, cost_greedy, cost_eqsat, time_greedy, time_eqsat, time_saturation, saturation_s | 图 rewrite-quality | 25 | |
| `rewrite-native` | stage, lines_lang, lines_cxx, same_graph_pct, time_ratio, run_ratio | 图 rewrite-quality | 20 | |
| `libraries` | library, lines, rules, operators, contract, metric, value, metric2, value2 | 表 libraries | 26 | |
| `stage-faults-roots` | group, where, symptom, cause, root_causes, caught_by | 表 stage-faults | 13 | |
| `stage-faults-injected` | kind, fault, injected, caught_commit, caught_difftest | 表 stage-faults | 22 | |
| （无 CSV） | 正文 RQ1 运行时代价一段 | 正文 | 8 | 第三节 |

协调者对每一行填：对应的实验编号与现有配方页；有配方、缺配方、缺量具三者之一；冻结夜放在哪一批。缺配方或缺量具的行单列出来交给决策者。

几处已知的口径（填表时照此）：

- `perf-matrix` 的 `prl` 与 `prl_opt` 两列、`perf-cores`、`perf-bounds` 都按第一节第 3 条重量；按整进程墙钟量出的旧比值一律不用。
- `libraries` 的求导一行按 `CC2027/eval/DESIGN.md` 第十六节：Lang 规则集即 jvp、transpose、vmap 三个文件的行数与 rule 数（11-29 记录为 4329 行、187 条），C++ 引擎只作对照、不进这一行。
- `stage-faults-roots` 按 E9 的记录取（11-29 记录为 13 组根因、11 个约简程序）；`stage-faults-injected` 照实写捕获数，捕获不全就写不全。
- `rewrite-native` 的 lines 两列与 same_graph_pct 一列有记录（47/57/26 对 423/102/81；87.7、95.2、99.8），冻结尖上重读后核对。

## 三、正文“运行时代价”一段：8 个占位

正文原句（RQ1 第 4 段）分别要：10⁶ 个节点时选择性提交与全检查各自的耗时、版本存活上限、新版本首次执行代价、训练程序里调用阶段占一步与整次运行的比例、前端占整次运行的范围；RQ1 的回答句另要"这几项合计占运行时间的比例"。量具已在 `internal/plans/2026-11-30-runtime-cost-probes.cn.md` 落地，这里定每一个数怎么读。

| 占位 | 程序 | 读法 | 场地 |
|---|---|---|---|
| ① 10⁶ 节点，选择性提交 | `benchmarks/e8-commit`（生成器造出 10²–10⁶ 个节点的程序，受影响的图大小固定），一次固定的 `replace` | 默认 `--commit-check tiered`；程序内 `time::timed` 框住这一次提交，取中位数；整条曲线（10² 到 10⁶）都写进 `runtime-cost.csv` | 工作站 |
| ② 10⁶ 节点，全检查 | 同上 | `--commit-check all`，其余同① | 工作站 |
| ③ 版本存活上限 | 每轮对同一函数施加 `opt::cse` 与 `with_grad`，10⁴ 轮 | `std::profile gc_stats=1` 的 `graph_versions_max`；`graph_versions_final` 与回收次数一起写 | 构建机 |
| ④ 新版本首次执行代价 | 同③ | `std::profile` 的 `exec:plan` 与 `fvm:bytecode` 两行，按新版本计中位数（ms/版本），并写出字节码占的比例 | 工作站 |
| ⑤ 阶段占一步训练 | 贯穿例子的训练程序 | 程序内 `time::timed` 框住 `loss->opt::cse->with_grad` 这一串，除以同样框出的一步训练时间 | 工作站 |
| ⑥ 阶段占整次运行 | 同⑤ | 分母为程序内框住的 `main` 体全程（编译不在内） | 工作站 |
| ⑦⑧ 前端占整次运行的范围 | RQ1 的全部程序 | 前端（源码到图）耗时除以整进程墙钟，取各程序的最小值与最大值；前端耗时取 `std::profile` 的阶段计时，若没有单列前端的那一行就补量具 | 工作站 |
| 合计比例（回答句） | 训练程序 | （提交耗时 + 新版本的 `exec:plan` 与 `fvm:bytecode` + ⑤的阶段耗时）除以 `main` 体全程，各项也分列 | 工作站 |

补充材料另要：图空间回收的停顿（`graph_sweep_ms`，构建机计数、工作站计时）、每个版本的事实存储占用（若还没有量具，冻结前补一个计数）。

读数照实写：选择性提交若随程序规模缓慢增长（提交要新建"图 id → 版本"表），就照实画出来，不写"平坦"；版本数若回收后不回落，先查是谁钉着旧版本，再写结论。

## 四、时间

- 冻结前（12-03 18:00 之前）：第二节的表填完；缺配方、缺量具的行交给决策者；`benchmarks/cc/paper-data/` 的脚本在当尖上干跑一遍，表头检查全绿。
- 冻结夜：按 `internal/reports/2026-12-03-freeze-night-plan.cn.md` 的批次把这些 CSV 排进去；每份交出时附 meta。
