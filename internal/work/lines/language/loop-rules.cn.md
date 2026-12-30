# 循环规则 unorder / fuse / fuse_loops：规则引擎缺口与分段（只读盘点）

树：Camel-fsh-dev，HEAD d627057276。未编译、未运行。
标注：〔读〕读代码或文档确认；〔推〕推测，施工前要实测。行数是估计。

## 0. 前提
- 卡：internal/work/lines/language/cards.toml:56（1216）。裁定 D-1230-68：internal/work/lines/architecture/history.md:217-223。
- docs/design/rewrite/v2.cn.md 已不存在（6d0d14c63f 删除，只能从 git 历史读）。现行说法在 docs/design/graph-editing/、docs/reference/graph.cn.md 第 3 节。
- 解析文件名：规则产生式在 src/parse/src/syntax/parser_rule.cpp，形参在 parser.cpp。

## 1. 据报四条的核实
1. 缺体形参：属实〔读〕。parser.cpp:1721 parseKeyParamPair 只读"名字: 类型"，全解析器没有 body / where。`body e(x: X) => R` 会在 e 处报缺 `:`〔推：报错文字〕。
2. 两边不能写 loop/each：属实，但拦的不是解析〔读〕。parser_rule.cpp:103 parseRuleBody → parser.cpp:629 parseBlockExpr → parseExpr，照收。拒在：
   - 左边：program.cpp:2591 RuleLeftIsNotAnOperator（rule_head.cpp:144 leftHeadOf 只认算子与调用；用例 test/cases/compile/rulesets/rulesets.err_left_not_operator.cml）；
   - 引擎：rules.cpp:158/173（左根必须是 Op/Call），rules.cpp:324 term() 的 default（:427）拒 Loop/Each/Pick。
3. 右边不能写 each：属实，同上 term() default〔读〕。
4. when 不能用 footprint/commute：属实，原因是名字不存在，语法没问题〔读〕。graph.cml 只有 is_pure（:195，只管算子节点）、may_fault（:227）；facts.cn.md 第 3 节列的 pure/footprint/commute/arrangeable 都没有，终止查询也没有。

## 2. 四层有什么、缺什么

### 解析与前端建树
有：规则文法、when、两边为任意表达式或语句块（parser_rule.cpp:62-121）；规则脱糖成 __lhs/__rhs/__when 三个函数（builder_rule.cpp:240、:778、:866），值形参在条件里是 Node<T>（:726-745）。
缺：
- body 形参（parser.cpp:1721）、`e where …`（三例用不到）；
- body 在两边与条件里的降法（builder_rule.cpp:778、:866）；
- Match<rule> 字段只有 Value/Const/Function（builder_rule.cpp:371）；
- 左根是区域节点时的头（rule_head.cpp:144、program.cpp:2591）；
- tools/format/fmt.cpp 对新形参的排版〔推〕。

### 类型检查
有：两边按普通函数检查，结果类型须一致（type_checker.cpp:7360-7410；rules.cpp:677 起再查一次）；条件不得有效应。
缺：
- body 的类型（从入口到值的函数类型、资源变量）；
- 放置处每个入口要有同名绑定，缺了报错（reference 3.6）；
- 执行账：引擎只查"右边效应包含在左边之内"加锚点次序（rules.cpp:535 checkEffects，且 :615 只对语句块做）。没有次数与先后的账，RuleEffectOrder 诊断不存在。

### 匹配
有：模式种类 Var/Constant/Op/Compute/Segment/Call/Bind（writings.h:167）；根按算子或调用分桶（writings_driver.cpp:244、:454）；语句段匹配与锚点（writings_driver.cpp:554 起）。
缺：
- Loop/Each 模式种类与区域匹配；rootedOperator（:244）只收 Oper/Call/Func；
- Match（writings.h:294）只绑节点，没有"绑一块区域"；
- 泛型规则要靠算子或调用头实例化：rule_templates.cpp:736 "has no root head"，rewrite/module.cpp:1120-1126。三条规则都是泛型且根是循环；
- 语句段里语句只能是算子（rules.cpp:137），目标语句只认 Call 或不可重算的 Oper（writings_driver.cpp:554-571），循环节点不算语句（fuse_loops 需要）；
- 体只经入口读模式名字的检查（依赖位图）。

### 施加
有：build() 按模式造节点，哈希合并（writings_match.cpp:800-1025）；草稿能造区域（draft_regions.cpp:50 addRegion）；整图克隆会递归重建区域（draft_clone.cpp:201 adoptRegions）；draft_fuse.cpp:170 RegionCloner 只克隆扁平区域。
缺：
- build() 造 LOOP/EACH 与其区域、端口、出口 GATE；
- 把一块区域（含嵌套臂、内层循环、注解区域）搬或抄到新区域、端口换名、外层值照读；
- 两个体串接（`{ let y = f; g }`）；
- 多写法与饱和里作废这类施加（writings.cn.md 第 7 节末第 2 条）；ruleAdditive（writings_driver.cpp:277）归改写型；
- why_not / explain 的区域模式措辞〔推〕。

### 另一层：check（原来没提到）
原则红线 3、reference 4.3：check 不过的规则不得入库。rule-effects.cn.md 第 4 节说体变量换记账探针。module.cpp:4988 Sampler / :6661 checkRules 只采样值，不会造体〔推：未通读 Sampler〕。std 要收 unorder 就得补。

## 3. 设计文档已经写明的（不列为问题）
- 体能捕获外层值：reference 3.6 "匹配范围以外的值随便读（放进右边新造的函数就成了这个函数的捕获）"。
- 同一体写两次：同节 "放几次、或左边的区域还留着是抄，每次复制一份"；带访问的照 3.4 查（each 的体按元素个数次，写资源的不能复制）。
- 体里有嵌套分支循环：同节 "写在区域的位置上……拿住整个区域"。实现要递归克隆。
- loop 与推导式：repetition.cn.md 第 4 节 "推导式是没有状态、写了 if 的 loop"（不写 if 同理）；builder_control.cpp:3903 推导式建成收集的 LOOP〔读〕。所以 `[e for x in xs]` 也匹配无状态 `loop for x in xs do e`；带状态或带 if 的结构不同、不匹配。stored_kinds.h 的 Each 注释说推导式写出 EACH，已过时。
- void 体：repetition.cn.md 第 2.1 节无状态 loop 体为 void 即 foreach。R=void 时 `[e for x in xs]` 是否就匹配 foreach〔推：:3903 一带 keepsNothing 不收集〕，列为验收用例。
- 中间数组另有读者：左边区域保留即是抄；纯的 f 可抄，划不划算归代价（reference 3.4），带访问的拒。注意单用 rewrite（无代价）时会重算 f。
- 标签/#on：取交集，规则在 when 里挡（rule-effects 第 5 节）。
- 多写法、饱和：搬抄区域的施加作废（writings.cn.md 第 7 节）。所以 std::opt 的饱和一步用不上这些规则，要单独一次 rewrite。

## 4. 已定
规格在 docs/design/graph-editing/rule-effects.cn.md 第 4 节、facts.cn.md 第 3 节、docs/design/optimizer/loops.cn.md 第 2 节。
1. 写与故障的先后由引擎在匹配处统一查，fuse 两个方向都查。
2. 定义处只认 when 最外层 && 链里的 commute(a, b)。
3. 范围与数组共用一条 unorder：迭代空间是类型形参 S，体的入口类型用 fold 的元素类型函数算出，先绑 S 再算入口类型；不写第二条 unorder_range。步长与多序列配对第一版不匹配。
4. 模式没写 atomic、by、arrived 的，不匹配带这些的节点。
5. 条件里的体是（图、区域、入口）句柄；足迹按区域算，节点查询是特例，一份实现。

## 5. 规则引擎怎样读三个事实
只经条件与同一份 facts 查询，引擎不另写判定：
- commute(a, b)：when 求值（callWhen，module.cpp:369）把体句柄交给查询；引擎在匹配处的执行账检查（rules 层）调同一个 facts 函数，不调 Camel。
- footprint：同上，供 why_not 点名冲突的资源。
- 已知终止、会不会故障：Q1 的检查按区域读（现有 camel/facts/loop_effect.h 与效应摘要位），与 unorder 用户 when 里写的是同一答案。

## 6. 分段
不做"只解析不实现"的前端段（原则第 1 节：写法要么实现、要么普通语法错误、要么具名规则诊断）。

段1 区域模式（无体变量）。约 900-1300 行。不依赖 1213。
- 做：LOOP（无状态）与 EACH 的模式与右值；根按节点种类分桶；左根放行（RuleLeftIsNotAnOperator 只拒仍不支持的）；泛型实例化支持无算子头的根；build 造区域；多写法下作废。
- 文件：rules.cpp、writings.h、writings_match.cpp、writings_driver.cpp、rule_head.cpp、program.cpp、rule_templates.cpp、rewrite/module.cpp。
- 验收：`rule dbl(xs: int[]) { [x * 2 for x in xs] => each for x in xs do x * 2 }` 经 rewrite 后图上是 EACH、四后端输出同；写法不同的 `loop for x in xs do x * 2` 也改；带状态、带 if 的不改。

段2 体形参与 unorder（测试里的规则）。约 1000-1500 行。依赖 1213 的 commute。
- 做：body 解析、降级、类型检查、入口缺绑定诊断；体模式；区域递归克隆与端口换名；条件里的体句柄；Match<rule> 字段；fmt。
- 降法建议：两边把 `body e(x: X) => R` 当函数形参、`e` 当 `e(x)` 来做类型与效应，模式编译时认成体而不是调用。〔推〕
- 文件：parser.cpp、builder_rule.cpp、type_checker.cpp / rule_side.h、rules.cpp、writings_*、draft_clone.cpp（或把 RegionCloner 提出来支持嵌套）、rewrite/module.cpp。
- 验收：纯体改成 EACH；`append` 可交换资源改、`set` 同一引用不改且 why_not 点名；体含 if 与内层 loop、读外层 let；foreach（void）一例。

段3 执行账、故障条件、check、入 std。约 600-900 行。此段完 unorder 算成。
- 做：定义处 RuleEffectOrder（Q2）；匹配处 Q1 检查；check 用探针体采样；std 规则集收 unorder（数组与范围各一例）。
- 文件：rules.cpp、semantic.cpp（诊断）、rewrite/module.cpp、std 规则文件。
- 验收：少写 commute 定义处拒；`[10 / x …]` 纯且会故障照改；写加故障不改；check 报 sampled，故意错的规则 refuted。

段4 fuse。约 400-700 行。
- 做：迭代空间位置上的嵌套区域模式；右边体内 `let y = f; g` 串接；内层结果另有读者时保留（抄）。
- 验收：map 接 map 融成一个 EACH；g 读外层数组；中间数组另有读者（纯：抄；带写：拒）；g 写、f 会故障：拒。

段5 fuse_loops。约 400-600 行。
- 做：LOOP 可作语句段里的语句（rules.cpp:137、writings_driver.cpp:554）；右边一个区域两段语句；反向（拆分）不在本段。
- 验收：相邻两循环写不同资源融合；写同一资源 why_not；中间夹语句不匹配；两个 xs 不是同一值不匹配；少写 commute 定义处拒。

段2 之前要做完的接口：Q5。unorder 之外的 loops.cn 规则还缺：where（tile_each、strength）、带状态 LOOP 模式（strength、regroup）、PICK 模式（to_select、common_prefix）、体对外层名字的无依赖匹配（interchange，已由 3.6 定义）。不在这三例里。

## 7. 与"多写法函数、多根模式、高阶模式"
- 高阶模式（v2 第 7 节 `(x) => e(x)`）：现行写法就是 body 加入口（能依赖哪些名字＝列了哪些入口）。是同一件事，只在段2 做一次，不另做 `(x)=>e(x)` 语法。
- 多根模式：写法未定（internal/work/release-0-3-0/language-features.cn.md 末节：要一个不与元组混淆的记号）。不并入。只有段5 的"同一区域里几个根、彼此不依赖"与它共用匹配逻辑，写的时候留成可复用。
- 多写法函数：已实现；这里只需段1 里让区域规则在多写法与饱和里作废并进报告。
