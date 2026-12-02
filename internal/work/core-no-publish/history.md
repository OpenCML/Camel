# core-no-publish

语义层没有程序对象；图的释放只有一条路。

- 主人：决策者（子代理 `dev-release`，枝 `dm/core-no-publish`、`dm/core-release`）。
- 判据原文在 `internal/plans/2026-12-04-freeze-acceptance.cn.md` 第二节。

## 记录

- 2026-12-02 16:45（协调者）立项（`D-1202-165`）：①语义层没有程序对象——**提交只交回新函数值、不替换上下文的"当前运行程序"**，删提交间比较并交换/`rebase`/冲突合并，游离程序的手工登记删掉、生命周期只看可达；②**图的释放只有一条路**——`capacity.fold_clone_limit` 的段错误（`SIGSEGV`，伴 `std::opt constant_budget=100000000` 的 "block space (data blocks) is exhausted"）与 Debug 两处内核断言。