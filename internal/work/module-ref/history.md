# 模块一级导出按 module::name 与命名导入取值（std::opt 取不到）

## 2026-11-30T14:07+08:00 决策者：阶段

立项，当前阶段：开发。缺陷：两段式引用整条不通，三段的 std::cxx::cse 能通。设计原则写明流水线是 f->std::opt 这样的函数组合，按缺陷修，不改写法。

## 2026-11-30T14:18+08:00 协调者：决策者定性为编译器缺陷，补解析不改写法

`std::print`/`std::nvm`/`std::macro`/`std::opt` 两段引用一律 `ImportNameNotExported`（`:4:13`），`std::cxx::cse` 三段正常；命名导入 `import { opt } from std` 后裸名也被拒。两条路径都要通、各一条用例；`hot.cml` 等解析落地后由决策者改成 `f->std::opt`。同一车道把 `pass.cpp:990` 的 `resolvePassWithModule` 定义移进 `camel::execute`（声明保留为唯一入口）。

## 2026-11-30T14:26+08:00 协调者：病因更正——不是两段式坏了，是遍声明不导出成实体

实测：`json::decode`/`graph::name`/`fs::read_text` 两段都通；`std::cxx::cse` 也通（它的声明带 `#op`）。不通的是**遍声明**：`builder.cpp:1042` 的注释（"A pass is a function the pipeline applies… nothing to export"）与 `builder_modules.cpp:1354`（导出表跳过 passDeclarations）明说不导出 ⇒ `std::opt`/`std::nvm`/`std::macro`/`std::print`/`tiles::compile`/`tiles::census`/`graph::probe_handle` 全报 `ImportNameNotExported`，DESIGN 13.2 那条链今天一处不成立。
**裁定：走 (a)**——按 238① 的精神让遍声明成为可调用函数值并导出（不改 `std.cml` 写法）；语义边界只到"成为值、可被调用（调用=把这个遍应用到当前图）"，若会改变"遍怎么被应用"则停手报协调者。
同路撞出的两条独立缺陷另记卡片：`onnx::export` 的 `KeywordAsIdentifier`（关键字做标识符）、`opt::fold` 的 `GenericFunctionAsValue`（泛型函数当值）。

## 2026-11-30T19:27+08:00 协调者：阶段

→ **完成**。分支已全部合入 integration（现算在尖上），读数在当日合并批与晋级里。

