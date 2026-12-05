# transforms/ 审计（给决策者，不进仓库）

核对基线：`Camel-fsh-dev` 工作树当前检出（HEAD `375a283ba1`）。行号是该检出的行号。路径相对 `src/`，另注明的除外。只读核对，没跑构建与测试；"已知失败"读自计划文件的标记，不是实跑。

## 一、与实现的差距（实现欠账）

### 用户面与模块

1. **用户的 `grad` 今天走 C++ 引擎**：`autodiff` 模块登记 `autodiff:grad`、`grad_aux`、`with_grad`、`with_grad_aux`（`stdlib/autodiff/operators.cpp:216-221`），不在 `std::cxx::` 下（`stdlib/std.cml:370` 的 `namespace cxx` 只有优化遍）。仓库里 `import … grad/with_grad … from autodiff` 的文件 518 个，`from vjp`（库）172 个（`test`、`examples`、`showcase`、`benchmarks`，`git grep -l` 计数）；训练用例 `test/cases/modules/optim/training.cml:20` 也走引擎。原则 9.9 与 12-05 裁定要求指向库、引擎进 `std::cxx::`。
2. **模块布局与本稿不同**：库的求导在模块 `vjp`（`stdlib/vjp.cml:116-243`），`jvp`、`vmap` 在 `transforms`（`stdlib/transforms.cml:24-35`），`stop_gradient` 在 `laws`（`stdlib/laws.cml:23-25`）。本稿定为 `autodiff`（求导库）+ `transforms`（三个算子与 `vmap`），见第三部分第 1 条。
3. **库覆盖不到引擎的全部算子**：据 `docs/design/program-transforms/route5-one-derivative-census.cn.md` §6 的读数（未重测），引擎能求导、规则集没有规则的 15 个：`nn` 的 `conv2d`、`batch_norm_train`、`max_pool2d`、`avg_pool2d`、`embedding`、`softmax_cross_entropy`、`softmax_cross_entropy_labels`，`math` 的 `erf_f`、`erf_d`、`erfc_f`、`erfc_d`、`sqrt_d`，以及 `pow`、`slice_sub`、`idx_take`。用户切到库之前要补齐（本稿 library 第 6 节"库能求导的算子不得少于引擎"）。
4. **规则右侧带不出匹配节点的 `with` 实参**：卷积、池化的律只能钉一个窗口（`stdlib/transforms/rule_expand.cpp` 拒绝右侧传上下文实参，同一份 census §6"窗口"一段）。属于规则语言的缺口，归 `graph-editing/`，但挡住第 3 条的 `nn` 部分。
5. **`has_aux` 两套写法不一**：库是另一个名字 `has_aux(f)`（`stdlib/vjp.cml:226`）加 `grad(f, has_aux: bool)`（`:243`）；引擎是 `grad`/`with_grad` 的第二个参数，只收常量 `true`（`stdlib/autodiff/operators.cpp:55`、`:81`）。本稿写成 `grad(f, has_aux: true)`、`with_grad(f, has_aux: true)`，机制见第三部分第 2 条。

### 骨架

6. **`reinterp` 不是一份走图**：`reinterp` 只是按规则集类型所在模块查宿主的表（`stdlib/transforms/reinterp_operator.cpp:43-60`，`registerReinterpHost` 在 `:143`）；`vmap` 用共享的 `ReinterpWalk`（`stdlib/transforms/vmap.cpp:997`），`jvp` 有自己的一整套走图（`stdlib/transforms/jvp.cpp` 5483 行，入口 `liftGraph` `:5317`，宿主登记 `jvp_operator.cpp:364-378`）。架构第 6 节要求一份走图。
7. **规则集不是带规则的值**：规则集值是空结构体 `export let rules: RuleSet = {}`（`stdlib/rulesets/jvp.cml:49-53`、`rulesets/vmap.cml:60-64`），族按 `RuleSet` 类型声明所在的模块名认（`reinterp_operator.cpp:48-57`）；规则查的是内核里按"族名 + 左边头的文本 + 元数"建的全局索引，头由前端从声明的语法读出（`kernel/include/camel/core/rule_index.h:105-139`，`collectRuleHead`）。没导入规则集模块时报 "no ruleset module is loaded (import rulesets.jvp)"（`stdlib/transforms/jvp.cpp:272-273`）；`transpose` 靠 `vjp.cml` 导入 `rulesets.transpose` 才找得到规则（`stdlib/vjp.cml:62-63` 与文件头注释）。这与原则 9.9、9.11"导入一个模块不改变任何遍"、架构"按算子编号取、不读规则头、不按名字查族"都不符。
8. **用户函数的 `#jvp`、`#transpose` 标签不被库读**：库的 `jvp` 遇到贴了 `#jvp` 或 `#transpose` 的被调函数按名拒绝（`stdlib/transforms/jvp.cpp:1796-1811`，"a rule tag this transform does not read"）；只读 `#vjp`（`jvp.cpp:809`、`:955`，`transforms/transpose/reverse_rule.cpp:4-11`）。原则 9.9 三种标签都是规则来源。
9. **`EACH` 没有处理**：`stdlib/transforms/` 里没有一处引用 `GCNodeKind::Each`；`reinterp`、`split`、`transpose` 遇到 `EACH` 怎样（拒绝还是走错路）未实测。本稿写了 `EACH` 在三个算子里的规则（skeleton 第 3、4、5 节）。
10. **图上仍有变量单元，梯度不经过它们**：`jvp` 遇到装着可导值的变量单元（`TupleType::isCell`，`kernel/include/camel/core/type/composite/tuple.h:258-266`）拒绝，消息 "Gradients do not flow through variables"（`stdlib/transforms/jvp.cpp:4702-4752`）。原则 3.5 说 `var` 一律化成 SSA、梯度照常经过。根子在建图（`evaluation/` 的欠账），这里是它在变换上的后果。
11. **`var` 形参被拒**：`jvp.cpp:5320-5333`。本稿按原则 3.5 写成"多交出的值，提升后同样多交出"。
12. **函数内部 `Ref` 的提升没找到**：原则 9.9 要求 `Ref<T>` 提升为装着值与切向的 `Ref`、反向化成按值的状态；`stdlib/transforms/` 里没有找到对应代码（只找到第 10 条的变量单元拒绝），未实测。
13. **递归**：尾递归改写成循环已有（`stdlib/transforms/tail_loop.cpp`）；树形递归 `jvp` 按名拒绝（`jvp.cpp:5418`，与原则一致）。但 `split` 还拒绝非尾的线性递归与互相递归（`stdlib/transforms/split_recursion.cpp:178-203`），本稿按分支残差的规则写成可以求导，见第三部分第 4 条。
14. **`vmap` 没有任何循环**：三种循环一律拒绝（`stdlib/transforms/vmap.cpp:940-990`，注释自认 12-02 的带掩码循环"not built yet"）；也没有先试 `LOOP` 改写成 `EACH`（12-05 裁定）。带批条件的分支：有效应拒绝已有（`vmap.cpp:440`）。
15. **`split` 的声明只写了 `float` 的形状**，另有合并算子 `split_transpose`（`stdlib/transforms/signatures/transforms.cml:82`、`:87`；该文件"for reference only, not compiled"）。本稿把"拆分时就把后一半转置好"写成实现可以做的融合，不作为用户可见的名字。
16. **后一半的类型带着原函数的资源**：`split.cpp:1895-1902` 给后一半声明 `function->resources()`，注释说"each half publishes the source's effects"。原则 9.9 说后一半只有纯的线性计算。是只多声明了资源还是效应节点真的进了后一半，未核实。
17. **重算是函数 `remat(f)` 加图上的标志位**：`remat` 复制函数体并置 `kGraphFlagRecomputeBackward`（`stdlib/transforms/remat_operator.cpp:1-14`，声明 `signatures/transforms.cml:135`），`split` 读这个位、整段只存形参（`stdlib/transforms/split.cpp:1446-1460`）。12-05 裁定改为标签 `#recompute`、删掉 `remat`；前奏里没有 `#recompute`（`stdlib/prelude.cml:64-75` 只有 `jvp`、`transpose`、`vjp` 三个标签）；没有块上的写法、没有策略参数。标志位本身也违反原则 2.3（图上存用户看不见的标记）。`ckpt.cml:15-18`、`autodiff.cml:42-47` 的注释仍以 `remat` 为名。
18. **转置的值端口与声明的类型不一致**：`transpose/signature.cpp:86-103` 为规则读了值的参数造值端口（11-25 裁定），注释自认 `Transpose<F>` 写不出这个形状；而 `stdlib/types.cml:297` 的文档说这种函数会被按名拒绝（`parameter-value-not-promised`）。两处代码文档互相矛盾，类型问题见第三部分第 3 条。
19. **遇到代码未知的函数值时不调用去函数化**：外层 `jvp` 遇到运行时才算出的被调函数直接拒绝，"jvp has no forward transform for this function"，没有原因、没有位置（`stdlib/transforms/jvp_operator.cpp:188`，`test/plans/feat/transforms/nested.plan.toml:69`）。本稿写成先按候选分派、候选未知才拒绝。

### 类型

20. **`Jvp<F>`、`Vmap<F>` 是无右边的声明，由 C++ 算**（`stdlib/types.cml:268`、`:275`，宿主的 `typeFunction` 在 `jvp_operator.cpp:367`）；没有 `Lift<F>` 这个名字。原则 5.6、9.9 要求写在库里、`jvp(f)` 的类型是库的别名 `Lift<F>`。
21. **`Tangent`、`AuxOf` 是 C++ 原语**（`kernel/core/type/typecall.cpp:34-44`）；按原则 5.6 能用 `match type` 写成 Camel。同 `types/` 审计第 18 条。
22. **离散值的切空间与原则相反**：`kernel/core/tangent_space.cpp:107-111` 让整数、布尔"没有切空间"，带一个离散成员的结构体随之也没有（`:55-66`）；另有一套"给用户的切向"`gradientTypeOf` 让它们取自己的类型、值为零（`stdlib/transforms/jvp.cpp:385-393`）。原则 9.9：数字与布尔有切空间，就是它自己的类型。两种说法并存，应收成一种。
23. **图上存的来历与孪生算子仍在**：`asLift` 出现在 4 个文件、`tangentArgs` 在 11 个文件（`kernel`、`compile`、`stdlib` 下）；`*_stated` 一族 16 个算子仍在（`add_stated`、`concat_stated`、`div_stated`、`matmul_stated`、`max_axis_stated`、`mean_axis_stated`、`mean_stated`、`min_axis_stated`、`mul_stated`、`reshape_stated`、`slice_stated`、`subtract_stated`、`sum_axis_stated`、`sum_stated`、`sum_to_stated`、`take_stated`，规则在 `stdlib/rulesets/*.cml`）。架构第 5 节要求形状作为标准残差、删掉它们。

### 诊断

24. **库的拒绝是运行期故障加自由文本**：`refusal_text.cpp` 用 `RuntimeDiag::RuntimeError`（`stdlib/transforms/refusal_text.cpp:446-491`），每次走图只记一个停点就抛出（`refusal_text.h` 的 `raiseRefusal`）；`std::macro` 阶段没有收集全部拒绝；注册过的 `NotDifferentiable`（`kernel/diagnostics/registry.tsv:185`，`0x000150`）只有引擎用。"函数值是在哪里选出来的"关联位置没找到。原则 9.9 两条都要求。

### 嵌套

25. **库的二阶导与组合多数还不出数**：`test/plans/feat/transforms/nested.plan.toml` 10 条里 7 条标 `known_fail`（`nest_square`、`nest_cube` 停在 `transpose_operator.cpp#refusalSentence`"parameter at position 3 reads a value this call does not carry"；`nest_named`、`nest_lambda`、`hessian` 停在 `jvp_operator.cpp:188`；另有 `confusion`、`nest_quartic`）；`compositions.plan.toml` 11 条里 7 条标 `known_fail`（`grad_vmap_f`、`vmap_grad_f`、`grad_vjp_g_zero`、`nested_grad_min`、`nested_grad_through_a_binding`、`hessian_of_a_quadratic`、`grad_of_grad_quartic`）。`jvp_vjp_f` 不在已知失败里。闭包规则（skeleton 第 6.1 节）没有做全。12-05 裁定二阶反向进 0.3.0 主线。

### 实现形态

26. **三个算子只有 C++，没有 Camel 定义**：`transforms:transpose` 是 `#op` 无体声明（`stdlib/transforms.cml:41-43`），`reinterp`、`split` 也只在不编译的签名文件里（`signatures/transforms.cml:60`、`:82`）。本稿按原则 10.4 写成"Camel 定义为语义 + `#impl` 原生内核"，见第三部分第 5 条。
27. **ONNX 导出是 C++ 导出器**（`stdlib/onnx/` 约 10,880 行，`exporter.cpp`、`lowering.cpp`），不是规则集上的 `reinterp`（原则 9.9）。归 `backends/` 施工。
28. **树与检查点**：`tree_leaves` 仍是建图器按 URI 认的内建（`compile/src/gir/tree.cpp:36`）；检查点内核运行时按静态类型走树。两条已在 `types/` 审计第 13、14 条，这里只引用。

### 已核对、与设计一致的（不是欠账）

循环的残差是 `LOOP` 的收集输出、每轮一个元组，后一半按轮读（`stdlib/transforms/split_loop_cut.cpp:14-35`）；分支的残差是每个分支一个 `enum`、每臂一个变体（`split.cpp:610-644`）；残差是 `lin` 的捕获、不进类型（`split.h` 头注释，`SplitHalves`）；变换在 `vjp(f)`/`grad(f)` 求值时做一次（`stdlib/vjp.cml:116-122`、`:184-190`）；转置为读值的参数留值端口（`transpose/signature.cpp:86-96`）；转置结果按图版本只建一次（`signatures/transforms.cml` 的 `transpose` 文档）；效应照抄、同步链保留、提升后的类型声明原资源（`jvp.cpp:417-420`、`:2961-2975`）；`jvp`、`transpose` 登记为纯、读图（`jvp_operator.cpp:383-390`）；树形递归按名拒绝（`jvp.cpp:5418`）；`first_with_as_param` 拒绝参数包、`var`、`constas`（`signatures/transforms.cml:150-171`）；`jvp` 参数表先原值后切向（`jvp.cpp:381-393`）；`#impl` 函数按 Camel 函数体求导（`jvp.cpp:4415-4432` 只在内核与函数体端口数不合时拒绝）；`random` 的键、`fold`、`split`、`uniform`、`normal`、`randint` 是纯函数、Philox 是 `#op`，全局流 `seed`/`next_key` 写资源 `rng`（`stdlib/random.cml:30-226`）；`ckpt` 的整体替换、清单、编译期叶子检查（`stdlib/ckpt.cml:22-68`）；`optim` 的 `init`/`update` 对参数树通用、用 Camel 写（`stdlib/optim.cml:96-170`）；`tree_map`、`tree_reduce`、`tree_unzip`、`tree_paths` 是 Camel（`stdlib/tree.cml:28-94`）；精度转换有前向规则（`stdlib/rulesets/jvp.cml:1809-1820`）。

## 二、旧文档里丢掉的

### `docs/design/program-transforms/README.cn.md`

- §1 的行数、"7 个闭包"读数：过程证据，不写。
- §2 `zip` 作为类型拆拼的第一条验收：归 `types/`。
- §3 规则文件路径、示例规则的写法（`x + w => func (dx, dw) { … }`）：规则写法另行设计，本稿只留接口。
- §3"线性原语只有十几个"的清单：规则库的内容，不写。
- §4.1 `Signature<F, h>`/`Lifted<F>` 的命名，"两条链"的拆箱表示：实现细节；类型改称 `Lift<F>`。
- §4.1 作者 10-31 的几段语录（分支先建区域、哨兵值、效应照抄三样）：过程记录；实质（切向逐轮累积、效应连同同步链与资源照抄）已写进 skeleton 第 3、6.3 节。
- §4.1"缺规则的诊断载体仍是运行期故障"：被原则 9.9（`std::macro` 阶段收集全部、注册诊断）取代。
- §4.2 循环"能测但分辨不出走序"的状态说明：现状，不写。
- §4.3"转置没有值参数、没有 `with` 列表"：被 11-25"转置要读的值有端口"取代。
- §5 `operandAsCompiled`（C++ 引擎展开前不许改写操作数）：对照引擎的实现约束，引擎冻结后不进设计。
- §5 验收对照 ADBench 的 GMM、BA、LSTM：归 `testing/`。
- §6 施工顺序：不是设计。
- §7 待定"转置规则头怎样标线性实参"：被值端口裁定取代；"元层读图的写法"：归 `graph-editing/`；"规则集作为运行时的值"：原则定为编译期值。
- §7 已定"规则集是空结构体 `RuleSet`、按声明认族、取值不取类型参数"：被原则 9.9/9.11 的"规则集是带规则与 `Lift` 的编译期值"取代；具体写法归 `graph-editing/`。
- §7 `vmap` 遇到分支、遇到带批条件的循环（12-02）：保留，写进 library 第 4 节。

### `nested-transforms.cn.md`

- §1 为什么嵌套曾经做不到：过程。§2.1–2.5 的实质（求值时做完、闭包规则、规则互相覆盖、提升转置出的闭包、闭包三条规则）保留在 library 第 5 节与 skeleton 第 6.1 节。
- §4 对 GNC 定义的改动：ECOOP 一侧，不写。
- §5 迁移代价（`split` 输出形状改动波及金标）：过程；2^k 的增长保留。
- §6 待负责人定的三项：2.1–2.3 已在做；两套收口由 12-05 裁定取代；附录 A.2 运行时分派**未见裁定**，本稿写成"先去函数化、候选未知则拒绝"，见第三部分第 6 条。
- 附录 A.1（`#macro` 提前做）：保留（skeleton 第 1 节）。A.3（不透明算子、块算子要声明规则）：保留。A.4 与 JAX 的对照：只留一句（library 第 5 节）。

### `m6-combination-numbers.cn.md`

- 三组组合的期望值、有限差分的步长与误差界：归 `testing/`。
- `remat` 的"残差数下降"读数与"今天没有那个数"：`remat` 已改为 `#recompute`；残差个数就是前一半多交出的值，读数归 `testing/`。

### `vjp-parity-baseline.cn.md`、`route5-one-derivative-census.cn.md`

- 两份求导表的键级对照（`scripts/vjp-parity.mjs`、豁免清单、分组 A–F）、用例计数、车道安排：过程与读数，不写；"两边各能对哪些算子求导"作为对照的一层写进 library 第 6 节。
- 引擎独有、库要补的 15 条律与"一条律只钉一个窗口"：作为欠账列在第一部分第 3、4 条。
- 机器算子（`:tangent/*`、`:struct/*`）不搬：引擎冻结后无需设计。

### `docs/design/training/`

- README §1 的 DDPM 证据：过程。
- §2 原则第 3 条"放宽只在 `@numeric(...)` 授予时"：写法已改为标签（12-05 `#requires` 那条一并改掉 `@numeric`），数值许可归 `operators/`。
- §3.4 `Device<T>` 按字段分配、§4.2 数据一次上传加 `gather`、§4.3 `#gpu` 的 `train_step`、§4.4 搬运是普通效应：归 `gpu/`（原则 13.3）；本稿只留接口。
- §3.6"展开在类型确定之后、自动微分之前"：归 `types/`（原则 5.5 实例化时展开）。
- §4.1 Philox 的位运算细节（`(bits >> 8) * 2^-24`、无偏拒绝、Box–Muller）：库的实现文档，不进设计。
- §5 算子支持矩阵（`camel inspect --ops --support`、CI 比较）：工具，归 `testing/` 或 `pipeline/`；"由定义图推出反向"保留为"有函数体的函数，变换进入函数体"（skeleton 第 2 节）。
- §6 混合精度的规范语义（bf16 的二次舍入定理、矩阵乘在 f32 中累加）：归 `operators/`；本稿只留"转换的导数是反向转换"与 `change_precision` 的分界。
- §7 显存分析 `camel inspect --memory`：原则里没有，归 `pipeline/` 工具或删。
- §7"重计算区域里用带状态的 `randn` 拒绝"：被原则 9.9"重算只动纯节点"取代（效应的值总是残差，不必拒绝）。
- §8.1 `Bytes` 与文件接口：原则 11.1，归 `modules/`（标准库）或 `arrays/`（数据块）。
- §8.2 检查点：保留（training 第 6 节）；`.ckpt-previous` 等具体名字与平台原语留在库文档。
- §8.3 分片读取与预取：归 `streams/`。§8.4 百万步耐久测试：归 `testing/`。
- §9 多卡：归 `gpu/`（原则 7.6、13.4）。
- §10 分工表、§11 阶段与验收、§12 待定 T1–T5：过程。T1（数组不作树的内部节点）保留；T2（重复用键给提示）丢掉；T3 由 `#recompute` 收口；T4 归 `streams/`；T5 已做。
- `bytes.cn.md`、`checkpoints.cn.md`、`implementation.cn.md`、`tree.cn.md`、`type-arguments.cn.md`：实现与实测记录；`type-arguments` 的内容归 `types/`（原则 5.9）。

## 三、原则里的问题（只报，不改）

1. **求导库的模块名原则没说**。9.9 只说"`grad`、`with_grad`、`vjp`、`jvp`、`vmap` 都在库里"，12-05 说用户的求导指向库。本稿选 `autodiff`（求导）+ `transforms`（三个算子与 `vmap`）+ `rulesets.*`，`stop_gradient` 从 `laws` 移进 `autodiff`；理由是 `autodiff` 已是用户写惯的名字，引擎进 `std::cxx::` 后这个名字空出来。请确认。
2. **`has_aux` 原则没有**，而两套实现都用"普通 `bool` 参数、只收常量 `true`、它决定结果类型"的写法，与 5.4"值进入类型只经 `constas` 参数"相抵，`has_aux: false` 被拒也是一条特例。候选：`constas has_aux: bool`（`false` 即普通形式）；或换成两个名字。本稿只写了调用形式，没定机制。
3. **转置的类型取决于函数体**。9.9"转置要读的值有端口"让 `transpose(f)` 的签名随"规则右侧读了哪个参数的值"而变，这是图的事实，不是类型的；而 5.6 说由参数算出的函数类型（`Vjp<F>` 等）都写成库里的类型函数。`vjp` 的路径上不会出现值端口（`lin` 只接切向），只有用户直接 `transpose` 一个读了参数值的函数时才有。需要一句话说明这个类型怎样给出（像残差一样"按图填"，或限定 `transpose` 只收不读参数值的函数）。代码里两处文档也互相矛盾（第一部分第 18 条）。
4. **递归只说了树形**。9.9 拒绝树形递归，理由是"反向只能是一条线"；非尾的线性递归与互相递归没说。本稿按"分支的残差是和类型"加 5.2"递归经过 `enum` 允许"推出它们能求导（残差是带递归的 `enum`），代码今天拒绝。请确认这条推论。
5. **调用代码未知的函数值**（nested-transforms 附录 A.2 运行时分派）没有裁定。本稿写成：先调用共用的去函数化按候选分派（9.1 的"调用共用的实现自己处理"），候选未知才拒绝——这是推论，不是裁定。另一条路是让外层变换在运行时对那个值做变换（9.1 允许运行时做变换），代价是导数函数带读图访问、缺规则成为运行时故障。
6. **`find`、`race`、流在变换下怎样，原则没说**。本稿只写了按位置收集、按位置保留的 `EACH`（与 `evaluation/concurrency` 初稿"共享输入的余切按确定的合并树相加"一致），没写早停的 `EACH` 与流。
7. **规则产出的节点带什么数值许可**，7.5 只说"内联、展开定义图时许可随节点保留"。本稿推为"带被替换的原语节点上的许可"。请确认。
8. **"输出图里没有回传闭包"的读法**。9.9 这句与架构第 5 节"残差仍是闭包的捕获"字面上相抵。本稿的读法：不以闭包链作残差，被调函数的残差是值；`vjp` 交出的回传函数是一个代码静态、捕获残差的闭包。建议原则改成这种说法。
9. **两个 `Lift`**。9.9 同时说"规则连同它的 `Lift` 类型函数由规则集模块导出"（作用在值的类型上）与"`jvp(f)` 的类型 `Lift<F>` 是求导库定义的类型别名"（作用在函数类型上）。本稿把两者写成同一个规则集类型函数的两种用法，库的 `Lift<F>` 是它在前向规则集上的别名。措辞可再明确。
10. **三个算子的实现形态**。原则第 1 节要求全程序变换用 Camel 写、C++ 只留最小内核；10.4 把 Camel 定义 + `#impl` 原生内核定为"常用而热"的形态；架构第 6 节写"先用 C++ 做对、再写成 Camel"。本稿取 10.4 的形态。用 Camel 写 `reinterp` 需要在 `edit` 块里按规则右侧造节点，依赖 `graph-editing/` 的设计；若 0.3.0 做不到，请决策者定 0.3.0 的落点。
11. **`#recompute` 的策略参数**原则只说"可以带"，没有词汇。本稿只写了含义（哪些中间结果仍存），名字与取值留给求导库。
12. **`#vjp` 只给反向**时前向模式怎样，原则没说。本稿写成与 JAX `custom_vjp` 相同：前向与以它为内层的嵌套前向在它处拒绝（与实现的"线性桩"做法一致）。
