# 反向 replay 里的 append：序列还是长大的张量（一页方案）

> 状态：方案页，不是实现。对应 `D-1129-035`（C4 拆出的 (b)，排在 C8、C7 之后，属加分项）。
> 本页只回答四件事：选哪条路、为什么不选另一条、`linearReplay` 怎么不再多走一遍 append、判据怎么写。
> **12-03 晚前做不完 ⇒ 进论文已知限制**；本页不写完成时间，也不许诺。

## 1. 现状（原文）

- 拒绝点：`src/stdlib/onnx/exporter.cpp:4300-4308`。当算子的 id 是 `oper::Append` 或
  `oper::AppendOwned`、且没有 lowering 时，抛
  `this exporter does not yet lower a collecting loop's reverse into ONNX sequences`。
- 同一处注释（`:4290-4299`）已给两条正路：`SequenceInsert`/`SequenceAt`，或 `Concat` 长大的张量。
  注释还说明：append 的**反向**只读 `dy`，而**前向体每一轮都读这个数组**，所以"列"只能是数组本身，
  不能退化成"长度"。
- 反向 replay 的实际机制：`linearReplay`（`:3083-3097`）**没有 tape**——它用一个**计数内层 Loop**
  把参数从第 0 次调用重算到第 `steps` 次（`linearNext` 逐次推进）。`:2398` 的注释写着
  "no tape: the cost is quadratic in n"。因此 replay 每一轮都会**真的再执行一次前向体**，
  其中的 `append` 也就真的再被走到一次。

## 2. 选 **Concat 长大的张量**，不选 Sequence

四条理由：

1. **类型不越界。** Camel 的数组就是张量，导出器全篇没有把 `Sequence` 类型带进带出的先例。
   一旦用 Sequence，任何读这个数组的算子（`Shape`、切片、`Gather`）都要先 `SequenceAt` 再还原成张量，
   等于在每个读点上再翻译一层——复杂度被摊到所有消费者身上。
2. **opset 与 ORT 面更窄。** Loop 里 carry 一个 Sequence 要 `SequenceEmpty` + `SequenceInsert`，
   opset ≥ 11 才有，且 ORT 对"Loop 体里 carry sequence"的支持面比张量窄；`Concat` 在所有 opset 都在。
3. **渐近代价不加。** replay 本来就是 O(n²)（`:2398` 自己的话）；`Concat` 每轮复制当前前缀，
   与这个既有量级同阶，**不引入新的复杂级**。
4. **形状可推。** `Concat(axis=0)` 的第一维动态，正好表达"这一轮比上一轮多一行"；
   `emitLoop` 的 carry 只要求值类型稳定，动态第一维满足。

**Sequence 的语义更直白**——它就是"可增长的同类元素序列"，这是它唯一的优势。
不选它，不是因为错，而是因为它把翻译复杂度搬到了每个读点，而且 ORT 面更窄。

## 3. `linearReplay` 怎么不再多走一遍 append

"不多走一遍"不是指不重算——参数必须从第 0 次重算到第 `steps` 次，这是 `linearReplay` 的语义；
指的是**不再需要一个"能长大的数组"这种值**：

- 给内层计数 Loop 的 carried 集合**多带一个张量**：replay 到第 k 轮时，它就是前向体第 0..k 次
  调用 append 出来的那些行的 `Concat`。append 本身降成
  `Concat(carried, row, axis=0)`，一个在所有 opset 都有的算子，不需要新 lowering 类别。
- **顺序由构造保证**：外层反向 Loop（`:3370-3397`）是 `j = 0..n-1` 读 `index = n-1-j`；
  内层按 `0..index` 顺序重放，每一轮的 append 恰好追加**前向同一次调用**的那一行。
  因此不需要额外记录，也没有"缓存命中/未命中"这回事。
- **条件 append**：前向体里若 append 在分支内，不追加的那条路把 carried 原样透传，
  "这一轮没追加"天然表达为同一个张量。
- **空初值**：ONNX 没有零行的张量常量（`Concat` 至少要有输入）。两条可行写法——
  (a) 初值取第一行、循环 `n-1` 次；(b) 初值取 `Slice(前向张量, 0, 0)` 的零长前缀。
  后者对 `n = 0` 更稳，不依赖"第一行存在"；**实现时定这一条，并在代码注释里写明 n=0 的走法**。
- **不引入 tape**：另一种"不多走一遍"的写法是给 replay 一段有界 tape，直接按下标取前缀。
  导出器明确选了"无 tape、以二次代价重算"（`:2398`），本方案不推翻这个选择——
  推翻它要动的是重算路径本身，不是这一格的边界。

## 4. 判据

1. `:4306` 那句拒绝**不再出现**：同一程序导出后的 rc 与 stdout 贴原文。
2. 导出模型里**读得到倒序残差**：贴 Loop 片段里读序列/张量的那几行（`Concat` 所在 body 的
   input/output 名，以及 `Gather`/`Slice` 的索引链），证明反向那一侧读的是"重放出来的前缀"。
3. nvm 与 ORT **逐值对照**，相对容差 `1e-12`，与 C3 的 `.ort` 同一依据。
4. `feat/onnx` 整层不因这一处新红。

## 5. 边界与风险

- 只动 `src/stdlib/onnx/exporter.cpp` 一个文件；要动 lowered 表或算子注册时先报，不擅自扩面。
- 风险 1：`with` 非空的 append 走的是 `applyOper` 的另一支（`:4289` 的 `!with.empty()`），
  方案要在实现前先读清那一支是否也经过这条路。
- 风险 2：`Concat` 的二次代价在 n 较大时把导出模型撑大；若实测不可接受，
  退回方案 (a)/(b) 之外的第三种——先只对"反向只读前缀"的消费者做 `Slice`，不物化完整前缀。
- **若 12-03 晚前做不完：进论文已知限制**（反向导出里的收集型循环仍不导出），
  不把它写成"已支持"。