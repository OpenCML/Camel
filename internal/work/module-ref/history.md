# 模块一级导出按 module::name 与命名导入取值（std::opt 取不到）

## 2026-11-30T14:07+08:00 决策者：阶段

立项，当前阶段：开发。缺陷：两段式引用整条不通，三段的 std::cxx::cse 能通。设计原则写明流水线是 f->std::opt 这样的函数组合，按缺陷修，不改写法。

## 2026-11-30T14:18+08:00 协调者：决策者定性为编译器缺陷，补解析不改写法

`std::print`/`std::nvm`/`std::macro`/`std::opt` 两段引用一律 `ImportNameNotExported`（`:4:13`），`std::cxx::cse` 三段正常；命名导入 `import { opt } from std` 后裸名也被拒。两条路径都要通、各一条用例；`hot.cml` 等解析落地后由决策者改成 `f->std::opt`。同一车道把 `pass.cpp:990` 的 `resolvePassWithModule` 定义移进 `camel::execute`（声明保留为唯一入口）。
