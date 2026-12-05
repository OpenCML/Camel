# 0.3.0 盘点第二轮：设计原则、实现对原则、测试、文档

第一轮（结构与遗留）见 `audit-structure.cn.md`。本轮四个方面：设计原则是否自洽、是否最终且精炼；实现是否遵循原则；测试集里意义不大的项；文档与原则对不上的地方。全部为只读审查（不构建、不跑测试），尖为 integration 6189227241；"原则"指 `docs/design-principles.cn.md`，下文"P:行号"即它的行号。

## 一、设计原则文档本身

**它已经变成日志。** 正文 130 处日期、103 行带署名，夹着车道名与任务编号（5.4 L432）、提交号（9.11 L756）、读数与路径（9.6 L704）、变更史（3.1 L117–118），违反它自己 L36 的"不写裁定日期、不记录已删掉的东西"。日志 `design-principles-log.cn.md` 停在 11-26，正文 11-27 至 12-05 的 21 条裁定在日志里没有条目；日志里 `std::default`（已是 `std::run`）、"模块顶层 `var` 是资源"（已被 3.5 推翻）没有标取代。

**自相矛盾（需裁定的列在第五节，其余是清理）：**
- 2.2 L84 说对外节点"九种"，`EACH` 已是节点（L66、3.6），实为十种；architecture 与 graph-model 跟着写九种。
- 3.5 L201 说梯度经过 `Ref` 读写"直接拒绝"，9.9 L732 说函数内部自己的 `Ref` 可求导、只拒外部也持有的；L740 还引用已取消的"读可微 `var` 即拒绝"。以 L732 为准。
- 7.1 L570 的"各后端各设备逐位相同"要加"不含超越函数"（同节 L573 只承诺 ulp 上界）。
- 10.5 L820/L822（值在分代追踪 GC 堆上）已被 L823（不可变值靠计数回收）取代。
- 5.5 L461–462（可变元数"暂不做"、按结构展开的泛型"另行讨论"）已过时，L464、5.6 L488 已规定 `...ts`、参数包、`static for`。
- 5.6 L479 说新原语"数量固定"列四个，L487 与 9.3 又加六个。
- 4.4 L351 定返回类型"一律 `=> 类型`"，P 自己的示例（L342、L359、L442、L448）、教程 03:57、stdlib-conventions、reference/camel-for-ai 仍写 `): T`。
- 3.9 L284 保留"无返回类型的 `main` 以错误值结尾"特例，9.8 L722 说 `main` 没有特例。
- 3.3 标题"资源分内部与外部"与正文"不再有内部资源"相反。
- 9.1 L659 说编译期要求值的"只有类型函数、`when`、静态循环界"，字面量精确计算、默认值、维度折叠也在编译期求值。
- 4.2 L334 把推导式定为 `filter` 加 `map`，与 L66、L222、L224（推导式是 `EACH` 的糖，`map`/`filter` 是推导式）方向相反；英文版 L337 与 `diagnostics.md:2962` 跟着旧说法。

**冗余：** "效应不静默消失 / 可故障计算交给 GATE"在 3.1、3.3、3.4、9.7、14.1 各一遍；"算子一条记录两个入口"四处；"图是值、原地更新"五处；字面量取类型、空数组 `[]`、泛型函数可传给泛型函数、lambda 写法、规则集显式交给遍、设置不放环境变量、跨卡求和顺序、`#gpu` 与 `--devices` 各两三处。P 里 3.3 并发段、9.12 整段、3.3 L171 分别抄了 concurrency、graph-editing、effects 的设计文档。第 14 节第 1、5、6、7、8、11 条逐字复述正文，第 2 条记录已退役的 `wait`、`sync func`，第 10 条是过程规则。

**不是最终版：** "暂定""暂不""将来""第一期""先出设计说明"散在 4.3、3.8、3.9、5.5、10.1、10.5。第 15 节里 L956（`typeof`）、L957（类型函数求值失败）、L958（自标已裁）、L960–966（重复两遍且 3.6 L232 已定）、L967（是实现描述）已决定或不是原则问题；真未决的只有 L955 类型运算与 L970 流水线写进源码。

**不是原则的内容：** 具体数字与路径（2.4 L98–99、3.9 L287、8 L644、10.3 L796–797、10.5 L822、9.10 L748、3.6 L218、9.6 L704）、现状段（5.4 L432）、缺陷清单（10.6 L829）、实现细节（7.4 L610）、ECOOP 审稿反例出处（3.3 L152/L162、9.5 L694、9.7 L710、10.5 L814）。

**例外成串：** 3.5 L204 闭包提到的 `var` 不得再赋值，后跟四五层例外；3.1 L116–120 四类"用到"例外；3.4 L182"可自由安排"多层括号；9.5–9.7"对遍不做限制"后列三个例外又要求保持含义；7.3 两项默认放宽、四项收紧再叠 `#strict`、`safe_fp`。

**中英不一致：** 10.3 英文版仍是旧说法（缓存未实现、默认关、命中不重放警告、一模块一张以它为根的图），缺"编译单位是模块"；3.6 缺 `each`、`find`/`race`；3.3 缺"竞争只出现在程序声明处"；9.9 缺分支残差用和类型、树形递归不求导；5.2 缺"效应限定是子类型关系"；2.1 缺 `find`/`race` 一行；7.2 多一条旧名 `unordered_reduce`；第 15 节英文版已删重复项，中文版没删。

## 二、实现对原则

约 280 条可检验的规则里，核到代码行的约 190 条：遵循约 115 条，部分遵循约 34 条，违背或无实现约 29 条，其余未核实。骨架落实得扎实：十种节点与三种边、区域出口 GATE 承载写效应、`var` 是 SSA 且交回写到调用方自己的名字或路径、闭包捕获值、顶层 `var` 与同根 `var` 实参等诊断、字面量精确算术、无隐式数值转换、紧贴规则与优先级、IEEE `maximum`/`minimum`、矩阵乘规范算法、规则是 `Rule` 值、`view`/`edit` 块与句柄不出块。

**违背或无实现（按影响排）：**

| 原则 | 规则 | 实现 | 位置 |
|---|---|---|---|
| 2.3 | 不保留 `Program`、`GraphId`，函数值是图加捕获值加环境表 | 函数值是 `(Program*, GraphId, 闭包)`，相等按 `graphId_`；`GraphId` 约 700 处 | `core/rtdata/func.h:25–66`、`runtime/program.h:39/87/260–320`、`graph_id.h` |
| 3.9 | 故障沿依赖传播，不依赖故障的计算（含外部访问）照常执行 | 运行时故障是 C++ 异常，立即展开终止 | `nodevm.cpp:882–909` |
| 3.3、3.6 | `each` 声明不定先后，每次访问原子；竞争只在程序声明处 | 轮次写资源就悄悄降成有序 `LOOP`；提交检查一律拒绝 `EACH` 体里的写 | `builder_control.cpp:2740–2795`、`resources.cpp:2771–2800` |
| 3.1 | `println` 交回 `void`，观察走 `debug::print` | 仍交回第一个实参；无 `debug` 命名空间 | `prelude.cml:844–861` |
| 3.5 | 模块顶层不能有外部写 | 顶层初始化器在 `main` 前执行并输出 | `test/cases/compile/module_root/geometry.cml:9–14` |
| 9.3、9.11 | 规则集显式交给遍：`std::opt` 的 `rules: Rule[]` | `std::opt` 没有 `rules` 参数 | `std.cml:194–216` |
| 9.1 | 是遍还是算子由算子表答，不看类型形状 | 解析层按类型形状加 `when is_function` 认遍 | `src/parse/src/pass_declarations.cpp:87–168` |
| 9.2 | 流水线由用户显式组合 | `std::opt` 前自动插 `std::defunctionalize` | `pass.cpp:2583–2636` |
| 9.3 | 只属于一个遍的设置不是全局选项；设置不放环境变量 | `--max-macro-depth/rounds` 是全局选项；`CAMEL_ERROR_FORMAT`、`CAMEL_STARTUP_PROFILE`、`CAMEL_TIME_PHASES`、`CAMEL_PYTHON_*` 经包装读环境，台账抓不到 | `config.cpp:485/780`、`phase_timer.cpp:219`、`python/embed.h:279–303` |
| 9.9 | 求导是库 | `from autodiff` 的 `grad`/`with_grad` 仍是 5617 行 C++ 引擎；422 个文件导入它 | `autodiff/operators.cpp:205–225` |
| 9.1 | 遍只看图，不调解析器或编译器 | 重写与变换 include 编译层的规则模板与草稿构建器 | `rewrite/module.cpp:28`、`transforms/*` |
| 3.4 | "可自由安排"是一个谓词，处处同用 | 三套：`is_chain_statement` 把所有 CALL/FUNC 当语句、事实层对调用不回答、建图器自走被调体 | `graph.cpp:209–213`、`arrangeable.h`、`builder_diagnostics.cpp:198–262` |
| 3.6 | 名字说结果不说调度，没有 `unordered_` 一类 | `para.cml` 有 `unordered_foreach`、`unordered_reduce` | `stdlib/para.cml:7–40` |
| 3.6 | `find`/`any`/`all`/`first_of` 用 `find for`、`race for` 写 | 用有序 `loop … while`；无 `first_of` | `array.cml:100–136` |
| 3.6 | 并行粒度：有空闲线程才交出去，一条规则 | 仍有静态轻重判断与自递归特例、深度上限 | `prl/taskflow.h:618–640`（prl-element-grain 在做） |
| 3.3 | 算子纯度在签名里声明 | 156 处 `/// @pure` 注释，签名写 `pure` 的 2 处，纯度来自 C++ 注册表 | `bytes.cml:15–33`、`scripts/stdlib-reference.mjs:919` |
| 7.1、7.3 | 浮点按 IEEE；数组与标量同一规则 | 标量浮点 `x/0.0` 报 `DivisionByZero`，张量按 IEEE 得 inf/NaN | `ops.cpp:616–658`、`op-semantics README:129` |
| 5.1 | 整数加减乘回绕 | 直接写 C++ `+`，有符号溢出是未定义行为，全仓无 `-fwrapv` | `ops.cpp:523–527`、`gotovm.cpp:1095` |
| 4.2 | 重载 `===` 即得到 `!==` | `===` 被列为不可重载 | `operator_names.cpp:125–131` |
| 6.2、13.4 | 命名空间块上可贴标签 | `#gpu namespace N {…}` 无语法入口 | `parser.cpp:758–770` |
| 7.5 | 不设模块级默认许可 | 标签位置 `Module` 仍在，把许可标签传给模块里每个函数（无语法入口，是残留） | `tags.h:76`、`builder_tags.cpp:740–890` |
| 5.4 | `range(a,b,s)` 也是 `Range`；示例 `u8[h,w,3]` | `range` 返回 `int[]`；`u8`/`i8`/`i16`/`u32` 不是类型 | `prelude.cml:1066`、`base.h:56–106` |
| 10.3 | 编译单位是模块，`.cmc` 缓存默认开 | 无实现；`--no-cache` 只解析不被读 | `config.cpp:883` |
| 10.5 | `camel check-module` | 无实现 | `config.cpp:1027–1048` |
| 13.4、13.6 | `#shard`、`net`/`http`/`Frame`/`schema` | 无实现（长期方向，只记账） | — |

**库函数不合第 11 节约定（被处理的值是普通参数，其余进 `with`）：** `reduce(xs, op, unit)` 与同族 `fold<f, initial>` 不一致；`save_npy(t, path)`、`plot(data, filename)`、`save_params(params, dir)` 的写出位置；`state::update(r, f)`、`stream::unfold(state, step)` 的函数参数；`tree_reduce(t, init)`、`tree_paths(t, here)`；`hot::executed(profile, graph_name)`。另：`std.cml:445–461` 有合并残片，末行注释停在半句。

**把违背原则的行为钉成期望的用例：** `compile/any_typing/placeholders.cml:8`（`println(41) + 1`）；`higher_order_clause::map.effectful_callback`（若裁定 `map` 要求纯则冲突）；`consistency/comprehension` 的 `each_effect_joins`（`each` 写资源按序输出）；`module_root::root.values*`（顶层初始化器打印）；`opt/defun::defun.fixed_before_opt`（隐式插遍）；`diag_options::info.invalid_format`（从环境变量读诊断格式）；`linear/faults` 的 `float_divide_by_zero_hot`（标量浮点除零是故障）；`opt/fault_preservation` 的 `dce_chained_division.*`（与 9.6 的例子相反）。

## 三、测试集

574 份计划、8052 项（按后端展开约 10159 次运行）、5009 个用例文件。写得认真，`desc` 都讲原因，几乎没有测已删功能的残渣；问题在体量。

- 高价值约 4500–5000 项（55–60%）：核心语义、有输出断言、常带跨后端一致。
- 可删或合并约 1000–1300 项：按后端手写展开 1084 项（名字以 `.nvm/.fvm/.jit/.prl` 结尾，未用 `backends` 字段，合并后约省 650 项）；同用例同参数重复 197 组多出 220 项；`linear/fvm_nvm_diff` 102 项是纯重跑；除零与越界在 `linear/faults`、`consistency/faults`、`faults_optimized`、`stdlib_faults` 四处各一套；`probe/` 25 份计划约 120 项是草稿；`opt/screens` 128 项是同一件事换程序。
- 应改成验语义约 900–1300 项：`--trace` 输出 131 项（`compile/transforms` 63）；图内部结构的 verify_script 约 190 项；整段文本 `out === '…'` 的 verify_script 731 项（就是 `expect_stdout_exact`）；报错句子逐字约 600–830 项；含内部名字约 515 项。
- 断言过弱：只验退出码 274 项（`opt/screens` 128 有意义，`modules/std` 18 项只 `println` 不断言）；极短子串 135 项。
- known_fail 21 项（`transforms/compositions` 7、`transforms/nested` 7 的理由是"墙已移动三次、不再跟踪"）；`skip_unless` 436 项是环境门槛；`stress/` 7 份约 180 项暂停不自动跑。
- 失效路径 13 项（`tools/oprecord`、`tools/facts` 已搬；`stress/gpu/tiles_regions` 9 项多一层 `../`）；`diag_options` 三项 desc 仍写 `--explain`。
- 测仓库流程而非语言约 160 项（合并工具、钩子、oversight、camel_remote、晋级记录、令牌）；一次性遗留：`autodiff_migration_ledger`、`camel_remote_entry`、`build_waiters`、`build_stamp`、`plan_refs*` 与 `selfchecks.entry_without_case` 重复。

精简步骤：1 手写后端展开合并成 `backends=[…]` 加 `backends_agree`（约 −650 项，运行次数不变）；2 删纯重复、`fvm_nvm_diff`（先确认 `linear/*` 都带 `backends_agree`）、并 faults 四套、清 `probe/`（约 −450 项）；3 `--trace`、图结构、整段文本改验语义，报错只留诊断名加行列（项数不变，减少重录）；4 `opt/screens` 收成一个扫描项、`cli_removed_options` 表驱动、流程测试移出语言测试集、`modules/std` 补断言（约 −300 项）；5 修失效路径与过时 desc，known_fail 设期限。

## 四、文档对原则

`docs/language` 与 effects、repetition、graph-editing、concurrency、module-cache、generic-values、cli、program-transforms 的 README 与原则基本一致。偏差集中在 10 月起草的大稿与零散旧写法：

- 过时大稿：`graph-model/README.cn.md`（1911 行，第 1 节自标过时，仍写 `GraphId`、FILL/ACCS/JOIN 卡片与目标集并列）；`graph-store` 第 9 节与 `op-semantics` 事实印记（:826–914）以 `GraphId`、`Program` 为身份；`plan-layering:54` 同；`effects/edges:60–63`、`liveness-fills:128` 仍以 JOIN 配 BRCH；`op-semantics` 的 `@numeric(...)` 与 `#[…]` 自相矛盾、`unordered_reduce`；`effects/analysis:106` 的 `para::unordered_map`；`rewrite/README`（v1）应归档；`arrays-memory:65/177` 仍提"变量单元"；`generic-structure/README` 自称历史稿但被 P:464 当规范链接。
- 各 plan 文件约 8500 行（effects、io-concurrency、gpu、arrays-memory、graph-store、rewrite），基线是 10-21/22，含 `: unit`、`sync func`、`wait`，应移到 internal/archive；gpu/perf-report、testing/ratio-gate-experiment、program-transforms 下三份读数文档归档。
- `docs/handover/` 七个空目录（含 `probe-refcell`）；`roadmap.cn.md` 留着已过的排期、已结束整节、`Program` 的 `pin/unpin`、已完成清单；`internal/ROADMAP.md` 与它重复。
- 教程与 README：`tutorial/03:57` 写 `func square(x: int): int`；`tutorial/10:287` 写 `: unit`；`tutorial.cn.md`（旧 16 章，1086 行）与新教程并存且不一致，含退役的 `sync` 修饰符、默认节点虚拟机（实为 `std::run` 即 fvm）、旧 lambda 写法；README.md:90 与 docs/README.cn.md:90 写"run on the node VM"；`language/07_statements.md:130` 仍说 `sync` 是函数修饰符；`language/06_expressions.md:461/484` 提"可变单元格"；`language/09_rules_and_facts.md:128/390` 标"尚未实现"；`tutorial/17` 把 `std::opt rules=[...]` 写成可用。
- 设计文档的"待定"其实已定：graph-model §9 Q1/Q6/Q7/Q11、rewrite/README §6 十六项、generic-values §4 第 2 项、repetition:178 空标题、program-transforms:192"规则集作为值仍待定"。

## 五、需要负责人裁定的冲突

| # | 冲突 | 推荐 |
|---|---|---|
| 1 | **已裁（12-05 同意推荐）** 泛型实例归谁、顶层根几个：2.1 L77、10.1 L777（归声明模块、全程序一张 `__root__`）对 10.3 L795、3.5 L207、module-cache:18（归请求它的单位、各单位一段顶层） | 以 10.3 为准：实例归请求它的单位，键为模板加类型实参，装载时合并 |
| 2 | **已裁（12-05：`map`/`filter` 用 `each` 写，不要求纯，乱序由 `atomic` 保护）** `map`/`filter` 是否要求元素函数纯（3.6 L218 要求；同节又说 `map` 即推导式、冲突降成有序 `LOOP`；实现不要求，用例钉住带效应的 `map` 合法） | 不要求纯；推导式遇冲突降成有序 `LOOP`。显式写的 `each for` 则按声明不定先后（见第二节，实现要跟上） |
| 3 | **已裁（12-05：开放区间是值，下标按类型、不是特例）** 开放区间 `a..` 是否存在（4.2 L338 无；5.4 L431–432 `Range.stop: int?` 有） | 不存在，`Range.stop` 改必填，先核有无用到空终点 |
| 4 | **已裁（12-05：显式声明的不确定性除外）** 红线 4"冲突节点间有先后、结果确定"与 `each`/`race`/`first_of` | 红线 4 加"程序显式声明的不确定性除外" |
| 5 | **已裁（12-05：`reduce`/`scan` 用 `loop` 套 `each` 写；后端不改分组，改分组要 `reassociate`）** `reduce` 树固定故逐位相同（3.6 L229）与 `reassociate` 默认允许（7.3） | 保留默认允许，3.6 改为不授予 `reassociate`（如 `#strict`）时逐位相同 |
| 6 | **已裁（12-05：允许精化，点名的才必定执行）** 优化能否少出故障：3.4 L182/L190（同步块里可能故障的计算留在原位）对 9.6 L702 例子与 9.7"精化"；用例 `fault_preservation` 钉"不得删" | 允许精化：不多出故障、不改结果，少出故障允许；定义一处，3.4 与用例随之改 |
| 7 | **已裁（12-05：不是语义，是性能承诺）** 原地更新是保证还是优化（10.5 L822 对 9.1 L658、11.3 L861） | 语义永远是新值；原值此后不再被用到时实现保证原地不复制，否则复制——是性能保证，不是语义 |
| 8 | **已裁（12-05：删去，闭包捕获值）** 3.5 L204 闭包提到的 `var` 创建后不得再赋值（后跟多层例外） | 删除：闭包捕获值，之后再赋值不影响闭包 |
| 9 | **已裁（12-05：浮点一律 IEEE，整数除零仍是故障）** 标量浮点除零：7.1/7.3（IEEE、数组与标量同一规则）对实现与 op-semantics:129（标量报故障） | 按原则：浮点一律 IEEE（得 inf/NaN），整数除零仍是故障 |
| 10 | **已裁（12-05：改含义或输出的不放，已安装物的位置可以）** 设置能否放环境变量：9.3"不放"与同节允许的模块搜索路径 `CAMEL_PACKAGES` | 规则写成：改变程序含义的设置不进环境变量；已安装物的位置（包搜索路径）可以 |
| 11 | **已裁（12-05：导出的非泛型函数必须写，其余可省）** 普通函数能否省略返回类型（P:460 必须写，language/07:129 可省） | 以 P 为准，必须写；语言参考改 |
| 12 | **已裁（12-05：补进 6.6）** `#requires` 是否标准标签（`rules.cml:142` 在用，6.6 没有） | 补进 6.6 |
| 13 | P:36"不写日期"的适用范围 | 适用于原则、语言参考、现行设计文档与代码诊断；日期只进日志、internal 与归档 |
| 14 | 第 14 节"容易出现的误读" | 整节删，过程规则移到 AGENTS.md |
| 15 | 英文版 | 中文版清理后整篇重译，不再打补丁 |

不需要裁定、由决策者直接改的：第一节的清理项（日期与来历移日志并补齐断档、冗余合并、过时删除、示例改 `=>`、九种改十种、第 15 节删已决项）；第四节的文档归档与改写；第三节的测试精简；第二节的违背作为 0.3.0"原则欠账"主线逐项排进施工。
