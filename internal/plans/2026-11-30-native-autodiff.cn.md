# 原生求导：Lang 库接过 `with_grad`

负责人 2026-11-29："原生求导这个要做，且要做好。"由决策者这边接手，子代理在本机容器里做，枝名 `dm/autodiff-*`。设计是 `docs/design/program-transforms/README.cn.md`（第 4.4 节"求导是库"、第 6 节第 3–5 步），现状读数是 `internal/reports/2026-11-30-library-autodiff-coverage.cn.md`。

## 要达到的样子

`with_grad`、`grad`、`vjp` 都是 `vjp.cml` 里用 Lang 写的组合：`transpose(split(jvp(first_with_as_param(f))))`，规则在 `rulesets/` 里；用户写的求导全走这条路。C++ 求导引擎留作对照（负责人 11-26），由差分测试比对两条路，不再是任何用户入口的默认实现。

"做好"的标准：
- **不静默给错数**：做不到的形状拒绝，并点出函数与原因；
- **三方对照**：库、引擎、有限差分逐个比，余切用不均匀的值、形状用非方阵；
- **覆盖引擎的全部用法**：现有用 `autodiff` 求导的用例（326 个文件）全部迁到库上，结果与引擎一致；
- **主例跑在库上**：CC 稿的运行示例（数据决定轮数的循环、结构体权重、形状不定的张量），以及导出它的反向 `Loop`。

## 分步（每步一枝或几笔小枝，做完就合）

| 步 | 内容 | 规模（估计） |
|---|---|---|
| A1 | 转置规则：向量乘矩阵的余切（`ct_of_b`、`ct_of_b_stated`）与矩阵乘一族的排查；多层矩阵乘的 `matmul_stated_t` | 小 |
| A2 | 以 `with` 值传给被调函数的权重：切线沿 `with` 实参传进被调函数 | 300–600 行 C++ |
| A3 | 库里的 `with_grad` 与 `ValueAndGradient<F>` 类型；`has_aux` 的一般形式 | 约 60 行 Camel 起 |
| A4 | 形状不定的张量作为残差 | 300–800 行 |
| A5 | 递归的被调函数与数据决定轮数的循环：`split` 与 `transpose` 能处理它们 | 800–1800 行，单点风险最大；先写设计页再动代码 |
| A6 | 二阶导数（`grad(grad(f))`） | 待 A2、A5 后读数再定 |
| A7 | 迁移：`autodiff` 的求导用例全部改用库，与引擎结果逐个比对；`with_grad` 的默认入口换成库 | 机械，量大 |

A1、A2 在 `dm/vjp-correct` 上做；A3 与 A4 可以并行；A5 先出设计页由决策者审定。每步交回带三方对照的读数。

## 与 CC 稿的关系

截稿前运行示例的 `with_grad` 仍走引擎，论文写"求导的规则用 Lang 写成"。A1–A5 都过、主例在库上三方对照一致之后，才把运行示例切到库，并告诉论文会话；读数与覆盖范围放进归档仓库 `CC2027/eval/results/<tip>/`。

## A7 现状

读数日期 2026-11-30，枝 `dm/autodiff-a7`（含 a3、a4、a5b、reds 与 integration 的合并）。**`with_grad` 的默认入口还没换**，换之前要先把下面的"该求导而库拒绝"的清掉或接受。

### 怎么读数

`node scripts/autodiff-parity.mjs --tsv <文件>`（`scripts/lib/autodiff-cases.mjs` 与迁移账本共用读计划、选命令行、改 import 的那一段）。对 `test/cases` 下每个从 `autodiff` 取 `grad`、`with_grad`、`vjp` 的用例，按它的计划给的命令行各跑一遍：引擎照原样，库把这几个名字的 import 改到 `vjp`。`with_grad(f, has_aux: true)` 写成库的 `has_aux(f)`。数字在 1e-6 相对内一致才算"相同"；`std::macro` 对库报"返回了未给出的图"时去掉 `std::macro` 重读一次（那一类已修，这条重读留着以防再现）。

跑它要设 `CAMEL_HOME=<树>/out/latest`（容器里缺省指向别的树）。结果是一张 TSV（用例、命令行、类、两边退出码、原因、细节）和按原因分组的计数。

### 计数（348 个用例，库一枝尖 0a8280de0c）

| 类 | 数 | 含义 |
|---|---|---|
| 相同 | 143 | 值与引擎一致 |
| 值不同 | 1 | `grad_wrapper_graph`：数的是图的节点数（引擎 4、库 148），不是求导值，不算静默错 |
| 文字不同 | 9 | 图转储、耗时、报告、ONNX 导出：不是求导值 |
| 库拒绝 | 125 | 引擎答、库不答（下面分组） |
| 引擎拒绝 | 2 | 库答、引擎拒绝 |
| 双方拒绝 | 45 | 用例本来就钉着拒绝 |
| 引擎本机跑不了 | 23 | 缺 CUDA、npy、onnx 输出路径等，本机比不了 |

静默错数清零：每一类拒绝都是具名或有读数的拒绝，不是错数。**注意**：`nn.sgd: gradient shape differs from its parameter`（2 个）是库给出了形状不对的梯度，运行时被 sgd 拒绝，不是库的拒绝；这两个先查（见"待查"）。

### 剩余的库拒绝，按成因分组

| 数 | 成因 | 根因与建议做法 |
|---|---|---|
| 9 | split 无规则 | 递归的被调函数、`with` 值传入函数等 split 没有的形状。A5 的递归那一块的延伸。读 `split_internal.h` 的拒绝点，按拒绝句分组再做 |
| 6+5 | transpose 对该形状无转置 / split 只复制直线体 | 多半是循环体里的分支、带 `with` 的被调的转置。建议逐个用 `--trace transforms` 读 `skip=` 行 |
| 5 | jvp 遇到把带切线的值传给被调的 `with` 参数 | 设计上明确拒绝的一类（A2 做了 `with` 方向传递的一部分）。看哪些是该做的 |
| 11 | `std::macro` 下的同类拒绝（`grad`、`with_grad` 各形状） | 与不带 `std::macro` 的同一用例同因；先修非宏的 |
| 7（4+3） | ONNX 导出遇到 `transforms:transpose` 无 lowering | 导出侧的事，另排；库导出需要为 `transpose` 的产物写 lowering 或先内联 |
| 3 | 循环迭代的数组，元素带切线 | 具名拒绝（"the element the loop hands its body has the tangent of the array's element"）。大件：循环要逐元素携带切线（元素切线数组，轮次按下标取），jvp 的循环 lift 与 split 切循环要同步 |
| 约 12 | jvp 在某步放弃，现在读数点名 | 读 `jvp cannot differentiate through the operator X that reads a value the lift could not make (its input(s) ...)`：`access_key`/`access` 无切线（结构体成员读：含离散成员的结构体、循环元素是记录或张量）、模块变量读写（`:op/add_l`）、循环的结果被读 |
| 若干 | 其余单个的 | 规则缺口（`tensor:linear`、`:op/atof`、`nn:batch_norm_train`、`tag_error_value`）、`has_aux` 的 `grad(f, has_aux)` 形式没有库名等 |

两个明确的设计判断（负责人 / 决策者已裁）：
- 模块级 `var` 当计数器（`grad_module_var_sync`、`grad_captured_var_written`）：该求导，写是前向跑一次的副作用，梯度不流过它。机制缺口：调用把变量版本作为额外分量穿过去，jvp 在资源线上有一个节点输入没复制。
- `linear/toplevel_var/grad_refused`：本就该拒绝，库缺的是命名（引擎说 "Gradients do not flow through variables"，库只给"无前向变换"）。做法：在 jvp 放弃那一步读到"一个可能持有来自被求导参数的值的变量被读"时，用这句具名拒绝。

### `#vjp(rule)`：库按声明的反向规则求导

声明了 `#vjp(rule)` 的函数，库与引擎答案一致。读法：`jvp` 遇到这样的调用，值侧仍调原函数，切线侧调一个按函数合成的线性桩 `stub(x.., dx..)`（`jvp.cpp#reverseStubOf`，每个被标注的函数一份）；桩声明同一条 `#vjp` 事实，桩体是具名故障 `VjpHasNoForward`，所以只做前向（只 `jvp`、不转置）的用法停在这条故障上、不会给出数。`split` 把 `x..` 当残差带过；`transpose` 遇到带切线实参的、声明了 `#vjp` 的被调函数时不打开函数体，成员就是 `rule(x.., ct)`，每个方向的余切按位置取规则答案里该参数的那一份（`transpose/reverse_rule.cpp`）。识别读的是声明（`GCGraph::declaredRule`，`graph::rule_of` 同用），不读函数名。

库在 `jvp` 一步就具名拒绝这几种：带 `with` 或读外层作用域的函数或规则（引擎在同一程序上死在编码器里，`closure-arity mismatch`）、规则答的梯度类型与参数的不是同一个（引擎的 `GradientElementTypeMismatch`，库不拒绝就会把 f32 零当 float 梯度读成 0.0）、把这样的函数当值传。循环体里调用走的是规则核调用同一条路（调用带切线实参，不是配对被调函数），所以不撞"循环体里按个构成员"那堵墙；转置的臂路径对单个参与者原来把一元组当裸值交出，一并改正。

被标注的函数自身作为被求导对象时，同样是规则：`jvp` 产出与调用处同一个桩（`liftDeclaredReverse`），`first_with_as_param` 的副本带着原函数的声明，所以 `grad(f)` 的 `with` 形态也读规则（`rule(x, dy)`，`with` 值在前）。引擎对顶层的 `#vjp` 函数按体求导（规则被丢）；这是引擎的缺陷，库不跟，`scripts/autodiff-parity.mjs` 把 `vjp_rule_top_level_with.cml` 登记为已知差异。

读数：352 个用例；`custom_rule`、`macro_round_lifetime_gc`、`vjp_cross_module` 由库拒绝变为相同；"值不同"两条，都已登记（`grad_wrapper_graph`、`vjp_rule_top_level_with`）；库拒绝 116 到 113。

### 做了的机制修复（读它们能知道这条线上的坑在哪）

- 转置按节点的操作数个数查律：同一算子在不同个数下有不同的律（切片的 6 个与 7 个字），按 URI 只会拿到例外表里第一个个数。
- 按算子声明给的书写名查律（`writtenName`）：`:struct/append_arr` 的 URI 尾部不是程序写的名字，律永远登记不上。
- `reshape_stated`、`take_stated`、`concat_stated`：线性半陈述它来自的形状，律读这个陈述。与之对应的引擎规则也登记了。
- 一个算子的操作数都没有切空间时切线是零，不查规则（`zeros`、`numel`、形状列表）。
- 开秩数组的零：结构体余切里开秩成员从秩 0 的零起步（主例 A 的反向循环就缺它）。
- 草稿组：组采纳进来的图记为"自己做的"，组构造时带上底程序的 made 记录（`std::macro` 的"返回了未给出的图"）；冻结图打开成草稿时带上 `tangentArgs`。
- 编码一张带空引用的草稿现在带图名拒绝，并有一个负例。

### 已知的截稿后重构项

1. **`slice_stated` 借 `:op/slice_sub` 多传一个内核不读的字**（沿 `index_into_axis` 的先例）。"内核忽略多出的操作数"不该成常规手法：改成正式的带形状算子（像 `reshape_stated`），或把形状当残差。
2. **`tangentArgs`（哪几个实参是切线）存在内核的节点里**，由规则展开写、转置读。该是图模型的一等字段并有明确的往返保证；现在靠 draft 与 frozen 的两处各自抄一份（这次就丢过一次）。
3. **按 `writtenName` 找律**是在 `forward.cpp` 的 `ruleKeyOf` 里加了一次回退。应并入键的唯一来源：算子表直接给"规则键"，而不是 URI 尾部加一张例外表加一个回退。
4. **`kRuleKeyExceptions` 表**（按 URI 加个数的例外）已经 13 行，应由算子声明自己带键。
5. 转置的 Fill 对"长度未陈述的一维数组"取操作数个数当成员数，与 `statedExtentsOf` 的"类型陈述长度"路径并存，应合成一条。

### 待查

- `nn.sgd: gradient shape differs from its parameter`（2 个）：库的梯度形状与参数不符。先看是库给了未归约的梯度（例如标量权重的余切数组形，与已修的 `sum_to` 同类），还是用例走了别的路径。
- `where_t` 对标量算子的余切未归约（运行时被拒绝，见 `library_scalar_width` 的头注）：需要带形状的 `where`。
- `transpose_loop_escape` 两条在 base 上就红，不是这条线造成的；`dm/autodiff-reds` 在查。
- B 例（递归步里带分支）：jvp 的 tail 提升只复制直线体。等负责人裁定"臂里的值重算还是记磁带"。读数备用：`x = [-1.7, -1.5, 1.3]`，`w` 为 `[[0.3,-0.2,0.1],[0.4,0.25,-0.35],[-0.15,0.5,0.2]]` 时引擎 B 值 -0.9521647095680237。

### 如何接手

- 构建机：容器 `camel-lanes`，树 `/work/dm/<名>`，`JOBS=8 /work/dm/build.sh <树>`；本机只写文件、提交，不构建。
- 测试：`node scripts/test.js <计划>`，必跑 `smoke`、`feat/modules/autodiff*.plan.toml`、`feat/compile/transforms.plan.toml`、`feat/parse/frontend.plan.toml`（改了 `.cml` 或加了用例要重录 AST 记录：`python3 test/tools/parsecheck/check.py snapshot --update --only <glob>`），覆盖表 `node scripts/coverage-table.mjs --tier fast`，闭包检查 `node test/tools/check-transforms-closure.mjs`，导数表差异 `node scripts/vjp-parity.mjs`。
- 每修一类，加一个库对引擎（或对手算值）的用例到 `test/plans/feat/modules/autodiff_library_reverse.plan.toml`，跑 `autodiff-parity` 看计数。
