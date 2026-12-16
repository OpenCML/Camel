# `#on(place)` 施工清单（零构建，待审）

卡 C-1210-964；范围、现状、C1–C4 四笔、8 个待裁点、读数/构建账、撞面。

## 0. 读数与状态

- 树：`D:\Projects\Camel-wt\on-place`；枝：`lane/release-0-3-0-on-place`。
- 起笔读数：`3e98e15e64`（`backlog: an old item with no lane and no landing is marked held with the check that showed it`），`git status --porcelain` 空。
- `git fetch origin` 后 `origin/integration = fbfde2f7f5`（`docs: join waits for the previous segment's ending value, with the slow-red triage, the test-plan batch landing, the week's rulings and the new cards`）；本枝落 32 笔，快进 rebase 后 `HEAD = fbfde2f7f5`，`porcelain = 0`，`HEAD..origin/integration = 0`，`origin/integration..HEAD = 0`。
- 这 32 笔对 `src/` 是 0 改动；本清单点名的测试计划（`compile.tags`、`modules.tiles`、`modules.placement_fact`）未被改动；所以下文的源码行号仍按原尖，实施时以符号复核为准。
- 本清单为**零构建**：未跑计划、未建提交、未推；C1/C2 已由决策链批准先开，C3/C4 待本清单第 9 节的 8 点裁定。
- 设计依据：`docs/design-principles-log.cn.md:931`（`#on(place)` 裁定）、`:942`（`tiles::gpu(i)` 只有函数，无同名常量短名；`i` 是 `--devices` 里的位置，不是 CUDA 序号）、`:934`（规则/变换标签交集是另一张卡）；`docs/design/release/gpu/placement.cn.md:15-79`、`gpu/values.cn.md:12-47`、`reference/tags.cn.md:45,64,74`。发布设计页当前是草稿，日志裁定即时生效。

## 1. 结论（先看）

1. `#on` 落不下去的三个通用欠账必须先做：① 命名空间块上的标签（parser 不收、AST 拍平后丢、没有内层胜出）；② 标签实参的编译期值（现在只收标量 DATA 和函数名，不收顶层常量、纯调用、结构体）；③ `Place` / `host` / `tiles::gpu` 还没有定义。前两项是通用标签能力，不依赖 `#on`，可先落（C1、C2）。
2. `#on` 不能只改名：事实键、值编码（`Place` 的 `(kind, index)`）、五处读取者、`std::gir`/`TILES_PLACEMENT` 报告、冲突文案、103 个 `#gpu/#cpu` 用例、AST golden、诊断文案都要一起迁；旧 `tiles.placement` 键与 `#gpu/#cpu` 标准标签删除。
3. `Device<T>` 的 13 处只是字面拼写：真正取消还要删 `registerNativeType("tiles","Device")`（`module.cpp:957-961`）、把 `upload`/`download` 改成值上恒等的 `T=>T`、`run_preferred_resident` 交回普通值，并处理内部 `DeviceType` 残留。C4 必须和这些一起做，不能只删 13 处字面。
4. 建议 4 笔（C1 命名空间块标签+去掉模块位置；C2 标签实参编译期值 + `Place`/`host`/`tiles::gpu`；C3 `#on` 落地 + 移除 `#gpu/#cpu`；C4 删 `Device<T>` 类型面与搬运迁移），C3、C4 同批落地；若“同笔”按字面读作同一提交，则合成 3 笔（C3+C4 一笔）。另请裁定任务卡的“它落尖后删”与卡 C-964 的“随本卡落地时同笔删”的先后。
5. 需要裁定的核心点：`#on` 是内核标准标签还是 prelude 标签（推荐内核标准标签）；`host` 的 `kind` 文本（推荐 `'host'` 还是 `'std.host'`？设计未写死）；报告和冲突文案用什么形状；认领作用域里的未知/外来地方是拒绝还是主机算；内部 `DeviceType` 这次删不删；旧设计页和生成物由谁改。详见第 9 节。

## 2. `#on(place)` 的语义落点

### 2.1 语法、位置、标签声明

**目标（按日志 :931/:942）**

- 标准标签 `#on`，一个编译期实参，类型为标准库结构体 `Place { kind: string, index: int }`；写法 `#on(host)`、`#on(tiles::gpu(0))`。`tiles::gpu(i)` 只有函数，没有同名常量短名；`i` 是 `--devices` 列表里的位置。
- 位置：函数、块、命名空间块；内层胜出。模块不是标签位置（placement.cn.md:27）；不要给别处的声明补贴标签。
- `tiles` 认领 `kind == 'tiles.gpu'`；`tiles` 只用 `--devices` 第一张卡；`#on(tiles::gpu(i))` 的 `i != 0` 由 `tiles::compile` 报错。别的库定义自己的地方，`kind` 写“模块名.名字”。

**现状与缺口（file:line）**

- `#gpu/#cpu` 在 `src/kernel/runtime/tags.cpp:230-247` 声明，两者都写键 `tiles.placement`（注册在 `tags.cpp:209-215`，值种类 Symbol，规则 `inner()`+`equalOnly()`），位置 `Func | Nodes | Module`。
- 标准标签位置枚举 `src/kernel/include/camel/core/tags.h:69-78`，`Module = 1u << 5` 在 :76；`positionName`/`positionFromName` 在 `src/kernel/runtime/tags.cpp:326-364`（`module` 在此接受）。
- 模块标签传播：`src/compile/src/gir/builder_tags.cpp:937-963` `moduleTagFactsOf`，并在 `:835-845` 的 `addTagFacts` 分支写入；`tagFactsOf` 在 :903-935。`tags.h:150-155` 注释还写着“没有读它的遍时警告（9.4）”；裁定已删这一句，且现有实现未找到该警告，C3 只删注释、不加警告。
- 命名空间块上的标签完全未实现（audit `internal/work/release-0-3-0/docs-rewrite/audits.cn.md:1216`）：`src/parse/src/syntax/parser.cpp:739-778` 的 `parseNamespaceDecl` 没有 front matter 标签；`parseAnnotatedStmt` :806-839 只接 rule/fact/export type/block/type/func，不接 `namespace`；`src/parse/src/ast/builder.cpp:605-647` 的 `visitNamespaceDecl` 把命名空间拍平成成员节点、只复制 `using`，标签不进成员。`parseNamespaceDecl` 的 grammar 注释在 `parser.cpp:739-741` 一带。
- 标签实参：`src/compile/src/gir/builder_tags.cpp:99-125` `kindOfDeclaredType` 只识别 int/float/bool/string/函数类型，命名结构体落 `Other` → `TagParameterType`；`tagValueOf` :371-704 只收 GCT DATA（检查在 :637-645），标量/函数名之外的值不收；`:706-758` `tagArgumentValue` 从属性还原参数。

**要改的（C1/C3）**

- C1：`parser.cpp:739-778` 加标签捕获；`parseAnnotatedStmt` 在 `frontMatter` 之后接 `namespace`；`ast/builder.cpp:580-601`（`tagUseListOf`/`addTagUses`）与 `:605-647` 传下命名空间标签。
  - 注意实现形状：不能简单把外层标签复制到成员上就让 `addTagFacts` 处理，否则成员自己的同名 `#on` 会撞成 `TagValueConflict` 而不是内层胜出；也不能只按标签名判断（别名组共享 key）。建议给“继承来的标签”留身份（AST 侧标记或 GCT 侧按继承层数携带），在 GIR 按 key 由近及远取第一个，再与成员自己写的标签合并；位置校验仍由 GIR 用标签声明判断。若实施发现必须在 AST 保留命名空间节点才能做对，先停报，不要临时缩成“只支持函数/块”。
  - 没有能贴的声明（空块，或块里只有 `let`/`import` 之类）在命名空间标签处报错；有声明但该标签的 `on` 不允许（如 `#on` 贴到只有 `type` 的块）也在标签处报。诊断可复用 `TagNotAtPosition`（按“标签处 + 允许位置”文案），空块若现有消息表达不了再决定是否新码（见第 9 节）。
- C1：删 `Position::Module`（`tags.h:76`）、`tags.cpp:326-364` 的 `module`、`builder_tags.cpp` 的模块分支与 `moduleTagFactsOf`；补负例（`#gpu module` 旧写法、`#on(...) module` 均不再接受）。
- C3：`tags.cpp:205-247` 用 `#on` 替换 `#gpu/#cpu`；`#on` 的 `on = Func | Nodes`；键与值编码见下。

### 2.2 `place` 的值、事实、图

- `Place` 是标准库普通结构体，不是类型函数；`host` 是标准库的 `Place` 常量（部署到 prelude），`tiles::gpu(i)` 是 `tiles` 的普通函数（部署到 `src/stdlib/tiles.cml` 现有 `Device` 声明附近，:34；函数 `func` 现从 :44 起）。
- 类型里没有放置：`Device<T>` 是另一条轴（C4 删）。`Place` 只作为标签实参的编译期值出现；实例不按放置区分。
- 事实键与编码（推荐，待裁）：新键 `on`，`ValueKind::Tuple`，值 `(Symbol("tiles.gpu"), Int(0))` / `(Symbol("host"), Int(0))`；`KeySpec` 仍用 `inner()` + `equalOnly()`（取代 `tags.cpp:209-215` 的 `tiles.placement` 注册）。用 `Place` 结构体常量经 `Decl::value` 回调（`tags.h:129-132`）编码；参数的类型校验仍走 C2 的 named-struct 支持。这样内核只知道“一个二元组事实”，不认识 `tiles.gpu`/`host` 这些名字；`tiles` 侧再按 `kind` 判读。
- 进图路径：`tagFactsOf`（`builder_tags.cpp:903-935`）把函数/块的标签变成声明的事实与体区域 `body_attrs`/区域 `region_attrs`/节点 `attrs`；节点按词法作用域继承，内层覆盖。`kind/place` 不进入类型构造、不作为节点种类；图上的数据位置由遍根据计算推出（设备上的数组仍是普通数组，数据块在显存里；标量叶子另有内部表示，见 C4）。消费端读的是区域/节点上的事实。
- 当前读取者与要迁的位置：
  - `src/stdlib/tiles/include/tiles/internal/placement.h:1-135`（`Placement`、`PlacementScope`、`PlacementDecision`、`placementOf`/`bodyPlacementOf`/`hasPlacementFact`/`specializePlacementCalls`/`GpuScopes`；注释 :9 写“直接读 `tiles.placement` 是缺陷”）。
  - `src/stdlib/tiles/src/placement.cpp`：报告 :131-136、:302；读事实 :189（`placementOf`）、:232（`bodyPlacementOf`）、:251/:284（`hasPlacementFact`）、:344；`:485/:489/:513` 的 `.fact == "cpu"`（主机出口判断）；写 `gpu` 属性 :426（`specializePlacementCalls`）；`GpuScopes` :469-584，`.fact == "cpu"` 在 :485/:489/:513，`covers` 在 :564-571。
  - `src/stdlib/tiles/src/graph_regions.cpp:401`；`resident_flow.cpp:277-278`；`compiler.cpp:613,992`；`region_outline.cpp:1088`（写 gpu 属性）；`adam_decomposition.cpp:55`（写 cpu 属性）；`region_pass.cpp:118,124`（`TILES_PLACEMENT`/`TILES_RESIDENCY` 报告）。
  - 诊断与报告：`TILES_PLACEMENT` 的 `body`/`body_fact`/`regions[].fact` 见 `placement.cpp:302` 与 `test/plans/feat/modules/placement_fact.plan.toml`；`std::gir` 的 `tiles.placement=...` 断言见 `test/plans/feat/compile/tags.plan.toml:269-437`。
  - `GpuScopes` 的主机出口逻辑（:483-514）要在新编码下按 `kind == 'host'` 判：`#on(host)` 的被调函数/块是写出来的出口，调用在边界上搬运；不写放置的被调函数跟着调用处；`#on(tiles::gpu(0))` 的函数从主机调用也在设备上。`specializePlacementCalls` 会往被调函数体上盖事实（:426），要保留“源码写的”与“遍盖的”区分（:526-534），否则报错会指错图；这个语义和现有 `#gpu` 一样，不要回退。
- 读它的检查器/执行器：编译期是 `tiles` 的遍/查询（`tiles::compile`、`tiles::regions`、`tiles::inspect`、`tiles::source`、`tiles::benchmark`、`tiles::census` 等，经 `placement.h`）；运行时执行器只认数据块所在的内存空间与搬运，不认识 `tiles.gpu`/`host` 名字；`--devices` 的选卡在 `tiles`/`std::exec` 侧。`std::gir`/dump 经 fate 表带出这个属性；ONNX 沿用 carried 记录。规则/变换产出节点的标签交集是另一张卡（日志 :934）；C3 只保证直接作用域，现有传播方式不扩。

### 2.3 认领、退回、拒绝

- 没有遍认领 `kind` 时：这段计算在主机上算出同样的值；不新增“没读它”的警告（日志 :931 删去旧句）。
- 流水线里有 `tiles::compile` 而无可用卡：主机执行，第一次退回给一条运行时警告写明原因（`src/stdlib/tiles/src/module.cpp:117-125`）；`--devices` 点名但缺失的卡是启动时 `DeviceUnavailable`；`--devices cpu` 用同一支持面编译、主机执行、不警告；编译结果不随卡在不在而变。
- 作用域里有设备跑不了的算子：`tiles::compile` 失败（`GpuScopeUnsupported`，`region_outline.cpp` 一带），一条诊断列全；`#on(host)` 块/函数是出口，主机效应照常留在主机；`#on(host)` 在循环体里每轮各一次搬运（placement.cn.md:79）。
- `i != 0`：`tiles::compile` 报错并点名地方与节点，与机器上有没有卡、`--devices` 给什么都无关；没有 `tiles::compile` 时不报、主机算同样的值。
- 未知/外来 `Place.kind` 在 `tiles::compile` 认领的作用域里：推荐拒绝（不静默退回），作用域外没有任何遍认领 → 主机算；`host` 是显式出口。待裁（第 9 节）。

## 3. `Device<T>` 的替换对应（13 处 + 必须一起处理的残留）

自核读数（原尖 `3e98e15e64`）：

- `git grep -F 'Device<' -- src` = 13 处 / 4 文件：`src/stdlib/tiles.cml:34`；`src/stdlib/tiles/signatures/tiles.cml` 9 处（文档行 9,23,24,29,31,44；声明行 32,38,46）；`src/stdlib/tiles/src/device.cpp:56`；`src/stdlib/tiles/src/module.cpp:845,857`。
- `test/cases` 中 9 个文件含 `Device<`：`gpu/nofallback/grad_expand_plain.cml`、`modules/tiles/async_execution.cml`、`device_tree.cml`、`device_tree_invalid.cml`、`readonly_scalar_cache.cml`、`resident.cml`、`resident_outputs.cml`、`resident_scalars.cml`、`modules/tree_training.cml`；另有 `test/plans/gpu/tiles.plan.toml` 与 `test/tools/cppexec/census.sh`。
- 全树旧标记（`#gpu|#cpu`）：`src` 84 行 / 24 文件；`test/cases` 103 文件；`src+test+docs` 149 文件。

| 现状（行号为现状） | 替换 / 处置 |
|---|---|
| `src/stdlib/tiles.cml:34` `export type Device<T> = ...` | 删声明；`Device` 不再是可名类型 |
| `src/stdlib/tiles/signatures/tiles.cml:9,23,24,29,31,44` 文档解释 `Device<...>` | 改写为普通值/数据块；删除 Device 的解释 |
| `.../signatures/tiles.cml:32,38` `upload`/`download` 的 `Device<f32[...]>` 返回/参数 | 按 `gpu/values.cn.md:27-35`：`export func upload::<T>(x: T) => T`、`export func download::<T>(x: T) => T`；搬运是值上恒等、纯的 |
| `.../signatures/tiles.cml:46` `run_preferred_resident => Device<f32>` | 返回普通结果类型；设备结果在出口由运行时交出普通值/主机值 |
| `src/stdlib/tiles/src/device.cpp:56` `toString` 拼 `"Device<" + ...` | 不再有公开的 `Device<...>` 拼写；若内部类型保留，内部显示名也不得是 `Device<...>` |
| `src/stdlib/tiles/src/module.cpp:845,857` 签名文本 | 改与声明一致；动态解析不再由 `DeviceType` 计算 |

**不能漏的残留（否则用户还能写 `Device<...>`）**

- `module.cpp:957-961` `registerNativeType("tiles","Device", ...)` 必须删；它是 `Device<...>` 可被写出的另一条绑定路径。判据加：`git grep -n 'registerNativeType.*"Device"' -- src` 为 0，并加一条负例（`Device<f32>` 不再解析）。
- 算子组与解析器：`module.cpp:838-876`（upload/download/run_preferred_resident 的签名与类型解析；`runPreferredResident`/`runBlockKernel` :742-746；`retainPreferred` :570；`invokeResidentWrapper` :526-566；`uploadValues`/`downloadValues` 等）；`transferTreeType`/`transferTree` 在 `tree_transfer.cpp:64-108,229+`；`transferBlockTree` :250。
- 内部 `DeviceType` 引用（10 文件量级，现状）：`device.h`/`device.cpp`（`DeviceType` :69-90、`asDeviceType` :91、`deviceArrayType` :92、`deviceScalarDType` :97）；`compiled_scope.cpp:92`；`compiler.cpp:613`；`graph_regions.cpp:301-330`；`graph_values.cpp:22-52`（`buildResidentType`/`residentType`）；`module.cpp:388,494,784,960`；`region_test_pass.cpp:151,253`；`tree_transfer.cpp:67-87,250`；`region_outline.cpp:237-239`（`segmentResidentType` 的 `blocks ? blockResidentType : residentType`）。
- 表示层的现实：块路径下普通数组配设备数据块；`blockResidentType`（`tree_transfer.cpp:78-84`）仍把标量叶子包进 `DeviceType`。C4 可以让公开类型面消失、标量叶子在出口下载，内部 `DeviceType` 暂时留着但不可见；要把它也删干净，得先有标量设备叶子的新表示（审计 :1216-1249 的 7–11 项；可能归 value-repr 那条线）。见第 9 节。
- 测试迁移：9 个 `.cml` 用例；`test/plans/gpu/tiles.plan.toml`（`resident.nvm/fvm/jit` 等 :862-1025、`resident_outputs.*` :953-995、`resident_scalars.*` :995-1025）、`test/plans/gpu/tiles_transfer.plan.toml`（`device_tree.cml` :46、`tree_training.cml` :15）、`test/plans/gpu/profile.plan.toml`（`readonly_scalar_cache.cml` :154）、`async_execution.py` 条目（`gpu/tiles.plan.toml:1483`）。
- 快层 Device 专属条目：`test/plans/feat/modules/tiles.plan.toml:1205-1211` `device_tree_rejects_unsupported_leaf_with_path`（用例 `device_tree_invalid.cml`，靠 `Device leaf ... unsupported type string` 拒绝）。删类型后这条不再由类型层拒绝，建议改成“`#on` 作用域内字符串叶子在 `tiles::compile` 被拒绝”的同类断言；若删/换条目，`modules.tiles` 快层计数会变（基 126 total / 99 pass / 0 fail / 27 skip 不再成立），提交说明需点名移走的红，并按“以用例为键的表”先查 `src/kernel/diagnostics/examples.tsv`、计划、`ast_hashes.txt`；不直接删用例了事。
- `test/tools/cppexec/census.sh:153,234-245` 把 `Device<...>` 归为 `boundary` 类型族，随类型面一起改；否则独立 C++ 导出统计会把已不存在的类型当家族。
- 文档：`docs/stdlib-reference.md`（现在 :8193-8224 有 `#gpu`/`Device<` 段落，来自 `tiles.cml`/signatures 注释的生成）、`docs/reference/camel-for-ai-stdlib-signatures.md`、`docs/reference/camel-for-ai*.md`；`src/stdlib/tiles/README.md`、`src/stdlib/tiles/signatures` 的说明随注释生成。旧设计页（`docs/design/**`、旧 `design-principles*.md`）由设计重写线处理（见第 9 节）。
- 运行时统一目标（design `values.cn.md:12-47`）：数组仍是普通数组 + 设备数据块；标量也有设备块；上传/下载是值上恒等；一次编译内数据位置由图推出，主机读设备值由遍插下载。C4 至少把公开类型与签名、搬运入口、返回值迁到这条；未做的自动主机读下载（审计 7–11）不在本卡内，测试迁移时该显式 `download` 的仍显式写，不要为了迁移把“自动下载”一起扩进来。

## 4. 不依赖 `#on` 先能做的部分（设计允许）

**建议先做、真正独立的两块（C1、C2）**

1. C1 命名空间块标签 + 去掉模块标签位置：通用标签能力，与 `#on` 无关。可先用用户自定义标签写正反例（函数/类型/嵌套命名空间、内层同名标签胜出、空块/无可贴声明在标签处报错、`on` 不允许的位置、模块不再是位置）。同时删 `Position::Module` 与模块标签传播。注意这是 `#on` 在命名空间块上成立的前置；审计已列此欠账，不是为本卡临时造的。
2. C2 标签实参的编译期值 + `Place`/`host`/`tiles::gpu` 定义：让标签实参接受顶层常量、纯函数调用、结构体字面量/结构体类型参数（`Place` 是命名结构体）；把 `host` 与 `tiles::gpu(i)` 作为普通标准库项加进去，并先用普通用户标签验证（如 `tag where(p: Place) on func`，`#where(host)`、`#where(tiles::gpu(0))`、`#where(BuildContext(...))`），不依赖 `#on`。这是 `#on(host)`（顶层常量）与 `#on(tiles::gpu(0))`（纯调用 + 结构体参数）能落的前提。
   - 现有入口：`tagValueOf`（`builder_tags.cpp:371-704`）、`tagArgumentValue`（:706-758）、`ArgKind`/`kindOfDeclaredType`（:52-58,99-125）；编译期求值在 `builder_when.cpp`（`GctConstantEvaluator` :203+；DREF/`dataResolver_` :311-325；`evalCall`/`callResolver_` :748-775；`evaluateCallAtBuildTime` :2012；`foldCheckResultType` :2389 只认数/布尔/串；`foldRunBody` :2405-2457；`constantValueOrNull` :2533；`compileTimeExpression` :2544-2567 传空 `dataResolver`）；`builder_generics.cpp:246-259` `constantOfNode`、`:1071-1215` `takeConstasValues` 可复用。顶层常量解析目前没有 tag-arg 入口：要把 DREF 解析到模块的 `ExportedValue` 初始化式再求值（`builder.cpp:731-745` `importedModuleVariableCell`/`exportedValueNode`；`ExportedValue` 结构见 `src/compile/include/camel/compile/gir/value_entity.h:24-31`），注意模块构建先后/递归与副作用（只允许常量/纯调用；非纯、有副作用、非编译期值报现有 `TagArgumentNotConstant`/不纯一类的诊断，不新造放宽）。
   - `Place`/`host` 建议放 `src/stdlib/prelude.cml`（`Error` 在 :39，附近插入 `export type Place = { kind: string, index: int }` 与 `export let host: Place = Place { kind: 'host', index: 0 }`；prelude 目前没有顶层 `let`，但 `math.cml:33`/`hot.cml:33` 证明有初始化顶层常量机制）；`tiles::gpu` 放 `src/stdlib/tiles.cml`（`export func gpu(i: int) => Place { return Place { kind: 'tiles.gpu', index: i } }`，i 是 `--devices` 位置）。是否接受 `tiles::gpu` 之外的整数常量 `i` 由 C2 的常量求值覆盖。
   - 公开 API 一旦在 C2 出现，生成文档（`stdlib-reference` 等）会变化；按生成物规则处理（见第 7 节），不手写。

**技术上也独立、但不建议提前做的**

- C4（`Device<T>` 类型面/运行时迁移）不依赖 `#on` 语义，单独一个枝可以先做；但：卡 C-964 写明“随本卡落地时同笔删”，提前做会把顺序反过来；103 个 `#gpu` 用例里有一批和 Device 用例重叠，先迁 Device 会把同一批用例改两遍，还会在 `loop-stream-delivery` 的批 2/3 测试迁移中增加冲突；生成文档也会两度改。建议等 `#on` 落定后做 C4。如果决策者要尽早降风险，可另开一条只做运行时表示/签名的预备枝（保留 `#gpu` 测试），但要明确不属本卡、不推 C4 的先后。
- 规则/变换的标签交集（日志 :934）不在本卡，不能顺手扩；C2 的求值器工作也不要与“编译期求值器收成一套架构”的发布事项抢实现（只补 tag-arg 需要的调用点，不改求值器架构）。

## 5. 建议的提交拆分与文件/函数清单（C1–C4）

> 行号现状基于原尖；实施时每一笔都先在快进后的树上复核。每笔只含本笔的代码、用例、自己的 AST 重录和必要的生成物；不提交只改生成物的单独一笔。

### C1 — 命名空间块上的标签 + 去掉模块位置（不依赖 `#on`）

**文件/函数**

- `src/parse/src/syntax/parser.cpp:739-778` `parseNamespaceDecl`（捕获 front matter 的标签；改 production 注释）、`:806-839` `parseAnnotatedStmt`（`namespace` 分支）、`:383-406` 附近的 decl 分派/语法注释。
- `src/parse/src/ast/builder.cpp:580-601` `addTagUses`/`tagUseListOf`、`:605-647` `visitNamespaceDecl`（传播到直接成员：函数、类型、嵌套命名空间；保留继承来源；不把标签节点丢掉）。
- `src/kernel/include/camel/core/tags.h:69-78`（删 `Module`）、`:150-155` 注释（不再提模块标签）；`src/kernel/runtime/tags.cpp:326-364`（删 `module`）。
- `src/compile/src/gir/builder_tags.cpp:247-266`（`positionsText` 去掉 module）、`:835-845` 与 `:937-963`（删模块分支/`moduleTagFactsOf`）、`:808-890` `addTagFacts`/`:903-935` `tagFactsOf` 接继承标签的按 key 内层胜出与位置校验；若需要标记继承标签，同步 `src/compile/src/gct/builder.cpp:1504-1553`（`tagUsesOf`/`attachTagUses`）与 AST/TagUse 的存储。若实现必须保留命名空间 AST 节点，先停报，不临时缩范围。
- 测试：`test/cases/compile/tags/namespace_*.cml`（正例、内层同名胜出、嵌套、空块、只有不可贴声明、只允许 func 的标签贴到类型块、模块位置负例）；`test/plans/feat/compile/tags.plan.toml`；新用例加入 `test/plans/feat/parse/frontend.plan.toml` 覆盖（AST golden 重录）。
- 生成物：grammar 手册（`docs/language/08_top_level_and_grammar.md`、`en` 版，`node scripts/check-grammar.mjs --write` 由合并批/本笔按规则重生成）。

**判据**：新正例绿、新负例按预期诊断；`#gpu module` 旧写法被拒；A 类：改前 `Position::Module`/`nodeAttrs` 现有正例（若有）仍绿；`compile.tags` fail 0；`parse.frontend` 自己的 `.cml` 重录 0 stale；`git grep -n 'moduleTagFactsOf\|Position::Module' -- src` 结果与预期一致（删除干净）。

### C2 — 标签实参的编译期值 + `Place`/`host`/`tiles::gpu` 定义

**文件/函数**

- `src/compile/src/gir/builder_tags.cpp:52-58` `ArgKind`、`:99-125` `kindOfDeclaredType`（命名结构体）、`:371-704` `tagValueOf`（结构体 DATA、顶层常量、纯调用求值；非 DATA/非编译期值仍拒绝）、`:706-758` `tagArgumentValue`（从属性还原结构体参数，供导入/导出标签使用）。
- `src/compile/src/gir/builder_when.cpp:203+` `GctConstantEvaluator`、`:311-325` DREF/`dataResolver_`、`:748-775` `evalCall`/`callResolver_`、`:2012` `evaluateCallAtBuildTime`、`:2389` `foldCheckResultType`、`:2405-2457` `foldRunBody`、`:2533` `constantValueOrNull`、`:2544-2567` `compileTimeExpression`；新增顶层常量 DREF 解析（经模块 `ExportedValue` 初始化式；见上）与结构体/元组常量的折叠。
- `src/compile/src/gir/builder_generics.cpp:246-259` `constantOfNode`、`:1071-1215` `takeConstasValues`（复用/只读核对其可处理的新常量形状）；需要时 `src/compile/src/gir/builder.cpp:731-745` 的导出值入口只读调用。
- `src/stdlib/prelude.cml`（`Place`、`host`）、`src/stdlib/tiles.cml`（`gpu` 函数）。
- 测试：`test/cases/compile/tags/tag_arg_*.cml`（结构体、顶层常量、纯调用、导入常量、`tiles::gpu(0)`；非纯调用/有副作用/未知名字/名字不是值/类型不匹配的负例）；`test/plans/feat/compile/tags.plan.toml`；必要的 `modules.tiles` 值测试（`tiles::gpu(0)` 与 `host` 的值/形状）。先用手工 camel 确认再定 `verify_*`。
- 生成物：`stdlib-reference`/`camel-for-ai` 增 `Place`/`host`/`gpu` 条目（重生成，不手写）。

**判据**：用户标签的结构体/常量/纯调用正例绿；不纯/非常量/函数名误用仍按现有诊断拒；`Place`/`host`/`tiles::gpu(0)` 在普通值与标签实参两边都能求值；`compile.tags` fail 0；AST golden 重录 0 stale；未引入 `#on`（`git grep -F '#on(' -- src` 仍为 0）。

### C3 — `#on(place)` 落地；移除 `#gpu/#cpu` 与 `tiles.placement`

**文件/函数**

- `src/kernel/runtime/tags.cpp:205-247`：删 `#gpu/#cpu` 与 `tiles.placement` 注册；加 `#on`（`Func|Nodes`、键 `on`、Tuple kind/index、`inner`+`equalOnly`、`Decl::value` 从 `Place` 编码）；`:145,166,228-229` 等旧注释（含删“没读它的遍时警告”一句）。
- `src/compile/src/gir/builder_tags.cpp`：仅余 C1/C2 的能力与 `#on` 参数；删 `#gpu/#cpu` 专用判断/文案；`moduleTagFactsOf` 已删。
- `src/kernel/core/node_attrs.cpp:479-741` fate 表：`tiles.placement` 行（:561-578）改为 `on = ...` 的 carried 行（按新 Tuple 的值渲染）；`node_attrs.h` 若需新的值种类/文本渲染说明。
- `src/stdlib/tiles/include/tiles/internal/placement.h`、`src/stdlib/tiles/src/placement.cpp`：`PlacementDecision` 改为 `kind`/`index`（或 `Place` 视图）+ canonical 文本；`placementOf`/`bodyPlacementOf`/`hasPlacementFact`/`GpuScopes`/`specializePlacementCalls`/报告（:131-136,:302）统一；`.fact == "cpu"` 判据改 `kind == 'host'`（:485/:489/:513/:569）；`GpuScopes` 对 `host` 出口/未标记被调函数/设备被调函数覆盖现有 `#gpu` 行为。
- `graph_regions.cpp:401`、`resident_flow.cpp:277-278`、`compiler.cpp:613,992`、`region_outline.cpp:1088`（写 gpu 属性）、`adam_decomposition.cpp:55`（写 cpu 属性）、`region_pass.cpp:118,124`（报告）随新编码改；`module.cpp:117-125` 退回警告文案；`region_outline.cpp` 的 `GpuScopeUnsupported` 文案（把 `#cpu` 出路改 `#on(host)`）。
- 诊断源：`src/kernel/diagnostics/registry.tsv`（`GpuScopeNoDeviceProgram` ~0x0001A7、`GpuScopeMacroNotExpanded` ~0x0001A9、`GraphNoDeviceProgram` ~0x0001AA 及涉及 `#gpu/#cpu` 的 tag 消息文案）；`messages/runtime.*`、`semantic.*` 是 `diagnostics-catalog.mjs` 从 TSV 生成的，别手改；`docs/diagnostics.md` 同。`Gpu...` 诊断名保留（GPU 仍是后端），只改其中教旧标签的文案——是否改名另裁。
- 源内旧标记：`git grep -E '#gpu|#cpu' -- src` 84 行/24 文件（含 `tags.*`、`placement.*`、`module.cpp`、`region_outline.cpp`、`graph_regions.cpp`、`adam_decomposition.cpp`、`autodiff/pullback.cpp`、`transforms/jvp.cpp`、`transforms/split.cpp`、`std/cxx/opt`、`std/exec/include/camel/execute/devices.h`、各 README/注释）全部迁到 `#on` 词汇；`src/stdlib/tiles/README.md`、`tiles.cml` 头部注释、`signatures/tiles.cml:43`。
- 用例/计划：`test/cases` 103 个含 `#gpu/#cpu` 的文件迁 `#on(host)`/`#on(tiles::gpu(0))`（按语义，不机械把 `#cpu` 全变 host 而忽略块/函数出口差别）；`test/plans/feat/compile/tags.plan.toml:269-437`（`tiles.placement="gpu"/"cpu"` → 新键/新值、冲突文案）；`modules/placement_fact.plan.toml`（`body_fact`/`fact` 旧 `gpu`/`cpu` 串）；`modules/tiles.plan.toml:1195` 等 desc、`tiles_shapes.plan.toml` 的诊断文案；`test/plans/gpu/tiles.plan.toml`、`tiles_transfer.plan.toml`、`profile.plan.toml` 的用例/断言；`test/plans/feat/tools/plan_fields.plan.toml`、`perf/rq2_c1.plan.toml` 的 `#gpu` 注释；`test/plans/feat/compile/stream.plan.toml`、`var_closure` 等若因 parser/tag 改动涉及。所有改动过的 `.cml` 同一笔重录 AST（见第 7 节；`-AstOnly` 点名自己那些文件）。
- 新用例（名称可微调，均需计划条目）：`on_host`/`on_gpu` 函数与块；嵌套块内层胜出；命名空间块整体放置 + 内层覆盖；`#on` 在模块位置的负例；`host` 出口函数被设备作用域调用（边界搬运）；`tiles::gpu(0)` 函数从主机调用在设备上；同一函数主机/设备两处调用（按现有 `#gpu` 语义固化）；无 `tiles::compile` 的作用域 → 主机同值；`--devices cpu` 同支持面；`i != 0` 的 `tiles::compile` 报错（卡无关）；未知/外来 place 在认领作用域（按裁定）；冲突（同一节点两个 `#on` 不同值 → `TagValueConflict`，文案按新值）；`TILES_PLACEMENT` 报告字段。
- 文读：`docs/cli.md`、`docs/cli.cn.md` 的 `#gpu/#cpu`/`--devices` 示例和 `GpuScopeUnsupported` 说明；生成物 `stdlib-reference.md`（旧 `#gpu` 段来自 `tiles.cml` 注释）、`camel-for-ai*`、`docs/diagnostics.md`、grammar 手册。
- 不要碰：`internal/work/`、`opt.cml`、`analysis.cml`、`builder_control.cpp`（规则/循环车道的写域）。

**判据**：`git grep -E '#gpu|#cpu' -- src` = 0；`git grep -n 'tiles\.placement' -- src` = 0；`git grep -F '#on(' -- src` > 0；`compile.tags`、`modules.placement_fact`、`modules.tiles` fast 均为 fail 0（`modules.tiles` 计数据新测试/改名条目重报）；旧 `#gpu/#cpu` 用例如仍被保留会按“未知标签”红，不能留；`i != 0` 负例在无卡/`--devices cpu` 下同样红；GPU 行为按 GPU 壳读（见第 7 节）；AST 重录 0 stale；`.cml` 改动文件逐个点名。

### C4 — 删 `Device<T>` 类型面与 `upload`/`download`/`run_preferred_resident` 迁移

**文件/函数**：见第 3 节表与残留清单。核心一笔：

- `src/stdlib/tiles.cml` 删 `export type Device<T>`；`signatures/tiles.cml` 改签名与文档；`module.cpp` 算子组 :838-876 的类型解析/签名文本、:957-961 原生类型注册、:742-746 内核入口、:570 等；`device.cpp`/`device.h` 的 `DeviceType`（至少去公开面/显示名）；`tree_transfer.cpp`、`graph_values.cpp`、`region_outline.cpp`、`compiled_scope.cpp`、`compiler.cpp`、`graph_regions.cpp`、`region_test_pass.cpp`、`module.cpp` 的 `DeviceType`/`DeviceValue` 调用点；`test/cases` 9 个 Device 用例与 `test/plans/gpu/{tiles,tiles_transfer,profile}`、`async_execution.py`、`test/tools/cppexec/census.sh`；`modules.tiles` 的 `device_tree_invalid` 条目替换/迁移。
- 生成物：`stdlib-reference.md`、`camel-for-ai*`（无 Device 签名/段），按生成规则重生成。

**判据**：见第 6 节。

## 6. `#on` 落尖后删 13 处的计划与判据

**计划**

1. 闸门：C3 在快层目标计划 fail 0、GPU 壳读数处理完、AST 重录 0 stale 后，才起 C4；C4 开始前重记一次枝尖与读数。
2. 先走“以用例为键的表”：`git grep -n 'device_tree_invalid.cml'` 查 `src/kernel/diagnostics/examples.tsv`（诊断示例钉）、`test/plans/**`、`ast_hashes.txt`；把 `device_tree_invalid` 换成“`#on` 作用域里字符串叶子被 `tiles::compile` 拒绝”的等价钉（若确认没有等价形状，再按“移出覆盖面”证明：先在尖上原样证明它确实只被类型层拒绝）。不改 `expect_*` 凑绿；不删整条断言。
3. 13 处 + 原生注册 + 搬运入口 + 运行时返回值同一笔：删声明、改 `upload`/`download` 签名到 `T=>T`、改 `run_preferred_resident` 返回普通值、删 `registerNativeType("tiles","Device")`、改/停用内部 `DeviceType` 的公开路径，不能只删声明而让算子仍生成 `DeviceType`。如果决定连内部 `DeviceType` 一起删，先确认标量设备叶子的表示（值与块）可用；否则保持内部类型但不可名、不可打印为 `Device<...>`，另开后续卡。
4. 外部行为验证：迁移后的 9 个 Device 用例在 `--devices cpu` 下走主机路径；需要设备数据的用显式 `download`（自动主机读下载不在本卡）并在 GPU 壳读；`run_preferred_resident` 返回的标量必须已是普通值，不能留下一个只有 `Device<T>` 才能读的句柄。
5. 若 C4 跨越一次落地（任务卡“落尖后删”字面）：C3 尖上仍留着 `Device<T>`，必须保证没有别的车道改这些文件；C4 尽快接上，期间不发布。是否允许跨越，请在第九节裁。

**判据（C4 完成）**

- `git grep -F 'Device<' -- src` = 0（自核当前 13）；`git grep -n 'registerNativeType.*"Device"' -- src` = 0；负例：`Device<f32>` 不再能解析（报类型/原生声明不存在一类的错，按实际）。
- 生成物：`docs/stdlib-reference.md` 中无 `Device` 节/无 `Device<`；`docs/reference/camel-for-ai*` 无 Device 签名；`node scripts/stdlib-reference.mjs --verify-doc` 在合并树上通过。
- `modules.tiles` fast：fail 0；新 total/pass/skip 重报（`device_tree_invalid` 被换/删导致计数变化，提交说明点名带走的红）；替换后的负例在快层确实红过再绿（阴性/阳性对照）。
- `compile.tags`/`placement_fact` 仍 fail 0；9 个迁移用例的 `--devices cpu` 行为与迁移前同值（A 类：改前/改后同值）；GPU 计划按第 7 节读。
- AST：本笔改过的 `.cml`（含只改注释/类型标注）同一笔重录，0 stale。
- 若内部 `DeviceType` 保留：`git grep -w 'DeviceType\|DeviceValue' -- src` 非 0，但必须做到（a）`Device<` 不能从 Camel 写出、生成文档不出现；（b）`toString` 不拼 `Device<`；（c）后续卡判据 `git grep -w 'DeviceType' -- src` = 0 与“标量设备叶子经普通值边界”的用例。若内部也删：上述两 grep 也要求 0，并补标量设备叶值的端到端用例（`resident_scalars` 类）。

## 7. 点名计划与读法

**共同读法**

- 构建与跑计划只走构建机：`pwsh -NoProfile -File <树>\internal\tools\camel-remote.ps1 -Path <树> -Plan <计划逗号串> -Jobs <按手册>`（用被树里的脚本；只用 `-Entry` 点名时取 `node test/tools/run-tests.mjs --list-cases <计划> --tier <层>` 的限定名；多条 `-Entry` 用数组写法）。读数看 `[SUMMARY] total/pass/fail/skip` 与真退出码，另贴 `[provenance]`（tip、binary built、tier、dirty 为空）；`state=noslot`/树锁/构建失败不是读数。
- 改过 `.cml`（包括只改注释、类型标注）：同一笔重录自己的文件：`camel-remote.ps1 -Path <树> -Plan test/plans/feat/parse -UpdateAstHashes -AstOnly '<a.cml,b.cml>'`（多个文件逗号连一个字符串），判据 0 stale；不用无范围的 `--update`。`ast_hashes.txt` 归重录，不手改。
- 生成物按 `scripts/generated-files.json`：grammar、`stdlib-reference`、`camel-for-ai*`、`docs/diagnostics.md`、诊断消息头/源、`coverage-table.json` 等由脚本重生成；不手写，也不提交只含生成物的一笔；本笔需要编译的生成物与代码同笔，其余在交回写“待合并时重生成”，最终判据在合并树读。历史日志 `docs/design-principles-log.cn.md` 不改。
- 快层读数与“无新红”要说明对照面和层（`fast` 单趟不等于整层）；本卡点名的目标计划逐条 fail 0，其余受影响计划对干净尖逐名比新增红 0；不跑整层/整树（不属本卡）。

**计划清单**

| 计划 / 命令 | 用在 | 读什么 |
|---|---|---|
| `test/plans/feat/compile/tags.plan.toml` | C1/C2/C3 | 命名空间标签、实参常量/结构体、placement.graph/regions/facts/conflict；旧断言在新的 `on=(...)`/`host`/`tiles.gpu(0)` 文本上重钉；fail 0 |
| `test/plans/feat/modules/placement_fact.plan.toml` | C3 | `body` 仍为 `gpu-required`/`host` 的 tiles 答案；`body_fact`/`regions[].fact` 换 canonical 文本（见第 9 节）；fail 0 |
| `test/plans/feat/modules/tiles.plan.toml` | C3/C4 | 基 `3e98e15e64b0` 快层 126 total / 99 pass / 0 fail / 27 skip；C3/C4 后重报新计数（新增/替换 `#on` 用例、`device_tree_invalid` 换法都会改），fail 0；desc 里旧 `#gpu` 字随之改 |
| `test/plans/feat/modules/tiles_shapes.plan.toml` | C3 | 旧诊断文案/`#gpu` 断言迁 `#on`；fail 0 |
| `test/plans/feat/parse/frontend.plan.toml` + `ast_hashes.txt` | C1–C4 | 自己改的 `.cml` 用 `-UpdateAstHashes -AstOnly` 重录；0 stale；新用例有覆盖条目；不整表 `--update` |
| `test/plans/feat/tools/grammar.plan.toml` | C1 | `node scripts/check-grammar.mjs --check` 同步产 grammars 手册（C1 改 parser production） |
| `test/plans/feat/docs_ai_reference.plan.toml`、`.../docs_links.plan.toml` | C2/C3/C4 | 生成文档/链接；`node scripts/check-doc-links.mjs` 无断链；`stdlib-reference --verify-doc`、`camel-for-ai --check`、`diagnostics-catalog --check/--verify-doc` 在合并树绿 |
| `test/plans/feat/compile/{stream,var_closure}.plan.toml`、`test/plans/feat/modules/{definitions,rules}.plan.toml` | C1/C2（parser/tag/求值触及） | 对干净尖逐名：无新红；不要求把整层当本卡判据 |
| `test/plans/gpu/tiles.plan.toml`、`tiles_transfer.plan.toml`、`profile.plan.toml` | C3/C4 | 走 GPU 壳并读 `internal/tools/gpu-plans.exceptions.txt`；被机器拒绝（显存/设备不在）既不算红也不算绿；卡空闲时重跑绿则删对应 exception，红则开卡；GPU 行列不复制进快层观测行。迁移后的 resident/async_execution 行为读数 |
| `test/tools/cppexec/census.sh` | C4 | 独立 C++ 导出统计的 `Device<...>` 家族移除；跑法按其脚本/相关计划；无须新 plan 时在交回写命令与输出 |
| 收尾检查 | 每笔/交回前 | `node scripts/guards.mjs` 不比尖上多；`node scripts/check-process-traces-commits.mjs --root <树> --base origin/integration` 退出 0；`git diff --stat origin/integration..HEAD` 只含本卡文件；`git status --porcelain` 干净；`git log -1` 原文 |

**缺的基读数**：本卡未跑任何计划；`modules.tiles` 的快层基读数来自本树/基 `3e98e15e64b0` 的已有记录（126/99/0/27），动第一笔前应在快进后的树上确证一次；其余计划（`compile.tags`、`placement_fact` 等）在改动前各取一次 `[SUMMARY]` 作 A 类对照，不拿别树读数相加。

## 8. 与其它车道/阶段的相互影响

- `loop-stream-delivery`（item：owner coordinator，stage 开发，since 2026-12-16 15:54；枝 `lane/loop-stream-delivery-while-only`，树 `D:\Projects\Camel-wt\vjp-attr` @ `f0fda8de9d`）：改 `builder_control.cpp`（while 的流交付判据）、`opt.cml:103,127,207,230,240,270,274`、`analysis.cml:149`、`stream.cml`，批 2 迁移测试、批 3 benchmarks。与本卡源文件不重叠（我们明令不碰 `builder_control.cpp`/`opt.cml`/`analysis.cml`）；但 C3 要迁 103 个含 `#gpu/#cpu` 的用例，其中 `test/cases/modules/tiles` 的循环/流用例与它批 2 的测试迁移可能撞文件；且它改动 while 结构后，块标签事实在循环体上的附着要重新验证。建议：C1/C2 先落；C3 的标签拼写迁移与 loop 车道的批 2 排一下先后，或把循环用例交给后落者重底；新 `#on` 用例避开正在改的 while/stream 形状；C3 落地后通知所有在编枝改用 `#on`，别再加 `#gpu`。
- `stream-ending-value`（item：stage 设计，since 16:45；枝 `lane/stream-ending-value-followed-by`；树 `base-1438` @ `472133be74`）：先按“loop 局部终值 + `followed_by`/JOIN + chunks/segments”的清单，排 loop-stream 批 1–3 之后；设计文档 `e998bb287d` 已在 `origin/integration`。它不动本卡源文件当下，但会改流/循环 lowering 与测试；它的用例应从第一笔就用 `#on`，因此 C3 最好先于它的实现落地；否则它落 `#gpu` 后要再迁一次。若它先落，C3 rebase 时按同一 `#on` 语义重底它的新用例，并把 `#on(host)` 出口行为与终值/`followed_by` 的交互列进验证。
- 内核整理（当前：树 `D:\Projects\Camel-wt\slimming`，枝 `lane/release-0-3-0-kernel-tidy`，已在 `7be3841846` 落第一笔“frame layout 移到 core 头、context 不再命名 block programs”；其树 porcelain 0，后续还会动内核）：C3 改 `tags.h`/`tags.cpp`、`node_attrs.cpp`、`diagnostics/registry.tsv` 及其生成消息，`builder_tags.cpp`；若它后面动诊断文本/登记表/属性表或包 containers，会重叠。建议 C3 先落或与内核整理对好顺序；若它已改这些文件，C3 重底后保留 `#on` 文案与生成，不让“整理”把 `tiles.placement`/`#gpu` 带回来。C4 只在 stdlib/tiles 与测试，除 `census.sh` 外不碰内核。
- 规则/变换标签交集（另卡；日志 :934）：C3 只保证直接作用域；若该卡同期改 `builder_tags`/`tags.cpp`，先落 C1–C3 减重底；不在本卡顺手做交集。编译期求值器收成一套架构是发布事项里的另一条（不属本事项）：C2 只补 tag-arg 需要的调用点，不改架构，避免与那条线重复/冲突。
- 值表示/标量设备叶子（value-repr 线）：C4 的内部 `DeviceType` 处理取决于这条线；本卡只要求公开类型面取消和边界原子迁移，见第 9 节第 6 点。

## 9. 请决策者裁定的 8 点（含建议）

1. C3/C4 的提交先后与“同笔”：建议 4 笔，C3、C4 同一次落地（同一推送/合并批），不同提交；任务卡说“落尖后删”，卡 C-964 说“随本卡落地时同笔删”。若“同笔”必须是一笔提交，则合成 3 笔（C1、C2、C3+C4）。请裁 A/B。
2. `#on` 的声明位置与编码：建议 `#on` 是内核标准标签（`tags.cpp` 的 `declareStandardTags`，`Func|Nodes`，键 `on`，值 `(Symbol kind, Int index)`，规则 `inner`+`equalOnly`，`Decl::value` 编码 `Place`），`Place`/`host` 在 prelude，`tiles::gpu(i)` 在 tiles；`tiles::gpu` 无同名常量短名。备选：`#on` 用 prelude 标签声明，但需要给 Camel 标签补 key 规则/标准值回调，且内核不再集中知道它；不推荐。`host` 的 kind 文本：设计只写标准库定义 `host`，未写 `kind`；建议 `'host'`（`index: 0`，tiles 的 `host` 识别按此），若统一“模块名.名字”则 `'std.host'`。请裁。
3. 报告与诊断文本：建议 `TILES_PLACEMENT` 的 `body` 继续用 `gpu-required`/`host`（tiles 自己的答案），`body_fact`/`regions[].fact` 换 canonical place 文本（`""`/`host`/`tiles.gpu(0)`）；`std::gir`/`TagValueConflict` 显示通用元组 `(tiles.gpu, 0)`/`(host, 0)`（内核不认识名字，不特判 `Place`），tiles 的报告/错误另给可读的 `tiles.gpu(0)`。如果希望 `std::gir`/冲突消息也显示 `tiles.gpu(0)`，需要给属性文本加 Place 渲染（或内核认识字段名，违背“内核不认地方名字”）；请裁。也可以加 `body_kind`/`body_index` 结构化字段，测试更稳；建议先保持字段最小变化（只换 fact 文本），需要时再加。
4. 认领作用域里的未知/外来 place：建议 `tiles::compile` 拒绝（错误值/`GpuScopeUnsupported` 一类，点名 `kind(index)` 与节点），不静默退回；`host` 是显式出口；scope 外无遍认领 → 主机同值。`i != 0`：`tiles::compile` 编译期报错，与卡/`--devices` 无关；诊断可复用 `GpuScopeUnsupported` 或新消息，请裁是否要新诊断名。
5. 命名空间块标签的范围与诊断：C1 做成通用能力（推荐，不能只给 `#on` 打补丁）；空块/无可贴声明在命名空间标签处报，优先复用 `TagNotAtPosition`（带允许位置），若空块需要专门提示再增诊断码；模块位置在同一笔 C1 去掉。若实施发现需要保留命名空间 AST 节点、工作量超出本卡可承受，先停报，不把设计缩成“只支持函数/块”。请裁 C1 是否单独成卡/单独审；建议就在本卡 C1（它是 `#on` 的前置）。
6. 内部 `DeviceType` 与标量设备叶子：建议 C4 只取消公开类型面与注册（`Device<...>` 不可写、不可见、不打印），内部 `DeviceType` 若标量设备叶子表示未就绪可暂留但隐藏；同时开一张后续卡，判据 `git grep -w DeviceType -- src` 0 + 标量设备叶子经普通值边界的用例。若要求这次连内部一起删，C4 需要并入标量块/值表示工作（审计 7–11、value-repr 线），范围与风险显著增大。请裁。
7. 生成物与文档范围：生成物按 `generated-files.json` 由脚本重生成/合并批处理，本卡不手写；读文档必须改：`docs/cli*.md`、`docs/stdlib-reference.md`、`docs/diagnostics.md`、`docs/reference/camel-for-ai*`、grammar 手册。旧设计页（`docs/design/**`、旧 `design-principles*.md` 的 24 个文件等）建议留给设计重写批，不在本卡改；历史日志不动。若要求本卡把旧设计页也迁 `#on`/删 Device 叙述，请点名范围（会显著增加文档改动）。
8. C2 是否按“通用完整”做：建议 C2 把顶层常量、纯调用、结构体/元组、结构体参数都做通（设计 5.4 的封闭集合 + 放置需要），不只做 `tiles::gpu(0)` 一个特例；`Place`/`host`/`tiles::gpu` 定义随 C2 落（这样“不依赖 `#on` 先做”的 C2 才有独立验收面）。若想缩小公开 API 暴露，可把三个定义挪到 C3；请裁。

## 10. 构建账与边界

**构建账（截至清单时）**

- 本次清单零构建、未跑计划、未建提交、未推；`git status --porcelain` 空。
- 计划（待实施）：C1 与 C2 各至多 1 次 Release 构建，经 `camel-remote`，开工先报 hostname，点名计划并逐名对照 258 红表。C1 目标计划：`compile.tags`、`parse.frontend`、`tools.grammar`，必要时 `modules.definitions`/`modules.rules`；C2 目标计划：`compile.tags`、`parse.frontend`、`modules.tiles`（值/标签条目）、`tools.grammar`。不跑整层/整树。C3/C4 待 8 点裁定后另排。
- 现有基读数：`modules.tiles` fast 126 / 99 pass / 0 fail / 27 skip（基 `3e98e15e64b0` 记录，实施前在快进后重确证）；`compile.tags` 等在本清单时未跑，动前各取 `[SUMMARY]` 作 A 类对照。所有读数带树尖、构建、hostname、tier；`state=noslot`/树锁不算读数。

**边界：本卡不做**

- 规则/变换标签交集（另卡）；自动“主机读设备值插下载”的运行时/图实现（审计 7–11，另卡）；搬运“只发生一次/纯恒等”的全量重构（C4 只迁类型面与入口）；DLPack/异步边界；多卡与 `i != 0` 的实际多卡行为（0.4.0）；`tiles` 之外的设备后端；内核整理；编译期求值器架构合并。若决策者认为“类型里没有放置、取消即不再被用到”还包括内部 `DeviceType`/标量块表示，则 C4 范围要按第 9 节第 6 点扩大，不是本清单现在的 C4。

**风险排序**

- C1（命名空间标签是通用标签系统欠账，涉及 AST 传播/继承/位置校验）与 C2（顶层常量/pure-call 的编译期求值、模块构建顺序）是最大不确定性；C3 是机械迁移 + 语义读取者改写，量最大（103 用例、24 源文件、诊断/生成物）；C4 运行时迁移风险最高（旧 `DeviceValue` 句柄路径、标量叶子、`resident_*` 用例）。先在 C1/C2 的小步上拿绿读数，再开 C3/C4；每笔前重基、每笔后对自己改的 `.cml` 重录 AST。
- 如果时间紧：C1、C2 是两个可独立交付、可独立审的通用改进；`#on` 必须等它们。不要为了提前“落 `#on`”先做只支持函数/块、只支持 `#on(host)` 的缩水版——那会留下与设计（命名空间块、`tiles::gpu(i)`）不一致的第二套语义，后续还要拆。

**下一步**

- 本清单交决策者审；C1/C2 已批准先开，C3/C4 等第 9 节 8 点裁定。实施时顺序 C1→C2→（裁定后）C3→C4；构建/计划经 `camel-remote`，不 push/不 merge；每笔英文提交说明不含卡号、日期、枝名、哈希。
## 11. 决策者裁定（D-1216-44，8 点）

1. 取 **A**：C3、C4 同一合并批落、各自成提交（C1、C2、C3、C4 四笔）。
2. `#on` 作内核标准标签（键 `on`、值 `(kind, index)`，照 §9-2 建议）；kind 文本统一“定义它的模块.名字”：`std.host`、`tiles.gpu`；不给 prelude 开例外。
3. 照建议：内核/`std::gir`/`TagValueConflict` 显示通用元组（`(std.host, 0)`/`(tiles.gpu, 0)`），不认地方名字；tiles 自己的报告给可读的 `tiles.gpu(0)`；字段先最小变化。
4. 认领作用域里未知/外来 place、以及 `tiles::gpu(i)` 的 `i≠0`：`tiles::compile` 都用一条**新诊断**（如 `PlaceUnavailable`，点名 kind(index) 与节点）拒；不复用 `GpuScopeUnsupported`、不静默退回主机；`host` 是显式出口；作用域外无遍认领→主机同值。
5. C1 做通用命名空间块标签，就在本卡；工作量超了先停报，不缩成只支持函数/块。
6. C4 取消公开类型面与注册；内部 `DeviceType` 若标量设备叶子未就绪可暂留但不可见，同时开卡 `C-1216-44` 挂值表示线，0.3.0 内删净（判据 `git grep -w DeviceType -- src` = 0）。
7. 用户读的文档照清单改；规范性页（`docs/design/release/**` 与 `docs/design-principles.cn.md`）里还写 `Device<T>` 或旧 `#gpu/#cpu` 的，本卡同枝改掉；其余旧设计页留给设计重写批；历史日志不动。
8. C2 按通用完整做；`Place`/`host`/`tiles::gpu` 定义随 C2 落。C3/C4 现在排：C1→C2→C3→C4。

任务板：`task-68` = C1/C2，`task-74` = C3+C4。
