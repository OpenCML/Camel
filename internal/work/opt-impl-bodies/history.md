# std::opt 交回的程序不带 #impl 体，按需展开在优化之后拿不到体

## 2026-12-04T20:57+08:00 协调者：阶段

立项，当前阶段：设计。

## 2026-12-04 夜（协调者）

- 2026-12-04 20:57（协调者） **来源**：`lane/cc-eval-readings-sup1-fs-read`（`377ef60730`）在写“收回不许动程序持有的 `#impl` 体”的用例时，顺手量到一条与那笔改动无关的现象：**`std::opt` 交回的是它自己闭包的程序，里面一个 `#impl` 体都没有**。同一枚装、同一台机、同一组命令，两棵树（改前 `d34eb13fd0` 与改后 `377ef60730`）读数逐字相同：
  ```
  test::impl                     -> IMPL bodies 4   held graphs 23
  std::macro test::impl          -> IMPL bodies 4   held graphs 19     ← 收回修好之后保住的
  std::opt   test::impl          -> IMPL bodies 0   held graphs 4
  std::macro std::opt test::impl -> IMPL bodies 0   held graphs 1
  ```
- 2026-12-04 20:57（协调者） **为什么它不是那条车的活**：那笔改的是 `runCommit` 的收回集合（`claimed \ reached`，`reached` 从现持有者各自走来），而这里是 **`std::opt` 的交回语义**——优化 pass 交回的图里不含 `#impl` 体，跟收回规则无关（改前改后都是 0）。
- 2026-12-04 20:57（协调者） **为什么要紧**：设计原则 10.4 说 `#impl` 函数的语义体不在普通程序里，但“取该函数值的图仍到达它（static 或 callee 入口）”，普通调用走的是 kernel operator。若优化之后体是 0，**`jvp`/`pullback` 这类按需展开的消费者在 `std::opt` 之后拿不到体**；`feat/modules.autodiff` 的既有红看着像这一条，但要按判词逐条归因（见判据 3）。
- 2026-12-04 20:57（协调者） **待决策者定**：这条是记为缺陷（本事项即卡）还是并进 autodiff 那条线；默认按“记缺陷、不并”立卡，尚未派车道——分支闸未合 47 条（上限 40），等闸位下来再派。