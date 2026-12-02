# 定版前验收清单（冻结：北京 12-04 12:00）

负责人要求按设计完整实现，不为赶工牺牲质量。下面每一项冻结前都要做完；"做完"只认这里写的验收读数，不认自述，判据不许改松。每项的读数在冻结尖上取：构建机快层合读零新红，加上该项点名的慢层计划。赶不上的项，一知道就报负责人，不拖到最后。

经手人一列：开发子代理（`dev-*`，推 `dm/core-*` 枝）由决策者派；车道由协调者派。

## 一、负责人点名、没有商量余地的

### 1. SSA 是唯一的降级
- 经手：`dev-ssa`，枝 `dm/core-ssa`。
- 验收：
  - 全语料差分（SSA 对 Legacy）拒绝数为 0，输出不同的每一例都有判词：计时输出，或旧期望是 Legacy 的产物并已重钉。
  - 全语料 `cell` 节点数为 0。
  - Legacy 降级、`--lowering` 开关、cell 机制、`copyNodeOf` 已从源码删除，不留别名与诊断；`resources.cpp` 里按"cell"推理的 `var` 形参别名判定一并改写。
  - 函数类型保留声明的返回类型；`var` 写回的结果包只由内核函数类型上的一个方法推出，打印、`ResultOf`、诊断都读声明的类型。
  - 循环里按路径写 `var` 数组原地更新：`path_assigned_allocs` 的分配数不多于 Legacy（Legacy 为 `1 0 0`；首写落在新造的调用结果上可以是 0）。
  - 生成器跨 `yield` 的局部变量走状态元组的 `T?` 槽，不建 cell。
- 当前：第 1–3 步在枝上（拒绝 168 → 21，只剩生成器）；类型泄漏与两处过期钉在改，之后合成一次送测。

### 2. `prl` 加速修回
- 经手：协调者（`prl-parallel`），根因修复已落。
- 验收：
  - 归并排序在 D 树上、`-t 20` 绑物理核，最终窗口读数达到 5 倍；`-t 28` 作附注。
  - 蒙特卡洛在大核上 `-t 1..8` 的并行效率达到 80% / 70% 的判据。
- 当前：四种配置窗口读数 3.0–4.9 倍，最终判定在北京 12-02 17:00 窗口。

### 3. `each` 的三件（负责人 12-02："这三件都要做"）
1. **`prl` 上 `Ref` 的归还点按边定，不按拓扑序号**
   - 经手：`dev-kinds`，枝 `dm/core-ref-giveback`（核心队列第 0 件）。
   - 验收：`each` 体写 `Ref`、循环后读它的程序在 `nvm`、`fvm`、`prl`（`-t 1` 与 `-t 4`）上输出相同，钉成用例；协调者的 `probe-b7/g_one_round_trailing.cml` 不再中止；`exec_plan.cpp` 里其余把拓扑序号当执行顺序、又必须在 `prl` 上成立的判定一并改掉或列出。
2. **重复只有一份实现：`map` 一族用 `each`/`loop` 写成，推导式只降成 `EACH`**（负责人 12-02：按设计 `map` 只是内部写成 `each` 的 Camel 函数）
   - 现状：数组上的 `map`、`filter`、`reduce`、`foreach` 仍是内置 C++ 内核（`#op(':mark/map_arr')` 一批，`higher_order.cpp`），推导式默认反倒降成 `filter`+`map` 两次内置调用；`each` 与 `map` 两份实现走两条执行路，所以在 `prl` 上读数不同（`EACH` 的体逐节点解释，28 ns/节点；`map` 的元素体走字节码交接，5.3 ns/节点）。
   - 经手：`prl` 上 `EACH` 的体走字节码由协调者（`prl-each`）；`map` 一族改写、删内核、推导式切 `EACH` 由决策者的开发子代理（核心队列第 5 件）。
   - 验收：`map`/`filter` 写成 `each`、`foreach` 写成 `loop`、`reduce` 按重复设计用 `each` 加结合运算或递归写，`:mark/*_arr` 内核与各后端为它们写的专门处理删除；推导式只降成 `EACH`，`--comprehension` 开关与 `filter`+`map` 降级删除；各后端上 `EACH` 不比旧内核慢——`fvm` 已是 0.70–0.95×，`prl -t 1` 每节点斜率与旧 `map` 差 ≤10%；全语料输出不变。

3. **带写的 `each` 按设计并发，不静默降成顺序**
   - 编译侧经手：决策者的开发子代理（核心队列第 9 件），下一个空出的名额接。
   - 执行侧经手：协调者（`prl-each`），排在编译侧之后。
   - 验收：
     - 编译侧：轮间冲突按资源修饰词判——`unordered` 资源上的写、只收值的原子操作不算冲突；`ResourceKeys` 带修饰词；提交检查 `eachBodyWrite` 认同一套。
     - 执行侧：`prl` 上 `EACH` 的各轮真正并发，不走与 `LOOP` 同一条顺序路径；有真冲突时顺序执行合法，但 profile 构建打一行"这处 `each` 因轮间写冲突顺序执行"。
     - 两个最小对照（无冲突的写并发、真冲突的写顺序）钉成用例，`prl` 与 `nvm` 同答。
   - 旧的 `unordered_foreach`、`unordered_reduce`、`:mark/*_arr` 删除，用例改写成 `each`/`find`/`race`（协调者，排在前面几件之后）。

### 4. 与 PyTorch 的对比（负责人 12-02）
- 经手：协调者（`cc-eval-readings`）量与剖析；改进项由负责人看剖析后定，归决策者的开发子代理或协调者的车道。
- 量法：
  - 命令不写后端，走默认的 `std::run`（配置默认 `std::fvm`），与用户直接运行同一条路；meta 记下当次 `passes.run` 的实际目标。`nvm`、`jit` 只出现在 `perf-e-size` 自己的那几列。
  - 程序按语言惯用法写：梯度函数在循环外求一次（论文 5.3 的写法）；另量一列 `std::macro`（运行前展开 `with_grad`）。
  - 两侧线程数写进命令（Camel `-t`，PyTorch `OMP/MKL_NUM_THREADS`），每格给 cpu/wall。
- 验收：
  - `perf-e-size` 与 `perf-matrix` 的 D1–D3（含 `tensor`、`tensor_peer`）在冻结尖上有数，meta 写明后端、线程、写法。
  - MLP 剖析页：单线程时间按"分派与图开销 / 矩阵乘内核 / 分配与拷贝 / 优化器更新 / 其他"归段，两侧对照；答清梯度图是否每步重做、矩阵乘走哪个内核、多线程收益在哪一层。
  - GPU：训练程序 C2（`#gpu` + `tiles::compile`）有数，并与 PyTorch CUDA 同 dtype、同步数对照，两侧含数据搬运。
  - 剖析指出的、冻结前能修且不改语义的差距（如每步重做梯度图）修掉后重量；更大的改进由负责人看剖析定。
  - 矩阵乘（负责人 12-02 定）：张量矩阵乘用 OpenBLAS，照 ONNX Runtime 与 CUDA 驱动那样在运行时打开，不做编译期依赖、不随核心重编；找不到就用自带内核，运行中能查到当前用的是哪个 GEMM 与版本并写进读数 meta；Camel 的 `-t` 同时决定 OpenBLAS 的线程数；D 类所有格的正式读数统一在装有 OpenBLAS 的环境量。经手：协调者，事项 `tensor-blas`。

## 二、核心层按设计（审计总表 `internal/reports/2026-12-02-design-audit.cn.md`）

| 项 | 经手 | 验收 |
|---|---|---|
| 节点九种：`FILL`、`ACCS` 并入 `OPER`，闭包是 `BIND`，`DREF` 出图 | `dev-kinds`，`dm/core-node-kinds` | 源码里无 `Fill`/`Accs`/`Dref` 种类及其结构、无别名；闭包布局只来自 `BIND`；构造槽位只有一个访问器知道编码；fvm 指令数前后逐项相同 |
| `BRCH` 拥有区域，`JOIN` 删除 | `dev-brch`，`dm/core-brch-regions` | 源码里无 `Join` 种类；分支读接口经视图；执行计划是唯一知道分支怎么存的地方；选臂状态只在执行计划里；fvm 字节码前后操作码序列逐条相同、无多余指令，操作数差异只允许 JOIN 不再占槽带来的槽号重排，逐处说明 |
| 边只有三种，控制边并入同步边 | `dev-edges`，`dm/core-edges` | 端口按名字分组、种类表一处声明、读经视图；同步边可多前驱；`ctrlInputsOf` 一类为 0；旁数组删除；草稿账本不新增直连 |
| 程序变换是三个图算子之上的库 | `dev-transforms-2`，`dm/core-transforms` | `jvp`、`vmap` 是 `reinterp` 的一行库写法；一份通用走图、剩余重复为 0；闭包按 `nested-transforms` 2.5 一条规则；`Jvp<F>`/`Vmap<F>` 与解析器同一份定义；`jvp(vjp f)`、`grad(grad f)`、`vmap(grad f)` 各一条用例过闸，对照 JAX（`grad(grad f)` 另加中心差分）；库求导答出引擎能答的全部，C++ 求导引擎删除 |
| 改图只有 `view`/`edit` 块 | `dev-editblocks`，`dm/core-editblocks` | `opt.cml` 与全部用例是块写法；句柄出块由类型检查报命名错误，标签不进图；`open`/`commit`/`graph_of`/`abort`/`graphs_of` 公开接口删除；`feat/opt` 的 C++ 与 Camel 对照照旧全过 |
| `opt::optimize` 重复到不动点并带参数（论文 5.1 写"重复直到图不再变化"，没落地论文就删这半句） | `dev-editblocks`，`dm/core-editblocks` 的 S1b | 一轮不够的用例（折叠后露出新的公共子表达式）与 C++ 流水线得同一张图；`growth_budget: 0` 经 `optimize` 传下去时什么都不内联；参数默认值与 C++ 版相同；过时的"写不出参数"注释删掉 |
| 图的释放只有一条路；Debug 两处内核断言 | `dev-release`，`dm/core-release` | `capacity.fold_clone_limit` 不再段错误；两种回收都经同一个释放函数通知事实层；Debug 构建下那 12 条转绿 |
| 语义层没有程序对象 | `dev-release`（排在它的两件小事之后），`dm/core-no-publish` | 提交只交回新函数值，不替换上下文里的"当前运行程序"；流水线把遍的结果作为值传给下一个遍；提交之间的比较并交换、rebase、冲突合并删除；读"当前程序"的地方逐处清点并改掉（负责人 12-02：底层可以有表，语义层面不能有） |
| 二阶反向 `grad(grad f)` | 下一个空出的开发名额，基于 `BIND` | 按 `nested-transforms` 2.5 的 `split` 一行；`grad(grad(x⁴))` 在 2 处为 48 |

## 三、论文读数（CC，截稿北京 12-04 20:00）

- 13 张表在冻结尖上全部有数，初步版标 `prelim-not-quiet`，冻结夜净窗重量替换；凡有 C++ 一列的一律用性能矩阵同一个 clang 与同一组选项（负责人 12-02：跨平台用 clang），meta 写明；D 类各格用同一种矩阵乘配置并写进 meta。
- 每项读数的定义以归档 `CC2027/eval/DESIGN.md` 与论文侧的 `DEV-CHECKLIST.md` 为准。

## 四、已定不在冻结前做的

都记在事项 `release-0-3-0`（`internal/work/release-0-3-0/`，定版后、发布 0.3.0 正式版前要做的事）：函数值不再绑定 `Program`（实现层；语义层的那一半在上表）、编译期求值器收成一套、`prl` 深入优化。
