# 命令行调用入口模块自己声明的遍时，省略带默认值的参数报 ParamArgumentMissing

## 2026-12-02T15:47+08:00 协调者：阶段

立项，当前阶段：讨论。

## 2026-12-02 15:47（协调者）立项
决策者报的缺陷（`D-1202-147`）：命令行调用**程序自己模块里导出**的 Camel 遍、省略带默认值的参数时报 `ParamArgumentMissing`（“没有值也没有默认值”）——默认值被忽略。复现：`p5.cml` 里 `with <budget: int = 4096> export func myopt::<F>(f: F) => F! when is_function::<F>() { return f->opt::inline<growth_budget: budget> }`，`main` 里 `println((g->myopt)!(2))`；`camel p5.cml p5::myopt std::nvm` 报错，`camel p5.cml p5::myopt budget=0 std::nvm` 正常打印 14。对照：库里的 `opt::inline`（`growth_budget` 有默认）命令行正常、程序内 `g->myopt` 不写参数也正常 ⇒ 缺口只在“命令行 + 入口模块自己声明的遍 + 省略带默认值的参数”。修在产出处（命令行与程序内同一套缺省规则），不另写一份。