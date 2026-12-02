# CC 稿件读数清单（论文会话 12-02 按负责人重写后的稿件列出）

稿件已整篇重写（归档 `8b505b3b4`），论文会话按正文逐项列出还要的读数。下表把每一项对到事项与产出，口径沿用 D-1202-032：先交初步版（`prelim-not-quiet`），冻结夜在净窗重量。每项交出时写树 sha、二进制 sha256、meta 路径；读数页放 `internal/reports/cc-*.cn.md`，CSV 放 `internal/reports/cc-prelim/`。

优先级：A 组 → 第 5 项的计数 → 第 12 项 → 其余；第 16、17 项等负责人定。

## A. 与 PyTorch 的差距（负责人点名）

| 项 | 要什么 | 事项 | 交付 |
|---|---|---|---|
| 1 | MLP 单线程 2.84× 花在哪：n=1024 与 n=64 两档，`-t 1`。profile 构建拆成：算子分派与图开销（执行计划、解释器）、BLAS 调用、分配与拷贝、优化器更新四段，各占一步的多少；PyTorch 一侧用 `torch.profiler` 拆同样四段 | cc-eval-readings | `cc-mlp-gap-profile.cn.md`，15:00 前 |
| 2 | 按第 1 项的读数列出冻结前能修、且不改"一个线程池"设计的候选，每条写预期收益与改动面。只是候选，修不修由决策者定 | cc-eval-readings | 同一页第二节 |
| 3 | D 类的 NumPy 与 PyTorch eager 两列：与 Lang 的 D 类同一台机器、同一窗口交错量，两种线程设置都量，带 cpu/wall | cc-eval-readings | `perf-matrix.csv` 的 `tensor`、`tensor_peer` 列与 meta |

## B. 正文陈述的事实

| 项 | 要什么 | 事项 | 交付 |
|---|---|---|---|
| 5 | `--lowering ssa` 在性能矩阵的程序上能跑几个、输出是否与默认降级逐字一致；全语料里被点名拒绝的类别与例数 | ssa | 一页计数，15:00 前 |
| 6 | 工作站的物理核数、逻辑线程数、GPU 型号（没有就写没有）；每个 CSV 的重复次数与取法写进它的 meta | cc-eval-readings | meta 与一行回执 |
| 7 | 论文形状（同一函数每轮 `opt::cse` 加 `with_grad`，10⁴ 轮）的 `graph_versions_max`、`graph_versions_final`、`graph_programs_final` 实值，不只是测试通过 | loop-program-versions | `runtime-cost.csv` |

（第 4 项与第 5 项的前两问由决策者直接答复论文会话。）

## C. 正文里还是 mock 的读数

| 项 | 要什么 | 事项 | 交付 |
|---|---|---|---|
| 8 | 性能矩阵全格（含优化列 48 格）；`std::cpp` 与 `cpp_opt` 各覆盖了 12 个程序中的几个，没覆盖的写原因；启动行按统一定义 | cc-eval-readings | `perf-matrix.csv`、`perf-startup.csv` |
| 9 | 运行时代价：程序级提交（10²–10⁶ 选择性与全检查）、新版本首次执行、`loss->opt::cse->with_grad` 占一步与整次运行的比例、`std::nop` 量出的前端占比 | cc-eval-readings | `runtime-cost.csv` |
| 10 | 故障注入：无效与改变含义两类的注入数与捕获数；冻结尖上的 500 程序差分测试（冻结夜） | cc-eval-readings | `stage-faults-injected.csv`；差分测试排进冻结夜 |
| 11 | `prl` 的 C 类各格：(a)(b) 落地后的 17:00 窗口量 | prl-parallel | `perf-matrix.csv` 的 `prl`、`prl_opt` 列 |
| 12 | 训练程序的累加消融：正文的四级是 fvm、`+ jit::compile`、`+ tiles::compile`、`+ onnx::run`，量具的配置名与正文不一致就以正文为准改量具；HotSpot；不加标记的 `std::jit`；热函数按新定义重测 | cc-eval-readings | `local-rewrite.csv`，第二批第一个 |
| 13 | N3：同一函数在命令行 `std::opt` 与程序内用法下，图同构的个数与结果一致的个数 | cc-eval-readings | 一页计数 |
| 14 | E3 当尖初步版：逐函数行数（Lang 与 C++）、DOT 同构占比、优化后程序的运行差、变换时间比；D 类上 greedy 与 saturate 的节点减少、加速、饱和时间。冻结尖上再重读 | cc-eval-readings | `rewrite-native.csv`、`rewrite-eqsat.csv` |
| 15 | 深度学习：梯度对 JAX 与对有限差分的误差（读数页搬进归档、给路径）；梯度相对前向的时间与残差内存；D-1201-106 效应次数当尖复测；N2 计数（一致、点名拒绝）；量化（N1 的误差与网络输出误差）；ONNX 各数在当尖重读 | cc-eval-readings、autodiff | 各自读数页 |

## 等负责人定

- 第 16 项 N4（一个训练程序里 `opt::cse` → Lang 的 `vjp`/`with_grad` → 原生 ONNX 导出 → 程序内 `onnx::run`）。
- 第 17 项 N5（`std::macro -> std::opt -> std::run`，残余图非空）：命令行一半现在就能跑；程序内一半依赖的程序内调用 `std::run` 已在尖上（a15116a2e4）。负责人定之前，只跑命令行一半作为读数，不开新的开发。
