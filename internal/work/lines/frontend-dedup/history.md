> 2026-12-31 留存清理（internal 过行帽）：本文件 2026-12-30 前的条目正文已归档到 `Camel-Archive/internal/work/lines/frontend-dedup/history.md`（sha256 `f98cb0988c0bbe014e819119a60523dd645389ab8d372b83169fd92efe8db056`），逐字内容在提交 `7c3b5de1cb09a941be12c94ac9408416d5cf0a40` 及更早；本文件只保留 2026-12-30 起的条目，并在下面留下归档部分各关卡的标题行（`lines` 由标题行识别已关的卡），此后只追加。

## 2026-12-23T17:17+08:00 关卡 C-1216-484（7779deddd8）：规则侧带 with 的捕获由检查器在声明处报（报点仍一处）；两例各 0x03000213；AST +2；105ab 合 7779deddd8
## 2026-12-23T17:17+08:00 关卡 C-1216-321（30264cead9）：建图器旧捕获报点/审计表删净，捕获诊断只在检查器报；保留形式入清单页各有后续卡（C-483/C-484/C-488）；整层逐名不变；105aa 合 30264cead9
## 2026-12-23T19:41+08:00 关卡 C-1216-488（5e189e0743）：规则右边闭包按规格可用（Constant/Bind 捕获）：rule_rhs_closure.cml 点名 280/0/49、changed 4317/56/2961 本枝 new=0；落 105ae（merge 5e189e0743）
## 2026-12-23T20:43+08:00 关卡 C-1216-481（547d0c26e5）：清单第二版落：62 项（61 函数+1 lambda），13,889 行，A20/B14/C13/D15；行号按当前尖重算，C-482 泛型路径注明未收口；pin f863e210be
## 2026-12-23T20:49+08:00 关卡 C-1216-483（30264cead9）：基上已成立：C-321 的 30264cead9 已报头带守卫/嵌套模板两种捕获（capture_analysis.cpp:212 唯一报点、builder 只余注释），gir/captures.cpp 两处旧报点已删；capture_forms.head_guarded/nested_template 期望在检查器位置 6:9/5:13；无需另做
## 2026-12-24T01:12+08:00 关卡 C-1216-495（3084d16294）：C-495：pass 声明适用性两处收一处（遍的形状检查记入声明）；8 文件 +130/−48；changed 8379/5230/83/3065 全在 336 表 new=0，点名 pass_not_found 8/8、pass_call 5/5、pass_as_value 14/14、graph_pass_function 5/5；落 1223-3
## 2026-12-24T01:12+08:00 关卡 C-1216-507（3084d16294）：C-507：uses 从句打印五处同形收一处；4 文件 +38/−35；changed 5978/3667/43/2268 全在 336 表 new=0；点名慢层 2/2（44.46s、6.75s）；落 1223-3
## 2026-12-24T02:14+08:00 关卡 C-1216-490（e66f397ad1）：落 1223-2 e66f397ad1；规则左/右/条件按语法树标记认（后缀认路删）；用户同名函数不受影响；按 done 关
## 2026-12-24T02:41+08:00 关卡 C-1216-510（cdb6176d5f）：落 1224-3 落点 08d889480ad9（车道合并 cdb6176d5f，p2=e3eb53e6b8）；gir 的 defaultTypeOf 归零（grep 0）、普通/实例/字面量三段 inferTypeOf 归零（余 staticRound/窄回退在 builder_generics 2 处）；TypeOfNotAValue 只由检查器报一次；新增 typeof.in_instance_reported_once 1 例+计划+AST 行、既有期望改动 0；changed 79 fail 全在 338 表 new=0；guards 0/0；moved +1
## 2026-12-24T13:15+08:00 关卡 C-1216-515（dbaa9ddfb2）：落 1224-17（落点 b4f58db449e4）：checker 报 operand NoMatchingFunction 并记、pending 泛型结果型在实例化时定并记、resolvePlaceholder 回退只剩一种（静态键要靠调用/算子/序列，等 C-554 删）；旧路/重复诊断 0、树例绿；inferTypeOf 归零移 C-1216-554
## 2026-12-24T13:15+08:00 关卡 C-1216-512（dbaa9ddfb2）：被 C-515 dbaa9ddfb2 覆盖、不再单独合：收尾枝 0822689889 只改 builder_generics.cpp 的 typeof 注释（删字段 tags 回退），该段已在 C-515 重写（无第二 hunk）；枝留本地不用
## 2026-12-24T13:16+08:00 关卡 C-1216-525（a296056faf）：落（合并 a296056faf，p2 97ee3f7137；pin ad871bacac 已随枝合并）：字段标签事实一处登记（新 field_tags.h）、检查器与 GIR 共用结构类型函数；feat.compile.tags/static_expansion/static_field_tags 绿；changed run 20261224_062524_33964_fqnz 18 红全在 340 表 new=0；inferTypeOf 归零移 C-1216-554
## 2026-12-24T20:23+08:00 关卡 C-1216-619（81daef766b）：只读清单 9 项已入 frontend-dedup/history（原文）；风险序：1 chooseGenericOverload/genericCandidateBinds、2 resolveUnrecordedGroupedCall、3 inferTypeOf（C-554 已包）；下一张卡 C-1216-624。
## 2026-12-24T21:19+08:00 关卡 C-1216-482（895a389ec8）：1224-26 批落 177ab30b5a（21:15，build 344.5s，skipped 0）；6 条批之一，读数为 [NEW] 0
## 2026-12-25T02:51+08:00 关卡 C-1216-554（825288adcb）：ConstantEvaluator one evaluator for checker and builder; callbacks out of Builder; keys from checker records; resolvePlaceholder/inferTypeOf fallback zero; diagnostics unchanged; -Changed NEW=0; guards/AST/traces; rule 29/30
## 2026-12-25T21:47+08:00 关卡 C-1216-731（c19568288f）：落 c19568288f；staticGraphRefsOf 只收图内活节点读的静态槽（同 draft_session.cpp#liveStaticSlots）；删 DraftGraphBuilder::addStaticGraphRef/staticGraphRefs_、program.cpp#spliceUnitTopGraphs 拷贝、fillUnitManifest 访问；graph_walk.h#forEachRunTarget/runGraphs 删 valueHeldRefs/moduleRootValueHeldRefs（恒跟表）；8 文件 +53/−69；-Changed 对 357 NEW=0（2 条解释项）；slow 2 条红同基；guards/AST/traces 0；规则 30 两处→一处、旧路 0 引用。
## 2026-12-26T20:19+08:00 关卡 C-1216-624（cd715f1ad6）：批 83 落点 cd715f1ad6（枝 lane/C-1216-624-generic-call-record 经 2451ba3ebf 合入；泛型调用选路读检查器记录，旧选路函数与调用点删净，C-619 序 1 完）
## 2026-12-26T21:41+08:00 关卡 C-1216-657（afa1470075）：建图器自求 key 改由检查器记录（a944a9ad5d）；批 84 落 afa1470075
## 2026-12-27T03:07+08:00 关卡 C-1216-818（4e13f63361）：101 落 4e13f633610c（base 9c63bc569376；p1 b5af89ab78bb docs；p2 008f0502534b 批树；is-ancestor e3a1255ed6 rc=0；build 2433.1 s 整棵重编 ccache 761 misses；与 727 同批）：OtherType::isGraphHandle() + core::type::containsGraphHandle 唯一判别；-Changed 4934/4881/35/18 NEW 0；点名 96/69/2/25；clang-syntax 704/0/14；规则 30 三处；merge-tree rc=0。
## 2026-12-27T03:17+08:00 关卡 C-1216-799（0d7dec0108）：102 落 0d7dec0108（799+791 同批；批树 d468a95bd7ec；is-ancestor 84441b8d79 rc=0；build 158.4 s）：7 组实参型缺口修；-Changed run 4y0a（枝尖 84441b8d79，基 9c63bc5693）21 红、14 NEW = A 12（opt.analysis 6 + opt.camel_optimize 6，卡 829）+ modules.rules with_parameters_bound / with_parameters_the_condition_reads 2 条 → 新开 830（疑第 3 笔 a579973ee0）；非 NEW 7 条已知；0 条归常驻卡。
## 2026-12-27T03:17+08:00 关卡 C-1216-791（0d7dec0108）：102 落 0d7dec0108（is-ancestor dbc2e00694 rc=0；与 799 同批；build 158.4 s）：换底 721c9a2cbe31（单笔，4 文件 +212/−10，796 两处 defaults 拷贝保留）；-Changed 读数未出（旧底排队 run 取消，新底由 370 覆盖）；批编译过；rules 29/30 与 guards/AST 由 102 批与后续覆盖。
## 2026-12-27T05:10+08:00 关卡 C-1216-830（1504c7cf9b）：830 随批落 1504c7cf9b（05:09:44；is-ancestor 352c8278cf rc=0；p2=830 本笔）。830 交回绿（4486/19/12，两 modules.rules 转绿，NEW 0，guards/AST/traces 齐，merge-tree 对 103 尖 clean）。830 关。
## 2026-12-27T12:05+08:00 关卡 C-1216-794（a5cfde70c3）：794 落 a5cfde70c3f0（12:04:23；p1=c35f69543e05、p2=5803121911d7；16 文件 +663/−41；builds 1 241.5 s；moved 9069→9073 +4；-Changed 4690/4671/7/12 NEW 0；plan-debt exit 0）。
## 2026-12-27T14:24+08:00 关卡 C-1216-837（499e0b0c5f）：落地 499e0b0c5f75：overload_resolver 注释只写现三条规则；builder_generics 去 multipleCandidates、新增唯一 rejectVarFunctionArgument，两路在实参处报 ArgumentsRejected；-Changed NEW 0（2 红底红归 880）；规则 29 一条、30 一处。
## 2026-12-27T17:04+08:00 关卡 C-1216-836（9147a52059）：when-copy 两处（operatorCandidates dedup、sameCandidate 合并）：8 个 opt.camel_optimize.* 转绿、5 探针绿；-Changed NEW 9=7 坏 prelude 缓存+2 条 880 底红；9 文件 +839/−600；落 9147a52059cc。
## 2026-12-27T18:22+08:00 关卡 C-1216-898（1c7508457b）：名字值位重载选择改读检查器 Value 记录；graph_vec 旧 expected 选路循环删；-Changed 4565/7 NEW 0；检查器补写记录 +116（规则30 不看行数）；落 1c7508457b。
## 2026-12-27T19:55+08:00 关卡 C-1216-916（262a6d6e42）：b38e328f2673 落 262a6d6e4217（19:54:31，快车道 no compile）：3 新用例+when_overloads.plan +3 条+ast_hashes +3 行；17/17 PASS；NEW 0 vs 364；42 红全基线；规则 29/30；树净。
## 2026-12-27T20:31+08:00 关卡 C-1216-904（69a068f679）：904 落 69a068f679（20:18:18，batch 35ed24010f56；14 文件 +751/−1537，builds 1，moved +4）；-Changed NEW 0；四后端 fold_calls 20/20；guards/AST/traces/doc-links 齐；树净。
## 2026-12-27T22:35+08:00 关卡 C-1216-931（076e63b27a）：落 076e63b27a33；builder_generics.cpp +73：genericValueFor 读检查器 Value 记录（选中模板+绑定）、歧义文从记录取；点名 46/46 PASS；-Changed NEW 0（27 红全 366 表）；规则 29 不变、规则 30 两处一处；guards/AST/traces；树净。
## 2026-12-27T23:47+08:00 关卡 C-1216-855（e05a0cf2e3）：落 e05a0cf2e3dc；枝 9059212c7df6；未命中 0、overlay 键；待删项归 924、记录保留余项归 933/938。
## 2026-12-28T00:27+08:00 关卡 C-1216-938（88504e3df6）：报数交回、无代码改动（枝=当尖 d667eab4e4 无提交）：三靶峰存 +3.8/+4.7/+4.8%、检查 CPU +0.2/+0.9/−1.0%，均<一成；52 单位峰存最大+4.9%；记录 written/hit 同、entries_released→0；不改码。
## 2026-12-28T01:24+08:00 关卡 C-1216-923（9e65cec62c）：落 9e65cec62c7d（批三）：rest/with-rest 调用经实例表（键含展开参数类型表）；checkRestCall 删除、builder 7 处轮值兜底与 CaptureOnlyGuard 删；四后端 8 例同哈希；520 例 13 目录 exit 差 0、计数同表（overload.undecided 0、type_missing 0、copy.missing 0）；-Changed 4609/4590/7/12，7 红全 367 表 NEW 0；规则 29 无/30；guards/AST/traces；树净。
## 2026-12-28T01:24+08:00 关卡 C-1216-939（9e65cec62c）：落 9e65cec62c7d（批三）：typecheck overload_resolver#collectCandidates 逐站点缓存（收集/缓存各一处、run() 首尾清）；wide A/B nvm CPU 7500 2.54→1.92、15000 5.92→5.06、30000 16.05→13.34（−24/−15/−17%），nop −27/−22/−18%；keycheck 441 进程/32942 命中/0 mismatch；-Changed 4609/4590/7/12 对 367 NEW 0；overload 五计划全绿；规则 29 无/30；guards/AST/traces；树净。
## 2026-12-28T07:44+08:00 关卡 C-1216-933（991506e577）：933 落地 991506e577（批 B，933+969+861；933 枝1e19de9623）；实例拷贝记录/规则面
## 2026-12-28T08:03+08:00 关卡 C-1216-956（3179b228a4）：批 C 落 3179b228a482（956+964+986+977）
## 2026-12-28T08:38+08:00 关卡 C-1216-960（873fdaec96）：class2 转换 520 集归零（527/527 过，class2 conversions = 0，exit-problem 0）；520 集重测不出 194；按卡面直接关、未改代码；枝 @ 873fdaec96（0 笔）、树净、merge-tree rc=0；guards/AST/doc-links/traces 干净
## 2026-12-28T09:31+08:00 关卡 C-1216-924（2380de4021）：F+1 落 2380de402162（批 built at ad39b5c1494c）
## 2026-12-28T09:59+08:00 不做 C-1216-1015：并入 1003（D-1228-77，不另开）
## 2026-12-28T15:29+08:00 关卡 C-1216-1003（b3fce52ab7）：fallback entries and the NoMatch record land; -Changed NEW 0; 补关
## 2026-12-28T17:07+08:00 关卡 C-1216-1005（34b508d9c0）：429 归零：x==null 记录成对标签的测试、取反在记录里；S 批 12046da99df6 落（merge 34b508d9c08a）。
## 2026-12-28T20:03+08:00 关卡 C-1216-1044（9c184d7bfe）：删除（一）五类死代码删净：一笔、23 文件 +95/−1407（净 −1312）；-Changed NEW 0 对 376 表；A 批落点 5b9bc4ef01（合并提交 9c184d7bfeb8）。
## 2026-12-28T20:03+08:00 关卡 C-1216-1049（738193f648）：modules.tensor binary_roundtrip 与 modules.tiles returned_closure_captures 两例转绿（一处修）；A 批落点 5b9bc4ef01（合并提交 738193f64841）。
## 2026-12-28T20:03+08:00 关卡 C-1216-1044 / C-1216-1049（5b9bc4ef01）：A 批落；两卡关
## 2026-12-28T22:12+08:00 关卡 C-1216-1014（0182b71327）：0182 批合入（兜底收尾）；交回见 frontend-dedup history。
## 2026-12-29T00:11+08:00 关卡 C-1216-1077（5c28758c17）：落 5c28758c17：when 条件报告钉调用所写行；af07 起在尖。
## 2026-12-29T02:52+08:00 关卡 C-1216-1063（cea71fd08d）：无代码可落：fillExplicitTypes 代换为 no-op（U 4857→4857、ov 逐项同 18/113/4/4646/76），66 条 is_* 的 T=Match<rules>[]、evaluateTypeLayer 对 containsGuardedTypeMatch 按设计 nullptr、match type T 未求值 → 应然 Undecided；转 1047 第 4 步；分析见 frontend-dedup/history
## 2026-12-29T03:30+08:00 关卡 C-1216-1059（f836b12342）：1059 落 f836b1234277（旧三段选择整段删等 1047 第 4 步余项归 1097–1100，D-1229-45）。
## 2026-12-29T03:54+08:00 关卡 C-1216-1058（572c49a50a）：partial application record 一处；-Changed 4819/4801/6/12 [NEW] 0 对 381；枝 f7249b146d 合入 23bcb35e9a5a。
## 2026-12-29T04:01+08:00 关卡 C-1216-1047（bda3c3e7d4）：伞卡关：七步余项由承接卡走（1058 已落 23bcb35e9a5a；第 4 步残项 1096/1097–1100 按 D-1229-45；1063 关→1096；1062/1086 承接 native 默认与 with 形参；1111 承接 __not__ 族）；旧枝 214299afba/4fcaa2b8ba 判不合→已打 tag 存档后删。
## 2026-12-29T04:54+08:00 关卡 C-1216-1076（c1861fdb12）：判 A 无代码关：枝零提交 @c1861fdb12（ff 到尖）；点名重跑（rules.range_condition_reads_the_loop_element PASS；graph_read_facts 3 PASS + pure_function_reads_graph 旧红在 383 表）；根因已由 77b2ea396b（12-28 17:04）修（行没按写形合并+module 没随条件走→0 候选），探针证 0 候选=名字没解析到；规则 29 无改、规则 30 旧路已删；guards/AST/traces/doc-links exit 0。
## 2026-12-29T05:13+08:00 关卡 C-1216-1096（ed76295d4b）：批 11 落 ed76295d4b；225/225 PASS（-Tier all -Backends all）；旧底 -Changed NEW 0 对 381；规则 29 无改期望；ast-hashes/rule-proofs exit 0；转 1089。
## 2026-12-29T05:13+08:00 关卡 C-1216-1062（ed76295d4b）：批 11 落 ed76295d4b；新底点名 735/478/0、-Backends all 729/722/0；旧底 -Changed NEW 0 对 379；D-1229-21 walkCall 归 operatorWritten；转 1118→1097。
## 2026-12-29T08:49+08:00 关卡 C-1216-1090（338e4d5b37）：批 20 单枝落成；操作数型未定不再落 never（requestInstanceAtUse/oracle/去重键/never 语义）；4 条 1063 例与 full probe 全绿；-Changed 对 388 NEW 0（3 红在表）；guards/AST/traces；树净/枝尖/底/merge-tree。
## 2026-12-29T12:50+08:00 关卡 C-1216-1097（f8c55ab8d2）：批 21 落 f8c55ab8d2cccd3a3202c3de60683ab2c66454d9；读数对 390 NEW 0。
## 2026-12-29T12:50+08:00 关卡 C-1216-1098（af4632e486）：批 23 落 af4632e486492e705aa6fc482c04c36368a01456（09:31:13，EXIT=0；树 2761dcbb3dc9）；读数对 389 NEW 0（9 红全在 389/391 表）；枝已删。
## 2026-12-29T13:13+08:00 关卡 C-1216-1111（03c8063318）：批 25 落 03c8063318cab9d3e74fc51ba03c62180d22b6b1（ea2abfe1c75b 合）；读数 4844/4827/5/12 对 390/391 两表 NEW 0；1 文件 type_checker.cpp +15/−11；枝已删。
## 2026-12-29T19:04+08:00 关卡 C-1216-1100（07e3e9b9a6）：批 28 落 07e3e9b9a696（lane/C-1216-1100-delete-selection-paths @a83504adf7；读数由 397 覆盖）
## 2026-12-29T19:04+08:00 关卡 C-1216-1099（07e3e9b9a6）：批 28 落 07e3e9b9a696（与 1127/1100/1138 同枝 @a83504adf7；读数由 397 覆盖）
## 2026-12-29T19:04+08:00 关卡 C-1216-1127（07e3e9b9a6）：批 28 落 07e3e9b9a696（与 1099/1100/1138 同枝 @a83504adf7；读数由 397 覆盖）
## 2026-12-29T19:04+08:00 关卡 C-1216-1138（07e3e9b9a6）：批 28 落 07e3e9b9a696（与 1100 同枝 @a83504adf7；edit_view 43/43 在树 198d26739b，-Changed 由 397 覆盖）

## 2026-12-30T02:32+08:00 关卡 C-1216-1152（a6f0622670）：构建期求值删 const_eval_call.cpp 的 evaluateKnownMapClosure（求值器里不再出现标准库函数名），推导式与范围循环构建期能算、范围轮数只一处算法；fold_calls 四后端结果不变；-Changed 对表 NEW 0；批 38 落 a6f062267032。

## 2026-12-30T03:22+08:00 1151 清单收口：项 6 交回排队；补记第一段五笔；项 9 余下开 C-1216-1179
- **补记（history 缺）**：项 1/3 与 2/4/5/8、7、9 第一段随 12-29 21:05 的 `13bfffc051` 进 integration——`a40fd858f6` 项 1（规则+声明合成候选收进 `gir/overload_candidates.cpp#mergeRuleDeclarations`，`overload_resolver.cpp` −269）、`b00ada4f8e` 项 3（泛型模板只走声明侧，`setTemplatesFromDeclarations`/`appendTemplate` 删）、`85e9b36ade` 2/4/5/8、`bdb44446fb` 7、`64e2269be2` 9 第一段（`checker_helpers.h`/`enum_construction.h`/`field_tag_uses.h`，`type_checker.cpp` −525）。1129 落点后在 `a5016fb1a7` 复核：两旧路没被加回（模板仍只走 `templateProvider_`）。
- **项 6 交回**：`lane/C-1216-1151-checker-dedup` @ `151e37c3e7`（底 `a5016fb1a7`，2 文件 +26/−9：`overload.h` +19 `Resolution::positionSignature`、`type_checker.cpp` +7/−9 四处重复判定换它）；读数保留在 `ad0bf904c1` 底/尖 `4978a92321`、run `20261230_020003_31840_55y6`：16 计划 `total 292 / pass 292 / fail 0`、对 398 表 NEW 0、checks 0 failed、guards/AST/traces 0；按 D-1230-24 不重量（落后 30 笔、不同处、merge-tree rc=0）；已排队落点。
- **项 9 余下**：开 **C-1216-1179**（type_checker.cpp 拆自足面：值/名查找含导入行、规则侧、实例请求、参数绑定区；每处先确认不持 Impl 状态）；「模块装载」在现尖 checker 里无独立 loader，归值/名查找不单列。

## 2026-12-30T03:42+08:00 1163 交回（不重读，换底入批 40）；lane-fmt 接 1159
- 枝 `lane/C-1216-1163-default-fill-checker` @ `13b71608ac`，底读数 `ad0bf904c1`（批 37 落点）、merge-tree 对 `4c9bcfe2ea` rc=0；10 文件 +538/−179（`src/compile/`）；读数 run `20261230_020228_59556_44v2`：`total 4872, pass 4853, fail 6, skip 12, not comparable 1, re-run 6, passed 6`；目标 10 例全 PASS；红 = 底侧 array_read（已由 `eb731d3c8e` 修）+ 5 条 398 已知红；gate-static 底侧红另案 C-1216-1182。按 D-1230-24 不重读（落后 <100、merge-tree rc=0、不同文件）；规则 30 ①一处（resolver fit → 记录 → builder 只读）②旧路 `filledNameInType`/`slotOf` 字面量 fit 已无 ③10 例逐字；「净删行」按 D-1223-71 不作验收。换底后入批 40。

## 2026-12-30T04:21+08:00 关卡 C-1216-1151（ffdd73d363）：链/等待判定按 D-1230-23 两趟收（A 170/142/44 44 NEW、B 158/156/3）；批 40 落 ffdd73d3634d；item 9 余量归 1179。

## 2026-12-30T04:21+08:00 关卡 C-1216-1163（ffdd73d363）：默认填充检查收一处（10 文件 +538/−179）；target 10 例全 PASS；gate-static 底红＝1182 已修；批 40 落 ffdd73d3634d。

## 2026-12-30T04:44+08:00 1159 裁定：when 条件错要检查器记录明确错，builder 只打印
- lane-fmt 问：条件类错（with_name/non_bool/not_constant/unknown_name/positions_refused_when）可否「记录仍 Undecided、builder 只在报错处读一次条件（复用 evaluateWhenCondition/reportWhenProblem）再抛错」。
- **裁定**：不可——卡面要「记录补齐或**明确错**覆盖每处调用」「同一件事只在做一处」；**检查器把条件问题写进该调用记录（明确错：kind/detail/条件 origin/位置），builder 只打印并退出，不再读条件、不靠 `unitOfFunction` 现推**。按 lane-fmt 自己提的第二方案（检查器携带条件问题）做。

## 2026-12-30T07:07+08:00 批 44 落 `7e551bea8ac3`：1179 前两块落，卡开
- **落点** `7e551bea8ac37ec31d3495db399ba3a67362bb4c`（tree `d18fbf15a88b`；parents `e674db9a42da`＋`78815a298c`）；merge-batch `merged 2` 含 1179 `7e551bea8ac3`、`builds 1, 282.4 s`、`BATCH_EXIT=0`、moved-entries 9076→9077 +1。
- 1179 前两块（`87e004dc01`＋`78815a298c`：`argument_positions.h` 321 行、`name_lookup.h` 267 行、`type_checker.cpp` 12994→12784）落；**卡保持开**：第三块规则侧 `65a7b844b4` 在 `lane/C-1216-1179-rule-side`（`typecheck/rule_side.h` 258 行、`checker_helpers.h` +23、`type_checker.cpp` 12784→12610），批 44 落点出来后换底、跑 `-Build release -Changed -Tier fast` 读数再交回；实例请求块未动。

## 2026-12-30T10:00+08:00 1179 块 4 交回（814493cc74）；排批 48；1195 开卡（D-1230-51）
- 枝 `lane/C-1216-1179-instance-request` @ `814493cc74`（父/底 `da66d76b0d`，树净；对 `a99af529f2` merge-tree rc0 树 `9318ff4907`）。读数 40940：30 targets、`6149: 6132/5/12`、5 红全在 402 表、NEW 0；四区（参数绑定/值名查找/规则侧/实例请求）全搬完、无下一块；规则 30 旧路删净表、共享门一处；guards 0/traces 0/AST 6599 0 stale/doc-links 54 无坏链。**排批 48**；落点后关 1179。
- **C-1216-1195 开卡（D-1230-51）**：字面量里的函数名由构造树记原名（`literalRefNames_`/`literalRefName`/`literalRefPosition` 删净、`type_checker.cpp` 净减、默认值补齐 10 例逐字不变）；给 lane-kernel-tidy、基底 `814493cc74`。

## 2026-12-30T11:51+08:00 关卡 C-1216-1179（814493cc74）：typechecker 自足面第三块（实例请求）落 e48b324bfa（合并 814493cc74，第二父）；读数对 402 表 NEW 0

## 2026-12-30T12:42+08:00 关卡 C-1216-1195（00a565a39b）：字面量函数名由构造树记原名、literalRefNames_ 删净；type_checker.cpp 12255→12173；批 50 落 b858d030c1（合并 11b9d30e76，第二父 00a565a39b）

## 2026-12-30T12:50+08:00 1207 交回（gir 推断清单，12 项排序）；1209 开卡
- 枝 `lane/C-1216-1207-gir-inference-inventory`（底=尖 `cb3abea78d`，0 提交、只读、不占构建）；清单落 `C-1216-1207-gir-inference-inventory.cn.md`。
- Top 3：① 泛型调用绑定/实例身份（`instantiateForCallBinding` 自算 bindings/key，记录 0 处读）；② 实参期望（`signatureForArgumentContext`＋`positionBindings` 自解、不读 `expected`）；③ 算子组/算子值重选（候选集两套）。另 9 项、已读记录 13 处、诊断归属（gir 218 种 vs 检查器 11 种）。已另开卡 1206/1159；862 归 language 线。
- 1209 开卡（下一张）：泛型调用的类型求解读检查器记录（`bindings`/`instanceKey`/`checkedBody`/`expected`），空记录才走旧绑定；先量 Selected 调用数、key 不一致数。

## 2026-12-30T12:48+08:00 关卡 C-1216-1207（85be08bb86）：gir 推断清单落盘 C-1216-1207-gir-inference-inventory.cn.md（12 项排序、Top 3、已读 13 处、诊断归属）；下一张 1209 已开

## 2026-12-30T13:12+08:00 D-1230-66（#68 改实现不改文档）→ 开 1214（frontend-dedup）
- 决策者裁：`xs->append<5>` 被拒是缺陷（原则 15 节「值进入 T?/T! 位置自动装入」不分普通/with 实参、不分原生/Camel）；修 `overload_resolver.cpp`：with 与普通实参同一「能否进入」判断（含 `entersImplicitly`），不给 with 单加分支，装入节点仍由 `coerceTo` 一处写；用例一张表（普通/with × 原生/Camel × T?/T!）＋反方向仍拒绝一条。
- 1214 开卡交 lane-kernel-tidy **紧跟 1209**（同一文件；不打断 1209）；1206 仍无车道待空位。特性表 #68 承接写这件事（1212）。

## 2026-12-30T13:57+08:00 报点（06:00 UTC）
- **1209 量完**（6035 .cml，探针 `20261230_125947_16720_85i9`，临时计数未提交）：Selected 泛型调用 43769（全 Template）；记录 bindings 43159、key/type/checked 43128、constas 224、rounds 442；GIR vs 记录：名字同 44797/不同 87/GIR 独有 10396（疑 `$value:`/`$template:`/`$resources:` 隐藏名）/记录独有 0；key 比对 34894 次、同 26736、不同 8158、instanceType 不同 5330；普通实参期望 93109 位：记录有 1422、GIR 有 29841、both 176、记录独有 1246、GIR 独有 29665、都无 62022。方案：Selected+记录非空 → 读记录（bindings/key/type/checkedBody/实参 expected），旧 GIR 选路在同场景删/跳；已同意动手，实现后复跑同探针报数。
- **1159**：value-call 裁进 1159（新 `CallValue` 形态，见 language）；probe27 FALLBACK 入口 0。

## 2026-12-30T18:00+08:00 报点（10:00 UTC）
- **1209 停手报告**（lane-kernel-tidy，换底 `fa388681ef`）：`-Changed` 6173/6088/73/12、`[NEW] 68`（404 表内 0；旧底 73 红逐名 0 差异→不是缺 1199）；归属 A 61（Selected 记录下 GIR 末位 fit 复判：记录 T/R/F 与 GIR 自建实参节点类型不一致；K1a 20 调用结果带 `!`、K1b 24 无名 struct vs 命名、K1c 13 stream `int[1]..`、K1d 4 管道剥壳；A2 2 组合/泛型函数值）、B 4（资源注解丢，2 条该报错却 exit 0）、C 1（when 报告短路）；**C 已绿** `abebe1c1ef`（`when.generic_false` 回 `add — when is_numeric::<T>()`）；**B 按 D-1230-111 b2**：写唯一函数补推断资源、读记录类型一律经它取、来源只有 `publishInferredResources`、查不到报内部错误；**A 三处**（①实参类型取记录 ②管道剥壳 ③检查器 expected 不冻成像）先试，两条该报错必须回错；**1235 开卡**（资源推断移进检查阶段，不派，前置 one-builder S5）。
- **1159**（lane-fmt）交回：`3c1413cf5b`、基 `1ee9c295f3`、17 文件 +945/−88；`-Changed` 6320/6303/5/12、`[NEW] 0`；AST 1 stale→0；in 批 57。
- **1224**（重载组 `()` 值调用兜底 11 条）未派，候 lane-fmt（1230 后）。

## 2026-12-30T18:06+08:00 关卡 C-1216-1159（b8e623fcbd）：批 57 落 b8e623fcbd（父 5178c17fc7 + 批树 b289f459ef7f）；1159 尖 3c1413cf5b is-ancestor rc=0；-Changed 6320/6303/5/12 NEW 0、AST 1→0；卡关。

## 2026-12-30T19:55+08:00 不做 C-1216-1209：stop-loss：41 NEW 对 404（38 点名+2 inference+1 trans golden）不在 407 表，整枝不合；②+(2) 留枝待拆，余 (a)-(d) 并入 1235（S5 落时删 recordedType）

## 2026-12-30T19:58+08:00 决策（D-1230-136）
- **1209**：同意默认——整枝不合、记「未落」，发现与 (1)(2)C 全交 1235；例外只有：②+(2) 能不依赖 `51d14581e9` 单独成枝且 NEW 0 才单独交小枝快合，做不到不再花时间、不许为凑 NEW 0 改期望。**1235 卡面已补两件**：先绑定替换再走普通形参入口（`enterParameters`）；`recordedType` 两处在 S5 落时删。

## 2026-12-30T20:35+08:00 车道归属（D-1230-141）与前两条进度
- **frontend-dedup 两条车道**：第一条 = lane-rule-engine-b（1242 交回后立刻回 **1224**，frontend-dedup 的卡；之后 1238）；第二条 = lane-loop-delivery（1206 交回后接 **1214**，排在 1224 之后）；lane-fmt 不抽、把 1230 做完。线归属只看手上的卡。
- **850 plan 侧**（lane-p6-audit，`60b5be64dd`，A→B→C→`226fc`→`60b5`）：named 174 读 174、**未覆盖 85**（←133←186）；fail13 11 读、未覆盖 2（`stream_fault_collect_counts` 两条 loop-deliver-*）；lc 44 未覆盖 13；6 个 collection-0 样本全过；48 条原 slot-scope-mix 全过；`iterate_map` 按 `loop-components-shape` 拒。余 85 按因：loop-deliver-consumed 22、each-keyed 13、loop-deliver-state-slots 12、loop-plain-state-init 8、each-position-run 7…。余下 D→E→G→H→I→F→C + 11 collecting 余项 + §9 段自检（`PLAN_SLOTS_SEG`/plan_refs.cpp，下一趟带）。
- **850 执行侧**（lane-graph-fuse，`lane/C-1216-850-execution` @ `60b5be64dd`，契约 `slot_rows.cpp:4721-4755`）：三处运行时与旧执行器/后端 bind 耦合（收集数组在建在循环值元组里），**① 做未接线版**（新增 `initCollectionTapes`、行驱动 `bindLoopState` 变体、新 `takeLoopRound`；旧函数留给旧执行器），**② 一次性接线 + 删旧**（旧运行时、旧 `applyRefEntriesForLoopRound/Exit`/`loopEnd` 读者、元组布局读者；规则 30）；② 前等 p6 refusal=0 + F 的 `Spread` 后换底。

## 2026-12-30T21:00+08:00 1224 归因（假 NoMatch）与修法批准
- **1224 只读归因**（lane-rule-engine-b）：`train<X, y, lr, its>(w)` 的 NoMatch 在**记录层**：检查器对 `zeros/ones` 的 native 声明取结果类型得 open-rank `f32[...]`；`ArrayType::assignableFrom` 对定长数组参数拒绝 anyRank 实参 → fit 唯一候选也答 No；`train`/`predict`、`si_row_loop`/`si_shape_operator`/`si_var_argument`、`nn/lrit`、`opt.screens/nn.lr` 同因；`si_computed_slice` 另一形（1240 fallback 兜）。1240 的 `25af36e796` 为 `recordNoMatch`（有候选）恢复 builder fit，故 7 条旧红绿；把拒绝加回会让这些假 NoMatch 回归。
- **批准 1)+2)**：① 加回 `25af` 的 `recordNoMatch` 拒绝（`recordAnswered` 含 NoMatch with candidates），`selected-unbuildable` 不退回内部错（`si_computed_slice` 仍走 1240 fallback）；② 检查器 fit 对实参为 **open-rank 数组（anyRank）** 答 **Undecided**，让 builder 形状 fit 答；真正无候选/确定不匹配的 NoMatch 才由记录拒绝。③ 检查器共享形状推断不在 1224。最小两例：`train`/`predict`（open-rank 实参）不再 NoMatch 且跑绿 ×4 后端；真不匹配仍被记录层拒。不挡 410。

## 2026-12-30T21:15+08:00 1247 派 lane-moved-witness / 1214 只读与修法批准
- **1247 派 lane-moved-witness**：枝 `lane/C-1216-1247-numeric-array-print`，先按 reference 数值数组打印写法定 fvm `u8 [9, 8, 11]` 与 cpp `u8 Bytes[09 08 0b]` 哪边对、改不符规格那端（不为一致改 fvm），最小例 + `agree_with_fvm` 点名绿 + `-Changed` NEW 0。
- **1214 只读归因**（lane-loop-delivery）：`overload_resolver.cpp` `fitCall.enters` (:1948-1963) 与 `askRuleResolver.enteredType` (:2350-2366) 两处共享「能否进入」判断都缺 `entersImplicitly`；`argumentFitsParameter` (:787-818)、builder `enteringTypes` (:1773-1809)/`enter` (:1963-2002) 已有；`acceptsArgument` 不能加。**修法批准**：两处各加一句 `entersImplicitly`、不给 with 单加分支、不动 `acceptsArgument`/builder、装入仍 `coerceTo` 一处；**slice 纳入**（`xs: int[]; xs->slice<0,2>`，验 builder 规则路径）；等 1224 落点再动 `overload_resolver.cpp`。

## 2026-12-30T21:55+08:00 1214 放行先起草（1224 未交回）
- 1224 车道枝现 `ac16564e6b`（21:26「checker: resolve a callable value's overload group」），未交回；放行 1214 在现尖（`47760e1102`）起自己的枝 `lane/C-1216-1214-with-args-enter` 先起草（可动 `overload_resolver.cpp` 两处 `:1948-1963`/`:2350-2366`），先做表 8 格＋`slice<0,2>`＋反向例、`-UpdateAstHashes`、自测；1224 落点一到换底到新尖→四后端 `-Changed` 终读再交回；同段冲突停下报、按 1224 语义优先不硬合。表/反向例在 `D:\Temp\probe1214\final\`（不进树）。

## 2026-12-30T22:19+08:00 1224 / 1214 / 1154 / 1251·1252
- **1224 交回**（`0ac22ed350`）：`recordNoMatch` 加回、开放数组（含开放 extent）实参 Undecided、下标读保留 builder fit（(b) 本轮保留，开 1252）、组声明共享 `GenericsState::callableGroups`、ckpt 组值 fallback 11→0；`-Changed` 6380/6361/7/12 NEW 2 别卡（1244、1219）；交回后换底 84e3。
- **1214**（lane-loop-delivery）：探针 8 格 6 格+反向例成立；判 **A**：普通×原生换 `println(rq,5)`/`println(rf,5)`（验 base 红/fix 绿）、`slice<0,2>` 移出（builder 既有洞，开 **C-1216-1251**）、`slice<0,1,3>` 守卫；不动 builder。
- **1154**（lane-frontend-typing）：换底 84e3 时 `resources.cpp` 与 1213 块相邻加块冲突 → 裁定两侧都留、内容不动。

## 2026-12-30T22:36+08:00 重启前交接快照（frontend-dedup）
- 1224 `bd861b8ddf`（底 84e3；-Changed 6380/6363/5/12 NEW 0）批 62 在编；1214 `e3e6bcb4af`（内容同 d96a98092a）等 1224 落点→`rebase --onto`→四后端 `-Changed` 终读→批 63；1252（下标元素类型收进检查器 fit、删 1224 的 (b) 例外）`lane-rule-engine-b` 只读定因中，等 1224 落点起枝；1251 待派；1235 等 S5。
- 1154 在 language 线：`e31910f1e4` 换底中（`resources.cpp` 两侧都留）；交回 → 批 63。

## 2026-12-30T22:40+08:00 关卡 C-1216-1224（3ccbd06baf）：组函数值按值调用选中：开放 extent 数组实参 Undecided、recordNoMatch 加回、组声明共享；-Changed 6380/6363/5/12 NEW 0；落批 62（d42ea3eb5f）。

## 2026-12-30T23:38+08:00 收工前记录（frontend-dedup）
- **1251**（lane-fact-layer）：D-159 组函数值声明表只读核完：两函数体各同名局部重载、各当 with 值 → **不串、各选各的**（group_single nvm/fvm `(2, 2.5)`；group_collide `(2, 2.5)`/`(11, 22.5)`）；表在类型检查侧 `GenericsState::callableGroups`（generics.h:179，`module::name` 键），local 分支（type_checker.cpp:2612-2718）不填 `groupDeclarations`，builder 各调用点各解（builder_rest.cpp:855-895）。变体风险（模块级同名组+局部同名组并存、模块级组当 with 值 → `module::bump` 撞键）待只读取证；真串 → 按决策者话改用声明身份作键、进 1251（位置：generics.h:179 键型、type_checker.cpp:2792 写入、local 分支记声明指针、fillLocalValueCallee :8096-8099、builder_rest.cpp:855-895）。1251 两例（set_enter/slice_short base 红）在做。

## 2026-12-31T00:03+08:00 重启前交接快照（frontend-dedup；批 63 已落）
- **绑定（车道→卡/枝@尖/树）**：1251→lane-fact-layer（`lane/C-1216-1251-builder-entering-retry` @ `88d0f10097`，树 call-record；变体真串→定 A：局部组声明身份键、模块级保持 `module::name`，同枝另加一笔 + 4 例回归，原两例 set_enter/slice_short 同枝修）；1214→lane-loop-delivery（`lane/C-1216-1214-with-args-enter` @ `bed5985d88`，树 tidy-775；已换底 T，base 复验+四后端终读）；1252→lane-rule-engine-b（`lane/C-1216-1252-subscript-element-type` @ `d42ea3eb5f`，树 tools-buildcheck；等换底 T）；1235 没人做。
- **等待**：1251 A 改动+读数；1252 换底读数；1214 终读；批 64 等重启/00:40。


## 2026-12-31 00:32 协调者（重启交接更新；接 00:04 快照，若重启照此续）
- **411 已发布**：develop=`7aa359a68b`、tag `promotion/411`、record 枝 `record/promotion-411-7aa359a68bc6`（record `d2a2fca168c4` + durations `38cad6f4c9c6`）、records 落 integration `b4cf26cafeb5`；3 条 new red 由 12-30 卡表认领（`autodiff.int_array_state_last.{nvm,fvm}`→C-1216-1260、`registry.no_env_switches`→C-1216-1259）；发布后 daily-all 记 `not due`（记录 1.2 h < 20 h，没白跑）。
- **12-30 daily-all 记录**：`2026-12-30-daily-all-84e3abcefc`（reds 58 行 = reds.txt 58/58；较 12-29 的 60 行新增 8、转绿 10；落 `6c831874021d`）；C-1216-1258 已关；8 条新慢红复核卡 C-1216-1264（tools，lane-rule-engine-b：安静宿主点名复跑，分 load 噪声/真红、核已有卡）。
- **现尖（docs 批后）**：`cd62cd5d47` = `b4cf26cafe` + 1262/1263/1265/1266 四卡（**没有 12-31 promotion-reds-cards.tsv**；411 起算用 `promotion/411` 与 12-30 卡表）。
- **新卡与派工**：C-1216-1261→lane-loop-delivery（T 上 4 页文档片段编译 Invariant Violation；**根因=1248-P1 `0221fcacd8`**，`builder_support.h(236) linkNodes`；等 kernel-tidy 核 P2a 是否已修，不混 1260）；C-1216-1260→lane-moved-witness（1177 `4a57b807ae`/`b49e86a7ac` 后 autodiff 两条 new red；先判期望更新/回归）；C-1216-1259→lane-exec-unify（去 `test/passes/test/plan_refs.cpp` 的 `CAMEL_PLAN_ROWS` env 读，不动 LEDGER）；**C-1216-1262 / C-1216-1263→lane-p6-audit**（D-1231-2：先一类一笔 1262，再四 1263，排 C-1216-1218 前；先收尾 1233 交回；只动 `slot_rows.cpp`/`slot_check.cpp`，fuse 写后端不重文件）；C-1216-1265（module-cache）/C-1216-1266（defects）排队等空位；C-1216-1264→lane-rule-engine-b。
- **批 64 待起**（等重启或 00:40）：pin = C-1216-1257 `351970ad53`（lane/C-1216-1257-stdlib-example）、C-1216-1252 `f775dd6835`（lane/C-1216-1252-subscript-element-type）、C-1216-1241 `07ad971f3a`（lane/C-1216-1241-opt-reds）、C-1216-1248-P2a `9149a3bd7a`（lane/C-1216-1248-compile-path-p2a）、C-1216-1214 `bed5985d88`（lane/C-1216-1214-with-args-enter）、C-1216-1249 `772aa04d30`（lane/C-1216-1249-header-stage3，已换底到 `6c83`，待交回确认）、C-1216-1220 `e902bc4612`（lane/C-1216-1220-cache-loaders，待交回）。P3 `c7e7a3d99d` 等 P2a 落点再换底；1154 仍 WIP1 `0f748e1288`（已催继续 iii）。
- 进行中：1233（p6）、850-② step2（graph-fuse，已催继续、边做边提交）、1250（prl-each）、1251（call-record）、1255（fmt）、1225（stream-s3-fuse）、1249/1220 交回在途。
- 本地已合 develop 的枝清掉 30 条（merged 9 ≤ 20）；CI run 52782055380 linux-x64、win-x64 两腿红，红名归属待 merge-seat-2 抓。

## 2026-12-31T00:54+08:00 关卡 C-1216-1214（5fd0d10890）：落批 64（5fd0d10890）；枝尖 bed5985d88 为落点祖先；with 实参自动装入（两例+回归）。

## 2026-12-31T00:54+08:00 关卡 C-1216-1252（5fd0d10890）：落批 64（5fd0d10890）；枝尖 f775dd6835 为落点祖先；下标元素类型收进检查器。

## 2026-12-31T01:12+08:00 关卡 C-1216-1277（c320dec11f）：只读清点交回：gir/ 仍在推断 18 项 + 资源推断(1235) 按易不一致排序，函数/行号/应读记录/依据齐；全文落 frontend-dedup/gir-inference-list.md；建议 1+3 一卡、2 一卡、4/5/10 一卡。

## 2026-12-31T01:59+08:00 关卡 C-1216-1251（07673033b0）：合进 429e51cddd（批 65）：builder 组规则普通实参进入重试 + slice<0,2> with 默认值两例四后端过；+7 新 case compile.with_arguments 入表（moved 9197→9201）；-Changed NEW 0 对 412 表；规则 29/30。

## 2026-12-31T02:00+08:00 1251 随批 65 落
- 1251 `07673033b0` 落 `429e51cddd`（批 65；基 `64e2d7002d`）：builder 组规则普通实参进入重试 + `slice<0,2>` with 默认值两例四后端过；+7 `compile.with_arguments` 入表（moved 9197→9201）；卡 1251 关。
## 2026-12-31T04:48+08:00 关卡 C-1216-1294（4585f0588d）：落批 68a（merge 4585f0588d5c，批尖 8c22e3b83b）；-Changed 对 415 表 NEW 0；plan-slots 74=base 名单归因；改名条目已入表

## 2026-12-31T05:34+08:00 C-1216-1288 换底重读绿（f117713ff8，底 9bd62b2204）——进 68c
- `-Changed` 对 415 表 `[NEW] 0`、6516 / 6499 / 5 / 12；5 红全 415 表；点名 PASS；ast-hashes/check-doc-links 0；guards 0；plan-fields 0；moved 9208→9212；merge-tree 对 `9bd62b2204` rc=0 tree `7d8226cf`（对 `4c422172a5` rc=0 tree `15535b13`）；卡 1301 未动；限制：声明解析器只问一次签名。

## 2026-12-31T05:34+08:00 1295 停步 WIP（本地枝、未推、工作树留着）
- `lane/C-1216-1295-argument-expected`@`fab6be6370`（底 `7581291164`，2 WIP 8 文件 +226；4 新例 + AST；merge-tree rc=0 vs `e9f2169741`）——待 rebase 重取。

## 2026-12-31T05:52+08:00 关卡 C-1216-1288（ca0ff209db）：落批 68c（merge ca0ff209db6d）；-Changed 对 415 表 NEW 0；点名全 PASS；moved 9208→9214；规则 29 无/30 声明解析器只问一次

## 2026-12-31T06:23+08:00 C-1216-1295 交回（枝 `lane/C-1216-1295-argument-expected` @ `732fc024e4`，底 `0d7011fbde`，3 笔，树 `free-recorded` 净；进 68e）
- 实现：每实参在它自己的 fit 时刻记位置（8 文件 +226）；泛型实参位置在自己时刻固定（4 新用例+3 plan+4 行 AST，+86）；deferred lambda 位置修复（+19/−10）。整枝 16 文件 +321/−0，无改旧删旧。
- 读数：`-Changed -ChangedBase 0d7011fbde -Tier fast -Backends all`：**6509 total / 6492 pass / 5 fail / 12 skip；[NEW] 0 against 416**；5 红全在 416 表。4 新用例全 PASS；定点 all 7/7；命名 all（修前，供慢层覆盖）4292/4275/9。途中自抓自修：`new_values.dropped_lambda_in_a_void_position` 旧期望退化（deferred lambda 记 None 被 builder 丢声明形参）→ 检查器在 pass 位置具体时记 Stated、未定时 fill 记，旧期望未改、转绿。
- 规则 29：0 deletions，只新增 4 用例/3 plan/4 行 AST，无放宽；4 条新预期依据在交回。规则 30：`typed_tree.h ArgumentExpected` 格由检查器写、builder 只读（overload_resolver/type_checker 写；builder_call/builder_with/builder_literal 读；resolver 保留项已说明）。
- checks：ast-hashes 6710/0；plan-fields 669/9218/0；doc-links 973/973；process-traces report-only（既有历史文本）。merge-tree 对 `a86b083aa3` rc=0 树 `ac734dcf1b2a`。

## 2026-12-31T06:30+08:00 关卡 C-1216-1295（35d9b1b88f）：落批 68e（merge 35d9b1b88fc1，含到达合并 1ccdb18e40）；-Changed 对 417 表 NEW 0；4 新用例全 PASS；规则 29 新预期 4 条旧改 0；规则 30 检查器记 builder 只读；moved 9214→9218 (+4)

## 2026-12-31T06:45+08:00 418 判 new red（未发布）→ 开卡 1319 + 卡表行
- 418：job `20261230-222929-35d9b1b8`、钉 `35d9b1b88fc1`、06:29:30→06:42:34（13m04.1s），compile 97 s exit 0；`[records] 2026-12-31-promotion-418: 10921 cases, 37 red, 1 new, 0 new crash`；`[unattributed] linear.loops loops.grad_struct_array_name_types`；`[gpu] 0 red, 0 new`；`[done] new red`；develop 仍 `8e4fa65706a4`、tag 仍 `promotion/417`；未建 record/tag。
- 失败：`Error: the anonymous run is not spelled with the named type`；jgir 里 `{ x: float, y: float }` 出现 0 次；数值不变（兄弟 `loops.grad_struct_array_name` 仍 PASS）。
- 归因 68e=1295：`builder_with.cpp` `visitWithNode` 新增 `if (typedArgumentExpectationRecorded(gct->at(i))) wanted = typedArgumentExpectedOf(gct->at(i));`——`acc->append<{ x: float(i) * w, y: 0.0 }>` 的 with 实参字面量按声明参数类型（P）建图。417 钉→418 钉只多 docs+1295。
- 处置：开卡 **C-1319**（frontend-dedup；派 1295 原车道 lane-rule-engine-b 修：恢复匿名类型保留，最小改）；卡表 `internal/reports/2026-12-30-promotion-reds-cards.tsv` 加行（`linear.loops`/`loops.grad_struct_array_name_types`→C-1319）+ 注释；推尖后令晋级席 `promote.mjs publish --job 20261230-222929-35d9b1b8`（读尖上卡表重判、不重跑）发布 418；修落再起 419（含 68f）。

## 2026-12-31T07:15+08:00 关卡 C-1216-1319（22787cddee）：落 68i（22787cddee，批合并 e78279aabb9e）；with 实参恢复旧路后 loops.grad_struct_array_name_types 与兄弟四后端 PASS、三组 185/185、-Changed 对 417 表 NEW 0、规则 29 未改、30 一处；1 文件 -7。真修（检查器记对、建图器只读）在 1301。

## 2026-12-31T07:27+08:00 1319 落 68i、卡关；1301 判据加「检查器记对」
- 1319 落 `22787cddee`、卡关（退回老路稳住 418 红；真修在 1301，D-1231-58）。1301 卡面加：「查清 append 带匿名结构体字面量时检查器为何把位置记成具名类型，改在检查器里；建图器只读记录（with 实参也只读）」、done 加「with 实参只读记录、`loops.grad_struct_array_name_types` 绿」；已通知 lane-fmt。
- 1289 卡关（被 1298 取代，graph.h 收工）。

## 2026-12-31T07:31+08:00 1279 派 lane-rule-engine-b（frontend-dedup 第 2 条）；1301 加判据
- 1279（前端去重 A，泛型调用 bindings/instanceKey/instanceType/checkedBody/expected 读记录 + 删旧绑定路）派 lane-rule-engine-b（`call-record` 树、新枝 `lane/C-1216-1279-generic-call-records`）；边界：1301 的范围（typedArgumentExpectedOf 家族、with 实参、推参数位置/旧读者分支）不碰；同区改动交回列 hunk，合并位按序。读对 419 表。
- 1301（lane-fmt）判据已加：查清 append 带匿名结构体字面量时检查器为何把位置记成具名类型，改在检查器里；建图器 with 实参也只读记录；以 `loops.grad_struct_array_name_types` 为准（D-1231-58）。
- 1319 落 68i 后卡关；1235 前置 S5 未开卡故不派。

## 2026-12-31T09:31+08:00 1301 换底重跑中；1279 等 1301
- 1301：-Changed fast 对 421 表 NEW 17（旧底 `6756115f81`：conv2d_shape/pipeline 4+4、pipe.call_forms 2、stream.value_position、gradient_type.printed、err_operator_no_hint.nvm、overloads_to_operators 4）；不改期望；清 detached 调试改、换底 `4d898316cd`（届时尖）后重跑报 NEW。1279 待 1301 落定。

## 2026-12-31T09:45+08:00 1301 本步 `dea4568e54c`；暂停
- 1301（lane-fmt）：type_checker 两处修（见 architecture 09:45）；extent plan 21/9/0/12、conv2d_shape/pipeline 绿；余 4 plan 线索：grad 缺 pure、pipe/generic_values `__is_null__`/`__null_value__` unrecorded 路径；调试清理完（_tmp_debug 与 /tmp 脚本删）、树净 `dea4568e54c`；放行后本地复测 4 plan → 换底 `1d2783a7a3` → `-Changed` 默认 fast 报 NEW；1279 等 1301 落定。

## 2026-12-31T10:00+08:00 报点（02:00 UTC）
- 1301：`dea4568e54c`（extent 8/17 修、conv2d/pipeline 绿），余 4 plan（grad pure、pipe/generic_values unrecorded 路径）复测→整理→换底 `ae04ab8efa`→`-Changed` 报 NEW；1279 等 1301 落定；1235 等 one-builder S5（未开卡）。

## 2026-12-31T09:58+08:00 1301 停手（D-1231-83）
- HEAD `34816363857d8c7bd54e033b1215c22b60e0bed0`（枝 `lane/C-1216-1301-delete-old-readers` 3 笔 a87→dea→348）、base `6756115f81`、dirty 0；未 fetch/未换底/未推。本笔 `Measure function resources in recorded call signatures`（`BodyReader` 闭合函数实参资源子句；只留已验证改动，with 实参改动与调试已撤）。
- 旧底最后读数（`run 20261231_095150_38880_9yi3`，4 计划）：`total 254, pass 154, fail 4, skip 96`，fail = `stream.value_position`、`err_operator_no_hint.nvm`、`overloads_to_operators.fvm`、`pipe.call_forms.fvm`；**旧 17 条去向：已修 9（extent 8 条 + `grad` 缺 `pure`），尚余 8 条本枝新红**（`stream.value_position`、`err_operator_no_hint.nvm`、`overloads_to_operators` 四后端、`pipe.call_forms` fvm/nvm）。`grad` 图上签名已带 `pure`（type_packs 不再红）。
- 余：①`overloads_to_operators`（with 实参函数名位置）；②`stream.value_position` 与 `println(id)`（NativeGeneric 仍吃检查器已绑定签名）；③`pipe.call_forms` 输出 `[\uFFFD]`；④换底 `ae04ab8efa`+`-Changed` 报换底后 NEW 与旧 17 逐条去向；⑤ trace-check/handback；1279 等 1301 落定，不提前动。

## 2026-12-31T10:02+08:00 1154 停手回执（D-1231-83；未交回）
- HEAD `003603ae2f`（`fix(kernel, opt): carry a closed chain's waits and hand its followers over`），底 `6e279c412a`，dirty=0（探针改动已撤），枝 `lane/C-1216-1154-read-dependency` 5 笔 ahead；未起新构建/测试、未换底/未整理/未推。
- 读数（09:51–09:57 本机 fn-values-r2 树）：**S2 = 提交 2+3 态**（4 src dirty，`-AllowDirty` 点名）run `20261231_095251_42704_p347` → `custom_rule.simplified.nvm` PASS、`defun.effect_place_after_inline_plain.opt` PASS，`total 2, pass 2, fail 0`；**S3 = HEAD 仅 `draft_inline.cpp` 退回 3cc**（1 dirty）run `20261231_095337_46268_fdt6` → 同 2/2 PASS。⇒ 余 2 红**由提交 4 `f708305383` 的 `draft_inline.cpp` 改动（H1 callWaiters/bodyExits、H2 提前 redirect、H3 skip callWaiters、H4 末尾 redirect）引入**，非提交 2/3、非 `draft.cpp` redirects/ORDPRED。12-plan 现内容（`20261231_093702_17416_pcak`）：1351/1348/3 fail = 那 2 条 + `loop_grad_zero_rounds`（420 表内已知）；B effects_kept 8、C 13 全绿。
- 根因证据（只读 dump 探针已撤，日志 `D:\Temp\fn-values-r2-1154-dump{1,2}.log`）：custom_rule `__root__` 环 `34←31←28←37←34`，N28 内联 body 里的 `clip$spec9` 调用 place 被设成 caller 区 r1 的 splice 值 gate N37；defun `main` 错误对 (3,21)， println 语句失去 place/order（`sync=[]`）。
- 放行后按序：① 提交 4 内 H2/H3/H4 三探针定位 → 最小修（设计判断则按 D-1231-41 报根因+两案）；② A/D 6 条旧底 `6e27` 归属（`git checkout 6e279c412a -- src` 21 dirty + 5 plan `-AllowDirty` 点名）；③ ast 行规则 29 已备（新增 case 记录，不改期望）；④ 整理 1–2 笔——**Lead 定：标题改 Conventional（本地未推枝，合并中间态允许改写/压笔）**；⑤ 换底 `ae04ab8efa`（届时应含 1324 等）→ 全量 `-Changed` 对 422 表 → 四后端 → 规则 29/30 → 树净/底/尖/merge-tree → 交回。

## 2026-12-31T11:14+08:00 暂停回执（1301）：HEAD `63051c867a`；全量 `-Changed` 对 423 表 **NEW 165**（不是 NEW 0）
- lane-fmt：枝 `lane/C-1216-1301-delete-old-readers` @ **`63051c867a`**（4 笔 a87→dea→348→630），树净、停手；base/merge-base 仍 `48137c2859`（423 合入点），未换底、未推。已 fetch 见 `origin/integration`=`248e173867`。
- 全量 `-Changed`（`-Tier fast -Backends all -Jobs 8`，对 promotion 423）run `20261231_105419_20924_cyyn`：`[SUMMARY] total: 6366, pass: 6184, fail: 170, skip: 12`，**`[NEW] 165 new red(s) against promotion 423`**。定向 4 计划在 630 上全绿（254/158/0/96）；全量多出大量 `opt.* / modules.stdlib_values / modules.rules` 的 `expected exit 0, got exit 1`。**高度怀疑 630 新加的「with 缺位时回填 selectedSignature 参数」或 NativeGeneric 新拒绝判定误伤库代码/opt 程序**（只影响全量程序，4 计划未覆盖）。放行后先读 failure stderr 定位（不新起 run），修到 NEW 0 再交回。

## 2026-12-31T11:34+08:00 1301 让位停手（D-1231-95）：收窄改动已提交 `e6d862bdb3`（5 笔），未验证，候再放
- lane-fmt：HEAD **`e6d862bdb3`**（枝 `lane/C-1216-1301-delete-old-readers`，5 笔 a87→dea→348→630→e6d），树净、未推、未换底（base 仍 48137/423）；新提交 `fix(typecheck): keep selected signature for native generic calls`：NativeGeneric 默认仍记 `selectedSignature`，只在 ①stream 在值位 ②泛型函数值落在 bindable 类型变量位时记空，其余不问 resolver。上一读数仍 `run 10924…`（total 6366/pass 6184/fail 170/skip 12，对 423 `[NEW] 165`），**本提交尚未重跑验证**。
- 停等再放；再放后：先 4 定向计划 + `stdlib_values`/`opt` 抽查绿，再全量 `-Changed -Backends all` 对 423 表 NEW 0。
- **空位默认次序**：1329 是插队占 1301 的位，1329 落定后位回 1301（先验证 165→0）；1328、1256 等「常跑 6 条」里有人交回落定后空出的位（1328 先、1256 后）。

## 2026-12-31T13:40+08:00 1301 停手待放行：静态复核发现 e6d 调 private `DeclaredFuncTypeResolver::streamWhereAValueIsRead` 不能编译，改用公开 `streamInValuePosition(valueTypeOf(actual), declared)` 复刻判定并 amend → HEAD `af74ab09d6`（第 5 笔）
- lane-fmt：`af74ab09d6`、树净、未构建/未测试；收窄语义不变（NativeGeneric 默认 `selectedSignature`；仅 stream 在值位/泛型函数值落 bindable 类型变量位记空）；上一读数仍是 630 的 165 新红（根因 630 已定位、修在 af74 待验）。
- 判：仍待放行（位在 1329 手里，1301 仍算 6 条常跑内）；放行前让它只做换底（不构建/不跑 plan），有冲突停手；放行后 4 定向 + `stdlib_values`/`opt` → 全量 `-Changed -Backends all` 对 423 表 NEW 0。

## 2026-12-31T14:05+08:00 1301 候放：5 笔压成 1 笔（读数前整理），HEAD `1b0696053a`，树内容未变
- lane-fmt：`lane/C-1216-1301-delete-old-readers` @ `1b0696053a`（1 笔 `refactor(compile): record call positions and graph signatures in the checker`；`origin/integration..HEAD`=1；merge-base=`c88795f9dd`；树净）；树内容未变（11 files +503/−558，收窄修复在内）；未推、未构建/未测试。仍停手待放行（1329 占位）；放行后 `-Changed -ChangedBase 48137c2859 -Backends all`，先 4 定向 + `stdlib_values`/`opt` 抽查。

## 2026-12-31T14:15+08:00 1301 候放 55 分钟：报决策者问是否提前起第 7 条；默认守 6 条上限继续候放（1329 落定即放）
- 车道问放行时点（自 11:14 无构建/测试；最终 1 笔 `1b0696053a`、树净、base `c88795f9dd`；未验读数仍是 630 的 165 新红；构建机 test 队列 1154、build 队列 1329）。已报决策者：6 条常跑在跑、1329 未交回、1328/1256 候位、堆 23.7/31.4（75%）；**默认守 6 条上限、1301 继续候放**，1329 落定立即放；若决策者点头提前起第 7 条当轮放。已回车道：保持树净、别起 run，放行消息到按序跑。

## 2026-12-31T14:20+08:00 D-1231-102：1301 现在放（先 165 定向，归零再 -Changed；余红按原因归类）；常跑上限 6→8；1256 等下一空位；424 job 已回
- 决策者：堆一小时稳 24，常跑上限 6→8；**放 1301，隔两分钟放 1328**；1256 等下一个空位；到 26 不加、到 27 先停 1328/1301。**1301 先跑它自己那 165 条，归零了再跑 `-Changed`；还剩几条按原因归类报，别反复整层重跑。** 424 起了没有回任务号。
- 已放 lane-fmt：① 630 读数那 165 条定向跑；② 归零 → `-Changed -ChangedBase 48137c2859 -Backends all` 对 423 表 NEW 0；③ 余红按原因归类（用例名、原文、原因/该改哪处），不整层重跑；不改期望（规则 29）；树净不推。已放 1328（lane-graph-fuse，读数起跑 ≥2 分钟）：先换底到当前尖（`c88795f9dd`）再改——`makeBoundFunction` 先填闭包后写槽、删 `rootSlot` 形参与说明、由调用者写槽；两例进现有计划；交回写“现有布局下不触发”（附含 1218 构建上改前/改后读数）；树净/底/尖/merge-tree、`-Changed` 对 423 表 NEW 0。
- 回决策者：424 job `20261231-035500-c88795f9`，11:55:00 起，钉 `c88795f9dd`，层 all，基准 423，全量重编；11:59:30 compile 192 s 过，measure 中。

## 2026-12-31T14:40+08:00 1301 已起 165 定向（run `20261231_121445_37260_47sw`，底 `c88795f9dd`）
- lane-fmt：`-Plan all -Entry <630 读数的 165 条>`，`-Tier fast -Backends all -Jobs 8`；165 条=8 条旧红+157 条 630 新红，不含 loop_gradient 4 行（列表只有 `vjp_api.gradient_under_std_opt.nvm`）；名单存 `D:\Temp\c1301-165.txt`；HEAD `1b0696053a` 树净；正在 build。收尾后换底到 `6a0d853799` 再跑 `-Changed -ChangedBase 48137c2859 -Backends all` 对 424 表 NEW 0。

## 2026-12-31T12:25+08:00 1301 165 定向：195 started / 10 fail，8 旧红全绿；10 条同一原因（with pack 的 void 位被回填）已修、换底 `6a0d853799` 重跑
- lane-fmt（run `20261231_121445_37260_47sw`，底 `c88795f9dd`）：8 条旧红全绿；10 条同因：`with <...args>` 包的实参被 `recordArgumentPositions` 的 with 回填补了 pack 的 `void` 位置（只应回填固定 with 位）→ 改 `fixedWith = withTypesCount - (hasWithRest?1:0)`，pack 位不回填；`overloads_to_operators` 的 fixed with 函数名位置仍回填。10 条：`compile.fstring/fstring_nested.{nvm,fvm,jit,prl}`（block: null）、`compile.tagged/combined.{nvm,fvm}` + `entering.never_fails`（v ?? -1 得 null）、`compile.with_arguments/with_arguments.nullable_argument.{nvm,fvm}`（5/null/null vs 5/-1/5）、`opt.camel_inline_order_edge/camel_inline.order_edge.runs`（null 1 vs 3 1）。已 amend 并换底到 `origin/integration 6a0d853799`：**新 HEAD `5d417fa4be`**，树净；正重跑 165 定向，归零后 `-Changed -ChangedBase 48137c2859 -Backends all` 对 424 表。

## 2026-12-31T12:40+08:00 1301 165 定向归零（新尖）：run `20261231_122042_2916_urqz`，195/195 pass，HEAD `5d417fa4be`（base `6a0d853799`），树净；已起全量 `-Changed -ChangedBase 48137c2859 -Backends all -Jobs 8` 对 424 表
- 上轮 10 条全绿（with-rest 包不再被回填 pack 位置）；`overloads_to_operators` 仍绿。run id 稍后报。

## 2026-12-31T12:45+08:00 1301 全量已起：run `20261231_122254_42060_ehrw`，HEAD `5d417fa4be`（base `48137c2859`），555 plans/10935 started（whole fast layer），树净；结果按 424 表报 NEW

## 2026-12-31T13:35+08:00 1301 整层读数（`20261231_122254_42060_ehrw`，HEAD `5d417fa4be`）：10935 started，46 红=32 表内+**14 NEW**（对 424 表）；初归 3 类，疑 with 回填扩到非函数位 → 收窄 `asFunctionType(position)!=nullptr`，定向 14+4 中
- `[tier] fast: 555 plan file(s), 10934 declared test entries, 10935 started`；`[SUMMARY]` 待贴（log `D:\Temp\c1301-changed-424.log`）；reds 46，`[NEW] 14 new red(s) against promotion 424`。
- 46 红里 32 为 424 表已有；**14 NEW 按原因初归**：`rules_picking.matches_{single_rule,then_rewrite_at}`×4（8 条，`matches<plus_ten>`/`rewrite<[plus_ten],at:...>` 的 with 实参被回填）；`autodiff.loop_collect_{grad,tangent}.{nvm,fvm}`×4；`si_row_loop`、`si_shape_operator`（2 条，`dim<1>`/`reshape<shape(x)>` 等形状实参丢精度）。共同嫌疑：with 回填不只该给 function-typed 位置，非函数 with 实参（shape/rule/value）也被回填 selected 参数 → 现加窄为仅 `asFunctionType(position)!=nullptr`；正跑 14 条 + `overloads_to_operators`×4 确认。若仍红再查 NativeGeneric graphSignature（是否需按旧建图器语义问一次 resolver 而非直接 selectedSignature）。
- 判：方向对；先 14+4 定向，绿后**再跑一次整层 -Changed 对 424 表**（交回读数须整层 NEW 0）；仍红再查 graphSignature，不放松期望/判据。

## 2026-12-31T13:40+08:00 D-1231-104（1301）：函数位收窄只作验证、不作交回修法；位置类型与实参类型两格分开记（都由检查器写），先查 14 条里谁在盖
- 裁定原文要点：记录的含义只有一条——**位置类型说“这里要什么”、实参自己的类型说“它是什么”**，两格分开记，都由检查器写。建图时：需靠位置才能定下来的（重载名、无标注 lambda、空数组、规则名数组）按位置定；已有自己类型的值（`shape(x)`、`dim<1>` 的 1、`[plus_ten]`）保留自己的，**更精确的不许被位置类型盖掉**，只在需要装入时转换；形状丢精度就是后一种被盖掉了。
- 要求：先查那 14 条里是谁在盖：① 建图器读位置格时不看实参自己的类型 → 在该处改；② 检查器把位置写进了实参类型格 → 改检查器。两边都不需要问“是不是函数类型”。若位置格确实只对函数有意义，把理由和例子报回再定。
- 已转 lane-fmt：`asFunctionType(position)` 窄化只用于验证猜测；定向 14+4 绿后整层一次对 424 表；按两格语义改。

## 2026-12-31T13:52+08:00 1279 重派：lane-kernel-tidy 自绑 dev/1279/call-record（D-1231-109 空位次序第一张；frontend-dedup 2/2 将恢复）
- 前手（lane-rule-engine-b=e679c6d8，12:44 起改做 1329）在 `call-record` 枝 `lane/C-1216-1279-generic-call-records-2` @ `08ac4ed2d7` 留 2 笔半成品（`23f2f88560` Read generic call instances from the checker's record、`08ac4ed2d7` Settle a recorded call's resource join before building its instance），树净；拨给 lane-kernel-tidy 接着做（先读这两笔/diff，换底届时尖 `a10218cdc596`）。
- 1279 卡面：do＝泛型调用 bindings/instanceKey/instanceType/checkedBody 与每实参 expected 改读检查器记录（`resolveGenericCall`/`instantiateForCallBinding` 等 4 处）；记录空/未 checked 才回旧绑定；同枝删旧路。done＝主路径读 Selected/ResolutionRecord/typedExpected（0 处自算 key/绑定）；旧路删；1209 探针 key 异/instanceType 异/期望位 GIR 独有前后对比；点名 + faults + `-Changed` 对 425 表 NEW 0；规则 29/30；树净/底/尖/merge-tree。

## 2026-12-31T14:20+08:00 **1279 请裁（lane-kernel-tidy）→ 裁 (b) 本枝修检查器记录产生处、不恢复不符守卫**：换底 `a10218cdc596`、尖 `56b954957b`（3 笔 `6f0c1b843e`/`2cae14134f`/`56b954957b`）、树净；去资源 join 兜底后 fast `-Changed` run `20261231_140241_40004_flus` 35 红、对 425 表 `[NEW] 3`：`loop_gradient :: body_effect_runs_once_per_round.{nvm,fvm}`（vjp.cml:119:33 `split_transpose(jvp(f))`：F 记录承诺 `pure`、实际含 console）与 `modules.ckpt :: type_directed_map_unzip_and_ordered_fold`（tree_operations.cml:24:23 `tree_unzip(r,p)` 记录 R=S=p 类型，r 实为 tree_map 结果）。定向 `inferred_resources.plan.toml` run `20261231_140021_46528_83gg` 0 红。
- 裁：(a) 不符回旧绑定守卫退回（卡面 do“记录空/未 checked 才回旧绑定”、规则 30 ②、D-1231-106 读记录）；**(b) 两处都按“检查器记录内容错”，本枝修产生处**：① 泛型调用 bindings 按各实参已实例化类型记（R 取 r 的 tree_map 结果）；② 函数值资源承诺按实际/测得写入（查资源推理给 lift/捕获函数值写记录处）。各一次定位，若属别子系统/别卡设计缺口→停下报证据（期望 vs 实际、产生处行、属谁），不恢复守卫不改期望。修后 3 红重读、全层对 425 表 NEW 0、规则 29/30、树净攒枝不推、换底届时尖。
- #3 确认：每实参 expected 在底 `6196e28fa8`（`builder_call`/`builder_with` 读 `typedArgumentExpectedOf`）；`signatureForArgumentContext` 旧读者只剩空记录兜底→1301 删旧读者清单；1279 不再做 #3。

## 2026-12-31T15:03+08:00 1301 全层读数被 30 分钟上限截断（`compile-path-s3` / `lane/C-1216-1301-delete-old-readers`，未跑 132 项；连同 load 89、timed out 11、NEW 9 全为负载/截断产物）——**读数不可比、作废**（lane-fmt 已自判不交回）；按 D-1231-117 等重启后宿主空些、换底届时尖（`e2494d6933a5` 或更新尖）重跑全层，不抢现在。

## 2026-12-31T15:20+08:00 1301 换底 `e2494d6933a5` → 新尖 `127baea255`（单笔、树净、未推；range-diff `=`）；新底受影响 33 条重读 **33/33 PASS**（run `20261231_145100_48156_46uc`；14+4、旧 17 全数、loops.grad_struct_array_name_types、sum_axis_rank）；guard/traces/doc-links 0。宿主 load 约 70、三条 `--changed` 全层在跑（fn-values-r2 20m、wait-fallback 18m、refcount-base 7m）；1301 用 `-QueueOnTreeLock` 排上全层 `-Changed -ChangedBase 48137c2859` 对 425 表，不轮询抢槽；重启若打断按落盘决定重读。

## 2026-12-31T16:40+08:00 关卡 C-1216-1301（9bf191c9e7）：1301 落点 9bf191c9e7。3 例 PASS；47 点名 fast 47/47；68 点名计划 1039/1039；8 慢例 8/8；31 目标/6405 与 b41 层跑已停不作读数；19 停止前 FAIL 全在 426、表外 0；对 426 NEW 0；慢诊断 diag_fixes/diag_catalog 等未跑，427 钉 15579 不含 1301，记下一趟/日跑缺口。树净/merge-tree rc=0。

## 2026-12-31T17:50+08:00 **1279 落第六批 65818f32aa 关；1339 两车道；1344 归 1339；16 红不入卡表、428 不发布（D-139/140/142）**
- 1279 随第六批落 `65818f32aaf7`（批 `65818f32aa`，p1=`9ad20156fe` 撤表后尖、p2=`6bc6c1056f`，1279 枝 `4bb004b6dd` is-ancestor rc=0）：4 文件 +415/−156；交回 6527/6490/25（9 表内 + 16 底红），无 1279 基底确认 `38124` 恰 16；AST/traces/guards 0/0/0、merge-tree `959eb8b2`；卡关（--commit 65818f32aa）。
- 1339 两车道：lane-fmt 四修；lane-kernel-tidy 清单+①②。**1344 unwrap.take_layers ×4 归 1339 车道**（task-31）：先在 `9bf191c9e7` 上跑，红=1301 引起、你修，正确结论 `maybe(3)!` 为 `int?`、外层只剥 `!`；不红再对 1330/1154 各查。1339 的 16 底红按 1342/1343/1344 剔除。
- 16 底红归属（D-139）：blocks 4→1342（原 1330 车道改用例）；callback 8→1343（1340 车道，最急、同笔先于两处）；unwrap 4→1344（1339 车道）。**D-140：相对当前 develop 新出现的红，不论有无卡都不进卡表；卡表只登记 develop 上本来就有的红。** 44f5 的 16 行整文件撤（撤表单笔 `92b57081a6`），落尖 `9ad20156fe`；428 钉 `65818f32aa`（含 1279+撤表后尖）、**不带 `--publish`**、只为列全新红；修完 16 条起 429 发布。
- D-142：428 钉死不发布，余下合并不等它；merge-seat-1 空着照常编，1338、1317 交回哪条编哪条，修 16 条三笔（1343+1340、1342、1344）一交回插最前；交回发 seat-1（抄 seat-2）。

## 2026-12-31T17:26+08:00 关卡 C-1216-1279（65818f32aa）：第六批 1279 落 65818f32aa；6527/6490/25（9 表内+16 底红）；4 文件 +415/−156；NEW 0；AST/traces/guards/merge-tree 齐；卡关

## 2026-12-31T17:58+08:00 **1339 ①② 读数；1339 四修三件落；1339 ④ 口径**
- 1339 ①②（lane-kernel-tidy）：枝尖 3a1f68a432a，31 点名目标四后端 run `20261231_172217_18144_xn0r`：6527/6490/25/12；25=9 表内+16 底红（1342 blocks×4、1343 callback×8、1344 unwrap×4）→ 对 426/427 NEW 0；provenance tip 3a1f68a；split build 48.7 s/test 615.1 s；sha256 da77bf6a8ace；证据 fetched/xn0r/reds.txt；交回页 D:\Temp\c1339-handback1.md。
- 1344 归因：9bf（1301 批）三计划 222/222 四后端绿（run `20261231_173540_49144_9ynn`）→ 非 1301；1330 单独 ee2033109e 在跑；静态指 1330 setArmResult/coerceArmExit（null 臂 Void × int?! → int?!? → maybe(3)!=int??）；拟在 builder_control.cpp 同 1339 枝第二笔修（详见 defects history）。
- 1339 四修（lane-fmt）：三件已落 `0d4992357b`（检查器记录/删建图器副本/合位置循环；shape_inference、rulesets、overloads、generics、function_values、with、surface、operators 等 16 计划 0 red），正在起 `-Changed` 四后端；④ stdlib 冷编三数：历史无 1301 前/后 52 单位冷编数，已给口径（前=15579c、后=0c485/9bf、本卡后=1339 枝，同机交替，52 单位冷编 CPU 中位；wall 一并报），数出来随交回，不单开枝。

## 2026-12-31T18:18+08:00 **1339 ①②+1344 落 e119a924bc；D-151 ③**
- 1339 ①②（列表推断收净）+ 1344（addArm unwrap 修正）随批九落 `e119a924bc`；**1339 仍开**（四修 lane-fmt 枝 `0d4992357b` 换底 e119a924bc 重取）；1344 关。
- **D-151 ③**：1344 `builder_control` `addArm` 若自加判断去重推汇合类型，收尾改为读检查器给该分支记的类型（检查器不对在检查器改）；`joinTypes` 建图器少一处调用；记 1339、落点后做，lane-kernel-tidy 接（先看 lane-fmt 四修枝文件面，同文件报我排先后）。

## 2026-12-31T18:30+08:00 D-151 ③ 开工：1339 addArm 改读检查器记录（lane-kernel-tidy）
- 文件足迹核对：lane-kernel-tidy 落点 type_checker.cpp（recordJoinType ~11630-11672、walkPick 调用 ~11807/11890、walkExit ~11498-11525）与 lane-fmt 的 0d4992357b（type_checker.cpp ~2335-2714 recordCallFacts 等）相距 ~9000 行、互不重叠；不碰 builder.h；branch 自 e119a924bc，卡 1339 绑定未动。已裁：**直接开工、不等 lane-fmt**，落完后 merge-tree 核无冲突。
- 做法：检查器 recordJoinType 增“按位置”回答（镜像 coerceTo：assignable 留自身（rank-zero/同名同布局结构按 builder 转 P）、error-in-fallible→P、entersImplicitly→P、range→array、array→stream→P），再 fold joinTypes；&&/|| 位置传 bool，Cond/if/match 传 place.expected；walkExit 在 exitExpected 分支给 return 节点记 recordedValueTypeOf(value)，使以 return 结尾的臂有记录。建图器 addArm 读 typedTypeOf(gct) 作汇合类型；record 存在时不调 joinTypes（**joinTypes 少一处调用**），1415 的 void 特判只 fallback 用；缺记录才走旧 fold+诊断（branch_return_mismatch 等语义诊断保留）；仅真 pick 调用点读记录（合成支 guard 分支、case chain、peelPipe、negate、fused loop 不读）。交回须点名 addArm 实际所在文件（lane 称不动 builder_control.cpp）、joinTypes 少掉的调用点、take_layers unwrap×4、decorators/effects_syntax、branch_return_mismatch 等诊断、四后端、-Changed 在 e119 的选层读数、树净/底/尖/merge-tree、规则 29/30。
- lane-fmt 的 1339 四修（0d4992357b）需换底到 e119a924bc；与 addArm 同卡两席、合并时核无冲突。批十暂缓（等 1279/1281 裁定），随批十一。

## 2026-12-31T18:46+08:00 lane-kernel-tidy 转 1348；1339 addArm 改动存 patch 待归位
- D-151 ③ addArm 改动已按采纳方案写完（checker 定位规则 + recordJoinType 传位置 + walkTaggedPick plain 取 unify + walkExit 补记 return 值类型；builder.h/builder_control.cpp 签名加 joinFromRecord、addArm 读记录去 joinTypes、真 pick 调用点传 true，guard/peel/negate 不传），**未提交、未验证**；存 `D:\Temp\C-1216-1339-addarm-record-wip.patch`（4 文件 +181/−51），树还原干净，枝 `lane/C-1216-1339-addarm-record`@e119a924bc 保留；带该 patch 的 unwrap 读数 run 28748-20261231183730 在排队/构建，结果出来后报。
- 按 D-153 lane-kernel-tidy 转 1348（1279 根因修）；1339 addArm 待其 1348 交回后回来做，或 lane-fmt 四修交回后接（打 patch、自验、按 D-151 ③ 交回）。

## 2026-12-31T18:49+08:00 1339 addArm 排队读数（带 WIP 补丁）编译+unwrap 9/9 fvm 绿
- run 28748-20261231183730（unwrap.plan，带 4 文件 +181/−51 WIP 补丁，release）：编译通过、9/9 fvm PASS、0 红、check-doc-links 过；未跑四后端/其他计划——只作 addArm 编译+take_layers 证据。WIP 仍在 D:\Temp\C-1216-1339-addarm-record-wip.patch，枝 lane/C-1216-1339-addarm-record@e119a924bc 未动。待 1348 交回后回来做，或 lane-fmt 四修完接。

## 2026-12-31T20:22+08:00 D-1231-169：新卡 C-1216-1360（条件结果两份枚举并一份）；排本车道现活之后、不急
- 决策者派：[frontend-dedup] `ConditionProblem::Kind`（typed_tree.h）是 `WhenOutcome`（builder_types.h）的抄本，`builder_call.cpp` 用一个 switch 逐项翻译。并成一个枚举：检查器写、建图器读，switch 删掉。口径：按各线次序排、不停在做的活；1209 交回后同一条车道接着做，不急——**1209 已停损（12-30 19:55 并入 1235）**，故本卡排在 lane-fmt 现活（1339 → 1235/481/482）之后；已开卡 C-1216-1360（do 112 字）并告 lane-fmt。

## 2026-12-31T20:35+08:00 关卡 C-1216-1360（3c73a23188）：已随 P170/1338 落 3c73a23188：WhenOutcome 唯一声明移进 typed_tree.h，ConditionProblem::Kind/ConditionAnswer 删，builder_call 翻译 switch 删（21 处改 OracleAnswer）

## 2026-12-31T20:40+08:00 1339 四修交回 @0de88c21f9（-Changed NEW 0；四后端 127/127 原两红转绿）；1360 关（P170 已落）
- lane-fmt：T 上换底，尖 **`0de88c21f9`**（`4ad7626777`+`0de88c21f9`，range-diff 两笔 `=`，8 文件 +532/−543 合 −11；树净、未推）；当前 integration 55c2d6bf4c（仅 docs/internal），merge-tree `a7d44ebb4ac0` exit 0。
- 四项：① checker `ruleSetShapesOfExpr` 唯一、`ruleSetValue` 进记录、builder `resolveDependentSignature` 读记录；`compileTimeRuleSetOf`/`ruleSetNamesOfData`/`literalRuleSetOf` 同笔删；concat 按记录选中算子身份。② 实参 `staticArg` 逐参记录、builder 读；删 `callStaticsFor`、去 `uriOfCallForm` 猜测；`arrayStaticsOfNode` 填 constas/常量洞、计算元素有记录。③ 两段图签名循环并为 `graphSignatureForSelectedCall`。④ 折叠值进 call/实参/数组记录，嵌套不逐层重算；余留仅编译器造输入读已建节点/字面（报备，非 checker 推断副本）；`resolveDependentSignature` 无记录即 continue。
- 读数：`-Changed -Backends all` run `20261231_200556_44484_qtfg`，对 427 `[NEW] 0`（10 后端；6464/6447/5/12；5 红全 427：transforms×3、opt×1、tiles×1；无 1356 族红）；四后端 constas,match run `20261231_202257_44456_ga88` 127/127/0，原两红转绿（`constas_with_any_position.*`、`match.generic_variable_rule_set_metric_passed_is_refused.*`）；图/诊断逐例、AST/traces/guards、doc-links 齐；规则 29 无 `.cml`/期望/说明改动；规则 30 旧路同笔删。④ 51 单位 6 轮（不含 probe_batch；旧页 52 分母已更正）：终枝高负载（load1m 中位 62.68）CPU 7306.6/7328.8/8038.1 ms、墙钟 14560.4/14930.1/17823.0；换底前安静 6 轮（11a838，load 19.93）CPU 6503.3/6575.3/6634.8、墙钟 6555.1/6620.6/6712.6；安静下 current vs after +0.9%（无可分辨变化/无冷编收益）；高负载 +9.7%，同窗 load 62.52/32 comparable=false。安装/结果留宿主 `~/camel-work/.tmp/C-1216-1339/`。
- addArm 半按 D-153 未入本枝（1348 仍在跑，等指令）；task-22 四修按卡关。**入批十二**。
- **C-1216-1360 关（commit 3c73a23188）**：D-169 派的“ConditionProblem::Kind 与 WhenOutcome 并一份”已由 P170 随 1338 落（批八）；同物重复，不再派；本线仍一条车道。

## 2026-12-31T21:05+08:00 常驻线归位：1348 改归本线；lane-fmt 改绑 1235（先 S5，1363 撤并入）；1362 移交 tools-cleanup
- 提醒读数：常驻线 frontend-dedup 该 2 条、只有 0 条已 2 小时 9 分（lane-fmt 1339 交回后接 1362、kernel-tidy 在 1348 但 1348 记在 defects；且该线停着会让别的线派工被拒）。**纠书**：**C-1216-1348 从 defects 移入本线**（1279 是去重线的卡，1348 是 1279 五笔的回归修、原车道修）→ kernel-tidy 算本线 1 条；**lane-fmt 改绑 C-1216-1235**（本线，from `9a31304a87`/届时尖起 `lane/C-1216-1235-…`）→ 本线 2 条。**1363（one-builder S5）撤**：S5 并入 1235 同枝先做（1235 卡面已写前置 S5）；S5 第一笔按交回规矩交回，卡 1235 保持开；S5 落点后做 1235 那半。**1362 移交 lane-tools-cleanup**（留 defects；它原 idle 待命，按规则 31 常驻线不接缺陷）；lane-fmt 已做的复现线索一句留它。1339 在批十二；1360 关。

## 2026-12-31T21:11+08:00 关卡 C-1216-1339（ee1ceb1f9e）：随批十二落 T12（ee1ceb1f9e）；四修、addArm 半留待 1348

## 2026-12-31T21:28+08:00 1339 关早了：开卡 1367（void 臂取位置类型规则挪进检查器）；lane-fmt 1235 后或先接
- D-1231-184 三：1339 已落 T12，但 uilder_control.cpp:2134 仍自 joinTypes 合臂类型（检查器 ecordJoinType 已记一份），差「void 臂取所在位置类型」规则。**卡 C-1216-1367**（frontend-dedup）：规则挪进检查器、建图器只读记录、缺记录报内部错误。lane-fmt 接在 1235（S5）后或先于它，车道定。
- lane-kernel-tidy：1348/1355 退出批十三（1355 根因=1279 记进单元容器后热读回丢元素型；ETA 22:15/22:30/22:44）。

## 2027-01-01T19:05+08:00 潜伏新崩溃（prelude 内层实例不入表，`builder_env.cpp:531`）→ 开 C-1216-1398（本线，kernel-tidy 修）
- 现象/来源：1284B 的修（`camel_inline.fs_copies_order` 不再被 commit check 拒）与 1348 换底后两笔，都把该例推进 `opt::fuse` → `DefinitionStore::libraryFunction→encodeProgram→buildEnvTables` 时 `prelude::last_or<int>`（流重载）按名引用的数组重载实例键无表项（`instantiateGeneric` 的 `topLevelInstance = !checkOnly && atTopLevel()`：实例体内建的内层实例不入 `genericInstances_`）→ SIGABRT；432 上该例是 exit-1（PassEffectBeyondType）故未暴露。
- **C-1216-1398**（frontend-dedup）：内层实例入表（或按需库编译表项补齐，不新增第二套）；写 base 上先红的最小复现；1348/1284B 两枝 `fs_copies_order` 回 exit-1/绿；`-Changed` 无新崩溃；规则 29/30。**交 lane-kernel-tidy**（1348 之后/并行）；1284B 等它，暂不进批十五。
## 2027-01-01T21:35+08:00 1235 S5 余项交回（1dc3fb664a，批十六候选）；B16 归属：1348×批十五交互
- **1235-2**（lane-fmt）：`lane/C-1216-1235-2`@`1dc3fb664a`（底 `90329823b4`，1 笔 6 文件 +202/−88：`builder.h`/`program.cpp`/`effect_analysis.cpp`/`captures.cpp`/`builder_calls.cpp`/`builder_static_expand.cpp`）：`EffectAnalysis` 从 ProgramState 挪到 import-graph SCC 组（组首持有，发布表留共享，settle 只擦本组 bodies 再推本组不动点）；capture/value 站点按组持有（`GroupCaptures`），组构建后组内 `linkCaptureSites`、删开头全局调用、入口后再补一次，remap/prune 遍历各组。读数：`-Changed -ChangedBase 90329823b4 -Backends all` 6471=6454/5/12 NEW 0（5 红全老红）；点名 6 计划 302/302；merge-tree 对 `90329823b4` 与 `eeee44953c` 均 rc 0；AST/guards/traces 待补。**1235 卡不关**（推断移检查阶段、建图器补推断函数删除、`enterParameters`、两处 `recordedType` 尚余；净增行 +202 在 1405 ④⑥ 与后续收回）。**D-0101-22 后**：动 `effect_analysis` 的枝交回前加跑 B16 四计划——lane-fmt 在 1405 尖补跑覆盖 1235-2。
- **B16 归属**：base-only `23f053bd1e` 4 plan `-Tier all` = 228=214/2/12（仅 two_loops×2 旧红）→ 批十五不红；1348 枝（1279 五笔 replay+fix）同 4 plan = 190/26/12，两笔引入 24 红，根因 `typeEqualsIgnoringResources` 在新底（资源/with 子句进类型）放行过宽；待 kernel-tidy strict `equals` 试果；1348 不进批十六。
## 2027-01-01T21:55+08:00 1348 停枝（B）、1406 开卡、1398 派工、1284B 交回
- **1348 停枝交回**（D-0101-23 裁 B；lane-kernel-tidy）：`lane/C-1216-1348-unit-graphs`@`33ce1c46bb`（底 `23f053bd1e`，1279 五笔 replay+fix，含 `f7dd8fbc8b`）留证、树净、未推；strict 相等试果=新底失败子集 26 条 24 pass/2 fail（只 two_loops 旧红），但按 D-0101-23 不作修复交、已撤。**新事实**：新底 base-only B16 四计划 228=214/2/12（含五笔族/`refuses_nested_grad`/`lifted_member_call.nest_*` 全绿）→ **批十五的 1354 已覆盖这族行为**；B16 四计划 = `compositions`、`jvp_closure_call`、`lifted_member_call`、`autodiff_library_reverse`（`nested` 另计；21:40 给 1405 的名单误写 `nested`，已改口）。24 红首行归类：a) 二阶导塌 0（`grad_of_grad_quartic` 出 32/0 应含 48；nested_grad_*、lifted_member_call.nest_*、refuses_nested_grad 出 0）→ 类型判等把 with 形参/资源不同的候选 copy 当同型放行、选错实例；b) `hessian_of_a_quadratic`×4+lifted 1：`Runtime indirect call with-handoff mismatch: ... 'split_of_jvp_of___g_707____first_with_as_param_forward' node 8 hands off 0 declared with formals`；c) two_loops×2 = base 旧红。**1348 不关**：底绿是 revert 态、1279 去重收益未落；开 **C-1216-1406**（记录带选中的声明与实例标识；缺 `fullBindings`/`genericParameterOverrides`/`selectedTemplate+instanceKey`；建图按标识取、删 `builder_generics.cpp:4411` 类型判等；`instantiateGeneric` 用标识值；内部断言不符报内部错误不换候选），排 1398 之后（同碰 `builder_generics.cpp`）。旧底严格会误拒 3 合法记录（`cse`/`with_grad`，DBG run `20270101_184631_19028_bfzv`；新底资源子句进类型后严格反而对）。
- **1398 派 kernel-tidy**：`lane/C-1216-1398-inner-instances`（树 call-record，从 `578fa53750` 起）：先复现 `builder_env.cpp(531)` by-name reference `prelude::last_or<int>` 不在 `genericInstances_`（读 `prl-each` 上 1284B 尖 `e79cef8aaf`），修=内层实例入表；两枝 `fs_copies_order` 回 exit-1/绿。
- **1284B 交回**（lane-rule-engine-b）：`lane/C-1216-1284-value-clause`@`e79cef8aaf`（底 `90329823b4`，3 笔：`52341e7375` uses F/派生型/Pullback pure、`80dea9a613` 位置左值不弱化、`e79cef8aaf` AST hash；换底干净、range-diff 2/3 `=`，1 仅 `resource_types.h` 上下文差）；`-Changed -ChangedBase 90329823b4` 9579=9518/15/26/20 known/1 signal，**NEW 0**；D-151 ① 896=872/4/20（两红 old）；AST exit 0；gate-static 12/13（唯一红 doc-snippets PENDING_ALL 115>114=底欠账）；fs 仍 SIGABRT 被 1398 挡 → **不进批十六，等 1398 落点后换底重取 fs**。R29：`tangent_of_a_pack_keeps_every_parameter`、`function_pack_params` 两期望加 `pure` + 两 plan desc（Pullback/Vjp 回传加 pure）；规则 30：`unifyTypeVarsImpl`+两包装一处。
## 2027-01-01T21:02+08:00 关卡 C-1216-1235（650fb5acd4）：S5 部分（one-builder-s5，1d046df6f1）随批十五落 d28685f7c4；S5 余项 1235-2（1dc3fb664a：EffectAnalysis 从 ProgramState 挪 import-graph SCC 组、captures 不动点）随 1405 落 650fb5acd4（批十八）；卡关。

## 2027-01-01T21:45+08:00 D-0101-42 开 1432（命中无摘要判断收一处 + 计数；排 1409 后）
- **1432**（frontend-dedup）：见 architecture 同日条；1409 后 nvm-residual 接。
## 2027-01-01T22:05+08:00 D-0101-63：1406 给空席 nvm-residual；1398 boxOf 按竞争查；1385 补快层最小例
- **1406**（D-0101-63）：不退回排队；空席 lane-nvm-residual 立刻接（绑定 1406，枝 `lane/C-1216-1406-identity-records`@`9163883ce3`，树 `tools-buildcheck`；前手 kernel-tidy 4 笔：`a247a38a91`+replay `7fcee5da80`+fix `0880be3f07`+`9163883ce3`，笔记 `D:\Temp\c1406-notes.md`：B16 230=194/24/12、24 红全 nested-grad 族；checker 的 fullBindings/instanceType 无 pure vs builder callBindings 有 pure → 同 key 文本选错；1348 fix 曾剥 signature 资源子句）；1409 暂后置。
- **1398**：kernel-tidy 留任；boxOf **按竞争查**（不记"负载偶发"）：prl `write_through_parameter` 优化后两调用间是否仍有先后边、状态单元是否两 worker 共用/写后读；若边丢，与 1385 同族，报决策者；`-Changed` 复跑 NEW 0、单例 5 次绿，仍按批二十一候选备着。
- **1385**：补快层最小例（带效应循环、结果没人读、后句打印；四后端）+ 查同一处"没人读的 GATE 直溶"是否还让别的两句失序；432 里已有、不挡 434，赶得上就带。
- **1299**：交回已记录（见 language 同日条）；批二十一候选。
## 2027-01-01T22:08+08:00 1398 交回（批二十一候选）；kernel-tidy 转 boxOf 竞争查
- 枝 `lane/C-1216-1398-inner-instances`@`84e226e351`（底 `44e21ae375`，单笔 "Name a loaded instance under the unit of the program that asked for it"，仅 `src/compile/src/gir/program.cpp` `fillUnitManifest` +14/−2；树净未推）。
- `-Changed -ChangedBase 44e21ae375 -Tier fast -Backends all -Jobs 8` run `20270101_214904_2644_27e8`：**6484 = 6466/3/15，NEW 0**（3 红=已知：transpose_loop_condition_reads_state、fs_copies_order exit1、gpu_scope.placement_without_a_device）；前一次 NEW 1（`callback.write_through_parameter_opt.prl` SIGABRT）按决策者裁继续查竞争。
- 1284B 点名：红 run `20270101_215546_19036_ife6`@`6d8c7290a0`（44e21+1284B 尖 e79cef8aaf 合并）=13=12/1（`fs_copies_order` SIGABRT）；再并入 1398 的 `35c544c1ee`=13/13 绿。`camel_inline_order_edge` 我尖 12/1 与裸底同（旧红 fs_copies_order）。guards 0、traces 0、doc-links 54/0、merge-tree rc0（树 `bbe9b64d15`）、porcelain 空。
- R29 无改期望；R30："loaded 实例行归谁"收一处 `requestedByUnit`（`record.owner==&unit || (loadedInstance && moduleKey ∈ requesters)`，program.cpp:3146-3156），`row.ownerModule` 三元改 `record.owner==&unit`，旧"只认 owner 单元"路径已无。
- 1406 已交接 nvm-residual（5 笔、卡面现状、24 红定位与修复方向、1348 枝/sha/重放注意）。kernel-tidy 下一步按 ①②③ 查 boxOf 竞争（→ defects 同日条）。
## 2027-01-02T04:00+08:00 D-0102-2：开 1463（重载决议与 when 只留检查器）；1462 起（nvm-residual）；1364 断点
- **D-0102-2 开卡 `C-1216-1463`**（frontend-dedup，P155 并入）：重载决议与 when 求值只留检查器一处。做法：先列今天仍落到建图器自选的调用（编译器自造调用、库单位原生组、类型变量上的条件）逐类计数；逐类在检查器补记录、补一类删建图器一支；最后缺记录报内部错；when 求值只留检查阶段一处、结果进记录；Range 进数组位置的两份 `rangeEntersArray` 合一。现状：`overload_resolver.cpp` 选一次；记录未决/无匹配/缺失时 `builder_call.cpp:2280`、`builder_operators.cpp:1305` 又按另一套优先规则自选；`type_checker.cpp:2355` 明写"运算符的选择是建图器的"还重跑；when 在 `condition_oracle.cpp` 与 `builder_when.cpp` 各一求值器，逻辑运算符一边按身份一边按名字认；估可删约 1300 行。-Changed NEW 0；点名四后端。**按线序排**：fmt 1367 → 1432/1348；nvm-residual 1462 → 1463（不打断在做活，有车道空出来再接）。
- **1462 起**（nvm-residual；枝 `lane/C-1216-1462-instantiate-fallbacks` 自 `e574eabd54`；绑定 dev/C-1216-1462）；**1364 暂停**：断点 = 旧枝 `lane/C-1216-1364-cache-record-decoded` WIP `197b167aad`（只改 `test/tools/module-cache-declared-facts.test.mjs`，无 C++）；红读数 run `20270102_002759_40132_yc0f`（release，plan `feat.modules.module_cache_interface_rows` 据实 facts.declared）：16 checks/4 failed，旧 12 绿；四例 warm 均 facts 拒后 body 命中、无 badrecord 行、记录不回写：enum 变体形状（"a field type of a variant of the enum type 'Shape' does not read back"）、聚合常量（"the constant of the value 'origin' is not of the type the row states"）、标签事实（"row 7 'rule' kind tag states a condition"）、operator 默认值（"the defaults of the operator '__eq__' do not read back"）；另修 `replaceRowField` 潜在 bug（旧法写重字段名，坏记录实为行文本不可解析）后 12 旧检仍绿；修后 1364 再做（四例红后重构），1409 等 1364。
## 2027-01-02T04:55+08:00 1462 甲项计数交回（nvm-residual，只读；枝 `73daa6d9e3`）；nvm-residual 待回 1364
- **读数**：`gir.generic.recorded_key_mismatch total=159 runs=25 read=25`（25 例每例都中，3–9 次/例；18 compositions + 3 jvp_call + 3 nested + library_grad_after_inline；`--no-cache --time-phases` nvm；5 例 exit=1 是计划内 known_fail 4 + 负例 `hessian_with_an_int_with`；编译期 25/25 读到）；run `20270102_004733_12764_6ct7` exit 0 reds 0；前基 `871cf596b3` 上也是 159（run `20270102_004359_47412_9x2g`）；逐例清单在 `D:\Temp\c1462\handback-jia.md`。
- **位置/成因**：丢副本只有 `src/compile/src/gir/builder_generics.cpp#Builder::instantiateGeneric` 的 `bodyKey != recordedInstance->key` 支（5873 计数、5874 `recordedCopy = nullptr`）；键差来自 `instantiateForCallBinding`→`addOpenResourceBinding`（4351–4383）把实参资源子句作 `$resources:<arg>` 加进 `bindings` 并被 `instanceKeyOf` 计入，而检查器侧无 `kClauseBindingPrefix`（全 src 只在本文件）→ 正是 1431 事实层要补的段（甲在 1431 后归零）。逐模板/逐调用点归属未量（需 kernel-tidy 实现时加 INFO）。
- **丢副本后果**：该实例不复用检查器按旧（开口）键查好的副本，改建图器用记录 bindings 推新键重新取副本并建图（取不到退从 `tmpl::func` 建体）；记录里旧键 `checkedBody`/`instanceKey` 快照不再用、仍在记录里供别处读 → 图与诊断对而记录仍是开口那份。
- **交付**：枝 `lane/C-1216-1462-instantiate-fallbacks` @ `73daa6d9e3`（base `bb5e097cf8`；diff 仅 `builder_generics.cpp +5/-0`；树净）；探针 plan/脚本未提交已删；R29 无改动；guards 0。**留给 kernel-tidy**：乙计数/删除、甲归零与进位（1431 后）、两路删除、1406 净增 391 减回、-Changed/四后端。**nvm-residual 待 kernel-tidy 绑上 1462 后回 1364**（枝 `99dda312fe` 保留，回后先换底再实现）。
## 2027-01-02T02:40+08:00 开卡 C-1216-1473：1441 前置因（1301 的 6e3d9f4c0f 丢效应实参后缀）
- 1441 锁定见 architecture history 02:40：前置因 `6e3d9f4c0f`（1301 线）→ `warm_steps` 实例名丢 `<pure>`/`uses var fs` 效应实参 → 查不到被调者摘要降级 anyValue/class-any → 1354 的 `5891201762` 按其声明模式等前驱写 → 15 违规。
- **C-1216-1473**：按 D-0102-15 四修 ① 实例名带效应实参 ② 名字只由检查器记录身份产出、建图器不拼 ③ 缺摘要当场内部错。归 fmt（1367 后接）。1441 留 architecture 归 5891201762 一侧（graph-fuse）。
## 2027-01-02T03:56+08:00 关卡 C-1216-1348（59aeac10fb）：现尖验读无新提交交回：1279 五笔+fix 已随 1406 落（e29b25c61a/b80a90f19e 为 c62679b5f1 第二父链上、is-ancestor rc=0）；B16 四计划+nested 336=304/0/32 known、nested slow 16 例 50 条全过、D-151① fast 929=909/0/20；`benchmark_gradients_vs_torch` 为 1441/1385 旧慢红；AST 6850/0、guards 0、R29/30 空。

## 2027-01-02T03:56+08:00 关卡 C-1216-1406（59aeac10fb）：落于 c62679b5f1（批?）；其 done 所挂"1348 重放后 B16 四计划四后端绿"已由 1348 现尖验读确认（B16 0 fail、two_loops 四后端 PASS、nested slow 全过）→ 关。

## 2027-01-02T04:12+08:00 D-0102-38：exec-unify 改接 1463（前端线第二席）、1475 转 pack-params；850A 拆法批准 + 未选臂打印例；1439 第二段照交
- **D-0102-38（frontend-dedup）**：前端线只一条三小时 → **exec-unify 不接 1475，直接接 C-1216-1463 留前端线**（第二席，自绑 dev/1463、树 wait-fallback、枝 `lane/C-1216-1463-…`）；**1475 只读排查交 pack-params**（1466 已交回排队后先做 1475 只读、再 1452、再 1392）。
- **850A**：诊断与拆法同意——先交"生成器与静态核对"一笔（从 e943^ 另切一枝，旧执行不变、全图静态 0 错、-Changed NEW 0），行走器 (A)(B) 随第二笔；**第二笔补一个不看计数的例：未选中的臂带一次打印，四后端都不许打出来**；JOIN 那处 437 已有已认；macro 崩溃必修、failed_depth 单列 R29。
- **1439 第二段**：并后净 −61 符合要求，**照交、不用再等 DM 看三样**；p6 等 run155 绿 → 落 seg2 一笔 → 终尖 -Changed → 交回（批二十八）。
- **p6 三问回执已转 DM**（净 −61、helpers 5 个 168 行、rewriteLoop −129 / rewriteLoopPlaces −94 / loopToEachOf −7、缺动作=元数据接续、缺共用函数=loopSpaceOf/copyRound/coneOrdered/eraseWhenUnread/入口样板、两处重复已并、换旧循环保留各自 1 处、行为不变处已写明）。
- **exec-unify 1348 交回已收**：B16+nested 336=304/0/32、two_loops 四后端 PASS、nested slow 50 条全过、D-151① 929=909/0/20、`benchmark_gradients_vs_torch`=1441/1385 旧慢红；1348/1406 已关。
- **1466 交回合格**（`d9787d5c36`，换底 59ae，-Changed NEW 0、14 红全 known、atomic 45/0、onnx 72/0、model_run_mlp/ast_record_changed PASS）→ 批二十七。
## 2027-01-02T06:05+08:00 1463 清单（三类+挡点，先删 rangeEntersArray）；1452 先红 20/20；1475 H3 程序形状；1473 根因=BodyReader 只读 selected.signature；docs 批 d0f60279cf 已落
- **docs 批落 `d0f60279cf`**（p1 d52ba2118c + p2 7191def9dc；含 diagnostics-catalog `exampleFor` 补 `cores` 一行 + 记录笔；moved 检查过）。
- **1439/1459/1473/1463 等读数见各节**。
- **1463（exec-unify）只读清单**（尖 d52ba）——建图器自选与 when 求值仍在，card 主体未动：
  1) `builder_call.cpp:2279–2408`（~130 行）运算符/组回退（记录空/Undecided/NoMatch 时在 set.ops 上 resolve+ruleVerdictForCall 再试模板）：触发=编译器自造调用（`compoundAssignmentByRebinding` 的 plain 运算符无记录；`recordMadeCallOperator` 6 处只对单规则组写 Selected，多规则组进 `madeCallsWithoutRecord_`；maker `__rule*` 组无记录）、库单位原生组（检查器候选源不含 builder 导入的模块运算符组）、类型变量上的条件（检查器答 Unknown→Undecided/NoMatch，builder 在具体型重读）；2) `builder_operators.cpp:1163–1222`（~60 行）`overloadValueFor` 试选；3) `builder_operators.cpp:1305–1405`（~100 行）`resolveUnrecordedGroupedCall`（+`callRuleWithEntering`、`recordMadeCallOperator`；调用点 builder_call.cpp:3588/3617、builder_enum.cpp:239）；4) when 求值 `evaluateWhenCondition`（builder_when.cpp:1791 行）16 处 + `ruleVerdictForCall` 4 处 vs 检查器 `condition_oracle.cpp` 295 行；`type_checker.cpp:2348–2361` 仍以"运算符选择是建图器的"用 literal oracle 重跑。**挡点**：1462 未落（`instantiateGeneric` 记录键不符丢副本自算）、1438② 未落且同改 builder、检查器缺三类记录源/节点 ((a)(b)(c))。→ **大支约 2180 行在 1462/1438② 落点前不能安全删**；本次只删可独立合一的 `rangeEntersArray`：`51e3436d37`（3 文件 +43/−50，src 净 −7；typecheck::rangeEntersArray 一份、builder 保留短路后调它）；merge-tree rc=0；读点在跑（6690 例，前次 NEW 0，两红为 437 旧红）。
- **1449? 略**。**1452 先红（pack-params，基 d0f60279cf）**：T2' `675601fbd7`（只留案例）`-Plan edit_view_semantics -Entry '5×4=20 名' -Backends all` → 20/20 fail 全 `PassInternalError`（`replaceAllValueUses`×4、`eraseNode`×4、`setOrderInputs`×4、`setNodeRegion`×4、`setNormInputs`×4）；绿跑在 `e9e9b5def8`。
- **1475 H3（pack-params 只读推断）**：`thermal_step` 有 `#on(tiles::gpu(0))`、`thermal_run` 是 host 函数、循环在 host → tiles::compile 只认领 thermal_step 作用域图，9 个 upload 落在 thermal_step 图根（每次调用边界），1150 的 `while(region.kind==LoopBody)` 提升看不到 → 每轮 9 个输入 260 B；d2h 恒 84（状态在设备）。即新标签语义下**程序形状问题**（12-16 `c81e726adbd` #on 检查式作用域后，host 循环调 #on 函数每轮边界搬运是设计行为；1140 只修语法）。方向=改 benchmark 程序形状（循环放进 `#on(tiles::gpu(0))`；参考 tiles 12-25 `74120b7d8e5` terminal-read loop 形状），不改 `region_outline`、不改 check 期望；先只读探针实证。
- **1473 根因（lane-fmt）**：BodyReader 只读 `record->selected.signature` → 经函数值调用（`forward<m>(x)`、`with_grad(loss)<m>(x)`）与无选中签名的 native-generic 调用停走 → `loss`/`train_step` 开口。候选：(a) BodyReader 用记录 graphSignature、再被调方记录函数类型、clause 开时读其体；(b) 检查器在 `ResolutionRecord::bindings` 记 `$resources:<param>`（资源泛型直接调用）；(c) 建图器从记录 seeding、不再自己加效应实参、读开口无记录效应报内部错（记录值不符也报）。等构建槽出读数，仍无提交。
## 2027-01-02T08:05+08:00 1463 第一段读数（af4f013a79，点名 14 计划 301/301）；两路由清单，(b1) 口径确认；先 (b1) 再 (a1)
- 枝 `lane/C-1216-1463-overload-when`@`af4f013a79` 底 dec1a（merge-base=dec1a、父=dec1a）；点名 14 份 fast 四后端 **301/301**（run `20270102_045509_28468_d3zp`）、ast 6865/0（run `20270102_045837_43720_2mz4`）、guards 0 above、traces 0、merge-tree rc0、src 3 文件 +43/−50 净 −7、R29 0。`-Changed` 整层不跑（D-0102-47），原在飞 37756 已 Cancel 无读数。**R30**：range-into-array 入口一处——`typecheck::rangeEntersArray`（overload_resolver.cpp/.h），建图器 `Builder::rangeEntersArray` 调它、匿名命名空间副本已删。
- **两路由（尚未提交代码）**：(a1) 复合赋值 plain 运算符：记录源已在（`type_checker.cpp#walkCompoundWrite` 在复合 ASSIGN 节点按 plain 组 resolveSite+recordResolution），建图器 `builder_operator_writes.cpp#pathAssignmentOf`（~342 新 LINK）与 `#compoundAssignmentByRebinding`（~103–120 新 LINK，由 builder_call.cpp#visitLinkNode ~3450 调）新节点无记录 → 落 visitLinkNode ~2279 回退；切法=把 ASSIGN 记录 resolution+selected 搬到重建 LINK（仅当记录组=plain 组；非可写目标记录是复合组保持原路）。(a2) `recordMadeCallOperator` 6 处（annotated-block tag、to_range、fail、enum tag、SetIndex、SetField）：单规则已写 Selected，多规则进 `madeCallsWithoutRecord_`；删目标=recordMadeCallOperator+madeCallsWithoutRecord_+typedRecordOf 守卫；记录源：fail/range/tag 有 AST 可搬记录，SetIndex/SetField 需检查器在写站点解内部组。(a3) maker 组（`__rule*`/`__fact`）：检查器对两侧函数无类型→NoMatch 未答；记录源要先让检查器读两侧，最大。(b1) 库单位原生组（`graph::name`/`graph::exit` 等无体组规则，NoMatch 且 candidateCount=0）：记录源=`gir/overload_candidates.cpp#OverloadCandidates::operatorCandidates`（经 declaration_candidates.cpp 到 collectCandidatesFromSource 运营商分支）补组内原生规则（`operatorOverloadsOf(group).ops` 的 `resolvers()`，照 `operatorRef` 的 `appendRuleGroup`）；删目标=`builder_call.cpp#visitLinkNode` ~3579–3582 `noMatchUnanswered` 的 `candidateCount==0` 支（及 ~3617 `resolveUnrecordedGroupedCall`）。(b2) 导入的泛型运算符（引用参数/类型变量上的 when）：检查器 NoMatch、建图器 2279 用 callRuleWithEntering/ruleVerdictForCall 重读；与 (c)/1462 相邻。
- **口径（我确认）**：(b1)=把组内原生规则并入检查器候选集（卡面"库单位原生组"）；1438② 不在 `gir/overload_candidates.cpp`（在 builder 内联/效应链）→ 先 (b1) 再 (a1)，撞文件时报我改序。1463 暂不进批二十八，交回后批二十九。
## 2027-01-02T05:50+08:00 1463 (b1) 读数：库单位原生组已在候选集、无可补；删 `candidateCount==0` 支唯一消费者是 (c) 类型变量 when（等 1462）；先 (a1)
- exec-unify：(b1) 试验枝 `58e4cf6c76`（仅删 `builder_call.cpp` `noMatchUnanswered` 的 `candidateCount==0` 支；底 dec1a；24 计划=14 点名+operators/with_overloads/graph/graph_values/graph_entry_graph/graph_facts/graph_read_facts/graph_describe/operator_group_name/operator_semantics，fast 四后端）：438 测 437 过 1 红 `modules.graph_read_facts.pure_function_reads_graph`。探针（同树 stderr 计数）：红处 `size(f)`（`import {graph,size}`）site kind=Call、operatorSite=1；候选 6 条 = 2 声明 + 2 条 `graph:size` OperatorRule（sig=1，layer 2）+ 2 声明 → **库单位 `graph` 的原生组规则已在检查器候选集**（nameCandidates + importedOperatorOverloads 两层都带；`operatorOverloadsOf(group).ops` 口径补不出新东西、无缺候选源的红处）；落选是 fit：`when is_function::<F>()` 在类型变量 F 上读不了 → NoMatch、candidateCount=0，建图器回退选它；删支后足迹名 `count<(x: int) => int pure>` 变 `count<pure>`（`read ambient graph::graph` 仍在）。**裁**：58e4 与探针提交拿掉、回 `af4f`；**不保留红支**；`candidateCount==0` 支先留着不删（唯一消费者= (c) 类型变量 when，等 1462 按具体绑定重判后删），1463 交回单列余项（`builder_call.cpp` 3579–3582、3617 + 原因）；按 (a1) 复合赋值 plain 运算符做（记录从 ASSIGN 搬重建 LINK），逐类读数，(a2) recordMadeCallOperator 6 处、(a3) maker group 接着做，绿了交回；缺记录报内部错那步同样等 (c)/1462。
## 2027-01-02T06:40+08:00 1463 (a1) 交回候选；1462 续接；1424/vmap 边界
- **1463 (a1)**（`8b4cf8b7a0`，af4f 之上 2 文件 +78/−1）：复合赋值 plain 运算符——检查器在 ASSIGN 记 Selected、`compoundAssignmentByRebinding`/`pathAssignmentOf` 挂到重建 LINK、`visitLinkNode` 按记录选；删 recorded 路由上的 `plainOperatorAvailableFor` 询问（留给无记录路由）。24 点名 fast 四后端 438/437/1（唯一红=型变量 when 已知红）、NEW 0、树净；`-NoBuild` 11 个复合赋值点名在补跑。**裁**：只交 (a1)；(a2)/(a3)/缺记录内部错/`candidateCount==0` 支等 (c)/1462；1463 卡开着。交回后接 **1462**（instantiateGeneric 两条自算路归零→删建图器代换/比较+typedInstanceFunction 旧路；甲等 1431 落点先计数、乙先做；1462 是 (c) 前置）。
- **1439-2 reinterp_walk/branch_walk** 暂不碰 `vmap.cpp`（1424 车主/状态待报/协调），先 split/Half+tail_loop；**1463 (a1) 候选**批二十九/三十。
## 2027-01-02T06:45+08:00 D-0102-56：1479 收口、新开 1488（检查器记声明身份→建图器删 ruleCapturesOf 384 行）；1409 换底到 1431 终尖
- **D-0102-56（language）**：1479 调查清楚，裁=**补检查器记录，另开卡，1479 收口**。理由：检查器在规则声明处已为查捕获把条件体走过一遍（`walkRuleSideCaptures`），名字当场解析对、只留在私有层丢掉，建图器才要再走 384 行 = 两处各解析一遍。做法：① 检查器那一趟把每个名字的声明身份（顶层值/函数组/泛型模板组/导入实体）记到规则记录，**只记声明身份不记类型**；② 泛型模板在自己声明处记自己直接读到的，各记各的，传递闭包由消费方沿记录合，不在检查器为每条规则重走被调模板；③ 建图器从记录取集合，`ruleCapturesOf` 整个删掉，顺手做的"确保函数已建/建顶层值"挪到真正用值处并写明次序为何不变；④ 记录缺=内部错，不许退回旧走查。判据：1459 用例与 rules 各计划四后端期望不变；冷暖缓存一致（记录随模块进缓存，升格式与 1409 同一次）；src 净减；带泛型规则模块编译耗时前后对比。排位：frontend-dedup 线，1463 之后（同几个文件）；不挡批二十九和晋级。
- **新卡 C-1216-1488**（frontend-dedup；已 add；frontend-dedup next 加"1488（1479 后：检查器记声明、建图器删走查 384 行；1463 后）"）；**C-1216-1479 已收口**（close with 9ff5c6b128）。
- **1409（nvm-residual）状态**：枝换底到 1431 终尖 `503ec1c2b5` → 尖 **`916beaae18`**，树净；原 4 笔 + 新 2 笔：① `7f009ddcee` 记录加排布答案字段（container 7→8、record 3→4；写入=`facts::calleeArrangeable`（=冷 walk `calleeTerms`）原样、读回原样；指印/声明比对/编解码自检/工具测试随改；旧读法不留、旧记录即 miss）；② `916beaae18` 接线（`openDraftFacts` 绑 `GraphAccess::recordedFacts`→`recordedGraphFactsOf`；`callIsChainStatement`/`calleeIsFreelyArranged` 传 `RecordedFreeOf`；占位体只在记录答得上时交链位读者；`GraphRecordFacts` 去 footprint 副本，d10a 读侧用记录 `arrangeable` 原样）。换底冲突一处 `module-cache-result-alias.test.mjs` 与 1476 新 `cache.badrecord` 口径合流。换底前（基 35e8d1f25c）`tools.unitcache`+`module_cache_record_canonicality` exit 0、reds 0（run `20270102_061958_7616_1kbz`）；终尖 30 份点名计划（module_cache_* 全+module_key+instance_arg_order+tools.unitcache）等主机槽。**1409 与 1431+1487 的落点关系**：1409 枝含 1431 8 笔+wiring；待 1431+1487 落点后换底，与 wiring 同批或随后。
## 2027-01-02T06:50+08:00 1409 记录形状页（给 1488 对接）；1409 在 916beaae18 等 1431+1487 落点
- **1409 记录形状一页**：`D:\Temp\lane-nvm-residual\record-v4-shape.md`（已转 lane-fmt/1488）。要点：容器 `kFormatVersion=8`（`unit_cache.h:76`）、记录 `kRecordVersion=4`（`:91`）、接口 `kInterfaceVersion=4`（`unit_interface.h:63`）、body `kBodyVersion=16`（`unit_body.h:124`）；容器文本头 `CAMELCMC 8` + 记录（`CAMELCMR`+u32 4+…）+ 单位；旧容器 v7=`BadVersion` 未命中、旧记录 v3 及更早=`parseUnitRecord` 拒→`Unreadable` 未命中（非 `cache.badrecord`），从源重编、无旧读法。记录 effect 行次序：`localId(u32), exitTypeChanged(u8), signature, exitType, resources, freelyArranged(u8), arrangeable(u8 五位新), effects(四字符), footprint, reachesAtomic(u8)`（写 `unit_cache.cpp:1586-1597`、读 `:1690-1700`、编解码 `:415/:435`）；规则行=module/name/head/operatorHead/arity/operatorUris；顶层字段/规则段/标签段在页内列全。**1488 对接**：同次升都落 v4 前 → 捕获"名→声明身份"并入 v4（规则行追加或末尾新增一段，整版无旧读法、写读对称，记录留 4、容器留 8，共用版本说明）；若 1409 先落 → 1488 升 4→5（容器形状不变则 8 不动，头部也变则 8→9），旧 v4 同 miss 路径；若改接口字节/`declaredInterface`/body 则 interface/body 版本由 lane-fmt 定；碰 `src/kernel/facts` 才撞 1431，先和 nvm-residual 对。
- **1409 状态**：`916beaae18` 在 `503ec1c2b5` 上等槽、不换底；1431+1487 落/变尖后再按需换底重取点名。`-Changed` 实据已取（不跑；`--changed --list` 在 916beaae18 基 7437 选 43 文件/58 计划=整层含 1431 未落部分）故只跑点名。
## 2027-01-02T07:10+08:00 1473 lane-fmt 正式状态（D-0102-57 ① 补）
- **1473（lane-fmt）**：枝 `lane/C-1216-1473-effect-arg-names`@`2effb42f3c`，未提交（5 源码/计划 + 新用例 + 临时探针待删）；计划慢入口全绿+AST 后提交、换届时尖。**GRU**：`probe1473_gru` run `20270102_065729_39096_r05x` 的 `[fail]` 是故意取输出失败（脚本 `PROBE rc=0 … PROBE_DONE`）；实质=GRU 的 `run_training/stateless_training/warm_steps/timed_steps` 名称全无效应参数（GRU 的 `run` 递归使回调效应读不完整→全 open），**这是慢入口 GRU 15 边违例的来源**；已加"递归调用不追加效应、按函数体最小不动点"修复（保留嵌套资源模板取外层记录修），重建重跑慢入口（run 3）。**LeNet**：最近实质读数 `20270102_061558_43328_fxag`（06:19）：`PROBE rc=0`，`run_training<pure, uses var fs>`、`stateless_training<pure>`、`warm_steps<pure>`、`run_benchmark<pure>`，`warm_steps` 同步边只数据前驱；`[fail]` 同为故意取输出标记，程序无红；之后无新趟，等 run3 后复跑。**慢入口三趟**：run1 `063145_30672_2y23` 嵌套资源模板缺效应（mlp，已修）；run2 `063951_45672_0ibr` GRU 15 边（在修）；run3 进行中；三计划 `062751_15036_0e77` 128/128 绿；新例 8/8 绿（`062510_15516_y168`）。**同一处超一轮**（第 1 轮嵌套缺失、第 2 轮 GRU 递归/开放效应）；最新红判词：`error[RuntimeDiag::PassInternalError]: Pass 'std::opt' failed with an internal error: Runtime graph 'main' breaks its edge invariants (15 violation(s)): graph 'main': sync edge 341 -> 359 is the second predecessor of one statement`（GRU，camel_opt_nvm）。距 handback：run3 全 9 模型绿 → 复跑 GRU/LeNet 探针名 → AST（`-UpdateAstHashes -AstOnly`）→ 提交 → 换尖 → 复跑慢入口+三计划+8/8 → guards/traces/tree/merge-tree；ETA 看 build/test 槽（host load 高）。已转决策者。
## 2027-01-02T08:06+08:00 关卡 C-1216-1398（0fc8e8201a）：内层实例入表：program.cpp fillUnitManifest +14/−2；批二十一落 0fc8e8201a（合并 75ce6a332d，第二父 55093decbb0）；1284B/1348 两枝 fs_copies_order 修复；三条 repro 枝已打 wip 标签后删。

## 2027-01-02T08:15+08:00 关卡 C-1216-1473（0857ccb67f）：批三十落 0857ccb67f（合并 0857 第二父 85eeeafa326）；条件递归不动点删、名带效应实参由检查器记录产出；三计划 128/128、inline 68/68 含新例 8/8；AST 新例 +1；guards 0/traces 0；R29 仅新增（新用例+plan 两条+AST 行）

## 2027-01-02T08:24+08:00 1473（85eeeafa32）带出内部错族 29 例 → 卡 1491 急修；1441 第一次交付（D-0102-65）
- **回归（批三十 1473）**：`builder_generics` 内部错 `record of the call to '…' gives no effect for parameter '…'` → 2a8d 上绿、0857/a564 上红 29 例：`modules.autodiff` 19、`transforms.jvp_closure_call` 4、`transforms.loop_gradient` 4、`compile.module_cache_readback` 2、`transforms.jvp_wrapped_closure_unruled_callee` 1（期望正常 `(math)` 无规则拒单）。两来源：① 函数值实参效应未知/无规则；② 签名没写"结果用函数参数的资源"（`grad::<F>`/`with_grad::<F>` + `Gradient<F>` 等四别名）。**卡 C-1216-1491** 已扩 29 例（do 187 字），lane-fmt 急件先修（先于 1441 第①步）；不退回 1473（LeNet 靠它）；已报决策者急裁（记号、内部错是否放宽）。**卡表行** `2027-01-02-promotion-reds-cards.tsv`（`transforms / transforms.jvp_wrapped_closure_unruled_callee.nvm / C-1216-1491`）在 `7930c2e989`；**439 暂缓**等 1491 修复落点。
- **1441 第一次交付（D-0102-65）**：最小例 `test/cases/modules/resources/recurse_callback_effect.cml` + `resources.plan.toml` 条目 `recurse_callback_effect` 断言 `label="apply<uses var console>"`（基 `85eeeafa32` 上裸 `apply`）；停点 `body_reader.h` `readCall` 的 `signature==nullptr`（85eee `:418`，实验枝 `:460`）；只补读 callee 体不够——GRU 四名仍裸、`step` 值类型 `uses [any unknown, var any unknown]`，剩在 `with_grad(loss)<m>`。要补签名：`autodiff/signatures/autodiff.cml` `grad::<F>` 53/61/71、`with_grad::<F>` 77/84/91；`types.cml` `Gradient<F>` 258、`ValueAndGradient<F>` 267、`ValueAndGradientAndAux<F>` 273、`GradientAndAux<F>` 283。记号之问：结果函数类型写 `uses f` 还是别的；默认"构造纯、结果携带 f 效应"。行数估计：第①步 +180～260、例/计划 +34、第②步 +20～40、删 −120～180。已转决策者；lane-fmt 先 1491 再 1441 第①步。
## 2027-01-02T08:40+08:00 1473 退回重交（D-0102-68）；卡 1491=重交枝；1473 卡号不可复用
- **D-0102-68**：1473 现在就退回（seat-2 `revert -m 1 0857ccb67f`，单独先合先编译）；LeNet 一族回已知红。**1473 卡号已关，工具规矩 closed id 不可复用**（`lines.js`: no open card may use again）；**重交挂 C-1216-1491**（卡面已改：检查器补全调用记录、`types.cml` 补 `uses F`、建图器内部错保留；随 1473 重交枝「先撤退回」）。分支拟 `lane/C-1216-1491-effect-record`；**重交读数**必含 29 例 + LeNet 一族 + modules.autodiff、transforms.*、compile.module_cache_readback、compile.effects_syntax、opt.stream_fuse、compile.atomic、modules.tiles（kernel-tidy 又量 74 例同错：effects_syntax 54、stream_fuse 18、atomic 1、tiles 1），四后端，全绿才合。
- **修法（决策者答②）**：建图器"记录缺效应=内部错"保留不放宽；检查器每次都记全：无 `uses`/`pure` 的原生算子按参考第 192 行前后记 `uses [*, var *]`；宿主传入未声明回调填"全局"；明确值不是"未知"；`math` floor 是普通 Camel 函数（效应空）；`wrap(floor)` 记下后照常走"(math) 没有求导规则"。`types.cml` 补 `uses F` 照 D-0102-66；编译器先查认不认类型声明 `uses F`，不认先单独做。
- **点名规则**：改 typecheck 的枝，点名固定加 modules.autodiff、transforms.*、compile.module_cache_readback 三组。
## 2027-01-02T09:07+08:00 关卡 C-1216-1463（1e394ffd39）：批三十落 4 笔（合并 1e394ffd39，批三十 0857ccb67f 之内）：range 进数组合并、复合写记录化；余项另开 C-1216-1492（after 1462）。

## 2027-01-02T11:22+08:00 1491 改法（D-0102-97 四）
- 不逐处补开放位置：函数值效应写在类型上；凡类型含函数类型的位置由同一个"取类型里效应"的递归读出；records 覆盖类型里效应、缺记录报内部错不退回旧走法。最小集读数在倒 1485 落点 `ca6829b5db` 上取；随 1473 重交枝。1502 前置仍等 1441①+1491。


## 2027-01-02T13:52+08:00 D-0102-128：1491 归堆/拆笔/点名漏项要写清；整层选法不再重跑
- **1491 裁同意 + 三点**：(a) **先归堆再动手**：109 缺记录按「哪种调用、检查器哪个出口没记」、64 效应不符按「记录少了什么、建图多算了什么」；**归完先发一段（几堆、每堆一最小程序），不等修完**；(b) **超三堆拆两笔**：**LeNet 修法先落**（单独不带新红）、**"缺记录即内部错误"收紧留枝上**等各堆修完再合（收紧不撤、不改回静默回退）；(c) **写明"一个红→178 红"因前面只跑点名**：点名漏了哪类计划，以后碰这处记录的枝照补。
- **整层重跑**：1517 新尖、1491 换底后 `-Changed` 会选几乎整个快层；**这种选法按整层看待、不再各跑一遍**。**1517 新尖只跑 14 份点名**交回、整层由晋级覆盖（已起跑的让它跑完）；**1491 跑这次红过的全部计划 + 原点名**。
- **事实**：1491 尖 `6820e6ab37`（底 `b013db602a`）全快层 `-Changed` 192 红/178 NEW；173 条 builder 内部错（109 缺记录 + 64 记录效应不符），族含 `linear.closures_and_state`、`compile.decorators`、`opt.analysis`、`effects.open_resource_members`、`function_value_clause`、`generic_values`、`modules.graph_function/pass_as_value/runtime.block_*/tools.program_facts` 等；**444 在 `3aabf328e4` fast 层 11647=11551/14/62、fail 14 同 442 → 这些族尖上绿，全归 1491 自己**。

## 2027-01-02T13:56+08:00 D-0102-129：1491 第二笔换改法（子句在函数值产生处定；删查体旧读法）；先给半页
- **拆两笔同意**，第一笔（LeNet、单独不带新红）照走。**第二笔不按堆补**：P1/P2/P5 与 P4 一部分同根——`graphArgumentType` 在调用处倒着看源码形状推子句。
- **第二笔做法**：① **子句在函数值产生处定**（写函数名：顶层/局部/实例化后；lambda；填了 `with` 的配置；装饰器结果；规则与块等编译器造的函数）→ 检查器在此把推出的子句写进**该表达式记录类型**；② 其余表达式**只按类型组合**（分支并集；数组/元组/结构体/可空/流元素类型自带；调用取结果类型；局部名字取绑定类型）；③ 调用处**只读实参记录类型**，**删** `graphArgumentType` 沿节点找体那段、`closeFunctionFromSource`、`closeLiteralType`、`closeStreamFromSource`（不是扩写）；④ **不写 `uses [*, var *]` 兜底**（形参由调用处填；自产推不出即内部错误）；⑤ 互递归沿用 1441① 效应总结不动点、只供产生处。
- **P3**（写句柄参数、写捕获少算）在 `BodyReader` 补两类写，**可先做**；**P4 余下**等 1–3 做完再看；**P6 停手**给最小例+两边资源名。
- **动手前给半页**：第 1 条产生处各是哪个函数/现在记了什么；第 3 条能删哪些；拿不到子句的写明哪种为什么、不绕过。**与 ②B（删同一批旧读法）合起来排、不两边各改一遍**——半页单列 ②B 删哪些、第二笔删哪些。
## 2027-01-02T13:57+08:00 1502 一页（kernel-tidy）：158=M1 31+M2 127；__g_950__ 与 158 同根
- 现状：旧路都在（`recordedType` 3728/6144、键重推+丢副本 6361-6365、builder 补 `$resources:` 4822-4843；检查器 `type_checker.cpp:3676`/`overload_resolver.cpp:3070`；1491 枝已有检查器补 `$resources:`、builder 只校验）。
- **实量 158 = M1 31（记录自身类型文本旧）+ M2 127（记录自身一致、builder 补隐藏绑定后不等）**（compositions 118/jvp_call 16/nested 18/library_grad_after_inline 6；旧 159 仅一对 7→6）。预判：1491 落点后 M2 应归零；M1 看 F 是否取自效应摘要，残留归 1502 检查器记录键/型补 concrete。
- **`__g_950__` 定性**：不是键不同/交付漏——被拒的是体内 `forward` 被调（捕获函数值），lift 闸 `captured->graph()->funcType()->equals(calleeType)` 连资源子句比、记录型开口 vs code 图 concrete → 同 158 根；记录型 concrete 后自过，不另修、refusal 文案暂不动。
- 落地 5 步（重放 1462 甲 `f4fbbed9e8` → 残留 M1 在检查器记录键/型补 concrete → 同探针复量 158→0/hessian 复绿 → 按 30② 删旧路清单 → 四后端+点名+`-Changed`/guards/AST/traces/净行/树净/merge-tree/D-86）。**1491 分两笔落 → 第一笔落点先换底复量、第二笔落点再复量再定 1502 补什么**；期间做 ②-1 换底读数（批 42）；探针提交 `e9d5b3ea58` 交回前删。

## 2027-01-02T14:42+08:00 D-0102-150（审查第三路：编译器前端）：并入 1491 第二笔与 ②B，`effect_summary.h` 五条
- **① P3 范围再大、第一优先**：写自己的句柄形参被当"体内单元"丢掉（`cellOf` 180 行附近，形参声明就是函数节点本身）→ `func (s: Stream) => int { consume(s) }` 记成什么都不碰；局部别名 `let c = 外面的句柄` 再写 `c` 同样丢。**写形参记成对那个形参的写；别名追到绑定来源，追不到=推不出**（否则先后次序丢失）。
- **② 结果与问的先后有关**：发现阶段一律回空总结、经被调者传进去的函数实参不进队列 → 同函数时推得出时推不出。**发现阶段把函数值实参一律收进来、不看总结是否完整**。
- **③ 去掉 512 函数与 1024 轮两上限**：按**强连通分量自下而上算**、分量间不反复迭代（现长链平方级）；到上限静默给错或"推不出"都不可以。
- **④ `BodyReader` 与总结已是两份近似拷贝、答案不同**：②B 删 `BodyReader` 时**以改好的总结为准**。
- **⑤ `builder_generics.cpp:6341` `recordedCopy` 分支走不到（~20 行）**：归 1502 删旧路一起删（已告 kernel-tidy，fmt 不重复删）。
- 两件新活随后放行；以上由 fmt 在 `effect_summary.h` 一起做。

## 2027-01-02T14:32+08:00 D-0102-154 开 1533（规则记录）→ rule-engine-b 排 1527 后；fmt 第一笔 9 新红=P3，准并进第一笔
- **C-1216-1533（frontend-dedup）**：① `rule_match_table.cpp:43-52` 表以裸规则名为键、第二个同名规则原地改第一个对象字段（a::r 仍指它）→ 按限定名建对象、裸名只索引、重名按歧义报错；`addRecordShape`/`ofModule` 同改；② `builder_generics.cpp:1326` 约 380 行建图器重算规则自由变量、let 作用域错 → 检查器记每条规则读到的顶层值（声明身份）、建图器只读记录、删 380 行；③ `rule_head.cpp:484` 只查第一处包展开 → 全查；④ `builder_generics.cpp:4306-4312` `unifyTypeVars` 与 `:4410` `unifyTypeVarsWithPosition` 只差资源期望型 → 统一或删。例子进现有规则计划先证红。
- **fmt 第一笔读数（`f5d2a7a610`，48 计划快层）**：23 红；对 442 表既有 14 红新增 9——mm.blocks 8 + effects.open_resource_members.stream_callback.edges 1；**根因=写自己的句柄形参被 BodyReader 当 Local 丢掉（D-150① P3）**。fmt 已落 P3（own 参数写/别名映射到 own index、cellOf 追 let 别名）验 4 计划。**裁**：9 红清零且无新红就把 P3 小块并入第一笔（LeNet 修法本缺它；D-128(b) 的"收紧留第二笔"不变）；重跑 48 计划 + LeNet 报读数。

## 2027-01-02T14:36+08:00 D-0102-156③ / D-0102-157：fmt 第一笔、1498 照现状交
- **fmt 第一笔**并入具名函数 DREF 产生处闭合最小块：同意；牵出新红即停、按原计划留第二笔；"缺记录即内部错"收紧仍留第二笔。
- **1498**：照现状交、同意（头在 runtime、`.cpp` 留 compile、符号仍链 COMPILER 写出；include 边 0）。

## 2027-01-02T14:50+08:00 D-0102-161：1533 改派 stream；1536 读法确认
- **1533（规则记录）→ stream**（不排 rule-engine-b 后）：**① `rule_match_table.cpp:43-52` 同名互盖单独先交**；**② `builder_generics.cpp:1326` 约 380 行删、检查器记规则读到的顶层值（声明身份）——先与 fmt 对检查器/记录文件再动**；③ `rule_head.cpp:484` 包展开全查；④ `unifyTypeVars` 两版（4306/:4410）统一或删。stream 次序：1465 补 `[NEW]` 读数 → 1533 → 1534 → 1385（等 1491 第二笔）。rule-engine-b 次序改为 1500/1508 → 1527 → 1535。
- **1536 读法确认**：①② 归 1448 S2（p6 一起写、不另做），③④ 留 1536 给 grad-slow。
- **1465 可进批 41**；Windows 以 CI 退出崩溃数为准、落点后报修前/修后各几个。

## 2027-01-02T15:00+08:00 常驻线 2 车道补位；1448 S2 后分支收口归 kernel 增量
- 看门人报 frontend-dedup 该 2 条只 1 条（只 fmt 绑在线上）并连拒 language 派工 D-158..171：**把 stream 的绑定改到 `C-1216-1533`**（它按 D-161 下一件就是 1533）→ frontend-dedup = fmt（1491）+ stream（1533）两条；**kernel-tidy ②-1（1480）交回后做 1502 时绑 `C-1216-1502`**，保持两条在线上。ghost 1cbd31d1 在 buffer（dev 14/14 满）无卡。
- **D-142① 裁 (A)**：kernel `graph_txn.*` 由 exec-unify 落纯 kernel 增量（`beginBranch([existing])`/`addArm`/`setArmResult`/`finishBranch`/`discard`，`pick` 保留；`BranchHandle` 步与 `note*Branch` 记账/未关报错搬过来；不删 `branch_draft.h`），p6 再一笔迁用户（branch_walk.h、reinterp_walk.cpp/.h、jvp.cpp、rule_expand.cpp、transpose/walk.cpp、walk_member.h、3 处注释）+删 `branch_draft.h`；**位置 S3 开头独立一笔**（不并 S2 末）；`beginBranch(existing)` 无调用点则随句柄删；净行粗估 −150、行为零变化。

## 2027-01-02T15:36+08:00 1533① 交回（stream）：规则表按限定名建对象、裸名只索引；5 例绿、-Changed NEW 0
- 枝 `lane/C-1216-1533-rule-record` @ `72d71ea104`（底 `fe05186644`；3 笔；10 文件 +275/−71；树净）。`rule_match_table.{h,cpp}`：每条规则一个对象、键=`ruleMatchKey`（限定名，否则裸名）；`names_` 只做索引（裸名→规则列表；同名两条→歧义）；`find` 只在唯一时给对象、新增唯一查名入口 `lookup`（`RuleMatchLookup{shape,rules,ambiguous()}`）；`findMutable` 改规则键；`addRecordShape` 按同键只补缺；`ofModule` 一规则一对象、声明序。`name_resolver`：`ruleShapeInScope` 改回 `RuleMatchLookup`（own→imported→短名回退，歧义即停）；`gct/builder_type` 的 `ruleShapeOf` 随改，`Match<name>` 歧义只在 `InvalidTypeArgument` 一处报（点名 `a::r, b::r`）；`typecheck/overload_resolver` 仅 3 处调用改为取 `.shape`；旧路（裸名主键 + 同名互盖）删净。
- R29：**新增** plan `compile.rule_match_namespaces`（`test/cases/compile/rule_match_namespaces/{main,ambiguous}.cml`；四正例+一负例；`ast_hashes.txt` +2 行同笔）；**改期望：无**。
- 修前红：`cd9de176bb`（仅加测试，源=底）`-Plan` run `20270102_145958_47884_sfdm` 4/4 fail，四后端 exit 1（`InvalidAccessIndex: Invalid access index: 'step'`：`Match<a::r>` 读到 `b::r` 的字段）；歧义例旧版静默编过印 1。修后绿：`-Plan` run `20270102_152212_46692_oda1` → 5/5（nvm/fvm/jit/prl 各 107/207）。
- `-Changed`（卡定基）：`-Build release -Changed -ChangedBase 3aabf328e4 -Tier fast` run `20270102_152351_41108_cfus`（尖 `72d71ea104`；二进制 `ee598245b42e` 15:08 建、clean）→ 6946=6929/2/15，**`[NEW] 0` vs 443**（2 红=443 表旧红 `transpose_loop_condition_reads_state`、`gpu_scope.placement_without_a_device`）；新 `rule_match.*` 5 例全 PASS。
- guards 0/0、AST 146/146（新两 case 已录）、traces 0（3 笔）、doc-links 55；merge-tree vs `77b522ea` rc0（树 `db7a686b2a` = 尖树 + 仅 10 文件）；D-86 后端 4/4、构造面点名（`Match<限定>`、`Match<裸名>` 歧义、跨模块同名规则、形状记录、规则集/枚举/命名空间/资源/规则缓存；`-Changed` 覆盖 268 计划）。
- **下一步**：② 按裁等 1491② 落点；落点后给 fmt+我精确文件/记录/行段再动（`builder_generics.cpp` `ruleCapturesOf` 1326–1700 段 + 记录写入，绝不新增/改 `ResolutionRecord` 键）。1534 / 1385 排队不变。**→ 批 45 候选**（交回发 seat-1 抄我）。
### 1533① 修前读数补记（stream，临时枝已删）
- `tmp-1533-before`（= `cd9de176bb`，仅把 `ambiguous.cml` 与 plan 负例放工作树）同 plan：run `20270102_153155_34960_yc3d`，binary 15:34:26 `27fd9a4e3abc` → `[SUMMARY] total: 5, pass: 0, fail: 5`：4 个正例 exit 1（`InvalidAccessIndex: 'step'`），负例 `expected exit 1, got exit 0`（修前 `Match<r>` 静默编过并印 1，不报歧义）。两条修前红都直接测到；枝尖/四栏/merge-tree 不变。
## 2027-01-02T17:58+08:00 关卡 C-1216-1533（8e91f493c7）：③ 落 8e91f493c7（批 46）：-Changed 7627=7597/4/26 NEW 0、4 红全 445 表；新两例 PASS；rules 224=221/0/3；② 等 1409、④ 等 1491②

## 2027-01-02T17:59+08:00 C-1216-1533③ 交回（stream；`d054d4670b` 基 61a）与关
- 枝 `lane/C-1216-1533-rule-record` 尖 `d054d4670b`（base `61a2b16517`；5 笔=①3+③2；range-diff 5 笔全 `=`；树净；mt 对 387a rc0）；旧底 fe05186644 两趟读数作废。落点 `8e91f493c7`（批 46，批内 `7d91668f4371`）。
- 读数：`-Changed -ChangedBase 61a2b16517 -Tier fast` run `20270102_172556_22648_6zve` 320 计划 7627 例：7597 pass / 4 fail / 26 skip；**NEW 0 vs 445**；4 红全 445 表（transpose_loop_condition_reads_state、gpu_scope.placement_without_a_device、block_scheduler、block_identity）；新例 `rules.pack_second_place_on_commutative_refused`、`rules.pack_two_places_in_plain_calls_accepted`、`frontend.ast_record_changed` PASS；rules fast `20270102_162609_40884_tco8` 224=221/0/3。
- 修 `ba3eeaa93f`：`rule_head.cpp#packSitesOf` 收集全部 spread（`RulePackSite::spreads`）、`program.cpp` 解析到全部 `operatorUris`，删 `packSiteOf`/`packSiteHeadOf`，`graph.cn.md` 3.1；AST `20270102_162911_37752_gpg5` 6909 +2；R29 无；R30 旧路删；guards 0；traces 5 笔 0 trace；doc-links 55 篇 0 断链；树净。
- ② 等 1409（等 1500）；④ 等 1491②；1533 线余项另卡。
## 2027-01-02T22:13+08:00 D-0102-214（已回执 taken）：1487→ 效应总结/缓存读回/资源子句/遍参数七处；卡 C-1216-1587，给空出来的 frontend-dedup 车道（lane-kernel-tidy 在 1480②-1 交回后起），不等 1491
- **卡 C-1216-1587**（do 197/done 116）：代码审查（`40a5eb842e`）七处——① `typecheck/body_reader.h:413` `reach` 把内层函数总结里按形参编号的写直接并入外层（`g(p)` 写 p、`f(a,b)` 调 `g(b)` 被判写 a；`ys.map(s => 写 s)` 同理）→ 内层形参用途一律经实参换算（`readCall` 的 `ownParameterIndex`/`cellOf`）后才并入，两条路收成一处；② 同文件 586-661 被调体读不到时，只要实参读全就判"读全了"→ 读不到被调体就是不全；变换类声明（`grad`/`with_grad`）靠声明里写明"结果带实参的资源"放行，不靠无证据当没有；③ `gir/builder_cache.cpp:5470` `dropCatalogueRecord` 发布构建只删文件记未命中、已取用声明继续用 → 读回失败丢整个单元、从源码重编；坏记录用例冷热逐字相同；从源码旁容器读到的坏记录也删那份（**并 1494 做**）；④ `uses only []` 空列表成了不写子句 → 按参考页空列表=不许碰任何资源，标志由 `only` 词决定（`parse/src/ast/builder.cpp:935`）；⑤ `from "…"` 与函数体并存不报错（`syntax/parser.cpp:1236`）→ 语法错；⑥ `gir/builder_generics.cpp:4835` 注释说缺效果记录要报错、4860-4882 却自补一份 → 记录补齐前先数全树走到这里的次数并报数（不先改）；⑦ `pass_spec_reader.cpp` 参数值拼源再解析（790/808）`x:1,y:2` 只取第一个实参 → 恰一个实参、后面无别的语句；常量乘方逐次相乘（198）`1^9223372036854775807` 停不下来 → 平方法。
- **每处先写最小程序证实再修；序：1/2/4/5 先（独立小改）→ ③并 1494 → ⑥只报数 → ⑦最后；完接 1367；不等 1491**。车道：**lane-kernel-tidy 在 1480②-1 交回（54）后立刻起**（底 = 撤 850 落点 R 或届时最新），枝 `lane/C-1216-1587-effects-seven`；1587 卡已入 integration 后绑 `oversight_bind(dev, C-1216-1587, ...)`。

## 2027-01-02T22:31+08:00 D-0102-233：1587 换树（refcount-base 受保护）、③归 1571；闸门绑定改自绑
- 决策者指：1587 用的 `refcount-base` 是清单里受保护、作引用计数基线用的树，不在上面切枝。**已停并恢复**：`refcount-base` 回到切 1587 前的枝/提交 `lane/C-1216-1571-release-readback` @ `059bcd35b9`，树净（唯一未提交是 1587 探针 `test/cases/effects/_probe1587_one.cml`，已移到新树）；旧 `lane/C-1216-1587-effects-seven`（0 提交）已删。**1587 新树 = `D:\Projects\Camel-wt\base-16bcb36721`**（原干净空树），枝 `lane/C-1216-1587-effects-seven` 重切于 R `28ce4e02f7`，带该探针。1571 支留在 refcount-base（排 55）。
- **P216 第 3 条（缓存读回失败）由 1571 覆盖，1587 不做修法**，只补"坏记录，第二次编译与冷编译逐字相同"的用例（依赖 1571 行为；单列/单笔，交回写明排序 55 先）；卡面已改。**1589 修法**（产出处铺合法指令，扫描报内部错作第二道）决策者同意。
- **闸门 22:30 仍读 1 条**：我按名字绑的行是 stale（插件按会话 id 认人；父会话用名字绑不匹配），已解绑；令 lane-stream-s3-fuse **自己调 oversight_bind（不传 agent）**：dev / `lane/C-1216-1587-effects-seven` / 树 base-16bcb36721 / 卡 C-1216-1587。自绑一成功 frontend-dedup hands 应 =2。
- `/tmp`、旧 home、旧工作树三样决策者看过只读页，**先都不动**，等他问过再说。

## 2027-01-03T00:22+08:00 1462 交回（grad-slow）：进 55；甲归零等 1502/1431

- **1462 交回**：枝 `lane/C-1216-1462-copy-record`，基 R `28ce4e02f7`，尖 `a04256b0af`（两笔 `f699e6f6cb` 甲计数、`a04256b0af` 乙；range-diff 对旧 2/2 =；树净）。R30：1 文件 +8/−20 仅 `src/compile/src/gir/builder_generics.cpp`；R29 无改动；mt 对 `b6e66d509c` rc0 树 `f2ec832ebf`。
- **读数**：`-Changed -ChangedBase 28ce4e02f7 -Backends all -Jobs 8`（run `20270102_233457_6524_50c8`，259 计划/6842 = 6825/2/15，load 39.4）：**NEW 0 对 451**（2 红 = 451 表旧红 `modules.tiles gpu_scope.placement_without_a_device`、`transforms.transpose_loop_condition_reads_state`）；点名 23 计划 663 = 660/0/3 四后端（generic 8 + rules* 14 + smoke/core；run `20270102_232911_48732_zgel`）；计数回读 1 例 `recorded_key_mismatch:6`（`--no-cache --time-phases`；旧基 159 total/25 runs，本例 6 在区间；25 例总读未重取，如实写明）；guards 0；AST 6934/0；traces 2/2/0；树净。
- 缺口 = 甲归零/进位、旧代换/比较/`typedInstanceFunction` 旧路删、1406 净增 391 减回（卡开，等 1502/1431）；**进 55**（候选中）。
