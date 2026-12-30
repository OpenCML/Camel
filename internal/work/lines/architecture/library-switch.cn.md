# 两件大切换的施工方案（求导入口换库版本；默认 std::opt 换 Camel 版）

标记：〔读〕＝读到确认（带文件:行号）；〔推〕＝推测，施工前要验。

## 0. 结论先行

- **甲的实质是换模块归属加补缺口，不是重写。** 用户的 `jvp`/`vmap` 已经是库版本；要换的只有 `grad`、`with_grad`，以及把 `vjp` 从模块 `vjp` 挪到 `autodiff`。
- **乙的实质是让 `std:opt` 这个名字转去跑 `opt::optimize`。** 前置里只有“零实参内联”和功能对齐真挡；代价模型、represent、jvp 走 ReinterpWalk 都可以切后做。最大的实际障碍是编译时间和“同一张图”。
- 三处设计与现状不符，先记下：
  - `std::cxx::opt` 这个名字**没有注册**〔读〕：`std.cml:431` 起的 `namespace cxx` 只有 inline/small/arm/hybrid/devirtualize/specialize/fold/algebra/saturate/cse/dce/order；`docs/design/optimizer/README.cn.md:80` 写的是有。
  - `opt.cml` 的 `optimize_round`（`:751-754`）把用户 `rules` 放在 rewrite 阶段，没有设计 `std-opt.cn.md` 的独立饱和步骤；`std::opt` 也没有 `rules=`、`cost=`。
  - C++ 默认 `std::opt` 本身每轮已经调 Camel 的 `opt::fuse`（`std/cxx/opt/generic/generic.cpp:2550`）〔读〕，所以默认路径现在就已依赖加载 opt 库。

## 1. 现在各走哪条实现

- `grad`、`with_grad`：`import { grad } from autodiff` → 内建 C++ 模块 `autodiff`（`src/stdlib/autodiff/module.cpp`），声明在 `autodiff/signatures/autodiff.cml:53,61,71,77,84,91`，算子声明与解析在 `autodiff/operators.cpp:335-390`，引擎是 `autodiff/pullback.cpp`（7496 行）。`src/stdlib/autodiff.cml` 只有文档注释（`:48-51`）。〔读〕
- `vjp`：库版本，模块名还叫 `vjp`（`src/stdlib/vjp.cml` 约 `:115-122`）；同文件另有库版 `grad`（约 `:190-199`）、`with_grad`（约 `:210-219`）、单独的函数 `has_aux`（约 `:230-240`）。〔读〕
- `jvp`、`vmap`：`from transforms`，就是库（`reinterp<规则集>`，`transforms.cml` 约 `:22-26`）。引擎没有 jvp。〔读〕
- `stop_gradient`：在 `laws`（`operators.cpp:372` 注释），两条路共用。〔读〕
- `prelude` 里的 `vjp` 是规则标签（`prelude.cml:121`），不是函数。〔读〕
- `std::opt`：`std.cml:243-266` 一带的 `native … from 'std:opt'` → `std/cxx/opt/opt/opt.cpp` 的 `optimizeKernel`；内部先跑 `std::defunctionalize report=false`（`opt.cpp:25`），再 `simplifyGraph` 最多 16 轮。〔读〕
- `opt::optimize`：Camel 版，`opt.cml:779-783`；Camel 遍由参考执行器 nvm 解释执行（`graph_caller.h` 的说明，`std/nvm/nodevm.cpp` 安装）。〔读〕

库版本已覆盖：
- 微分表：`vjp-parity` 通过，301 条律，引擎 141 个注册；`0 reverse-only、0 new`；反向有的键前向都有（`--closure` 0 missing）。引擎独有只剩 3 个豁免：`stream`、`atoi→i32`、`atol→int`（`scripts/vjp-parity-exemptions.tsv`）。〔读，本次跑出〕
- 嵌套 `grad(grad(cube))` 输出 12.0（`autodiff_library_reverse.plan.toml:467-475`）；`#recompute`（`transforms/split.cpp:3315`）；`conv2d`、两种 pool 的库版反向与引擎一致（`library_conv2d_both_legs.cml`、`library_pool_both_legs.cml`，12-25）。〔读〕
- 注意：`library_reverse_nn.cml` 文件头“库版 conv2d 被拒”是 11-28 的旧话，已过时；`embedding` 库版一路**没有找到正例**，待核。

测试走旧还是新（按 `test/cases` 里 `.cml` 文件数）：
- 从 `autodiff`（引擎）导入 grad/with_grad/vjp：409 个文件；从 `vjp`（库）导入：304 个；两者都导：82 个。
- 引擎导入按目录：modules/autodiff 170、compile/transforms 92、modules/onnx 36、nn 21、tensor 19、tiles 17、linear/loops 10，其余零散。
- 引擎计划：`feat/modules/autodiff.plan.toml`（243 项，其中 44 项预期非零退出）、`autodiff_inspection`(14)、`autodiff_value_with`(8)、`remat`(4)。库计划：`autodiff_library_reverse`(82)、`autodiff_library_forward`(15)。`compile/transforms.plan.toml`(242) 两种混用。
- 台账 `test/cases/repo/tools/autodiff_migration_ledger/baseline.json` 记着 148 个引擎用例换库导入后通过，但录自 `f0ac95604`（12-02 的二进制），**已过时**。

## 2. 库版本还缺什么

**先要一个实数**：下面按构造列，但“多少现有用例换导入后会红”只有在当前尖上跑 `scripts/autodiff-migration-ledger.mjs` 与 `autodiff-parity.mjs` 才知道。这是甲的第 0 步。

真缺口（引擎能做或设计要求能做，库不行）：
- **运行期才定的函数值**：`compositions.grad_vjp_g_runtime_choice` / `_runtime_if` known_fail（`feat/transforms/compositions.plan.toml:65-90`，拒句“a call through a function value whose code is chosen at run time”；`jvp.cpp:2990` 一带）。设计原则 12.1 要求先去函数化。**可一次解决**：在库变换前接一步去函数化（共用实现），不逐形状补〔推〕。引擎对应的正例见 `autodiff.plan.toml` 的 `grad_function_value_*`。
- **has_aux 作 `constas` 参数**：库里是单独函数 `has_aux(f)`，只支持 float 的 aux（种子 `(1.0, 0.0)`）；`vjp.cml:243-246` 注释说现在声明不出来。设计 `library.cn.md` §3.3 已定形态。
- **闭包组合**：`wrap(wrap(sq))`（卡 C-1216-1196）、`nested.confusion` 两项 known_fail（`feat/transforms/nested.plan.toml:73-81`，拒句“call of a closure made in the body over a value that moves, of no ordinary parameter”）、`jvp_closure_call.tuple_closure_pair_same_signature` known_fail（卡 1177/1189）。可能在 jvp 迁到 ReinterpWalk 时一起解决〔推，未证实〕。
- **嵌套 grad 捕获变量的切向（卡 C-1216-1225；1177 合入与甲的前置）**：引擎（`from autodiff`）不接受「内层闭包捕获 x」形（7/7 拒绝：`cannot differentiate through this call of a function value`）；引擎惯用形（y 为 with 参数、x 走普通参数、内层具名）7/7 正确数（2、3、4、2、3、2、2）。库版在主线 7/7 拒绝（`jvp … cause signature`）；1177 收窄后同样保持拒绝。甲0 清单带上这两条引擎读数。
- **用户自写的 fold 形状 split 认不出**：卡 C-1216-1203。
- **循环体里调用写捕获变量的函数**：`autodiff_library_reverse.plan.toml:426`（`refuses_write_in_loop`）。引擎是否接受未核。
- **循环状态形状**：`int_array_state_last` 被拒（“split does not build this function”）；`f16` 张量状态到梯度核被拒（同计划 `:709`）；`split_loop_cut.cpp:176-465,800` 是循环形状拒绝点。引擎侧是否接受要靠对照读数分清。
- **`range` 上的 each**：`jvp.cpp:6190` 有拒绝点；引擎是否接受未核。
- **设备放置的代码**：12-04 读数“库写法加 `tiles::compile` 停在 transpose has no transpose”（归档 `CC2027/eval/SYNC-1204.cn.md`），之后是否修好没核。
- **ONNX 导出库版梯度**：导出器按引擎生成的 (值, pullback) 递归形状识别（`onnx/exporter.cpp:2585-2620`）；库版只见一个导出用例（`export_library_gradient.cml`），引擎版 onnx 用例 36 个。切换后能不能导出是风险点〔推〕。
- **`embedding` 库版反向**：待核（见 §1）。
- **性能**（不是功能缺口但会挡）：见 §6 末与“最大风险”。

不算缺口（设计规定拒绝，引擎也拒）：`each arrived`、过滤 each、keyed each、流（`autodiff.plan.toml` 的 `filtered_each_refused.*`、`grad_through_stream.*`、`identity_each_refused.*`）、树递归（`jvp.cpp:8920-8980`）、函数值递归（库计划 `:210`）、写变量、读模块值的 `#vjp` 规则（库计划 `:152`，引擎同样跑不通）、错误梯度类型的规则（`:162`，库更严是对的）。
不挡切换：`vmap` 过循环被拒（清单 #60，与 grad 入口无关）；math 初等函数缺 33 个键（C-1216-1204，引擎同样没有）。

共用一次解决的归类：
- 一步去函数化 → 运行期函数值。
- `constas` 进返回类型（一处语言/类型能力）→ has_aux 四种写法。
- jvp 并到 ReinterpWalk → 闭包、each 类〔推〕；**不建议拿它当切换前提**。
- 其余是 `split`/`transpose` 的独立缺项，按卡修。

## 3. 前置哪些真挡

甲：
- **jvp 建在 ReinterpWalk 上：不挡。** 用户 `jvp` 已是库，库 `grad` 已在用现在这套 jvp；这是内部重构（`reinterp_walk.h:1-30` 讲了为何分开走，`jvp.cpp` 9356 行）。但 `internal/plans/release-0-3-0-plan.cn.md:129` 写着“前提是骨架重构与二阶反向先完成”，要不要解耦见问题 1。
- **二阶反向：基本已满足**（嵌套 grad 正例通过）。
- **去函数化用 Camel 写：不挡。** 调现有 C++ 共用实现即可（`defunctionalization.cn.md`：实现只有一份）。
- **has_aux、缺口清单、对照读数：挡。**

乙（门槛〔读〕`internal/work/release-0-3-0/weeks.cn.md:50`：同一张图、闸门持平、编译时间同量级）：
- **零实参内联：挡**（同一张图）。`opt.cml:591-614` 只有 1–8 元的 `unfold`。改动小；零元模式 `h()` 规则引擎是否支持要先验〔推〕。9 元以上同理。
- **功能对齐：挡**（`impl-debts` 二#77/#78）：Camel 版缺去函数化步骤、常量分支裁剪（C++ `generic.cpp:352-590,1845`）、`foldStaticAccess/Fill/LiteralSequenceRead`（`:1450-1600`）、specialize/devirtualize、入口内联与调用一次的内联政策（现读数 `rounds.by_cpp` 12 节点对 `by_camel` 14 节点）。
- **去函数化用 Camel 写：不挡。** Camel 版 `optimize` 里显式写一步 `std::defunctionalize<report: false>`，在组合定义里写明的步骤不算隐式插遍。
- **represent 用 Camel 写：不挡。** `std::opt` 不需要它〔推〕。
- **提取代价模型（调用按被调总代价、循环乘轮数）：不挡。** 现状每节点记录价或 1.0（`graph/read.cpp:868-906`），C++ `std::opt` 根本不做代价提取；默认规则集下内联另有 score/charge。它影响的是用户规则在“调用/循环”间取舍的质量，切后做。
- **去掉 `--max-macro-*`：与两件切换都独立**，任何时候可单独合。
- **jvp 走 ReinterpWalk：与乙无关。**

最短路径：
1. 甲：量缺口 → 引擎先挂 `std::cxx::` → 补 has_aux 与缺口卡 → 一次翻转。
2. 乙：注册 `std::cxx::opt` → 补零实参与功能对齐（以规范图差分为闸）→ 库加载与编译提速 → `std:opt` 内核转到 `opt::optimize`。
两件可并行，各占一条车道；唯一交点是甲 3 的“变换前去函数化”和乙的去函数化步骤用同一个入口。

## 4. 切换后的编译时间

已有读数（全部是旧树、构建机不安静时的初步读数）：
- 归档 `Camel-Archive/CC2027/eval/results/prelim-2026-12-04/paper-data/optimizer/README.md`（约 `:44-100`，树 `da7c07491f8a`）与 `phases.csv`；`SYNC-1204.cn.md:166`：
  - 遍阶段：Camel 五个单遍 inline/fold/cse/algebra/dce 约 150–172 ms，C++ `std::opt` 62–80 ms（2.0–2.4 倍）。
  - 总运行 p1：Camel 约 254–288 ms，C++ 约 78–97 ms；库重载 Camel 184 ms 对 C++ 约 20 ms。
  - 优化后运行时间在噪声内相同；3 个程序规范指纹相同。
  - 局限：这是逐个点名单遍（每个都重载 opt），**不是整条 `opt::optimize`**。
- `internal/reports/2026-12-25-module-cache-readings.cn.md`：导入 opt 的小程序编译 CPU 不开缓存 249.9 ms、热缓存 278.9 ms；空程序 33 ms（构建机，只作参考）。
- 后续 `lines/module-cache/history.md`：C-1216-1131 后 `p_opt` 热 CPU 448.0→370.2 ms（不同批次，不可与上条相减）；C-890（规则头按名存）已合；C-1216-1128 在做。
- `opt-speed/history.md:48`：链长 128 的 C++ `std::opt` 5292 ms（12-03）。同目录记录过 Camel 侧 worklist 试验慢 2.4–31.8 倍，根因是草稿上 `users()` 线性（`lines`/`perf/history.md:380`）。
- **整条 `opt::optimize` 对 `std::opt` 在大程序上的读数：没有。** Camel 遍按 1e3–2e4 节点线性增长的修后读数：没找到。

能缓存什么：
- 标准库单元的声明与规则：`.cmc`，安装时预生成；规则单元能否命中仍在改进（890/1128）。
- 遍自身那张“工具程序”：由 `compileAsProgram` 建（`kernel/runtime/definitions.cpp:397` 一带），按 `modules-units.cn.md:68` 它**自己不读写缓存** → 每次编译都要重建，是首选缓存点。导入单元仍按普通单元缓存〔推〕。
- 变换结果：按 (变换, 规则集, 源图) 作事实缓存，进程内（`transforms/skeleton.cn.md` §1）；跨进程不留〔推〕。
- 用户程序优化后的图：没见缓存〔推〕；要缓存需单元键含流水线与参数。
- 缓解不了的：解释执行本身。要靠 users 索引、少轮数（按函数增量）或让遍走快后端（JIT），后两项没读数。
- 测试面：`std::opt` 在 120 个 plan 文件出现 1249 次（`test/vars.toml` 的 `run_opt_nvm`），单次多出的几百毫秒会直接进闸门时间，部分 `timeout_ms` 可能要动〔推〕。

## 5. 分段（每段独立可合）

行数都是估计〔推〕。

### 甲

**甲0 量缺口（不改产品代码）**
- 做：当前尖上跑台账与 parity 输出对照，按拒句归组，更新 baseline；核 §2 里标“未核”的各项。
- 文件：`scripts/autodiff-migration-ledger.mjs`、`…/baseline.json`。
- 验收：`repo/tools/autodiff_migration_ledger`。
- 风险：台账只换 import，`has_aux`、模块名冲突类用例要单列。

**甲1 引擎挂到 std::cxx（只增）**
- 做：引擎的 `grad`、`with_grad`（含 aux 形）放进要显式导入的模块 `std.cxx.autodiff`，不进 prelude 与 `std.cml`；`std::mem::blocks()` 说明源码里能调 `std::` 函数。旧 `autodiff` 名暂不动。
- 文件：`std.cml`、`autodiff/signatures`、`autodiff/module.cpp`、`operators.cpp`。约 +100–200。
- 验收：新增几例（标量、多 with、has_aux、函数值分支）直接用 `std::cxx::` 名；`autodiff.plan.toml` 不变。
- 风险：算子 URI `autodiff:*` 写死在算子表、拒句和签名里，C++ 模块改名让出 `autodiff` 时要一起改。

**甲2 库的接口补齐**
- 做：先做一个小探针：`when has_aux` / `when !has_aux` 两个重载，或返回类型用 `static` 分支——现有语言能否写出来（类型函数收编译期值实参记在欠账里，`impl-debts.cn.md:99` 一带）。写得出就做 `constas has_aux`，删函数 `has_aux`；`transforms` 导出 `reinterp`、`split`（`library.cn.md` 的模块划分）。
- 文件：`vjp.cml`、`types.cml:242-260`、`transforms.cml`。约 ±150。
- 验收：`has_aux_library.cml`、`autodiff_library_reverse.plan.toml`、`has_aux_refused_shapes` 三句拒绝。
- 风险：语言能力不够时这段变成前端活。

**甲3 补缺口（并行小卡，各自合）**
- ① 变换前去函数化 → `compositions.grad_vjp_g_runtime_*` 摘 known_fail（`transforms/*.cpp` 入口，约 100–200）。
- ② 闭包：1196、1177、jvp_closure_call pair → `feat/transforms/nested`、`jvp_closure_call`。
- ③ 1203 用户 fold → `feat/transforms/split`。
- ④ 循环里写捕获变量、整数数组状态、f16（只补引擎确实能做的）→ `autodiff_library_reverse`、`loop_gradient`。
- ⑤ 设备放置与 ONNX：引擎版 tiles/onnx 用例换库导入全过 → tiles、onnx 计划。
- ⑥ embedding 正例 → 改写过时的 `library_reverse_nn.cml`。
- 风险：⑤ 最大，可能要改导出器识别的形状。

**甲4 翻转（一笔）**
- 做：库内容并入模块 `autodiff`（导出 vjp、grad、with_grad、stop_gradient 与类型）；删模块名 `vjp`（1.0 前不留别名，原则日志 12-05）；C++ 原生声明只剩 `std::cxx::`；用例 `from vjp` → `from autodiff`；对照用例改 `std::cxx::`。
- 删：`vjp.cml`、`autodiff/signatures/autodiff.cml`、函数 `has_aux`、台账脚本与 baseline；`scripts/lib/autodiff-cases.mjs` 的 `LIBRARY_NAMES` 改。
- 规模：源码约 ±300；用例机械改 600+ 文件次。
- 验收：`autodiff*`、`remat`、`compile/transforms`、`transforms/*`、`onnx`、`nn`、`nn_laws`、`tiles` 各计划，加全后端快层。
- 风险：大批机械改容易生重复（按“整理类先看净行数”盯）；与在飞枝冲突多，要挑空档。

**甲5 集中对照** 同批用例比结果与速度，读数交负责人定删（release-plan `:129`）。`vjp-parity` 保留到引擎删除为止。

切换后只剩对照用途的代码〔读行数〕：`autodiff/pullback.cpp` 7496、`builtin_rules.cpp` 828、`operators.cpp` 394、`module.cpp` 80、`rules.cpp` 49，约 8.8k；另有 `math/module.cpp` 与 tensor 模块里向 `DerivativeRegistry` 注册的反向规则。**不能算对照的**：`kernel/core/derivative.cpp`、`tangent_space.cpp`——库的 transforms 还在用（`findTangentSpace` 5 处、`findRule` 1 处）。

### 乙

**乙0 注册 std::cxx::opt** 现有 C++ 流水线多挂一个名字。`std.cml`、`opt.cpp`，约 +40。验收 `feat/opt/cxx_isolation` 加一例。

**乙1 清死码与零实参** 删 `opt.cml` 约 `:422-583` 无调用方的旧展开代码（约 −160）；补零元与 9 元以上 `unfold`（+30）。验收 `camel_inline`、`camel_inline_order_edge`、`camel_passes`。

**乙2 差分闸** 脚本：语料上 `std::cxx::opt` 与 `opt::optimize` 各接 `std::jgir canonical=true` 比图，另比输出。先出差异清单，报告式，不设闸。约 +150。

**乙3 功能对齐**（按乙2 清单分卡）去函数化步骤 → 分支裁剪与静态取值折叠 → specialize/devirtualize → 内联政策与入口内联 → 饱和步骤收 `rules=`，加 `cost=`。约 +300–500 Camel。验收 `camel_optimize`、`defun`、`camel_passes`，乙2 差异归零或逐条记缺陷。风险：Camel 遍有过崩溃史（缓存元数不符 C-809、`pass_word` 越界、default_inlines 的 GraphInvalid、跨单元模板 SIGABRT C-787），扩量会再暴露。

**乙4 编译时间** 先量整条 `opt::optimize`（空、中、1e4 节点，冷热各一）；缓存遍的工具程序（`definitions.cpp:397,630`、`userdef.cpp:245-290`）；继续 1128；按读数修热点（`users` 索引）。验收：读数达问题 3 的线；module_cache 计划。风险：这段工作量最不确定。

**乙5 翻转** `std:opt` 内核改成 `applyRegisteredPass(program, "opt::optimize …")` 转参数（同 `opt.cpp:43`、`generic.cpp:2550` 的先例）；不让 `std.cml` 直接 `import opt`，否则任何 `std::` 流水线都要背规则与张量库。`check_screens`、`settle_runs` 挪到 `std::cxx::opt`（6 处用例）。约 −50 / +60。验收 `feat/opt/*` 加全后端快层。风险：闸门时间上涨、超时。

**乙6 去掉 --max-macro-***（独立，随时可合）`execute/limits.h:46-56`、`limits.cpp:123-144`、`context.h:96-101,438-439`、`tools/camel-cli/config.cpp:397-398,799-801`、`std/macro/eval.cpp:79`；上限改为 `std::macro` 的 `with` 参数。改 `consistency/limits.plan.toml`（约 `:508-527`）、`linear/hof_declared.plan.toml:32-44`、`trans/macro.plan.toml:320-322`、`test/tools/gc-mode.mjs:45-46`。约 ±150。

切换后只剩对照用途：`std/cxx/opt/` 约 8.8k 行 .cpp（generic、inline、algebra、rewrite、screen、budget、opt）。**不算**：`defun/`（约 2.5k，仍是唯一去函数化实现）以及 `order` 等别处在用的遍。

## 6. 已定

1. 甲0 到甲3 不等 jvp 的骨架重构，现在就做。翻转（甲4）之前要有三样：缺口清单里没有不明原因的红；对照读数；循环里调用 `grad(f)` 不每步重做转置的证据。翻转与骨架重构的先后，届时带着读数定，在此之前甲4 不放行。
2. 翻转后用例就地改用库版，另留约 20 项 从 `std.cxx.autodiff` 导入的对照；大范围对照由脚本换名批量跑，不进计划。
3. 编译时间先量再定线：整条 `opt::optimize` 对 `std::cxx::opt`，空、中、一万节点，冷热各一，同时看比值随节点数怎么变。没有读数以前不写数字。
4. 只留 `std::opt` 一个名字；`opt.cml` 的 `optimize` 是它的实现，不作可点名的遍。
5. `check_screens`、`settle_runs` 随 C++ 实现去 `std::cxx::opt`，Camel 版不收。

遍自身的工具程序怎样进缓存，由 `one-builder.cn.md` 的 S4、S6 解决，这里不另做一套。
甲2 的探针若表明现有语言写不出 `has_aux`，停下来报例子，不自行加语言能力。

## 最大风险

1. **库版梯度的运行期性能。** 12-04 读数：梯度/前向 库版 14.91、86.27、8.35 倍，JAX scan 2.39、2.79、1.32 倍，且含每步运行期转置（归档 `SYNC-1204.cn.md`，12-03 构建）。之后的复读没找到。设计说变换按源图缓存成事实、不依赖 `std::macro`，切换前要实测 `std::fvm` 下循环里调用 `grad(f)` 是否每步重做转置；是的话翻转会让用户程序明显变慢。
2. 乙的编译时间：解释执行的优化器进默认路径后，每个带 `std::opt` 的运行都变慢，含整个测试闸门。
3. 缺口实数未知：台账旧了 4 周。
