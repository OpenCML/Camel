> 2026-12-31 留存清理（internal 过行帽）：本文件 2026-12-30 前的条目正文已归档到 `Camel-Archive/internal/work/lines/language/history.md`（sha256 `0a3e46fd51ce9a0a1d0ce6c50ddfe73be0c0840e8fa76d44c52dde6f49993a4e`），逐字内容在提交 `7c3b5de1cb09a941be12c94ac9408416d5cf0a40` 及更早；本文件只保留 2026-12-30 起的条目，并在下面留下归档部分各关卡的标题行（`lines` 由标题行识别已关的卡），此后只追加。

## 2026-12-23T11:59+08:00 关卡 C-1216-476（c7028ae638）：编译期变体名可以用来构造和匹配；枚举用例 32 过、9 跳过、0 失败
## 2026-12-23T11:59+08:00 关卡 C-1216-442（c7028ae638）：按键分组边到边交，循环写在体里与提成函数次序相同；两条流的配对次序写进流的规格页
## 2026-12-23T17:17+08:00 关卡 C-1216-462（a1b795e1bc）：函数体内 let a: int[n]（n 常量参数）可编译；constas 6 例；a 合 a1b795e1bc、b 合 36a022afb9
## 2026-12-23T20:12+08:00 关卡 C-1216-491（4cf29715d0）：uses [a, b] 语法/打印/57 处 stdlib clause/金样/生成页/诊断 UsesListNeedsBrackets；fast 732/611/13/107 全在 333 表、slow 9 与 base 同名、verify_ops 0 problems、docs.ai_reference 绿；落批 1223-1
## 2026-12-23T20:12+08:00 关卡 C-1216-468（4cf29715d0）：B：UnitBody v8 算子 URI 表、声明顺序改问 OperatorTable::lookup/passKernelOf；32/28/4 skip/0 fail、暖跑 cache.hit std；规则 29 三条；落批 1223-1
## 2026-12-24T01:12+08:00 关卡 C-1216-487（3084d16294）：C-487：uses f 类型层/资源集一致、uses var f 诊断、is_function 条件读语法树两处共用；9 提交 54 文件，changed 10066/6093/105/3867 对 336 new=0 gone=63，点名 320/268/0/52；落 1223-3 3084d16294
## 2026-12-24T17:17+08:00 关卡 C-1216-509（33ad2254f6）：两侧结果别名不同即打印差异；4 条自引期望转绿；changed 9766/5901/79/3785 对 343 表 62 在表+17 新名全有卡（C-592/C-578/C-390/C-590/C-1208-362/C-1210-804/C-384/C-1204-262/C-1210-1207）；规则 29 四条+desc 已列；guards 0、doc-links 0、traces 0；落点 914127d1b5
## 2026-12-24T17:39+08:00 关卡 C-1216-591（2d8ac2d73a）：2bdbdf5f94（44 文件 +138/-129；graph.cml#exit 声明 Node?、read.cpp void 返回 NullSlot/非 void 挂 Node?、调用点显式解包）；changed 20261224_165035_47216_5w98 45 红全在 344 表 new=0；R29 三处已列；guards 0、traces 0、doc-links 0；落点 2d8ac2d73a（合点 44fcd2c697）
## 2026-12-25T00:22+08:00 关卡 C-1216-557（6556c96ae8）：1224-28b 落 6556c96ae8：资源泛型函数值（46 文件/20 src）；vs 347 新红 0、30 红全在表；census +232；AST/traces/guards 0；C-569 未混入
## 2026-12-25T17:55+08:00 关卡 C-1216-571（f2fc07bf7b）：69b 落 f2fc07bf7b（C-571@fac7da5aa4 入尖；含补 kind 一笔；同批 C-739/C-735；moved-entries 9069→9088 加 19）；-Changed 对 357 表 NEW=0（fvm；nvm 覆盖待 359 all 读）
## 2026-12-25T18:44+08:00 关卡 C-1216-577（a43f8512a2）：70b 落 a43f8512a2（rule 15：p2 链 45cba93d76→59dc3ad1a6，faf226d1e3 ancestor rc=0；5 文件 +114/-40；读数对 358 NEW=0、4 新例绿）；C-749 留后
## 2026-12-25T20:17+08:00 关卡 C-1216-753（d680b2ddd6）：C-753 落 d680b2ddd6（72，p2=ec2d2552556c ancestor rc=0）；72 落点 tree==preview 26c88c5a30。
## 2026-12-26T15:57+08:00 关卡 C-1216-747（79411771ec）：批 77 落 79411771ec；747 枝 820a3f09a3 ancestor rc=0；-Changed 对 358 NEW=0；新计划 8 条 PASS；规则 29/30 已列
## 2026-12-26T15:57+08:00 关卡 C-1216-749（79411771ec）：批 77 落 79411771ec；749 枝 126ba822b5 ancestor rc=0；-Changed 对 358 NEW=0；generic_tree.nvm/fvm PASS；抖动单列
## 2026-12-26T20:19+08:00 关卡 C-1216-593（cd715f1ad6）：批 83 落点 cd715f1ad6（枝 lane/C-1216-593-anyof-callbacks 经 fb4e29e86c 合入；资源未定 anyOf 回调各得各的实例与名字，evict 按回调自身形参）
## 2026-12-27T00:20+08:00 关卡 C-1216-802（0842b5e530）：批 91 落 0842b5e530；格式器保留函数类型 <F> 与 when；format_keeps_ast 两文件绿；格式器用例新增 <F>+when 往返
## 2026-12-27T00:40+08:00 关卡 C-1216-765（e3693ef04c）：批 92 落 e3693ef04c；泛型 export func 宿主现场实例化（键同编译时、已有即用）；libraryFunction 对泛型仍拒；读数/guards/AST/traces；三处注释与 docs/technical/28:162 已改准
## 2026-12-27T02:16+08:00 关卡 C-1216-574（c660deb86d）：4/4 点名 PASS（limits 312.68 ms、python_binding.session 26.11 s、.boundary 1.01 s、python_generic.session 681.05 ms）；-Changed fast 6445/6370/43/32 NEW=0（43=22 在 362 + 21 HELD）；clang-syntax exit 0；ast-hashes 6394/0；guards 0；traces 0；规则 29 七项单列（TSV D:\Temp\c1216_574_rule29.tsv，无放宽）；规则 30 不涉 src/compile；自有 2 NEW（limit.raised.option.nvm SIGSEGV）已由 NodePolicy::onNativeCall 出线修；落 100 c660deb86d。
## 2026-12-27T04:30+08:00 关卡 C-1216-776（93e1daaf39）：776 随批 103 落 93e1daaf39（批增删 38 文件 +1334/−349：776 31 文件 + 620 7 文件）；gfv 21/21 绿、读数 7653/7522/81/50 NEW 23=12（829）+10（827）+1（829）均有卡；moved 9171→9180；AST 6402 行；批 builds 1 876.8 s；776 关。
## 2026-12-27T06:01+08:00 关卡 C-1216-797（ec4161990e）：随 104 落 ec4161990e5b（is-ancestor d2984759a0 rc=0）；复核轮 NEW 0，ast-hashes 0；换底轮读数在跑。
## 2026-12-27T08:12+08:00 关卡 C-1216-575（8e218a1556）：575 落 8e218a1556（107，07:46:36；575@ab36774229，9 文件 +1167/−10）；C++ 模块导出包装+module_file 用例；107 构建过（155.1 s，total 1003.6 s）。
## 2026-12-27T08:28+08:00 关卡 C-1216-840（e98cf973eb）：840 随 106 批落 e98cf973eb（07:24:15；p1=a510828819、p2=c10753cd605e）；`===` 可重载并派生 `!==`、未重载类型行为不变；106 构建过。
## 2026-12-27T08:28+08:00 关卡 C-1216-841（e98cf973eb）：841 随 106 批落 e98cf973eb（07:24:15）；库里 static error 报自己的错误、诊断带实例化链；106 构建过。
## 2026-12-27T09:52+08:00 关卡 C-1216-835（b4f2c48a2c）：835 随 115 落 b4f2c48a2c（09:51:19；p1=296299d0bf、p2=daebcb4e7b4f；批 835+834 20 文件 +1066/−279，builds 1 296.0 s）；负常量下标改交运行期 IndexOutOfRange、四后端 29/29、对 364 NEW 0；moved 9055→9060。
## 2026-12-27T09:53+08:00 关卡 C-1216-834（b4f2c48a2c）：834 随 116 落 b4f2c48a2c（批 115+116）；open resource 位置一处走三读（fillType→FillSource 两种来源），旧路 hasOpenClause 等三处已删；两新 entry 四后端 8/8、24 行表 agree=1；-Changed 对 364 NEW 0。
## 2026-12-27T10:50+08:00 关卡 C-1216-847（f9d7f26d90）：847 随批落 f9d7f26d90b9（10:50:03；p1=90f51056f95d、p2=20021915a9b1；847@3a5583aba9 rc=0；30 文件 +673/−8；builds 1 830.9 s；moved 9060→9064 +4；-Changed 5219/5177/12 对 362 NEW 0、4 新例 4/4）。
## 2026-12-27T11:33+08:00 关卡 C-1216-864（e8b9eee7f1）：864 随 864+854 批落 e8b9eee7f175（11:30:02；两笔：864@975e08650607 12 文件 +67/−71、854@e8b9eee7f175 11 文件 +303/−49；p1=63388562fab3；builds 1 680.5 s；moved 9066→9069 +4/−1；-Changed 6589/6540/26/23 NEW 0；50/50）。
## 2026-12-27T12:31+08:00 关卡 C-1216-858（8826c7d331）：858 落 8826c7d33156（12:29:14；p1=e5ae9878c2e5、p2=948d1ef9691c；16 文件 +582/−259；builds 1 366.2 s；moved 9073→9073；camel_cpp 3/3、bindings 6/6；-Changed 5084/5055/10/19 NEW 0）。
## 2026-12-27T13:02+08:00 关卡 C-1216-868（4fa60ac4a2）：868 落 4fa60ac4a25b（13:00:00；868@308db37aef10、876@efacc7994ab2；25 文件 +397/−812；builds 1 177.3 s；moved 9073→9073 0/0/0；-Changed NEW 0、ast 6432/0、doc-links 0；规则 29 无放宽）。
## 2026-12-27T13:49+08:00 关卡 C-1216-842（c48c3712df）：114 落 c48c3712df7c（13:47:48；842@122a4853df59；20 文件 +717/−138；builds 1 650.9 s；moved +7；-Changed 6731：6664/29/38、NEW 0 vs 364；四后端；规则 29 六项含放宽三处、30）。
## 2026-12-27T14:18+08:00 关卡 C-1216-848（75bb7ae438）：落地 75bb7ae43893：规则右侧 static error 作废当未匹配交回 false；-Changed 5094/5066/9/19 NEW 0；规则 29 行为 9+放宽 4；四后端 21/21；merge-tree 净。
## 2026-12-27T14:18+08:00 关卡 C-1216-875（75bb7ae438）：落地 75bb7ae43893：装饰导出的宿主包装按装饰器答案（零参工厂）生成正确调用；camel_cpp 3/3；-Changed NEW 0（2 红归 880）；规则 29 只增；AST 换；树净。
## 2026-12-27T14:18+08:00 关卡 C-1216-873（75bb7ae438）：落地 75bb7ae43893：类型函数应用文字合成一份 writtenApplicationText（visitSpecType 调它）；-Changed 5094/5063/12/19 NEW 0；规则 29 无改、30 一处；树净。
## 2026-12-27T17:25+08:00 关卡 C-1216-889（e96d78f134）：规则右侧 fail 识别改认 static error 自带标记（不靠\
## 2026-12-29T03:58+08:00 关卡 C-1216-1109（bda3c3e7d4）：并入 1089：D-1229-51 落法写进 1089 卡面；1089 为实施卡。
## 2026-12-29T05:13+08:00 关卡 C-1216-1050（ed76295d4b）：批 11 落 ed76295d4b（1096 枝带入）；新底点名 317/317 PASS（-NoBuild 4 后端）；旧底 -Changed NEW 0 对 381；规则 29 改写 72 文件 118 对（依据 log:1019）、规则 30 一处/旧路删净/图 A/B diff 0。
## 2026-12-29T13:04+08:00 关卡 C-1216-1089（e004591d40）：批 24 落 e004591d40bd7737bbad15a753cb46e2753e1424（a13053cc36d3 合）；读数对 390 NEW 0；枝已删；形状复查另开 C-1216-1129 紧接修。
## 2026-12-29T22:02+08:00 关卡 C-1216-1141（9e15e961da）：docs 快车道落 9e15e961da6a（仅 docs/reference/expressions.cn.md +4/-3，第二父 3ecf85f7d44b）；-NoBuild -Check gate-static 13/13 PASS、doc-links 969/969、guards 0

## 2026-12-30T01:54+08:00 关卡 C-1216-1129（8fd5dc9b47）：批 37 落定 8fd5dc9b4715（合 4d3eec4b7c）；四例按没导入拒绝、写没写 import 同路；1089 用例输出不变；冷热编译同判；run10 读数 5432/5404/8/19，NEW 0 对 397，checks 27 run 0 failed。

## 2026-12-30T01:56+08:00 批 37 落定：C-1216-1129 关（8fd5dc9b4715）
- merge-batch 落 8fd5dc9b4715（parents 479d63c83a 4d3eec4b7c；base 2d9e85a9ac57；builds 1、3383.4 s；total 3799.8 s；build 期间尖动了 11 笔无 build input，重合并后推送）；`git merge-base --is-ancestor 32c9f9387432 8fd5dc9b4715` rc=0。
- 1129 交回（lane-fmt）：32 文件 +645/−131；四例按没导入拒绝、写没写 import 同路、1089 用例输出不变、冷热编译同判；D-1230-7 一：只解了文档冲突（`docs/internals/modules-units.cn.md`），按旧读数 run10 5432/5404/8/19，NEW 0 对 397，checks 27 run 0 failed。
- 卡 C-1216-1129 已随落点关（commit=落点）；批 38 = 1164 + 1152 起。

## 2026-12-30T05:48+08:00 1142 只读定位（已落、无改动）与 1155/1159
- **1142**（lane-p6-audit）：8247「typecheck: prefer the operator overload that takes the operands as written」与 1129 交回 patch 逐行同、已在 `8fd5dc9b47` 落；尖上 `resolveStage` operator 块即此版（`!fits[i].enteredOnly` 收窄、`exact.size()==1`）；尖上读数 `operator_overloads` 49/49（run `26396`，量在 `15ec96a495`）、ast-hashes 0、traces 1085、doc-links 0；探针 `std::nvm` 证 356（程序按写定方式胜族规则、泛型参与、`!` 不靠名）。按「已落、无改动」交回。
- **1155**（lane-prl-each，1181 交回后接）：P143 资源规则五处收口；枝 `lane/C-1216-1155-resource-rules`、树 `prl-each`；先报 ③ 在现尖红不红。
- **1159**（lane-fmt）：probe2（旧底 c96，诊断）兜底 61 条 = NoMatchN 30（recordNoMatch）、NoMatch0 3（p29/p33 using-block）、Undecided 28（15 args＋5 condition＋8 `inline_argument_effect first`，后者由 probe 树残留 debug::print(9) 引起）；using-Undecided 0、no-typed 0；using-block 3 条在 `a31fed0ae0` 修（FunctionUsingGuard/NamespacePathGuard 读函数声明的 `Tree::usingsOf`，同 builder 一路）；换底 `500a496a67`→`7ef8970cc7`、树净、probe3 起。判词：NoMatchN/Undecided 要变检查器明确错或选定，兜底入口计数在新尖全层到零才删三段选择。

## 2026-12-30T05:52+08:00 1142 关（已落、无改动）；转 1135
- **1142**（lane-p6-audit）：交回按「已落、无改动」——改处是已落提交 `8247f2d9fff5`（合一于 `8fd5dc9b47`）`overload_resolver.cpp resolveStage` operator 块（`form != OperatorRule && !fits[i].enteredOnly`、`exact.size()==1` 才收窄、泛型程序候选不再排除、`builtinExact` 保留、无按名挑 `!`、无平局特判），与 1129 交回尖 `1c5d688d0a` 的 patch 逐行相同；尖上 `operator_overloads` 49/49（run `26396`，量在 `15ec96a495`；`15ec→4186` src 无差）、ast-hashes 0、doc-links 0、traces 1085 report-only；400 读数（树 `5646`，含 8247）：`tensor.array_operators` 14 entries 全 PASS（1089 的 9 条＋1129 新 5 条，含 D-1229-112 四例）、`compile.operators::array_add_assign`、`trans/cpp::integer_array_operators`、`modules/onnx::export_integer_arrays`、`compile.generics::body_error`、`render.sem_generic_instance` 均 PASS；探针 `std::nvm` 复现 356（`import tensor`+`int[]+int[]`→程序胜 `[1,2,3]`、无 import 同、程序 `!` on bool[] mask→程序胜、泛型程序 `(T[],T)`/`(T[],T[])` 有无 import 都程序胜）；规则 29 无期望改动、规则 30 本卡净改 0 行、树净、枝 0 提交。**卡 C-1216-1142 关在 `8247f2d9fff5`**。
- **1135**（lane-p6-audit，已切枝 `lane/C-1216-1135-warm-declaration-facts` 自现尖、树 `tangent-tuple`）：`declarationFacts` 写体 attr 集编号 warm 读回不重建 → warm 读 `declaration_tags`/`rule_of` 为空（`#vjp` 跨单位探针冷 tags=1 热 0）；按 key 身份+值内容序列化、读回重建 attr 集、抬体版本；规则按名与普通标签都覆盖；warm 与冷同。done＝warm 命中后 `declaration_tags`/`rule_of` 与冷一致（`#vjp` warm tags=1、`rule_vjp=true`）；旧缓存拒读或重编；guards/AST/traces；树净/枝尖/底/merge-tree。audit 读数（`array_operators`＋`compile/operators`＋`compile/generics`＋`diag_render`＋`diag_options`，尖上 -NoBuild）在等测试槽；出红只报名字、不改期望。

## 2026-12-30T05:49+08:00 关卡 C-1216-1142（8247f2d9ff）：已在 8247f2d9ff 落地（overload_resolver resolveStage 的 operator 收窄按写定与泛型参与；operator_overloads 49/49、400 读数全绿、探针 356 成立）；本卡无改动、规则 29 无期望改动。

## 2026-12-30T06:28+08:00 交回：1040、1176、1179 前两块；派 1172、908
- **1040 交回**（lane-loop-delivery）：`lane/C-1216-1040-output-closure-one` @ `040def3bf9`（底 `ffdd73d363`，26 文件 +728/−217，binary sha `24b956b28eaf`）；换底解冲突两处（`registry.tsv`+`docs/diagnostics.md` 取尖台账＋本枝 `UnitOutputOutsideTheTable` 行、docs 重生成；`graph_block.h/.cpp` 取尖「函数常量不带捕获」＋本枝 tag 8 枚举/空值先于类型/`staticConstantTypeInTable`/格式 3.5）；range-diff 四笔 `=`/`!`×3。机制：① 常量区唯一入口 `materializeStaticValue`＋空值先于类型/tag 8 枚举/格式 3.5；② 稳定描述写读成对 `StableOtherTypeHooks`；③ `staticConstantOutsideTable`＋`semantic UnitOutputOutsideTheTable 0x1001C8 warn`（registry 390 codes）。首次查出 6 处全空值（analysis::rounds_by `Node`、`__g_674__` `Region`×2、opt `__g_714__/__g_723__/__g_726__` `Graph`×3）。点名 run `7884`：`total 116, pass 114, fail 2`（2 红 `runtime.graph_draft_ledger.never_rises`、`runtime.block_identity.a_body_names_its_content` 全在 400 表 → NEW 0）；`module_cache_*` 24 份全过；checks 5 run 0 failed（2 report-only 既有）；探针 run `64012` 1/1（冷/热/关 stdout 同；热 49/49 `cache.hit`、gir 只剩入口 2 行；`u_opt` 冷 1392→热 676 ms；Graph[] 用户模块 冷 306→热 151 ms）；规则 29 五条、规则 30 三处；merge-tree 对 `1ff836a84b` rc=0 树 `95facd9b8b6c`；落后 49 不重读 → 批 43。
- **1176 交回**（lane-exec-unify）：`lane/C-1216-1176-closure-pair-jvp` @ `8bf3d120c7`（2 笔 `a38bda102c` fix＋`8bf3d120c7` case/plan/AST/known_fail；底 `500a496a67`；merge-tree `500a496a67`×`8bf3d120c7`=0012ee41；对 `d49ff27b94` 的 16 文件无交集）。根因：`pair=(f,g)`（同签名 F）被 `h0` 捕获；`liftAccs` 对 `pair.0` 的 member read 依节点种类（Port 不在旧门）按 lifted self 读 `(float,float)=>(float,float) pure` 压在 `(F,F)` 上 → edge 违反 `PassInternalError`；修后该 read 为 `F`、`jvp(pair.0)` 在用作函数值时提升（`carriedAsItStands` 一处谓词，`jvp.cpp:4036-4099`）。Run A `61732` 8 条 pass 4/fail 4（旧条四后端绿）；Run B2 `49748`（tip `8bf3d120c7`）：27 计划/1215 条，pass 1197/fail 12/skip 1/known 4（新条四后端 XFAIL，`READING_REFUSAL transpose call-value-computed-by-the-body`，归 1123 墙）/not comparable 1（`vjp_arities.nvm` load 102.22）；**NEW 0**；27 检查 0 决断（3 report-only 既有）；known_fail 登记非放宽（owner `lane-moved-witness`、ends_when prints `4.0\n6.0\n4.0\n6.0\n`）；规则 29 新增条、规则 30 一处谓词；AST +1 行 `f404c2755866cadf`；树净 → 批 44 候选。
- **1179 前两块交回**（lane-kernel-tidy）：`lane/C-1216-1179-typechecker-split` @ `78815a298c`（2 笔 `87e004dc01`＋`78815a298c`；`argument_positions.h` 321 行、`name_lookup.h` 267 行、`type_checker.cpp` 12994→12784；旧路计数 `typeFromRow` 5→0 等）；读数 run `46452`：`total 6140, pass 6123, fail 5, skip 12`，5 红 5/5 在 400 表 NEW 0；AST 6584/0、guards 0、traces 0；merge-tree 对 `d49ff27b94` rc=0 树 `cc698f68`；落后 51、不碰 `typecheck/` → 不重读。**卡保持开**：第三块规则侧后继；`body_reader.h#read` 的 `withIsVarAt/normIsVarAt` 留 1159/另卡。
- **1172 派 lane-loop-delivery**（1040 之后）：`uses var` 只表示写、既读又写两样都列；`exit` 声明为写每个资源；子句落成资源收成一处（var=Write、不带=Read、两样都列=既读又写；都没写=[*, var *]）；uses 收 *、删 exit 按名处理；标准库 native 与 C++ 登记逐个核对；漏写读报 UsesPromiseViolated（131 文件只改真既读又写）；文档重生；`-Changed` 快层 NEW 0。枝 `lane/C-1216-1172-uses-read-write`、树 `tidy-775`；与 1155 同区注意。
- **908 派 lane-exec-unify**（趁等 1123）：G5 fold 重载匹配失败（tutorial 05_map_order 传 `int[0]` Range；`mm/capacity` `perm_query_types`）——候选 `7088f223cbf`、`dd6a7dc7987`；二分到引入提交、判匹配与定型哪边错、修法一处、点名前后读数；枝 `lane/C-1216-908-fold-overload-match`、树 `jvp-split-forward-rules`；绑定切回 1176 待 1123 落点。

## 2026-12-30T07:15+08:00 1154 WIP 交回（未收敛，新会话续）；1160 点名集收小；758 快照补
- **1154 WIP 交回**（lane-frontend-typing，上下文 95% 停）：枝 `lane/C-1216-1154-read-dependency` 尖 `be4210db85`（基 `5646cf3e245b`，落后 140 笔；树净、未 push）；两处根因已改——① 链位不能取 sync 输入 index 0（冻结图 sync 输入按 `(user,pred)` 排序、clone 的 draft 继承；规则：唯一非等待 pred＝链位；全等待时取 build 序最大的链语句/Gate pred；`rules.cpp::chainPredsOf`＋`draft.cpp::chainPlaceOf`；rules 三条预期转绿未重测）；② 纯值替换 GATE 条件恢复（纯值有链前驱即造 GATE；`writings_driver` 纯 RHS 链尾 `rootHadSyncUsers||!rootWasResult||made` 造 GATE）；probe4（`34456`，旧基+WIP）19 红；阶段隔离 `68068` 证 var_writes/var_read/resource_join_arms 逐阶段都过、坏图只在 `std::opt` 组合/循环轮，`std::cxx::inline` 单独弄坏 resource_join_arms，`std::macro` 单独弄坏 type_directed；仍待查：`static_tuple_indices`（program build 就拒，怀疑 builder_resources/effect_analysis 把纯节点记成读等待）、`type_directed`、`stream_join`、`composition/atomic/partial/math_numbers/var_*`；调试残留（EDGEDBG/SETSYNCDBG/APPENDDBG/RULESDBG＋probe 用例 4、probe 计划 8）在 `be4210db85`，交回前删。**新会话 `lane-read-dependency` 接**（同树 `fn-values-r2`、同枝、同卡 C-1216-1154；先 builder 侧 sync 记录来源、再 `std::macro` 纯 tuple 链位；换底到届时尖、squash、`-Changed` 全后端对 401 表）。
- **1160 点名集按 D-1230-38 收小**（lane-nvm-residual，4,956 那趟没开跑）：7 计划/全后端 106 项——`feat/opt/camel_passes` 16、`camel_optimize` 23、`camel_inline` 10、`camel_inline_order_edge` 13、`feat/compile/pass_call` 9、`generic_function_values` 30、`feat/modules/pass_params_defaults` 5；理由：这些走 Camel 写的遍（`CamelPassApplier::produce` 的 `appendGivenClosureGraphIds` 闭包），native `std::opt`/`std::cxx::*` 不经 `CamelPassApplier`；build-only 在排，编完即读。
- **758 慢层表外新红**：读数 `10480`（`c143615aa8`，tier slow，`feat/parse/frontend.plan.toml`）`frontend.ast_snapshot` FAIL——`src/stdlib/graph.cml` 改后 `test/tools/parsecheck/` 快照未更新（`was ee1f225fa2`→`now 534b50302b`）；`frontend` 不在 401 表 → 已令车道补 `check.py snapshot --update`、重跑、规则 29 单列。

## 2026-12-30T07:55+08:00 D-1230-40：现行 uses 规则（读/写/读写）；1155 的 stdlib 声明并入 1172 枝；1172 枝形
- **现行规则**（docs/reference 与 resources 设计页已改）：**`uses X` 只读、`uses var X` 只写、既读又写 `uses [X, var X]`**。`write_only` 用例不删、期望按新规则写（只写声明不连读依赖、后来的读仍等它）。
- **1155/1172 并枝**：1155 的 stdlib 声明更新（`src/stdlib/{io,random,time}.cml`＋`time/module.cpp`，未动 `perf.cml`）并进 1172 的枝（同一次语义切换拆先后会让先落的漏读）；1172 车道收，同一批落；1155 留 ②③④⑤。**1172 现枝** `lane/C-1216-1172-uses-read-write` @ `77a4bb13d2`（底 `d49ff27b94`；`1d1ef9e341` 规则+调用方/标准库其余/诊断/我范围用例与计划；`be43e31fd1` stdlib 4 文件自 `c913c57eea`＋clock 用例（取 1155 版＋`clock_clause_write_only_is_refused`、`time_clauses_read_and_write`）＋`effects_syntax` clock 三条＋`resources.plan` `time:now`→`rmw`/`time:until`→`read`＋`exec-relation.cn.md:93`＋`resource_rules.plan`（只含 `time_clauses_read_and_write`，1155 换底后加条目）；`77a4bb13d2` stream/masking desc）；未取 `draft_inline.cpp`/`graph_edges.cpp`/`perf.cml`/1155 的 ②③④⑤；与 1155 对齐两处注释（`1`→`true`）、`function_value_clause` `noisy` 注释/desc 改“reads and writes clock”、`timed` 形参仍 `uses var clock`；build3 `37828` 已 `-Cancel`（exit 10，无读数）；runA（07:50 起，`-Build release -Changed -Tier fast -Jobs 8`，89 文件→93 计划/6507 例）在跑；`plan-inventory` 既存失败照列（base d49 既有）。
- **1155 35004**（`23be5ac6d3`，tier all，167/145/22）：12 条 `callback.*` 表外新红已定位（`std::opt` 内联给调用加参数源等边＋新加等到 body 效应与链位冲突致 `appendInput` 抛错；修法：只给无同步前驱的 body 效应对链上前一条出等待边）+ 10 条新计划/用例红（`write_only` 期望按新规则改、不删）；**留一条用例钉“体里两个相继效应都在链上前一条之后”**（D-1230-40 同意）。

## 2026-12-30T10:00+08:00 1172 换底（fb0995150d）；1187 判据加删 ②（D-1230-49）；1193 开卡（D-1230-50）
- **1172**：fs 库修（`fs.cml:107` `uses [fs, var fs]`）、换底 `3896224a44` → 尖 `a62770ad5a`（5 笔、92 文件；range-diff 2–5 `=`、1 `!` 因折进修复）→ 再换底 `da66d76b0d` → 尖 `fb0995150d`（5 笔、94 文件）；205 条 NEW 归因齐（opt 发布记录级联 175/fs 5/draw 4/exit if 4/消息 3/金样 1/真期望 5）；runB2 小面在跑；**排批 48 候**。`draw` 保持 `[rng, var rng]`；② 比较层按 imports 归一（`builder_diagnostics.cpp` `canonicalResourceName`）只作过渡。
- **1187** 卡面按 **D-1230-49** 更新：解析处修好后**同枝删 ②**（`canonicalResourceName`/`canonicalizeResourceNames` 及 `reportResourceViolation`/`checkGraph`/`unpromisedEffectOrigins` 三处调用点），承诺比较直接比解析结果；1172 rng 用例仍绿；时序＝1172 先落批 48 → 1187 在其落点换底删 ②。
- **C-1216-1193 开卡（D-1230-50）**：构建期求值大范围内存探（`const_eval_sequence.cpp` `rangeRoundValues` 每轮值先全放数组再装箱；两例各限内存与 20 s：static loop 0..10_000_000_000、构建期求值函数体 each 大范围；报三态与「必须算/顺手算」定性；涨满则逐轮给值、顺手算留运行时、必须算报轮数诊断、上限取现成）；给 lane-moved-witness、树 wait-fallback。

## 2026-12-30T11:51+08:00 关卡 C-1216-1172（e1e3286034）：uses 条目分读/写、exit 写全部资源；批 48 落 e48b324bfa（合并 c3c0d6bb34）；25 红全在 402 表 NEW 0、205 NEW 转绿；-Check 14 项 deciding 全绿

## 2026-12-30T13:07+08:00 1120 交回收下（进批 52）：static loop 建序列＋last_or，规则右式保留构建期折；Camel opt.cml 读规则族
- 枝 `lane/C-1216-1120-static-loop-rules` @ `c6049abee0`（基 `8cd8e6d52b`，1 笔 23 文件 +1270/−1078，树净，未 push；merge-tree 对 `9fe4d53924` rc 0、树 `87ee92b9…`）。
- 读数（`-Changed -Tier fast -Backends all -Check all`，run 35600）：414 plan / 9193 测，9156 pass / 20 fail / 17 skip；20 红全在 402/404 表内，NEW 0；小面 compile.static_expansion 189、modules.rules 153、rules_static_loop 14、rules_rhs_static 21、generic_function_values 30、rest_params 32、camel_passes 26、cxx_isolation 20、resources 13、parse.frontend 8 全绿。
- 规则 30：`foldStaticLoopLastOr` 只在规则右式触发（`builder_call.cpp:742-758` `buildingRuleRightSide()`）；程序图只建序列+`last_or`，读者由 `opt::fold`（Camel `src/stdlib/opt.cml` 的 `sequence_use`/`subscript_form` 族 + `release_fill`）与 C++ `std::cxx::fold` 的 `foldLiteralSequenceRead` 回答（两处并比）；新读导出 `sequence_use`/`subscript_form`（`graph.cml`、`graph/module.cpp`、`graph/read.cpp`、`docs/reference/stdlib-system.cn.md`）。
- 规则 29 的 18 条（原文/新文/依据：D-1229-70/113、`docs/reference/types.cn.md:263`、`docs/design-principles.cn.md:194`）随交回；D-1229-113 RHS 折回常量 20/34 **未达成**（右式 `static total(xs,x)` 是 static 调用，应用时内联程序路建的 fill+last_or 图，`foldStaticLoopLastOr` 看不到；`std::opt` 后或运行时才是 20），如实记录不改期望；`last_or<d>` 与 `count` 由 `std::opt`（内联+C++ 折）回答（A1）。
- 偏离/报告：guards report-only 3 红（process-traces 1094：本笔 range 0 trace；diagnostic-ownership 50；operator-uses 78 含新读 2）；`-Generate` 生成物（`docs/stdlib-reference.md`、`camel-for-ai-stdlib-signatures.md`）；moved-entries +8/0/3。

## 2026-12-30T13:42+08:00 批 51 落 `95aea6ee3fb3`（含 1188 合并 `86d9d160c6`，第二父链验过）；1188 关
- 首次推 `86d9d160c6` 被拒（尖被我 docs 批 `d6270572762a` 移动）→ merge-batch re-merge（18 笔只碰 internal/work、不重编）得 `95aea6ee3fb3`（第一父 `d6270572762a`，第二父 `86d9d160c6`；`86d9d160c6` 的父 = `16774829df2f` + `e39d18e9a5b2`）；`git merge-base --is-ancestor e39d18e9a5b2 95aea6ee3fb3` rc=0；构建 2304.5 s、批总 2776.7 s、merged 1 / skipped 0 / pushed yes、BATCH_EXIT=0。18 文件 +403/−148。
- 1188 关（`lines.mjs close C-1216-1188 --commit 95aea6ee3f --remote origin`）；lane-nvm-residual 去跑 5 点名读数；批 52 = 1120+1201+1202+1187（1199 若赶上并入）交 merge-seat-2 起。

## 2026-12-30T13:57+08:00 报点（06:00 UTC）
- **1187 交回**（lane-rule-engine-b，尖 `e61e1fde9d`，基 `9fe4d53924`，10 文件）：名称含义只留 `resolvedAmbientName` 一处，`ResourceOwner::ambientName` 两侧读；`canonicalResourceName` 等全删、grep 0；`-Changed` 7046/7018/7/21、对 402/404 NEW 0；规则 30 写清 written 子句解析 / inferred 签名按写入名读的边界。收下 → 排批 52（与 1120/1201/1202 一起）。1204 交它接。
- **1155**：`grad_function_values×5` fork 降为 2 行 `pullback.cpp`（`rewriteClosureCall` 两处 `addFuncNode` 后让替换节点继承被替换调用的 region）——同意并入 1155；需 gfv×5 + 30 文件邻域 + `-Changed` 复核。
- **1159**：value-call（with 形参函数值 `f(t,...ts)`，checker `type_checker.cpp:9336` 缺口）裁进 1159：新增 `CallValue` 选定形态（checker 填 `UseSite` 两字段，resolver 走既有单候选+fit；builder 只读记录），先验 `f` 绑定类型是否 concrete，不 concrete/同签名多候选停手报；probe27 `FALLBACK` 入口 0、6 红同旧底、NEW 1 = `tools.unitcache.body_bytes_survive_a_write_and_a_read`（卡 1186）；两笔本地码 `08694d6164`/`4567e62894`，等 52 落点换底。
- 1199 AST 重录收尾中；1154 probe17 定位 `draft.cpp:2766` `appendWait` 新分支（纯值误判），同意限定后只改这一处。

## 2026-12-30T14:24+08:00 关卡 C-1216-1120（c6049abee0）：批 52 落 28daeb009a；is-ancestor c6049abee0 rc=0；重合并 7a1f9ca2fa

## 2026-12-30T14:24+08:00 关卡 C-1216-1187（e61e1fde9d）：批 52 落 28daeb009a；is-ancestor e61e1fde9d rc=0；重合并 29665bd20d

## 2026-12-30T14:24+08:00 批 52 落地
- 批 52 落 `28daeb009a`（第二父 `29665bd20d` = 批合并提交；基 `405276af26`，期间合入 fsh-dev 文档合并 `31e21f805f` 后自动重合并不重编；建 1 次 1173.7 s、总 1630.0 s、推 yes）：1120 重合并 `7a1f9ca2fa`、1201 `7aa60d5a4d`、1202 `ad4f3a290b`、1187 `29665bd20d`。四个原枝尖（`c6049abee0`/`6d9ac10900d`/`b0110baf80`/`e61e1fde9d`）`is-ancestor` rc=0。卡 1120、1187 关。

## 2026-12-30T15:47+08:00 交回 C-1216-1199（4f6d446311f8；基 43d569b269ce；12 文件 +609/−59；树净）
- 新底 -Changed -Tier fast -Backends all（run 20261230_145007_5900_uuqb，tip 4f6d446311f8，基 43d569b269ce，Release 重编 375.8 s，BUILD_CCACHE hits=32 misses=50）：total 6330 / pass 6311 / fail 5 / skip 12 / not comparable 2 / re-run 6（passed 6）；[NEW] 0 对 404；5 红全在 402/404 表内（transforms ×3、opt.camel_inline_order_edge.camel_inline.fs_copies_order、modules.tiles gpu_scope.placement_without_a_device）；declaration_order PASS、frontend.ast_record_changed PASS。
- 旧底（d6270572762a）-Check all 27 项 0 失败、3 项既有 report-only 红；ast-hashes 6612 checked, 0 stale；新底 AST 重录 +2 行同笔。
- 规则 29：无既有期望改（无旧顺序名钉；generic_function_values 仍绿）；规则 30：排序一处（declarationTypeParametersOf+instanceOrderedBindings），旧隐式迭代路退场；fold 显式被拒 + segments/both 显式 2 份 → 归 C-1216-1206。
- merge-tree 对 43d569 干净、对交回时尖 65c60170dd 干净（18 文件差含 state.cml −1 行 + ast_hashes 2 行）；未在 65c6 重跑。进批 54 候补（到件 15:47）。车道（lane-loop-delivery，tidy-775）转 C-1216-1215（tools）。

## 2026-12-30T17:07+08:00 关卡 C-1216-1199（3ed0737ff5）：批 54 落 3ed0737ff5；实例按声明序列类型实参、fold 推断名 fold<int, int[], pure>；交回未列 modules.graph 两条实例名期望 → 406 判 2 新红，承接卡 C-1216-1232。

## 2026-12-30T18:00+08:00 报点（10:00 UTC）
- **1232 交回（快车道）**（lane-prl-each）：`e506f15e55`、基 `81ea0928d1`、1 文件 `test/plans/feat/modules/graph.plan.toml` +11/−9（四处实例名改声明序 + 注释）；`node_kinds_match_the_graph`、`anyof_callbacks_keep_their_instances` 两例 PASS 原文、`[SUMMARY] total 82/pass 82/fail 0`、ast 6619/0 stale、doc-links 0、guards 0/0；复用批 56 构建（未重编）；规则 29 逐条列（`map::<T,U>` 元素在前、结果在后）；进快车道。
- **1155 交回**（lane-prl-each，批 57）：`de2a85c5ea`、基 `dd97c9ed00`、22 文件 +779/−73；`-Changed` 9195/9137/30/24（全在 404/402 表、NEW 0）、checks 5/0、slow 32/32、guards 0/0（`check-edge-kind-layer: 4` 改 `predecessors(EdgeKind::Sync)` 修掉）；规则 29 五条；进批 57。
- **1199、1211 卡关**（`10a1c5b3225`；1199 结果文字记 406 两条 graph 期望漏列 → 1232）。

## 2026-12-30T17:57+08:00 关卡 C-1216-1232（5c4ed8e546）：快车道落 5c4ed8e546（父 297b4541c + 枝尖 e506f15e55）；graph.plan 四处期望按 1199 声明序改，anyof_callbacks_keep_their_instances、node_kinds_match_the_graph 两例 PASS（82/82）；ast 0 stale、doc-links 0、guards 0/0；406 两条新红转绿；卡关。

## 2026-12-30T18:06+08:00 关卡 C-1216-1155（b8e623fcbd）：批 57 落 b8e623fcbd（父 5178c17fc7 + 批树 b289f459ef7f）；1155 尖 de2a85c5ea is-ancestor rc=0；-Changed 9195/9137/30/24 NEW 0、checks 5/0、slow 32/32；卡关。

## 2026-12-30T20:45+08:00 开 C-1216-1245（uses S 被当成 uses only）
- **C-1216-1245**（language，D-1230-143）：`time::timed` 收会打印的函数或收写别的资源的函数被 `UsesPromiseViolated` 拒——`uses S` 被当成 `uses only`（规格 `docs/design/evaluation/resources.cn.md` §4 uses S、`docs/reference/evaluation.cn.md` 10.2：`uses S` 只给下限，可传会打印的函数给 timed；只有 `uses only` 是上限）。最小两例各一（timed 收 println 函数、收写别的资源的函数），查是具名函数实参错还是高阶实例化没加实参资源；**修检查处，不改标准库**。派 lane-fact-layer（空位；已定位该拒）。`benchmarks/rq2/hotspot/window.cml` 恢复原写法后随该卡转绿。
- P175（17 条 unfold 并 1 条）设计已写好，等 language 线空位再放行，现在不动。

## 2026-12-30T21:00+08:00 1245 最小例现状
- lane-fact-layer：`timed` 收 `println` 具名函数/闭包/显式 `uses var console` → **通过**（编译 rc=0，不是缺陷）；收写 `fs` 的具名函数 → 通过；**收用 `tiles::driver` 的具名函数或闭包（`tiles::synchronize()`）→ 被拒**（`UsesPromiseViolated` 在 `timed` 实例：`uses [var clock, tiles::driver, var tiles::driver]` does not keep its resource promise: tiles::driver；注在 `time.cml:104 let value = f(x)`）；传显式 `uses [tiles::driver, var tiles::driver]` 的具名函数通过；本地泛型包装 `measure(f){timed(f)}` 同报；普通高阶 `runner(f){f(1)}` 不报。即触发 = **实参函数用了跨模块导出的环境资源 `tiles::driver`（`uses S` 位置）**；`window.cml` 原写法同源。正在按规格查 promised/measured 两侧模式差，修检查处、不改标准库。

## 2026-12-30T22:36+08:00 重启前交接快照（language）
- **1154** `lane/C-1216-1154-read-dependency @ e31910f1e4`（换底 84e3 完成；`resources.cpp` 与 1213 块相邻加块冲突按「两侧都留、内容不动」解；build+5 计划（74）+merge-tree+`-Changed -ChangedBase 84e3abcefc` 中；交回→批 63）。862/1121 未派。

## 2026-12-30T22:43+08:00 关卡 C-1216-1245（6e4a42a117）：uses S 不再当 uses only；两最小例过、window.cml 恢复原写法转绿；落批 61。

## 2026-12-30T23:38+08:00 收工前记录（language）
- **1154**（lane-frontend-typing）：三遍清单已交——红源=inline 引擎/splice 与 fold/generic 各自手写等待边（`rewrite.cpp` 698-717 兜底、engine sync 读者循环、splice bodyTail/自写等待），共用的删/换/交位操作故意丢等待；缺 (a)(b)(c) 一处。faults 8 期望不改、错边已指明（fold：`sync edge 61 -> 36 joins two blocks`，61 为内联 fold 体里 loop region 节点、36 为主语句，应落到 region owner；foreach：println 写→除零 等待丢）。prl 两例确认本枝引入（底 20× 无 SIGSEGV/按旧不等待；本枝 9/20 SIGSEGV、19/20 红）→ 本卡修。**接口准**：复用 `region_roots.h` 的 `decidingRegionOf`/`decidingOwnerOf`、`carryWaitEdge(write, read)` 一个判官（`syncWaitOf`）、三处调用；**加一条**：跨块边换 owner 后仍跨块不许静默丢（记计数，交回须 0）。先取 GIR 取证再动手。
- **C-1216-1193 交回并 pin 批 64**（lane-moved-witness；`lane/C-1216-1193-range-round-memory @ 055f324e78`，底 `a526bc7391`，2 笔、34 文件 +547/−159、树净）：`-Changed -ChangedBase a526bc7391` 10779/10681/38/56、**NEW 0**（38 红全 410 表；新例 `static_call_round_limit`/`static_expansion_known_call_round_limit`/`known_call_folds`/`static_loop_round_limit` 与 `round_budget.error/default`、`macro_rounds.option/refused`、`frontend.ast_record_changed` 全 PASS）；`-Check ast-hashes` exit 0、doc-links 0、guards 0；merge-tree 对 `3d59533c6e` rc=0（tree `91e1062f`）。规则 29 无不放宽、单列（docs/cli.md "past the limit"、nvm.cn.md 第7条、macro.plan 说明、`ast_hashes.txt` +5/−1 四条新例哈希+round_budget 新哈希、`--max-macro-rounds`→`--max-static-rounds` 全处、新诊断 `SemanticDiag::TooManyStaticRounds` 0x03000256）；规则 30 一处（`RangeRounds`/`StaticSequence` 懒走法、`staticRoundLimit` 一条上限、必须算 vs 顺手算一处判；旧 `macroRoundLimit`/`--max-macro-rounds`/`rangeRoundValues` 树内 0 命中）。笔误已注：`TooManyStaticRounds`。

## 2026-12-31T00:03+08:00 重启前交接快照（language；批 63 已落）
- **绑定（车道→卡/枝@尖/树）**：1154→lane-frontend-typing（`lane/C-1216-1154-read-dependency` @ `e31910f1e4`，树 fn-values-r2；已放行做 (i)-(iv)：draft carryWaitEdge/droppedWaitEdges、chainPlaceOf 不把 InlinedBody 当 place、splice 纯体后继交接、删 rewrite.cpp/engine 兜底；5 plans(74) + prl 2 例 20×）；1193 未绑（pin 批 64：`055f324e78`，底 `a526bc7391`，需换底后交回/重读）；1156/862/1121 没人做。
- **等待**：1154 阶段进度/终读；1193 换底；批 64 等重启/00:40。


## 2026-12-31 00:32 协调者（重启交接更新；接 00:04 快照，若重启照此续）
- **411 已发布**：develop=`7aa359a68b`、tag `promotion/411`、record 枝 `record/promotion-411-7aa359a68bc6`（record `d2a2fca168c4` + durations `38cad6f4c9c6`）、records 落 integration `b4cf26cafeb5`；3 条 new red 由 12-30 卡表认领（`autodiff.int_array_state_last.{nvm,fvm}`→C-1216-1260、`registry.no_env_switches`→C-1216-1259）；发布后 daily-all 记 `not due`（记录 1.2 h < 20 h，没白跑）。
- **12-30 daily-all 记录**：`2026-12-30-daily-all-84e3abcefc`（reds 58 行 = reds.txt 58/58；较 12-29 的 60 行新增 8、转绿 10；落 `6c831874021d`）；C-1216-1258 已关；8 条新慢红复核卡 C-1216-1264（tools，lane-rule-engine-b：安静宿主点名复跑，分 load 噪声/真红、核已有卡）。
- **现尖（docs 批后）**：`cd62cd5d47` = `b4cf26cafe` + 1262/1263/1265/1266 四卡（**没有 12-31 promotion-reds-cards.tsv**；411 起算用 `promotion/411` 与 12-30 卡表）。
- **新卡与派工**：C-1216-1261→lane-loop-delivery（T 上 4 页文档片段编译 Invariant Violation；**根因=1248-P1 `0221fcacd8`**，`builder_support.h(236) linkNodes`；等 kernel-tidy 核 P2a 是否已修，不混 1260）；C-1216-1260→lane-moved-witness（1177 `4a57b807ae`/`b49e86a7ac` 后 autodiff 两条 new red；先判期望更新/回归）；C-1216-1259→lane-exec-unify（去 `test/passes/test/plan_refs.cpp` 的 `CAMEL_PLAN_ROWS` env 读，不动 LEDGER）；**C-1216-1262 / C-1216-1263→lane-p6-audit**（D-1231-2：先一类一笔 1262，再四 1263，排 C-1216-1218 前；先收尾 1233 交回；只动 `slot_rows.cpp`/`slot_check.cpp`，fuse 写后端不重文件）；C-1216-1265（module-cache）/C-1216-1266（defects）排队等空位；C-1216-1264→lane-rule-engine-b。
- **批 64 待起**（等重启或 00:40）：pin = C-1216-1257 `351970ad53`（lane/C-1216-1257-stdlib-example）、C-1216-1252 `f775dd6835`（lane/C-1216-1252-subscript-element-type）、C-1216-1241 `07ad971f3a`（lane/C-1216-1241-opt-reds）、C-1216-1248-P2a `9149a3bd7a`（lane/C-1216-1248-compile-path-p2a）、C-1216-1214 `bed5985d88`（lane/C-1216-1214-with-args-enter）、C-1216-1249 `772aa04d30`（lane/C-1216-1249-header-stage3，已换底到 `6c83`，待交回确认）、C-1216-1220 `e902bc4612`（lane/C-1216-1220-cache-loaders，待交回）。P3 `c7e7a3d99d` 等 P2a 落点再换底；1154 仍 WIP1 `0f748e1288`（已催继续 iii）。
- 进行中：1233（p6）、850-② step2（graph-fuse，已催继续、边做边提交）、1250（prl-each）、1251（call-record）、1255（fmt）、1225（stream-s3-fuse）、1249/1220 交回在途。
- 本地已合 develop 的枝清掉 30 条（merged 9 ≤ 20）；CI run 52782055380 linux-x64、win-x64 两腿红，红名归属待 merge-seat-2 抓。

## 2026-12-31T05:34+08:00 C-1216-1154 交回（D-1231-41(3)，05:30 停手；C/B 未消、不合、不登记已知红）
- 枝 `lane/C-1216-1154-read-dependency`@ WIP `3cc4a2c0c7`（相对 `2e25bf4213` 4 文件：`chain_place.cpp` 判官收口 +13、`draft.cpp` `appendWait` 只写 ReadOnWrite、`resources.cpp` −31 转调 facts、`engine.cpp` 收回 123 行与 `6e279c412a` 逐字同）；`draft_inline.cpp` 整回 07ad → 23→39 红 → **本枝拼接承重、不能整段回退**；11 plan×4 后端 535 条 = **511 / 23 / 1 SKIP**；32 NEW 剩 20（A `budget_bound` 2、B `fold_keeps_recursion_arm_effect` 4、C 13、D 3）+`fs_copies_order` 表内已知红；**C 根因**：手换位/擦除时 ReadOnWrite 读者的等待未改指（`takeStatementPlace` :2332 / `handChainPlaceTo` :2159 排除读者、`eraseNode` :2461 只带被删节点自己的等待、`closeChainOver` 承诺的改指无代码；07ad 基线 `setSyncInputs(user,{place.exit})`），最小修法已写明未做；冲突段 `draft_inline.cpp` `resolvePlaceForks` 2583-2680 / `spliceChainAnchor` 2191 / bodyTail 3419 / placeUsers 3647；三选项交决策者（默认保枝 `3cc4a2c0c7`、下窗口改 C 组、rebase 后对 416 表重算）。

## 2026-12-31T09:31+08:00 1154 进展
- B 例 `fold_keeps_recursion_arm_effect.opt` 红根因 `draft.cpp` `closeChainOver` 丢不可比前驱；修法（appendWait 余者）已批；枝 `f708305383` 有改动；C 组（239）→其余 B→`-Changed` fast 对 421→换底 `4d898316cd`。

## 2026-12-31T09:45+08:00 1154 p2 读数与判
- 1154（lane-frontend-typing，枝 `lane/C-1216-1154-read-dependency` @ `003603ae2f`，5 笔待整理）：本步 closeChainOver 前驱 appendWait、redirectWaitsOver 只跟随者不改 sync、清调试、ast_hashes 补 `inline_writes_two_resources.cml` 1 行；p2（run `093702_17416_pcak`，12 计划 1351：1348/3/0）红 = `custom_rule.simplified.nvm`（cycle 34←31←28←37←34）+ `defun.effect_place_after_inline_plain.opt`（println 3 与 node 21 无序）+ `loop_grad_zero_rounds`（表内旧红）；B/C/faults/generic/screens 等全绿；A/D 归属探针未跑成（base checkout dirty 23 文件未 `-AllowDirty`）。
- 判（09:39）：不带着新红交回；余 2 红在提交 2–4 间二分修掉（涉设计判断就停报）；A/D 在旧底 `6e27` 逐例判归属（本枝引入则修）；ast_hashes 行按规则 29 单列并证明旧底即缺；修完整理 1–2 笔、换底、全量 `-Changed` 对 421/422。

## 2026-12-31T10:00+08:00 报点（02:00 UTC）
- 1154：p2 余 2 红在提交 2–4 间二分修；A/D 归属探针改 `-AllowDirty` 重跑；`ast_hashes` 行按规则 29 单列旧底证据；完事整理 1–2 笔 + 换底 `ae04ab8efa` + 全量 `-Changed`。

## 2026-12-31T11:50+08:00 1193 旧枝按四问判（插件报等 12.1 h 超限）：不排批、不删枝、不换底；挂起等换底重读
- 枝 `lane/C-1216-1193-range-round-memory` @ `055f324e78`（2 笔 `e38c0dccd3`+`055f324e78`；底 `a526bc7391`，落后现尖 `559236fcc3` 441 笔；末笔 12-30 23:19，已等 12.1 h）。
- ① **交付齐**：12-30 交回并 pin 批 64（批未起）；`-Changed -ChangedBase a526bc7391` 对 **410 表** 10779/10681/38/56、**NEW 0**；34 文件 +547/−159；新例 `static_call_round_limit`/`static_expansion_known_call_folds`/`static_expansion_known_call_round_limit`/`static_loop_round_limit` 与 `round_budget.error/default`、`macro_rounds.option/refused` 等；AST 6 行；树净。
- ② **今天尖上不取代**：`roundLimit` 与 4 个新例 **不在** `origin/integration`（`git grep` 0 命中；`static_expansion.plan.toml` 无这些名）；`rangeRoundValues` 在尖 7 处（基上已有）。merge-tree 对 `559236fcc3` **干净**（树 `0ea9d52f29`）；但 34 个改动文件里 **14 个**尖上也动过（落后 441 笔）。
- ③ **卡仍要这形**：C-1216-1193 仍开（language 线）；`roundLimit` 迟走与轮数诊断仍是卡面 done 的「若涨满按判据修」。
- ④ **无可排批读数**：只有旧 410 表上的 NEW 0；对 423 表未量。
- **结论**：不排批、不删枝、不换底（照 812 旧枝先例）；挂起等车道换底到现尖 + 重读到 **423 表 NEW 0**（新例 AST 行/guards/traces/merge-tree 齐）再进批。**排位默认**：1329 落定回 1301；常跑 6 条里有人落定空位 → 1328 → 1256 → 1193。若决策者要它提前，插到 1328 前。

## 2026-12-31T12:05+08:00 D-1231-96：1193 交闲着的 merge-seat-2 换底+一次 -Changed（不改码）；NEW 0 单枝合入、有新红退回 defects 线
- 决策者：1193 不挂着等车道——代码写完、对尖无冲突，只差换底重读；让闲着的 merge-seat-2 做：换底到现尖、跑一次 `-Changed` 对 423 表，新红 0 就单枝合入；有新红再退回缺陷线；它不改代码、不占开发名额；堆 ≥26 等回落再起。以后交回未进批的枝，隔一轮发布测试还没合的都照此办（不攒到上百笔）。
- 已发 merge-seat-2：枝 `055f324e78`（2 笔，底 `a526bc7391`）rebase 到现尖（`07aee892fd` 或更新）；`-Changed -ChangedBase 48137c2859` 对 423 表一次；NEW 0 → `merge-batch --atomic --push` 单枝编译批；有新红不合、退回 defects 线；rebase 有冲突/要改码即停手。
- 现未合 `lane/*` 24 条核过（除 1286）：真正“已交回未合”只 1193；其余是在跑/让位（850/1269/1326/1256/1154/1301/1246）、同卡重做已合的旧枝遗留（1248-P2a/P3、1220-pre64、1288）、WIP/探针（1279×2、1265、1281、1225、1316、1248 三探针）。已告决策者。

## 2026-12-31T12:15+08:00 1154 新尖读数（未交回）：`-Changed` 10114/10054/31/29+25，31 红 = 423 表内 26 + NEW 5（2 timeout + 内联/边不变量）
- HEAD `21638da830`（`8de47debfe`+`21638da830`，2 笔），底 `976591b9aa`，树净、未推。
- **旧底 6e27 归属做不了**：`checkout 6e27 -- src` + 现 test 树编不过（test 用了之后才加的 `graph_refs.h`/`execPlanForScan`/`entryProgramAssembly`）。改测**新父底 `976591b9aa`**（`checkout 976591b9aa -- src test`，`-AllowDirty` 24 文件）：A/D 6 + 2 红 **8/8 全 PASS**（budget 5.67 s/4.91 s、entering 0.46 s、logical_branch 0.42 s、two_call_sites 0.37 s、stats_quantiles 1.04 s、custom_rule、defun）→ **stats_quantiles 在新尖已绿（ch1 旧 1 红消）、A/D 由 6 变 5；新尖 5 红均本枝引入**。
- **`-Changed`**（run `20261231_111705_46848_d5qy`，load 42）：10114 total / 10054 pass / 31 fail / 29 skip / 25 build-skip / 2 timeout（复跑仍超）。31 红 = **423 表内 26** + **NEW 5**（对 423 表 NEW=5，不是 0）。
- **5 新红**：① `opt.budget_bound.2048` ② `.4096`：`Pass 'std::opt growth_budget=2048' failed with an internal error: Runtime graph 'permute$spec0' breaks its edge invariants (6 violation(s)): sync edge 207 -> 122 ends on a node that is not a statement, a chain GATE, or the block's value (kind 11, data type '(int, int[])')`（6 条：207→122、200→182、260→242、387→302、380→362、440→422）；③ `consistency.entering.entering.fallback_chain.opt.nvm` timeout 60 s；④ `consistency.logical_branch.logical_branch.short_circuit.passes` timeout 40 s（底上均 <0.5 s，非负载）；⑤ `opt.camel_inline_order_edge.camel_inline.two_call_sites.order_edge_and_boundary`：`the graph holds 4 :io/println node(s), expected the two copies the two calls became`（main 2 个 println + 根图除 Function(main) 外多了 main 内联后的完整 body 又 2 个）。
- 车道正定位 two_call_sites（根图多 body）与 budget_bound（重定向后 sync 边落非 statement read 节点）；**5 条都要清到 NEW 0**；手边无未提交改动、可随时停。记：旧底归属改新父底已同意。

## 2026-12-31T13:20+08:00 开卡 C-1216-1330（块尾赋值语义冲突）；1329 不碰，按现 checker 记录修 builder（默认，已报决策者）
- 1329 探针发现：实现上块尾赋值交出所写值（`func f() => int { var n=0; n=n+1 }` 返回 1；if 臂同），与原则 3.5（`design-principles.cn.md:125`）及 `statements.cn.md:68,185`「赋值是语句、没有值；块的值是最后一条有值表达式的值」冲突（先于 1329 的全局语义）。按规格 `{n=n+1}` 体是 void → `xs->last` 编译期 `NoMatchingFunction`；按现实现是 `[1,2,3]`。
- 改它要动函数体/分支/循环体全局 → 超 1329 → **开 C-1216-1330**（language）：先裁语义（按规格改实现或按实践改规格），再在产生处一次改齐。1329 默认不动全局块尾赋值；已报决策者可推翻。

## 2026-12-31T13:35+08:00 D-1231-99：块尾赋值不用裁（规格早写死）→ 改实现；1330 排 1329 之后同车道；先数旧用法处数
- 决策者：① 1329 根因/修法都对（按 `declaredStates`），同枝修 stream 取 30（每轮值=体值，`n*10` 得 30）；流若动运行时状态格式先报范围、不自加字段。② 块尾赋值**不用再裁**：`statements.cn.md:68` 赋值没有值、`:185` 块的值是最后一条语句的值（不是有值表达式则 void）→ **1330 是实现没跟上，按规格改**：检查器在**产出块类型处**认赋值为 void，函数体/分支臂/循环体/lambda/sync 块同一条规则；`=> int` 末尾赋值用现有“返回类型不符”诊断并补提示“在末尾再写一次这个名字”；标准库与用例靠旧行为的一起改、旧期望逐条列。**1330 排 1329 之后、同一车道（lane-rule-engine-b）做**；**先报标准库/examples/test/docs 里块尾赋值当值用的处数**。③ 1329 用例不出现 `{ n=n+1 }` 当有值体（免得 1330 再改）；只用 `{n=n+1;n}` 与真 void `{n=n+1; println(n)}`。
- 卡 C-1216-1330 已改面（按规格改实现、五处块同规则、诊断提示、标准库/用例改写、旧期望逐条列、先报处数）；已转车道。

## 2026-12-31T13:45+08:00 1154 进展：5 新红全归 commit 1（read-waits 语义），commit 2 无关；三处定位方向已出
- lane-frontend-typing：在父底 `9765` 上 8/8 绿、commit-1 树上 5/5 仍红 → 5 新红全属 commit 1。① two_call_sites：base `std::opt` 后 root 只剩 main 内联体（无 Function(main)、main 图不可达被丢）；branch 后 root 多一个 `Function(main)` DATA 节点（无入出边）、main 图仍可达被保留 → println 4 个；base/branch `std::defunctionalize` 都不动该 CALL（types=0 values=0 calls=0），差在 `std::opt` inline 阶段对 callee 字面量的清除/可达性。② budget_bound：6 条 sync 边落非语句 OPER 读节点（122/182/242/302/362/422，类型 `(int, int[])`，步长 60）；疑 `prepareChainPlace` 对非语句/无 pred 替换返回 `{replacement,replacement}` 无 GATE、调用方 `setSyncInputs` 把 sync 写进普通读节点。③ 两超时（logical_branch 40 s、entering 60 s）均在 `std::opt` 路径、base 0.4 s；疑 inline/place 死循环或爆炸，待单跑 inline 阶段二分。下一步切回 HEAD 单次构建，`-RunCamel` 逐一定位后最小修；堆 27 即停。

## 2026-12-31T11:53+08:00 关卡 C-1216-1193（c88795f9dd）：落 c88795f9dd：1193 换底 f685f5e385 后单枝编译批（p1 0b0168fb28、p2 regen 99aac6f6d6）；-Changed -ChangedBase 48137c2859 fast 10935/10792/32（52 known），对 423 表 NEW 0；moved +4（4 个 static_* 新例）；guards/traces 0；develop 仍 538e21dc（423）；树净。

## 2026-12-31T14:00+08:00 关卡 C-1216-1193（c88795f9dd）：1193 换底后单枝编译批落地，卡关
- merge-seat-2（D-1231-96）：枝 `055f324e78`（2 笔，旧底 `a526bc7391`）在座位里纯 rebase 到 `07aee892fd` → **`f685f5e385`**（`7a4e26ab12`+`f685f5e385`），无冲突、未改代码、消息原文、34 文件 +547/−159 同、`range-diff` 两笔均 `=`。读数（run `20261231_113031_43304_oko5`，`-Changed -ChangedBase 48137c2859 -Build release`，fast 555 plans/10935 started，build 319.4 s）：`[SUMMARY] 10935/10792/32 fail/59 skip/41 build-skip/52 known`，**`[NEW] 0` 对 423 表**；AST 两例 PASS、`check-doc-links exit 0`；32 红全在 423 表（loop_gradient×4、block_body×3、onnx_loop_collect×4、graph_inline、autodiff_library_reverse×2 等）。批（11:46:10 起，尖 `07aee892fd`，merge-tree `a76ab442779d`）：merged 1 → `0b0168fb286e`、build 24.2 s（复用）、regen 42.2 s、total 208.4 s、pushed。
- **落点结构**：尖 **`c88795f9dd4b9355916bf79f754caf959c98398c`** = p1 `0b0168fb286e`（lane 合并：p1 `07aee892fd`、p2 `f685f5e385`、tree `a76ab442779d`）+ p2 `99aac6f6d6`（regen 提交，改 `docs/diagnostics.md` +12/−1、`camel-for-ai-diagnostics.md` +1/−1，ast_hashes 未改）；tree `7c976493364d`。`is-ancestor f685f5e385/0b0168fb28/07aee892fd` 均 rc=0；develop 仍 `538e21dc31`（423）。guards 无超、traces 0、moved `9227→9231`（+4：`compile.static_expansion/static_call_round_limit`、`static_expansion_known_call_folds`、`static_expansion_known_call_round_limit`、`static_loop_round_limit`）。seat 干净、未 install（未改宿主工具）。
- **卡 C-1216-1193 关**（`--commit c88795f9dd`，language）。merge-seat-1 已独立核落点。

## 2026-12-31T14:10+08:00 D-1231-100：1193 合入代码看过没问题；RangeRounds 的 Iterator/begin/end 没人用、`at` 越界悄悄返回 `to` → 下次动到时删迭代器、越界改断言，不另开卡
- 决策者看 1193 合入代码：没问题；只记：`RangeRounds` 的 `Iterator/begin/end` 没人用、`at` 越界时悄悄返回 `to` → **下次动到时**删迭代器、越界改成断言，**不另开卡**。

## 2026-12-31T14:10+08:00 1154 定位：two_call_sites 根因＝DCE 自身 rewrite 把 root 闭成输入环 → `recordCycleDroppedSession()` 丢整个 DCE session → 死 `Function(main)` 字面量没被扫
- lane-frontend-typing（树净 `21638da830`，2 笔未推，临时日志撤回）：① 环：图 `__root__` 在 `std::cxx::dce` 后 node 4=GATE：normIn[14] syncIn[14,7] orderIn[12,14] syncOut[12]（12=println）→ 4→12(sync) 与 12→4(order) 互指；`rewrite.cpp:819` `recordCycleDroppedSession()` 丢整个 DCE session（`-vv`：fold/cse 有 “N rewrite(s)”、dce 一行没有；budget_bound 有 7 行 dce）→ 死 `Function(main)` 字面量从未被扫（base `eraseNode+handOver` 会清掉）。修向：扫链门时对 order 前驱不补写出会成环的 wait / 换手后清指向已删门的 order 边（commit 1/2 的 `handChainPlaceTo`/`appendChainStatement`/`appendWait` 路径）。② budget_bound：`permute$spec0` 6 条 sync 边到非语句 OPER 读节点（122/182/242/302/362/422，步长 60，`(int,int[])`），写边方与 commit 端检查读数不一致，待插桩（暂不动手）。③ 两超时（logical_branch 40 s、entering 60 s）未定位、同属 `std::opt` inline/place 路径；base 0.4 s。新尖 `-Changed` 仍 NEW 5；不交回。
- 判：先落环那笔最小修（不改 `recordCycleDroppedSession` 带病跑；对齐 base `eraseNode+handOver` 清边），在 commit-1 树重跑 5 条看连带（budget_bound 与两超时很可能同源）；环修后仍红再定位，写边方/检查对不上先找谁写的边再定哪侧，不放松检查。堆 27 即停。

## 2026-12-31T14:35+08:00 1154：环修折进 commit-1（`f8fcb6ba9f`：C1 `64e8fc8465` 32 文件、C2 `f8fcb6ba9f` 7 文件），two_call_sites 绿；余 4 新红
- lane-frontend-typing：根因＝commit-1 重写 `chainEndAfter` 丢了 base 的 `followerHeader->kind != Gate` 过滤，把“等 pred 的 GATE”当链续点 → 12 的链输入写成 gate 4（本在 12 之后，order）→ DCE 闭成环丢 session → 死 `Function(main)` 字面量未扫；修＝恢复 Gate 过滤（保留新 `isChainFollowerOf || !readsWaitOnWrite` 分句）+注释。修后 5 条（同一验证树）：① two_call_sites **绿**（2 个 println、无 Function 字面量、无环）；② budget_bound.2048 **仍红**：internal error 原样（`permute$spec0`，6 边 207→122/200→182/…，目标 kind 11 `(int,int[])`）；③ budget_bound.4096 同源（未单跑）；④ entering.fallback_chain.opt.nvm **仍超时 60000 ms**（两次，共 131 s）；⑤ logical_branch.short_circuit.passes **仍超时 40000 ms**（共 109.8 s）。环不是这两类的因。
- budget_bound 方向：6 条都是「写→调用参数元组 Oper `(int,int[])`」的 sync 边；疑 `draft.appendWait` 的 ReadOnWrite 分支在元组 operator payload 未落地时（按“可能碰一切”读）写入，末尾检查 readings 完整后元组不读任何资源 → 报边非法；先找写边方（谁把参数元组当 user 交给 wait）再定哪侧错。两超时先 `std::cxx::inline std::opt std::nop` 与 `std::opt` 分离定阶段。
- 判：环修对；**基线换 424**（`2026-12-31-promotion-424-reds.tsv` 36 行），交回前换底到当前尖 `6a0d853799`；budget_bound 先找写边方并核读数收集是否漏元组成员（别放松检查）；两超时分阶段；清完 4 条再跑新尖全量。

## 2026-12-31T13:15+08:00 1154 段内交回（lane-frontend-typing，树净、未换底 424、未推）：余 4 新红；DCE 不收敛证据（每轮删 3 死门造 3 等价门）；budget_bound 写在 setSyncInputs/setChainInputs 换手；交 lane-graph-fuse 同槽接
- 两笔：C1 `64e8fc8465`「fix(kernel, compiler, opt): make a read wait on every earlier write it reads」（32 文件；kernel/draft 读-写等待与链位换手 handChainPlaceTo/closeChainOver/redirectWaitsOver/carryWaitEdge/keepThroughValue/replaceNode/eraseNode/setChainInputs/appendChainStatement、facts/chain_place、draft_inline、7 effects 新用例 + read_dependency/edges 计划与 ast 哈希；环修在此笔：`chainEndAfter` 恢复 `followerHeader != nullptr && kind != Gate` 过滤 + 保留 `isChainFollowerOf || !readsWaitOnWrite` 分句 + 注释）。C2 `f8fcb6ba9f`「fix(kernel, opt): carry a gone node's waits to every exit that took its place」（7 文件：redirectWaitsOver 多 exit、closeChainOver、inline 多出口、draft.h/draft.cpp/rewrite.cpp/两测试）。基 `976591b9aa`、枝 `lane/C-1216-1154-read-dependency`、树 `fn-values-r2`，**未换底**（origin/integration 现 `947a948168`）。
- two_call_sites 转绿原因：commit-1 重写 `chainEndAfter` 丢了 base 的 `followerHeader != nullptr && kind != Gate` 过滤 → 「等 pred 的 GATE」被当链续点 → println 12 链随 gate 4（4 本就 order 在 12 后）→ DCE 闭环 → `rewrite.cpp:819` 丢整个 DCE session → 死 `Function(main)` 字面量未扫；修后 DCE 正常、root 无 Function 字面量、2 个 println、2 gate。
- 余 4 新红（原样）：`opt.budget_bound budget_bound.2048`、`budget_bound.4096` = `Pass 'std::opt growth_budget=N' failed with an internal error: Runtime graph 'permute$spec0' breaks its edge invariants (6 violation(s))`（`sync edge X -> Y ends on a node that is not a statement, a chain GATE, or the block's value (kind 11, data type '(int, int[])')`）；`consistency.entering entering.fallback_chain.opt.nvm` = timeout 60000 ms（重跑仍超时，单跑两次共 131 s）；`consistency.logical_branch logical_branch.short_circuit.passes` = timeout 40000 ms（重跑仍超时，共 109.8 s）。修前 5 红，修后 ocs 绿、其余 4 未动。
- **DCE 不收敛证据**：`-vv fallback_chain.cml std::opt std::nop` → fold 178、cse 108，随后 300 s 无日志；独立 `std::cxx::fold cse algebra` 正常；ocs 临时环日志证 cse 后那段 pass 名 `std::cxx::dce`。临时 cap（单次 dceDraft 到 81 次删除即停）日志：每轮删 3 死 GATE 造 3 等价 GATE、id 无限增长，重复三元组 `k13 d-36 normIn[11] syncIn[11 10] syncOut[4]`、`k13 d-35 normIn[13] syncIn[13 12] syncOut[14]`、`k13 d-35 normIn[16] syncIn[16 15] syncOut[17]`；即 `keepThroughValue(G,kInvalid)` 造新门（无值用户）→ 下轮判死 → 再造（base 能停）。方向：死门无值用户时就地把 waits 交给 waiters，或 keepThroughValue 在源仍被别处读时不造新门，并加同形门重造保护；log `D:\Temp\fn-values-r2-1154-fbdce.log`。
- **budget_bound**：6 边 207→122、200→182、260→242、387→302、380→362、440→422；user=kind 11 `(int,int[])`（递归调用参数元组），dataIn=[模板 Data `(int,int[])`, Oper int, Oper int[]]；pred=kind 15 Bind `((int,int)[]` , `(int,int)[][])`（207,387）或 kind 11 `(int,int)`（200,260,380,440）；predSyncIn 含 kind 15/13；**不是** `appendWait` ReadOnWrite→Oper（打点 6 节点一次没触发）；写出方在 `setSyncInputs`/`setChainInputs` 换手路径（handChainPlaceTo/redirectWaitsOver/replaceNode chainTo/closeChainOver 或 inline 承接），下一步给 122/182/242/302/362/422 与 207/200/260/387/380/440 点 `setSyncInputs` 日志锁调用点；检查不放松、internal error 不改诊断。
- ⑤ 探针/日志全撤（status 空、rewrite.cpp/graph_edges.cpp/draft.cpp/generic.cpp 回 HEAD）；notes `D:\Temp\c1216-1154-notes.md`。未做：换底 424、对 424 表 `-Changed`、rule 29/30 复核（交回项：edges 用例 statement_two_preds_refused=0/taken=2、EDGES refused、ast_hashes +8 行；residual handChainPlaceTo 非门尾只取首 pred、redirectWaitsOver 非 Gate 只 later.front()）；consistency.faults 8 项未动。
- **交接**：lane-graph-fuse 接树 `fn-values-r2`/枝 `lane/C-1216-1154-read-dependency`（已派，先核 HEAD/status，换底到 `947a948168`，对 424 表读数；不增车道）。

## 2026-12-31T14:05+08:00 1154 进度（lane-graph-fuse）：换底 `a10218cdc5` 后整层出 1 新红 `para.wait :: wait.loop_direct.prl_t1.prl`（graph main 链分叉：编译期 env 表挂上前分叉检查把 Each 区段读等待当第二语句）→ 已修（`graph_edges.cpp#checkSyncChainForks` 仅 by-name call 的容忍扩为 `readingsComplete`+`mayReadResources`，两处→一处），该例绿；另修 budget_bound 根因（`inlineCallableInDraft` 的 `isBodyStatement` 把带 GATE sync 后继的纯值当语句）→ 5 提交已 rebase 到 `4f5f7dbf1b`（树净、merge-tree=HEAD tree），正在跑最终尖整层 `-Changed -ChangedBase 48137c2859 -Backends all`，随后重读 5 红交回；堆 27 令停时当前 HEAD 干净可停。

## 2026-12-31T14:15+08:00 1330 开工（lane-rule-engine-b；换底 `e7f53b8bd2`、枝 `lane/C-1216-1330-void-tail`、`prl-each`）：块尾赋值→void（检查器一处判、五处同一规则、edit/view 块不动）；`=> int` 尾赋值落 `BodyGivesNoValue`（0x234，非 ReturnTypeMismatch）+ help 提示“末尾再写一次名字”；builder 只读记录不加第二处判断；旧用法 5 臂+2 注释+2 lambda 丢值例+37 void 尾赋值核 UnusedAssignedValue；标准库/examples/docs 0；交回对 425 表 NEW 0、规则 29/30、树净不推。

## 2026-12-31T15:43+08:00 **P175 包形参放行，开 C-1216-1337**（D-1231-121/122；language）：规则包形参把 `opt.cml` 的 17 条 unfold 并成 1 条；设计在 fsh-dev 的 `docs/design/graph-editing/rules.cn.md` 第 2 节“包形参匹配一段实参”、`docs/reference/graph.cn.md` 3.1、`docs/design/optimizer/calls.cn.md` 第 2 节。现派一条 language 车道；第①步只读报改哪几处与净行数，之后不等点头接着做；与 1269 同碰求导变换，换底以先落为准。判据见卡。
## 2026-12-31T15:50+08:00 **P175 派 lane-pack-params；C-1216-1216 收窄为第一段并派 lane-fact-query**（D-1231-121/122/123）
- P175：`lane-pack-params`，树 `compile-path-s4`，枝 `lane/C-1216-1337-pack-parameters` @ `61b5711348`，task-16；第①步只读报改点与净行数后不等点头接着做。
- 1216 第一段（when 问事实）：`lane-fact-query`，树 `tangent-tuple`，枝 `lane/C-1216-1216-fact-queries` @ `61b5711348`，task-17；四内核遇草稿句柄抛 InvalidArgument；做法按句柄所在图回答、草稿/发布同一算法；commute 两段不同代码用 footprintsCommute；答不出=不知道，规则不施加、遍不失败。1216 原伞卡收窄为第一段；后续各段（二体形参/where 语法/类型/Match 形状，三区域匹配与放回，四定义/匹配处检查，五 loop/连续语句/收集/条件，六 opt.cml 改规则）各另开卡。
## 2026-12-31T16:49+08:00 关卡 C-1216-1330（0c485ffa81）：已落 0c485ffa81（第四批 p1=6ac606 p2=366da7fe）；6 命名计划 124/124 四后端、NEW 0；慢层 2 红 catalog.coverage_zero/pinned_coverage 为 base 继承（不在 fast 表）；AST 6749/0 stale；规则 29 三项说明、30 单判断；卡关。

## 2026-12-31T16:49+08:00 关卡 C-1216-1154（0c485ffa81）：已落 0c485ffa81（第四批 p2=366da7fe）；18 计划 496/496、慢 20/20；-Changed 10177/26 红全在 426、NEW 0；规则 29 一条放宽（statement_two_preds_refused 1→0，fork 仍拒）；DSE 残余（overwriting 无第二调用方、仅单判断+注释）已知；卡关。

## 2026-12-31T17:50+08:00 **1283 派空槽（D-138）；1216 -Changed 9052 更正；1342/1343 归 defects、1284 不裁用例（D-141）**
- 1283（慢层老红 S4 ONNX 导出 7 条）派 lane-refcount-c1b（task-28）：树 `free-recorded` 现枝 1332 @`f54972a273` 留着，切 `lane/C-1216-1283-onnx-export` 从 `44f539184de` 起（现尖 `65818f32aa` 换底）；**分类先报一句**：`is_empty_arr`/`last_arr` 补 lowering（export_array_fold、ort_library_gradient、for_collect、for_collect_static）；`for_while_collect` 修 exporter tuple scan 列数/槽数后按数组 loop 转绿；`while_collect`/`forward_collect` 的 `->last` 经 collect 把 stream 当循环 state，ONNX Loop 只携带 tensor/scalar/tuple/struct，按规格点名拒绝；报后继续；1332 等 850；P183 不接。
- 1216（lane-fact-query）：更正——整树快层 11038（1286 交回）；本次 `-Changed` 9052/413 plan 不是整层，D-126 未触发；此前按“整层”取消的 exit 10 不作读数；重跑 `-Changed -ChangedBase 0c485`（9052 条）按卡 426 NEW 0；点名 graph_facts/rules fast+slow；交回发 seat-1（抄 seat-2）。D-142：合并不等 428。
- 1284 根因：`with_grad` 派生函数/闭包缺资源子句→`any unknown`→section_train 提交检查拒（不是 fs 顺序）；D-141 裁：不裁用例、就在 1284 修实现，在造签名处写源函数资源（反向闭包只列真正访问的、重跑正向才有的写不算），不在提交检查放宽、不逐派生函数补；pullback 与 jvp 两边超过一处停下报形状；判据原用例整份绿 + 新最小例（源函数 `uses var console`→with_grad 签名含它）四后端一致。1345 卡/任务已删折进 1284。
- 1342 blocks→原 1330 车道（改用例 same_var 收 `(var v:int)=>void`、v 仍 +10、不动检查器）；1343 callback→1340 车道（最急、与 1340 同笔、先于两处；先 6ac606/0c485 两安装、仅 std::opt、逐遍找丢边、不许去 overwriting）；1344→1339 车道。已向 1154/1330 车道问 -Changed 三计划选测。1337（P175）照旧。

## 2026-12-31T17:55+08:00 **D-143：1283 while_collect/forward_collect 要导出、不许按名拒；1216 换底 65818f 在跑**
- D-143（1283）：前五条同意（is_empty_arr/last_arr 补 lowering；for_while_collect 修 exporter 数组循环）；**while_collect 与 forward_collect 不许按名拒，要导出**——规格 `scheduling.cn.md` 导出那行：循环写成 Loop、收集输出是 scan 输出，这两例原来就这么导出并在 ONNX Runtime 比过数（forward_collect 是论文主例）。做法：导出时只被 `last` 读的序列读 Loop 末态输出、不为它造状态；状态里逐轮 append 的数组照旧 scan 输出；for+while 与只有 while 同一条路；识别“只被 last 读”复用执行计划/优化现成回答。零轮：Camel 空序列 last 是故障、Loop 末态是初值——先报 for_while_collect 零轮导出的模型给什么；给不出故障写进该用例 desc 与导出文档已知差别。判据：7 条全绿，含 ort_while_collect 与 ort_forward_collect 两份比数。卡面已改。
- 1216（lane-fact-query）：换底 `65818f32aa`→新尖 `ce58845457`，range-diff 1:1（21→23 文件仅生成物/文档随旧基），树净；`draft_effects_refused`→`draft_four_facts` 在 `test/selection/moved-entries.json` 记 derived move、`rules.when_commute` 新 added（免晋级误读 1 removed+2 added）；新基 Release 构建中，之后重录/生成、终尖 -Changed（base 65818f32）与 slow/AST，交回发 seat-1（抄 seat-2）。

## 2026-12-31T18:40+08:00 D-1231-149：删 view（1352）→图编辑差额（1353）；均排 1246 收尾（1351）后
- 开卡：language C-1216-1352（删 view：先交清单，接不住的先报决策者、不自加写法；.cml view 块 0、四后端同绿、净行数为负）、C-1216-1353（对现行规格交图编辑差额清单再分段）。lane-nvm-residual 先做 1351（D-152），再做 1352/1353。
- 只读预备（lane-nvm-residual）：160 个含 view 块用例中 133 个 view-only、27 个 edit/view 混合；view-only 大头 modules/rules/*（借 view 读图）、compile/edit_view* 约 20；graph.cml 已有 name/size/recursive/sequence_use/effects 的 ::<F> 事实读法，但 nodes(g)/graphs(g)/inputs(n) 等要 Graph 句柄的读法没有 ::<F> 形式（view d = f { } 是“把函数当 Graph 读”的唯一入口，graph_function/reads.cml、graph_facts.cml 这样用）→ 三类去向须在清单里定：改 ::<F> 事实函数、移到 edit/规则、纯测 view 语义/报错的删或改拒绝。
- 1283/1337/1216 交回读数底旧：车道换底到 e119a924bc（代码尖）/1fe9 重读，批十一再入（D-151/D-153）。

## 2026-12-31T18:48+08:00 1283 换底重读绿（dcbe331c54）；入批十一
- 1283 rebase 87e47fc8d8 → `dcbe331c54`（基 1fe9609b58d，range-diff 1:=1:，树净；现尖 6cf46a 只多 internal 记录）；merge-tree vs 1fe9 rc=0（树 c469a418）。
- 新底读数：onnx_loop_collect -Tier all 10/10（run 20261231_184120_23008_ypim，含 while_ort/forward_main.ort）；onnx 点名 slow 7/7（run 20261231_184159_40680_86j9）；-Changed 2970/1370/3/1597 NEW 0（3 红均 427 TSV：block_scheduler.the_block_answers_through_a_scheduler、block_identity.a_body_names_its_content、onnx.export_each_if；unwrap 新底已绿；选 103 计划非整层）；AST 2/2（run 20261231_184240_17152_ovw2）、ast-hashes 两行不变（d6e0a2ec36ce2291 for_while_collect、47ec9212291ceff7 ort_while_collect）；guards 0（internal 84396 行/294 文件；operator URI 143 at baseline）、doc-links exit 0、traces 1 commit/1 read/0 unread；规则 29/30 同前次、无新增期望改动。旧底 87e47fc8 读数作废。
- 入批十一（seat-2 备）；1332 仍等 850；P183 未接。

## 2026-12-31T18:47+08:00 1337 换底重读绿（c7ad5922b5）；入批十一；16 底红只剩 1343
- 1337 rebase 54145a534b → `c7ad5922b543751a284ca5e9a677bb15bcff1372`（基 1fe9，range-diff 1:=1:，树净；1fe9..HEAD 33 文件 +1047/−221 只本题文件）；merge-tree vs 6cf46a rc=0；旧底读数作废。
- 新底读数 A（run 20261231_183217_34324_8trf）：点名 3 计划 fast 186/168/0/18（jit,nvm,prl skip）exit 0、reds 0；checks 4/4；camel_inline 16/16 + 4 条 rules.pack_* + ast_record_changed PASS；AST 6767 0 stale；provenance c7ad5922b5 clean。
- B（run 20261231_184244_21664_rlsq，decorators+effects_syntax+unwrap，-Backends all）：222/214/8，8 红全 1343（callback 两例×四后端）；**1342 blocks×4、1344 unwrap×4 已 PASS**（unwrap 38 条全 PASS）→ 16 底红只剩 1343 8 条。guards 0/0/0/0（internal 84396 行）、traces 0、links 54、grammar/catalog 绿、diff-check rc=0；无 cancelled/未跑完 run。
- 入批十一（seat-2 备）；-Changed 6841/6950 整层归 427 判据保留说明。

## 2026-12-31T18:53+08:00 关卡 C-1216-1340（01e557730c）：批十 01e557730c 落（d52ddad3ac 同笔）：资源读写两处（builder_resources.cpp 81 行）+ 两最小用例，四后端绿；未改 overwriting 声明

## 2026-12-31T19:08+08:00 1156 的 uses * 例由 lane-graph-fuse 补完交回（D-156）
- 1156（P145 exit 声明为写每一个资源；uses 收 *）剩「uses * 只读全资源读写顺序例 old new」一项：按 D-1231-156 由 lane-graph-fuse（这批文件的作者）先补完交回（枝 lane/C-1216-1156-uses-star，树 fn-values-r2，基 e9cd），再做 1354。

## 2026-12-31T19:22+08:00 D-1231-158：1352 八点裁定（describe/same/乙，三笔）；1352 卡面改写；笔一起
- 决策者：根子不是缺八个事实，是缺一个口——块外要遍历整张图时没有东西可用。补设计（graph.cn.md 5.3、edit.cn.md 第 4、5 节，随 fsh-dev 推）：甲 describe(f) 把可达的图一次交成普通数据、节点下标互指、不带身份；analysis.parallelism 改从 describe 取；乙 edit 块什么都没改就交回原函数，不检查、不重编、不出新版本。
- ① stdlib 不补预检查事实：has_dead/has_sequence_reads/warn_unreplaceable/fuse_round 预查全删、直接开块靠乙；same_function 换成 same(f,g) 原生实现。② explain/why_not 交回报告、块外可用（下标与源码位置指节点）；matches 只在块里；rule_of/tag_graphs 改读 describe 的 tags 与规则名；创建编号/名字/源码位置归 spelling，另给 uses spelling 的函数与 describe 节点同序对齐、字段只取测试真用到的。③ D1 141 改读 describe，不搬进 edit（块里不许有块外效应）；先写一份测试共用小工具。④ C 20 删；names 留；不加 view 专用诊断；edit d=f 的旧拼写专用报错也删（按普通语法错误报缺 from）。⑤ 两条无产出者诊断删、HandleOutsideBlock 留。⑥ 文档示例能用 describe 说清的改、讲节点操作的写 edit。⑦ 基准生成模板删 view 路由、加 describe 路由（新名字、不冒充旧口径）；benchmarks/cc/readings 下的程序与读数不动。⑧ graph_of 等随删。
- 三笔各自可合：一=乙+describe+same（单测四后端；不碰单位图、不等 1351；lane-fact-query 现在起）；二=stdlib 与测试改写、删预查；三=删 view 的语法到诊断。describe 逐节点只在一次原生调用里走一遍图，不许每个字段回查一次；字段接不住某测试先报、不自己加字段。1352 卡面按三笔改写（do 199/done 103）；language next 更新。lane-fact-query 已起笔一（枝从 e9cd，树 tidy-775），并告知 base 上的 1356 库红不算笔一。

## 2026-12-31T19:30+08:00 1216 旧底 -Changed 作废（146 NEW 全 1356 族）；1352 笔一起
- lane-fact-query 1216 -Changed（尖 8367ac3773、-ChangedBase 01e557730c、release jobs 8、读数 20261231_185744_10192_mmn9）：9090 例 / 166 fail / NEW 146 / 非 NEW 20（原红表，含 graph_read_facts.pure_function_reads_graph、a_function_nodes_refusal_reads_the_clause_of_the_body_it_names、autodiff.two_loops 等）；146 NEW 全是 1356 形状（analysis::rounds_by/opt::fold_sequence_reader edge invariant 及 tiles/tags/log 下游），1216 自测 graph_facts.draft_four_facts 也因同源红、rules.when_commute 过。本基得不到“20 红 NEW 0”→旧底读数作废、不交回；1356 落点后重跑 1216 的 -Changed + AST/Generate/guards/traces 再交回。
- 1352 笔一：lane-fact-query 已换到 `lane/C-1216-1352-delete-view` 基 03c81f4920（tidy-775；dev/1352 绑定回正）；先做乙+describe+same、单测四后端；1356 库红在读数里注明不算笔一。

## 2026-12-31T19:49+08:00 旧 52 单位口径更正：para 已删，现 51（46 flat + 5 rulesets）；lane-fmt ④ 按 51
- internal/reports/2026-12-25-module-cache-readings.cn.md:10 写“标准库单位 53 个，rulesets.probe_batch 不参与（分母 52）”，统计时 para 在；c9733715dc2 删 para 后现 52=46 flat+6 rulesets，排除 probe_batch=51。已在该页加 2026-12-31 注；defects history:92 的 53 单位名单含 para（历史原文不改）。lane-fmt ④ 冷编译按 51 报并在交回点名这两处；其两修提交 11a838b9e6（0d4992357b 上，8 文件 +532/−543 净 −11），constas/match 点跑 0 红（run 20261231_193443_30792_glih），换底等 T。

## 2026-12-31T19:57+08:00 C-1216-1353 图编辑其余差额清单已交（16 项/四档）；不落仓库，转决策者裁
- lane-pack-params（只读取证，未改仓库/未切枝/未编译；基线 origin/integration@03c81f4920，工作树 e758146759=d07197d321+1337；1352/D-158 已裁项不重复、1337 包形参按在途不列）：报告 `D:\Temp\c1353-graph-edit-gaps.md`（27.4 KB，按“规格/现状/差额/接不接得住”）。16 项四档：
  - A 接不住/先裁（10）：G1 体形参 body/where（3.6 全节；3.1/3.7.2/3.9 引用）解析/AST/类型检查/匹配器/效应全无、RuleFieldKind 只有 Value/Const/Function、零测试；G2 对函数值 match（3.7.2 全节）pattern 无 func 形、零实现测试（lift_lr 例子不能编译）；G3 匿名规则 rule (x:T){...}（3.1 行 128）无表达式形式零测试；G4 程序级事实+四遍写成 Camel（11.2 第5条/4.2）：无 calls/same_const、devirtualize/defunctionalize/specialize 仍 native C++（std.cml:70/455/459）、Camel 只有 inline、同一不动点分析只在 C++；G5 equate、G6 replace_input（内核有 GraphDraft::replaceInput draft.h:1385，薄包装）；G7 d.exit/d.ports+块头带新签名（字段访问全无；add_param 测试自述另一半无人写；带型块头 => T 有但不承担新签名）；G8 writings 读函数（edit 5:74；reference 5.3 describe 没它 → 归 1352 还是 1353 请裁）；G9 std::opt 的 rules: 参数（std.cml:246-264 只有 safe_fp/growth_budget/constant_budget/check_screens/settle_runs；opt::optimize 有 rules 且测试全，但 std::opt 源码/命令行两种写法都不通，params.h:33-37 自承）；G10 call(d, log, [a])（edit 3:52 现行 5.2 算子表无 call、代码无；design 页摘录不编译）。
  - B 明确缺可排期（3）：G11 within<pred,t>（3.2 表；stdlib-system:539）；G12 算子性质五查询 commutative/associative/identity/distributes/elementwise（3.8:263；引擎侧有 BinaryLaw 性质）；G13 f<w> 部分应用匹配（3.7.4；GIR 规则编译无 Bind 模式分支，标待实测）。
  - C 口径待裁（2）：G14 shipped 构建对 graph-module-only Camel 遍跳过两项提交检查（pass.cpp:2525-2546、base.h:92-105）vs 5.4/edit 4“没有跳过检查的模式”；G15 edit 5/原则 11.3“用证明过的规则做的改写不带 uses graph” vs rewrite/saturate/extract/run 声明带 uses graph。G16 库交出的可写句柄：机制有、无库实例、未验证，不列差额。
  - D 对账已实现清单（§4）、1352/D-158 排除清单（§5）。需裁集中 G1/G2（一段还是两段、是否暂缓）、G4（是否本轮、怎么分段）、G5–G8 归属与语法面。报告未落仓库、已转决策者（路径+要点）。1353 卡开着等你裁后分段；lane-pack-params 绑定已改回 1337，等 T rebase+快重读。

## 2026-12-31T20:00+08:00 D-1231-164：1353 十五项分四处裁定；第一笔现在起（lane-pack-params，新枝）
- 一、**1353 第一笔（现在做；薄层、不碰规则语法）**：G6 `replace_input`；G7 `d.exit`、`d.ports`、块头 `=>` 类型；G8 `writings`、`same` 归这里、**只在块里用**；G5 `equate` 走 saturate 已有的写法附加表、不另存一份；**G15** `rewrite`/`saturate`/`extract` **去掉 `uses graph`**（规则契约两边相等、交回函数行为不变；`run`/`explain`/`why_not`/带函数的 `check` 留着——它们交出报告；规格已写明）；**G14 并入第一笔**：先写一例——发布构建里一个 Camel 遍 inline 出超出声明的访问；提交已拦下 → 把遍边界那项连同 `commitChecksEnabled` 开关一起删；没拦下 → 在提交里补上、开关照删。
- 二、**1353 第二笔**：G9 `std::opt` 的 `rules` 参数两种写法都通（缺陷、先做）；G11 `within`；G12 五个性质查询（读引擎侧已有的那份性质、不另列表）；G13 先写一例实测，不通就并到第三处。
- 三、**P182**：G1、G3（和没通的 G13）归 P182，1337 落地后放行；都改规则声明与 Match，分开做会撞。四、**G2、G4** 排在区域匹配与放回之后，决策者另进任务池，现在不做。
- 口径：**G10 不加 `call`**（`inline(a, func (x) { log(x) }, a)` 在草稿里造出这次调用，设计页示例决策者已改）；G14 读码结论：提交检查在每种构建里都做，按构建关掉的是遍边界上另一项，其理由“只用图模块的遍造不出带访问的节点”不成立（inline 带 println 的函数就造得出）；G15 规格已写。慢层八条已有卡，按现次序排、不另派。
- 已派 lane-pack-params：从当前尖 03c81f4920 起 1353 新枝（名以 1353 开头）在 compile-path-s4，自绑 1353；1337 枝原处留、等 T 再 rebase。1353 卡 do/done 按两笔改写（199/125）。交回各笔交 seat-2 抄 lead。

## 2026-12-31T20:01+08:00 D-1231-165：NodeFact 字段改名 type→value_type、sync→waits（order 不变）；不用动态键、不加关键字转义
- 决策者：describe 两字段名写错，改名——`value_type`（原 type）、`waits`（原 sync，它要等的那些节点下标），`order` 不变；语言不加关键字转义；规格页（graph.cn.md 5.3）他改；原生注册同名改掉，笔二按新名写。已告 lane-fact-query：改原生注册字段名、笔一测试回点读 `n.value_type`/`n.waits`、文档旧名顺手改；继续覆盖/commit；1216 重读等 T。

## 2026-12-31T20:36+08:00 1352 笔一交回（milestone）@d2bcdab604：乙+describe+same；字段改名 value_type/waits；graph_describe 12/12
- lane-fact-query：枝 `lane/C-1216-1352-delete-view` 尖 **`d2bcdab604568de12f89786f4c1dbb65e93e3bc5`**（底 T `9da9f85ca2`，rebase 干净、range-diff 1:1，树净；9 文件 +760/−1）。原生 `NodeFact` 字段按 D-165 改名 `value_type`/`waits`，测试点读新名（去掉动态键绕法）。新计划 `test/plans/feat/modules/graph_describe.plan.toml` 12/12 pass（nvm/fvm/jit/prl 全，run `20261231_202053_39364_o8ua`）；focused graph_function/graph_facts/graph_read_facts/graph_edits 53/54——唯一红 `graph_read_facts.pure_function_reads_graph` 为旧红（03c81 与 T 同红，非 1356、非本笔）；五个旧底 1356 族红在 T 上已消。AST `frontend.ast_record_changed` PASS（6767 行，+4/−1，净 +3）；traces 0；guards exit 0（旧报告项 `check-edge-kind-layer 2 above baseline 0`，diff 无 edge-kind 查询）；`docs/stdlib-reference.md` 的新 describe/same 声明留给 host 在合并批 `-Generate` 重生成（已告 seat-2）。未跑 `-Changed`（笔一非整卡）。**下一步**：1216 在 T 重跑（枝 `6a08a5d67a`）交回；随后笔二（std 删五预查、`same_function`→`same`、`parallelism`→`describe`、141 处读 describe）、笔三。笔一可单独入批十二。

## 2026-12-31T20:52+08:00 1216 T 上重读交回 @6a08a5d67a（-Changed 9094=9045/20/29、NEW 0；AST 6766/0）→ 批十三
- lane-fact-query：枝 `lane/C-1216-1216-fact-queries` @ **`6a08a5d67a`**（基 T `9da9f85ca2`；`8367ac3773`→`6a08a5d67a` 换底、range-diff 1:1；24 文件 +494/−232；树净未推）。
- `-Changed -Backends all` run `20261231_203216_42768_653y`：**total 9094 / pass 9045 / fail 20 / skip 29 / skipped by build 24**，`[NEW] 0` vs 427（0 owned by a standing card），exit 1 因 20 旧红；provenance `6a08a5d67a… sha256 37f56e333823`；四后端都跑（nvm 1839、fvm 1448、jit 1035、prl 1016；`rules.when_on_every_backend` 4/4）；目标例 `draft_four_facts`、`rules.when_commute` 过。20 红全旧：`graph_read_facts.pure_function_reads_graph`（T 与 03c81 同红）、`open_shape_loop_round_counts`×2、`autodiff.two_loops`×2、`loop_collect_*`、ONNX export、runtime blocks、`camel_inline.fs_copies_order` 等。
- AST：只读 `[PASS] frontend.ast_record_changed`（run `20261231_202934_34200_4spg`）；tip 上重录 `6766 lines, 0 added and 0 removed`、AST_UPDATE_EXIT 0、树净未改提交；guards 0；traces 0（commits 0 traces）。
- 下一步：笔二在新枝上叠 1352 笔一尖 `d2bcdab604`，然后笔三。**1216 入批十三**。

## 2026-12-31T20:58+08:00 1352 笔一被 guard 拦（read.cpp:2153/2154 edge-kind 读越层）；批十二剔除待修
- 批十二第一趟（20:41）合并树 `0214b88afc`：`check-edge-kind-layer` 0→2，`src/stdlib/graph/read.cpp:2153 syncInputsOf`、`:2154 orderInputsOf` 两条 “read outside the semantic layer”；基 `9a31304a87` 为 0 → 笔一新引入（交回页里 “guards overage pre-existing” 是误读）。批十二剔除 1352 笔一待修（否则该批全退）。
- 已告 lane-fact-query：① 两处 edge-kind 调用改回语义层（不绕 guard、不改基线）；② 本地 guards 到 0 above baseline，重跑 -Changed（快层对 427）与 AST/traces；③ 换底到届时尖重读后交回；**笔二不叠**、等笔一落点后从新尖起。
- 1352 卡仍开（笔一/二/三）；1216（`6a08a5d67a`）已入 20:50 重起的批十二。

## 2026-12-31T21:02+08:00 1283 换底重读交回 @75c230f1df（ONNX 7/7、loop_collect 10/10、-Changed NEW 0）→ 批十三
- lane-refcount-c1b：枝 `lane/C-1216-1283-onnx-export` @ **`75c230f1df`**（基 `9a31304a87`=430 记录尖；range-diff `1:=1:`；11 文件 +330/−50；树净未推；merge-tree vs `9a31304a87` rc=0 树 `547310a3b4`）。
- 读数：点名 onnx slow 7 run `20261231_204612_46640_lwp9` **7/7 pass**（export_array_fold, ort_array_fold, ort_library_gradient, export_loop_for, export_loop_cond, ort_loop_values, ort_struct_loop）；`onnx_loop_collect` 10/10 run `20261231_203928_29612_1djl`（含 loop_collect_while_ort、loop_collect_forward_main.ort）；`-Changed` run `20261231_204023_48028_qj9a`（base 9a31304a87，对 430）：**2970 total / 1370 pass / 3 fail / 1597 skip，`[NEW] 0`**，3 红均 430 TSV 既有（export_each_if、runtime.block_identity.a_body_names_its_content、runtime.block_scheduler.the_block_answers_through_a_scheduler）；RUN_EXIT=1 为旧红。AST 6764/0；guards 0；traces 1 笔 0 trace；doc-links 0；树净。
- `-Tier slow` 39 条另见 6 条本卡不点的旧慢红（gated/pass_bytes_same 已在 T 基复现；ort_each_if 为 export_each_if 连带；ort_core_slice 既有），不影响目标 7 条与 NEW 0。规则 29/30 无新增。**入批十三**；c1b 随即起 1358（枝 `lane/C-1216-1358-untyped-struct` @ `55c2d6bf4c`）。

## 2026-12-31T21:06+08:00 1353 第一笔进展 @f6a6bc0450（G15/G6/G5/G8 已落，graph_edits 15/15）；G5 带 runCommit 推 Tabled 一处改动待交回单列
- lane-pack-params：新枝 `lane/C-1216-1353-edit-layer` @ **`f6a6bc0450`**（底 `9da9f85ca2`，本地提交，树净）。已落并验证：G15（rewrite/saturate/extract 去 `uses graph`）、G6 `replace_input`、G5 `equate`、G8 `writings/same`（走 saturate 的 DraftWritings 表、无另存）；G14 前半未动。新例 3 个；`graph_edits` 15/15 通过（run `20261231_210111_44536_6jtt`，tip f6a6bc0450）。
- **一处行为改动（G5 必需）**：commit 时由草稿 writings 推出 Tabled 状态（`draft_session.cpp runCommit`），否则 edit 块里 equate 产生的多写法在提交检查被判 “values have several writings, which this state does not allow”。已要求交回单列：哪个函数、依据规格/设计、是否复用发布方的同一处判断（规则 30 一处）、规则 29 是否无期望改动。
- 下一步：G7（`d.exit`/`d.ports` 读写 + 块头 `=>` 类型写入发布图）、G14 例子与开关删除、然后 1337 换底。**第一笔可先交回（部分，卡保持开）入批十三**；已告它先交、带 graph_edits run/枝底尖/guards/AST/traces/-Changed 对 427 NEW 0/树净/merge-tree。

## 2026-12-31T21:08+08:00 1352 笔一 guard 已修 @244a7938a3（waits/order 改走语义层 `predecessors(EdgeKind)`；guards 0 above baseline）；等 -Changed 回执 → 批十三
- lane-fact-query：`read.cpp` 的 `waits`/`order` 不再调 `syncInputsOf`/`orderInputsOf`，改用既有语义层入口 `graph.view().predecessors(ref, EdgeKind::Sync/Order)`（同文件其它边读数一贯如此）；本地 guards：`check-edge-kind-layer: 0 ... baseline 0`、`0 guard(s) above the baseline`。amend 进笔一并换底：现尖 **`244a7938a37070c15a1f015114cf342320354de4`**，基 `c0871dba7ed`（= 130 记录尖，代码同 T）；本地 AST `frontend.ast_record_changed` PASS，traces 0。
- 在跑 `-Changed -Backends all`（对 430 表）；跑完回执。笔二未叠（旧尖临时枝/槽已释放删除）；笔二在笔一落点后从新尖起。**1352 笔一（修正后）入批十三**。

## 2026-12-31T21:11+08:00 关卡 C-1216-1216（ee1ceb1f9e）：随批十二落 T12（ee1ceb1f9e）；+modules.rules/rules.when_commute、draft_effects_refused→draft_four_facts 改名

## 2026-12-31T21:15+08:00 批十二落 T12：1216、1269 关；1216 新增/改名随落点在册；1352 笔一须在 T12 重录 ast_hashes
- 批十二（T12 `ee1ceb1f9e`）落 1216（`443a5f526a`，原 `6a08a5d67a`）与 1269（`fbf04ca59a`，原 `98db452d88`）→ 两卡关。**用例册 moved 9273→9274**：+1 `modules.rules/rules.when_commute`（1216 新例）、1 改名 `draft_effects_refused→draft_four_facts`（1216）。
- **1352 笔一修 `244a7938a3`** 对 T12 merge-tree 只撞 `test/plans/feat/parse/golden/ast_hashes.txt` → lane-fact-query 换底 T12 重录 AST 行（`-Generate` 由宿主/按快照流程）后再交回；guards 已 0（`predecessors(EdgeKind)`）。
- 1353 第一笔 `f6a6bc0450`（G15/G6/G5/G8、graph_edits 15/15）等交回；1337 未换底（已催，在 1353 后）。

## 2026-12-31T21:28+08:00 1352 笔一交回四样（入批十三）；1352 笔二等 1366（1216 余留，fact-query）
- 1352 笔一（lane-fact-query，21:23 交回）：尖 8f1ecd42f6、底 T12 e1ceb1f9e、一提交 9 文件 +768/−1、树净；rebase T12、ast hashes 取 T12 后重录（6769 行，4 added/1 removed，0 stale）；merge-tree 对 T12 与 9ecc 均 rc=0（树 3b966ade1/543cb65e82）。-Changed -Backends all run 20261231_211654_49168_d8f2：2654/2635 pass/14 fail/5 skip/4 skipped by build、[NEW] 0 vs promotion 430（14 旧红逐名：graph_read_facts.pure_function_reads_graph、xport_array_fold、xport_each_if、ort_library_gradient、declaration_evaluator、5×loop_collect_*、gpu_scope.placement_without_a_device、_function_nodes_refusal_*、utodiff.two_loops.nvm/fvm）；点名 graph_describe -Backends all run 20261231_212332_9744_k0dg 12/12 四后端、exit 0、provenance 尖 8f1ecd42f6/binary 21:14:25；AST 只读 PASS（run 20261231_211542_45224_c1qo）；guards exit 0（check-edge-kind-layer 0、0 above baseline）；traces 0；规则 29 只改 AST 记录（graph.cml da12f8c0cf→352a9e872，加 graph_describe 三行）；规则 30 describe 一次原生遍历、边种类走 graph.view().predecessors 既有入口、旧 view 读者/same_function 留笔二/三。未含笔二/三；stdlib-reference 留给合并批 host -Generate。
- **笔二范围已确认**（答 lane-fact-query）：笔二只卡面四项（std 删五预查、same_function→same、nalysis.parallelism→describe、141 处读 describe 共用一份）；141 = D:\Temp\view-retire\D-149-view-inventory.md 第 1 节 .cml 测试 D1 缺事实 141 块/156 文件（明细 iew-replacement.tsv 的 D1-missing-fact），非 prep.md 的 160 文件；共用 helper 放 .cml 测试模块（跟家族走或中立模块），不动 	est/tools、只一份；xplain/why_not、spelling、graph_of 等删除、docs/基准模板、A/B/C/D-hard 测试迁移归笔三；D1 接不住的块笔二交回单列。
- **排队**：fact-query 交完笔一 → 先做 **D-1231-184 二（卡 1366，1216 余留）**（431 前要落）；1352 笔二等 1366 交回后从新尖起。
- 1353（lane-pack-params）第一笔仍需：换底 T12 + AST 重录 + graph_edits 15/15 + -Changed 四样（排下一批）；1337 读数在跑（批十三）。

## 2026-12-31T22:50+08:00 关卡 C-1216-1337（3257066682）：随批十三落 T13（7c3b5de1cb）；规则包形参主体（opt 17 条 unfold 合 1）。余下三条（包长按实参表/元组实际段、`h: (...P, ...Q) => R` 定义处按名拒、可交换只看包所在调用按实例定的重载）承接 1371（D-191①）。
## 2026-12-31T22:50+08:00 关卡 C-1216-1352（8f1ecd42f6）：笔一随批十三落 T13（7c3b5de1cb）；余下 笔二首笔=1372（`same` 规范内容比 + 四改名），笔二余=1387，笔三=1388。
### C-1216-1353 交回收下（lane-pack-params，2027-01-01 17:45）
- 枝 `lane/C-1216-1353-edit-layer`，尖 `558ccd71bf`（底 T15 `d8b95a32e3`），4 笔、13 文件 +539/−19、树净；换底 T15 干净、AST 0 stale、`-Generate` 5 同。
- 读数：点名四后端 graph_edits 15→57 + frontend 8 = **65/65**；checks 4/4 绿；`-Changed` 23 plans/4877=4846/14/17，**NEW 1 = 1389 的 `autodiff.fold_with_a_function_parameter_is_refused_not_zeroed.nvm`（T15 底红、非本枝）**；guards 0、traces 0、merge-tree 对 T15 与 `d30c25aef9` 均 rc=0。G7/G14 留项另开卡。进批十四。
## 2027-01-01T17:42+08:00 关卡 C-1216-1353（df929a4033）：批十四（df929a4033cc）落：编辑层 G6/G7/G8/G5/G15/G14 与第二笔 G9/G11/G12/G13（四后端绿、新例与期望单列）；余 P182。

## 2027-01-01T18:05+08:00 D-0101-15：图编辑余项开 C-1216-1394（language，交 lane-pack-params 收完 1390 接）；1362 余项开 C-1216-1395（defects，交 lane-tools-cleanup 收完 1350 接）
- **1394（language）**：① `replace_input` 把 reader 对 old 的全部读一起换、普通与 with 两端口都换（`mutatedInputs` draft_construct.cpp:63 现只换同端口等值；x+x→y+y；同值两端口各读一次），文档照写；② `equate` 在 saturate 动作块里照 `refuseInSaturateAction` 按名拒+例；`equate` 的 `pureValue` 改用 `shapeTakesPart`（原地写槽/不可重算算子也挡；`var x` 改写前后各算 `x+1` 的 equate 例）。不打断 1390，收完接 1394，再 1371、1391/1392。
- **1395（defects，1362 余项）**：规则实例并发只补一半——`genericRuleCompiledState`（rule_templates.cpp:1176）锁里取引用、出锁返回；`rewrite/module.cpp` `instanceRules` 锁外建 state、resize perInstance 与 made、编译、返回元素引用。先写清两 worker 会否同程序同规则同时走到；会→编译好的规则放实例自身（建一次、地址不动）；不会→原因写进函数说明；另查持注册表锁下静态求值会否派给别 worker 再要同锁。交 lane-tools-cleanup，收完 1350 接。
## 2027-01-01T18:59+08:00 关卡 C-1216-1283（6002ee790c）：批十五落 d28685f7c4（18:56:55，exit 0；p2=6002ee790c；枝 f25ea50b7e）；ONNX 7+loop_collect 17/17、-Changed 对 T14 NEW 0；builds 1/501.1s、6 merged/0 skipped；collect-out 只 rulesets.probe_batch 不装容器；guards 全 0、moved +4

## 2027-01-01T20:25+08:00 1156 交回（37/37，批十六候选）；graph-fuse 转做 1347
- **1156**（lane-graph-fuse）：`lane/C-1216-1156-exit-uses-all`@`935ff9152b`（基 `90329823b4`，2 笔，3 文件 +35/−0）：新例 `uses_star_reads_every_resource.cml` + `compile.effects_syntax` 条目（nvm/fvm/jit/prl，`uses *` 读 old/new 顺序：写 old→调用等它→写 new 等调用→两次读 old、new）；AST +1 行（6785）。读数：`-Backends all` **37/37 PASS**（`uses.star_reads_every_resource.*`、`uses_only.callback_calls_exit`、`entry.exit_after_print_no_sync.*`、`entry.exit_in_if_arm.*`、`entry.exit_stops_program.*`、`entry.exit_after_fault.*`、`entry.exit_call.*`、`entry.fault_before_print_and_exit.*`、`read_dependency.star_writes_all_wait.*`、`read_dependency.call_write_not_covered.*`）；写文件再 exit 探针 exit 0、stdout 0 B（`after` 未打印）、另起进程读回 `kept`；AST 6785/0 stale、guards 0、traces 2 commits/0、doc-links 0、merge-tree `31b7696496` rc 0（vs `cb14eee3d2`）；R29 只增用例/条目、无旧期望改动；R30 无 `src/compile` 改动。`process.cml`/`module.cpp` 基上已是 `uses var *`/`externalGlobal(AccessMode::Write)`，建图/调度无按名先行特例。排批十六候选。
- **graph-fuse 空档转 C-1216-1347**（architecture 头文件牵连第二段，绑 dev/1347/`lane/C-1216-1347-header-stage-2`/`fn-values-r2`）：先 ①③④，② `graph.h` 等 850A；**1400 落点后停 1347 切 1354②**。
## 2027-01-01T20:03+08:00 关卡 C-1216-1156（6d7faf398b）：批十六落 07542b5f9b（merge 6d7faf398b，枝尖 935ff9152b）：P145 exit 声明为写每一个资源（uses 收 *）；process.cml 的 exit 改 uses var *；println/exit/写文件/if 臂/传 uses only 形参被拒 四后端例绿

## 2027-01-01T22:05+08:00 1156 关卡；1394 交回；1371 派 exec-unify；D-191① 原文待决策者
- **1156 关卡**（批十六 `07542b5f9b`，merge `6d7faf398b`，枝尖 `935ff9152b`）：P145 exit 声明为写每一个资源（uses 收 `*`，走"没声明资源的原生算子"那条路，不另造一种）；`process.cml` 的 exit 改 `uses var *`；println/exit/写文件/if 臂/传 uses only 形参被拒 四后端例绿。
- **1394 交回**（`lane-pack-params`；批十七候选，详见 defects 同日条）。
- **1371 派 lane-exec-unify**（`lane/C-1216-1371-body-params`，底 `a48000164e`，树 wait-fallback）：体形参只做**规则形参表**（声明 `body e(s: S, x: X) => S`、放置 `e where s = first, i = 2 * j`），`case func`（函数值 match）与第三段/区域匹配/放回不在本卡、含体形参的规则在定义处具名拒绝；顺序：先 1337 余三条（①包宽按实参表/元组实际段解、②`h: (...P, ...Q) => R` 定义处具名诊断、③可交换只看包所在调用的重载），再体形参/where 前端全套（语法/类型/Match 形状/缺入口诊断含 where 提示/格式化器/文档/AST）。**D-191① 原文不在仓库**（只有摘要行、1337 枝已删）→ 已向决策者要原文；**③ 的"定义处全组拒 vs 按实例只看带包调用那个重载"、`err_rule_pack_commutative.cml` 期望是否改，等原文/裁**；先做 ①②，不动期望。
## 2027-01-01T22:12+08:00 1391 起；d.exit/d.ports 读法确认
- **1391**（lane-pack-params，枝 `lane/C-1216-1391-graph-edits` 从 `ead7db46fd` 起）：G7 余项 `d.exit`/`d.ports`。读法确认（依据 `docs/design/graph-editing/edit.cn.md:33`"出口与形参端口是草稿的字段，改它们就是普通的路径赋值：`d.exit = c`；增删形参端口写成对 `d.ports` 的路径更新"＋同页 :40 例 `let out = d.exit`、`docs/reference/graph.cn.md:364`）：① 读：`d.exit: Node`＝草稿出口节点（void 图读它→运行时故障；`exit(d)` 仍 `Node?`），`d.ports: Node[]`＝`params(d)` 的端口列表；② 写：`d.exit = c`（c 须本草稿节点）、`d.ports = xs`、`d.ports[i] = p` 都是草稿写（`uses var d` 效果/顺序、提交重编，与编辑算子同等）；Node/Node[] 没有 `+`，复合赋值编译期拒；③ 识别按 `Draft<F>` 类型（不开名字特例），类型检查/建图器/提交三处；④ 新例：`d.exit` 读写、`d.ports` 读、`d.ports[i] = p`、`d.ports = [...]`（含 add_param 后写端口+块头 `=> T` 使提交端口与声明一致）；四后端。新能力无旧期望变更（R29 记新例即可）。
## 2027-01-01T22:25+08:00 D-0101-29：D-191① 原文到；1391 收成一处问
- **D-191① 原文**（转 lane-exec-unify，并进 1371 第一笔，先做）：
  1. 包的长度只在左边头是"调用函数形参"时解得出（`rule_templates.cpp` `calledParameterOf`）；头是具名函数、算子、元组 `(a, ...xs)`、或包写在内层调用里时，落到从节点单个类型里挑 P——多半安静不匹配，偶尔长度还错。规格 `graph.cn.md` 3.1 说包写在实参表或元组里都行。改成：**长度由包所在的那张实参表或元组的实际段定，在匹配那一处解**，不只看头。每种位置一例，零个/一个/三个各跑。
  2. 真做不了的写法在定义处按名拒绝、不留安静不匹配：`h: (...P, ...Q) => R`。
  3. 可交换检查看错对象（`program.cpp` 约 2250 行）：规则有包就把左边所有算子的整个重载组都查一遍。改成**只看包所在那次调用、按实例定下的重载**；`h(...xs) + 1` 这样的左边应允许。
  - 决策者裁 ③：要移。包所在的头在定义处已定死可交换的→仍定义处拒；头要到实例才定的→实例化时拒。`err_rule_pack_commutative` 里包不在 `x + y` 那次调用中→误拒，**期望改成接受并真匹配一次**；另留一例包确实在可交换调用里的→仍拒。
- **1391 读法对**，另要求："按 `Draft<F>` 类型识别、三处"**收成一处问**，不在类型检查/建图器/提交三处各认一次（已转 lane-pack-params）。
- **1375** `test/tools/spelling/check.py` 那一行（`rows[-1:]=`→`append`）决策者同意。
## 2027-01-01T20:48+08:00 关卡 C-1216-1394（450bab9295）：图编辑余项：① replace_input 把 reader 对 old 的全部读一起换（普通与 with 两端口；x+x 与同值两端口例）；② equate 在 saturate 动作块按名拒+例，equate 的 pureValue 改用 shapeTakesPart（原地写槽/不可重算算子也挡，var x 改写前后各算 x+1 例）；两处四后端绿、例先红后绿；guards/AST/traces、树净。

## 2027-01-01T21:36+08:00 1371 泛型 callee 规则头读数（不属 pack；另报）
- 泛型 named callee 规则头（`func twice::<T>` + `rule collect_args::<T> { twice(x) => x + 1 }`）：rule 侧模板 `funcType` 无 exit（hasExit=0）；实例化 lhs 值结点是裸 `Func twice<int>`（0 入边）非 Call → `SideReader::term()` 拒（`RuleInvalid: ... not an operator, a constant or a parameter`）。裁：不属 pack 位置（D-191① ①），不降级验收；1371 按普通具名函数头 + pack 落例；泛型 callee 规则头另报决策者/另开卡。exec-unify：先落 ③+tuple/inner，再 body/where，换底 `128b8ccbdd5`。
## 2027-01-01T21:57+08:00 1299 交回（规则 29，批二十一候选）；D-0101-62：1371 只修实例化、1367 拆笔、1401+1413 收
- **1299 交回**（lane-rule-engine-b）：枝 `lane/C-1216-1299-limit-prl-expect`@`add63e974e`（底 `5cb0c6d242`，1 提交 +9/−3 仅 `test/plans/feat/consistency/limits.plan.toml`，树净；merge-tree 对 `33d8770002` rc0 树 `a2fbe8fd69`）。规则 29（只改 `limit.largest.value.no_crash` :436-455，无 known_fail）：
  - desc :438 原 "The same through a function value." → 新（400000 级×2=800002 个打开调用，含 main→step 与末 via，<1000000；prl 堆调用栈必须跑完；nvm 原生栈近满时 MaxRecursionDepthExceeded、栈够则也可跑完；不以信号结束）。依据 `cli.cn.md:352/360/371`、`errors.cn.md:131`、`b4a016bffc4`。
  - verify :445-455 原 `exit_code===1`+`MaxRecursionDepthExceeded`（nvm/prl 同）→ 新：`signal===null` 保留，finished（exit 0 且 stdout `start\n400000\ndone\n`）或 stopped（exit 1+诊断）且末尾 `.nvm`。`.prl` 是纠正非放宽（旧必须停→现必须跑完且输出精确；实测 prl exit 0、nvm exit 1）；`.nvm` 是**放宽**（旧必须停→停或跑完都收；栈大小属线程/平台 `cli.cn.md:353`，与兄弟条 :419-433 同口径）。
  - 读数：slow 点名 run `20270101_214942_24416_o8cp` 26=23/3，`limit.largest.value.no_crash.{nvm,prl}` PASS；3 红=`limit.raised.isolated.{nvm,jit,inline_jit}`（卡 1287 既有）；`-Changed`（基 `5cb0c6d242`）116/116、NEW 0；检查 ast-hashes 0、gate-static 0、process-traces 1（既有 report-only）、doc-links 0、树净、exit 0。→ **批二十一候选**。
- **D-0101-62**：1371 只修实例化（模板调用点连实参一起建），不在内核给无入边 Func 补认；1430 先查右侧 `x + 1 => twice(x)` 是否也丢实参（会写错图则立刻报并提前到 1371 前）；exec-unify 报告：普通非泛型具名头仅有编译级证据（`std::opt std::nop` exit 0）、30 分钟内建不起可跑 `run<[rule]>` 例（单文件 apply 认不出、兄弟模块 import 找不到），**带包/泛型具名头按 1430 未破**，1371 落 ③+tuple/inner+body/where，命名位置例写明留 1430。1367 选 B 已转 lane-fmt（按构造拆笔、绿一笔合一笔）。1401+1413 照现状收；"with 参数放行/普通参数拒"是按写法分，真正条件=此刻能否定出哪张图 → 留 P158（1434）①② 之后两处都问统一读者、按能否定出放行。
## 2027-01-01T22:20+08:00 1371 读数：③/inner call 成；tuple spread 不在语言 → 拆 1435；root call 修中
- **③ 成**（plan 220323）：`x+y`+幽灵包（旧 `err_rule_pack_commutative`）现接受并 match 一次（`add(3,4)`→3，rewrites 1）；`__add__(x, ...xs)` 在定义处拒 `RulePackOnCommutativeOperator`（报 `std:op/add_f` 组首个，行号 8 非 9，plan 改 8）；**inner call 成**：`bump_call: h(...xs) + 1 => static h(...xs) + 2`（头 `+`、包在 `h` 调用里）在 zero/one/three 各生一实例、rewrites 3、输出 `6 7 8`；**root call**（`h(...xs)`）匹到 5 次（RHS 同形回自身循环）→ 改 `when len(xs)==0/1/3` + 右端常量，修中。
- **tuple 展开不在语言里**：`(a, ...xs)`、`g((a, ...xs))` 直接语法错（`Unexpected '...'`；grammar 只许 spread 在 call 实参表与 array 字面量；tuple `parseDataList` 用 `parseExpr`；GCT `visitTupleData` 不认 `SpreadArg`；`(int, ...P)` tuple 类型未验）。加 tuple spread = parser + GCT/GIR + tuple 类型检查 + 规则，估 2–4h 高风险 → **拆 `C-1216-1435`**（language，独立卡；tuple 根与 inner tuple 例归它）。**1371 先落 ③+inner call+root call 0/1/3+fixed+body/where**，tuple 两例从 1371 plan 摘掉，R30 记此缺口；不挡 1371。
## 2027-01-01T23:55+08:00 1371 中间交回（commit 1 `95e2f3e881`，走批二十二）；body/where 另开 1450
- 枝 `lane/C-1216-1371-body-params`@`95e2f3e881`（基 `128b8ccbdd5`），树净。内容=①包所在位置、②`RuleFunctionPackCount`、③包位可交换、④when 侧变量归属；实测 host release run `20270101_223212_38984_u3ep`：8 个 `rules.pack_*` 全 PASS；全调用头 `h(...xs)` 零/一/三（`len(xs)==0/1/3`，右端 `static h(...xs)`）rewrites 3 输出 `4 7 6`、三实例物化；内层 `h(...xs)+1` rewrites 3 `6 7 8`；固定项 trim_middle rewrites 1 `10.5 10 11.0`；③ `x+y`+空跑包 rewrites 1 `3`；负例 `__add__(x,...xs)` 定义处 `RulePackOnCommutativeOperator`、line **8**、首组员 `std:op/add_f`；② 两个包定义处拒；tuple-root 管线已撤。
- **R29 三条**：包跑段按包所写实参表（调用/元组）取（旧按头实参个数）；可交换只问包所写那次调用（`x+y` 接受、`__add__` 按名拒）；函数形参两个包定义处拒；依据 `graph.cn.md` 3.1（本提交改了该句）+`rules.cn.md` §2。**R30**：tuple spread/GCT/含包 tuple 类型/tuple-root→1435；具名头→1430；实例处重载可交换拒绝未做；body/where 未做。
- **Split（裁 B，已报 DM）**：commit 1 交回进批二十二；**body/where 另开 `1450`**（3.6 前端 slice：parser body 形参/后缀 where/`case func … { … body e }`、AST/类型/Match 形状、formatter/checker、每处放置缺入口定义处报错、无第三段前规则按名拒；区域匹配/搬抄/效应另算），exec-unify 交回 1371 后接着做（先交范围/步骤清单）。P193→tools-cleanup。
## 2027-01-02T00:12+08:00 1391 交回（`dcff41b31f`，6 笔，底 `2c9dea1873`）；进批二十一；两既有缺陷开 1451/1452
- 枝 `lane/C-1216-1391-graph-edits`@`dcff41b31f`（0ac375fbc7 实现/899f3c14db 19 例+期望/9fcb4d477e 文档/691fcd2684 多写法拒+3 例/053879a394 生成物/dcff41b31f 声明签名发布+效应子句修正），树净；merge-tree 对 `9e1df02a5e`、`68f30cf943` 均 rc0。
- 读数：`-Changed -ChangedBase 2c9dea1873`（run `20270101_223248_43608_ixpa`）：9329=9291/9/29（25 build skip），**NEW 0**；9 红全既有（432 同）。受影响计划 `edit_view_semantics,opt/commit_fault_shapes,opt/commit_checks,opt/commit_refusal,feat/effects -Backends all`：268=267/0/1（skip=release 不跑的 `commit_checks.camel_pass_asked_by_the_build`）；AST 6823 文件 0 stale；guards 0；traces 0；doc-links 54 无断。
- 内容：草稿 `d.exit`/`d.ports` 变真字段（字段访问/路径赋值读写、写后进下一版、只改节点不改签名、多写法改骨架可捕拒 `InvalidArgument`）；`add_param` 加端口、块头/位置声明签名在提交时发布（形参/形参类型/出口类型取声明，效应子句取打开的函数声明、块头承诺另问 `DeclaredEffect`）；端口列表与声明不符被拒并点名端口节点；新增 5 个编译期算子 URI（`graph:draft_exit|draft_ports|set_draft_exit|set_draft_ports|set_draft_port`），旧通用访问路对草稿字段不再兜底；字段名只在一处 `draft_fields.h`；22 新例（21 四后端，`draft_head_ports_mismatch` nvm-only）。
- R29：无旧期望变更/无放宽。文档与生成物（edit.cn.md §1/§2/§4、graph.cn.md §5.1/5.2、statements.cn.md §3.2、graph.cml 的 add_param 文档→stdlib-reference、ast_hashes 22 新行+4 重录）随交回。
- **src 净行数**：`git diff --numstat 2c9dea1873..HEAD -- src` 17 文件 +866/−28 = **净 +838**（>800：增在 5 个编译期算子/字段事务/类型检查点名/新建 `draft_fields.h`；旧通用访问路对草稿字段兜底同笔去掉；待 pack-params 补一句粒度）。
- **既有缺陷（非本枝引入）**：(a) 编辑块内提交被拒在 fvm/jit/prl 崩 SIGABRT `fvm/gotovm.cpp(284) fastFrameGetSlot` 未初始化 slot idx=9 → `1451`；(b) 多写法草稿上 `replace`/`erase`/`order`/`inline` 仍报 `PassInternalError` → `1452`。
- **1392**：D-164 原文不在仓库；读法默认按 G14（Release 下 Camel 遍内联超出打开/声明类型的访问，提交按草稿档 `addsAnAccess` 问效应、Release 也问→commit 拦下；删 `commitChecksAskedOf`/`camelPassCommitChecksEnabled`/`setCamelPassCommitChecksEnabled`＋构建档 cell 等），待决策者原文/确认；pack-params 先做 1445。
## 2027-01-02T00:18+08:00 1391 src 净 +838 粒度补记
- 内核侧 +547：`src/stdlib/graph/txn.cpp` +346（字段读写/骨架拒）、`graph/read.cpp` +69（字段读）、`graph.cml` +18（五个原生声明）、`operator_names.h`/`operator_table.h` +20、`operator_table.cpp` +5（16 行对齐重排）、`draft_construct.cpp` +23（`setNormPorts`）、`other.h` +18、`handle.h`/`draft.h`/`module.cpp` +30（识别面）、`draft_session.cpp` +18（声明签名写根草稿）；编译器 +291：`draft_fields.h` +63（唯一字段助手）、`builder_operator_writes.cpp` +137、`builder_with.cpp` +30、`type_checker.cpp` +53、`builder.h` +8。**旧路同笔删：无旧实现可删**（`d.exit`/`d.ports` 原为未知字段即拒、块头 `=> T` 原过不了端口/签名 pre-check，全是新能力）；唯一同笔删是 0ac 里 `resources.cpp` 效应次序改动，收尾笔整段回退（该文件净 0）。
## 2027-01-02T00:25+08:00 D-0101-75：1392 读法确认；三补充；1451 先 1452
- 决策者确认 1392 读法（G14：Release 下 Camel 遍内联出超出声明类型的访问，提交按草稿档 `addsAnAccess` 问效应、Release 也问→提交拦下；依据参考页图 5.4"没有跳过检查的模式"）。原文："提交已经拦下，就把遍边界上这项连同开关一起删；没拦下，就在提交里补上，开关照删。"
- **补充一**：拦下要有两例为证、都在**发布构建**里跑——(a) inline 出超出声明的访问；(b) inline 出两个同资源的访问而没排先后。第二例没拦住就补在提交里。
- **补充二**：`camel_pass_applier.cpp` 里"图模块造不出带访问的节点"那段注释是错的，连同 `rewritesThroughTheGraphModuleOnly` 一起删；原生遍在边界上照查、不随构建变；只有当 Camel 遍交出的每张图都经过这道提交时边界才可不问，有一条路不经过就让它经过。
- **补充三**：删开关后发布构建会多查 → 报读数：opt 流水线优化一次，改前改后各几毫秒。
- **1451 排 1452 前**：编辑块提交被拒必须是一条按名错误、不能是崩溃（1451 即修 fvm/jit/prl 拒绝时崩），这正是补充一要走的路。1391 照进批二十一。
- 次序（pack-params）：1445 乙（批二十一）→ 1451 → 1392 → 1452。
## 2027-01-02T01:45+08:00 1371 交回尖改 `be64679fa8`（两笔）；补 AST 记录+camel-for-ai 诊断表；终跑中
- commit 1 `95e2f3e881` 后实测红：`frontend.ast_record_changed`（AST 记录缺 8 个新用例）与 `camel-for-ai`（诊断表缺 `RuleFunctionPackCount` 行与计数）→ 第二笔 `be64679fa8`（仅 AST 记录 +8/−1 与 camel-for-ai 诊断表 284→285，树净）；**交回尖 `be64679fa8`**（两笔）。四后端临时计划（inner/root/commutative/fixed × fvm/jit/prl）12/12 PASS（run `20270101_230645_39596_hbrv`）。
- 终跑 `-Changed -ChangedBase 128b8ccbdd5 -Check all`（约 23:06 起）进行中；首轮 96 红里 82 条是 1428 缓存命中族在旧底 128b8 的红（tiles 70、tiles_shapes 3、compile.tags 8、placement_fact 1，`#on(tiles::gpu(0))` 报 TagArgumentNotConstant；433 未发同族），其余 13 条旧已知红；本枝唯一红 AST 已修。**1371 批二十二**；到点 rebase 到当时尖重取 `-Changed`+点名（旧底 128b8 在新底之前很多笔，旧底红不作数）；之后 exec-unify 开 **1450**（body/where）。
- **1459**（language）已开：泛型规则条件嵌套 `rewrite` SIGSEGV。
## 2027-01-02T02:05+08:00 1371 交回读数齐（`be64679fa8`，批二十二）；exec-unify 起 1450
- 枝 `lane/C-1216-1371-body-params`@`be64679fa8`（两笔 `95e2f3e881`+`be64679fa8`），底 `128b8ccbdd5`；28 文件 +817/−47（src 13 文件 +564/−22，净 +542）；树净未推。
- 终跑 `-Changed -ChangedBase 128b8ccbdd5 -Backends nvm,fvm,jit,prl -Check all` run `20270101_230804_35560_48mz`（exit 1；build 339.5s，plan 535.9s；负载告警 1m load 36.63>8 非静机）：**10537 = 10468/12/57/42/4 gir 超后端；`[NEW] 0`**（对 432 表）；12 红全旧（transpose_loop_condition_reads_state、fs_copies_order、gpu_scope.placement_without_a_device、pure_function_reads_graph、onnx.export_each_if、declaration_evaluator、graph_inline a_function_nodes…、inline_cycle.within_call_no_pass、tools.program_facts.known_targets、arrangeable_families.loops_and_branches、runtime.block_identity、runtime.block_scheduler）。上趟 96 红里 82 条 tiles/tag 族本次自然消失（1428 缓存族/旧安装态）；修 AST 记录+AI 表后 decide 全绿。
- 检查：27 run/0 failed，3 条 report-only 红（process-traces、diagnostic-ownership、operator-uses）；camel-for-ai 0、ast-hashes 0、frontend.ast_record_changed PASS；guards 0 超基线；traces 2 笔 0 含 trace；doc-links 0（421 文档）；grammar 0（148 产生式/43 上下文关键字）；AST 金 6805 行（+8/−1）；merge-tree 对底 rc0 树 ca85ebf1a1f4、对当时尖 9669c08fe7 rc0 树 6f76983af166。点名（rules.plan.toml）：pack_root_call_runs 0/1/3 rewrites 3、`4 7 6`；pack_inner_call_runs 3、`6 7 8`；pack_not_on_commutative_call_matches 1、`3`；pack_fixed_items 1、`10.5 10 11.0`；pack_call_form_on_commutative_refused 行 8 `std:op/add_f`（RulePackOnCommutativeOperator）；pack_function_two_packs_refused 行 7（RuleFunctionPackCount）；pack_two_parameters_refused、pack_const_refused 定义处拒；8/8。四后端临时（inner/root/commutative/fixed × fvm/jit/prl）12/12（run `20270101_230645_39596_hbrv`），nvm 由 rules 计划覆盖；临时计划删、树净。
- R29 三件：(a) 包段按包写在其中那张实参表/元组取段（旧=按头部实参个数取段）；依据 graph.cn.md 3.1 + rules.cn.md §2。(b) 可交换只问包所在那次调用（旧=声明包即定义处拒）；依据 graph.cn.md 3.1+§2。(c) 函数形参两包新增 `RuleFunctionPackCount` 定义处拒；依据 graph.cn.md 3.1"一张实参表里至多一个包"+§2。R30 缺项已列（1435/1430/1450/未开卡）；P175 收。
- **1371 排批二十二**（到点 rebase 到当时尖重取）；**exec-unify 现在起 1450**（`lane/C-1216-1450-body-where` 自 `68cb409de3`，树 `wait-fallback`）。
## 2027-01-02T02:20+08:00 1450 口径裁：定义期形态不造可运行例；四后端=Changed+受影响旧例+新诊断例同读数
- exec-unify 起 1450（`lane/C-1216-1450-body-where`，基 `68cb409de3`，树 `wait-fallback`）：范围=parser 的 body 形参、后缀 where、`case func … { … body e }`；AST/类型/Match 形状；checker 定义处缺入口报错+点名拒绝（与 `RulePackOnCommutativeOperator` 同一定义期位置、类型检查先跑完，`camel check` exit 0、真编译/运行在定义行拒）；formatter；新语义诊断码 `0x25D` 起（`0x25C` 留 1371 `RuleFunctionPackCount`）；先红例 ①②③④⑤+AST。
- **口径裁**：这些形态全是定义期，不造假的可运行例；"四后端"=`-Changed -Backends nvm,fvm,jit,prl` 全跑、受影响旧例四后端全跑、新诊断用例逐条四后端只出同一读数（四后端各跑确认同读数）。1450 排批二十二。
## 2027-01-02T04:40+08:00 D-0102-6：1459 裁定（取 A，不做 `__rule_values` 事后追加）
- 捕获是**造规则那次调用（`rewrite:rule_generic`）的输入**（同函数值捕获），造出来就带着；普通规则已如此，泛型照它。
- 捕获哪些：编译期沿**模板声明体**走一遍，取**直接读的顶层值**+**按名可能调到的函数**（重载取全部候选、泛型再往下走）所捕获的顶层值；实例选中只会是一部分，多带无害；按声明身份（模块＋名字）成对记。
- 依赖次序由输入边自然给出（规则排在它读的值之后）；互依走已有 `ModuleValueCycle` 报错，不"排除相互依赖的值"；现有程序若因此报错先报 DM，不自行放行。
- 造实例时按身份从规则捕获取值拼带闭包 Function；取不到=内部错点名规则与值，不许继续。
- `callGraph` 收到有捕获端口的图而无闭包 → 当场内部错（只在入口查一次/或 WhenCall 处；不进热路径）。
- 左右侧模板若也能读顶层值走同一份捕获；先例证左右侧是否同样错。
- 验收：三红例+非泛型对照+左右侧各一例，四后端；引用计数零泄漏；第 2 条声明体拿不全则停下把缺的写法报 DM，不退追加绑定。
## 2027-01-02T01:00+08:00 关卡 C-1216-1391（0fc8e8201a）：edit 块 d.exit/d.ports 读写与块头 => T 写入 + 声明签名发布（枝 dcff41b31f，含 19 例/文档/生成物）；随批二十一落 0fc8e8201a；读数见 language history 1391 交回。

## 2027-01-02T05:05+08:00 1459 左右侧事实：泛型/非泛型 rule 左右侧读顶层值都被既有规则拒（RuleInvalid）
- 实测（stream）：`let want = 0; let step = 10; rule bump_zero::<T>(x: T) { x + want => x + 1 }` → `RuleInvalid: Rule 'bump_zero<int>': the left side reads a port that is not a parameter`；rhs `{ x + 0 => x + step }` → `the right side reads a port that is not a parameter`；非泛型 `rule bump_zero(x: int) { x + want => x + 1 }` 同形同样 `RuleInvalid`。→ 不是本次闭包漏传，左右两侧一致拒绝。**默认**（已报 DM）：验收"左右侧各一例"改为四后端 `RuleInvalid` 锁定例（泛型左右各一 + 非泛型对照）；不改 sides 语义，sides 支持顶层值捕获另开卡/另笔。
- 捕获走查做法（stream）：按 `type_checker.cpp:10045 collectDrefNames` 的 GCT 走查：模板 GCT 收 DREF 名 → 模板声明 scope 解析（nodeScope 顶层值→`(module,name)`；graphScope/templateScope 函数/泛型→递归其 GCT/体，重载全取）→ maker 调用参数尾部追加 `(moduleKey,name,value)` 三元组；取不到造实例时内部错点名。正改 `RuleObject` 捕获表 + maker kernel + 实例 when/lhs/rhs 闭包化 + `callGraph` 入口校验。
## 2027-01-02T01:45+08:00 关卡 C-1216-1371（ffcc47ca7b）：批二十三落 ffcc47ca7b（merge lane/C-1216-1371-body-params）；交回读数齐、NEW 0

## 2027-01-02T02:46+08:00 1459 交回近况（stream-s3-fuse）：NEW 0、AST 只读趟 0 stale；撞 module.cpp 等批二十六落点后换底重取
- 枝 `31fca247df`（1 笔 25 文件 +1088/−18，src +598/−17 净 +581，底 8c6e3651cd）；`-Changed -ChangedBase 8c6e3651cd` run `20270102_021502_41324_c0tf`：10469=10421/7/41/38，NEW 0 对 435；7 红全已知。rules_conditions 67/67（25 entries）、rules_static_for 8/8（上趟 8 条 SIGSEGV 新红）；guards 0、traces 0、doc-links 0；`-Check ast-hashes` 只读趟 `20270102_022719_34924_f0ps`：6849 files / 0 stale。R29 无既有断言改动；R30 残余已列（混合形 lhs 图+rhs 模板带顶层 capture、经 import 的函数/泛型值、缺 capture 内部错分支、递归/装饰器走 walk 保守超集）。
- **不进批二十六**：对旧尖 `68ab256020` merge-tree 两处小冲突（`src/stdlib/rewrite/module.cpp` WhenCall 段与字段声明：取上游 WhenPool `pool` + 留 `shared_ptr<HeldFunction> when`，其余自动合并；`ast_hashes` 并集），且批二十六里 1454 也动 `module.cpp` → 等落点后 rebase，在**新底（落点未带修）重测 3 红例**（期望 rc=139/7/134）再在新枝尖重测绿与 -Changed，两头写枝底，批二十七。`refcount-base` 树用后让出。
## 2027-01-02T03:02+08:00 1459 三类行数（D-0102-26 答）
- src 总 +598/−17（净 +581）：① 条件改为调用（实例 when 从裸图 callGraph 改为带闭包 Function 调用）**+90/−5 净 +85**，全在 `src/stdlib/rewrite/module.cpp`（HeldFunction +33；WhenCall 注释/when 字段；callWhen 取函数值；instanceRules 造带闭包 when、缺 capture 点名内部错 +38）；规则右侧 0 行（实测左右侧读顶层值被既有规则拒 RuleInvalid，不改 sides；泛型 lhs/rhs+非泛型对照四后端锁定）。② 捕获作为制造调用输入 **+502/−9 净 +493**（builder_generics.cpp +340 ruleCapturesOf 走查 +317、settleGenericRuleMaker 尾随三元组 +23；builder.h +23；captures.cpp +24；rule_templates.h/.cpp +11；rule.h/.cpp +78；module.cpp +22/−2）。③ 其余 **+6/−3 净 +3**（nodevm.cpp callGraph 入口强校验与注释）。
- **旧捕获补填路径（`__rule_values` 事后追加/根图装配追加）删 0 行——本枝从未包含**：base `8c6e3651cd` 与全 reflog 版本（472bcbd828、7520ee2e17、781477ae98、31fca247df）src 里 `__rule_values` 均 0 命中、树净；第一版起就是 D-0102-6 取 A（捕获作 `rule_generic` 制造调用尾随三元组输入），没有旧追加实现可删。另删 −5 旧行：nodevm.cpp `callGraph` 旧"调用方只有图、没有函数值时闭包留空"许可 `closure.empty() ||`+旧注释 −3（在 ③）；module.cpp 旧注释"实例条件捕获在生成时绑定" −2（在 ①）。接手链：maker 输入(②)→RuleObject 捕获表(②)→whenCaptureIdentities(②)→instanceRules 拼闭包 Function(①)→callWhen 按函数值调用(①)；callGraph 空闭包即内部错(③)。
- 换底等批二十六落点；届时 rebase → 新底重测 3 红例 → 新枝尖绿 + `-Changed` + 节名 → 批二十七。
## 2027-01-02T04:35+08:00 D-0102-40：新增 C-1216-1477（草稿字段判断只留检查器一处，language，排 1392 后）；split with 端口对应改由提升写下
- **D-0102-40（language）**：开 **C-1216-1477**（language，`next` 排在 1392 后；有车道空出再接）：一、"这条路径是不是草稿字段、是哪一个"只判一处——type_checker 赋值/读一支解析并给类型（检查期把错报完），选中的内建与字段写进记录；`builder_operator_writes.cpp` 的 `draftFieldAssignmentOf` 只照记录造调用。二、端口与声明一致性：补全 `EdgeChecker::checkPortTypes` 让它两方向都答，删 `txn.cpp` 的 `portsMatchDeclaration`（含自己的空元组规则）。三、`draftFieldTransaction` 在 `read.cpp` 与 `txn.cpp` 各一份 → 留一份。净行数为负。
- **另记给 split 那条线（S 迁 split 时一起做）**：`callCalleeIsCarriedWithParameter` 靠"提升后 with 形参排在原形参之后"的位置猜哪个端口是 with；提升造图时已知对应关系，应由提升写下、这里读它，不按位置算。归 1439 的 S 段。
- **1473 普通函数最小例（lane-fmt）**：`test/cases/opt/inline/tail_value_write_order.cml`（`tail()` 末值 `return inner()`、`inner` sync 写调用，`before/tail()/after`）4 后端 × reference/inline **8/8 绿**、stdout `before\ninner\nafter\nx=7\n`（feat.opt.inline 68/69，余 1 为故意置败探针）→ **不是 45722 的缺口**。1473 候选 `resultType=graphSignature->exitType()` 还不够：`graphArgumentType(loss)` 得 read=1 complete=0 writes=0（BodyReader 读 loss 体 incomplete），`warm_steps` 的 `step` 实参仍无 `pure`；加 `DBGBODY` 定位哪个调用/函数实参致 incomplete，未提交、未进批。
## 2027-01-02T06:45+08:00 D-0102-44（language）：1459 的 493 行与普通泛型函数取声明模块顶层值是否同一条路未答清前不进批；438 等 1476；插件提醒改只数代码提交
- **D-0102-44（language）**：1459 的三句说明收到，还差一问——**普通泛型函数体也读声明模块的顶层值（值/函数/导入值），在别模块实例化时同样"调用者帧里没有这些值"，它走哪条路？** 要求现尖最小例看图：模块 a `let k=…; func f<T>(x:T)=>读 k`，模块 b 调 `a::f<int>(1)`；若普通泛型函数已有"按声明身份找顶层值、作为尾参传入"的路，规则条件就该走同一条、493 行大半应并掉；若走别的路，说清两者为何不能是一条。**查清前 1459 不进批**（不挡批二十八其他件）→ 批二十八改排 1476 → arm-skip → 850-rows → 1466（+1439/1470/1364 齐者，cap 8），1459 待答。
- **D-0102-43 release**：438 照等 1476；插件"develop 落后"提醒改为只数代码提交（记录/文档不计），已推 fsh-dev 走快车道，插件需重载生效。
- **1452 绿**：`-Plan edit_view_semantics -Backends all` 193/193（5 新例四后端 20/20，run `20270102_042507_37036_dwnj`，B2' `e9e5def8`…基 d0f60279cf）；AST 第二趟把 `src/stdlib/graph.cml` 一并重录（`@fails` 5 条改）后提交→只读 parse→`-Changed`；下一报交回；排批二十九。
- **1476**：ETA 05:20–05:35，修法=读回时把记录里已有 Match 记录登记进本上下文表；438 等它。
## 2027-01-02T04:36+08:00 关卡 C-1216-1450（dec1a24e3c）：批二十七落点 dec1a24e3c；源码 52 文件；seat-2 编+守；落点规则 15 核过（p2=e1cefb3e19 含 55c8d4a3e8）

## 2027-01-02T06:55+08:00 D-0102-44 答案（普通泛型函数同路：声明身份+WITH 尾参；新写在声明时超集走查）；docs 批 801a2e4d23 落；body-port 交接转 1471
- **docs 批落 `801a2e4d23`**（p1 dec1a24e3c + p2 本批 docs 工作夹 9 笔；8 文件、只 internal/work；0 added/0 removed/0 moved；尖现 801a2e4d23）。**1459 等候选换底到 801a2e4d23**（dec1a 亦可，差一笔 docs 无 build/测试输入）。
- **D-0102-44 答案（1459 作者，最小例实测）**：① 普通泛型函数走的就是"按声明身份找顶层值、作为 WITH 尾参传入"：最小例 `pkg/a.cml: let k=41; func f::<T>(x:T)=>int{let y=k;return y+0}`、`b/main.cml: import {f} from pkg.a; println(f::<int>(1))` → GIR：`pkg.a::f<int>` 有 `CLOSURE_PORT k param_kind=capture`；`main` 有 `pkg.a::k` 闭包端口，DATA `41`（根图）→ WITH 给 BIND main → WITH 给 f<int>；f 体内读捕获端口。机制 `builder.h:2044-2059`（顶层值 origin 是根图节点，用方按同一 origin 经 `captureInto` 供值）、`captures.cpp captureInto`、`builder_calls.cpp:288 bindFunctionValue`。② 规则条件的记录与传值两半已并到同路：(a) 条件图在 `instantiateRuleTemplates` 于声明模块上下文建（`builder_generics.cpp:2013 inModule(declModule)`），顶层值读=普通 capture 进 `capturedValues_[when]`，`captureIdentitiesOf` 只改名为 (module key,name)；(b) 值进规则值用同一个 `captureInto`（`settleGenericRuleMaker` +1808 尾参组装），只多 (module,name) 两身份串。③ 不能并的只有"何时知道捕获集、由谁供值"：普通泛型函数捕获集实例化建体才知、值在 FUNC/BIND 站点由 `linkCaptureSites` 用 WITH 供；规则值**声明时造好**（无实例类型）、实例按 (rule,types) 程序级共享（`GenericRuleInstance`）、条件函数值由 rewrite 运行时在 `instanceRules`（`module.cpp:1055`，`Function::create(graph, closureTupleType(), …, table)`）从实例图直接造、不是任何图的 FUNC/BIND 节点，且规则值当值传来传去，调用点不知道用到哪个规则/顶层值 → 必须新写**声明时从模板（GCT）求"条件任何实例可能读到的顶层值超集"的走查** `ruleCapturesOf`（`builder_generics.cpp:1267`，407 行中约 390 行：按名直读、经命名函数自身 capture 表、泛型每重载、内联 `rewrite<[other]>` 的 DATA 名、`with` 参数），按声明身份收；不新写这趟就没有东西交 `captureInto`、规则值也没有捕获表可携带。④ 可并（已并）=`capturedValues_` 记录、`captureInto` 传值、origin→身份改名（唯一可再抽：origin→(module key,name) 共用 helper `captureIdentitiesOf`）；不可并=声明时模板走查（无实例类型、必须是超集；普通函数每实例精确集）、规则对象携 `RuleCapture` 表、`instanceRules` 按身份填闭包、`callGraph` 缺捕获报错。1459 src 净 +648 分布：`builder_generics.cpp +407`、`module.cpp +112/−7`、`rule.cpp +39/−3`、`rule.h +43/−4`、`nodevm +6/−3`、headers +28、`captures +24`、`rule_templates +6`；真正新路≈493 行的 8 成；结论：不是该走另一条路，能并的已在同路；再大段并掉只能改"规则值声明时造、实例程序级共享"两语义（不建议）。**我的默认：证据够，1459 换底后进批二十八**（等决策者一句）。
- **body-port 交接（reds-448→stream，1471）**：`missing:formal`/`missing:member` 全出在 delivering 环 body 用 counted 的**环 lead 端口**。缺口 1：`noteAt`（slot_rows.cpp ~L1290–1296）对 counted 且无 static slot 的值一律 return（注释按 state 端口写，实际 lead 也丢）。缺口 2：delivering 环只 scan/place state 端口（~L3038–3290、~L2400–2500），从不 scan/place `bodyPorts[0]` lead（`bodyLead = lead?1:0`）。修法：在 delivering 环端口扫描处对 lead 端口也 `scanStatePort(leadPort, bodyFrom, loop.position, …)` + `placePort(leadPort, leadSlot, bodyFrom, loop.position, dropAt)`（leadSlot 参照 ~2113/2764、4639+4676；dropAt 看环入口/测试位置，不能每轮释放）。`install-word: node 4294967295 -> holder 2 0`（followed_by.cml main）来自 wordInstall refusal（~1107/1121/1138，kInvalidNodeRef→holder 2 0），非缺行；其余 7 种拒形是生成器明确 refuse，与 body-port 两件事。闸 `check-plan-slots.mjs`：未列→PLAN_SLOTS_UNLISTED exit 1、CHANGED、FIXED、无 reason 拒读。1471 已用 standalone 复现 `each for x in ['a','b']->stream do f(x)`（PLAN_SLOTS_LOOP：delivers 1, bodyPortCount 1, state 0, iterates 1, join 1）快迭代。
## 2027-01-02T07:05+08:00 D-0102-45（language）：开 C-1216-1478（规则引擎第三阶段/区域匹配第一段：名字解析只留检查器一处，删 valueScopes_）；排 1477 后
- **D-0102-45**：批二十七（1450 规则头 body 与 where）已读、不退回；有一处要在**规则引擎第三阶段（区域匹配）的第一段**改掉：解析器为判"体变量某入口在放置处有没有同名绑定"新记了一套值名作用域 `valueScopes_`（十几处 push/bind，另有 `collectModuleValueNames` 走一遍模块声明）；名字解析本只归检查器一处，现在两份——以后新加绑名语法漏登记会误报"入口没有绑定"或把被遮蔽的名字当体变量（注释自承会放过不在作用域的名字）。**改法**：解析器只如实记写了什么（引用 e、where 写了哪些入口和值），不查名字在不在作用域；检查器解析到 e 是 body 形参时由它按入口顺序补齐参数、缺的入口用平常名字解析、找不到报现有 `BodyEntryNotBound`；where 三种错（不是体变量/没有这个入口/重复）也由它报；做完删 `valueScopes_` 及全部登记处，错误码与现有用例期望不变。**前提**：带 body 的规则现在声明处就被拒、没编到两边，检查器暂时走不到 → 请作者先说明把"拒绝"挪到两边检查之后是否可行；可行就在第三阶段开头单独一笔、不等区域匹配写完；若须留解析器，用一个例子说明。不急，不打断手上活；438 与批二十八照旧。
- **落卡**：新开 **C-1216-1478**（language，接在 1477 后；`line.toml` next 已排）；卡面 do/done 短写，细节在本节。若决策者所指"那张卡"是别的第三阶段卡，回 id 我挪。
## 2027-01-02T07:25+08:00 D-0102-46：1459 同意进批二十八/二十九（前提：点名计划全绿、缺捕获仍报内部错点名规则与值）；开 1479（ruleCapturesOf 走查改为从检查器记录取，先只调查+行数估计）
- **D-0102-46**：1459 答复够清楚（传值与普通泛型函数同路；规则值声明时就造好，须提前知道条件读哪些顶层值）——**同意进批二十八或二十九**，前提：**它点名的计划全绿**；**"缺捕获"仍报内部错并点名规则与值，不许静默**（已转作者）。**批二十八顺序照旧**（1476 单批 → 438；seat-2 起批二十八：arm-skip → 850-rows → 1466 → 1459 → 齐者）。
- **后续落卡 C-1216-1479（language）**：`ruleCapturesOf` 那 390 行自己走模板、按名找声明，是名字解析又一份（与 D-0102-45 同类）。检查器检查规则声明时，条件里每个名字指向哪个声明它应已解析过。**先只交调查结论与行数估计**：检查器对泛型规则的条件有没有留下"名字→声明"的记录——**泛型重载、with 参数、内联 `rewrite<[...]>` 三种各有没有**；有→改成从记录取集合、走查删掉；没有→说清缺哪种、补在检查器要多少行；**决策者看过再动手**。接在 1478 后（1479）。
- **1459 绑定**：stream 现绑 C-1216-1459（`lane/C-1216-1459-generic-rule-rewrite`@a1dbad0a80，已换底到 801a），1459 交回后改绑 1471。pack-params 改绑 C-1216-1466（1452 待交回进批二十九）。
- **850**：`lane/C-1216-850-execution`（12 笔）读数已做过，原样进批不压枝；`lane/C-1216-1439-s-transforms`（10 笔）run157 读数在取，同样原样。
## 2027-01-02T05:50+08:00 关卡 C-1216-1459（606c0244ee）：批二十八合 1459（generic rule rewrite）；读数见 frontend-dedup history
## 2027-01-02T06:40+08:00 1392 探针→走 (1)（见 defects history 06:40 节）
- pack-params 探针与裁：删遍边界豁免/开关/错注释，遍边界对 all passes/all builds 问效应包含，不并入 commitViolation；两例锁提交按名拒（release 四后端），红→绿用两条 commit_checks Camel 遍条目，commit_tier R29；opt 流水线毫秒。

## 2027-01-02T06:40+08:00 C-1216-1479（D-0102-46 ②）调查交回：三种名字都无记录（只查未改代码）；1471 换底 rows 新尖
- **C-1216-1479 调查（stream；未改 repo；读 `9ff5c6b128`）**：结论=**没有可直接替换 `ruleCapturesOf`（builder_generics.cpp:1270-1654，384 行）的"名字→声明"记录；三种都缺**。根因：generic rule 的 side/condition 是模板（`functionSignatureStatedHere` 假：checker_helpers.h:240-244），`walkFunction`（type_checker.cpp:11662-11668）提前返回、只对 rule side 做 `walkRuleSideCaptures`（:11536）→ `CaptureOnlyGuard`（:822，overlay 私有、`captureOnly_=true`、诊断私有）；per-use selected/binding/resolution 只写进被丢弃 overlay；tree 上只有 `binding.captured` 布尔（`markCaptured` :1336，无 declaration）与 `recordCallFacts`（:2431）发布的 `staticArg`/`ruleSetValue`（:2466-2479）。
  - ① generic 重载：**缺**（声明处只解析到重载组；记录只有 selected+candidates，不是 name→组；重载组在模块 name table 与 builder `GenericTemplate` 作用域）；② `with` 参数：**缺**，但名字可从签名取（`constasParameterNames(sides.front(), withCount)` :1713→:723；use 只绑到 side 函数参数、仅 overlay）；③ inline `rewrite<[...]>`：**只有集合身份**（`ruleSetValueOfArg` overload_resolver.cpp:4215 从写的 AST shape 取模块限定规则名 → `TypeValue` Static kind RuleSet；发布在 `with` 实参节点 `ruleSetValue`，不含规则 entity/top-level value；builder 仍按 module+name `addRuleValue` :1297-1312 查）。**② yes 分支不成立**。
  - **若补**：需 (a) 名字→声明（top-level value/函数组/generic 模板组/import entity）与 (b) 沿被命名函数/generic 模板的传递闭包；builder 已有 built body 的 `capturedValues_`（builder.h:2052/builder.cpp:1018），缺 template 的（generic 模板声明处 checker 不走，要给每模板加 capture-only walk 或另立记录）；走查顺手做的构建副作用（`ensureFunctionBuilt`/`buildTopLevelValueNamed` :1319-1338）要另搬。粗估 checker ~100–150 行 + builder 消费/删走查 ~40–80 行 + 搬副作用；**已报决策者**，卡留开、等裁（建议另开卡，不塞 1479）。
- **1471**：已 `rebase --onto ffb7807823f a1c66f373f` 到 rows 新尖；冲突只 `check-plan-slots.mjs`（取新底同款 comma 修法、消息里删旧句）；1471 commit 现 `70f7b8dc07`（在 ffb7807823 之上；2 文件 `slot_rows.cpp` +118/−17 + `exceptions.txt` −11；树净）；旧底 55a9101a4c 的 release 实跑已过（423=419/0/4 skip；ast 0；四后端+3 变体 cover 7；refcount-base exit 0）；新底 profile `plan-slots` 扫描等 build slot（老底扫 6194 cases/352626 graphs/failed=0/listed=14 open=14 class=0 unlisted=0 changed=0 fixed=0）；扫完+guards/traces/merge-tree 后交回。
## 2027-01-02T06:37+08:00 关卡 C-1216-1479（9ff5c6b128）：调查：三种名字都无记录（generic 重载/with 参数/inline rewrite 仅集合身份），无替换 ruleCapturesOf 的集合；D-0102-56 裁另开 C-1216-1488 补检查器记录并删走查，本卡收口

## 2027-01-02T10:08+08:00 关卡 C-1216-1392（388bd7196a）：批三十三落 388bd7196a（合并 748950d49e，枝 37589de32b）：提交边界收紧；12 点名 464=463/1；提交代价 std::opt −0.05%、opt::optimize +1.07%（≤2%，load 45.2→23.9，run 094318_47040_gr4i）；四后端/-Changed NEW 0；R29/R30。

## 2027-01-02T11:55+08:00 关卡 C-1216-1478（3cc69cd813）：按名拒收顺序：named 564=561/0/3 四后端；-Changed 6984=6967/2/15 NEW 0；批三十四 3cc69cd813 落（枝 cd8336403c）

## 2027-01-02T11:56+08:00 1478 交回并落批 34（`3cc69cd813`）
- **1478（stream）**：枝 `lane/C-1216-1478-refusal-order` @ `cd8336403c`（父 `ca6829b5db`，21 文件 +773/−568，树净）；R29/R30 `20270102_112939_44296_oyh6` 564=561/0/3 四后端、ast 6896/0、doc-links 0、traces 0、binary sha `2843e0c2da20`；`-Changed -Backends all` `20270102_113231_46476_m1nj` 6984=6967/2/15，`[NEW] 0`（2 红皆 440 表：transforms.transpose_loop_condition_reads_state、modules.tiles.gpu_scope.placement_without_a_device；6 条 prl 超时随 1485 倒回全绿）；merge-tree `88f6fe0790` rc0；D-86 行在。
- **批 34 落 `3cc69cd813`**（11:51，p2 `d28d7ef79e50`=1478 的合并）；卡 1478 关。

## 2027-01-02T12:16+08:00 1518 开卡（1478 回顾小改）
- **1518**（language，D-0102-106 三，stream 接、1465 之后）：holdsPlacement 对每个函数都走函数体、嵌套会重走——树上 where 与 case func 两张旁表都空时直接不走（多数程序零成本）；随规则引擎区域匹配下一段带上（单独一笔即可）。

## 2027-01-02T13:20+08:00 新卡 C-1216-1520：官方示例复查（D-0102-121）
- **范围**：showcase/ 八目录（c1、c2、c3、c6、d4、d5、i2、s1）与 examples/models/naive-in-expert-out。
- **做法**：用 444 发布后的 develop，经 camel-remote 在构建机上按各 README 的小规模配置跑；不跑整层、不量性能；数据只用仓库里的生成脚本、不下载。
- **每目录四样**：① 能否跑通、结果与 PyTorch 对照是否在它自己 compare 的界内（跑不通给最小复现+诊断原文）；② c3 的 WALLS.cn.md 十三条逐条重判（已通/仍拒（诊断）/写法已变）；③ 哪些地方没用 0.3.0 的写法或为绕缺口写得别扭（文件+行号+本该怎么写）；④ 有没有测试计划盯着（没有的列出，先不加）。
- **交回**：一页给决策者，据此定缺口归哪条线。**只读+跑、先不改**；排本周、不抢 1465/1491/1500 的位；**现无空闲车道，空出即起**。

## 2027-01-02T13:25+08:00 D-0102-123：五个官方示例是 0.3.0 验收条件；1520 已派 pack-params
- **决策者传达负责人同意**：五个完整官方示例是 0.3.0 的验收条件（`docs/design/showcase/README.cn.md`，`aee70fadb1`，在 `origin/fsh-dev`）：字符级 Transformer 训练、自适应步长 Neural ODE、强化学习（环境与策略都用 Camel 写）、多工具智能体、概率编程。每例两配置：小规模进测试计划四后端；完整一配置产出 README 结果；写法只看对外文档、不绕路、缺口写三样（想怎么写/现在得到什么/最小程序）。**后四个初稿由决策者那边先写**，初稿到了再开卡派，**现在不排人**；**字符级 Transformer 以 1520 的 c3 结果为起点**。
- **1520 已派 pack-params**（它在等 1500，按 D-0102-122）：只读+跑，用 444 发布后的 develop；showcase 八目录 + examples/models/naive-in-expert-out；每目录四样（跑通/对照界内、c3 WALLS 十三逐条重判、未用 0.3.0 写法或绕缺口处文件行+本怎么写、有无测试计划盯着）；交回一页给决策者抄我；1500 落点后先交 1520 现状再回 1505。

## 2027-01-02T13:34+08:00 新卡 C-1216-1524：四份官方示例初稿试编与缺口核查（D-0102-124）
- **材料**：`internal/plans/showcase-gaps.cn.md`（`fsh-dev 0069d952c2`；快车道合入 integration 后可见）。内容：缺口清单 **甲 9、乙 14、丙 3** + 四份初稿原文（**Neural ODE、强化学习、多工具智能体、概率编程**；只照对外文档写成、未编译过）。甲＝语言设计要先定规则（带等待调用在 `clock` 上冲突、只有 `each` 解开等）；乙＝文档没写或前后不一致（14 条）；丙＝库里缺的（`assert`、第一个成功、结构体数组按字段取列）。
- **做**（一条车道、只读核查、不改 src、不改初稿写法）：① 四份初稿**原样编译**收全部诊断，逐条归清单编号（甲 9/乙 14/丙 3），清单外另列；**初稿自己写错**（文档写明没照做）**单列、不算缺口**；② 乙 14 条逐条写最小程序，**fvm/nvm/jit/prl 各跑一次**：能否编译、结果、四后端是否一致；**重点乙1（穿过函数内部 while 流反向求导；流的有限由谁判定、未知轮数残差怎么存）、乙2（数组与标量/数组的 `+ - * /`）、乙5（捕获函数形参的闭包求导；"代码未知"指什么）**；③ **甲1**：两个各 sleep 0.3 秒的独立函数调用，直接写 vs 写成 `each`，四后端各量一次墙钟（只看约 0.3 还是约 0.6，不作性能读数）；**甲2**：取消后体内后续的写做没做，四后端各记一次；④ **撞墙就停在那一处记下，不绕写、不补实现**。
- **树与读数**：444 钉住的那版或其后集成尖（`3aabf328e4` 或后），占一个普通席位；只跑这些小程、不跑整层测试；智能体示例只用本地模拟、不联网、不调付费接口。
- **交回**：一页，按清单编号列「实际行为 + 最小程序 + 诊断原文」，放工作站本地、正文发决策者（抄我）；甲类规则由决策者定，不给方案。**字符级 Transformer 仍归 1520，不重复做。**
- **派工**：排已有挡路件之后，不打断在跑车道 → **默认 grad-slow 交完 1517 后接**（13:34 已告）。

## 2027-01-02T13:57+08:00 C-1216-1520 复查交回（pack-params，只读）：8 目录 4 个跑不过；c3 train SIGABRT
- 树 `3aabf328e4`（=444 钉）；host tangshan88 `-Build release`；`-Tier all -Backends nvm,fvm,jit,prl`；主跑 `20270102_133610_46100_dtdm` **56 项 = 37 过 / 19 红（1 crashed SIGABRT）**；全文 `D:\Temp\1520\page.md`、原始 `D:\Temp\1520\fetched\`、fetch 在 `Camel-wt\review-1520\test\results\fetched\`。
- **跑不过**：c1/c6/d5 编译不过（`loop` 值现为每轮状态流，旧 `let (a,b) = loop …` 不成立：c1 `train.cml:104`、c6 `:120`、d5 `:140,:184` → `(loop …)->last`）；**c3 19 项 13 红**（**`train.stops_at_the_wall` SIGABRT**：`READING_REFUSAL {jvp,logits,rule,tensor:take}` 后仍走到空被调，`fvm/gotovm.cpp:1560 callBorrowed Guarantee: function != nullptr … GotoVM CALL resolved a null Function callee`，rc=134 —— **真缺陷**；10 个文件旧循环写法；`grow.probe_layer_norm_float` 诊断在 stderr 非 stdout）；c2 compare/bounds 过但 phases/implementations 红=Release 不录 profile（计划缺 `build=["profile"]`）；d4/s1/naive 过；i2 CPU 过、GPU `diffusion_step.gpu.denoise` `gap=9.299583e-11` vs 计划钉 `i2gpu gap=0`。
- **c3 WALLS 复判**：9 通 / 1 部分（take：探针过、模型 `logits` 的 `take` 仍拒）/ 1 仍拒（常量 f32 张量：`tensor:full` 无类型参数）/ 1 撤稿 / 1 仍潜在（端口 arity 被墙 14 挡）；探针 18：14 ok / 4 拒（10 真墙 idx_arr/access_key；11 写法已变 `${…:.4f}`→`format` 错；12 写法已变 `__div__` 需 `f32(sqrt(2.0))`）；WALLS/README 仍是 v0.2.42 读数。
- **③ 旧写法/过期**（文件:行明细在 page）：c1/c2/c6/d5 的 `slice`/`take`→切片/下标；c6 keyed random 已可、README 过期；d4 `let none: Node[] = []` 变通不再需要；naive README "f32(oh) 无张量重载" 过期。
- **④ 轮转缺口**：除 naive 外 showcase 都不在 fast 层；c1/c2/c3/c6/d5 无 selection 规则（`--changed` 选不中）；d4/i2/s1 selection 落全 slow 计划（`--changed` 只读 fast → 0 项）；只有 `-Tier all` 看得见；prl 只被 d4/s1 看到。**D-86 行**见 page。

## 2027-01-02T14:08+08:00 D-0102-131 派工：开 1528（官方示例改现写法）归 pack-params；1529（字符级 Transformer 余下四件）归 grad-slow
- **C-1216-1528（language，接 1520 结论，归 pack-params，1505 后接）**：c1/c2/c3/c6/d4/d5 按 1520 页③改现写法（循环取末值/切片/下标取/按键随机数/叶子编号），只用对外文档写法、别扭记缺口不绕；过期 README/WALLS 改成现状（写结果不改写什么）；每例留小配置进快层（**单例≤1s、四后端**，超时缩数据不放宽）、补选中规则、大配置留慢层、不加新例；i2 GPU 差 9.3e-11 先说明来源再定容差、不钉型号；c2 补 `build=["profile"]`；**一例一笔、绿一个交一个，c3 最后（等 1529）**。
- **C-1216-1529（language，归 grad-slow，1524 后接）**：① `take(m.emb,window)` 仍拒而单用已通——查差别补规则或走法；② 数组下标（`m.w[0]`/`idx_arr`）求导规则；③ 指定元素类型造常量张量（`full` 无类型参数写不出 f32）——先看 `zeros`/`ones` 写法、同族同写法、**签名过决策者再改**；④ 端口个数潜在问题前三件通后复现、在就修不在注明。验收：c3 完整训练四后端跑完、损失下降、与 PyTorch 基准误差内一致；拒绝类只留仍该拒的；规则补在求导规则库、不按名特判。

## 2027-01-02T14:04+08:00 关卡 C-1216-1520（2c0c1427a2）：官方示例复查交回（只读）：8 目录 4 个跑不过、c3 train SIGABRT、WALLS 十三条复判、旧写法/过期文档与轮转缺口逐条列；报告已转决策者（后续工作开 1527/1528/1529）。

## 2027-01-02T14:32+08:00 1524 交回（四份示例初稿试编）；D-0102-155 开 1537（第二遍试编译）
- **C-1216-1524 交回（grad-slow，只读）**：四份初稿四后端试编——neural-ode 1 错（甲5 `let ((loss, sol), g)`）、rl-cartpole 5 错（乙4/乙3×2/乙6/乙10）、tool-agent 4 错（乙7、初稿自写错 3）、prob 2 错（甲5；prob.cml 初稿自写错 2）。**归类**：甲5×2；乙3×2、乙4、乙6、乙7×2、乙10；初稿自写错 5；无诊断落进甲1–4/6–9、丙1–3。清单甲1–甲2、乙1–乙14 逐条读数（四后端一致；甲1 重叠只在 prl；乙1 流循环拒；乙2 数组×标量全通；乙3 `@` 只 f32/`linear` 权重 [in,out]；乙4 `var` 在 loop 内赋值后形状丢（b4g）；乙5 捕获字段函数值 `split` 拒 `__g_609__`；乙6 `stop_gradient` 在 laws；乙7 `clock=virtual` 有未文档；乙10 vmap 拒 with 参数、结构体批型；乙11 `matches` 在 rewrite、须显式标注、`ms[0].root` 不可读；乙12 `m['a']` jvp 拒 `map_idx`；乙13 树规范序；乙14 行缓冲）。清单外 5 条（var 形状丢、本地模块搜索不含导入方目录、matches never、`let f = scale<2.0>` 语法错、`@` 只 f32）。留底 `D:\Temp\1524-showcase.md`。**卡关**。
- **C-1216-1537（language，D-155）**：四份示例第二遍试编译（副本改五处自写错 + 临时拆嵌套解构/轴 `<1>`/`stop_gradient` 从 laws/`as`，逐处标缺口不算示例写法）；重点 Neural ODE 未知步数循环反向求导（状态推进+`->last`、不经流）四后端梯度对有限差分、RL prl 总时长、去 vmap with 后剩什么；只读 src。**→ grad-slow，排 1531 后**（同人）。
- **1529③ 半页（grad-slow）**：`full` 现状无 `::<T>`、固定 `float[...]`、`value: number`；提案 `export native func full::<T>(shape: int[], value: T) => T[...] pure when is_numeric::<T>()`（同 `zeros/ones/eye` 写法；`full([2],3)` 新推 `int[...]` 为唯一可见变化；备选 T 只从实参/期望来会推不出，不取）；`zeros_like`/`ones_like`（注释"typed like t"、签名固定 float[...]）同族是否并入 1529③待裁；未动文件。

## 2027-01-02T14:26+08:00 关卡 C-1216-1524（6d52323d87）：四份示例初稿四后端试编完成：甲5×2、乙3×2/乙4/乙6/乙7×2/乙10、初稿自写错 5；甲1–甲2、乙1–乙14 逐条读数四后端一致；清单外 5 条；留底 D:\Temp\1524-showcase.md

## 2027-01-02T14:36+08:00 D-0102-156：full 签名已过（含 like 族/转置批处理/库调用/整数叶子零/签名页）；1528 d4 落点
- **D-156① `full` 同意**：`full::<T>(shape: int[], value: T) => T[...] pure when is_numeric::<T>()`，`full([2], 3)` 交整数数组是对的；**`zeros_like`/`ones_like` 一并改**（结果元素类型与输入同：f32→f32、整数→整数；注释早这么写、签名对不上即缺陷）；**转置与批处理规则、标准库里靠 `float` 结果的调用处一起查**；**求导里给整数叶子造零以切空间类型为准**；**签名页重新生成**（生成物走 `docsgen/<主题>` 枝）。1529 card 更新（③ 含 like 族；done 列细项）。**→ grad-slow：1531 → 1529③（一笔）→ 1536③④ → 1537 → 1529①②④**。
- **D-156② 替换语句**：甲修好后四后端按原次序打印（`before/first/second/after`）；**乙出结果直接说"拒绝"还是"跑出错次序"；后者优先于 1519 其余各笔、单独先合**（已转 exec-unify）。
- **D-156③ fmt 第一笔**并入具名函数 DREF 产生处闭合最小块：同意，牵出新红即停、按原计划留第二笔。
- **1528 d4 落点 `08a196f1ff`**（快车道，p1 `12f6b4db36`+p2 `3b3daf22ba`，含 `e18b71e4cc` 与 ast_hashes 1 行，moved +1 `search.small`）。**⚠ 尾注：`showcase_d4_mcts/search.win` 在 `showcase_d4.plan.toml` 声明两次**（59 行只 `timeout_ms` + 68 行完整条目）→ 令 pack-params 确认/清理。

## 2027-01-02T15:10+08:00 D-0102-173：张量参考页例子 + 四处补齐（语言线五卡）
- 决策者派工：张量这组按 `docs/reference/stdlib-tensor.cn.md`（随 fsh-dev 进来）补齐，字符级 Transformer 要用，一条一笔：
  - **C-1216-1539**（最先做）：`scripts/check-doc-snippets.mjs` 跑参考页全部例子，末尾训练循环四后端各跑一遍报损失是否下降；页写错改页，代码没做到的归 1540–1543，不加进待实现名单。
  - **C-1216-1540**：`@`/`matmul`/`linear` 声明 f64 实现只 f32 → 补 f64 前向+求导（四后端）。
  - **C-1216-1541**：三维以上两边秩已知的 `matmul` 求导被拒（多头注意力 `q @ transpose(k)`）→ 批维广播转置律写一条通用、不按秩分情形；`matmul_transpose_rank_three` 拒绝→有限差分对照。
  - **C-1216-1542**：`tensor.cml` 签名与实现不符（softmax/log_softmax 的轴、reshape/unsqueeze/permute/concat 配置圆括号 vs 实现尖括号；逐元素注释称取较宽类型 vs 实现拒绝；`nn.cml` embedding 下标 f32）→ 签名改与实现一致、重生成签名页、再核一次签名与算子定义参数落哪边。
  - **C-1216-1543**：`vmap` 补 linear、softmax、log_softmax、layer_norm 规则。
- 排序：**full/zeros_like（1529③）在前，同一个人（grad-slow）接着做**；grad-slow 队列：1531→1529③→1539→1540→1541→1542→1543→1536③④→1537→1529①④→1538。有车道空出来再接（现 dev 14/14 满）。
## 2027-01-02T15:40+08:00 D-0102-176：张量组拆车道（grad-slow 只留求导）
- **grad-slow 只留求导**：1531 → 1529③ → **1541** → 1536③④ → 1538（1539/1540/1542/1543/1537 移出；1544 暂不归它）。
- **1537 + 1539**（不改 src、不用构建、用保留安装；1537 第二遍试编译、1539 参考页例子+训练循环四后端报损失；被 1531/1527 挡住的照实写挡在哪条）→ **先空下来的一条车道**（fact-query 1498 交回后、或 graph-fuse 1410 交回后；谁先绑谁得，两件一起）。
- **1540、1542、1543** → **另一条空出车道**，同一人；**1542 先做**（`tensor.cml` 签名与实现对齐+签名页+参数落边核对），然后 1540（f64 `@`/`matmul`/`linear`）、1543（vmap 四规则）。现定：fact-query→1537+1539；graph-fuse→1537+1539（若未绑）否则 1542→1540→1543；tools-cleanup→1527（若被绑走则 1542→1540→1543）。1544 留队尾给下一个空出车道。顺序按谁先空谁先接，不打断手上活。

## 2027-01-02T14:56+08:00 车道落位（D-0102-176）
- fact-query 已绑 **1537**（1539 一起做；两件不改 src、用保留安装）；graph-fuse 1410 交回后接 **1542→1540→1543**（1542 先，同一人；与 fact-query 对齐 `docs/reference/stdlib-tensor.cn.md` 与 `tensor.cml` 签名口径）；tools-cleanup 1513 复量后 → 1527；lane-refcount-c1b → 1544 后 1545。**grad-slow 只留求导**：1531→1529③→1541→1536③④→1538（不变）。1498 交回 `37d055e7f8` → 批 43。

## 2027-01-02T15:16+08:00 1529③ 落地报告照准（full::<T> + like 族随输入）
- grad-slow 报 1529③ 方案（换底 `372feb69a9`、树净、未动代码）：① `src/stdlib/tensor.cml` 加 `export native func full::<T>(shape: int[], value: T) => T[...] pure when is_numeric::<T>() from 'tensor:full'`、@example 移来；② `creation_ops.cpp` `full` resultDoc=`T[...]`+`elementFromCall`+`fullInfer` 取 `ctx.callElement()`、`OpDef.elementParam`（full=1）；③ `registry.cpp#resolveForCall` elementFromCall 分支补 `elementParam` 取 `norm[elementParam]`（`full([2],3)` 的 T 由声明推得、否则丢静态 extent；`resolveWith` 不变）；④ `gradient_ops.cpp` like 族仅 `resultDoc="T[...]"`；⑤ `signatures/tensor.cml` 删 full 行、like 族改 `::<T>`；⑥ `rulesets/jvp.cml` `jvp_zeros_like`/`jvp_ones_like` 泛化 `::<T> when is_float::<T>()`（切线 `dt: T[...]`、零 `dt * T(0.0)`；transpose 规则不动、vmap 无规则）；⑦ `scripts/stdlib-reference.mjs` EXCEPTIONS.parameter 加类 + `full (tensor:full)#parameter`（声明 value:T vs C++ 注册 value:number；否则 `--verify-ops` exception drift 退 1）；⑧ 依赖 float 的库调用已查。期望：`full([2],3)` int[2] 静态形状保留、`full([2],3.0)` float[2]、`full::<f32>([2],1.0)` f32[2]、`full::<f32>([2], v_float)` 拒、`full([2],true)` 拒；like 族随输入含 int；jvp like 族 f32/f16/bf16 起通、grad 不变。计划：tensor.plan +2、rulesets.plan +1、拒例、autodiff 整数叶子零；签名页重生成走 `docsgen/full-element-type`。
- **裁：准**，附：EXCEPTIONS 只动那一处数据、当轮报决策者（否就回退该行）；**与 graph-fuse 1542 交叠**（同改 `tensor.cml`/`signatures/tensor.cml`/签名页）——先对齐文件、谁后落谁换底重生成签名页；R29/R30/-Changed NEW 0 vs 443/AST/guards/traces/merge-tree 对 `372feb69a9`；交回 seat-1 进批 44。
## 2027-01-02T15:19+08:00 关卡 C-1216-1537（372feb69a9）：只读第二遍试编译：Neural ODE 副本编译过、nvm/fvm/prl 跑完（jit 训练 300s 超时），标量 k 梯度四后端同（~1e-8）、theta 梯度恒 0 新卡 1546，固定 Theta 的 optim.update 报 ReturnNeedsConversion 新卡 1547；RL 剩甲7/丙3/甲5；智能体 with_timeout 缺（乙7/A4）、timed 5.33s 首断言失败、prl 总 5.81s；prob 停甲3/甲5；报告 D:\Temp\1537\report.md、草稿 D:\Temp\1537\work；无 commit。

## 2027-01-02T15:19+08:00 关卡 C-1216-1539（372feb69a9）：只读：check-doc-snippets 5/5 片段编译过、0 stale、0 pending；5 段×四后端 rc0 与页注释一致；训练循环四后端一致 2.8467→0.010582（末 0.010415，损失下降），nvm/fvm/jit/prl 墙钟 3.06/2.23/1.84/2.15s；页无错不改页、无 docsgen；缺 1540–1543 是代码缺口；报告 D:\Temp\1539\report.md。

## 2027-01-02T15:18+08:00 1537/1539 交回（只读，无 commit）；1537 闭卡、1539 闭卡；新挡点转 1546/1547
- **1539 闭卡**：`check-doc-snippets --pages docs/reference/stdlib-tensor.cn.md` 在 `372feb69a9` 页 → **5/5 camel 片段编译过、0 stale、0 pending**；5 段 × nvm/fvm/jit/prl 全 rc0、输出与页注释一致；**训练循环四后端一致：step0 2.8466812611909407 → step99 0.010581437521177905，末重算 0.010414974906104657（损失下降）**，墙钟 nvm 3.06/fvm 2.23/jit 1.84/prl 2.15s；**页无错、不改页、无 docsgen**；1540–1543 仍是代码缺口（已与 graph-fuse 对齐）。报告 `D:\Temp\1539\report.md`。
- **1537 闭卡（只读第二遍试编译）**：Neural ODE 副本编译过、nvm/fvm/prl 跑完（**jit 训练 300s 超时**停在 iter 180 后）；标量 k 梯度四后端同（−1.5755074781 / exact −1.5755074685 / fdiff −1.5755074677）；**theta 梯度四后端恒 0、loss 200 轮恒 3.670560 → 新卡 1546**；固定形状 Theta 下 `optim.update<Theta,Theta>` 报 `ReturnNeedsConversion`（optim.cml:162，6 字段丢形状）→ **新卡 1547**；RL：去 vmap 的 with 后 `rollout` 得 `Step[?,?]` 不能标注 `Step[][]`（甲7），剩 `steps.obs` 取列（丙3）、元组赋值（甲5），未运行；智能体：`with_timeout` 缺（乙7/A4），临时删后四后端跑 `timed` 5.33s 首断言 `<1.6` 失败、prl 总 5.81s（nvm 5.73/fvm 5.78/jit 6.03/prl 5.81）；prob：修 `}!` 后停 GAP-2 甲3 `UnknownResource: rng`，main 停甲5；五处自写错按副本改；**1531/1527 未直接挡住任何一份**。报告 `D:\Temp\1537\report.md`、草稿 `D:\Temp\1537\work`。
- **1546/1547 新卡（开在 defects，defects 名额满转 language）**：1546 未知步数循环反向对模型参数 theta 梯度恒 0；1547 固定形状结构体 Theta 的 `optim.update<Theta,Theta>` ReturnNeedsConversion；→ fact-query（闭卡后接）。

## 2027-01-02T15:20+08:00 D-0102-179：1546 最要紧（先缩最小例）；jit 超时开 1548；full 例外表改注册
- **1546（悄悄零梯度）只 fact-query 做，构建机排队排前**：① 先缩最小例——标量 k 梯度对、theta 梯度 0，差别在哪，逐项换掉（数组参数、结构体字段、经函数值传入、`loop … while` 里读捕获、`stop_gradient`、`->last` 之后），**一小时内报**缩到哪、差分值、**已发布版是否同样**；② 修时问两句：方向在哪一步丢的、那一步为什么没报拒绝；**"没有方向就当零"只有能证明该值与参数无关才可以给零，证明不了要点名拒绝**；同写法列齐一起改；③ 判据：四后端与有限差分一致、最小例进快层、再跑 `neural-ode` 副本看损失下降。
- **jit 训练 300s 超时**（其余三后端跑完）：量编译 vs 执行各多少秒，另开卡 **C-1216-1548（language，排 1547 后）**。
- **智能体 5.33s 没并行起来**与 `sleep` 写时钟有关、规则在等答复：先不动；`with_timeout` 也等它。
- **`full` 例外表**：不加例外——改算子注册让它写 `value: T`，与声明一致；**注册确实写不出类型变量时才保留那一行，并写明缺什么**（→ grad-slow 1529③）。
- 1539 训练循环损失降下来：决策者认可。
## 2027-01-02T15:39+08:00 关卡 C-1216-1528（08a196f1ff）：s1/d4 已落（d4 08a196f1ff；s1 84a798582e）；余下 c1/c2/c3/c6/d5 另开 1551

## 2027-01-02T15:41+08:00 1528 关（s1/d4 已落）；余下 c1/c2/c3/c6/d5 开 1551（after 1505，c3 另等 1529③）
- 提醒"枝已合入、卡还开着"：C-1216-1528 的 s1（`84a798582e`）与 d4（`08a196f1ff`）已落 integration → **1528 于 `08a196f1ff` 关**（结果：s1/d4 已落，余下另开）。**d4 尾注**（`showcase_d4.plan.toml` 里 `search.win` 声明两次）并入 1551 一并清。
- 新卡 **C-1216-1551**（language，pack-params）：1528 余下 c1/c2/c3/c6/d5 按 1520 页③改现写法、过期 README/WALLS 改现状、每例快层小配置+选中规则、c2 补 build=["profile"]、一例一笔、c3 最后；**after 1505**（1500 落 → 1505 落 → 1551；c3 另等 1529③）。- **补正**：1528 原单余例是 **i2、c1、c2、c3、c6、d5**（i2＝差 9.3e-11 的来源说明与容差、不钉型号；d4/s1 已落）；**1551 名单已补齐含 i2**（pack-params 指出我 15:41 条漏写 i2，准）。
## 2027-01-02T15:51+08:00 改序：pack-params 空档先做 1551（不等 1500），1505 等 1500 落点再插回
- 1500 现等 1550 先合、可能还要一阵；1551 的 i2 与 c1/c2/c6/d5 是示例/文档/计划面（快车道、不占编译）→ 先出：**i2 的 9.3e-11 来源与容差先做（不钉型号），再 c1/c2/c6/d5、c3 最后**；一例一笔、绿一个交一个、严格对外写法；1500 落点时 ping 它，做到一半先把当前一笔收净再切 1505。已绑 dev/C-1216-1551（lane/C-1216-1551-showcase-rest）。
## 2027-01-02T15:53+08:00 D-0102-184：1546 修法退回——先修反向"分支臂整值被跳过"，array.mean 委托不能当修复
- 不能停在"array.mean 改走 tensor_mean"：那是绕开出错的写法，用户自己写出同样形状的代码仍会悄悄得 0。
- **根子在反向那一步**：**值作为一条分支臂的整值流出时被跳过、又没有拒绝**。**先修这一处**（臂的整值照常接收余切）；**判据＝不经 array.mean 的最小例**：一个 if 的臂直接交出整个数组（或经 flatten）再求和，**四后端对有限差分**。
- **"跳过而不拒绝"的出口**改成：**证明与参数无关才给零，否则点名拒绝**。
- array.mean 改委托若本来更直接，**可留作另一笔**并说明为什么；**不能拿它当修复**。**已发布版是否同样**写一句。
- 其余照旧：换底 d3c6d1e9de → 四后端 + -Changed NEW 0 对 443 + 点名 + AST/R29/R30/guards/traces/树净/底尖/merge-tree；neural-ode 副本损失下降四后端；jit 300s 归 1548。
## 2027-01-02T15:58+08:00 1551 第 1 例 i2 绿（1ed68e3e5c，快车道交 seat-1）；c1 接做
- 枝 lane/C-1216-1551-showcase-rest@1ed68e3e5c（底 2f46fb1658；树净）：test/plans/feat/showcase_i2.plan.toml 加 fast 条目 diffusion_step.small（seed7、steps=2、lr=0.02、t=1；四后端 nvm,fvm,jit,prl；backends_agree+expect_stdout_exact+verify 三行 1.202875→1.103411、trained 1.020298）；GPU 条目断言 gap==0→**gap<=1.6e-5**（64×(5e-4)²；u=2^-24、16 项点积喂 8 项点积推导写在计划注释/README；设备 matmul 递增 k fmaf 链、主机分块 GEMM 面板累加器，依 src/stdlib/tiles/notes/numerical-contract-audit.md 不承诺逐位相等）；showcase/i2-diffusion-step/README{,.cn}.md 记现状 gap=9.299583e-11（RTX 3090 sm_86）与来源；test/plan-selection.json i2 规则注释改现（快层两跑四后端，慢层 default+prl）。
- 读数（host tangshan88，-Build release -Tier all -Backends nvm,fvm,jit,prl -Jobs 8，run 20270102_155630_24940_1lth）：total 8/pass 8/fail 0/skip 0，exit 0；fast 四后端 135.4/127.9/128.9/141.9 ms；slow 3 条+gpu 1 条 pass（gpu cpu 638.2 ms）；ast-hashes/doc-links pass、traces 仅报告、树检查 0 前后差；host 非静默（load 74.2）只当对错不当耗时。
- **R29 单列（放宽点名）**：test/plans/feat/showcase_i2.plan.toml GPU 条目 gap==0→gap<=1.6e-5；依据 numerical-contract-audit.md + README 推导；fast 新条目属新增；plan-selection.json 注释对齐。
- d4 尾注已清（现尖 showcase_d4.plan.toml 只有 1 处 search.win；悬空 stub 已由尖上 324a88f529 删）；s1/d4 的 selection 规则注释旧写法在 c1 那笔一并改。**下一步 c1→c2→c6→d5→c3 最后**。
## 2027-01-02T16:39+08:00 1551 c2 落：c7a80b3b98（16:38；快车道）；moved 9438→9439 +1
- p1 018a4ca8e0 + p2 ba4a66cebf（= c2 修正版：train.cml 头注释/未用 take import 两处 + AST 行 ccf4cf5bdbe71e75；旧 e9e5224e62 作废、16:28:46 push 前拦住未落）；diff 018a4ca8e0..c7a80b3b98 = 8 文件 +254/−121；moved 9438→9439：+1 showcase_c2_mlp_mnist/small（0 removed/0 moved）；total 179.1 s；ls-remote==origin==seat ✓。
- 读数：run 20270102_161602_10548_2exe 4/4、四后端 CPU 591.2/695.9/879.4/892.2 ms、AST 重记 run 20270102_162902_41620_m1yi；R29 无放宽（新损失界 1e-5 相对+依据）、R30 src 0；慢层 perf/showcase_c2 2 pass/0 fail/2 skip（phases、implementations 跳）；c2 compare: PASS。
- **c6 判定（我）**：照 1520 页③ 键式 normal::<f32>，Python 对照侧用 q1/c1_monte_carlo.py 先例复现同一组 Philox/Box–Muller；不保留旧 eps 数值；重跑 standard 更新 README/RESULTS；R29 单列。pack-params 报 c6 慢层绿：init 2.38e-8、step0 2.14e-8、最坏 step700 2.53e-7、final 2.79e-7、recon 3.08e-7；新 standard 数 init 9.999570847/step0 11.179568052/worst 2.830340147/final val 1.919612288/MSE 0.195143819/KL 1.724468470；train 0.433 s vs 1.827 s、mem 95.8 vs 656.3 MiB、compile 1.147 s。c6 快层 nvm 1138.5 ms（load 122）→ 最终 combo 再量，如实报。
## 2027-01-02T17:11+08:00 关卡 C-1216-1559（2a887fc304）：已结：非 d5 改写、非每步重建树、load 小头；疑引擎版本/每步小算子成本（未证）；旧版本/算子级对照另卡 1561

## 2027-01-02T17:12+08:00 1559 结：d5 24× 非改写所致（探针 A/B/C/D）；余疑引擎版本/每步小算子成本（未证）→ 1561；1551 五例全落（c3 等 1529③）
- **探针**（`probe_d5_attr.cml`，同进程同 load，`std::nvm`，4 段各 400 步，run `46780-20270102165713`，load 54.95→59.26，非静机只作同进程相对比较；数据本地 `make_data` 风格 64 样本 `.dat` 传输；探针删除、仓库无改动、R29 无/R30 0）：A 现写法（`take(p.emb,[id])` 动态 id、每步重建树）**1.747 s / 4.37 ms/步**；B 旧叶子（`onehot @ p.emb`，其余同 A）**2.781 s / 6.95 ms/步**；C 现叶子、树循环外建一次 **1.856 s / 4.64 ms/步**；D take 常量 id **0.836 s / 2.09 ms/步**。
- **判读**：① take 非元凶（旧写法叶子在当前引擎 6.95 > 现写法 4.37）；动态 id 比常量慢 ~2×（A vs D）但新写法整体仍快于旧写法；② 每步重建递归树≈免费（C≈A）；③ 旧程序来源在当前引擎也 6.95 ms/步 → 0.264→6.454 s（24×）**不能归给 d5 改写**；④ 主机：旧读数 2026-10-20 Windows 工作站 v0.2.15/PyTorch 2.14.0+cpu，新是共享 32 核 Linux load 80.85 v0.2.52/PyTorch 2.14.1+cu130；load 60–80 单线程 wall 慢 ~2–3×，解释不了 24×（按 2.5× 折旧仍差 7–10×）；⑤ 余疑**引擎版本/每步小算子成本**（同向：compile 0.032→0.233 s 7×；c6 batch32、c2 快 → 大张量路径没问题，慢在单样本百级小算子）；**未证**（无 v0.2.15 旧安装；不建旧树）；⑥ 旁证：combo load 68.58 下 d5 仍慢（perf CPU 19.8 s/墙 20.9 s），排除单次 load 偶然。
- **处置**：1559 结（结论如上）；**不回头改 1551 文本**（d5 未落，改要新 sha）；**1561**（language，after 1559）：旧版本对照（需另建旧树）或算子级 A/B（单 cell 64 次 `[1,8]@[8,8]` vs 1 次），归因到版本/算子；不建旧树优先。
- **1551 五例全落**（i2 `078c929228`、c1 `b2ddb35142`、c2 `c7a80b3b98`、c6 `59df5425fe`、d5 `2a887fc304`）；**c3 仍等 1529③**（grad-slow 链），WALLS 随 c3；1559/1561 见上。
## 2027-01-02T18:41+08:00 关卡 C-1216-1546（668f80c448）：落 668f80c448（批 47）：theta 梯度修（分支臂整值/PICK 依赖/case Func/array:elements VJP）；-Changed 93b98 12 plans/1531 NEW 0；theta 4/4；neural-ode 副本四后端 exit 0；R29 仅注释 4 行、R30 src/compile 0。

## 2027-01-02T18:58+08:00 D-0102-195：1561 结论收窄（不关；"不是版本变慢"未证成）+ 开 1565（算子 13 µs 花在哪）
- 1561 收窄：今天比的三份安装（445 前 `f265`/446 后 `61a2`/当前 `571d…`）都是**今天**的 build → 只能说"今天几版之间没变"；**24× 旧读数是 2026-10-20 的 v0.2.15、工作站**，未同机复测 → **不能写"一直如此"、不能写"不是版本变慢"**；**卡 1561 不关**，结论记此一段。
- 一次 `[1,8]@[8,8]` ≈13 µs 本身不合理（真正算术 <0.1 µs）→ **开 1565（language，性能）派 pack-params**：a) 工作站上 Release、低优先级、≤半核、只用本车道树：v0.2.15 与当前尖同循环同机 ABBA 轮流、四后端都量；旧版建不起来写清卡在哪、换最近可建旧版；b) 当前版采样剖析拆 13 µs：取算子/查形状/分配结果/引用计数/调矩阵库/线程池，**先报明细不改**；c) 旧版明显快 → 按版本二分到引入的合并（算缺陷，不算优化）。**不新建 `internal/reports/` 报告**（文件数近上限），结论进 language history 一段。
- 1564 定位同意：修在"臂链首接上入口"那一处；**不要用"有分支就不化掉"来躲**。
## 2027-01-02T19:44+08:00 关卡 C-1216-1547（f53c895b11）：Landed f53c895b11 in batch 49.

## 2027-01-02T19:44+08:00 批 49 落 `f53c895b11`：1547 关（固定形状 theta）
- **1547（fact-query，language）关闭**：`4c44e5249e`（基 `668f80c448`，1 笔 4 文件 +63/−18）；根因 `sgd_leaf`/`decay_leaf`/`adam_leaf` tensor 臂 `f32[?]`/`f64[?]`（rank-1 open-rank）→ rank≥2 open-rank helper 丢形状 → `ReturnNeedsConversion`；三处改 `[...]`；新例 `optim.fixed_shape_theta` 四后端 PASS；`-Changed -ChangedBase 668f` 10 目标/7242 例 = 62% <2/3 **合法未跑**：7220/6/16、6 旧红（graph_read_facts、export_each_if、index_semantics、tiles gpu_scope、graph_inline、transpose_loop_condition_reads_state）、**NEW 0 vs 447**；AST/doc-links/traces/guards 0；R29 无；R30 src/compile 0；mt 对 `71dabcb1dc` 净 `a2ad73d561b6`；直接进 49（基后仅 docs/记录）。
- fact-query 转 **1548**（neural-ode jit 300s；基 `71dabcb1dc`/届时尖；绑 1548）。

## 2027-01-02T20:17+08:00 关卡 C-1216-1529（b0e59eea70）：Landed b0e59eea70a2 in batch 50.

## 2027-01-02T20:17+08:00 批 50 落 `b0e59eea70a2`：1529③ 关（写回/填充收窄）
- **1529③（grad-slow，language）关闭**：`7596e11598`（底 `9209357082`，`-Changed` 59/453 计划=13% **合法**、9674 例 pass 9637 / fail 8（全既有）/ skip 29，**NEW 0 对 447**；AST slow `frontend.ast_record` 1/1 pass、`-Generate` stale 0；冷/热/`--no-cache` 16/16 逐字节一致 + 3 拒例三态同；guards 0 above baseline、traces-commits 0（traces root 既有红 `test/tools/tree-guard.mjs:226`）、doc-links ✓、mt 对底 rc0；树净、探针已删）。**首跑两个 NEW + 2 fill 回归**（`resolve(concrete)` 过宽 → `native.full_value_type` 放行）→ 收窄为"只有 `concrete` 仍含未写变量（rest pack 元素）才走普通 `resolve`+`settle`"，`fill_with_pack_element_type`/`fillslots.permuted_order_runs` 恢复；定向 13/13；终跑对基 `71dabcb1dc` NEW 0；基 `71da→9209` 只 records/internal/scripts/test-tools，读数对交回底有效，mt 重算。R29 含 **"EXCEPTIONS 未加行"单列说明**、R30、D-86。**docsgen `dea1f282ad`（`docsgen/full-element-type`，2 docs 文件）随 1529③ 落点合并**（落点后合，避免 stale）。
- **1565 进行中**（pack-params）：(b) 工作站 Release 剖析 4283 样本（分配 14.7%、系统未解析 28.2%、循环/图执行 23.1%、查形 7.8%、矩阵库 7.2%、取算子 6.8%、引用计数 5.7%、线程池 0；13 µs 无单一主项、算术非主项、按份额映射）；(c) 二分：0302（12-04）快、d064（12-11）快、1484（12-19）慢 → 区间 **(12-11, 12-19]**；**无 loop 递归对照**：尖 vs v0.2.50 单算子仅 1.4×（3.94 vs 2.86 µs 等）、循环每轮 8–10× → 慢在循环执行机构/loop 状态每轮处理；12-15 点在建。

## 2027-01-02T21:07+08:00 D-0102-203 ③（1565）：区间收得好，继续切；切到单个合并时报"哪笔、改了什么、每算子多出的时间花在哪"；早期崩溃已修不再追
- 1565 停在 (12-16 20:12, 12-17 06:58]；在切 12-16 21:03（`c874780d0b5`）→ 按快/慢再定 (20:12,21:03] 或 (21:03,22:13]；12-16 22:13 探针崩（循环内 `slice(x,0,k,k+1)` 访问冲突、12-17 06:58 已修）作崩点，**不再追**（最终报一句带过）；之后逐点收窄到单个合并提交，并报"哪笔/改了什么/每算子多出的时间花在哪"；12-17→12-19 的小步也照切。不自己开卡/改代码；1505 等 1500。

## 2027-01-02T21:20+08:00 1565 单合并三件（12-16 21:02 `8c4ef561749`）；D-0102-204 开性能卡 1580（after 1565，owner pack-params，0.3.0 前必修）
- **1565 引入合并 = 12-16 21:02 `8c4ef561749` Merge lane/loop-stream-delivery-while-only**（好/坏对=12-16 20:12 `a220ef694c` 好 / 21:02 坏；中间 20:15 `ffda1f1a8ba` 仅 2 docs + coverage 表、无 src）。关键提交 `dc58e34b58` "deliver a while-only repetition as a stream wherever it stands"、`93147cd191`；改面 `builder_control.cpp`、`storage_reuse.{h,cpp}`、`stdlib/{opt,analysis,stream}.cml`、examples/tests；语义=while-only 循环作为 stream 交付（loop 值=交付序列）。
- **三件**：① 哪笔/改了什么（上）；② 证据：21:02 点 probe-e5 两趟同崩（与 21:03/22:13 同窗），20:12 不崩；崩免疫单层 L'（同窗低载）：12-15 1.20、1216 10:26 1.08、**20:12 1.14**、**21:02 3.0（2.6×）**、21:03 2.0、22:13 2.6、06:58 2.6、尖 2.4；状态/载拆（probe-single2）：Sc 0.53/0.68→1.64/2.58（3.5×）、Ap 0.64/0.73→1.61/1.76（2.5×）、Aa 1.36/1.27→2.20/2.67（1.8×）；probe-e5 同窗：20:12 S 2.09–2.18/T 1.46–1.51/L 1.12/T8 1.56–1.63/S8 1.54–1.55/B 1.93；06:58 S 6.15–6.23/T 5.39–5.50/L 4.79–4.80/T8 2.28–2.30/S8 2.10–2.12/B 5.38–5.54；尖 S 6.80–7.00/T 5.85–6.04/L 5.20–5.22/T8 2.30–2.44/S8 2.26–2.30/B 5.84–6.00。③ 每算子时间：**(i) 每 while 轮固定开销**（标量状态轮 0.6→2.1=3.5×、tensor 状态空转 0.68→1.7=2.5×、tensor 加 1.32→2.4=1.8×）；**(ii) 嵌套内层循环轮**：L 1.12→4.79（4.3×），比单层轮再 ×1.6–1.8（内层在 step 循环里每轮走流交付更贵）；**(iii) 直线段** T8/S8 只 1.5×/1.4×（+0.6–0.7 µs/步），大乘段 B 1.93→5.4（2.8×/步）→ **不是算子本身变慢**，是 while 轮/内层循环每轮的交付+状态（分配/拷贝）开销；tip 剖析 loop/graph 23.1%（nodesOfTopo 5.3%/runLoop 3.4%/kindOf 2.9%）、alloc 14.7%、system 28.2%、refcount 5.7%、shape 7.8%、operator 6.8%、tensor.cmo 7.2%、线程池 0。**归因**：该笔贡献≈单层轮 2.3–2.6×+内层每轮 ×1.6–1.8≈4.3× 全部；**12-17 06:58→尖同载只 +10–13%**（S 6.2→6.9、L 4.79→5.20、T 5.4→5.9）；此前"12-17→12-19 小步 +40–50%"是 12-19 高载（60–93）读数、**撤回**；refcount/计数层（12-18 19:26 value-repr `applyRefActions`、22:22 value-repr-next、01-02 runLoop/计数层）是叠加小层。**回归在尖仍在**（20:12 vs tip：S 2.1→6.9、T 1.47→5.9、L 1.12→5.2、B 1.93→5.8，3–4.6×）。
- **D-0102-204（已回执 taken）**：1565 按缺陷处理，开 **C-1216-1580**（language，after 1565，owner pack-params，**0.3.0 前必修**；语义不动——while 值=流这条对，错在执行没跟上）。决策者读码判断：`builder_control.cpp` 把那笔的 while 一律改成交付流，而"只有最后一项被用到就不逐轮交付"的既有事实（`loop.h` `lastOnlyCollections`、`terminal_readers.h`、`sequence_use`）是给收集成数组的循环写的、**流这一路没用上它**，所以每轮付交付钱——先验证再动手。**1580 五条**：① 查探针循环结果怎么被用（`->last`/`last_or`/别的）与尖上执行计划是否流交付，给计划原文；判断错了说错在哪、按实际原因修；② 成立则同一条事实对数组与流用**同一处判断**（流所有使用只问末项/是否为空/共几项→普通循环、状态留手、不建流、不逐轮拷贝分配；**四后端读同一结论、不各判各的、不按函数名认 `last`**）；③ 真逐项消费的流：量单轮固定开销（分配/拷贝/查图）；`nodesOfTopo` 5.3%、`kindOf` 2.9% 运行期说明每轮还在走图→该在执行计划里算好、查出调用点一并修；④ 判据：单层标量轮、张量轮、嵌套内层循环回 **12-16 20:12 版 1.2× 内**（差则逐项说明）；fib 与 GPT 训练步不慢；流原用例（逐项消费/提前停/写后读）全绿；求导后的循环也作探针；测速只在工作站、低优先级、≤半核；⑤ 引用计数约一成叠加继续量、写进报告、**不在本卡修**（归 refcount-default）。**流程：先交①结论+半页做法，决策者看过再改代码**；1565 最终报（含 12-18 19:26 refcount 层测量 ≈21:45）先交，再 1580。已开卡 1580（199 字）并告 pack-params。

## 2027-01-02T21:28+08:00 关卡 C-1216-1548（26a9ff0301）：落 52（26a9ff0301；枝 f35e56e431）；四后端 20 步 loss 3.6706→0.1004、丢梯度保持初损；test-only +107。

## 2027-01-02T21:28+08:00 批 52 落 `26a9ff0301`：1548 关（4 后端 20 步固定、test-only）；1569（闭包泛型等实例化）随 52 落
- **1548 交回**（c1b；`lane/C-1216-1548-neural-ode-jit-timing` @ `f35e56e431`，基 `242690816424`，1 笔，3 文件 +107：`test/cases/modules/optim/neural_ode_training.cml` 96 行、`optim.plan.toml` +10、`ast_hashes.txt` +1；**src 0**；`-Changed 183/183`）。**内容**：固定形状 Theta 经自适应求解器 + `optim.update` 跑 20 步；**四后端 loss 3.6705601662466316 → 0.10040067857302361**；theta 梯度丢失时 loss 保持初值（防"悄悄零梯度"）。修 300s 超时口径：编译 vs 执行分开量、把训练步数钉住。**闭卡 commit = `26a9ff0301`**。
- **1569**（defects）随 52 落（枝 `827ea6c007`→`d8568c3ecbbb`）。

## 2027-01-02T21:33+08:00 D-0102-205（language，已回执 taken）：1580 做法同意、四处改、拆三枝；1565 交代完自绑开工
- **决策者原文要点**：① **不在前向图上打标记**——"建计划前标 `kGCNodeFlagTerminalRecord`、值类型改 `(terminal, rounds)`"等于没写变换却改了用户的图（同程序图会因跑不跑而不同）；改为**计划里的结论**：计划问一次"这条交付序列是否只被终读"，**记在 `ExecLoop` 上**，连同读者从哪个槽取末值、轮数；**图不变**；JVP 造的终态记录是变换自己产出的图，照旧；计划对两种来源给**同一个 `terminalRecord` 执行形**，四后端只读它。② **事实只留一处**：`planStateComponents` 与 `collectionReaders` 各取一段的判断收成**一个函数**，数组收集与流交付都问它；JVP、split 里两份照抄的读者判断也改问它，**别再抽第三份**。③ **执行位置守住**：流的各轮在有人消费时才跑；直接跑循环时，轮里有写/会失败/有等待的，**必须在读者位置、读者所在臂里跑**；读者臂没走到就不跑；**只有纯循环**可在自己位置跑；**问轮数要把带写轮全跑完**；**问是否为空按现有 `is_empty` 规则跑到哪轮就到哪轮、不多跑**；三条最少用例钉住：带写循环只取末项、末项读在没走的臂里、某一轮失败。④ **库层**：`last`/`last_or` 与流上的计数改逐项拉取、只留一项、不 collect——**先单独交一枝合入、读数单报**；计划那步**第二枝**；**`nodesOfTopo` 每次换被调图重建整张向量归第三枝**、答案放进计划、与前两枝不缠。**判据照 ④**；**另加**：空流取末项报错与 `last_or` 默认值和现在**逐字一致**；**引用计数模式下三个探针也跑一遍**。**"1565 交代完就自绑 1580 开工，不用再等。"**
- **执行**：1580 卡面已重写成三枝口径（do/done 见 cards.toml；原五条 ①结论+半页做法已交、见前条）；"1565 交代完"= 1565 最终回执（26a9ff0301 探针同窗 + gates + `--changed --list` + 树净 + mt）交回后，pack-params 自绑 1580（`lane/C-1216-1580-…`，三枝名以卡号开头：native-last / terminal-record / topo-vector），①先落，②③随后；三枝都取开工时最新落点为底。已转 pack-params 全文。

## 2027-01-02T21:52+08:00 26a9 新回归/O(n²) 急报（pack-params 实测）：1565 两层口径、1580 验收在 1581 后
- **probe-e5（std::nvm，钉核 4 High，同窗，steps=2000）** 06:58 → 71dabcb1dc → **26a9**：S 6.10–6.27 → 6.8–7.0 → **11.60–11.78**；T 5.49–5.69 → 5.85–6.0 → **11.35–11.54**；L 4.81–5.03 → 5.2 → **7.97–8.41**；T8 2.70–2.73 → 2.30–2.44 → 3.12–3.19；S8 2.18–2.21 → 2.26–2.30 → **10.25–10.54**；B 5.41–5.76 → 5.84–6.0 → **14.81–15.45**（载 0–43）；2000 步比 1000 步更慢（S 9.42→11.6、S8 6.82→10.4）。**26a9 vs 71dabcb1dc：S 1.65×、T 1.9×、L 1.55×、S8 4.4×、B 2.5×、T8 1.3×；vs 06:58：S 1.9×、T 2.1×、L 1.65×、S8 4.7×、B 2.6×**。**四后端都有**（06:58→26a9，steps=1000）：nvm S 5.88→9.42、fvm 1.99→4.82、jit 2.00→4.96、prl 1.99→5.07；L nvm 4.58→7.26、fvm 0.84→3.19、jit 0.84→3.29、prl 0.84→3.53；S8 nvm 2.19→6.82、fvm 1.44→5.27、jit 1.43→5.51、prl 1.42→5.58；T8 3.0→3.4–3.6。
- **O(n²) 硬证**（probe-single L'，单层 200k 轮短循环，std::nvm，钉核 4 High，同窗）：iters 1000/2000/4000/8000/16000/32000 → 26a9 墙钟 **0.14/0.15/0.31/1.12/5.5/16.29 s**（翻倍≈×4）；**iters=200000 跑 180 s 无输出超时**；06:58 同窗 0.04–0.17 s（线性，L'≈2.4 µs/轮）、71dabcb1dc 先前 2.31–2.47 µs/轮。
- **归因与口径**：26a9 = 批 52（463098743c；含 **850-exec-d**）；71dabcb1dc→26a9 的差约等于 850-exec-d 滴入；**正落在 D-0102-206 甲（1581）**：item 1 行表接受→循环退回辅助函数，item 2 `slotRowSegment` 每节点每轮线性扫 = O(n²)。**不另切二分**：1581 即修；c1b 已停 761 先做 1581，其"先报 26a9 慢多少"扩到 probe-e5 与 L' 阶梯（数字已转它、探针向 pack-params 要）。**1565 报告分层**：21:02 台阶（20:12→06:58）与 21:19 批新回归/O(n²)（71dabcb1dc→26a9）。**1580**：① 库层 native last（独立枝）照开工、读数单报相对同基；② 计划层同做；**1.2× 最终验收在 1581 落之后测**（1581 清 21:19 层、1580② 清 21:02 层）；枝底取开工时最新落点。已报决策者（含"是否另确认 850-exec-d 请示下，默认不做"）。

## 2027-01-02T21:56+08:00 1565 收口（最终回执）；D-0102-207：这一版不发布、两层口径、1580 验收在 1581 后
- **1565 最终回执（pack-params；报告 `D:\Temp\1565\report.md` 九节）**：**两层（尖=26a9ff0301）**：① **21:02 台阶**（12-16 20:12 `a220ef694c` 好 → 21:02 `8c4ef561749` Merge lane/loop-stream-delivery-while-only 坏；关键 `dc58e34b58` + `93147cd191`；面 `builder_control.cpp`/`storage_reuse.{h,cpp}`/`opt,analysis,stream.cml`/examples+tests；多出的时间在 while 轮/内层循环每轮的流交付+状态分配拷贝、**不是算子变慢**——直线 T8/S8 1.4–1.5×、递归对照 1.4×、单层轮 2.2–3.5×、嵌套内层轮 4.3×）；② 12-18 19:26 value-repr refcount 层同窗无台阶（≤+10%）；③ **21:19 批新回归**（71dabcb1dc→26a9：S 1.65×、S8 4.4×、B 2.5×，四后端都有；L' 1000→32000 轮 0.14→16.29 s、200k 轮 >180 s 超时，O(n²)）→ 归 1581。**21:02 台阶在尖上仍在**（71dabcb1dc 上 S 6.8–7.0/L 5.2/B 5.8 vs 20:12 的 2.1/1.12/1.93）；12-19 的 +40–50% 撤回（高载 60–93）；同载 06:58→71dabcb1dc 只 +5–12%。**ABBA**（四后端 1000 步、A=v0.2.15 旧引擎/B=71dabcb1dc）：nvm 4.95×、fvm 4.80×、jit 4.19×、prl 3.58×；全部 acc=1.000000000；慢端点名。**24× 拆分**：host Linux 6.454 s vs 工作站 1.15–1.21 s（机器差 ~4–5×）× 引擎 4–5×。**13 µs 六桶**（份额映射）：matmul 0.94/alloc 1.91/refcount 0.74/operator 0.88/shape 1.01/threadpool 0.00/loop-graph 3.00/system 3.67。**验收**：树净（HEAD 26a9ff0301、Release dirty false）；`--changed --list` NEW 0；merge-tree `8e03b3703734…` 无冲突；gates 1,3,8,11：doc-links ok（424 docs）、process-traces --list 1094 nothing judged（report-only exit 0）、ast-hashes 6942 files 0 stale（本机 python3 是 Store 桩，用 `D:\Temp\1565\pyshim\python3.exe` 后绿）、guards 0/0。**1561 据此收口；1505 仍等 1500；1551 c3 仍被 1529③ 挡。** 是否开新卡由决策者定 → **D-0102-207**：21:19 层归 1581、21:02 层归 1580，1565 只报不改代码。
- **D-0102-207（language 相关）**：**这一版不发布**（452 停、同 pin 只取读数；1581 过线前晋级不带 `--publish`，develop 停 `49e36c09f0`；集成照常合测）；**1580 两层分开写**（21:02 台阶 vs 21:19 批回归/O(n²)），**1.2× 最终验收在 1581 落地之后**；1580 ①（库层 native last）照开工、读数单报；②计划层随后；1581 判据改 `71dabcb1dc` 基线 + L' 平滑/200k 跑完 + probe-e5 六项 + fib30/GPT + 计数最小例，期限 01-03 12:00，过不了撤 850。1575/1574 等 1581–1583。

## 2027-01-02T22:06+08:00 1580 ① 范围（库里无流上 count/len/is_empty）；1491② 66 红定性（两类真新增，归 55+）
- **1580 ① 范围（pack-params 问）**：D-0102-205/卡面写"流上的计数"，但库里**没有流上的 count/len/is_empty 公开函数**：`len`/`is_empty` 只接数组（`when is_array`），`count` 只有 `T[]`（array.cml:164）与 Range（prelude.cml:1521）；流不能作值位置（实测 `(loop…)->len` → `StreamInValuePosition`、`->count` → `GenericArgumentsMismatch`）。→ **① 只做 `last`/`last_or` 两条流终读**（native 逐项拉取、只留末项、不 collect；含 `stream(array)` Sequence 形与 `try` 流）；Count 终读只在"交付数组的循环"可达，其判定归 ② 的"同问一处"。**若决策者要新增流 `len`/`is_empty` 作为 API 属语义新增，需名字与语义**；默认 ① 按 last/last_or 交（已报决策者，不阻塞开工）。1580 树改 `fast-lane`（`compile-path-s4` 归 reds-448 1584），枝 `lane/C-1216-1580-native-last` @ `628ec9cf99`，22:06 起 Release 基座构建。
- **1491② 66 红定性（fmt）**：**不是假红/量具**（`164fb3e9a1` 构建 2.3 s、树净、`analysis` 既有 1 库）——两类真新增：**① 38 条 `gives no effect for parameter`**（stream/callback/结构体实参）：checker 还没把函数实参/返回流的具体 clause 闭到调用记录（`count(3)` 的 record 仍 `int..` 而 builder 已算 `int.. pure`；`fresh(three)` 返回 `(x:int)=>int` 未闭；`total`/`apply`/`oneArm` 记 `$resources:` 时实参仍 open）→ 正在 `exitTypeOfFunction` 用函数效应摘要把 open 返回流/回调闭成具体 clause，并让 `fillCallEffectBindings` 在实参具体后记账；**② 约 20 条 `No matching function`**（`new_values.rebinding_loop` 的 `<value:T>(xs:T[])` 收 `{...}`/`Box[]`；`runtime_shape_column` 的 `ones(int[1])` 收 `int[2]`；`arg_axis_rank` 的 `reshape(float[6], int[2])`；tensor matmul）→ 疑 `widenArrayBinding` 或无 koşul DREF 查注解/`fill` 改坏数组匹配，逐条对比；小集重跑 compile.stream + function_value_sites；ETA 30–45 分钟，不占合并位。**53 暂缓、归 55+；54 先走（底 `ef46ab3e0b3`，代码 `628ec9cf99`）**。另：1500（rule-engine-b）报 `1491` 13 文件与其 71 文件重叠 `builder.h`/`builder_calls.cpp`（语义相邻、merge-tree 干净）→ 54 不含 1491 更干净；1500 的 52 AV（`loop_frame.h` 10 处 → `loopIndexInPlan`）单列。

## 2027-01-02T22:13+08:00 D-0102-222：1491② 暂停定性、换 R 重取；1580 ① 定案（只 last/last_or）；a5 基准写错
- **1491②（fmt）**：66 红是在 26a9（含 850）上量的；**850 正在撤** → **先不定性/不据此大改**；等 R：把 `164fb3e9a1` rebase 到 R，重跑小集 `compile.stream`+`function_value_sites` 与 `-Changed -ChangedBase R`，报新计数 + 与旧 66 的差（仍在/消失/新出）与分类（假红/1491② 真新增/26a9 组合）；实验补丁存 `D:\Temp\1491-exp-closure-debug.patch`，树回 `164fb3e9a1` 干净、未提交；若 R 上消失则不带行为改动交回（仅原单笔）。1491② 不在 54、归后批。
- **1580 ①**：只 `last`/`last_or`（native 逐项拉取、只留末项、不 collect；含 stream(array) 与 try 流）；流上不加 `len`/`is_empty`；Count 终读只在交付数组的循环→② 的"同问一处"；②③ 随后；1.2× 验收在 1581 后。① 枝改基到 R。
- **a5_collatz_plain**：基准写错（0 轮 `->last` 空流应报错）；改 `last_or(初值)`；开 C-1216-1588（tools，pack-params 快车道小枝）。

## 2027-01-02T23:11+08:00 C-1216-1541 交回（进 54）
- grad-slow，`lane/C-1216-1541` @ **`0f2175fde9`**（基 R，2 笔；4 文件 +233/−369）：三维以上两边秩已知的 `matmul` 求导被拒 → 通用批维广播转置律（`transpose.cml` 的 `when` 只判 `is_float`；4 helper 一操作数一个、运行时读秩；秩 2/3/4 同一式 `permute<swap_last_two_axes(rank)>`·`matmul`·`sum_to`；删旧按秩 overload/open-rank/`RankStatement`/`has_open_rank`/未覆盖 `fail`）；`matmul_transpose_rank_three` 改有限差分对照（16 点中心差分 `<1e-6`、value `33.08203125 ±1e-9`）；`matmul_t.rank_three_finite_difference` 由拒绝改正：四后端 PASS。R 读数：slow 13/13 四后端（run `225322`）；`-Changed` 7270=7248/6/16，NEW 0 对 451（6 红全 451 表，无新崩）；rulesets 快层 50/50；AST 6934/0 stale；guards 0；traces 2/0；R29 四条单列；mt rc0；树净。余：`benchmarks.smoke` 完整行 + `loop_collect_copy` 点名。**另开 C-1216-1594（defects）收 `vjp(dot)` 向量×向量内错**（R/4795059303 同错，非本枝）。

## 2027-01-03T00:22+08:00 D-246：1541 覆盖补三组（language 卡 1596）

- **D-246（taken）**：`matmul_transpose_rank_three.cml` 每维都是 2，形状写错也能跑；**在同一用例内**加三组各对有限差分、维长互不相同：`[3] @ [2,3,4]`、`[2,3,4] @ [4]`、`[2,3,4] @ [4,5]`（后者收回批维）；**只改该用例，不开新文件**；一组不对即开缺陷卡。卡 `C-1216-1596`（language）；grad-slow `lane/C-1216-1596-matmul-rank3-coverage`，只测试+AST → 快车道；交回后回 1462。

## 2027-01-03T00:30+08:00 D-0103-4：1541 已发布，两个示例全量重跑（卡 1614，grad-slow）

- **D-0103-4（taken）**：454 已发布（含 1541）；**五个示例里两个全量重跑**：① 字符级 Transformer 整跑——训练能降、能生成、四后端数值一致，报每步 ms 与总时长；② Neural ODE 整跑（不是 20 步小例），并说清之前 300 s 跑不完、现在几秒跑完是哪次改动带来的（线索：1537 jit 训练 300 s 超时；1546 theta 梯度修后副本四后端 exit 0；1548 固定形状 Theta + 钉住步数、编译/执行分开量）。经 camel-remote 在构建机、**用 454 装好版本，不另建**；照公开文档写，每遇一处别扭记成缺口（写法/现在报错/希望写法），不改写法躲。开 language 卡 `C-1216-1614`，**grad-slow 1596 交回后即做，排在 1598 前**。