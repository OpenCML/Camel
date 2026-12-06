# 属性装饰器 B 半：施工交接（下一个干净回合直接照做）

现场已核清、树是绿的。**这一笔必须一次跑完再交**：机制一删，14 份“证明装饰器生效”的用例立即红，拆成两笔没有绿点。

## 出发点
- 工作树 `D:\Projects\Camel-wt\_base-attrib`，枝 `lane/release-0-3-0-remove-superseded`，交回点 `5cec79c659`，`porcelain` 0；开工前 fetch 到 integration 尖端，`git merge --ff-only origin/integration`。
- 起跑前先看 preflight 的 `host: N GB free`（低于 5 GB 构建不会起，见 `internal/tools/camel-remote.ps1:41`）。

## 口径（已定，不再讨论）
1. `NodeTagSpec.decorator` 与 B 半一起删；A 半缩成 block-hash 落尖后的核对，不再删东西。
2. `attr::registerKey` 保留（属性键注册表，6 处调用）。
3. `@name` 语法保留、语义一律拒绝；拒绝只需一个收口点：`src/parse/src/ast/builder.cpp:367-374` 对每个 `FuncAnno` 报 `SemanticDiag::InvalidAnnotation`（文案“装饰器机制已删：`@name` 不再授予属性，请改用标签 `#name`”），不再生成 decorator 子节点；不碰 6 个 parser 文件。
4. `ops` 里那套同名 `AttrGrant`/`grant`/`CppRegistration::grant` 与 kernel 那套同笔清（两套记录 = 第二真相）。

## 施工面
- 删：`src/kernel/include/camel/core/module/attr_decorator.h`、`src/kernel/core/module/attr_decorator.cpp`、`src/stdlib/std/builtin/modules/test_attrs.h`、`test_attrs.cpp`；`factories.cpp` 摘 include 与注册块。
- 改：`operator_table.{h,cpp}`（删 `AttrGrant`/`declareGrant`/`grantOf`/`OperatorRecord::grant`）、`ops/operator_record.{h,cpp}`（删第二真相四处）、`tags.cpp:509-513`（删 grant 调用）、`tags.h:205`（连字段删）、`builder_decorators.cpp:246`（摘 `grantOf` 消费）、收口点 `ast/builder.cpp:367-374`。
- 用例 22 份：删 14（`compile/decorators/{blocks,grants,cse}`、`linear/nvm/decorator_{bare,local,multi,single,value_pass}`、`compile/overloads/decorated_{overloads,call_mismatch}`、`consistency/decorated_overloads_export/{lib,lib_dec}`、`modules/onnx/export_unclassified`），**每份写一行“它原本只证明装饰器生效、其余仍有覆盖”**；改期望 5（`block_mismatch`、`decorator_nonfunc_return`、`err_decorated`、`err_numeric_annotation`、`err_old_annotation`）；留 3（`tools/grammar/functions.cml` 与 `real_decorators.scopes`、`modules/autodiff/err_vjp_annotation.cml`）。
- 计划 6 份：`compile/decorators.plan.toml` 整份删并清 `test/selection/moved-entries.json` 里它的条目；`compile/overloads`、`consistency/decorated_overloads_export`、`linear/{closures_and_state,fvm_nvm_diff}`、`compile/{core,generics,var_closure}` 的条目删改；`tools/grammar.plan.toml` 保留。
- 文案 4 处：`semantic.cpp:325`、`:561-565`、`registry.tsv:156`、`examples.tsv:163`。
- 工具白名单 2 处：`test/tools/import-audit.mjs:64`、`test/tools/cppexec/census.sh:213` 里的 `test_attrs`。

## 交回
读数 = `compile/overloads`、`consistency/decorated_overloads_export`、`linear/closures_and_state`、`linear/fvm_nvm_diff`、`tools/grammar` 的 `[SUMMARY]`，加 `BUILD_EXIT`、`[TREE]`、`check-doc-links`；`rev-list origin/integration..HEAD`、`diff --stat`、`porcelain`；不 push。

## 之后
A 半在 `lane-block-hash` 的“只留 `#kernel`”落尖后另做一笔：只核 `#kernel` 标签仍由 `declareNodeTag` 生效、`declareGrant` 路径零引用。`attempt`/`isolate` 等故障是值落尖；`Device`/旧流编码本周不动。