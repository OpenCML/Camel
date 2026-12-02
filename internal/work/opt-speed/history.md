# Lang 优化库提速与前端三项：编号表、提交开销、按需生成图

## 2026-12-02T21:11+08:00 协调者：阶段

立项，当前阶段：开发。

## 21:20 立项（决策者 `D-1202-264`）：Lang 优化库提速与前端三项

- 来历：负责人 12-02 定"冻结前做"；依据与修法逐条在 `fsh-dev` 的 `internal/reports/2026-12-02-cc-claims-audit/opt-speed.cn.md` 与 `internal/plans/2026-12-04-freeze-acceptance.cn.md` 第一节第 5 件。
- 原定由决策者的 `dev-edges` 做，**改为协调者派车道**（`dev-edges` 回到"边只有三种"那件冻结项）。
- **先做不依赖 `opt.cml` 写法**的内核侧三件：
  1. `graph/read.cpp` 的 `canonicalNumbersOf` 按值返回整张编号表、`id()` 每次拷一份 ⇒ **改成从缓存的解里取单个编号**；
  2. **提交的开销只按改过的图算**（调用者表、草稿字节、事后检查现在按整个闭包）；
  3. 前端：**函数的图按需生成**（类型检查照旧整模块做；生成图阶段若报诊断，那些检查不得随可达性消失）、**剖掉 `declare math` 15 ms 与 `gct array` 32 ms 的热点**、**`opt` 不为饱和连带编 `rules`/`rewrite`**。
- `opt.cml` 里的算法改动（fold/dce 工作表、inline 的索引循环与每轮预算一次图事实、cse 的可达性）**等 `dm/core-editblocks` 落地之后做**。
- 判据九条（见 `item.toml`），其中"只 import `opt` 不调用的探针"是 **`/work/dm/dm-probe.tmp/withopt.cml`（容器，现约 146 ms 对只打印约 19 ms）修前修后按阶段报**。
- 另：`core-jit-classb` 的 `owner` 写 `decision-maker`、`branches = ["dm/core-jit-classb"]`（经手是决策者的 `dev-kinds`），免得插件报"无人经手"。
