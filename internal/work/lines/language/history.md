
## 2026-12-23T11:59+08:00 关卡 C-1216-476（c7028ae638）：编译期变体名可以用来构造和匹配；枚举用例 32 过、9 跳过、0 失败

## 2026-12-23T11:59+08:00 关卡 C-1216-442（c7028ae638）：按键分组边到边交，循环写在体里与提成函数次序相同；两条流的配对次序写进流的规格页

## 2026-12-23T17:17+08:00 关卡 C-1216-462（a1b795e1bc）：函数体内 let a: int[n]（n 常量参数）可编译；constas 6 例；a 合 a1b795e1bc、b 合 36a022afb9

## 2026-12-23T20:12+08:00 关卡 C-1216-491（4cf29715d0）：uses [a, b] 语法/打印/57 处 stdlib clause/金样/生成页/诊断 UsesListNeedsBrackets；fast 732/611/13/107 全在 333 表、slow 9 与 base 同名、verify_ops 0 problems、docs.ai_reference 绿；落批 1223-1

## 2026-12-23T20:12+08:00 关卡 C-1216-468（4cf29715d0）：B：UnitBody v8 算子 URI 表、声明顺序改问 OperatorTable::lookup/passKernelOf；32/28/4 skip/0 fail、暖跑 cache.hit std；规则 29 三条；落批 1223-1

## 2026-12-24T01:12+08:00 关卡 C-1216-487（3084d16294）：C-487：uses f 类型层/资源集一致、uses var f 诊断、is_function 条件读语法树两处共用；9 提交 54 文件，changed 10066/6093/105/3867 对 336 new=0 gone=63，点名 320/268/0/52；落 1223-3 3084d16294

## 2026-12-24T08:14+08:00 开卡 C-1216-557（D-1224-57 第二步；C-1216-517 已落 `8a7a91d8`）
没写子句的函数类型按资源实例化、每个实例按具体资源建图排序（D-1224-57 第二步；与 C-1216-556 第一步分开）。动手前先交一页给决策者看过再写码：判定放在哪（`isGenericHere` 有好几个调用处，只能有一处答案）、实例键怎样带资源、资源相同的回调是否共用一个实例、标准库里会多出多少实例（给计数）。做完后 `unknown` 自然消失、精确到具体句柄；回调只写环境资源的既有用例图与期望一字不变；C-1216-556 第一步已把“说不出哪个句柄就按资源类留 unknown”止住算错。

## 2026-12-24T12:20+08:00 C-509 ② 事实清单与 ① 探针（lane-frontend-typing；尖 851715a713）；C-557 备料与决策（D-1224-80/82/85）；C-571 建卡
- **C-509 ② 键有/打印无**：`result`=事实（从类型删）；`allocates`=函数类型上事实、算子 ResourceSpec 上承诺；`external`=写成命名外部资源时承诺、无 ambient 的（推断/开放回调）是事实，单独这位不印（`SignatureText.external=true` 才印）；`spelling` 默认打印（键同 false 才隐）；`ParamUse.cls/name` 单用途不印、`kind` 键区分打印不区分、`mode` 三写模式文本塌成 `var`、`cls==Variable` 整条不印；`AmbientUse.modifiers` 键带打印只名字/var；`captures`/`anyOf`/`only*`/`mode`/`ParamUse.index` 都打印；`pure()` 派生；`withCompileTimeIndices`=承诺（键/sameType 比，文本不印）；`nominalName/args/values` 身份来源、`hasNames/names` 规范形式抹掉；`constasIndices/hasRest/hasWithRest` 对应打印。真正“不能写、只由体测、进身份且打印不出”= `result` 与函数类型上的 `allocates`。
- **D-1224-82 二**：`allocates` 与 `result` 一起从函数类型拿掉（算子 ResourceSpec、`external`/`ParamUse`/`modifiers` 不动）；摘要（result+allocates）跨模块随接口/图走，经函数值调用按 Unknown；`resources.cn.md:93` 只补一句（随枝，规则 29 记原文/新文/依据）。默认：不加函数类型字段；`GraphFootprint` 加 `allocates`、跨模块已知调用读 footprint、经函数值 Unknown；缓存序列化加字段带版本兼容。
- **C-509 ① 探针（原样返回入参）**：Ref `func same(r: int&) => int& pure { r }` → `RESOURCES footprint same result same 0`；`probe write handle state::Ref norm 0 whole; result fresh`；nodes probe 2 `state:get` result may_alias 0、probe 4 `state:set` result same 1；**无 `RESOURCES order probe` 行**。Node：`erase_of(n)` 的 erase 写**不在** `erase_of` 足迹（result fresh、无 access 列出）→ 可被当 pure 丢弃。Array：无 storage-reuse 缺陷，运行打印 `[1, 2, 3] [1, 2, 3, 4]` 与 `[1, 2, 3] [1, 2, 3, 5]`。
- **C-557 备料**（lane-rule-engine-b）：共享谓词 `hasOpenFunctionParameter`/`isOpenFunctionType`（kernel func.h）；compile `template.h` 的 `isGenericFunctionType`/`isGenericFunctionNode`；统一 4 处旧副本（`builder.h#isGenericHere`、`overload_candidates.cpp#genericFunctionNode`、`type_checker.cpp#functionIsGeneric`、`overload_resolver.cpp#genericNode`）；native 只走旧条件；`builder_resources.cpp` 622/636 只查 norm 漏 with，统一后 with 位置 open callback 才被声明检查覆盖（跑 effects/modules）；测试影响 `callback_handle_order.plan.toml` 三例 anyValue/order 随实例化改写，`holder_field_write`/`write_handle_via_slot` 与 `function_value_clause` 的 C-517 期望保持；五模板：`optim.cml` 93 sgd/101 adam/116 adamw、`prelude.cml` 1490-1491 `with pred`+`count(Range)`、`re.cml` 69-70 `with by`+`replace_with`；8 native 豁免；固定语料 5 个 distinct key（`re` 模块体 1 个与直接 pure 共享；sgd/adam/adamw 的 schedule 不筛实参→按签名多 key）。
- **裁定**：D-1224-80（五条加项，窄边界是第一段不是终点；字段/Map 值/返回值函数类型另开 **C-1216-571** after C-557，`holder_field_write`/`write_handle_via_slot` 期望由 C-571 改；谓词名/注释不得写成只有形参；没人调用的函数体照常检查只报一次；两种无调用处用法各一例；图上证据；实例总数前后）；D-1224-82 三（checker 对开放回调模板跳过建实例，只限类型全具体的资源泛型模板；GIR 建；声明处检查仍由检查器一次）；D-1224-85（`UsesPromiseViolated` 含在“诊断相同”内——声明处建一次图查一次只报一次，开放参数按可能与任何资源冲突、其带来的访问不算违反，加反例：`uses S`、体内只经开放回调访问别的资源→不报；**导出面第一段做**：资源泛型+类型全具体→导出填全局的实例，Python/C++ 两处共用谓词，各一用例；值位置：只对资源泛型模板值按位置类型特化，不放宽一般函数赋值）。实例总数用临时 census 前后各一次（不提交）+ phase 计数，不跑性能。