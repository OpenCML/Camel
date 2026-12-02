# 审计：库、运行时与工具文档组（training / parallel-scheduling / concurrency / io-concurrency-streams / gpu / tiles-route / tiles-targets / cpp-standalone / cli / stdlib / testing / showcase / public-repo，加 docs/cli.md 与 roadmap）

说明：本文件由四份分组审计合订，各组正文与表格在下面依次给出；每组开头的"本组最要紧的差距"即该组的严重度排序。代码固定在 audit-tree（integration 91b8cfe146），只读，没有构建与运行。合订前对最要紧的差距做了抽核（见末尾"抽核记录"）。

---

# 审计：training（6 份）、parallel-scheduling、concurrency

只读审计，代码固定在 `audit-tree`（HEAD 91b8cfe146）。证据路径相对 audit-tree；"未核"表示没读到代码行。论文指 `Camel-Archive/CC2027/paper/` 与 `ECOOP2027/`，只做过 grep。

## 本组最要紧的差距（按严重度）

1. **求导有两套引擎并存**（有两套，论文只陈述了新的一套）。
   - 旧：`autodiff` 模块的 C++ 引擎，`src/stdlib/autodiff/pullback.cpp` 5791 行加 `src/kernel/core/derivative.cpp` 的 `DerivativeRegistry`（`src/stdlib/autodiff.cml:47-49`）。
   - 新：Lang 组合 `grad = transpose(split(jvp(first_with_as_param(f))))`，规则在 `src/stdlib/rulesets/jvp.cml`（2667 行）、`transpose.cml`（1938 行）、`vmap.cml`（664 行），入口 `src/stdlib/vjp.cml:198/218/240`。
   - 谁还在走旧路：`from autodiff` 的文件数 test 403、benchmarks 38、showcase 20、docs 9、examples 2；`from vjp` 分别 238、14、13、3、5（grep 实测）。`vjp.cml:208` 注释明说"switches `import { with_grad } from autodiff` to `from vjp`"，默认没有切。`remat` 只在新引擎里（`pullback.cpp` 无 remat）。
   - 新路"点名拒绝"：`grad(grad(f))` 因 jvp 只提升"显然"的被调者而报 `jvp has no forward transform`（`vjp.cml:188-195`）；`test/cases` 里 29 个文件断言 `has no forward transform/rule`、`has no transpose` 一类拒绝。
   - 论文 CC `sections/05-libraries.tex:27-31` 陈述 `vjp(f) = transpose(split(jvp(f)))`；:45 的 `with_grad` 例子没说是哪个引擎。
2. **`std::prl` 仍有自己的逐节点解释器**（"只管并行不管执行"与实现相反/两套）。
   - 新路：默认 `bytecode=true`（`src/stdlib/std.cml:316`），串行图和"有循环且无可分叉"的图交 fvm 字节码（`src/stdlib/std/prl/handoff.cpp:790-796`）。
   - 旧路没撤：`taskflow.cpp`（4290 行）的节点级线性解释与任务图，`linear` 开关（`std.cml:299-301`），"evaluated node by node"（`taskflow.cpp:838、917`），`runEachInBlocks` 用节点解释器跑 EACH 块（`taskflow.cpp:2214-2260`）。
   - 每次激活仍现建 `tf::Taskflow`（`taskflow.cpp:2469、3048、3861、4072`）；高阶标记算子仍按 `isMarked` 认，11 处（taskflow.cpp 7、taskflow.h 4，另 `exec_plan.cpp:1334`、`fvm/compile.cpp:597`、`nvm/nodevm.cpp:748`）。
   - 论文 CC `05-evaluation.tex:22/31` 评估了 `std::prl`，未陈述两层分工。
3. **`atomic` 块、资源修饰词 `exclusive`、`cancellable` 完全未实现**。`src/parse/src/syntax/lexer.cpp`、`parser.cpp` 无 `atomic`；`ResourceModifiers`（`src/kernel/include/camel/core/resource_semantics.h:147-151`）只有 unordered/idempotent/overwriting/readonly/observed；`cancellable` 全仓 0 处。`docs/language/04_execution_model.md:191-216` 已把 `atomic` 当现行语言写出。论文：否。
4. **训练阶段 2 整段未做**：`src/stdlib/tiles` 无 Philox（Philox 只在 `src/kernel/include/camel/utils/philox.h`、`random/`、`std/cpp`）；无 `Device<Key>`/`Device<int>`（`tiles/signatures/tiles.cml:32` 的 `upload` 只收 `f32[...]`）；无传输统计。论文：否。
5. **多卡、`camel inspect --memory`、`--ops --support`、梯度累积均未实现**：`NCCL`、`all_reduce`、`data_parallel` 全仓 0 处；`src/tools/camel-cli/config.cpp:950` 只有 `--ops`；`optim.cml` 无累积。论文：否。
6. **"由定义图推出反向/Tiles"未实现**：`definitionOf`（`src/kernel/include/camel/runtime/definitions.h:107`）除 `definitions.cpp` 自身外全仓无调用，autodiff 与 tiles 都不读它。
7. **`Key` 与规定相反**：`src/stdlib/random.cml` 中是公开结构体 `{ hi: int, lo: int }`；`src/stdlib/tree.cml:34` 对结构体递归，树里的 Key 被拆成两个 int 叶子，检查点按 `key.hi`、`key.lo` 写两个文件，与设计 4.1"Key 作为叶子"相反。
8. **`@recompute` 以另一个名字、形态存在**：实现是 `remat(f)`（`src/stdlib/transforms/signatures/transforms.cml:133`），无 `@recompute` 标注；只被新引擎 `split` 读（`jvp.cpp:1535`）；区域内带状态随机数的拒绝缺失（`remat_operator.cpp` 无 rng/effect 检查）；T3 仍写"待定"，代码已选 `remat`。
9. **原子替换接口与设计相反**：设计 8.1 与 `bytes.cn.md` 写 `fs::replace(path, b)` 且"`write_*` 保持原样"；实现无 `replace` 导出，而是给 `write_text/write_bytes` 加 `atomic: bool` 参数（`src/stdlib/fs.cml:46、63`，底层 `fs/binary.cpp`）。
10. **混合精度语义有分歧**：设计 6.2 写归约按 f32 规范算法，实现 bf16/f16 的 `array::sum` 用 f64 累加再舍入一次（`test/cases/modules/stdlib/reduced_sum_refused.cml` 头注释）；设计说 cuBLAS BF16 路径的 `reassociate` 可去掉，实现测试仍要三项权限齐备（`test/cases/compile/numeric/bf16_permission_gate.cml:2-7`，`tiles/src/codegen.cpp:28`）。需裁定以哪边为准。

文档陈旧（非代码差距）：`training/implementation.cn.md` 说 bf16 存储未完成，代码已有；`training/bytes.cn.md` 末段说 `save_tree/load_tree` 尚待，已实现；`training/README.cn.md` 3.2 说四个树算子在 `ckpt`，实际 `tree_map/tree_reduce/tree_unzip/tree_paths` 在 `src/stdlib/tree.cml`，只有 `tree_leaves` 仍在 `ckpt`；`src/stdlib/tiles.cml:14` 注释说"reports of a run list every such transfer"，而设计 4.4 已取消该报告；训练稿写 `@numeric`，`docs/design-principles.cn.md:558` 已定为 `#[...]` 标签。

---

## 一、training/README.cn.md

| 规定 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|
| §3.1 树 = 结构体与元组嵌套，其余（含数组、映射、enum）为叶子 | 已实现 | `src/stdlib/tree.cml:34` `case struct \| tuple`，`case _` 为叶子 | 无 | 否 | — |
| §3.1 展开在编译期，运行时无遍历开销 | 已实现 | `tree.cml` 用 `match type` + `static for`；`training/tree.cn.md`；`test/cases/modules/tree_operations.cml` | 无 | 否 | — |
| §3.2 `tree_map<f>(t1..tn)` 叶子边界由 t1 定，结构不符编译错误并指出第一个不同路径 | 已实现 | `tree.cml:48-55`；`test/cases/modules/tree_shape_error.cml`（错误文本未核） | 无 | 否 | — |
| §3.2 `tree_unzip(r, like)` | 已实现 | `tree.cml:66` | 无 | 否 | — |
| §3.2 `tree_reduce<op>(t, init)` 规范顺序左折叠 | 已实现 | `tree.cml:57-63` | 无 | 否 | — |
| §3.2 `tree_leaves(t)`、`tree_paths(t)` | 部分实现 | `tree_paths` 在 `tree.cml:25`；`tree_leaves` 仍是原生算子 `ckpt:tree_leaves`（`src/stdlib/ckpt/module.cpp:32-56`、`src/compile/src/gir/tree.cpp:36`），因 Camel 不能把元组元素拼进元组（`tree.cml` 头注释） | `tree_leaves` 不在 `tree` 库而在 `ckpt`，编译器特判 | 否 | 1 个原生算子 + gir/tree.cpp |
| §3.2 叶子边界永远由树实参类型决定，不由回调决定 | 已实现 | `tree.cml:48-55` 只按 T 分支 | 无 | 否 | — |
| §3.3 规范顺序：深度优先、字段声明序、元组按下标 | 已实现 | `tree.cml` 的 `static for n, _ in fields T`；`tree.cn.md` 记浮点左折叠用例 | 无 | 否 | — |
| §3.4 `Device<{a:A,b:(B,C)}>` 类型构造时规范化为逐字段 Device | 已实现 | `src/stdlib/tiles.cml:33`；`test/cases/modules/tiles/device_tree.cml:6-7` | 无 | 否 | — |
| §3.4 `upload`/`download` 接受树；叶子须是 Device 支持的类型，否则编译错误指路径 | 部分实现 | `tiles/signatures/tiles.cml:32` `upload(value: f32[...])`；`implementation.cn.md` 记"实际传输支持 f32 张量和 float 叶子" | 叶子限 f32 张量与 float，无 int、Key、bf16/f16 设备值 | 否 | tiles |
| §3.5 `adam::<P>`、`ema::<P>`、`sq_distance::<P>` 对所有结构通用 | 已实现 | `test/cases/modules/tree_training.cml`；`src/stdlib/optim.cml:134-165` | 无 | 否 | — |
| §3.6 展开在类型确定后、自动微分前 | 已实现 | `autodiff.cml:35-38` 要求 `std::macro` 已展开；`tree_training.cml` | 无 | 否 | — |
| §4.1 `Key` 是不透明 128 位值类型，参与树操作（作为叶子） | 与规定相反 | `random.cml`：`export type Key = { hi: int, lo: int }`；`tree.cml:34` 对结构体递归 | 不是不透明类型也不是叶子 | 否 | random.cml、检查点格式 |
| §4.1 带键函数纯；全局流只有 `seed`、`next_key` 两个有状态原子 | 已实现 | `random.cml`：`seed ... uses var rng`、`next_key ... uses var rng` | 无 | 否 | — |
| §4.1 Philox4x32-10；元素 i 取 `fold(k,i)`；uniform `(bits>>8)*2^-24`；randint 无偏拒绝；fold/split 用 Philox 派生 | 已实现（CPU） | `random.cml`：`#op('rand:philox')`、`below`（:134-138）、`derive`、数组 `normal` 按元素 `fold(k,i)` | 无（CPU 侧） | 否 | — |
| §4.1 键派生、uniform、randint 跨设备逐位相同；normal 在 CPU 与 Tiles 共用超越函数 | 未实现（设备侧） | `src/stdlib/tiles` 内 philox 0 处 | Tiles 无设备 Philox | 否 | tiles 内核 + 测试 |
| §4.2 `gather(data, idx)` 取批量 | 部分实现 | 实现叫 `take`（`tensor/signatures/tensor.cml:145-146`，核心 `:op/idx_take`）；`gather` 名无算子；Tiles 是否降低 `take` 未核 | 名称不同，设备端未核 | 否 | tensor/tiles |
| §4.3 一个 `#gpu` 函数完成整步，`Device<State>` 常驻，含 `Device<Key>`/`Device<int>` 或留主机 | 未实现 | 全仓无 `Device<Key>`/`Device<int>` | 无常驻整步 | 否 | tiles 区域编译、类型 |
| §4.3/§11.2 非报告步主机与设备传输为零字节；传输统计 | 未实现 | tiles 内无传输统计（h2d/d2h/transferStat 0 处） | 无统计 | 否 | tiles |
| §4.4 搬运是普通有副作用的操作，不设专门报告 | 已实现 | `tiles/signatures/tiles.cml:32` `upload ... uses var driver`；仅 `tiles.cml:14` 注释陈旧 | 1 处注释与设计相反 | 否 | 1 处注释 |
| §5.1 `camel inspect --ops --support` 生成支持矩阵，写入 docs，CI 检查 | 未实现 | `config.cpp:950` 只有 `--ops`；全仓无 `--support`；docs 无矩阵文件 | 生成器与 CI 缺 | 否 | camel-cli + 注册表 + CI |
| §5.2 无原生 VJP 时由定义图求导；无原生实现时 Tiles 降低定义图 | 未实现 | `definitionOf`（`runtime/definitions.h:107`）无外部调用 | 前提没接到求导与 Tiles | 否 | autodiff 两引擎 + tiles |
| §5.3 每个可求导算子 f64 有限差分检查；支持矩阵不得倒退 | 部分实现 | `test/cases/modules/autodiff/` 存在（覆盖面未核）；无矩阵故无 CI 比较 | 矩阵部分缺 | 否 | 测试 + CI |
| §6.1 `bf16`/`f16` 元素类型；`as Tensor<bf16>` 就近舍入偶数优先，无需许可 | 已实现（CPU） | `src/stdlib/tensor/dtype.h:7-18`；`gct/builder.cpp:127`；`prelude.cml:768`；`test/cases/modules/tensor/dtype/bf16_cast_no_permission.cml` | 无 | 否 | — |
| §6.2 逐元素 bf16 运算：f32 中算再舍入一次 | 已实现 | `tensor/dtype.h:18-20` | 无 | 否 | — |
| §6.2 矩阵乘与归约：bf16 转 f32，按 f32 规范算法，最后舍入一次 | 部分实现 | `array::sum` 对 bf16 用 f64 累加再舍入（`reduced_sum_refused.cml` 头注释）；tensor 归约未核 | 累加宽度与设计（f32）不同 | 否 | array/tensor 归约 |
| §6.2 Tensor Core 路径默认允许，`reassociate` 可去掉 | 与规定相反 | `bf16_permission_gate.cml:2-7`：三项权限齐备才选 `cublas_bf16`（`tiles/src/codegen.cpp:28`） | 实现仍要 reassociate | 否 | tiles schedule + 测试 |
| §2.3/§6.2 数值许可写作 `@numeric(...)` | 与规定不同（文稿写法） | `docs/design-principles.cn.md:558`：数值许可就是标签 `#[reassociate, contract]`；测试用 `#[...]` | 训练稿未跟设计原则 | 否 | 文档 |
| §6.3 自动微分中转换的反向是反向转换 | 未核 | `test/cases/compile/transforms/jvp_structural_zero_at_the_half_widths.cml` 有半精度测试，转换反向未读到 | 未核 | 否 | — |
| §7 `camel inspect --memory` | 未实现 | `config.cpp` 无 `--memory` | 缺 | 否 | camel-cli、graph 分析、tiles |
| §7 `@recompute` 标注；区域内带状态 `randn` 拒绝 | 部分实现（两套且名称不同） | `remat(f)` 函数变换（`transforms.cml:133`），由新引擎 `split` 读（`jvp.cpp:1535`）；`pullback.cpp` 无 remat；无 `@recompute`；`remat_operator.cpp` 无 rng 检查 | 名称/形态不同；C++ 引擎不支持；随机数拒绝缺；T3 未裁 | 否 | transforms + autodiff C++ |
| §7 梯度累积库函数，`tree_map` 对位相加 | 未实现 | `optim.cml`、`nn.cml`、`autodiff.cml` 无 accum/microbatch | 缺 | 否 | optim/nn |
| §8.1 `Bytes` 内建类型名；`string` 只表文本 | 已实现 | `gct/builder.cpp:132` | 无 | 否 | — |
| §8.1 `read_text/write_text` 与 `read_bytes/write_bytes`；`read_chunk` 返回 `Bytes` | 已实现 | `fs.cml:26-64`（`read_chunk ... => Bytes!` :43） | 无 | 否 | — |
| §8.1 `decode/encode`、`from_bytes::<f32>(b, shape)`、`to_bytes(t)` 小端 | 已实现 | `bytes.cml:16/23`；`tensor.cml:356`；`tensor/signatures/tensor.cml:449` | 无 | 否 | — |
| §8.1 `fs::replace(path, b)`；`write_*` 保持原样 | 与规定相反 | `fs.cml` 无 `replace`；`write_text/write_bytes` 加 `atomic: bool = false`（:46、:63） | 接口形状不同 | 否 | fs.cml、文档 |
| §8.2 `save_tree<dir>`/`load_tree::<T>`，每叶一文件、清单、临时目录整体改名、`.<名>.ckpt-previous` | 已实现 | `ckpt.cml:54、67`；`ckpt/src/checkpoint_io.cpp:6-16, 285-309`；`checkpoint.cpp:348` | Windows 分支文档自认未执行，未核 | 否 | — |
| §8.2 标量与键为文本；载入按 T 检查结构、dtype、形状 | 部分实现 | `ckpt.cml` `has_ckpt_form` 把 `Key` 当 struct 展开 | 随 Key 的缺口 | 否 | 同 Key |
| §8.2/§11.2 恢复训练与不中断逐位相同 | 部分实现 | 库层往返与中断恢复一致（`checkpoints.cn.md` 实测）；整步随机恢复依赖 Key + 设备常驻，未做 | 完整训练恢复验收未做 | 否 | 阶段 2 |
| §8.2 数据版本：清单哈希，不符警告 | 已实现 | `ckpt.cml:53、66` | 无 | 否 | — |
| §8.3 分片读取、游标进检查点、运行时预取 | 未实现 | 全仓无 prefetch；T4 本身待定 | 缺（接口待定） | 否 | io/stream + tiles |
| §8.4 单进程百万步耐久测试 | 未实现 | `test/plans` 无耐久计划 | 缺 | 否 | 测试 |
| §9 多卡：集合通信算子、故障传播、NCCL、固定归约顺序、等价性与可复现性测试 | 未实现 | `NCCL`、`all_reduce`、`data_parallel` 全仓 0 处；`implementation.cn.md` 自认 NCCL 草稿独立暂存 | 阶段 7 整个缺 | 否 | 核心 + tiles（大） |
| §9.2 样本 j 噪声用 `fold(k, j)` 按全局下标 | 已实现（库层） | `random.cml` 数组 `normal` 按元素下标 | 多卡未做，无法验 | 否 | — |
| §10/§11 阶段 1–7 验收 | 部分实现 | 阶段 1 大体完成；2–7 如上；`implementation.cn.md` 表格自认 | 阶段 2–7 | 否 | 同上 |

## 二、training/bytes.cn.md

| 规定 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|
| `Bytes` 核心拥有的不可变名义类型 | 已实现 | `src/kernel/core/type/bytes.cpp`；`gct/builder.cpp:132` | 无 | 否 | — |
| `bytes` 模块导出 `encode/decode/from_array/to_array/size/concat` | 已实现（部分未核） | `bytes.cml:16/23/29/34`；`size`、`concat` 未读到 | `size/concat` 未核 | 否 | — |
| `read_text/write_text` 检查 UTF-8；`try_read_text` 返回 `EncodingError` | 部分实现 | `fs.cml:26` 有 `read_text`；`try_read_text` 未读到 | `try_read_text` 未核 | 否 | — |
| `replace(path, bytes)`（独占临时文件、fsync、改名） | 与规定不同 | 无 `replace` 导出；由 `write_bytes<..., atomic:true>` 提供，底层 `fs/binary.cpp` | 同上表 | 否 | 同上 |
| `hash::sha256` 有 `Bytes` 重载 | 已实现 | `hash.cml:19` | 无 | 否 | — |
| `tensor::to_bytes`、`from_bytes::<f32/int/bool>` | 已实现 | `tensor.cml:356`；`tensor/signatures/tensor.cml:449` | 无 | 否 | — |
| `str::from_bytes` 已删除 | 已实现（grep 确认没有了） | `grep from_bytes src/stdlib/str*` 0 处 | 无 | 否 | — |
| 末段"save_tree/load_tree 尚待" | 文档陈旧 | `ckpt.cml:54/67` 已存在 | 文稿未更新 | 否 | 文档 |

## 三、training/checkpoints.cn.md

| 规定 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|
| `save_tree`/`load_tree` 属 `ckpt` 模块 | 已实现 | `ckpt.cml:54、67` | 无 | 否 | — |
| 叶子支持 Tensor<f32/int/bool>、f32/float/i32/int/bool/string/Bytes；数组、映射等不支持 | 部分实现 | `has_ckpt_form`：`case array => is_numeric::<ElementOf<T>>()` 接受数值数组 | 数值数组被接受，与文档"数组不支持"相反（以文档措辞为准则须收紧，或改文档） | 否 | ckpt.cml / 文档 |
| 文件名 = `tree_paths`，根路径空 → `_root`；浮点标量写位模式十六进制 | 已实现（未逐行核） | `ckpt/src/checkpoint.cpp` | 未逐行核 | 否 | — |
| `manifest.json` 记 schema、版本、结构、SHA-256、dtype/shape | 已实现（未核内容） | `test/plans/feat/modules/ckpt.plan.toml` 存在 | 未核 | 否 | — |
| 两步改名发布；整体替换；重解析点拒绝；跨卷明确失败 | 已实现 | `checkpoint_io.cpp:6-16, 285-309` | Windows 分支未核 | 否 | — |
| 并发写同一检查点不受支持，不加锁 | 已实现（约定） | 同上 | 无 | 否 | — |
| 载入先读字节全部校验再重建；错误带路径 `CheckpointError` | 已实现 | `checkpoint.cpp:343` | 无 | 否 | — |
| 原生算子内核不在运行时读静态类型（原则 5.5）；`load_tree` 仍读，已知遗留 | 与规定相反（文档自认） | `checkpoint.cpp:343` `asFallible(norm.resultType())` | 违反 5.5，等泛型展开设计 | 否 | ckpt + ABI |
| `Key` 待随机数阶段接入 | 部分实现 | `Key` 已存在但以结构体展开入检查点 | 见训练表 | 否 | — |
| 验收：各调度器往返一致、GC 压力、损坏拒绝等 | 已实现（文档记录实测） | `checkpoints.cn.md` 实测节；`checkpoints.plan.toml` | 本次未复跑 | 否 | — |

## 四、training/implementation.cn.md

| 规定 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|
| `Device<{...}>` 类型构造时规范化 | 已实现 | `device_tree.cml:6-7` | 无 | 否 | — |
| `cloneWithParams/cloneWithArguments` 返回 `Type*`，模块 ABI 升级 | 未核 | 未逐处读 | 未核 | 否 | — |
| `upload/download` 接受嵌套结构体/元组，传输支持 f32 与 float，不支持叶子编译期报路径 | 已实现 | `tiles/signatures/tiles.cml:29-32`；`device_tree_invalid.cml` 存在 | 同训练表叶子限制 | 否 | — |
| 传输先复制为本机快照再调 CUDA；重建结果时禁止收集 | 未核 | `tiles/notes/transfers.md` 有说明，代码未逐行核 | 未核 | 否 | — |
| "真正的 bf16 存储…继续推进" | 文档陈旧 | bf16/f16 存储已有（`tensor/dtype.h:7`）；`remat` 已有 | 文稿未跟上 | 否 | 文档 |
| `let p: Model = {...}` 显式转换缺陷未修复 | 未核 | 未读到测试或修复 | 未核 | 否 | — |
| 阶段表：阶段 1 部分，2–7 未完成 | 已实现（自述与代码一致） | 见训练表 | 无 | 否 | — |

## 五、training/tree.cn.md

| 规定 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|
| `tree_map/tree_reduce/tree_unzip/tree_leaves` 在 GIR 建图时展开 | 部分实现 | 前三者现为 Camel 库（`tree.cml`，`static for`，在 `std::macro` 展开）；`tree_leaves` 在 `compile/src/gir/tree.cpp:36` 展开 | 文稿陈述的实现位置已变，`tree_leaves` 仍特判 | 否 | 文档 + 1 个原生算子 |
| `tree_paths` 由纯 Camel 的 `tree` 库用 `match type` 写 | 已实现 | `tree.cml:25-31` | 无 | 否 | — |
| 回调复用普通调用的实例化、重载、闭包捕获、效应记录 | 已实现 | `tree.cml` 直接调用 `f(...)` | 无 | 否 | — |
| `tree_unzip` 空参照树给明确诊断 | 未核 | `tree.cml:66` 未见该诊断 | 未核 | 否 | — |
| 数组、映射等作叶子；可空/可失败/可变单元不按元组展开 | 已实现 | `tree.cml` 只匹配 struct/tuple | 无 | 否 | — |

## 六、training/type-arguments.cn.md

| 规定 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|
| `id::<int>(7)` 编译期选泛型实例；`repeat::<int><3>(5)` 类型实参与 with 参数分开 | 已实现 | `src/compile/src/gct/tree.cpp:459`；全仓大量 `::<T>` 用法 | 无 | 否 | — |
| `::<...>` 记为独立 CST/AST 构造，GCT 为 `TAPP(callee, TYPE...)` | 已实现 | `gct/tree.cpp:459、862` | 无 | 否 | — |
| 原生算子类型解析增加 `resolveForCall`，默认解析器拒绝不属于它的显式类型实参 | 已实现 | `gir/builder.h:2207、2741` | 无 | 否 | — |
| 返回位置可用函数头声明的类型参数 | 已实现 | `from_bytes::<T>` 等依赖 | 无 | 否 | — |
| 期望类型覆盖直接声明、已知形参、声明的返回位置；结构字面量字段、嵌套泛型调用"尚需完善" | 部分实现（文档自认） | `type-arguments.cn.md` 末段 | 复杂位置未覆盖 | 否 | gir builder |
| `json::decode_as` 迁移到显式类型/期望类型 | 未核 | 未读 `json.cml` | 未核 | 否 | json |

## 七、parallel-scheduling/README.cn.md

| 规定 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|
| 初心：`std::prl` 只管调度，顺序片段交最快的顺序引擎；无可并发时退化成 `std::fvm` | 有两套 | 新：`bytecode=true`（`std.cml:316`），`handoff.cpp:790-796`；旧：`taskflow.cpp`（4290 行）节点级线性解释、任务图、`linear` 开关 | 解释器未删：凡不被 handoff 接走的图（可分叉函数、含 EACH 的块）仍逐节点解释 | CC `05-evaluation.tex:22/31` 评估了 prl，未陈述分工 | `std/prl/`、fvm 接口，动执行后端 |
| `std::prl` 不再有自己的逐节点解释器；同一段代码在 prl 下与 fvm 下是同一份字节码 | 与规定相反 | `std.cml:299-301` `linear` 仍"Evaluate every graph node by node"；`taskflow.cpp:838、917`；`taskflow.cpp:2214-2260` | 解释器与任务图仍是 prl 主体 | 否 | 同上，大 |
| 静态下限：用 `relative_cost` 估代价，低于阈值顺序执行 | 未实现 | `relative_cost` 只在 `graph` 模块（`graph/read.cpp:671`）与算子记录；`std/prl/` 0 处；prl 用 `graphIsHeavy`（`taskflow.cpp:571-640`）与 `worthTask`（:1413-1443） | 用另一套重/轻启发式 | 否 | prl 计划构建 |
| 动态拆分：惰性二分，空闲线程才拆，work-first | 部分实现 | 字节码侧 `handoff.cpp:225-244`：`forksInFlight_ ≤ workers-1`、`openCalls ≤ 2*workers`，join 时 work-first（:316）；节点解释侧无同等机制 | 只有字节码侧近似，按深度而非空闲线程决定 | 否 | handoff.cpp |
| 不为每次激活现建任务图 | 部分实现 | 字节码侧 `executor_.silent_async`（`handoff.cpp:819`）；节点解释侧仍 `tf::Taskflow flow`（`taskflow.cpp:2469、3048、3861、4072`） | 旧路仍现建 | 否 | taskflow.cpp |
| 热路径无共享锁：计划与轻重判断存成图的事实 | 未实现 | `heavyMutex_`（`taskflow.cpp:573、626`）、`plansMutex_`（:680、1593）、`linearCacheMutex_`（:3672）、`interpretersMutex_`/`handlesMutex_`（`handoff.cpp:109、126、295、444`） | 4 把以上互斥量在热路径 | 否 | prl + facts 层 |
| 帧池每线程一份 | 部分实现 | `taskflow_frame_pool.cpp:55-56` `thread_local ThreadCache`；但 `poolMutex`（`taskflow.cpp:1867、1930`）仍在 | 有线程缓存仍有共享锁 | 否 | frame pool |
| GC 安全点只放在任务边界 | 未核 | 约束代码未读到 | 未核 | 否 | — |
| 度量 T_S、T_1、T_P 三指标；每任务成本 | 部分实现 | `benchmarks/parallel/` 有 `prl_bench.py`、24 个用例；`prl_bench.py` 无 T_S/T_1/T_P；`std::prl stats`（`std.cml:327`）只给 offered/taken 计数 | 未按三指标报；无每任务 ns | 否 | benchmarks |
| 与 EACH：按节点种类与汇合方式切块，不按算子名认 `map`；按名认高阶算子的一段随标记算子删除 | 有两套 | 新：`runEachInBlocks`（`taskflow.cpp:2214`）；旧：`isMarked` 11 处（taskflow.cpp:606、743、1160、2190、3029、3395；taskflow.h 4；`exec_plan.cpp:1334`；`fvm/compile.cpp:597`；`nvm/nodevm.cpp:748`）；`fanout_all`（`std.cml:303`）仍"Fan every unordered higher-order call out" | 标记算子路径未删 | 否 | prl + fvm + nvm（三个后端） |
| 现状节：四个基准合计 0 tasks 等读数 | 读数描述，非规定 | `handoff.cpp:790`；`taskflow.cpp:838` | — | 否 | — |
| 施工顺序 1–5 与验收：T_1/T_S ≤ 1.1，绝对加速随核数增长 | 未实现 | 无读数可核；前提"fvm 调用路径回归先修好"未核 | 未做 | 否 | prl |

## 八、concurrency/README.cn.md

| 规定 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|
| 普通代码无数据竞争：冲突访问按书写顺序有先后，提交检查强制 | 未核 | `resources.cpp:1248-1287` 的 `exclusive(graph,a,b)` 是互斥分支判断，与资源修饰词无关；提交检查属效应组 | 未核 | 否 | — |
| 第 1 层：每一次访问原子 | 未核 | 未逐资源读实现 | 未核 | 否 | — |
| 第 2 层：修饰词 `unordered` | 已实现 | `resource_semantics.h:147` | 无 | 否 | — |
| 第 3 层：`fetch_add`、`set_if_null`、`compare_and_set` | 已实现 | `src/stdlib/state.cml:62-80` | 无 | 否 | — |
| 原子操作只收值不收函数，不提供 `update(f)` | 部分实现 | `state.cml:90` 提供 `update(r, f)`，但为 Camel 写的 get、调用、set 三步，注释明说非原子 | 与"不让运行时执行函数"一致，但同名易误读 | 否 | 文档措辞或改名 |
| 第 4 层：`atomic {…}` 块（足迹锁、列表锁、规范顺序一次拿全、不嵌套、故障也释放、图上为区域、`std::gir` 标注） | 未实现 | `lexer.cpp`、`parser.cpp` 无 `atomic`；compile 无 atomic 区域；全仓无用 `atomic {` 的 `.cml` 用例（仅 `docs/language/04_execution_model.md:191-216`） | 关键字、区域、足迹推导、加锁、gir 标注全缺；语言参考文档已提前写入 | 否 | parse、compile/gir、runtime 资源、gir 打印，动调度后端 |
| `atomic` 只在 `each` 一族体里有意义；无效应记录算子是编译错误 | 未实现 | 同上 | 随 atomic 缺 | 否 | 同上 |
| 资源修饰词 `exclusive`；`each` 体里不加 atomic 直接用是编译错误 | 未实现 | `resource_semantics.h:147-151` 无该字段 | 缺修饰词、检查、TCP 连接等资源声明 | 否 | resource_semantics、builder_modules.cpp、stdlib 资源 |
| `race` 取消：只有 `cancellable` 效应才能中途停 | 未实现 | `cancellable` 全仓 0 处 | 缺 | 否 | 效应系统、race |
| 自动求导：`each` 反向按确定二叉树相加余切 | 未核 | 未读 | 未核 | 否 | — |
| 流：按到达顺序合并单独声明；一个流只能消费一次 | 未核 | `stream.cml` 未读 | 未核 | 否 | — |
| 带效应的 `each` 不进"各后端逐字节相同"对照 | 未核 | 未读测试选择规则 | 未核 | 否 | — |
| 运行时：`std::prl` 无锁读图事实，帧池每线程一份 | 未实现 | 见并行表 | 同并行表 | 否 | 同并行表 |
| 冲突判定只有一个，由效应层给出，各处都调它 | 未核 | 未跨文件核实 | 未核 | 否 | effects 组 |
| 实现顺序：先做第 3 层与 `exclusive`，再做 `atomic` | 部分实现 | 第 3 层已做；`exclusive`、`atomic` 未开工 | 与顺序一致，余下两项未开工 | 否 | — |

---

## 仍未决的规定

training/README.cn.md：
- T1 数组是否作树内部节点（建议暂不）。
- T2 重复使用同一键是否提示（以后可选）。
- T3 重计算标注名称与位置（建议 `@recompute`）；代码已用 `remat(f)`，未经裁定成现状。
- T4 分片读取器接口（待阶段 1、2 后定）。
- T5 `read_chunk` 返回 `Bytes`：已接受且已实现，可划掉。
- 技术选择类：`--ops --support`、`--memory` 选项名；展开与 `std::macro` 的位置；`Device<Key>`/`Device<int>` 或留主机；多卡对外形式；一般映射类型（原则第 15 节）。

training/implementation.cn.md：`let p: Model = {...}` 显式转换缺陷修法；`json::decode_as` 迁移。

parallel-scheduling：粒度是否改自有工作窃取队列；标记算子加速"不是长期机制"，EACH 第 5 步与 prl 第 2 步"CC 之后"。

concurrency：第 5 层事务形状；`exclusive` 资源在 `atomic` 之外且不在 `each` 一族里是否提示（倾向不提示）。

---

## 条数统计（粗数）

| 文档 | 已实现 | 部分实现 | 未实现 | 与规定相反 | 有两套 | 未核 | 文档陈旧 |
|---|---|---|---|---|---|---|---|
| training/README | 20 | 7 | 8 | 3 | 0 | 1 | 0 |
| bytes | 5 | 1 | 0 | 1 | 0 | 1 | 1 |
| checkpoints | 6 | 2 | 0 | 1 | 0 | 0 | 0 |
| implementation | 3 | 0 | 0 | 0 | 0 | 3 | 1 |
| tree | 3 | 1 | 0 | 0 | 0 | 1 | 0 |
| type-arguments | 4 | 1 | 0 | 0 | 0 | 1 | 0 |
| parallel-scheduling | 0 | 3 | 3 | 1 | 2 | 1 | 0 |
| concurrency | 2 | 2 | 5 | 0 | 0 | 6 | 0 |
| 合计 | 43 | 17 | 16 | 6 | 2 | 14 | 2 |

另加"求导两套引擎"1 条有两套（不在任何一份文档逐行表里，跨 training §5.2/§7 与 program-transforms），故"有两套"共 3 条。

---

# 审计 B 组：io-concurrency-streams 与 gpu（只读）

树：`C:\Users\f1370\Desktop\code\OpenCML\audit-tree`（HEAD `91b8cfe14`）。本组文档里写的 `lib/tiles`、`lib/std`、`lib/rules` 等路径在树里已不存在（没有 `lib/` 目录），现名是 `src/stdlib/tiles`、`src/stdlib/std`、`src/stdlib/rules.cml` 等；`kernel/`、`compile/` 现为 `src/kernel/`、`src/compile/`。下表的"证据"一律写真实路径（相对树根）。

论文列：CC 稿 `Camel-Archive/CC2027/paper/` 与 ECOOP 稿用 grep 判断。结论先说：论文**没有**陈述流（`stream`、`T..`、`yield`、`tee` 均无命中）、没有陈述网络/超时/竞速/取消、没有陈述设备数据块与异步；只有 CC `sections/04-implementation.tex:64`、`05-evaluation.tex:46,50` 陈述"`tiles::compile` 处理 `#gpu` 区域、原图仍是定义、去掉该遍或没有设备程序不变"，这一条与代码相符。所以本组没有"论文陈述了、实现不符"的条目。

---

## 本组最要紧的差距

按严重度（与规定相反 / 有两套 / 未实现且论文陈述了 / 未实现的核心承诺）：

1. **设备上的数组就是 Camel 的数组值——未实现，且 Tiles 私有驻留存储是唯一路径**（gpu/README §3、§6.2；plan G2-1）。`mm::Block::device_` 恒为 0：`src/kernel/include/camel/core/mm/block.h:140`，唯一的写入口是 `Block::adoptExternal(..., device)` 的参数（`src/kernel/core/mm/block.cpp:149-152`），`src/stdlib/tiles` 里对它的调用为 0 处；设备值全部走私有的 `DeviceStorage/HostStorage/retainHostValue/executeResident`（grep 19 处，5 个文件：`tiles/device.h`、`cuda.cpp`、`module.cpp`、`region_test_pass.cpp`、`resident_storage.cpp`）。设计要"取代"，现状是"新字段只是空壳、旧存储独占"。论文不陈述。规模大：动 `kernel` 的块与 Tiles 设备层，设计自己写了要先与数组值所有者对齐接口。
2. **异步提交未实现**（README §4；plan G2-3）：`src/stdlib/tiles/src/cuda.cpp:650-651` 与 `:685-688`，提交后立即 `completion->wait()`；`SubmittedProgram` 的完成令牌从不出后端（`cuda.cpp:665-681`）。每次下放仍是一次同步往返——外部性能报告的头号症状。
3. **磁盘编译缓存、形状签名缓存、整段（作用域闭包）编译、自适应显存池全部未实现**（README §4；plan G3-1/2/3、M2/M7/M8）：`src/stdlib/tiles/src/codegen_cache.cpp:162` 自注"Process-local key schema; not a persistent semantic fingerprint"；`src/stdlib/tiles/src/cuda_backend.h` 的 `MemoryPolicy` 固定 `device{64 MiB, 32}`（`include/tiles/internal/cuda_backend.h:116`）；没有 `cache_store.cpp`；`compiled_scope.cpp:20-40` 仍以单个函数图为锚（`Anchor{function->program(), function->graph()}`），键里没有放置、没有闭包。`tiles.compiled_region` 只是改了名。
4. **流的"驻留执行 / 两种调度结果逐字相同 / 融合成一个循环"未实现**（io README §3.3、§3.4；plan 片 H）：流是"步进函数加状态"的普通函数值（`src/stdlib/stream.cml:2-20`），只有一种执行方式；没有任何驻留执行器，也没有流上的融合规则。论文不陈述。
5. **`map` 融合规则未实现，规则引擎的"带 `with` 参数的算子不能作模式项"这道门还关着**（plan 片 I、io README §3.3）：`src/kernel/runtime/rules.cpp:140-144`，`!arguments.with.empty() || !ctrlInputsOf.empty() || !syncPredsOf.empty()` 仍 `fail("has an operator with a context argument or an order dependency")`；`src/stdlib/rules.cml:388` 融合律只有 `[array_sigmoid_chain]`；全树没有 `map(map(` 或 `map<..>(map<..>` 的规则。
6. **网络、超时、竞速与取消整块未实现**（io README §2.3–2.5、§6 第 3、4 条）：`src/stdlib` 无 `net`、`http` 模块（目录列表）；全树 grep `first_of`、`cancellable` 无命中（仅 `find_first_of` 之类字符串函数）；`timeout` 只出现在测试辅助 `src/stdlib/test_support.cml:19-28`。D9 智能体示例（`docs/design/showcase`）也因此无法写——`showcase/` 下没有 d9。
7. **`#gpu`/`#cpu` 的标签落点还带着要撤的"模块位置"**（plan G1-1）：`src/kernel/core/tags.cpp:251,263` 两个标签 `on = Func | Nodes | Module`，`src/kernel/include/camel/core/tags.h:76` 仍有 `Module` 位，`tags.cpp:460,483` 仍能按名解析 `module`。设计要求"函数、块、命名空间块"，命名空间块上的标签传播没有任何用例（`#gpu`/`#cpu` 紧跟 `namespace` 的多行 grep 全树 0 命中）。
8. **GPU 支持面远未达到"训练步全在设备上"**（README §5.1、plan §6.5）：`src/stdlib/tiles/src/graph_regions.cpp:82-130` 的 `operations()` 只有约 30 个张量算子（逐元素、`matmul`、轴归约、`sum_to`、`transpose/permute/reshape/broadcast_like`、`zeros_like/ones_like`）；无 gather/scatter、softmax/layer_norm/gelu、随机数、手写 Tensor Core（`wmma`/`mma.sync` grep 0）；`internal/reports/gpu-refusal-census.md` 给出 transformer 13 条、C2 13 条、合 22 条缺口算子。bf16 只有 cuBLAS 路径（`codegen.cpp:28` `cublas_bf16`，`mixed_gemm.cpp`）。
9. **流的来源库缺失**（io README §3.1、§3.2；plan 片 D）：`src/stdlib/fs.cml` 只有 `read_text/read_bytes/read_chunk`，无 `read_lines`；无网络、消息队列、模型流式输出、定时器来源；无 `window`、按键分组聚合、`merge`（`src/stdlib/stream.cml:20` 注释明说"不在这里"）。README 自己的示例 `fs::read_lines("big.log")`、`llm::stream(prompt)` 今天写不出来。
10. **`:macro/cmp` 旧算子残留（有两套的小残留）**（plan 片 A2）：组合与区间已经由编译器直接建图（`src/compile/src/gct/builder_expr.cpp:1445-1456`，`a..b` 区间、`a <> b` 组合，设计原则 4.2 第 338 行），`:macro/cmp` 的算子表项与空实现仍注册，编译器已无使用者——`src/kernel/include/camel/core/operator_table.h:136,230`、`src/stdlib/std/builtin/executors/builtin.cpp:426,571-576`、`builtin_semantics.cpp:744`、`modules/globals.cpp:2318`，共 5 个文件。

文档自身的缺陷（不是实现差距，但必须改）：
- `docs/design/io-concurrency-streams/plan.cn.md` 的 §0、§1、§2、§3 里几乎所有"今天……"读数已过期：`yield` 已是关键字（`parse/include/camel/parse/syntax/token_kinds.def:51`）、`T..` 类型已实现（`kernel/include/camel/core/type/composite/stream.h`，`parse/src/syntax/parser_type.cpp:60`）、`?..` 已删（`QuestionDotDot`/`?..` 记号 grep 0）、`FeatureNotSupported("generators")` 已删（grep 0）、`for x in s` 已通、`tee` 已有。并且 plan 把组合写成 `f..g`，设计原则 4.2（`docs/design-principles.cn.md:338`，负责人 2026-11-23）已改成 `f <> g`、`a..b` 只是区间；**以原则为准，plan 里 `f..g` 的全部条目应改写**。
- `docs/design/io-concurrency-streams/README.cn.md` 的 §3.5 排在 §7 之后（第 152 行）；plan §1.10 说的"第 6 节第 5 条仍写 `Stream<T>` 是标准库类型"已经改成删除线（README 第 139 行），但 plan 没跟着改。
- `docs/design/gpu/README.cn.md` §7 第 2 条"仍未做：`#cpu` 标签、驻留推导、Tiles 读图内区域"已不成立：`#cpu` 已有（`src/kernel/core/tags.cpp:261-266`），驻留推导已有（`tiles/src/residency.cpp`，`graph_regions.cpp:495-514,613`），循环/分支按图内区域读（`test/cases/gpu/nofallback/branch.cml`、`loop.cml`）。
- GPU 文档（plan.cn.md、plan-modules.cn.md、README）共约 170 处 `lib/…` 旧路径（plan.cn.md 86 处、io plan 53 处、plan-modules 28 处）。
- `gpu/plan.cn.md` §2.4、README §6.1 写"`RuntimeDiag::GpuScopeUnsupported = 0x000071` 编译期诊断"；代码里它**不是诊断码**，是 `tiles::compile` 返回的错误值（`src/stdlib/tiles/src/region_outline.cpp:518,701`；`src/kernel/include/camel/core/error/diagnostics/messages/runtime.h:82-92` 的注释明说"It is not a diagnostic"；`0x71` 在枚举里不存在，只有 `registry.tsv:549` 的注释）。`DeviceUnavailable = 0x70`、`GpuScopeNoDeviceProgram = 0x1A7`、`GpuScopeMacroNotExpanded = 0x1A9` 仍是诊断码（同头文件 80、94、111 行）。
- `docs/design/gpu/placement.cn.md` 说"`placementOf` 不跨调用传播"，而 plan.cn.md §2.3 说"被调函数跟随调用点"，两份自相矛盾；代码里 `placement.cpp:130` 有 `calleeGraphOf`（把持函数常量的 `Call` 也算 callee）。
- `src/kernel/include/camel/core/resource_semantics.h:72` 的注释还写着 `#resource type Stream<T>`（设计里已删除的旧写法，全树仅此一处）。

---

# 一、docs/design/io-concurrency-streams/README.cn.md

| 规定 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|
| §1 核心主张：Camel 不需要 `async`/`await` | 已实现 | `src/parse/include/camel/parse/syntax/token_kinds.def` 关键字表无 `async`/`await`（`KwYield` 在第 51 行，其余见 27-59 行） | 无 | 否 | — |
| §2.1 资源声明可以标明"无序"：`export resource net unordered` | 已实现（语法与图层）；没有 `net` 资源本身 | `src/parse/include/camel/parse/ast/resource_modifiers.h:22-28`（修饰词表含 `unordered`）；`parse/src/syntax/parser.cpp:1256`；`src/stdlib/test_support.cml:17` `export resource rendezvous_point unordered`；`compile/src/gir/builder_resources.cpp:1406` | 无 `net`；README 写"副作用之间不保持书写顺序"，代码口径是设计原则 3.3 的"两次写可交换"，两者是否等价未核 | 未核（CC `03-design.tex` 提到 `unordered` 一词，未逐句核） | — |
| §2.1 `sync` 块内它自己直接写着的语句仍按书写顺序，包括无序资源上的副作用 | 未核 | — | — | 否 | — |
| §2.2 长耗时副作用交给 I/O 层异步执行（IOCP/io_uring/epoll），等待期间执行器运行图上其他就绪节点 | 部分实现 | 全树 `IOCP\|io_uring\|epoll` 命中均为无关文件（`kernel/utils/token.h`、`stdlib/ckpt`、`std/cpp` 等）；并行调度靠线程等待：`src/stdlib/std/prl/taskflow.h:321-325`（`blockingLeaves`，阻塞算子离开 GC 区等待）；`src/stdlib/fs.cml` 的读是同步算子 | 有"别的节点在别的线程上继续"，无 I/O 层、等待时占线程；`std::cpp` 的"同一个 I/O 层库版本"同样没有 | 否 | 大：新 I/O 层，动 `std::prl` 与 `std::cpp` 后端；`std::nvm` 本就允许阻塞 |
| §2.3 超时是调用的参数，超时返回错误值 `T!`：`http::get(url, timeout: 5.0)` | 未实现 | `src/stdlib` 无 `http`；`timeout` 仅见 `test_support.cml:19-28`（测试辅助） | 整个 http 与超时语义缺 | 否 | 中–大：新模块 |
| §2.4 `first_of` 竞速，先成功者的结果，其余被取消 | 未实现 | 全树 grep `first_of`（词界）无命中 | 缺算子与不确定性声明 | 否 | 中：库 + 调度器取消 |
| §2.4 只有声明为 `cancellable` 的资源/算子才能被取消；不可取消的输了也执行完 | 未实现 | 全树 grep `cancellable` 无命中；资源修饰词表无此词（`resource_modifiers.h:22-28`） | 缺修饰词与运行期取消 | 否 | 中：parse/kernel 修饰词表 + 调度器 |
| §2.5 `net`（TCP/UDP）、`http`、TLS 与证书校验 | 未实现 | `ls src/stdlib`：无 `net`、`http` | 整块缺 | 否 | 大：两个新模块 |
| §2.5 二进制正文是 `Bytes`，文本是 UTF-8 `string`，`Json` 便捷读写 | 已实现（类型与 json） | `src/stdlib/bytes/module.cpp`、`src/stdlib/json/`；`fs.cml:26-34` 的 `read_text`/`read_bytes` | 正文类型无落点（无 http） | 否 | — |
| §2.6 官方示例 D9（智能体） | 未实现 | `showcase/` 仅有 c1、c2、c3、c6、d4、d5、i2、s1 | 示例缺 | 否 | 示例；依赖网络与竞速 |
| §3.1 流 `T..` 是值：按需产生、可能无限，来源与去处才是效应 | 已实现 | `src/kernel/include/camel/core/type/composite/stream.h:13-43`（`StreamType`，`TypeCode::Stream`）；`src/stdlib/stream.cml:2-20` | 无 | 否 | — |
| §3.1 `Stream<T>` 的写法不保留 | 已实现（仅一处注释残留） | `Stream<` grep：只有 `src/kernel/include/camel/core/resource_semantics.h:72` 的注释 | 一句过时注释 | 否 | 1 文件 |
| §3.1 来源：文件按行或按块、网络连接、消息队列、模型流式输出、定时器；也可由数组转换 | 部分实现 | 有 `from_array`、`unfold`、`iterate`、`empty`（`stream.cml:31,42,50,59`）；`fs.cml` 无 `read_lines`，只有 `read_chunk`（`fs.cml:41`）；无网络/队列/模型/定时器来源 | 只有数组与生成器来源，I/O 来源缺 | 否 | 中：`fs` 加按行/按块流；其余等网络模块 |
| §3.2 `for x in s` 遍历流，流结束循环结束，无限流靠 `while` 停 | 已实现 | `test/cases/compile/stream/for_loop.cml`（`for x in s`、`for ... while`）；`src/kernel/core/error/diagnostics/messages/semantic.cpp:604` 诊断文本已含"a stream" | 无（实现路径是在图上展开成 `while`，不是 `__iter__` 重载） | 否 | — |
| §3.2 `map`、`filter` 作用于流时是惰性的，没被拉取的流不执行 | 已实现 | `src/stdlib/stream.cml:83,103`；用例 `test/cases/compile/stream/pull_order.cml`、`map_three_owners.cml` | 无 | 否 | — |
| §3.2 标准库提供窗口（数量、时间）、按键分组与聚合、合并多个流、批处理 | 部分实现 | 批处理有，名为 `chunks`（`stream.cml:156`）；`zip`、`take`、`scan` 有（`165,113,126`）；无 `window`、分组聚合、`merge`、`fold`（`stream.cml` 导出函数表只有 unfold/empty/from_array/iterate/map/filter/take/scan/chunks/zip/collect/tee） | 窗口、分组聚合、合并缺；`fold` 靠 `loop … for` 写 | 否 | 中：库；`merge` 与时间窗口要先定不确定性声明 |
| §3.2 背压是拉取模型自带的 | 已实现 | `stream.cml:2-11`（一次调用一次拉取） | 无 | 否 | — |
| §3.3 流水线在图上是一串惰性算子，编译时融合成一个循环；独立阶段按声明的独立性并行 | 未实现 | `src/stdlib/rules.cml:388` 融合律仅 `[array_sigmoid_chain]`；`rules.cpp:140-144` 拒带 `with` 参数的算子 | 流上无融合、无阶段并行 | 否 | 中–大：规则引擎两道门（见 plan 片 I） |
| §3.3 每个流上顺序保持；跨流合并按到达顺序，由合并算子声明不确定性 | 部分实现 | 顺序保持由步进函数结构保证；`merge` 不存在 | 合并算子缺 | 否 | 随 `merge` |
| §3.4 生成器即定义一个流：用"每轮交出一个值"的循环 | 已实现 | `token_kinds.def:51`（`KwYield`）；`src/compile/src/gir/builder_generator.cpp`；`test/cases/compile/stream/generators*.cml`（20 余例）、`yield_*.cml` | 无 | 否 | — |
| §3.4 驻留执行：图驻留、元素像流水线流过，每节点输入就绪时处理下一个元素 | 未实现 | 无任何流驻留执行器：`stream.cml` 是单一的步进函数表示；`tiles/src/region_pass.cpp:51` 的驻留只是"读图、不插节点"的报告（且属 GPU 的驻留，不是流的） | 整块缺 | 否 | 大：新执行器（plan 把它排在 GPU/JAX 之后） |
| §3.4 语义只有一个，执行方式是执行器的选择；同一程序按批按流跑结果相同 | 未实现 | 同上，只有一种执行方式，无可对照的第二种 | 无从验证 | 否 | 随驻留执行 |
| §3.5 生成器本身驻留；不依赖上一个元素的部分可预取（纯、不出故障、有界缓冲；来源读取不预取） | 未实现 | 全树 grep `prefetch` 与 `stream/generator/yield` 同现 0 处 | 预取缺 | 否 | 中：生成器降级 + 纯度/故障分析 |
| §4 表格兼容 Arrow C 数据接口，零拷贝交换；CSV/Parquet/IPC 由库提供 | 未实现 | grep `ArrowArray\|arrow_c\|Arrow C` 无命中；仅有 DLPack（`src/stdlib/tensor/dlpack.h`） | 缺 | 否 | 大：新库 |
| §5 长期：多机分布式运行时（只定约束） | 未实现（长期，只是约束） | 无 | 属长期方向 | 否 | 不在近期 |
| §7 按对象的资源：句柄类型 `#resource`，每个值是一个资源，操作写 `uses 形参名` | 已实现 | `src/kernel/core/tags.cpp:202-217`（`#resource` 标签）；`src/stdlib/state.cml:15`（引用是句柄类型） | 无 | 03-design.tex:37（"each `#resource` value denotes a resource"） | — |
| §7 求导：流没有切向量，按 9.9 拒绝 | 已实现 | `src/kernel/core/tangent_space.cpp:98-121`，流类型不落任何分支，返回空切空间 | 无专门的流负例用例（未核） | 否 | — |
| §7 只有 `first_of` 这类取决于完成先后的算子引入不确定性，写在其声明中 | 未实现 | `first_of` 不存在 | 随 §2.4 | 否 | — |
| §7 `std::nvm` 逐个阻塞执行、`std::prl` 与以后的执行器实现重叠、`std::cpp` 用同一 I/O 层库版本 | 部分实现 | 见 §2.2 行 | 同上 | 否 | — |
| 文档形态：§3.5 应在 §3 内 | 与规定相反（排版） | `README.cn.md` 第 152 行 `### 3.5` 在 `## 7` 之后 | 小节错位 | 否 | 文档 |

---

# 二、docs/design/io-concurrency-streams/plan.cn.md

说明：plan 的"今天"读数（§0、§1、§2 的 G1–G16 "今天是什么"列）整体已过期，见开头"文档自身的缺陷"。下表以 plan 的**切片与验收**为规定，按树核对。

| 规定 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|
| 片 A1：删除保留记号 `?..`、其分支与诊断、用例、计划条目 | 已实现 | 全树 `QuestionDotDot` / `?..` 词法与解析 grep 0（`stream.h:18`、`parse/ast/type.h:81`、`parser_type.cpp:60` 的命中是类型后缀 `T?..` 的注释，与旧记号无关） | 无 | 否 | — |
| 片 A2：`f..g` 组合：先 `f` 后 `g`，两边是函数 | 与规定相反（plan 被设计原则 4.2 取代，代码按原则） | `src/compile/src/gct/builder_expr.cpp:1445-1456`：`a..b` 区间、`a <> b` 组合；`docs/design-principles.cn.md:338`（"取代 `f..g` 与 `?..`"）；用例 `test/cases/compile/stream/composition.cml`、`comp_dotdot_spelling.cml`、`comp_chain.cml` | plan 全篇的 `f..g` 要改成 `f <> g` | 否 | 文档 |
| 片 A2：落图不再是 `:macro/cmp`（其实现是空）；删去这个无用户的算子 | 有两套（旧算子残留） | 编译器已不用它（`builder_expr.cpp:1454` 注释"The operator and its executor stay registered; the compiler has no user for them"），残留 5 个文件：`kernel/include/camel/core/operator_table.h:136,230`、`std/builtin/executors/builtin.cpp:426,571-576`、`builtin_semantics.cpp:744`、`std/builtin/modules/globals.cpp:2318` | 旧算子与其特性登记没删 | 否 | 5 文件，不动冻结块格式（需核算子编号 19 是否在冻结格式里，未核） |
| 片 A3：`a..b` 是左闭右开区间，不物化数组 | 已实现 | `test/cases/compile/stream/interval.cml`、`interval_loop_not_materialised.cml`、`range_*.cml`；`design-principles.cn.md:338` | 无 | 否 | — |
| 片 B1：类型位置后缀 `T..`，与 `T[...]` 共存 | 已实现 | `parse/src/syntax/parser_type.cpp:60`、`parse/src/ast/builder_type.cpp:176`、`compile/src/gct/builder.h:446`（`visitStreamType`） | 无 | 否 | — |
| 片 B2：`as T..` 后紧跟值按流后缀读，区间加括号 | 未核 | 用例 `test/cases/compile/stream/type_as.cml` 存在；未读其内容与解析器分支 | 未核两种读法 | 否 | — |
| 片 B3：`T?..` 拆成 `?` 与 `...`；`Stream<T>` 不保留 | 已实现 | `parser_type.cpp:60`（`T?..` 是 `(T?)..`）；`Stream<` 无语法解析（仅一处注释） | 无 | 否 | — |
| 片 C：`map/filter/scan/fold/batch/zip` 对流是纯、惰性、逐元素 | 部分实现 | `stream.cml` 有 `map/filter/scan/zip/take/chunks/collect`；无 `fold`、无叫 `batch` 的（批处理名为 `chunks`）；数组版"元素间无顺序"与流版"元素先后"是两条声明，已分开（流是步进函数，不走 `elementCalls`） | `fold` 缺；`batch` 名字与 plan 不同 | 否 | 小：库 |
| 片 C 验收：没有消费者时 `map`/`filter` 链不执行 | 已实现 | `test/cases/compile/stream/pull_order.cml`（未逐行核打印检查） | — | 否 | — |
| 片 D：来源 `fs::read_lines`、网络、模型流式、定时器；去处 | 未实现 | `fs.cml` 只有 `read_text/read_bytes/read_chunk`；其余无 | 来源与去处库缺 | 否 | 中：`fs` 小，其余等网络模块 |
| 片 D 验收：`read_lines` 不存在的路径在不拉取时不报错 | 未实现 | `read_lines` 不存在 | 随上 | 否 | — |
| 片 E：`yield` 关键字、头部必须写流类型、区域里的循环与分支都可 `yield`、编译成状态机 | 已实现 | `token_kinds.def:51`；`compile/src/gir/builder_generator.cpp:38,105`；用例 `generators_loop.cml`、`generators_match.cml`、`generators_sync_order.cml`、`generators_error_element.cml`、`yield_head_no_stream.cml` 等 | 无 | 否 | — |
| 片 E：`unfold(初始状态, 步进函数)` 作库函数 | 已实现 | `stream.cml:31` | 无 | 否 | — |
| 片 E：落地时删掉 `FeatureNotSupported("generators")` 与 `stream.yield_lowering_refused`，`yield_lowering.cml` 转正例 | 已实现 | grep `generators\|yield_lowering` 在诊断/源码里仅见 `builder_generator.cpp` 注释与 `diagnostics/examples.tsv:161` 的 `LoopBodyNeedsNextState` | 无 | 否 | — |
| 片 E：预取条件（纯、不出故障、有界缓冲，来源不预取） | 未实现 | 见 README §3.5 行 | 同上 | 否 | 中 |
| 片 F：`for x in s` 遍历流，每轮先判条件再取元素，`for … while c` 不读多余元素 | 已实现 | `test/cases/compile/stream/for_loop.cml`（含 `while acc < 3`）、`for_consumes.cml`、`interval_loop.cml`；诊断文本含流（`semantic.cpp:604`） | 无 | 否 | — |
| 片 G9：流值每条执行路径至多一个消费者，图上检查；第二次使用报错并给出两处使用与 `tee` 写法 | 已实现 | `src/compile/src/gir/builder_linearity.cpp:631`（`StreamConsumedTwice`）；`semantic.cpp:1641-1645` 文案点明 `s->tee<n>`；用例 `consumed_twice.cml`、`arms_consume_once.cml`、`consumed_in_loop.cml`、`tee_result_consumed_twice.cml` | 无 | 否 | — |
| 片 G10：`tee(s, n): (T.., T..)`，缓冲语义上不限、`n` 是提示不报错；剖析报告缓冲峰值 | 已实现 | `stream.cml:203`（`tee`，`tee_hint_cap = 64`）；`src/kernel/profile/profile.cpp:1333`（`STREAM_TEE` 一行 JSON）；用例 `tee_report.cml`、`tee_of_tee.cml`、`tee_hint_not_positive.cml` | 无 | 否 | — |
| 片 H G11：涉及流的图可以驻留执行；逐元素与驻留两种调度结果逐字相同 | 未实现 | 见 README §3.4 行；全树无流的驻留 pass | 整块缺；plan 自己也等 GPU/JAX 对齐 | 否 | 大 |
| 片 H G12：无限流上 `take(s, n)` 只计算 n 个元素，并有可观测计数 | 部分实现 | `stream.cml:113`（"The element after the n-th is never pulled"）；`1->iterate<…>->take<3>` 示例；`test/cases/compile/stream/pull_order.cml` | 是否有"每次调用自增"的可观测计数用例未核 | 否 | 小 |
| 片 I：`map(map(s,f),g)` 被规则融合成 `map(s, f <> g)`；规则形参可写函数类型；右式可写参数组合出的函数值；规则体写 `map<f>(…)` | 未实现 | `rules.cpp:140-144` 仍拒带 `with` 的算子；`rules.cml:388` `fusion_laws = [array_sigmoid_chain]`；全树无 `map(map(` 规则；规则形参函数类型：未核 | 三道门都没开（第二、三道未核） | 否（CC 稿未陈述该规则） | 中：`src/kernel/runtime/rules.cpp`、规则语言、`src/stdlib/rules.cml` |
| §4.1 片 I 第 1 道门在图的边重构后重测；线性检查写在新边模型上 | 未核（属别组） | — | — | 否 | — |
| §4.3 流 `scan` 与 JAX 对齐的 `scan` 是同一个算子，接口要约定 | 未核 | 流 `scan` 在 `stream.cml:126`；数组/`LOOP` 版 `scan` 未查 | 可能有两个 `scan` | 否 | — |
| 收尾验收 1：数据加载器用 `yield` 写、训练循环 `for batch in loader` | 未核 | `showcase/` 无专门用例；`s1-stream-fib` 的内容未读 | 未核 | 否 | 示例 |
| 收尾验收 2/3：融合 `map`；两种调度同结果 | 未实现 | 同上 | 同上 | 否 | — |
| 收尾验收 4：无限流 `take(s, n)` 只算 n 个 | 部分实现 | 同片 H G12 | 同上 | 否 | — |

---

# 三、docs/design/gpu/README.cn.md

| 规定 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|
| §2 `#gpu`/`#cpu` 写在函数、块或命名空间块上，范围内的计算（含被调函数、梯度、优化器）面向加速器编译 | 部分实现 | `src/kernel/core/tags.cpp:249-266`（`on = Func \| Nodes \| Module`）；函数与块有用例（`test/cases/compile/tags/placement.cml`、`test/cases/gpu/nofallback/*`）；命名空间块上的传播无用例（多行 grep 0 命中）；梯度继承见 plan 行 | 落点里还有应撤的 `Module` 位；命名空间块未验证 | CC `04-implementation.tex:64`（只说 `#gpu` 区域） | 小：标签、解析器、格式化器、AST/GCT/GIR 里读 `module` 前标签的部分 |
| §2 卡的选择在运行时（`--devices`），需要时可写具体设备 | 已实现（`--devices`）；"源码写具体设备"设计后来改为不写（plan §2.1 Q6） | `src/stdlib/std/exec/devices.cpp:118,124`（`registerDeviceValidator`、`validateSelectedDevices`）；`std/exec/include/camel/execute/devices.h:80,85` | 无 | 否 | — |
| §2 数据的驻留、搬运、同步由编译器从图推出：生产者与使用者都在 GPU 的值留显存；主机观察时下载；循环状态两端都在 GPU 时整个循环期间常驻 | 部分实现 | `src/stdlib/tiles/src/residency.cpp`（`planResidency`/`residencyReport`）；`graph_regions.cpp:495-514,613` 用它驱动段的传输；`#cpu` 块报告有（`test/cases/modules/tiles/resident_cpu_block.cml`，期望 `downloads:2 … uploads:1`）；plan §3.2 自述"调用边界 callee 仍各上传一次、`LoopCond` 读设备张量每轮一次未落" | 调用边界与循环条件两处仍不是设计里的口径；`region_pass.cpp:51` 的 `TILES_RESIDENCY` 报告仍是"读图不插节点" | CC 未陈述驻留（grep `residen` 0） | 中：`tiles/src/region_outline.cpp`、`graph_regions.cpp` |
| §2 剖析报告列出每个边界传输与同步点 | 已实现（主体） | `src/kernel/profile/profile.cpp:86,214,1420`（`device_work`：`kernels`、`to_device_bytes`、`syncs`…） | "对主机上逐元素循环给出提示"未核 | 否 | — |
| §3 设备上的张量就是数据块在设备上的数组值，不再是 Tiles 私有的驻留存储 | 未实现（见最要紧第 1 条） | `kernel/include/camel/core/mm/block.h:96,140`（`device_` 恒 0）；`kernel/core/mm/block.cpp:149-152`；`tiles` 内对 `adoptExternal` 的调用 0 处；私有存储 `DeviceStorage/HostStorage/retainHostValue/executeResident` 19 处、5 个文件 | 设计要取代，现状是私有存储独占 | 否 | 大：`kernel` 块 + Tiles 设备层，先与数组值所有者对齐 |
| §3 引用计数、原地写（计数为 1）、DLPack（设备字段）对设备块同样成立 | 未实现 | 依赖上一行；DLPack 只导入主机块（`kernel/core/array/dlpack.cpp:317` 调 `adoptExternal(data, bytes, release)` 不带设备） | 随上 | 否 | 随上 |
| §3 主机读设备块时下载并在剖析中记一次同步 | 部分实现 | 靠显式 `tiles:download` 节点与 `syncs` 计数，不是"读设备块时隐式下载" | 口径不同：同步是插节点的显式写入 | 否 | — |
| §4 整段编译：`#gpu` 范围的图整体交给 Tiles 编译，一次编译、按形状签名缓存 | 部分实现 | `tiles/src/compiled_scope.cpp:20-40`（目标事实 `tiles.compiled_scope`，目标哈希 `0x74696c6573000004`，锚为单个函数图）；`codegen_cache.cpp` 以结构键缓存；无放置进键、无传递闭包 | 单元不是（作用域图, 放置）的闭包；符号维"编一次"与 `?` 的签名队列未做 | 否 | 中：`compiled_scope.cpp`、`codegen_cache.cpp`、`compiler.cpp` |
| §4 异步：提交 GPU 工作后立即返回，结果是"设备上的值"，只有主机观察时才同步 | 未实现 | `tiles/src/cuda.cpp:650-651`、`:685-688`（提交后 `wait()`）；`submitProgram`（665-681）返回的完成令牌不出后端 | 每次下放同步 | 否 | 大：依赖设备块即数组值 |
| §4 编译缓存跨运行：按内容哈希存磁盘 | 未实现 | 无 `cache_store.cpp`；`tiles/src/codegen_cache.cpp:162` 自注进程内 | 整块缺（外部报告启动 73 s 的原因） | 否 | 中：`tiles/src` 新文件 + 指纹 |
| §4 显存池按工作集自适应，不是固定 64 MiB | 未实现 | `tiles/include/tiles/internal/cuda_backend.h:114-118`（`PoolPolicy device{64u*1024u*1024u, 32}`）；已有 size-class 池（`tiles/src/cuda_pool.cpp`） | 上界仍固定 | 否 | 小–中 |
| §5.1 支持面：bf16/f16 与 Tensor Core 矩阵乘、批量矩阵乘、`take`/散射加、注意力形状操作、softmax/layernorm/rmsnorm、键式随机数、`where`、比较选择、整数下标；循环与分支在设备上 | 部分实现 | `graph_regions.cpp:82-130` `operations()`；批量 matmul 有（`matmul_kernel.cpp:86-91`）；bf16 走 cuBLAS（`codegen.cpp:28`、`mixed_gemm.cpp`）；形状算子有（`transpose/permute/reshape/broadcast_like`）；`scatter`/`one_hot`/`dropout`/随机 grep 0；`wmma` 0；`internal/reports/gpu-refusal-census.md`：22 条缺口算子；分支与循环体在设备上成段（`test/cases/gpu/nofallback/branch.cml`、`loop.cml`），条件仍在主机 | 支持面是设计自己排的 G4，尚远 | 否 | 大：`tiles/src` 的算子与内核 |
| §5.2 使用已授予的许可：`reassociate`、`contract` 默认授予，并行树归约与 FMA；`#strict` 退回精确算法 | 已实现（`#strict` 退回未核） | `tiles/src/cuda.cpp:112`、`schedule.cpp:477,592` | — | 否 | — |
| §5.3 融合：逐元素链、规范化与广播乘、QKV/reshape/permute、矩阵乘前后处理；能写成规则的写成规则 | 部分实现 | 逐元素与索引映射融合 README §1 自述已做；规则侧 `src/stdlib/rules.cml:388` 只有 `array_sigmoid_chain` | 规则化融合与 QKV 多根融合缺（`rules.cml:325-326` 注释自述"属性/区域形式没有"） | 否 | 中 |
| §5.4 优化器多张量融合：整棵参数树一次 Adam/EMA 更新编译为少量 kernel | 未实现 | `tiles/src` 无对应；`region_test_pass.cpp:356` 仅是测试遍里列 `nn:adam` | 缺 | 否 | 中 |
| §5.5 CPU 路径：逐元素融合、计数为 1 原地写、默认多线程 | 未核 | — | — | 否 | — |
| §5.6 `std::profile` 报告每个算子的设备与时间、kernel 数、传输次数与字节、同步点、编译时间按阶段 | 已实现（主体） | `kernel/profile/profile.cpp:1420` | 按阶段的编译时间与"逐元素循环提示"未核 | 否 | — |
| §5.7 多卡：`#shard` + `--devices`，梯度归约（NCCL） | 未实现 | 全树 grep `#shard\|NCCL\|nccl` 0 | 设计排在单卡达标之后（G7） | 否 | 大 |
| §6.1 `#gpu` 范围里遇到不支持的算子：编译期报错并指出算子与范围（`RuntimeDiag::GpuScopeUnsupported`），不警告、不回退 | 已实现（形态与设计字面不同） | `tiles/src/region_outline.cpp:518,701`（以错误值 `GpuScopeUnsupported` 报出，因为遍的类型是 `(f: F) => F!`）；`runtime.h:82-92` 注释"It is not a diagnostic"；`GpuScopeNoDeviceProgram = 0x1A7`（同头文件 94 行）；用例 `test/cases/gpu/nofallback/refused_operator.cml`、`two_refusals.cml`（一条列全部） | 设计写"0x71 诊断"，现为错误值；文档要改 | 否 | 文档 |
| §6.2 设备上的数组就是普通数组值，取代 Tiles 私有驻留存储 | 未实现 | 同 §3 行 | 同上 | 否 | 同上 |
| §6.3 `@gpu` 与 `run`、`run_device` 删除；保留 `run_preferred_resident` 为内部入口 | 已实现 | `grep -rn "@gpu\|run_device\|tiles:run\b" src test/cases docs/language docs/reference` 0 命中；`src/stdlib/tiles.cml:26` 仍列 `run_preferred_resident` | 无 | 否 | — |
| §7 G0 剖析工具与基准 | 已实现（剖析）；基准读数未核 | `profile.cpp:1420`；`test/plans/gpu/{profile,reading,tiles_rows}.plan.toml` | — | 否 | — |
| §7 G1 的"仍未做：`#cpu` 标签、驻留推导、Tiles 读图内区域" | 与规定相反（文档陈旧） | `tags.cpp:261-266`、`tiles/src/residency.cpp`、`graph_regions.cpp:495-514`；分支/循环按区域成段（`test/cases/gpu/nofallback/branch.cml`、`loop.cml`） | README 状态行失实 | 否 | 文档 |
| §7 G2–G7（设备块、整段编译与缓存、支持面、许可与融合、CPU 路径、多卡） | 见本表各行 | — | — | 否 | — |

---

# 四、docs/design/gpu/placement.cn.md

| 规定 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|
| `placementOf(graph, node)` 四步解析：节点属性 → 区域链最近带该事实的区域 → 函数体 → 主机 | 已实现 | `src/stdlib/tiles/src/placement.cpp:179,222`（`placementOf`、`bodyPlacementOf`）；用例 `placement.query`（`test/plans/feat/modules/tiles.plan.toml:753` 起） | 无 | 否 | — |
| `#cpu` 与未知值都回答 `Host`，`#cpu` 的事实仍出现在报告里 | 已实现 | `test/plans/feat/modules/tiles.plan.toml:725-733`（`gpu_scope.cpu_escape`）；`placement.cpp:66,110,159` | 无 | 否 | — |
| `GpuRequired` 与 `Gpu` 的区分（函数体写 `#gpu` 与区域写 `#gpu`） | 已实现 | `placement.cpp:66,232` | 无 | 否 | — |
| `tiles::compile` 改写前打印 `TILES_PLACEMENT`，每图一行 JSON；没有放置事实不打印 | 已实现 | `tiles/src/region_pass.cpp` 打印；`placement.query`、`gpu_scope.placement_facts` | 无 | 否 | — |
| `placementOf` 不跨调用传播，调用点设备性属后续编译单元规则 | 与规定相反（与 plan.cn.md §2.3 互相矛盾） | `placement.cpp:130`（`calleeGraphOf` 把持函数常量的 `Call` 也算 callee）；plan §2.3 写"无标签被调函数跟随调用点" | 两份设计相互矛盾，且"两份单元（同一函数两处放置不同）"的用例 `placement_callee.cml` 不存在 | 否 | 文档裁定一份；若按 plan，要写用例并核代码 |
| 决定 1：全节点盖章（节点属性优先，改写搬动后放置不变） | 部分实现 | 写节点属性只有两处：`src/compile/src/gir/builder.cpp:1588-1592`（`stampPermissions`，仅算子节点）与 `builder_control.cpp:5271`；plan §2.2 要的 `stampNode` 对每种节点盖章不存在 | 端口、常量等节点无自己的放置事实，靠区域链回答 | 否 | 小–中：`compile/src/gir/builder*.cpp` |
| 决定 2：`#gpu`/`#cpu` 是核心标签，写同一个键 `tiles.placement`，`readBy` 只记 `tiles::compile` | 已实现 | `src/kernel/core/tags.cpp:227,249-266` | 无 | 否 | — |
| 决定 3：普通 `std::gir` 为每个带事实的区域打印一行 `region #N <kind> parent=<id> attrs="..."`，簇只由 `std::gir_regions` 画 | 已实现 | `src/stdlib/std/gir/dot/graphviz.cpp:349` | 无 | 否 | — |

---

# 五、docs/design/gpu/plan.cn.md（G1–G3 设计计划）

| 规定 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|
| §2.1 一个键 `tiles.placement`、两个标签，内层胜出，`equalOnly` 合并 | 已实现 | `src/kernel/core/tags.cpp:227` 起 | 无 | 否 | — |
| §2.1 标签 `NodeTagSpec.attrKey`（可选字段，空则用限定名） | 未核 | `tags.cpp` 用 `registerKey("tiles.placement", …)` 直接登记；未查 `NodeTagSpec` 是否有 `attrKey` | — | 否 | — |
| §2.2 `stampNode`：每种节点创建时写 `currentAttrs_` | 部分实现 | 见 placement.cn.md 决定 1 行 | 同上 | 否 | 小–中 |
| §2.2 body region 0 的 attrs 写入；`Block` 区域由带标签的块建 | 已实现 | `compile/src/gir/builder.cpp:1893`（`setRegionAttrs(0, bodyTags.nodes)`）、`:2029`（块区域） | `graph_encode` 含 r=0 未核 | 否 | — |
| §2.3 传播：无标签被调函数跟随调用点；同一函数两处放置不同则编译两份；派生图继承放置 | 部分实现 | `placement.cpp:130`（callee 算入）；派生图继承：`test/cases/gpu/nofallback/grad_expand.cml`；两份单元的用例不存在（`placement_callee.cml` 缺，按计划条目为"计划中"） | 编译单元不按（图，放置）分（见 §4 行） | 否 | 随整段编译 |
| §2.4 拒绝：不支持算子与无法确定放置的节点；一条诊断列全部不合格算子及其原因；两条出路 | 已实现 | `test/cases/gpu/nofallback/two_refusals.cml`、`refused_operator.cml`、`refused_shape.cml`；`region_outline.cpp:701` | 无（形态为错误值，见上） | 否 | — |
| §2.4 主机效果不是拒绝，是作用域边界；体内 `println` 照常执行并插一次显式 `download`；`--devices cpu` 不写传输 | 已实现 | 用例 `test/cases/modules/tiles/gpu_scope_host_effect.cml`、`gpu_scope_unused_effect.cml`、`gpu_scope_arm_effect.cml`；计划条目 `gpu_scope.host_effect_is_the_boundary` | 有卡读数（`syncs` 3、`to_host_bytes` 20）未能在本机核 | 否 | — |
| §2.4 `--devices cpu` 不改变可编译集合 | 未核 | — | — | 否 | — |
| §2.4 `#gpu` 写了而流水线没有 `tiles::compile`：`SemanticDiag::TagHasNoReader = 0x100160` 警告 | 已实现 | `src/kernel/core/error/diagnostics/messages/semantic.cpp:2065` | 无 | 否 | — |
| §2.5 分区在控制区域内进行；`BRCH/JOIN/SYNC` 留主机，每个 Arm、每个 LoopBody 出一个段 | 已实现 | `test/cases/gpu/nofallback/branch.cml`、`loop.cml`；`tiles/src/region_outline.cpp`（`setInsertRegion`） | 循环条件读设备张量时每轮一次 `download` 未落（plan §3.2 自述） | 否 | 小 |
| §2.6 派生图在编译期由 `std::macro` 展开，不新增遍；`tiles::compile` 看到未展开的 `grad` 报"缺前置遍" | 已实现 | 全树无 `expand.cpp`；`runtime.h:111`（`GpuScopeMacroNotExpanded = 0x1A9`）；用例 `grad_expand.cml`、`grad_dynamic.cml`、`grad_expand_plain.cml` | 无 | 否 | — |
| §2.8 G1-1：标签的落点收口，撤掉模块位置，命名空间块顶上；删 `gpu_scope_module.cml` | 未实现（模块位置仍在，用例已删） | `tags.h:76`、`tags.cpp:251,263,460,483` 仍有 `Module`；`test/cases/modules/tiles/` 无 `gpu_scope_module.cml`；无命名空间块用例 | 半拉：用例删了、能力没撤 | 否 | 小：tags、解析器、格式化器、AST/GCT/GIR |
| §3.1 设备块就是普通数组值；没有第二个类型或名字；`Device<T>` 保留为签名上的放置断言（问题 2 待定） | 未实现 / 仍有 `Device<T>` | `block.h:140`（`device_` 恒 0）；`src/stdlib/tiles.cml:33` `export type Device<T>`；`tiles/signatures/tiles.cml:9`（`upload` 把每片叶子包进 `Device<...>`） | 设备值是第二个类型身份（`Device<T>`），与"同一个值两种放置"相反 | 否 | 大 |
| §3.1 原地写：计数 1、同类型形状、算子允许；优化器每步 0 分配 | 未实现 | `device_inplace.cml` 不存在 | 缺 | 否 | 随设备块 |
| §3.2 驻留推断：每块一个 owner、调用形参跟随实参、循环状态跨轮驻留、`#cpu` 块入口一次 `download` 出口一次 `upload` | 部分实现 | `residency.cpp`；`resident_cpu_block.cml`（报告里 `downloads:2,uploads:1`）；plan 自述"调用边界 callee 仍各写一次""`LoopCond` 每轮一次未落" | 同 README §2 行 | 否 | 中 |
| §3.2 驻留结论是唯一的传输表，`planRegionTransfers` 已删 | 已实现 | `grep planRegionTransfers src` 0 命中；`graph_regions.cpp:613` 用 `planResidency` | 无 | 否 | — |
| §3.3 传输是普通 `OPER` 节点 `:tiles/upload`/`:tiles/download`，顺序由资源边保证 | 已实现 | `tiles/src/module.cpp`（`tiles:upload/download`、`declareResources`，资源 `tiles:device`）；`tree_transfer.cpp` | 无 | 否 | — |
| §3.4 异步提交：提交在 `tiles:exec` 内部，立即返回 pending 设备值，主机观察才等 | 未实现 | `cuda.cpp:650-651,685-688` | 同 README §4 | 否 | 大 |
| §3.4 公共 `upload`/`download`/`run_preferred_resident` 保持同步 | 已实现 | 同上 | — | 否 | — |
| §4.1 编译单元 =（作用域图, 放置）的传递闭包，一个 `Program`，段是入口；`tiles.compiled_scope` | 部分实现（只改了名） | `compiled_scope.cpp:20-40` | 单元仍是单图；无 `tiles.compiled_region` 残留（grep 0）——旧名已干净删除 | 否 | 中 |
| §4.2 符号维编一次、`?` 按形状签名入有界 LRU 队列 | 未实现 | `codegen_cache.cpp` 键含形状但无符号维一次编、无签名特化表（`test/cases/gpu/nofallback/shape_signature.cml` 不存在） | 缺 | 否 | 中 |
| §4.3 持久指纹（图规范编码、声明键+语义版本、目标身份、放置、构建身份）、加载重新校验、失效矩阵 | 未实现 | 同 README §4 | 缺 | 否 | 中 |
| §4.4 显存池按大小分级、高水位进 profile | 部分实现 | `tiles/src/cuda_pool.cpp`（size class、OOM 回收重试）、`PoolStats`；上界固定（`cuda_backend.h:116`）；profile 池高水位新字段未核 | 自适应缺 | 否 | 小–中 |
| §4.6 G3-4 删除 Tiles 私有驻留存储（依赖顺序 G2-1→2→3 之后） | 未实现（按计划它排最后） | 19 处引用（见上） | 等 G2-1/2/3 | 否 | 随设备块 |
| §5.1 端口类型带 extent form，调用点绑定实际 extents 并写回输出类型/形状；形状不符 `TensorDimensionMismatch` | 未核 | `test/cases/modules/tiles/return_types_and_shapes.cml` 不存在 | 未核实现、用例缺 | 否 | 中 |
| §5.2 反向图节点用算子声明的类型推断，不用 `TensorType::Default()` | 已实现 | `src/stdlib/tensor/ops/vjp.cpp:57-100`（`vjpTensorType`、`gradientTypeFrom`，用 `machineryTangentTypeOf`）；`TensorType::Default()` 在该文件 grep 0 | 无（`backward_typed.cml` 不存在，读数用例缺） | 否 | 小 |
| §5.3 启动设备校验：`registerDeviceValidator`，`--devices` 每个点名序号校验，缺失 `DeviceUnavailable = 0x70` | 已实现 | `src/stdlib/std/exec/devices.cpp:118,124`；`runtime.h:80`；计划条目 `device_startup.*`（plan-modules 引用 6 条，未逐条核） | 无 | 否 | — |
| §6 验收：C2 与 `transformer_step` 在设备上与 PyTorch 同精度对照，放置断言读 `std::profile` 与 `tiles::inspect` | 未核 | 本机无 GPU（plan-modules §1.1 自述主机 134 项 10 通过） | 程序级闸门未取读数 | 否 | — |
| §6.5 支持面缺口清单 | 与实现一致（缺口属实） | `internal/reports/gpu-refusal-census.md` | — | 否 | — |
| §7 提交顺序 S1–S10 | S1–S5b 已落地；S6–S10 未落地 | 见上各行 | — | 否 | — |

---

# 六、docs/design/gpu/plan-modules.cn.md（M0–M10 施工顺序）

| 规定 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|
| §1 已落地项（S1、Q5 删除、S2–S4、`#cpu` 逃逸、形状泛型重试、合批、循环按区域读）按树核对 | 已实现 | 见上各行；`test/cases/gpu/nofallback/{cpu_escape,shape_generic}.cml` | 无 | 否 | — |
| M0 设备上的标量操作数：静态形状 `#gpu` 里 `x * 2.0` 不再 `scalar_tensor_operand` 拒绝；运行期 f64 标量先保持拒绝 | 已实现 | `test/cases/gpu/nofallback/scalar_literal.cml`（字面量取张量元素类型）；`tiles/src/graph_regions.cpp:183,250` 仍对 f64 操作数返回 `scalar_tensor_operand`（运行期 f64 标量，符合计划） | 无（`scalar_operand.cml` 以 `scalar_literal.cml` 名落地） | 否 | — |
| M1 臂与循环体各自成段，`BRCH/JOIN/LOOP` 留主机，段调用插在成员所在控制区域 | 已实现 | `test/cases/gpu/nofallback/branch.cml`、`loop.cml`；`region_outline.cpp` 的 `setInsertRegion` | 无 | 否 | — |
| M2 形状签名：编译缓存键补成形状签名，`?` 走有界队列 | 未实现 | `shape_signature.cml` 不存在；`codegen_cache.cpp` 仍是结构键 | 缺 | 否 | 中 |
| M3 `autodiff::expand` | 已撤回（被 `std::macro` 展开取代），代码里没有它 | `find src -name expand.cpp` 无；plan.cn.md §2.6 | plan-modules M3 整节与代码不符（文档自己说已撤） | 否 | 文档：删 M3 |
| M4 设备上的数据块就是数组值（`device_` 写入者） | 未实现 | 见 README §3 行 | 同上 | 否 | 大 |
| M5 驻留由图推出、传输由遍插成节点；`#cpu` 块一进一出 | 部分实现 | `residency.cpp`；`resident_cpu_block.cml`；缺 `resident_loop.cml`（只有 `resident_loop.mjs` 之类）：循环每轮传输数的钉数用例未核 | 调用与 `LoopCond` 口径同上 | 否 | 中 |
| M6 异步提交 | 未实现 | `cuda.cpp:650-651` | 同上 | 否 | 大 |
| M7 整段编译：单元 =（作用域图, 放置） | 未实现（只改名） | 同 plan §4.1 行；用例 `scope_calls_once.cml`、`scope_calls_twice.cml`、`scope_reuse.mjs` 存在，`placement_callee.cml` 不存在 | 单元无闭包与放置 | 否 | 中 |
| M8 持久缓存与失效 | 未实现 | 同上 | 缺 | 否 | 中 |
| M9 回传图带类型与形状；反向图不用 `TensorType::Default()` | 部分实现 | 反向类型已做（`vjp.cpp:57-100`）；`return_types_and_shapes.cml` 不存在，输出类型回写未核 | 前半已做，后半未核 | 否 | 小 |
| M10 拒绝的诊断：一个作用域一条诊断列全部，消息不重词 | 已实现 | `test/cases/gpu/nofallback/two_refusals.cml` 存在；计划条目 `nofallback.one_diagnostic_lists_every_refused_operator`（plan.cn.md §2.8 引用）；重复 "operator" 是否已去未核 | 重词一项未核 | 否 | — |
| §4 测量纪律：断言只用精确计数、校验和、后端一致性，不写墙钟阈值 | 未核（测试纪律，抽样 `tiles.plan.toml` 未见墙钟阈值，但未穷尽） | — | — | 否 | — |
| §5 决定 1：`autodiff::expand` 不链接 `tiles`，两处读同一份 4 步顺序 | 已撤回（随 M3） | 同 M3 | 文档陈旧 | 否 | 文档 |
| §6 归属：本计划只改 `lib/tiles/**` 等 | 路径陈旧 | 28 处 `lib/…` 路径已不存在（现为 `src/stdlib/…`） | 文档陈旧 | 否 | 文档 |

---

# 七、docs/design/gpu/perf-report-2026-10-21.md

背景材料（外部性能报告摘要，含"希望"清单），不是规定；未逐条记行。它列的症状（同步往返、驻留是 Tiles 私有、显存池固定、启动编译 73 s、缺 gather/scatter）与上面"最要紧第 1、2、3、8 条"一一对应，当前树里仍然成立。

---

# 仍未决的规定（设计文档自己标为待定/建议/未决）

io-concurrency-streams/README.cn.md
- §3.4 "要定的"：跨元素状态（`scan`/`fold`，对应循环状态）；同一资源上跨元素的效应顺序；驻留模式下缓冲与背压；按时间窗口引入的不确定性怎么声明。

io-concurrency-streams/plan.cn.md（"要问作者的语义空白已单独成文，不给结论"）
- 问题 1：`T..` 与 `T[...]` 在词法与类型上共存（现已实现，该问题实际已被代码定下，文档未更新）。
- 问题 2：`TILES_STREAM` 类报告格式（`tee` 缓冲峰值报告是否仿 `TILES_RESIDENCY` 一行 JSON）——代码里已有 `STREAM_TEE` 一行 JSON（`profile.cpp:1333`），文档未更新。
- 问题 3：区间的端点、是否与 `range` 同物、与切片是否冲突——设计原则 4.2 已裁定（左闭右开、切片同写法）。
- `tee` 的结果两个流各自再 `tee` 的行为——代码有用例 `tee_of_tee.cml`，已有定案。
- `merge` 与时间窗口在声明里写明不确定性后，"两种调度结果逐字相同"的比较范围（片 H）。
- 片 I 的第 2、3 道门：规则形参写函数类型与泛型规则同一个形参表，等规则语言（plan §4.4 自述"本计划不自己改这个语法"）。

gpu/README.cn.md
- 无新的未决项（§6 三条已定）。

gpu/plan.cn.md §10 与各"未决点"
- 问题 1（模块位置）：已被 G1-1 收口，文档同时留有旧问法。
- 问题 2：`Device<T>` 源码是否仍可写（G2-1、§3.2 依赖它；`tiles.cml:33` 仍导出）。
- 问题 3、4、5（主机效果、`--devices cpu` 的可编译集合、空作用域警告口径）：正文已按建议落地。
- 问题页第 1–8 条（`internal` 问题页，本组未读）：owner 与释放归属、观察点与 `syncs` 的计数口径、pending 设备值能否穿过不观察它的主机算子、默认落盘与否、池上界依据、两张传输表合一还是并存、P4 合入后元素类型与秩的接口、命名空间块用 `Nodes` 位还是新增 `Namespace` 位。
- G3-3 池上界两选一（总显存比例 vs 工作集高水位）。

gpu/plan-modules.cn.md
- §5 决定 1、2、3 标"可推翻"（其中 1、2 随 M3 撤回而作废，3 已落地）。

---

# 审计：tiles-route、tiles-targets、cpp-standalone

范围：`docs/design/tiles-route/README.cn.md`、`docs/design/tiles-targets/README.md`、`docs/design/cpp-standalone/README.cn.md`（`proto/` 只作背景）。代码固定在 `audit-tree`。只读核对（Grep/Read/grep/ls），未构建、未运行 camel。

通用说明：
- 三份文档里的 `lib/tiles/`、`lib/std/cpp/`、`src/passes/trans/cpp/` 现在不存在，代码实际在 `src/stdlib/tiles/`、`src/stdlib/std/cpp/`。是文档路径过时，不是实现缺口。下文路径省略 `audit-tree\src\stdlib\` 前缀。
- 论文：CC 稿 `CC2027/paper/` 用 grep 判断；ECOOP 稿对 `std::cpp|tiles::compile|standalone` 的 grep 无命中。
- 规模：Tiles 的改动只动 `src/stdlib/tiles/`（CUDA 后端），除标明处外不动 NVM/FVM/JIT/PRL，不动冻结块格式。

## 本组最要紧的差距（按严重度）

1. 与规定相反：tiles-route 11 第 4 条要求 `tiles::compile` 插入的上传、区域调用、下载"声明为纯，使 `std::opt` 可合并相同区域调用"。代码全声明为非纯并带 `uses var driver`（`tiles/src/module.cpp:704-760` 的 `declare("tiles",{{"upload",false},{"download",false}…`、`tiles:run_preferred_resident` 为 `.pure=false`；`region_outline.cpp:1017-1020` 注释写明"设备提交是效应"）。需裁定改文档还是改代码。论文：否。
2. 与规定相反：11 第 1 条要求不读 `tensor::ops::OpRegistry`、不自行调用 `registerTensorOps()`。`tiles/src/compiler.cpp:1171` 仍用 `OpRegistry::instance().find(id)`，`module.cpp:790` 仍调用 `registerTensorOps()`，共 2 处。
3. 未实现：tiles-route 第 6 节块级内核（`Tile<T,[形状]>`、`tiles`/`untile`、对块 `map`）与 6.5 的 `#kernel`。`tiles/` 下无 `Tile`/`untile`；`kernel/core/tags.cpp` 内建标签（finite_math、strict、reads、op、impl、macro、independent、jit、resource、gpu、cpu）里没有 `kernel`；`test/cases/compile/tags/decl.cml:1` 的 `#kernel` 是测试自己 `export tag kernel`，没有遍读它。论文：否。
4. 未实现：3.4 / 10.2.1 的符号形状编译（`constas n` 编一次覆盖所有批量）。`grep -i symbolic src include` 无命中；`tiles/README.md:97`、`IMPLEMENTATION.md:107` 自述未做。论文：否。
5. 有两套：Tiles 的编译路径。静态模板路径（`prepareProgram(..., staticRegion=true)`、`compiled_scope.cpp`、`tiles.compiled_scope` 事实）与逐调用特化路径（`module.cpp:166`，供 `source`/`inspect`/`benchmark`/`run_preferred_resident`）并存（`README.md:95-100`）。3.6 要求后者改基于同一套区域，未做。
6. 有两套：同一改写组件配三组执行器 URI：生产 `retain_preferred`+`run_preferred_resident`+`download`；测试 `upload`+`run_compiled_device`、`retain_host`+`run_host_resident`（`module.cpp:786-822`；`region_test_pass.cpp:434-466` 注册 7 个 `tiles:test_outline*` 遍）。文档只写一个 `:tiles/exec`，该名字在代码里不存在。
7. 部分实现：3.4 缓存键"区域语义指纹"。实际键是私有 `Program` 结构串，`codegen_cache.cpp:162` 自注"not a persistent semantic fingerprint"，另有 32 项/16 MB 的 LRU（`codegen_cache.cpp:20`）。
8. 部分实现：T2 / 10.3.5 矩阵乘接 cuBLAS。只有 BF16（`schedule.cpp:480` 的 `cublas_bf16`，`mixed_gemm.cpp:4` "Optional BF16 cuBLAS lowering"）；f32 cuBLAS 与 Tensor Core 没有。
9. 未实现：11 第 5、6 条。`expandDefinition` 在 `tiles/` 无命中，`compiler.cpp:1171-1173` 对无原生实现的算子直接抛 `UnsupportedComputation`；设备故障读 `FaultSpec` 无命中，`cuda.cpp:41` 只有 `scalar_div` 一类可故障节点。
10. 未实现：tiles-targets 的目标描述符与"目标族/必需或优选/执行"三决定分离、CPU 编译内核。设备只由 `--devices` 序号选（`capability.cpp:28-35`）；`grep TargetDesc` 无命中；`tiles/src/` 全是 CUDA 后端。论文：否。
11. 未实现：cpp-standalone 5.0 静态内存规划（栈、调用区域、轮次区域）。`std/cpp/` 下 `grep -i arena` 无命中，只有 5.1 引用计数兜底。另：`Map`/`Set` 无 `rt::Map/Set`（`cpp_types.h:51` 的 `kTranslatedTypes` 不含，文档 12.1 称 25 个语料程序因此被拒）；`std::cpp::module` 的对外标准类型包装未见。论文：否（CC 稿只说译成 C++ 并由 g++ 编译，未陈述独立部署与引用计数）。

文档缺陷：`cpp-standalone/README.cn.md` 第 207 行表格里嵌有字面 `\r\n`，把 `string` 一行并进 `c64、c128` 行。

---

## 一、tiles-route/README.cn.md

| 规定 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|
| 0.1 / 2：计算语义放在图上，Tiles 只私有物理层 | 部分实现 | `schedule.cpp:187-199` 按 `table.semantics(*id)` 校验；`compiler.cpp:165` 读 `table.semantics(id)`；但 `compiler.cpp:1171` 仍读 `OpRegistry` | 语义一部分仍在私有表示与 `OpRegistry` 里（T4 未完） | 否 | tiles compiler、module，需核心补公开接口 |
| 0.2 / 3：主入口是遍 `tiles::compile` | 已实现 | `region_pass.cpp:110` `registerModulePass("tiles:compile")`；`tiles.cml` 声明 `compile::<F>` | 无 | 是：`04-implementation.tex:64,68`、`05-libraries.tex:56` | - |
| 3.1：`--devices` 用序号；`cuda` 被拒；不写首选 0 号；`cpu` 为明确主机选择 | 已实现 | `devices.cpp:100` "is not a device; write cpu or a CUDA device…"；`capability.cpp:28-41`；点不存在序号的硬报错文字：未核 | 无 | 否 | - |
| 3.2：区域条件（算子有声明且在覆盖表、纯或只用声明资源、类型张量/标量、非 sync/wait 链） | 部分实现 | `graph_regions.cpp:188` 查语义声明；`tiles.cml` 的 `census` 说明仍有算子"no device program exists"，`#gpu` 内被拒；sync/wait 不入区域：未核 | 覆盖表有缺口；11 第 2 条要覆盖全部可降低算子 | 否 | tiles 算子覆盖 |
| 3.2：区域不跨分支臂与 `LOOP` 体（第一阶段） | 已实现（且超出） | `compiler.cpp:456,1406`、`graph_regions.cpp:533` 用 `LoopView`；`test/cases/gpu/nofallback/loop.cml`、`branch.cml` | 文档第一阶段约束已被越过 | 否 | - |
| 3.3：区域替换为带 `callsGraphs` 的算子 `:tiles/exec`，上传/下载显式节点 | 已实现（名字不同） | 实际是 `tiles:run_preferred_resident`（`.callsGraphs=true,.readsGraphs=true`，`module.cpp` 735 行附近）与 `tiles:upload`/`tiles:download` | 文档名与代码名不符 | 否 | 文档 |
| 3.3：去掉 `tiles::compile` 或无 GPU 时结果相同（纯性能遍） | 部分实现 | `test/cases/modules/tiles/devices_fallback.cml`；逐位一致：未核 | `#gpu` 域内不支持的算子是编译错误（`tiles.cml` 开头），与"纯性能遍"有张力 | 是：`04-implementation.tex:64` | - |
| 3.3：执行 URI | 有两套 | 生产 `retain_preferred`+`run_preferred_resident`；测试 `run_compiled_device`、`run_host_resident`（`module.cpp:786-822`）；`region_test_pass.cpp:434-466` 7 个测试遍 | 一个改写组件三组执行器，文档只写一个 | 否 | tiles 内部 |
| 3.4：按符号形状编译一次 | 未实现 | `grep -i symbolic src include` 无命中；`README.md:97`、`IMPLEMENTATION.md:107` | 同批量复用一份代码做不到 | 否 | tiles compiler/codegen/schedule，较大 |
| 3.4：含 `?` 的形状退回调用处特化 | 已实现 | `README.md:97,197`；`codegen_cache.cpp` | 无 | 否 | - |
| 3.4：主机标量作内核参数 | 未核 | 10.1 称已做，未读到代码行 | - | 否 | - |
| 3.4：缓存键=区域语义指纹+设备架构+编译器版本+调度策略 | 部分实现 | `codegen_cache.cpp:160-166`；`compiled_scope.cpp` 有 lineage 与策略哈希 | 键是结构串，不是"协议:名字+语义版本"指纹；不持久化 | 否 | codegen_cache、compiled_scope |
| 3.5：流、事件、内存池、异步提交 | 已实现 | `cuda_pool.cpp`、`cuda_submission.cpp`、`cuda_resources.cpp`；`test/cases/modules/tiles/async_execution.cml` | 无 | 否 | - |
| 3.5：设备故障报告为该节点故障，位置指向区域内源节点 | 部分实现 | `cuda.cpp:193,227-231,342-344` 故障槽存节点号；只有 `scalar_div`（`cuda.cpp:41`） | 越界等其他故障未做 | 否 | tiles cuda、kernel_ir |
| 3.6：`source`/`inspect`/`benchmark` 基于同一套区域与计划 | 有两套 | `README.md:99-101` 逐调用特化与静态模板分开；`module.cpp:166` | 调试工具不与静态区域共用计划 | 否 | tiles module、compiled_scope |
| 4：结构化内核表示 | 已实现 | `kernel_ir.cpp`、`access.cpp`、`index_expr.cpp`、`row_kernel.cpp` | 无 | 否 | - |
| 5：默认基本运算逐位一致、矩阵乘 FMA 链、超越函数 ulp 上界 | 已实现 | `scalar_expr.cpp:91,530`；`README.md:125-129,347-349`；`math_ulp.py` | 无 | 否 | - |
| 5：并行归约需 `unordered_reduce` 许可 | 与规定相反（文档内部冲突） | `grep unordered_reduce` 无命中；`schedule.cpp:477,592` 用 `kReassociate\|kChangePrecision\|kFiniteMath`；10.2 第 2 条按 7.3 默认可改 | 第 0/5 节与 10.2.2 矛盾，5 已被 7.3 取代 | 否 | 文档 |
| 5 / 10.3.5：矩阵乘接 cuBLAS（f32），之后 Tensor Core | 部分实现 | `schedule.cpp:480` 仅 `cublas_bf16`；`mixed_gemm.cpp:4` | 缺 f32 cuBLAS 与 Tensor Core | 否 | tiles mixed_gemm、schedule |
| 6.2：`Tile`、`tiles`/`untile`、`Tile::zeros`、对块 `map` | 未实现 | 无命中；只有 `notes/block-kernel-proposal.md` | T6 未开始 | 否 | 新增类型与块上算子，大 |
| 6.5：`#kernel` 由 Tiles 提供并检查 | 未实现 | `tags.cpp` 无 `kernel`；`decl.cml:1` 为测试自声明 | 没有遍读它，也无无遍读取时的警告 | 否 | tiles 登记标签与遍 |
| 6.3：不提供 Triton 式指针 | 已实现（符合） | `grep program_id` 无命中 | 无 | 否 | - |
| 6.4：原子与不规则写入第一阶段不提供 | 已实现（符合） | `kernel_ir.cpp:218` `atomicMin` 仅用于故障槽 | 无 | 否 | - |
| 7 T1：归约融合 | 已实现 | `schedule.cpp:500-507` `row_region`、`ordered_reduce` | 无 | 否 | - |
| 7 T3：异步与设备常驻 | 已实现 | `cuda_pool.cpp`、`residency.cpp`、`resident_storage.cpp` | 无 | 否 | - |
| 7 T4 / 10.3.3：语义迁到核心协议 | 部分实现 | 见 11 第 1 条行 | 同 | 否 | - |
| 7 T5：符号形状编译+指纹缓存 | 部分实现 | 遍与区域已有，符号形状、指纹缓存见上 | 同上两行 | 否 | - |
| 7 T6：块级内核 | 未实现 | 见 6.2 行 | - | 否 | - |
| 8 第 5 条：块形状须为常量或 `constas` | 未实现 | 无 `Tile` | 依赖 T6 | 否 | - |
| 10.2.1：编译期按形状编译；退回粒度为区域 | 部分实现 | `compiled_scope.cpp`、`region_pass.cpp`；`README.md:97` | 缺符号形状 | 否 | - |
| 10.2.2：逐位测试取代容差 | 已实现 | `README.md:125-127`；`math_ulp.py` | 无 | 否 | - |
| 10.2.3：写明退回对结果的影响 | 已实现 | `README.md:347-349` | 无 | 否 | - |
| 10.3.2：支持 `LOOP` | 已实现 | `compiler.cpp:456,1406`、`loop_kernel.cpp` | 无 | 否 | - |
| 10.4：核心侧五项缺口与 `argmax/argmin` | 未核 | 属核心/tensor/onnx，非本组代码 | - | 否 | - |
| 11 第 1 条：不读 `OpRegistry`、不自调 `registerTensorOps()` | 与规定相反 | `compiler.cpp:1171`；`module.cpp:790`；共 2 处 | 仍依赖张量模块私有注册表 | 否 | 核心补公开接口后改 2 处 |
| 11 第 2 条：算子清单由语义声明生成；覆盖全部可降低算子 | 部分实现 | `compiler.cpp:165`、`graph_regions.cpp:188`；`compiler.cpp:1171-1180` 仍按名字分支 | 仍有按名字分支，覆盖不全 | 否 | tiles compiler |
| 11 第 3 条：`@gpu` 改 `#gpu`；无读取遍时警告 | 部分实现 | `tags.cpp:249-254` `readBy={"tiles::compile"}`；`@gpu`、`run`、`run_device` grep 无命中（已删）；警告诊断本身未核（`pass.cpp:2893` 注释） | 警告未核 | 否 | - |
| 11 第 4 条：上传、区域调用、下载声明为纯 | 与规定相反 | `module.cpp:704-760`；`.pure=false`；`signatures/tiles.cml` 的 `uses var driver`；`region_outline.cpp:1017-1020` | 代码按效应建模，文档要纯 | 否 | 先裁定；改代码则动声明与 `std::opt` 合并规则 |
| 11 第 5 条：无原生实现的算子降低其定义图 | 未实现 | `grep expandDefinition` 无命中；`compiler.cpp:1171-1173` | 缺定义图降低 | 否 | 核心补声明，tiles 接入 |
| 11 第 6 条：设备故障读 `FaultSpec` 与空区间规则 | 未实现 | `grep FaultSpec` 无命中；`cuda.cpp:341-344` | 故障种类不取自核心 | 否 | tiles cuda、kernel_ir |
| 11 第 7 条：BF16 cuBLAS 批偏移用核心访问映射 | 未核 | `mixed_gemm.cpp` 存在 | - | 否 | - |
| 11 第 8 条：许可读核心统一判定；设备选择改 `--devices`；`CAMEL_TILES_DEVICE` 不再读 | 已实现 | `cuda.cpp:112`、`schedule.cpp:477`；`capability.cpp:31`；`CAMEL_TILES_DEVICE` 无命中；`cuda_backend.cpp:82` 读 `CAMEL_TILES_NVRTC` | 许可判定是否全来自核心：部分未核 | 否 | - |
| 11 第 9 条：`std::tiles` 别名删除；用 `registerPassAlias` 登记短名 | 部分实现 | `std::tiles` 无命中（已删）；`grep registerPassAlias src` 无命中 | 短名未登记（文档自称待做） | 否 | tiles 模块几行 |
| 11 第 9 条：导入模块不往流水线加遍；`--no-module-passes` 不再有 | 已实现 | `grep no-module-passes` 无命中 | 无 | 否 | - |
| 11.1：参数树只有核心一份（`tree.h`） | 部分实现 | `tree.h` 存在；用到处 `device.cpp:82`、`tree_transfer.cpp:23`、`module.cpp:645`；仍手写 `code()==Tuple/Struct` 共 23 处 | 文档点名的 `tree_transfer.cpp`、`graph_values.cpp`、`module.cpp` 仍未改 | 否 | 6 个文件机械替换 |
| 11.1 补充：调度由遍参数或调度文件注入；自动调优 | 未实现 | `compile` 只有参数 `constant_budget`；无调优 | 格式未设计（文档说由 Tiles 设计） | 否 | 设计+实现，较大 |

---

## 二、tiles-targets/README.md

| 规定 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|
| Public boundary：Tiles 编译索引计算，CPU SIMD/线程与 GPU 映射是同一语义的调度；解释原图只是回落 | 部分实现 | `tiles/src/` 全是 CUDA 后端；回落是解释原图 | 编译 CPU 内核不存在（自述 pending） | 否 | 新后端，大 |
| 三个决定（目标族/设备、必需或优选、产物执行）在 API 中分开 | 未实现 | 设备只由 `--devices` 序号选（`capability.cpp:28-35`）；`run_preferred_resident` 仍是通用入口 | 签名未设计 | 否 | tiles.cml、capability、devices.cpp |
| `#gpu` 是放置请求：域内不支持的算子是编译错误；域外可选原 CPU 图；显式配置错误、编译失败、分配失败、执行故障保持为错误；不重放已部分执行的区域 | 已实现 | `tiles.cml` 开头与 `compile` 的 `@fails GpuScopeUnsupported`；`test/cases/gpu/nofallback/*.cml`；`devices_fallback.cml`；"不重放"代码守卫：未核 | 不重放的代码级证据未核 | 部分：`04-implementation.tex:64`、`s3-libraries.tex:39` | - |
| 能力检查与失败可区分，不以 catch 全部异常实现回落 | 部分实现 | `capability.h:23` `Reason{Operator,Shape}` | 理由只有两种 | 否 | - |
| 数值许可保持词法，目标选择不能扩大 | 未核 | `schedule.cpp:477` 许可来自节点位 | - | 否 | - |
| `#kernel` 与调度策略分开；共享内核有 CPU 参考语义 | 未实现 | 无 `#kernel` | - | 否 | - |
| Backend contract：目标描述符、支持报告、否定结果带理由 | 未实现 | `grep TargetDesc` 无命中 | 无描述符与支持报告接口 | 否 | 新接口 |
| 通用检查：区域、语义身份、许可、传输、所选目标、回落原因 | 部分实现 | `regions` 算子（`tiles.cml`）；文档自称"Complete dispatch inspection remains pending" | 缺所选目标与回落原因 | 否 | tiles module |
| 缓存身份含指纹、后端与编译器版本、目标特性、选项；活指针不进持久缓存 | 部分实现 | `compiled_scope.cpp` 策略哈希；`codegen_cache.cpp:162`；核心不序列化原生产物（`README.md:92-94`） | 指纹缺；持久缓存实际不存在 | 否 | - |
| 缓冲携带设备所有权；不把 CUDA 流改名当通用流 | 已实现 | `include/tiles/device.h:18,34` | 无 | 否 | - |
| 驻留值拥有类型化 `DeviceStorage`；`retainHostValue` 主机快照 | 已实现 | `device.h:18-34`；`module.cpp:408-412` | 无 | 否 | - |
| 实施 1：原生子图调用及 GC/故障测试完成，四后端同服务 | 已实现 | `callsGraphs`/`readsGraphs`（`module.cpp` 735 附近）；四后端一致未逐个核 | - | 否 | - |
| 实施 2：目标/能力选择与 `#gpu` 标签、检查接口一起修订；GPU 优选回落 | 部分实现 | 回落已有；目标选择未做 | 目标选择未做 | 否 | - |
| 实施 3：公共计算与 CUDA 物理规划分开，不保留两份语义表示 | 部分实现 | 语义仍有私有 `Program` 与核心声明两份 | 仍有两份 | 否 | - |
| 实施 4：编译 CPU 逐元素融合、有序归约、分块矩阵乘 | 未实现 | 无 CPU 后端代码 | 整条 CPU 编译线 | 否 | 新后端，大，可能触及 FVM/JIT 接入 |
| 实施 5：不宣称 AMD/Metal | 已实现（符合） | 只有 `cuda*.cpp` | 无 | 否 | - |
| 验收（显式/优选目标测试、回落、不重放、缓存按目标分离、分开计时、CPU 性能） | 部分实现 | `devices_fallback.cml`、`math_ulp.py`、`benchmark.cml`；缓存按目标分离、独立计时未核；CPU 性能无 | CPU 侧无对象 | 否 | - |
| `outlineRegions` 负责抽取、函数物化、多输出投影、边重接；执行器与 URI 由调用者提供，空执行器生成 CPU 调用 | 已实现 | `region_outline.cpp:883`；`regions.h:117` | 无 | 否 | - |
| `tiles.compiled_scope` 目标事实锚定被调者，核心谱系/修订/纪元失效 | 已实现 | `compiled_scope.cpp:22`；`README.md:88-96` | 无 | 否 | - |
| 调用绑定显式映射；模板随上下文存活，无额外 LRU | 已实现（自述为限制） | `README.md:88-90,103-104` | 与 `codegen_cache.cpp:20` 的 32 项 LRU 并存，两层缓存规则不同 | 否 | - |
| `tiles::test_outline_*` 测试遍在流水线里点名 | 已实现 | `region_test_pass.cpp:437-447` | 7 个测试遍注册在生产模块里 | 否 | - |
| 路由只支持主机存储与所选 CUDA 设备 | 已实现（符合） | 无其他后端 | 无 | 否 | - |

---

## 三、cpp-standalone/README.cn.md

| 规定 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|
| 0 / 1.1：产物只含 `runtime.h`，不链 `libcamel`；无独立译法的算子才含 `bridge.h` 并链接 | 已实现 | `std/cpp/include/camel/standalone/runtime.h`、`bridge.h`；`test/tools/cppexec/bridged.txt` 只剩 `re:test`；`kernel/.../runtime.cpp:420` 诊断 | 无 | 否 | - |
| 1.1：头文件只依赖标准库，另复用 `utils/` 两个头 | 已实现（数字过时） | 实际引入 8 个 `camel/utils` 头（env、philox、random、utf8、big_stack_thread、format_spec、number_text、int_div），都只含标准库 | 文档写"两个" | 否 | 文档 |
| 1.2：故障带位置、递归上限、尾调用不增栈、按依赖求值、整数回绕 | 已实现 | `core.h:177-188`；`function_emitter.cpp:393`；`num.h` | 无 | 否 | - |
| 1.2：声明返回类型的 `main` 才输出返回值；未处理错误值打印到 stderr、退出码非零 | 部分实现 | `entry.h` 存在；逐条代码行未读 | 证据弱 | 否 | - |
| 1.3：输出各平台同字节，Windows 不写 `\r\n` | 未核 | `core.h:42,233` 有 `_WIN32` 分支；文档 14 第 8 条自称未实测 | Windows 未验证 | 否 | 需 Windows 闸门 |
| 1.3：四后端逐字节相同（`--four-backends`） | 已实现 | `run.py:935`；`cpp.plan.toml:38` `agree_with_fvm`（174 程序） | 无 | 否 | - |
| 1.3：同输入连跑二十次转译结果相同 | 已实现 | `narrow_repeat.py`；`cpp.plan.toml:217` | 无 | 否 | - |
| 1.3：`--standalone` 检查对全体程序，名单两个方向都查 | 已实现 | `run.py:51`；`bridged.txt` 1 项；`expect.txt` 非注释 164 行 | 文档写"153 个里 152 个"，现为 174 条 | 否 | 文档数字 |
| 1.3：故障句对 `std::fvm` 逐字比较，例外写进 `fault_words.txt` | 已实现 | `run.py:938` `--faults`；`fault_words.txt` 现 0 条例外 | 文档称有一个例外，现为空 | 否 | 文档 |
| 1.3：`sqrt` 域外答 `nan`；`gcd` 靠 `rt::intAbs` | 已实现 | `test/cases/trans/cpp/abs_smallest_int.cml`；`math_sqrt_domain.cml` | 代码行未核 | 否 | - |
| 1.3：张量拒绝元素类型时有主语；复数张量等裁定 | 未核 | 不在本组读到的范围 | - | 否 | - |
| 4：同一类型一种表示 | 已实现 | `cpp_types.cpp` 的映射（`rt::Opt`、`rt::Cell` 在 480、484 行） | 无 | 否 | - |
| 4：标量映射与回绕运算 | 已实现 | `num.h`；`cpp_types.cpp:430-451` | 无 | 否 | - |
| 4：枚举（`tag`+`std::variant`，递归装箱，显式栈析构） | 已实现 | `enum.h`、`recursive.h`；`cpp_types.cpp:609-654` | 无 | 否 | - |
| 4：`T?`、`T!`、函数值、变量单元的表示 | 已实现 | `opt.h:36,56`；`fn.h:34,88` | 文档 3.3 写的 `cell.h`、`map.h` 不存在，`Cell` 在 `fn.h` | 否 | 文档 |
| 4：`Map<K,V>`→`rt::Map`、`Set<K>`→`rt::Set` | 未实现 | `include/camel/standalone` 下无此类型；`cpp_types.h:51` `kTranslatedTypes` 不含；文档 12.1 称 25 个程序被拒 | 阶段 4 未做 | 否 | 加 map/set 头，operator_rules、cpp_types 接入 |
| 4：`PyObject`、`Device<T>` 经 `rt::Foreign` | 已实现 | `foreign.h:28`；`standalone_foreign.cpp` | 无 | 否 | - |
| 4：`any` 拒绝；`Json` 不翻译 | 已实现 | `kernel/include/camel/core/type/base.h:69-71` `any` 已删；`grep Json std/cpp/*.cpp` 无命中 | `Json` 拒绝句未核 | 否 | - |
| 4：对外签名用标准 C++ 类型，`std::cpp::module` 另有对外包装 | 未实现 | `program_emitter.h:27` `Module` 模式只写具名函数无入口；无 `std::vector<`/包装发射 | 对外包装未见 | 否 | `std/cpp` |
| 4：打印按"有没有形状"分 | 已实现 | `test/cases/trans/cpp/float_reduce.cml`、`literal_rank.cml` | `isElement` 行未单独读 | 否 | - |
| 5.0：静态规划优先（栈、区域、两块缓冲）、堆分配读数 | 未实现 | `std/cpp` 下 `grep -i arena` 无命中；文档 14 第 6 条自述只有两处移动 | 实现只有 5.1 兜底 | 否 | emitter 加逃逸与最后使用分析，较大 |
| 5.1：句柄引用计数与最后使用处 `std::move` | 已实现 | `str.h:10-11`；`function_emitter.cpp:105-122,441,502,1366` | 无 | 否 | - |
| 5.2：返回新值的算子计数为 1 时原地改；`:op/assn_owned` | 已实现 | `function_emitter.cpp:2282-2285` | 无 | 否 | - |
| 5.3：`var` 不逃出则为局部变量，否则 `rt::Cell<T>` | 已实现 | `function_emitter.cpp:2230-2257`；`cpp_types.cpp:480,951` | SSA 迁移后会变，属另一条线 | 否 | - |
| 6.1：按 `buildReachableExecutionTopoIndices` 排序 | 未核 | 未读到调用点 | - | 否 | - |
| 6.2：`BRCH/JOIN` 译成语句，两种臂形态 | 已实现 | `function_emitter.cpp:738` `lowerBranch` | 无 | 否 | - |
| 6.3：自尾调用循环、互相尾调用合成、`LOOP` 直接写成循环 | 已实现 | `function_emitter.cpp:393`、`470-534` | 无 | 否 | - |
| 6.3：经函数值的尾调用等按普通调用 | 已实现（符合自述限制） | 文档 14 第 7 条 | 与调度器不一致 | 否 | - |
| 6.4：`SYNC` 不产生语句 | 未核 | 未读到 | - | 否 | - |
| 7.1：每个可能故障处有 `site`；报告逐字节相同，不上色 | 已实现 | `core.h:16,204`；`fault_sites.cpp`；`fault_narrow_*.cml` | `json` 格式未覆盖 | 否 | - |
| 7.2：`attempt` 是 `try/catch` | 部分实现 | `function_emitter.cpp:2545-2567`；文档自注"未查：调度器是否隔离递归上限故障" | 与调度器一致性未核 | 否 | - |
| 7.3：`main` 返回值、`exit`、`--arg`、顶层值 | 已实现 | `entry.h`；`program_emitter.cpp:49,147` | 逐项一致性未核 | 否 | - |
| 7.4：递归计数 `rt::Depth`、大栈线程 | 已实现 | `core.h:177-188`；`big_stack_thread.h` | 无 | 否 | - |
| 8：算子译法表（键为 URI） | 已实现 | `operator_rules.cpp`；`function_emitter.cpp:2545-2582` | 无 | 否 | - |
| 8：`random` 与解释器同算法同种子 | 已实现 | `random.h`；`exec/draws.cml` | 无 | 否 | - |
| 9：桥运载数/布尔/字符串/数组，其他拒绝；转译警告 | 已实现 | `bridge.h`、`standalone_bridge.cpp`；`runtime.cpp:420` | 实参区栈上新建未核 | 否 | - |
| 10：一条命令构建 `-ffp-contract=off` | 已实现 | `docs/cpp_export_build.md:25,32` | 无 | 否 | - |
| 10：`camel-cpp` 小驱动，CMake 不提供 | 已实现 | `src/tools/camel-cpp/main.cpp:4-14`；`CPP_GEN_SOURCE`、`cpp_gen` 无命中 | 无 | 否 | - |
| 3.1：源文件分工；`runtime_emitter.cpp`、`lower.cpp`、`cpp_bridge.h` 删除 | 已实现 | `std/cpp/` 有 program_emitter、function_emitter、cpp_types、operator_rules、fault_sites、standalone_bridge；三旧文件 `find` 无命中 | 无 | 否 | - |
| 3.1：只经一处取算子 URI | 部分实现 | 变量与 `:mark/` 按 `oper::VarNew` 认；译法表仍以 URI 为键（12.4 自述） | 无 | 否 | - |
| 11：`cppexec` 对照 `std::fvm`；默认测试集用精选清单 | 已实现 | `test/tools/cppexec/run.py`、`expect.txt`；`cpp.plan.toml` `agree_with_fvm` | 无 | 否 | - |
| 11：引用计数检查（`CAMEL_STANDALONE_CHECK`） | 未实现 | grep 无命中 | 文档自述未做 | 否 | core.h 加计数，run.py 加开关 |
| 12 阶段 5：并行 `map` | 未实现 | `hof.h:13` 顺序实现；Q6 定先顺序 | 符合文档计划 | 否 | - |
| 13 Q5：`std::cpp::bench`、`std::cppbench` 删去 | 已实现 | `grep cppbench\|cpp::bench src` 无命中；`cpp_export.cpp:19-23` | 无 | 否 | - |
| 13 Q3：`println<'{}+{}'>` 多余空行已改正 | 未核 | 属运行时 | - | 否 | - |
| 12.2：D1–D12 全部已修，各有程序守着 | 已实现 | `test/cases/trans/cpp/exec/*.cml` 存在；是否仍在 `expect.txt`：未逐个核 | - | 否 | - |
| 附录 A：`proto/g1.cml`、`m5.cml` 复现旧运行时 `append` 原地与多空行 | 与规定相反（背景过时） | 文档 14 第 1 条、Q3 称已改；未运行 | 附录描述已修复的旧行为 | 否 | 文档 |

---

## 仍未决的规定

tiles-route：
- 11 第 8 条末：遍参数是否也要有 `device`（`tiles::compile device=1`）；多卡是 G7，届时裁定。
- 11.1 补充：调度注入的格式与粒度"由 Tiles 设计"，尚无格式。
- 第 9 节四条"最不放心"：区域划分粒度；符号形状编译两级缓存；块级内核表达力边界（FlashAttention 结构未推演）；逐位一致默认模式的性能。
- 第 5 节审计项：矩阵乘跨块 k 顺序与尾块排除；`sum_to` 与 `sum_axis` 累加类型差异。

tiles-targets：
- 公开签名与实现仍在进行，目标描述符与可执行资源类型的签名待设计。

cpp-standalone：
- Q1（故障报告是否逐字节相同）、Q2（递归计数代价）按"建议甲"已做，仍标"要负责人确认"。
- `c64`/`c128` 作张量元素：签名与存储层不一致，归作者裁。
- 第 14 节：`CAMEL_ERROR_FORMAT=json` 未覆盖；Windows 实测；执行序与 `std::fvm` 一致的前提。

---

## 汇总（表内共 115 行，按行首现状词计）

已实现 60，部分实现 23，未实现 17，与规定相反 4，有两套 2，未核 9。

---

# 审计 D 组：cli / stdlib / testing / showcase / public-repo，加 docs/cli.md 与 docs/roadmap.cn.md

审计树：`audit-tree`（git worktree）。只读，没有构建、没有运行 camel。"论文"一列只对 `Camel-Archive/CC2027/paper` 与 `ECOOP2027` 的 .tex 做了 grep。本组文档绝大多数不是论文陈述的对象，凡写"否"即 grep 无命中。

## 本组最要紧的差距（按严重度）

1. **与规定相反：压力测试被每日整树读到。** `docs/design/testing/README.cn.md` 第四类规定"任何自动读数都不跑它：合并、晋级、构建机的每日整树…都不含它"，`docs/test-plans.md:64-69` 也这样写。代码是 `test/tools/plan-kinds.mjs:43` 的 `WHOLE_TREE_EXCLUDED_KINDS = ['perf']`，同文件 38-42 行的注释说"stress is read"。提交 `792ef48f5c`（12-01，"plan-kinds: the whole tree reads the stress plans"）有意改成这样，与设计文档和 test-plans.md 都相反。7 个 stress 计划（含 gc_soak、176 个 GC 压力用例）因此进了构建机的每日整树。
2. **与规定相反：诊断开关不止 `CAMEL_PROFILE` 一个，附加开销在 Release 里仍在。**
   - 运行期开关在热路径上：`std::profile block_trace` 在分配路径做 `traceBlocks()`（`src/kernel/core/mm/block.cpp:53,103,110`）；`variant_trace` 在回收器搬动值时读 `variantTrace()`（`src/kernel/core/rtdata/variant.cpp:38-39`，注释写"a run that does not ask pays one load"）。二者都不在 `if constexpr (kProfile)` 后面。`kProfile` 只出现在 9 个文件里（`grep -rln kProfile src`）。
   - 第二个编译期开关：`NDEBUG`。`src/` 里有 80 处 `#if(n)def NDEBUG`，其中旧的 `-P/--profile` 剖析器整个在 `#ifndef NDEBUG` 里（`src/stdlib/std/builtin/modules/profiler.h:8`、`operators/profiler.cpp:14`、`std/fvm/gotovm.cpp:79`）。
   - 运行期选项开关另有 `--trace`（`config.cpp:801`，`core/trace.h` 的 `traceEnabled`）、`--commit-check`、`--reuse`、`--gc-check`、`--gc-stress`。
   - 环境变量里仍有诊断开关：`CAMEL_TIME_PHASES`（`kernel/utils/phase_timer.cpp:219`）、`CAMEL_STARTUP_PROFILE`（`config.cpp:765`）、`CAMEL_CPU_REPORT_FD`（`cpu_report.cpp:49`）、`CAMEL_ERROR_FORMAT`（`config.cpp:470`）、`CAMEL_TIME`（`standalone/core.h:242`）。`test/tools/check-env-switches.mjs` 的账本只管 `src/` 引擎目录，`src/tools/` 下的几条不在它的扫描里。
3. **与规定相反：`docs/cli.md` 仍把已删的旧写法当作现行。** 代码已删 `-E`、`--error-format`、`--output-format`、`check -O`、`-N`、`--max-warning`、`-n`、`-d`、`-a`、`-z`、`--explain`，并有 `test/plans/feat/tools/cli_removed_options.plan.toml` 锁住"未知选项"。`docs/cli.md` 第 79、82、83、93、130、636-639、651-652、731-749 行仍写它们；全文没有一处 `--diag-format`。cli.cn.md 同样。
4. **与规定相反：cli.md 第 427 行写"The recording is always compiled in and costs one flag check where it is off"。** 实际是只有 profile 构建才有（`camel/profile/build_mode.h`、`profile.cpp:530-545`）。cli.md 第 614 行写出生空间 4 MB，同文件第 59 行与代码（`mm.h:115`）都是 64 MB。
5. **未实现：CLI 设计稿的 13 项收拢还没做。** `--input`、`--passes`、`-o/--output`（应为 `--result`）、`-P/--profile`、`--profile-mode`、`--timeit`（应为 `camel bench`，子命令表里没有 `bench`）、`--max-macro-depth/--max-macro-rounds`（`std::macro` 只有 `report` 一个参数，`std.cml:22-30`）、`check -i/-s/-c/-e/-o`、`inspect --tok/--gir/--tns/--instances/--facts/--tags/--copies/--gen` 全在（`config.cpp:819-993`）。`-S/--scheduler` 更糟：选项仍被接受，变量 `schedular` 全仓无人读取（`grep -rn schedular src` 只有声明 `config.cpp:352` 与选项 `:822`），写了没有效果。
6. **与规定相反：同一单字母在不同子命令里意思不同。** `-t` 在运行里是线程数（`config.cpp:823`），在 `inspect` 里是 tokens（`:938`）；`-s` 在 `check` 里是 syntax-only（`:924`），在 `inspect` 里是 CST（`:939`）；`-c` 在 `check` 里是 config（`:927`），在 `inspect` 里是 GCT（`:941`）；`-o` 在运行里是结果文件，在 `check` 里是报告文件。设计稿"单字母一览"只留 `-h -V -v -l -I -L -t`。
7. **有两套：`--lowering legacy|ssa` 与 `--comprehension calls|each`。** `config.h:24` 默认 `SsaLowering::Legacy`，`config.cpp:798-803`、`:836-839` 两个全局选项只为两套降级的对照而存在。这两个选项不属于设计稿"全局选项只留进程级的事"。
8. **有两套性能闸门，且设计里的那套还没有基线。** 旧的绝对时间闸门 `scripts/perf-gate.mjs` + `test/perf-baseline.json`（10-22 写入，按 CPU 时间或墙钟判）仍在；新的比值闸门 `scripts/perf-run.mjs` 已写好，但 `test/selection/perf-ratios.json` 不存在，两个阈值还是占位的 1.5 与 0.2（`perf-run.mjs:44`）。设计明确"性能不按绝对时间判"。
9. **标准库离设计稿 §3 布局还差一大截。**
   - 前奏有 62 个导出名（`prelude.cml`，257 个声明），设计只有约 16 个名字。
   - 前奏里的 `assert` 全仓没有声明。
   - `statistics` 没改成 `stats`（`statistics.cml`，16 处 import）。
   - `tensor_definitions.cml` 没并入 `tensor`。
   - `this`、`sim`、`para` 没移出标准库（`src/stdlib/{this,sim,para}`）。
   - `perf` 没改成 `bench`（`perf.cml`；`time.cml:39` 的注释却已写 `bench`）。
   - 无 `net`、`http`、`log`、`csv`、`compress`、`data`、`arrow`。
   - §5 的 13 个官方扩展库一个都没有。
   - 6 个模块的计算型签名仍是"不参与编译的参考文件"（`tensor/signatures/tensor.cml:6-8`，共 996 行），与"签名文件参与编译"相反。
10. **公开仓库设计稿：文档重组完全没做，历史规则被违反。**
    - `docs/book`、`docs/internals`、`docs/design.md`、`docs/install.md`、`docs/README.md` 都不存在；`docs/technical/` 仍有 58 个编号文档。
    - 根目录仍有 `agents/`、`AGENTS.md`、`assets/`、`.vscode/`（3 个文件在库里）、`showcase/`、`test/`（设计是 `tests/`）。
    - `benchmarks/` 仍有 16 个 e*/d* 评估脚本（设计 I1 要求移入 `internal/`）。
    - 最近 300 个提交里只有 16 个是 Conventional Commits，主题有 "Items: …"、"Merge lane/… into integration"。
11. **旗舰示例的规则缺口 + 示例 README §6 过时。**
    - `rules::accuracy` 的稳定 softmax 被 `check` 有意拒绝（`rules.cml:286-289`），softplus 没有。
    - `rules::fusion` 只有 sigmoid 一条（`rules.cml:389`），QKV 多根融合、softmax 融合组都没有（`rules.cml:325-329` 自己列了缺口）。
    - 杀死搜索（§5）没做。
    - showcase README §6 仍写 `blocks: (Block, Block)` 元组与"没有 rules::accuracy/fusion"，代码已是 `blocks: Block[]` 加 `loop`（`train_step.cml:72,112`）并有 `accuracy_laws`、`fusion_laws`（`rules.cml:385,389`）。
12. **roadmap.cn.md 有三处陈述与代码不符。**
    - 第 25 行说 `onnx::model/run/save` "今天未实现"；实际已实现（`onnx.cml:81,99,118`，`onnx/module.cpp:693-694`，`test/cases/modules/onnx/cc/model_and_run.cml`），**CC 稿已经把它当作现有功能陈述**（`CC2027/paper/sections/04-implementation.tex:64`、`05-libraries.tex:36`）。
    - 第 108 行说"`grad = vjp(first_with_as_param(f))` 及旧 with 提升路径删除"；`vjp.cml:8,199,219,241` 仍这样定义 `grad`，全仓 `first_with_as_param` 有 56 处引用。
    - 第 67 行引用的 `internal/archive/batches-2026-10-31-72h.cn.md` 不存在，该文件现在在 `docs/design/program-transforms/`。

---

## 一、docs/design/cli/README.cn.md

| 规定 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|
| C1 §初心1 只属于一个遍的设置是那个遍的参数 | 部分实现 | `std::macro` 只有 `report`（`std.cml:22-30`），宏深度/轮数仍是全局选项（`config.cpp:827,829`）；`--profile-mode`、`--timeit`、`--dump-after-each-pass` 仍是全局 | 宏两项没挪进遍参数 | 否 | `config.cpp`、`std.cml`、宏求值器读取处；不动后端 |
| C2 §逐项 位置参数/`--input` 只留位置参数 | 未实现 | `config.cpp:884` 仍有 `--input`，`:1236` 仍解析 `inputFile` | 删 `--input` | 否 | 仅 config.cpp；docs/cli.md 与若干脚本要同改 |
| C3 `--arg` 保留 | 已实现 | `config.cpp:889` | 无 | 否 | — |
| C4 `-o/--output` 改 `--result`，`-o` 让给 camel-cpp | 未实现 | `config.cpp:892` 仍是 `-o, --output`；全仓无 `--result` | 改名 | 否 | config.cpp、main.cpp、测试用例的命令行 |
| C5 `--passes` 删 | 未实现 | `config.cpp:879` 选项在，`:1241-1243` 仍解析；cli.md:42 仍文档化 | 删选项 | 否 | 同上；`pass_params.plan.toml:425` 的用例用它 |
| C6 `-S/--scheduler` 删 | 与规定相反 | `config.cpp:822` 仍接受；变量 `schedular`（`:352`）全仓无读取 → 写了没效果 | 不只没删，还是个死选项 | 否 | 一行 |
| C7 `--max-macro-depth/--max-macro-rounds` → `std::macro max_depth= max_rounds=` | 未实现 | `config.cpp:827,829`；`std.cml:22-30` 的 `macro` 只有 `report` | 迁参数 | 否 | config.cpp、`std.cml`、`camel/execute/limits.h`、宏求值器 |
| C8 `-P/--profile`、`--profile-mode` 删 | 未实现 | `config.cpp:819,872`；`main.cpp:843,1050`；旧剖析器在 `#ifndef NDEBUG`（`profiler.h:8`） | 旧剖析器整套仍在，与 `std::profile` 并存 | 否 | `src/tools/profiler/`、`builtin/modules/profiler.*`、`operators/profiler.cpp`、main.cpp |
| C9 `--timeit` → `camel bench <文件> <遍> --runs N` | 未实现 | `config.cpp:882,1245`；子命令表（`:1017-1039`）只有 docs/about/zen/explain/check/inspect，无 `bench`；`timeit.cpp` 721 行 | 没有 `bench` 子命令 | 否 | `timeit.cpp`、config.cpp、main.cpp |
| C10 `--dump-after-each-pass`、`--time-phases` 保留 | 已实现 | `config.cpp:886`；`main.cpp:1174-1177` | 无 | 否 | — |
| C11 每个调度遍只留一个名字 | 已实现 | `std.cml:262 nvm`、`:279 fvm`、`:186 jit`、`:335 prl`、`:460 run`；`std::taskflow` 在 src 里无（仅 `taskflow.cpp:2717` 的内部站点名） | 无 | 否（CC 图里用 `std::fvm/jit/run`，写法一致） | — |
| C12 `std::run` 指向 `passes.run`（默认 `std::fvm`） | 已实现 | `std.cml:456-460` 注释与声明；cli.md:182 | 未读 opencmlrc 解析代码，只核声明 | CC fig-teaser.tex:11 使用 `std::run` | — |
| C13 `-l -v… --log-preset --log-include` 保留 | 已实现 | `config.cpp:788-796` | 无 | 否 | — |
| C14 `--diag-format <text\|short\|json>` 各子命令同名 | 已实现 | `config.cpp:809`，`diagOps` 同时放进 run（`:878`）、check（`:926`）、inspect（`:995`）；`cli_removed_options` 锁住旧名 | 无 | 否 | — |
| C15 `--color --max-errors -W…` 保留 | 已实现 | `config.cpp:811-813`，`takeWarningArguments` | 无 | 否 | — |
| C16 `-N/--max-warning` → `--max-warnings` | 已实现 | `config.cpp:815`；`removed.max_warning`、`removed.short_max_warning` | 无 | 否 | — |
| C17 `--gc kind=…,nursery_mb=…,graph_mb=…` 一组键值 | 已实现 | `config.cpp:695,840`；`removed.gc_*` 8 条 | 无 | 否 | — |
| C18 `--spaces block_mb=…,segment_kb=…,…` | 已实现 | `config.cpp:696,846` | 无 | 否 | — |
| C19 `--gc-stress --gc-check --coll --native-stack-guard` 保留 | 已实现 | `config.cpp:850-863` | 无 | 否 | — |
| C20 紧凑写法，逗号后空格被拒 | 已实现 | `cli_removed_options.plan.toml` 的 `spelling.*.refuses_space_after_comma` 4 条 | 无 | 否 | — |
| C21 `--max-recursion-depth --devices --tensor-isa -t` 与 `-I -L` 保留 | 已实现 | `config.cpp:823-824,866-869,876-877` | 无 | 否 | — |
| C22 `-n` → `--no-cache` | 已实现 | `config.cpp:875`；`removed.no_cache_short` | 无 | 否 | — |
| C23 `-d -a -z --explain` → 子命令；`-V -h` 保留 | 已实现 | `config.cpp:1017-1031`；`removed.docs_option` 等 | 无 | 否 | — |
| C24 `check -i/-s` → `check --stage lex\|syntax` | 未实现 | `config.cpp:922-925` | 改选项 | 否 | `check.cpp`、config.cpp |
| C25 `check -o` → `check --report <file>` | 未实现 | `config.cpp:930` | 改名 | 否 | 同上 |
| C26 `check -c/-e` → `--rules/--no-rules` | 未实现 | `config.cpp:927-929` | 改名 | 否 | 同上 |
| C27 `inspect tokens\|cst\|ast\|gct <文件>` 词形 | 未实现 | `config.cpp:938-947` 仍是 `-t/-s/-a/-c/-g` 与 `--tok/--cst/--ast/--gct` | 子命令词形没做 | 否 | config.cpp、main.cpp |
| C28 `inspect ops`（`--ops` 之后的拼写） | 未实现 | `config.cpp:950` 只有 `--ops` | 同上 | 否 | 同上 |
| C29 `inspect --gir/--tns/--pass-until/--instances/--facts/--tags/--copies` 删（改为遍） | 未实现 | `config.cpp:947-993` 全部在，还多出 `--fact --attrs --ties --reuse` | 一个没删 | 否 | 对应遍（`std::gir_regions` 等）已有（`std.cml:62-66`）；删选项 + 迁测试（`inspect_copies.plan.toml`、`inspect_reuse.plan.toml`） |
| C30 `inspect --gen` 删 | 未实现 | `config.cpp:992` | 删 | 否 | 一个选项 |
| C31 §单字母一览 只留 `-h -V -v -l -I -L -t`；一个名字在所有子命令里同一个意思 | 与规定相反 | `-t`：运行里线程（`config.cpp:823`）、inspect 里 tokens（`:938`）；`-s`：check 语法（`:924`）、inspect CST（`:939`）；`-c`：check config（`:927`）、inspect GCT（`:941`）；另有 `-P -S -o -i -e -a -g -p` | 同字母两义 | 否 | 随 C24-C30 一并解决 |
| C32 §初心1 全局选项只留进程级的事 | 有两套 | `--lowering legacy\|ssa`（`config.cpp:798`，默认 `Legacy`，`config.h:24`）、`--comprehension calls\|each`（`:836`）、`--commit-check`（`:832`）、`--trace`（`:801`）、`--reuse`（`:895`）是编译器行为或诊断开关，设计稿未列 | 两套降级的对照开关挂在全局选项上；旧路径是默认 | 否 | `--lowering` 用于 `test/plans/feat/compile/ssa_lowering.plan.toml` 等 3 个计划；SSA 收尾走另一张单 |

---

## 二、docs/cli.md（抽核"现状"陈述与代码是否一致）

| 陈述 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|
| L1 §Main:8,41-42 `--input`、`--passes` 可用 | 已实现（与代码一致，与设计稿 C2/C5 冲突） | `config.cpp:879,884` | 文档随 C2/C5 改 | 否 | — |
| L2 :82-83,93,130,651-652 `-E`、`--error-format`、`--output-format`、`-N/--max-warning`、`check -O` 可用 | 与规定相反（文档写着可用，代码已删） | `cli_removed_options.plan.toml` 的 `removed.error_format` 等把它们锁成"unknown option"；`config.cpp:809-815` 只有 `--diag-format`、`--max-warnings`；cli.md 与 cli.cn.md 全文 0 处 `--diag-format` | 文档停在旧拼写 | 否 | 文档一页，含示例 |
| L3 :636-639 `-d -a -z --explain` 作选项 | 与规定相反 | `removed.docs_option` 等；`config.cpp:1017-1031` 是子命令 | 同上 | 否 | 同上 |
| L4 :79 `-n, --no-cache` | 与规定相反 | `removed.no_cache_short` | 同上 | 否 | 同上 |
| L5 :740,749 例子 `camel check -s -O json src/`、`--timeit … --output-format json` | 与规定相反 | `-O`、`--output-format` 已删 | 例子会报错 | 否 | 同上 |
| L6 :427 "The recording is always compiled in and costs one flag check where it is off" | 与规定相反 | `build_mode.h`；`profile.cpp:530-545`：非 profile 构建里 `enabled()` 恒为 false，`enable()` 只说"此构建没有计数" | 文档讲的是旧设计 | 否 | 一段 |
| L7 :614 "4 MB birth space" | 与规定相反（文档自相矛盾） | 同文件 :59 与 `mm.h:115` 都是默认 64 MB | 数字过时 | 否 | 一句 |
| L8 :625 `block_trace` "nothing runs while it is off" | 部分实现 | 运行期标志在每次分配与释放读一次（`block.cpp:103,110`）；与"附加开销只在 profile 构建"不符 | 应放到 `kProfile` 后面 | 否 | `core/mm/block.cpp`、`mm.cpp`、`profile.cpp`；动内存热路径 |
| L9 :312,314 参数表 | 部分实现 | `std.cml` 里 `fvm/jit` 有 `counts: bool`，`prl` 有 `stats: bool`，表里都没有 | 表缺 2 个参数 | 否 | 文档 |
| L10 `std::opt`（`safe_fp, growth_budget=4096, constant_budget=8388608, check_screens, settle_runs=32`）、`std::jit hot_threshold=1`、递归上限 1000 | 已实现 | `std.cml:196-208,178`；`limits.h:42` | 无 | 否 | — |
| L11 :182 无遍时跑 `std::run` | 已实现 | `std.cml:456-460` | 同 C12 | CC fig-teaser | — |
| L12 :209-211 括号写法、冒号写法被拒 | 已实现 | `test/plans/feat/opt/pass_params.plan.toml:162,407,425` 是负例；未读拒绝代码 | 无 | 否 | — |
| L13 :338-340 旧名 `std::opt::fold`、`std::inline` 已删 | 已实现 | `grep` 只在注释里（`opt.cml:10`、`std.cml:354`、`tiles/region_pass.cpp:58`），无注册 | 无 | 否 | — |
| L14 :51 `--lowering legacy\|ssa` | 有两套 | `config.h:24` 默认 Legacy；`config.cpp:1221-1231`；3 个测试计划显式传 | 谁走旧路：所有不传此选项的运行（默认）；谁走新路：`ssa_lowering.plan.toml` 等 3 个计划 | 否 | 见 C32 |
| L15 :50,616 无 `CAMEL_NUM_THREADS`、`CAMEL_GC_ENABLE_YOUNG_COPYING` | 已实现 | `grep` 全 src、test/tools、scripts 无读取 | 无 | 否 | — |
| L16 :320 环境变量只剩 `CAMEL_HOME/STD_LIB/PACKAGES`、日志与诊断格式、`CAMEL_STARTUP_PROFILE` | 部分实现 | 代码还读 `CAMEL_TIME_PHASES`（`phase_timer.cpp:219`）、`CAMEL_CPU_REPORT_FD`（`cpu_report.cpp:49`）、`CAMEL_TIME`（`core.h:242`） | 清单不全；这几条与"只用一个诊断开关"相冲 | 否 | 见最要紧差距 2 |
| L17 :52,53,55 `--max-recursion-depth`、`--max-macro-depth`、`--max-macro-rounds` 存在 | 已实现（与设计稿 C7 冲突） | `config.cpp:824-829` | 随 C7 | 否 | — |

---

## 三、docs/design/stdlib/README.cn.md

| 规定 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|
| S1 §2.1 原语用 C++、组合用 Camel；按函数数 Camel 占多数 | 部分实现 | 自写脚本数 `src/stdlib/*.cml` 的 `func` 声明与是否有函数体：总 1059，有体 367；剔除内建声明文件（prelude 257/17、std 59/0、graph 78/0）后 665 对 350，约 53%（估算，非精确）。分模块：str 14/21、array 35/68、random 19/28、math 39/135、json 3/40、fs 3/16、tensor 0/32；stream 20/20、tree 8/8、optim 30/30、statistics 6/6 全 Camel | 整体刚过半，math/json/fs/tensor 仍几乎全 C++ | 否 | 逐模块；每个模块要动 `src/stdlib/<m>/`；不动执行后端 |
| S2 §2.2 一个事实只写一处；原生函数是无函数体的声明、C++ 只按名字绑定；"签名文件参与编译，不再是参考材料" | 部分实现 | 固定签名的已做到：`time/operators.cpp` 的 `getTimeOpsMap` 只有名字→内核。6 个模块（autodiff、ckpt、nn、tensor、tiles、transforms）的计算型签名仍在 `*/signatures/*.cml`，共 996 行，文件头写 "for reference only (it is not compiled)"（`tensor/signatures/tensor.cml:6-8`），事实来源是 C++ 的 resolver | 计算型签名无法在 `.cml` 里表达，只能留 C++ 并写参考页 | 否 | 6 个模块；需要语言能写这些签名（`TensorLike` 等） |
| S3 §2.3 错误约定：环境失败返回 `T!`、可能没有是 `T?` | 已实现 | `fs.cml:26-140` 全为 `T!`；`env.cml:14` `string?`；`time.cml:28` `strptime … float!` | 无 | 否 | — |
| S3b §2.3 故障种类具体，不再笼统用 `RuntimeError` | 部分实现 | `grep RuntimeError` src/stdlib C++ 74 处；`.cml` 的 `@fails fault RuntimeError`：`nn.cml:39`、`sim.cml:29,39`、`tensor.cml:75,103` | 仍有笼统种类 | 否 | 逐处改种类；不动后端 |
| S4 §2.4 一件事只在一个地方（`sleep` 一份、`sort` 唯一、`has/contains`、`min/max/sum/mean/exp` 不重复） | 部分实现 | `sleep` 只在 `process.cml:16`；排序只有 `sort`、`sort_by`（`array.cml:353,375`）；Set 只有 `contains`（`prelude.cml:1465`），Map 只有 `has`（`:1432`）；`sum/mean/min/max` 在 `array.cml:169-272`，按轴写法同名。仍重复：`tensor_definitions.cml:60` 又定义一个 `mean(x: f32[...])` | 剩 `mean` 一份重复，加 `tensor_definitions` 整体未并 | 否 | 小 |
| S5 §2.5/§3 前奏尽量小：`print println eprintln format 类型转换 len range enumerate min max abs assert error exit` | 部分实现 | `prelude.cml` 导出 62 个名字，含 `put remove merge union intersect difference join find zip filter map reduce keys values items slice concat…`；`enumerate` 在 array、`abs/min/max` 在 math、`exit` 在 process | 前奏比设计大约四倍，且名字不同 | 否 | `prelude.cml`（1510 行）；改前奏影响所有程序的名字解析与测试 |
| S5b §3 前奏含 `assert` | 未实现 | `grep -nE "func assert" src/stdlib/*.cml` 无；`test/cases` 无 `assert(` 调用 | 没有 | 否 | 新增一个函数 |
| S6 §2.6 类型对齐：`Bytes`、`Stream<T>`、`Json` | 已实现 | `fs.cml:34` 返回 `Bytes!`；`bytes.cml`；`stream.cml`；`json.cml` | 只核了声明 | 否 | — |
| S7 §2.7 标准库与语言同一版本 | 未核 | — | — | 否 | — |
| S8 §3 `map`、`set` 是模块 | 部分实现 | 无 `map.cml`、`set.cml`；`Map`/`Set` 的函数都在前奏（`prelude.cml:1432,1465`） | 没拆成模块 | 否 | 与 S5 一起做 |
| S9 §3 `random` 键式（`key split fold normal uniform randint`）与 `rng` 资源，`choice/sample/shuffle` 用 Camel | 已实现 | `random.cml` 导出 `key next_key split fold normal uniform randint choice sample shuffle permutation rand randn seed`，19/28 有体 | 资源名 `rng` 未核 | 否 | — |
| S10 §3/§4 `statistics` → `stats` | 未实现 | `statistics.cml` 仍在；16 处 `import … from statistics`（含 `perf.cml:6`） | 改名没做 | 否 | 改名 + 迁用例；不动后端 |
| S11 §3 `time`：时钟、日期时间、解析失败返回 `T!` | 已实现 | `time.cml:13-45` | 只有 4 个函数，无时长、日期时间类型（设计列的"日期时间、时长"）→ 此半部未实现 | 否 | 新增类型与函数 |
| S12 §3/§4 `re`、`csv`、`json` 三个独立顶层模块 | 部分实现 | `re.cml`（95 行）、`json.cml` 在；无 `csv` | 缺 csv | 否 | 新模块 |
| S13 §3 `hash`、`compress` | 部分实现 | `hash.cml` 在；无 `compress` | 缺 compress | 否 | 新模块 |
| S14 §3 系统层 `fs io env process` | 已实现 | 四个 `.cml` 与目录都在；`env.cml` 缺变量返回 `T?` | — | 否 | — |
| S15 §3 `net http log` | 未实现 | `src/stdlib` 下无 | 缺 | 否（io-concurrency-streams 另有设计） | 新模块；动执行后端的资源与取消 |
| S16 §3 `stream`：`Stream<T>`、窗口、按键聚合、合并、分批 | 已实现 | `stream.cml` 273 行，20/20 Camel | 窗口、合并、分批是否齐未核 | 否 | — |
| S17 §3 数值与 AI：`tensor nn optim tree autodiff onnx tiles python pyplot` | 已实现 | 各 `.cml` 与目录都在；`optim.cml` 的 `init/update/sgd/adam/adamw/constant/cosine_decay/linear_decay` 30/30 Camel | `data`、`arrow` 缺（S19） | CC 提到 `onnx::*` | — |
| S18 §3 `tensor_definitions` 并入 `tensor` | 未实现 | `tensor_definitions.cml` 72 行仍在；2 处 import | 并入没做 | 否 | 小 |
| S19 §3 `data`（数据集、加载、批、预取）、`arrow` | 未实现 | `src/stdlib` 下无 | 缺 | 否 | 新模块 |
| S20 §3 工具：`bench`（原 `perf`、`sim`）；`this`、`para::rendezvous` 移入测试设施 | 未实现 | `perf.cml` 仍叫 `perf`（`examples/perf/fibs.cml:1` 等 import）；`src/stdlib/{this,sim,para}` 仍是标准库目录；`time.cml:39` 的注释却写"module `bench`" | 没改名、没移出 | 否 | 改名 + 移动；影响安装布局与用例 |
| S21 §1 残留 `io` 是空壳 | 已实现 | `io.cml` 46 行有 `input has_input get_chars get_char clear_input_buffer set_terminal_raw_mode` | `stdin` 作为流是否有未核 | 否 | — |
| S22 §1 `sleep` 在全局与 `process` 各一份 | 已实现 | `grep` 只剩 `process.cml:16` | 无 | 否 | — |
| S23 §5 官方扩展库 13 个（`datasets data optim safetensors cli config progress monitor plot image tokenizers frame ml audio sql`，除 `optim`） | 未实现 | 本树内无对应目录、无 `.cml`（`optim` 在标准库里） | 全缺（是否在别的仓库未核） | 否 | 每个库一个新仓库或新模块 |
| S24 §5.1 表格列结构：`Frame<行类型>`、`schema_of<'x.csv'>`、`read_csv<Sale>`、`Table!` | 未实现 | `grep schema_of read_csv Frame<` 在 src、测试用例里无相关声明 | 缺 | 否 | 依赖类型函数读文件、`frame` 库 |
| S25 §3 资源名用 3.3 的标准名（`stdout stderr stdin fs clock env net rng process`） | 未核 | — | — | 否 | — |

---

## 四、docs/design/testing/README.cn.md

| 规定 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|
| T1 §构成 三类分开放：`feat/`、`regress/`、`perf/` | 已实现 | `test/plans/{feat,regress,perf,stress}`；`test/tools/plan-kinds.mjs:18,40` | 无 | 否 | — |
| T2 §构成 回归放 `regress/**`，按出事的部件分目录 | 部分实现 | `regress/` 只有一个计划文件（`nested_loop_stale_read.plan.toml`）；设计自己把迁移放在"CC 截稿之后" | 钉缺陷的用例还散在 feat | 否 | 按目录分批迁；动覆盖表与选择规则 |
| T3 §第四类 压力测试放 `stress/`，任何自动读数都不跑：合并、晋级、构建机每日整树、工作站测量线都不含，改动也选不中 | 与规定相反（改动选择一半对、整树一半错） | `plan-kinds.mjs:38-43`：`WHOLE_TREE_EXCLUDED_KINDS = ['perf']`，注释说"stress is read"；`run-tests.mjs:1133-1138` 注释却写"performance and stress ones"；提交 `792ef48f5c`；`docs/test-plans.md:64-69` 说排除 stress。`plan-selection.json` 说 perf/stress 都不可选，这一半符合 | 整树枚举含 stress：每日整树读 7 个压力计划；代码、test-plans.md、设计三者不一致 | 否 | 改一行常量 + 改注释 + 对账；不动后端 |
| T4 §三条规则 判定里有时间的就是性能测试（`cpu_budget_ms`、`kind="benchmark"`） | 已实现 | `plan-kinds.mjs:78-86` `timeVerdictFields` 做检查；`grep ^cpu_budget_ms test/plans` 只在 `perf/` 出现（`feat/step_counts` 与 `stress/mm/gc_collections` 仅注释里提到） | 无 | 否 | — |
| T5 §三条规则 构建机读数不含 `perf/` | 已实现 | `run-tests.mjs:1133-1142` `plansOfTarget` 在整树时过滤 perf | 无 | 否 | — |
| T6 §三条规则 回归描述写缺陷本身，不写派工号、日期、车道名 | 已实现 | `regress/nested_loop_stale_read.plan.toml:5` 描述写现象与正确行为 | 只一条，核了这一条 | 否 | — |
| T7 §性能怎么判 闸门按比值：基准程序固定、一轮首尾各量一次、差太大记"不可比" | 部分实现 | `scripts/perf-run.mjs`、`scripts/lib/perf-ratio.mjs`、`test/tools/perf-ratio/anchor.c` 都在；基线表 `test/selection/perf-ratios.json` 不存在；阈值占位（`perf-run.mjs:44`） | 机制有、数据没有（等工作站） | 否 | 工作站测量；不动代码 |
| T8 §性能怎么判 论文里的数在工作站上绑核量 | 未核 | 流程，无代码可核 | — | 否 | — |
| T9 §性能怎么判 确定性计数归功能或回归，构建机判 | 已实现 | `test/plans/feat/step_counts.plan.toml`、`feat/reduce_layout_counts.plan.toml`（与 `perf/` 下的计时一半成对） | 无 | 否 | — |
| T10 §与其他部分 选择规则：`perf/**` 不可被改动选中，`regress/**` 与 `feat/**` 同样选 | 已实现 | `plan-selection.json` 说明；`plan-kinds.mjs:35` `MIRRORED_KINDS = ['feat','regress']` | 无 | 否 | — |
| T11 §与其他部分 令牌池不必为性能留位置 | 未核 | 令牌池在 `internal/collab` | — | 否 | — |
| T12 §落地1 构建机每日全量去掉 `perf/`；功能计划里 `cpu_budget_ms` 一类不再判红 | 已实现 | 同 T5；同 T4 | 无 | 否 | — |
| T13 §落地2 CC 截稿后把功能计划里按耗时判红的整条移进 `perf/`、钉缺陷的用例移进 `regress/` | 未实现 | `regress/` 仅 1 个计划；排期在截稿后 | 按排期未到 | 否 | 按目录分批；动覆盖表、选择规则、`moved-entries.json` |
| T14 §性能怎么判 性能不按绝对时间判 | 有两套 | 旧：`scripts/perf-gate.mjs` + `test/perf-baseline.json`（10-22 写入，按 CPU 时间或墙钟判，文件头自称"manual entry point"）；新：`perf-run.mjs`。`perf-gate.mjs` 无人调用（`grep` package.json、scripts、run-tests 无引用） | 旧闸门未删；谁还走旧路：无自动调用，但仍留在 `scripts/`，`test/perf-baseline.json` 仍受 `coverage-table.mjs:220` 白名单保护 | 否 | 2 个文件；删不动后端 |
| T15 §构成末 层级（fast slow milestone debug）与三类正交 | 已实现 | `run-tests.mjs` 的 `TIERS` 另含 `all`（AGENTS.md 已写五个） | 无 | 否 | — |

### 4b. docs/design/testing/ratio-gate-experiment.cn.md 与 stable-performance-metrics.cn.md

| 规定 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|
| P1 ratio §构成 基准程序 `test/tools/perf-ratio/anchor.c`，固定、纯计算（约 0.3s） | 已实现 | `anchor.c:1-20`（文件头说明与设计一致） | 无 | 否 | — |
| P2 ratio §一轮读数 `perf-run.mjs`：首尾基准、`--anchor-runs 5`、退出码 0/1/3/2、`--update-baseline` | 已实现 | `perf-run.mjs:17-37` 头注释与 `parseArgs`；没有运行 | 未执行验证 | 否 | — |
| P3 ratio §构成 算术在 `scripts/lib/perf-ratio.mjs`，检查在 `test/tools/perf-ratio.test.mjs` | 已实现 | 两个文件都在 | 无 | 否 | — |
| P4 ratio §基线比值表 `test/selection/perf-ratios.json`（工作站量出后提交） | 未实现 | `ls test/selection` 只有 `coverage-table.json`、`moved-entries.json` | 文件不存在；`perf-run.mjs:41` 的默认路径指向它 | 否 | 工作站测量后生成 |
| P5 ratio §构成 稳定性实验 `test/tools/perf-ratio/ratio-experiment.mjs` | 已实现 | 文件在，同目录有 `mixsum.cml` | 无 | 否 | — |
| P6 ratio §怎么算两个阈值：比值阈值、首尾允许差由实验定，写进表的 `limits` | 未实现 | `perf-run.mjs:44` `DEFAULT_LIMITS = {ratio:1.5, anchorDrift:0.2}`，注释"Placeholders until the experiment…" | 实验没做 | 否 | 工作站 |
| P7 stable §现状 `std::fvm stats=<文件>` 的 `executed/ops/pc` | 已实现 | `std/fvm/fastvm_stats.cpp:7-13` | 无 | 否 | — |
| P8 stable §现状 `std::profile gc_stats=1`、`std::stats` 的 `GRAPH_STATS` | 已实现 | `std.cml` 的 `profile` 参数；`std.cml:92` `stats` | 无 | 否 | — |
| P9 stable §第一层 计数基线进仓库、精确相等 | 部分实现 | `feat/step_counts`、`feat/reduce_layout_counts` 已做；设计自己列的缺口"提交检查步数、收敛轮数没有统一读出口"仍在 | 覆盖不全 | 否 | 新增一个与 `stats=` 同形的计数输出 |
| P10 stable §对现有计划的影响 `gc_collections` 的 36 条时间界留在 `perf/mm/gc_collections` | 已实现 | `test/plans/perf/mm/gc_collections.plan.toml` 在 | 无 | 否 | — |
| P11 stable §对现有计划的影响 `cpu_budget_ms` 只在 `perf/` 出现 | 已实现 | 见 T4 | 无 | 否 | — |
| P12 stable §实测 `test/tools/metric-spread.mjs` | 已实现 | 文件在 | 无 | 否 | — |
| P13 stable §待定/第一层 受调度影响的计数只在单线程后端读 | 未核 | 需多核 20 次连跑 | — | 否 | — |
| P14 stable §需要工作站做的测量 指令数、`perf_event_paranoid` | 未核 | 设计自己标为待核实 | — | 否 | — |
| P15 CC 稿的每个时间数字出自工作站读数 | 未核 | 稿件侧要求；我只 grep 到本组文档无对应论文陈述 | — | 否 | — |

---

## 五、docs/design/showcase/README.cn.md 与 naive-in-expert-out.cn.md

| 规定 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|
| W1 README §1 每个示例同时给出 Camel 实现、对照实现、结果一致、度量 | 部分实现 | `showcase/` 8 个目录里 c1、c2、c3、c6、d4、d5 有 `baseline/` 与 `compare.py`；`i2-diffusion-step`、`s1-stream-fib` 没有 `baseline/`（只有 `step.cml`、`fib.cml`） | 两个示例无对照 | 否 | 各补一个 PyTorch 对照 |
| W2 README §2 示例清单：C1-C6、D1-D10、I1-I4 | 部分实现 | 有 C1、C2、C6、D4、D5；`c3-char-transformer`（不是 CNN/ResNet）；`i2-diffusion-step`（只是单步）；多出 `s1-stream-fib`。无 C3(CNN)、C4、C5、D1、D2、D3、D6、D7、D8、D9、D10、I1、I3、I4 | 20 项只有约 6 项 | 否 | 每项一个目录；D1-D3、D7 依赖循环求导；GPU 项依赖 Tiles |
| W3 README §4 放顶层 `showcase/`，每例一个目录含 `baseline/`、数据脚本、`README.cn.md` | 部分实现 | 8 个目录都有 `README.cn.md`；旗舰示例却在 `examples/models/naive-in-expert-out/`（README §6 自己写了这个位置），与 public-repo §2 "showcase/ → examples/models/" 一致 | 两处并存：`showcase/` 与 `examples/models/` | 否 | 目录合并；牵动测试计划里的路径 |
| W4 README §4 每例小规模配置进 `slow` 层 | 已实现 | `test/plans/perf/showcase_{c1,c2,c3,c6,d4,d5}.plan.toml`（`tier = "milestone"`）；`feat/showcase_{d4,i2,s1,s2}.plan.toml` | 无 | 否 | — |
| W5 README §4 结果表格由脚本生成，不手工抄数字 | 未核 | — | — | 否 | — |
| W6a README §5 第一批 C1、C2、C6、D4、D5 | 已实现 | `showcase/c1-… c2-… c6-… d4-… d5-…` | 无 | 否 | — |
| W6b README §5 第二批 C4、D1、D2、D3、D7 | 未实现 | 无目录 | 依赖循环求导 | 否 | 见 W2 |
| W7 README §6 今天能跑：`train_step.cml`、`torch_impl.py`、`measure.py`、`accuracy.py/.cml` | 已实现 | `examples/models/naive-in-expert-out/` 下都在 | 数字未核 | 否 | — |
| W8 README §6 线程数由 `-t` 给出，`CAMEL_NUM_THREADS` 已不再读取 | 已实现 | `grep -rn CAMEL_NUM_THREADS src scripts test/tools` 无；只在 `measure.py:37,125` 与示例 README 的说明里 | 无 | 否 | — |
| W9 README §6 "块只是元组，不是 `Block[]`"，`blocks: (Block, Block)`，静态循环 | 与规定相反（文档过时） | `train_step.cml:72` `blocks: Block[]`；`:112` `loop h = x for b in m.blocks do block_forward(b, h)`，注释"no block is named in this function" | §6 这一条已被代码超过 | 否 | 改文档一段 |
| W10 README §6 "没有 `rules::accuracy`、`rules::fusion` 的规则流水线" | 与规定相反（文档过时） | `rules.cml:17` `f->accuracy`、`f->fusion`；`:385` `accuracy_laws`；`:389` `fusion_laws` | 库已存在，但内容见 W11/W12 | 否 | 改文档 |
| W11 naive §3 `rules::accuracy`：`exp(s)/sum(exp(s))` → 稳定 softmax；`log(softmax)` → `log_softmax`；`log(1+x)` → `log1p`；`log(1+exp(x))` → softplus | 部分实现 | 有 `array_log_softmax_of_softmax`（`rules.cml:298`）、`float_log1p`（`:309`）、`float_expm1`（`:318`，设计外）；稳定 softmax 被 `check` 有意拒绝（`:286-289`，用例 `check_rejected_softmax.cml`）；softplus 没有 | 4 条里 2 条在、1 条被证伪、1 条缺 | 否 | 规则库；不动后端 |
| W12 naive §3 `rules::fusion`：`(x@wq, x@wk, x@wv)` → 一次 `x@concat(...)`；缩放折进权重；softmax 与前后逐元素运算成一个融合组 | 部分实现 | 只有 `array_sigmoid_chain`（`rules.cml:389`）；`:325-329` 注释自己写明 QKV 多根融合、融合 logsumexp、融合区域标注、FMA 都是引擎缺口 | 三条里 0 条 | 否 | 需要规则引擎多根模式（rewrite 设计 3） |
| W13 naive §3 `rules::algebra` | 已实现 | `rules.cml` 的 `algebra`；`simplify`（`:394-399`） | 无 | CC 稿陈述规则库（未逐句核） | — |
| W14 naive §3 抽取：GPU 上用 Tiles 的代价模型 | 未核 | — | — | 否 | — |
| W15 naive §1 每处改写可解释：`explain` 给出改写链 | 部分实现 | `rewrite.cml:10-11` 有 `explain`、`explain_all`、`why_not`；README §6 自称"依赖规则语言第二版"；未核 `train_step` 上的输出 | 示例 README 里没有 explain 输出（设计要求原样附上） | 否 | 示例侧 |
| W16 naive §5 先做杀死搜索（Inductor、XLA、JAX、TVM、Herbie） | 未实现 | README §6 末尾自己写"PyTorch 侧没有做…'杀死搜索'…因此'别人做不到'这一句还不能写" | 没做 | 否 | 调研 + 实测 |
| W17 naive §6 交付：README 含结果表、`explain` 输出、杀死搜索结论；规则集进标准库经 `check` | 部分实现 | 结果表在；explain、杀死搜索缺；规则集进了 `rules.cml`（部分） | 缺两项 | 否 | 同 W15、W16 |
| W18 README §6 测得数字（2.091 ms/步等） | 未核 | 没有运行 | — | 否 | — |

---

## 六、docs/design/public-repo/README.cn.md

| 规定 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|
| U1 §1 内部协作集中在 `internal/` | 已实现 | `internal/` 2227 个文件，含 collab、plans、reviews、questions | 但 `AGENTS.md`、`agents/` 仍在根（见 U4） | 否 | — |
| U2 §1 公开时新建仓库，第一个提交是清理后的树 | 未实现 | 时点未到，无生成快照的脚本被我找到 | — | 否 | 公开时做 |
| U3 §2 目标目录：根只留 README/LICENSE/…、`include/camel/ stdlib/<m>/ tools/ bindings/python/ editors/vscode/ examples/ tests/ benchmarks/ docs/ internal/` | 部分实现 | 根有 `agents assets benchmarks bindings→(src/bindings) cmake docs docsgen examples internal packaging promo scripts showcase src test third_party`；头文件在 `src/kernel/include/camel`，工具在 `src/tools`，标准库在 `src/stdlib`；`test/` 不是 `tests/`；`editors/vscode/` 不在树内 | 布局走了另一套（`src/{kernel,parse,compile,stdlib,tools,bindings}`） | 否 | 大 |
| U4 §2 删除或移走：`hello.cml export_matrix.* logo.png changes.log .vscode/ AGENTS.md agents/ ROADMAP.md`，`assets/` 移入 `docs/assets/` | 部分实现 | 已无 `hello.cml`、`export_matrix.*`、根 `logo.png`、`changes.log`、`ROADMAP.md`；仍有 `.vscode/`（`git ls-files .vscode` 3 个文件）、`AGENTS.md`、`agents/`（6 个文件）、根 `assets/`（10 个文件） | 4 项没动 | 否 | 小；`AGENTS.md` 是施工约定的入口，移走要改引用 |
| U5 §3 一个标准库模块一个目录，`modules/<m>/` 与 `stdlib/<m>.cml` 合并 | 部分实现 | C++ 在 `src/stdlib/<m>/`；`.cml` 声明仍在 `src/stdlib/<m>.cml`（顶层 38 个）旁边，没进目录 | 声明与实现不在一起 | 否 | 38 个模块；动 CMake 与安装布局（`scripts/collect-out.js:580-604` 专门处理） |
| U6 §3 `src/` 按层 `parse → compile → passes → runtime/execute → core`，依赖只向下 | 部分实现 | `src/` 是 `parse compile kernel stdlib tools bindings`；映射表由施工方给，设计允许 | 与设计稿的层名不同；"引用检查转硬门槛"仍在 roadmap 待办（roadmap.cn.md:16） | 否 | 已做过一次布局迁移 |
| U7 §3 文件与目录名统一小写下划线 | 未核 | — | — | 否 | — |
| U8 §4 文档结构：`README.md install.md book/ reference/ internals/ design.md`，英文为主、`*.zh-CN.md` 译本 | 未实现 | `docs/book`、`docs/internals`、`docs/design.md`、`docs/install.md`、`docs/README.md` 都不存在；有 `docs/README.cn.md`、`setup.cn.md/en.md`、`*.cn.md`；`docs/reference/` 只有 `camel-for-ai*.md` 三个 | 整个重组没做 | 否 | 大（约 50 篇编号文档） |
| U9 §4 `reference/camel-for-ai.md`，根 `llms.txt` 指向它；诊断目录与签名各成一个文件 | 已实现 | `docs/reference/camel-for-ai.md`、`camel-for-ai-diagnostics.md`、`camel-for-ai-stdlib-signatures.md`；根 `llms.txt`；`scripts/camel-for-ai.mjs` 生成 | 无 | 否 | — |
| U10 §4 编号文档全部改写进 `internals/` 与 `reference/` | 未实现 | `docs/technical/` 58 个 `NN_*.md`、`docs/language/` 15 个编号文档仍在 | 未改写 | 否 | 同 U8 |
| U11 §4.5 文件头统一两行 SPDX，不带 Author/Created | 已实现 | `grep -rL "SPDX-License-Identifier: MIT" src --include=*.cpp *.h *.cml` 为 0；`grep -rlE "Author|Created|Updated|Supported by"` 为 0；`scripts/check.js:13`、`scripts/gates.mjs:117` 接了 `headers.mjs --check` | 无 | 否 | — |
| U12 §5 提交信息 Conventional Commits，不写任务编号、"交接""评审"等协作措辞 | 与规定相反 | 最近 300 个提交里只有 16 个符合 `type(scope):`；最近 40 个提交主题有 `Items: open the N4 library chain item`、`Merge lane/profile-counts-19 into integration`、`Bring the decision-maker's plans and collaboration page into integration` | 没有按约定写 | 否 | 公开前是否要改写历史由 §1 的"干净快照"解决 |
| U13 §5 代码与文档不出现任务编号、"施工方/协调者"、机器路径 | 部分实现 | `src` 8 个文件含 `D-MMDD-NNN`、`H` 加数字或 `(C24, AD/H1)` 之类（例 `core/derivative.cpp:58`、`include/camel/core/derivative.h:290,298`）；`scripts` 8 个、`docs`（不含 design/）约 19 个、`test/plans` 4 个；`docs/design/gpu/plan-modules.cn.md:184` 与 `architecture/layout-map.cn.md:240,243` 含 `D:\…` 路径 | 没清 | 否 | I6 的一次性扫描；小 |
| U14 §5 分支 `main` 与 `develop` | 未核 | — | — | 否 | — |
| U15 §2 `CHANGELOG.md`（Keep a Changelog 格式） | 部分实现 | `CHANGELOG.md` 在；条目是 `[0.2.49]` 加中文长段落的 `Changes:`，没有 Added/Changed/Fixed 分节 | 格式不是 Keep a Changelog | 否 | 小 |
| U16 §6 I1 评估脚本与 `exemplars/` 移入 `internal/`：`benchmarks/` 中的 e*/d* | 部分实现 | `internal/exemplars/` 在；`benchmarks/` 仍有 16 个 `e*`/`d*` 条目（`e10_first.cml`、`e12tvm`、`e13`、`e14dyn`、`d13_train_eval.py` 等），`git ls-files benchmarks` 369 个文件 | 评估脚本没移 | 否 | 目录搬迁 |
| U17 §4 公开的设计取舍页 `docs/design.md` | 未实现 | 文件不存在（设计稿自己在 §4 末说"现在还不存在"） | 缺 | 否 | 新写 |
| U18 §2 `editors/vscode/` | 未实现 | 树内无；`test/tools/have-editors-tree.mjs` 在探测它是否存在 | 缺 | 否 | 另一个仓库或新目录 |
| U19 §2 `bindings/python/` | 已实现（位置不同） | `src/bindings/python/` | 路径是 `src/bindings` 而非根下 | 否 | — |
| U20 §2 `examples/models/` 旗舰模型 | 已实现 | `examples/models/naive-in-expert-out/` | 只有一个；`showcase/` 另存 | 否 | — |
| U21 §4.5 `scripts/headers.mjs --fix/--check` | 已实现 | `scripts/headers.mjs`；`scripts/check.js:10-41` | 无 | 否 | — |

---

## 七、docs/roadmap.cn.md（以"已实现/已完成"陈述的条目）

| 陈述 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|
| R1 :25 `onnx::model`、`onnx::run`、`onnx::save` "今天未实现，`export_model` 之外都是目标" | 与规定相反（陈述过时） | `onnx.cml:99 model`、`:118-119 run`（`with <model: Model<F>>`，`args: A`，与文中设计逐字一致）、`:81 save`；`onnx/module.cpp:693-694` 注册 `run`、`model`；`test/cases/modules/onnx/cc/model_and_run.cml`、`save_matches_export.cml`、`trained_mlp.cml` | 已实现，文字没改 | **CC 稿已陈述为现有功能**：`CC2027/paper/sections/04-implementation.tex:64`、`05-libraries.tex:36` | 改文档 |
| R2 :26 StableHLO 对接（目标，排在 3b、3c 之后） | 未实现 | `src/stdlib` 下无 `stablehlo` | 目标，未做 | 否 | 新模块 |
| R3 :27 CC 主案例卡点"导出器拒绝每轮收集一个值的循环（`modules/onnx/exporter.cpp` 约 2476 行）" | 部分实现 | 前向已支持：`src/stdlib/onnx/exporter.cpp:2561-2660` 有 Loop scan output；反向仍拒绝（`test/cases/modules/onnx/cc/backward_collect.cml` 文件头写"the reverse is where the exporter stops"）；路径已变，文件 6471 行 | 路径与行号过时，卡点缩小为反向 | CC 稿陈述前向+反向导出 `Loop`（未逐句核） | 导出器 |
| R4 :12 `node scripts/vjp-parity.mjs --json` 给 62 名字三份清单 | 已实现 | `scripts/vjp-parity.mjs`、`scripts/vjp-parity-exemptions.tsv` 在；没有运行 | 数字未核 | 否 | — |
| R5 :36 C++ 版优化遍归 `std::cxx::`，Camel 版在 `opt` 模块，`std::opt` 暂留 C++ | 已实现 | `std.cml:344` 注释、`opt.cml` 61 个函数；`cli.md:330-342` | 无 | CC 提到 `std::opt` | — |
| R6 :78,110 `ShapeOf`、`ElementOf`、`WithElement`、`RowsOf` 已在库层表达 | 已实现 | `types.cml:70,83,92,104` | 无 | 否 | — |
| R7 :81 `match type` 分支守卫 `case _ when <pred>` | 已实现 | `types.cml:73` `case _ when is_numeric::<T>() => int[0]` | 无 | 否 | — |
| R8 :79 继续删除 `sumToInfer`、`shapeListType`、`shapeInfer` | 未实现 | `grep -rn "sumToInfer\|shapeListType\|shapeInfer" src` 13 处 | 待办仍在 | 否 | 若干文件 |
| R9 :108 "库层 `grad = vjp(first_with_as_param(f))` 及旧 `with` 提升路径删除" | 与规定相反（按字面） | `vjp.cml:8` 头注释仍写 `grad(f) = vjp(first_with_as_param(f))`，`:199,219,241` 函数体仍这样组合；全仓 `first_with_as_param` 56 处、9 个文件（`transforms/first_with_as_param_operator.*`、`transforms/jvp.cpp`、`kernel/runtime/draft_session.cpp` 等） | 若删掉的是"旧 with 提升路径"而保留 `first_with_as_param`，这句话应改写；若指 `first_with_as_param` 本身，则没删 | 否 | 改文字，或做迁移 |
| R10 :109 `tree::arity` 统一为可返回"无答案"的单一名称 | 已实现 | `transforms/split_loop_cut.cpp:249`、`transforms/transpose/cotangent.cpp:126` 都用 `tree::arity(...)` 的 optional | 零数组载体的删除未核 | 否 | — |
| R11 :63 删除 `GCNode::tangentArgs` | 未实现 | `grep -rn tangentArgs src` 25 处（`runtime/draft.h`、`graph.h`、`draft.cpp`、`draft_construct.cpp`、`draft_undo.cpp`…） | 待办仍在 | 否 | 动冻结块格式与图存储 |
| R12 :67 依据文件 `internal/archive/batches-2026-10-31-72h.cn.md` | 与规定相反（断链） | 该路径不存在；文件在 `docs/design/program-transforms/batches-2026-10-31-72h.cn.md` | 引用过时 | 否 | 一处 |
| R13 :3 "完成的条目直接删除"，却保留 :29-38 "0′ 上一版排期（…已结束）" | 与规定相反 | `roadmap.cn.md:3` 与 `:29-38` | 已结束的整节没删 | 否 | 一节 |
| R14 :111 "（删除保护开关已按原则 9.7 删除）" | 未核 | 未读原则 9.7；`pass.cpp:331` 一处 `#ifndef NDEBUG` 与此无关 | — | 否 | — |
| R15 :112 动态导出失败不再被 `let _` 静默丢弃 | 未核 | `backward_collect.cml:47-49` 仍有 `let _ = k` 等，但用途不明 | — | 否 | — |
| R16 :12 C++ 求导引擎与规则表冻结、不删 | 已实现 | `src/stdlib/autodiff/pullback.cpp`、`operators.cpp` 在 | 无 | 否 | — |
| R17 :44 "最近一轮完整快层没有非预期失败；`known_fail` 仍是欠账" | 未核 | 要看测试读数 | — | 否 | — |
| R18 :87 "`std::cml` 往返和标准库换入继续收尾" | 未核 | `std.cml:83` 有 `cml`；未读往返测试 | — | 否 | — |

---

## 八、"旧写法是否真删"逐项核对

| 设计说已删/不再有 | 结果 | 证据 |
|---|---|---|
| `-E/--error-format/--output-format/-O`、`-N/--max-warning`、`-n`、`-d/-a/-z/--explain`、`--block-limit` 等八个 gc 长选项、`--space-segment-kb` 等 | 真删（代码） | `config.cpp` 无这些字符串；`cli_removed_options.plan.toml` 35 个用例锁住 |
| `docs/cli.md` 里同上这些写法 | 没删（文档） | 见 L2-L5 |
| `std::taskflow`、`std::default`、`std::opt::fold`、`std::inline` | 真删 | `grep` src 无注册；只剩说明"已删"的注释 |
| `CAMEL_NUM_THREADS`、`CAMEL_GC_ENABLE_YOUNG_COPYING`、`CAMEL_GC`、`CAMEL_GRAPH_GC_MB`、`CAMEL_GC_STATS`、`CAMEL_TYPE_STATS`、`CAMEL_EFFECT_TRACE`、`CAMEL_NATIVE_STACK_GUARD`、`CAMEL_PROFILE_MODE`、`CAMEL_ENABLE_TEST_PASSES`、`CAMEL_BLOCK_LIMIT_MB`、`CAMEL_TILES_DEVICE` | 真删 | `grep -rnE` src、test/tools、scripts 无读取 |
| `sleep` 全局重复 | 真删 | 只剩 `process.cml:16` |
| 括号写法 `std::opt(safe_fp=true)`、冒号写法 | 真拒绝 | `pass_params.plan.toml:162,407,425` 负例 |
| `-P/--profile` 与 `--profile-mode`（设计要删，已有 `std::profile`） | 没删 | `config.cpp:819,872`；旧剖析器在 `#ifndef NDEBUG`（`profiler.h:8`） |
| `-S/--scheduler`、`--passes`、`--input`、`--timeit` | 没删 | `config.cpp:822,879,884,882` |
| 旧的绝对时间性能闸门 | 没删 | `scripts/perf-gate.mjs`、`test/perf-baseline.json` |
| 签名文件"不再是参考材料" | 没做到 | `*/signatures/*.cml` 996 行，头注释"not compiled" |

---

## 九、仍未决的规定（设计稿自己标为待定或建议，不计入上表）

- testing README §待定：既验证功能又因缺陷而加的用例放功能还是回归（暂定看描述）；PyTorch/ONNX Runtime 数值对照的速度部分要不要拆成两条。
- stable-performance-metrics §待定：提交检查步数与遍收敛轮数的统一计数出口；并行后端计数哪些可断言相等（要多核 20 次连跑）；构建机 `perf_event_paranoid` 与 PMU 可用性；比值闸门两个阈值在工作站量。
- ratio-gate-experiment：两个阈值的取值（占位 1.5 与 0.2）。
- stdlib README §4：第 3 条前奏内容与第 2 条布局"需要语言作者决定"的原文问题清单，状态行写"第 2–4 节已定"，但 `re/csv/json` 的归属、前奏内容没有逐条结论记录。
- showcase README §6：`explain` 的改写链依赖规则语言第二版；"别人做不到"一句在杀死搜索做完前不能写。
- public-repo：`internals/` 各篇的篇目与映射表"由施工方在计划里给出"。
- cli README：没有标待定的项。

---

## 十、各类现状条数

| 表 | 已实现 | 部分实现 | 未实现 | 与规定相反 | 有两套 | 未核 | 合计 |
|---|---|---|---|---|---|---|---|
| 一 cli（C） | 15 | 1 | 13 | 2 | 1 | 0 | 32 |
| 二 cli.md（L） | 7 | 3 | 0 | 6 | 1 | 0 | 17 |
| 三 stdlib（S） | 9 | 8 | 8 | 0 | 0 | 2 | 27 |
| 四 testing（T） | 8 | 2 | 1 | 1 | 1 | 2 | 15 |
| 4b 性能两页（P） | 9 | 1 | 2 | 0 | 0 | 3 | 15 |
| 五 showcase（W） | 5 | 7 | 2 | 2 | 0 | 3 | 19 |
| 六 public-repo（U） | 6 | 7 | 5 | 1 | 0 | 2 | 21 |
| 七 roadmap（R） | 6 | 1 | 3 | 4 | 0 | 4 | 18 |
| **合计** | **65** | **30** | **34** | **16** | **3** | **16** | **164** |

说明：
- 标准库"Camel 写占多数"的 53% 是我用脚本按行首 `func` 与是否带 `{` 估的，多行签名可能有偏差，只当量级用。
- 论文列：本组文档里只有 `onnx::model/run`（CC 04-implementation.tex:64、05-libraries.tex:36）与 `std::run/std::fvm/std::jit`（CC 图）被论文写到，其余 grep 均无命中，ECOOP 稿无一处。

---

## 抽核记录（合订时亲自复读的证据）
- 求导两套：`grep -rl "from autodiff" test` 406 个文件，`from vjp` 239 个；`src/stdlib/vjp.cml:207-209` 注释确认默认未切换。属实。
- `-S/--scheduler`：`schedular` 全仓只有 `config.cpp:352` 声明与 `:822` 选项，无人读取。属实。
- `--lowering` 默认 Legacy：`config.h:24`、`config.cpp:1223`。属实。
- 压力测试进整树：`test/tools/plan-kinds.mjs:43` 只排除 `perf`。属实。比值闸门基线 `test/selection/perf-ratios.json` 不存在。属实。
- `Block::device_` 仍为 `int device_ = 0`（`block.h:140`）。属实。
- Tiles：`compiler.cpp:1171` 的 `OpRegistry::instance()`、`module.cpp:790` 的 `registerTensorOps()`。属实。
- `fs.cml` 只有 `atomic: bool` 参数，无 `replace` 导出。属实。
- `resource_semantics.h:72` 旧写法 `#resource type Stream<T>` 残留。属实。
- `kProfile` 出现在 9 个文件。属实。
- roadmap 第 25 行称 onnx "今天未实现"，CC 稿 `04-implementation.tex:64` 已陈述 `onnx::model/run`。已核两端文字；代码侧引自分组审计（`onnx.cml:81,99,118`）。
- 未逐行复核（以分组审计原文为准，标"未核"处仍未核）：其余"部分实现"行的细部行号。
