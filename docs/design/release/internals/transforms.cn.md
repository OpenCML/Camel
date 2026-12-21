# 程序变换：规则集、共用的走图与四个图算子

求导、批处理与导出都把一个函数变成另一个函数。难处不在原语的数学，在结构：调用、分支、循环、闭包、效应在每个变换里都要处理。这些结构若在每个变换里各写一遍，就有几份走图、几套漏洞；所以实现把它们拆成两层：原语的含义由规则集给出，结构由少数几个通用的图算子各处理一次（原则 9.9）。本篇写这两层在代码里的形态。变换的语义、拒绝的清单与类型见设计组 [skeleton.cn.md](../transforms/skeleton.cn.md) 与 [library.cn.md](../transforms/library.cn.md)，求导库的组合见 [autodiff.cn.md](autodiff.cn.md)。

## 1. 模块与入口

- **模块 `transforms`**（`src/stdlib/transforms.cml`、`src/stdlib/transforms/`）导出四个算子：`reinterp<H>(f)`、`split(f)`、`transpose(f)`、`first_with_as_param(f)`；`jvp` 与 `vmap` 是同一个文件里的 Camel 定义，各自是一行 `reinterp<规则集>(f)`。规则集各是一个模块（`src/stdlib/rulesets/jvp.cml`、`src/stdlib/rulesets/transpose.cml`、`src/stdlib/rulesets/vmap.cml`）。
- **每个算子由两半组成**：类型解析器，给出结果函数的类型；内核，调用时建图并交回指向新图的函数值。结果类型由实参算出（参数表随实参改变），声明写不出，所以签名记在 `src/stdlib/transforms/signatures/transforms.cml`，由 C++ 计算（`jvpSignature`、`vmapSignature`、`transposeSignature`、`splitOperatorSignature`）。`Lift`、`Transpose` 等类型函数写在 `src/stdlib/types.cml`，解析器与类型函数用同一个函数算，图与声明的类型不会分开。
- **标 `#macro`**：变换可以在 `std::macro` 阶段提前做，也可以在运行时求值时做，两处交出同一张图。执行器 `TransformsExecutor`（`src/stdlib/transforms/module.cpp`）把各算子的内核表并成一张。
- **只读单写法的函数**：四个算子的入口先调 `requireSingleWriting`（`src/kernel/include/camel/runtime/writings.h`；`src/stdlib/transforms/reinterp_operator.cpp`、`src/stdlib/transforms/jvp_operator.cpp`、`src/stdlib/transforms/vmap_operator.cpp`、`src/stdlib/transforms/split_operator.cpp`、`src/stdlib/transforms/transpose_operator.cpp` 各调一次）：输入的函数里有值带多种写法，就在入口失败，说出有几个值带多种写法、第一处在哪，提示先 `rewrite::extract`。变换不隐式提取，也不逐写法各做一遍（原则 9.12）。
- **产物是新函数，不改原图**：变换在自己的草稿组（`GraphDraftGroup`）里造图，原图不动，交给调用处一个指向新图的函数值。草稿组建出的程序由 `ProgramHold`（`src/kernel/include/camel/runtime/graph.h`）持有到函数值造好为止（`src/stdlib/transforms/jvp.h#JvpGraph`），期间一次回收不会释放它。
- **调用按环境表解析**：变换读到一个直接调用，经 `Program::calleeOf`、`GraphDraft::calleeGraphOf` 问环境表它调的是哪张图，不读调用节点上的编号；被调函数换了版本，读到的就是新版本。
- **只造一次**：调用变换产出的函数只执行已建好的图。`transpose` 的结果按源图记在 `TransposeMemo`（挂在上下文的槽里，源图释放时丢弃，`src/stdlib/transforms/transpose_operator.cpp`）；`vjp`、`grad` 把变换写在函数体里而不是它交出的闭包里（[autodiff.cn.md](autodiff.cn.md) 第 2 节），所以变换随库函数的一次求值做完，循环里反复调用的是同一张图。
- **图上不存来历**：产物图只有按类型读得出来的形状；"哪个实参是切向"由 `Lift` 的参数表约定（第 3 节）给出，不另记标记。唯一例外是 `jvp` 在它提升的循环上留的一个标记 `tangent.pairs`（`src/stdlib/transforms/loop_pairs.h#kTangentPairsKey`，第 4 节）：循环的收集槽只有这个标记在时才按"值再切向"读，没有标记的循环按程序自己的循环读。

## 2. 规则怎样被取用

- **规则是规则集模块里的 `rule` 声明**：左边是被替换的原语，右边是一个关于切向（或余切、批）的函数，如 `x * w => (dx, dw) => mul_tangent(x, w, dx, dw)`。算术部分是普通函数，放在 `src/stdlib/laws.cml`。规则集模块还导出一个值 `rules` 与一个类型 `Lift`，`reinterp<H>` 的 `H` 就是这个值。
- **内核里的规则索引**（`src/kernel/include/camel/core/rule_index.h`）：编译器读 `rule` 声明时，把规则名、左边的算子头、元数、右边调用的函数名、左边绑定的名字，记成一个 `RuleObject`，以规则集模块（族）为界、按（算子头，元数）归档；变换只问这个索引，不再回头读语法树。一个键可以归档多条规则（同一个写法对应几个算子时由类型分辨），选哪条看操作数的类型（`src/stdlib/transforms/rule_expand.cpp#chooseRuleAmong`）。
- **规则按元素类型实例化**：对数组做的原语，规则按元素类型各归一份，只说批在哪一轴，不说每行多大；`src/stdlib/transforms/rule_types.h#ruleElementTypeOf` 是这一问的唯一出处，`jvp` 与 `vmap` 都经它实例化，不会各答各的。首个操作数若是条件（`bool`），取第一个非条件的操作数定类型（`firstOperandTypeOf`）。
- **展开右边**（`src/stdlib/transforms/rule_expand.cpp`）：变换对规则的右边只展开一层函数：把右边的函数体复制进新图，左边绑定的值是它的捕获，切向是它的参数；原语原来的位置上留下的是对命名规则函数的直接调用（`mul_tangent(x, w, dx, dw)`），不是一个返回闭包再调用闭包的两步。结构上为零的切向（常量的切向、整数的切向）让乘着它的项在展开时直接省掉，不先算出再乘零。规则读操作数的形状时（`shape(x)`），形状在建图时由类型写成值（`statedShapeOf`），转置与前向共用这一处。
- **函数自己带的规则**是声明上的标签 `#jvp`、`#transpose`、`#vjp`（`src/stdlib/prelude.cml`）、`#vmap`，由图上的引用表读回；`#vjp` 的读取在 `src/stdlib/transforms/transpose/reverse_rule.cpp` 与 `src/stdlib/transforms/jvp.cpp`。
- **缺规则即拒绝**：原语在规则集里没有规则，变换在这个节点按名停下（第 8 节），不按 0 或 1 猜。

## 3. 共用的一份走图：`ReinterpWalk`

`src/stdlib/transforms/reinterp_walk.h` 与 `src/stdlib/transforms/reinterp_walk.cpp` 是"按依赖的顺序复制一个函数的图、换掉规则集有答案的节点"这件事的一份实现。同一个规则集下相同的部分写在这里：读体的顺序、参数端口与闭包、元组按成员提升、函数值提升成它的图的提升函数、对函数的调用（每个被调函数一张提升图）、停下时说明位置、出口。规则集决定的部分问它的 `WalkHost`。

- **`Lift`**（`src/stdlib/transforms/reinterp_walk.h#Lift`，是结构体，不是类型函数）：一个值的两条链。`chain` 是提升后的值（`vmap` 的批，`jvp` 的值的副本），`side` 是规则自己的第二条链（`jvp` 的切向，`vmap` 没有）；`constant` 说这个值不随变换所展开的东西变化（`vmap` 下的常量）。
- **`WalkState`**：一次建图共用的东西：草稿组、被调函数表（键是原图编号加变体编号 `calleeKey`，变体用来区分同一个函数在不同 `with` 动向下的提升）、读数输出、停点 `WalkStop`。每个被调函数只提升一份，以 `<宿主>_of_<被调者>` 命名，先登记再写，所以自递归的函数找得到自己的图。
- **`WalkStore`**：四列按节点编号存：`chain`、`half`、`side`、`copied`。所有宿主读写同一份列。
- **`WalkHost`** 是规则集对走图的全部回答：提升后的类型（`liftedType`）与提升后的函数签名（`liftedSignature`）；常量怎样提升（`liftConstant`）；一个原语怎样提升（`liftPrimitive`）；一个调用若规则集有规则，怎样处理（`liftCallByRule`）；分支怎样接受与合臂（`liftBranch`、`closeBranch`）；读数。宿主通过窄接口 `WalkDraft` 往图里写：静态值、调用、区域与分支，不见草稿的类型。
- **顺序**（`src/stdlib/transforms/node_order.h`）：节点按"每个节点在它读的节点之后"的顺序读，不按编号。优化遍之后编号既不是构造顺序也不是依赖顺序，按编号读会让读者先于它的操作数。无依赖的节点按升序编号并列，已按拓扑编号的图读出的顺序不变；需要相反方向的走法反转这个顺序（`reverseDependencyOrderOf`）。
- **区域与分支**（`src/stdlib/transforms/branch_walk.h`）：分支的臂是同一张图里的区域，沿边走不到。所以先为体里每个区域造出副本的区域、为每个 `PICK` 开一个分支，再逐节点写，各臂写完后关闭分支。
- **门与同步链**（`copiedGate`）：区域出口的 `GATE`，连同它等待的写、上下文值与同步前驱，按原来的种类原样复制；少一个等待，体里的语句就会不运行，从外面补一个，又会让语句在没人写的地方运行。
- **宿主登记**：`src/stdlib/transforms/reinterp_operator.cpp` 持有宿主表，键是规则集类型所属的模块（族）；类型解析器与内核用同一个键查同一个宿主，一次调用不会由一个规则集定类型、由另一个规则集建图。`registerReinterpHost` 登记宿主，同时登记它对应的类型函数（`Jvp`、`Vmap`）。
- **什么是族**（编译期）：规则集类型由 `src/stdlib/rewrite.cml` 的 `tag ruleset on type` 标记。一个模块把 `#ruleset` 贴在自己声明的类型上（`#ruleset` 与 `export type RuleSet = {}`，见 `src/stdlib/rulesets/jvp.cml`），再导出一个该类型的值，这个模块就是一个族；判断写在 `src/compile/src/gir/builder_tags.cpp#declarationIsARuleSet` 里，读的是**标记**，不读名字，也不读形状——一个空的具名结构不贴标记就不是规则集（`test/cases/compile/rulesets/rulesets.two_laws_of_a_value.cml` 是这一条的反面）。**一个算子与同一份参数类型清单只放一条**这条约束只对族成立：族里同一个算子与同一份参数类型清单写了两条规则，是 `SemanticDiag::DuplicateRuleForOperator`。其余模块照旧登记，但那里同一个算子写两条是两种写法，不是重复——一个**没有声明规则集**的模块，它的规则就是交给变换的**值**（`rewrite`、`saturate` 的 `Rule[]`），由引擎按操作数类型挑。族的身份在运行期是规则的宿主登记：C++ 侧先从调用带来的规则集值的类型里读族、读不到就问宿主登记（`src/stdlib/transforms/reinterp_operator.h#ruleFamilyOfCall`），拿到的是一个族值，再由它按名字回答律（`src/kernel/include/camel/core/forward.h#RuleFamily`），编译期这一句是它的声明。

两个宿主都建在 `ReinterpWalk` 上：`VmapHost`（`src/stdlib/transforms/vmap.cpp`）与 `jvp` 的宿主（`src/stdlib/transforms/jvp_operator.cpp` 登记，`src/stdlib/transforms/jvp.cpp#JvpLift` 的提升器实现）。节点种类的复制、分支与循环的接法只在共用走图里写一份，宿主只回答第 3 节列的那些问题。

## 4. `jvp`：值与切向各走一条链

- **签名**（`liftSignature`）：`F` 的普通参数后面各跟它的切向，`with` 列表照旧；答 `(值, 切向)`。没有切空间的参数在切向一半里占一个 `()` 槽，两半逐位置对齐，读者不用知道哪些被略去；这个槽的定义只有一处（`liftTangentOf`），`liftSignature` 写它，`valuePortsOf`、`liftedParametersOf` 读它。这个对齐被 `split` 依赖（`valuePortsOf`、`parameterOfPort` 读 `count / 2`）。
- **一个值怎样提升**按类型问一次（`pairTypeOf`、`tangentSpaceOf`）：有切空间或成员全有的聚合是一对 `(值, 切向)`；一部分成员有切空间的聚合按成员各提升；全没有的原样带过。`Lift` 的三条（值、函数、含函数的元组）写在 `src/stdlib/transforms/lift.h`，是提升后形状的唯一出处，`split` 与 `transpose` 读提升后的签名也问它（`liftedShapeOf`、`liftedParametersOf`）。
- **`with` 值**在提升里留在 `with` 列表原处，是常量；一个调用处的 `with` 实参带着切向时，被调函数按"哪几个 `with` 位置在动"（`movingWith` 位集）提升一次，这些位置当作普通参数放在声明的参数之后。`vjp` 靠 `first_with_as_param` 把权重挪到普通参数上，所以顶层的 `jvp(f)` 不取这个集合。
- **循环**：状态各取一对；每个收集槽之后追加一个切向数组的槽，提升后的循环的值是 `(状态…, 值…, 切向…)`，体的每轮结果同样排布。这个排布是求导库自己的约定，不是内核循环的形状，所以提升器在它造的 `LOOP` 上写 `tangent.pairs = value-then-tangent`（`kTangentPairsKey`，合并规则是只在相等时合并），读者没找到标记就把循环当程序自己的。
- **尾递归与折叠**：`src/stdlib/transforms/tail_loop.cpp` 把自调用在所在臂最后一步的函数改写成等价的 `while` 循环，不变的形参留在循环外；`src/stdlib/transforms/fold_loop.cpp` 把写在原地的 `fold` 读成循环。两处都是"一处读成循环"，其余变换只见循环，没有按折叠逐个写的规则。提升后的函数名、类型、`with` 列表仍是原函数的。
- **调用**：被调函数是程序里的图时各提升一份；调用的是函数值时，提升成对 `jvp(v)` 的调用，结果的签名由类型定。带 `#vjp` 规则的函数，调用处接一个 helper 变体：它的标签 `JvpTangent<F, T, m>` 声明值段与切向段的位置，哪几个输入是线性的写在标签里，转置按标签读，不读节点掩码。
- **效应**：效应节点与同步链原样复制，提升后的类型声明原函数的资源。

## 5. `vmap`

- 规则集 `src/stdlib/rulesets/vmap.cml` 的 `Lift<T>` 是前面多一维的 `RowsOf<T>`。与 `jvp` 不同：规则的右边是两层箭头，外层接原语的操作数，内层接提升后的那一半。`jvp` 图里操作数存在（值链被复制），两层都调；`vmap` 图里操作数没有（整条链换成了批），把批交给外层是类型错误。所以 `vmap` 读右边**调用的函数名**（`src/kernel/include/camel/core/rule_index.h#RuleObject::rhsCallee`）并直接用批调它。规则机制不变，变换能向规则要的是它的哪一半。
- **规则的键**由算子自己给出（`src/kernel/include/camel/core/forward.h#ruleKeyOf`），不另写表；无法推出键的算子在 `ruleKeyExceptions()` 里点名并写明原因。对调用，按被调函数的名字与实参个数问。找不到规则的调用，把被调函数自己批处理一份。
- **归约**按给定的轴平移；对全部元素的归约没有批规则（批里每行的和不是整批的和）。
- **分支**：条件不带批的原样保留，各臂分别批处理（`WalkHost::closeBranch` 的默认实现）；条件带批的，由 `VmapHost` 自己合臂，两臂都纯才合，有效应点名拒绝。纯不纯读效应事实。
- **循环**：按条件读什么分三类（`src/stdlib/transforms/vmap.cpp#loopCountSourceOf`）：轮数不随批变；条件读取批；条件读取循环携带的值。判定在走图之前做，使拒绝的位置落在循环上，不落在循环区域的某个端口上。

## 6. `split`：切成两半

`split(f)` 把一个提升后的函数沿"值与切向"的缝切开，答 `(前向, lin)`（`src/stdlib/transforms/split.cpp`、`src/stdlib/transforms/split_operator.cpp`）。

- **两半**：前向半接每个参数的值，保留体里算值的部分，答结果与后一半要读的值（残差）；后一半 `lin` 接每个参数的切向，保留读切向的部分，答结果的切向。前向半的值越过缝，后一半不重算。
- **残差读自图，不读自类型**：`f(x) = x` 没有残差，`f(x) = x * x` 有一个，两者的提升类型相同。所以先从图读出残差表（`residualsOf`），再给两半定类型。`lin` 是前向半建出的 `BIND`：后一半的图，闭包的槽是这次调用的残差，在前向半运行时才造（`src/stdlib/transforms/split.cpp` 里造 `lin` 的一处，转置一个对子的调用点也用它，`transposePairCall`），类型里没有残差的位置。
- **残差跟着控制结构走**：直线代码是元组；分支每个分支一个 `enum`，每臂一个变体，变体带这条臂后一半要读的值（enum 以函数名与分支的汇合点命名，同一个分支只造一次，不进任何名字表）；后一半 `match` 它，条件不另存。循环是 `LOOP` 的收集输出，每轮一个元素（`src/stdlib/transforms/split_loop_cut.cpp#readLoopCut`、`cutLoopGraph`），后一半按同样的轮数倒着读。
- **调用**：被调函数答一对时（`answersAPair`），调用者的前向半调被调者的前向半，后一半调被调者的后一半；通过函数值的调用靠签名认，建图时不知道是哪张图，由 `split(v)` 在运行时按名拒绝或接受。
- **递归**：尾递归在提升时已成循环；其余形状的递归由 `src/stdlib/transforms/split_recursion.cpp` 判定是哪一种并在调用处按名拒绝。
- **`#recompute`**：被切的函数声明了这个标签时（`src/kernel/include/camel/core/tags.h#declaresRecompute`），跨缝的只有它的参数，其余的值在后一半里由产生它们的节点重新算出（读数里打印 `recompute=1`）。重算只复制纯节点；效应的值总是残差。存与重算只改跨缝的个数，值逐位相同。
- **并成一次的写法**：`vjp` 的组合是先 `split` 再 `transpose` 后一半；实现在拆分时就把后一半转置好（声明里的 `split_transpose`），产出的图相同。

## 7. `transpose`：数据流倒过来

`transpose(f)`（`src/stdlib/transforms/transpose/`、`src/stdlib/transforms/transpose_operator.cpp`）接结果的余切，答每个参数的余切。

- **签名**：`Transpose<F>` 由 `F` 定（`src/stdlib/transforms/transpose/signature.cpp#transposeSignature`）：余切在前，后面为每个参数留一个值端口；规则没读到的端口在实例化后由删死代码删掉。`transposedPlacesOf`（`src/stdlib/transforms/transpose/cotangent.h`）把提升后的参数表读成"哪个位置装余切，哪个位置是值"，读的是 `src/stdlib/transforms/lift.h#liftedParametersOf`，与 `split` 的 `valuePortsOf` 是同一份读法。
- **一个成员一次走**：`buildTransposeMember` 按图的节点种类各一处（`src/stdlib/transforms/transpose/members/` 下按种类分文件：`port`、`data`、`oper`、`fill`、`access`、`cast_copy`、`gate`、`pick`、`loop`、`call_func`），共用的表与事实经 `src/stdlib/transforms/transpose/walk_member.h` 的结构体按引用传入；这是接缝：每个文件写同一个走法里该种节点的回答。
- **余切表**：每个节点一个余切，一个值被用几次就累加几份（`src/stdlib/transforms/transpose/cotangent.cpp`：余切所在的类型、相加、零）；循环倒序、分支按前向半留下的同一个值选臂。
- **规则**：转置规则集 `src/stdlib/rulesets/transpose.cml`，取用与实例化走第 2 节，`src/stdlib/transforms/transpose/rules.cpp` 先于建图回答"哪条规则答这一步、按什么类型实例化、端口是否合乎操作数"，只问类型与规则索引，不读图的结构。贴了 `#vjp` 的函数走 `src/stdlib/transforms/transpose/reverse_rule.cpp`。
- **拒绝**：没有转置规则（线性与否靠它判）、读了非常量操作数的值（它是残差，归 `split`）的原语，按名拒绝；原因进一张表（`src/stdlib/transforms/transpose/walk.cpp#transposeRefusalWord`），一处改名全处跟着改。
- **对子调用**（被调函数答 `(值, 切向)` 的调用）：调用点用同一个 `lin` 的闭包写法，造出的闭包与 `split` 造的相同。
- **结果按源图缓存**（第 1 节）：第二次问同一源图，交回第一次建的成员；每次调用留下的只有按残差造的闭包值。

## 8. 拒绝与读数

- **拒绝是一个停点记录** `WalkStop`（`src/stdlib/transforms/walk_stop.h`）：停在源函数的哪个节点、那是什么构造、为什么；`asked`/`found` 是规则集被问了几次、答了几次，用来分辨"规则集没写规则"与"变换没走到这里"。`src/stdlib/transforms/refusal_text.cpp` 是把记录变成句子的唯一处，带位置与同一个故障，构造的名字取自节点种类表（`KindFacts::displayName`）；转置另有一张按原因（`TransposeRefusalCause`）编的表，句子也放在同一个文件。各变换交回的结果类型（`JvpGraph`、`VmapGraph`、`SplitGraph`）只是在记录外各带一份自己的图。
- **读数走诊断一侧**（`src/stdlib/transforms/readings.h`）：变换每一步说它建了什么，写到标准错误，只在命令行 `--trace transforms` 时写；不写到标准输出，也不读环境变量。拒绝的句子不经这个开关，任何人读得到。
- **机器可读的两种记录**：被拒绝时写 `READING_REFUSAL {json}`（原因加所指的位置，`src/stdlib/transforms/refusal_readings.h` 里一张表定原因的拼写），应用一条规则时写 `LAW_APPLIED {json}`（`src/stdlib/transforms/law_readings.h`：变换、成员、规则名、算子），测试与覆盖统计读这两种，不解析人读的句子。

## 9. 与相邻模块的接口

- **规则索引与类型**：内核的 `src/kernel/include/camel/core/rule_index.h`、`src/kernel/include/camel/core/derivative.h`、`src/kernel/core/tangent_space.cpp`；变换经这些读规则、读切空间，不读语法树。
- **规则集与图编辑**：规则的写法、读图与 `edit`、提交检查见 [rewrite.cn.md](rewrite.cn.md) 与 [commit.cn.md](commit.cn.md)；本篇用的只是"规则集逐原语给出规则连同 `Lift`"。
- **优化器**：变换遇到代码未知的函数值时，共用的去函数化先把有限候选改写成按候选分派；`vmap` 遇到循环先问能否改成 `EACH`（各轮互不冲突，并且各轮不写，或不会故障且已知终止）。见 [optimizer.cn.md](optimizer.cn.md)。
- **后端与导出**：导出 ONNX 是一个规则集上的 `reinterp` 的方向，导出器的做法见 [onnx.cn.md](onnx.cn.md)；生成程序里运行时才做的变换见 [cpp.cn.md](cpp.cn.md)。
- **测试**：与有限差分、与 C++ 引擎对照、二阶导的期望值在 `../testing/` 组；规则集互相覆盖（转置规则产出的每个算子前向规则集里都有规则）由测试工具检查。
