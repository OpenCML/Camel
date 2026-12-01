# prl-each

## 2026-12-01 立项（决策者 `D-1201-087`）

**为什么立**：负责人新要求——**prl 的测试用例最后要用 `each` 一族的语法写**，尽量排进冻结前。顺序：① 先修回 `merge_sort` 两半串行的回退（`D-1201-083`/`D-1201-086`，最高优先、不变）；② prl 执行 EACH（四种取法）；③ 把 prl 用例改写成 `each`/`find`/`race`；④ 删 `unordered_foreach` 与 `:mark/*_arr`；⑤ 库函数 `find`/`any`/`all` 与列表推导式的糖；⑥ `dm/each-syntax` 的 7 笔逐笔判是否已被取代。

**前一步不绿不开下一步**；第 ② 步的设计与准备与第 ① 步并行。冻结前做到第几步就是第几步，没做完的接着做、不进定版树；**第 ① 步没有商量余地**。

**这一轮的开局**：① 两条车道在跑（加速期参照 + 构建机二分）；② `lane-editview-a` 领 `lane/prl-each-exec`；⑥ `lane-parked-rebase` 领 `lane/prl-each-dm-triage`（判读活，绑 `misc`）。
