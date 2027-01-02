# D5 — Tree-LSTM 情感分类

四片叶子的句法树：叶子是词，内部结点用 Tree-LSTM 组合两个孩子，根结点的隐状态过线性层
得到“正面/负面”。这个示例专门展示 **`enum` 树上的递归**：`forward` 递归调用自己，树是
`enum` 值，而 `with_grad` 仍然给出整棵参数树的梯度。

标签不是四个词极性的简单求和，而是 **左子树与右子树的极性异或**——同样四个词，分组不同
标签就不同，所以“词袋”模型做不对，必须真的按树组合。

## 目录

```
showcase/d5-tree-lstm/
├── train.cml                 Camel 程序（递归 Tree-LSTM）
├── baseline/train_torch.py   PyTorch 对照（同样的递归）
├── make_data.py              合成树（词 id）、词向量初始化、one-hot 标签
├── compare.py                跑两边、比数值、量时间/内存、写 RESULTS.md
├── RESULTS.md                standard 配置的实测结果（脚本生成）
├── README.cn.md
└── README.md
```

## 数据

- 每句固定 4 片叶子，词表 8；词 id < 4 为负向，≥ 4 为正向；
- 标签 = `(左子树极性 > 0) XOR (右子树极性 > 0)`；
- 256 句训练、64 句验证，固定种子；
- 每片叶子只存词 id；Camel 的 `forward` 用 `take(p.emb, [id])` 取词向量行，PyTorch 侧用
  `self.emb[ids]` 取同一行。

模型参数 762 个，8 维隐藏。

## 运行

```powershell
python showcase/d5-tree-lstm/make_data.py --out showcase/d5-tree-lstm/artifacts/small
$env:CAMEL_HOME = "out\latest"
$env:PATH = "$env:CAMEL_HOME\bin;$env:PATH"
camel showcase/d5-tree-lstm/train.cml --arg data=showcase/d5-tree-lstm/artifacts/small `
    --arg steps=200 --arg lr=0.01 --arg log_every=20 --arg threads=1 std::macro std::nvm
python showcase/d5-tree-lstm/compare.py --profile small
python showcase/d5-tree-lstm/compare.py --profile standard   # 写 RESULTS.md
```

## 结果（standard，1000 步，每步一句）

| 指标 | Camel | PyTorch | 差 |
|---|---|---|---|
| 初始验证准确率 | 0.609375 | 0.609375 | 0 |
| 记录步最坏损失（第 800 步） | 0.000076483 | 0.000076529 | 6.0e-04 相对 |
| 最终验证准确率 | 1.000000 | 1.000000 | 0 |

训练时间 6.454 s vs 7.333 s；峰值内存 197.1 MiB vs 658.5 MiB；编译 0.233 s。完整表格在
`RESULTS.md`；本次运行的主机为 32 核、1 分钟负载读数 80.85。

**性能说明**：每步只有一棵 4 叶树、762 个参数，一次一句地算，所以两边每步都是很多很小的
操作：PyTorch 是 Python 递归与每步 autograd，Camel 是递归图每步的求值。本次读数 Camel
训练 6.454 s、PyTorch 7.333 s（比值 0.880）；这个比值说明的是小递归模型上的开销，不是
内核速度。C2 的 MLP 才是计算量占主导的对照。

## 容差

- 初始准确率是离散计数，理论上两边必须完全一致（实测差 0），界限仍写 1e-02 绝对；
- 记录步损失 1e-02 相对（实测最坏 6e-4）；
- 最终准确率 1e-02 绝对（实测都 1.0）；
- 不逐位相等：设计原则 8。

## 并排看

| 事情 | Camel | PyTorch |
|---|---|---|
| 树 | `type Tree = enum { Leaf(int), Node(Tree, Tree) }` | 嵌套 tuple，叶子是 id 张量 |
| 递归 | `forward<p>(left)` / `forward<p>(right)` | `self.forward(left)` / `right` |
| 取词 | `take(p.emb, [id])` | `self.emb[ids]` |
| 组合 | 五个门的手写公式 | 同一个公式 |
| 损失 | `softmax_cross_entropy(logits, onehot)` | `F.cross_entropy(logits, ids)` |
| 循环 | `loop p, opt, step ... do sync { ... }` 取 `->last` | `for step in range(...)` |

### 为什么每步只放一句

树是变长的，批处理要么补齐成固定形状，要么把多棵树拼成一个数组；这里每步处理一棵树，
把“递归 + 自动微分”写清楚，吞吐不是目标。取词现在按词 id 用 `take` 取嵌入行；“变长树
的批处理”仍是未取读数的缺口，见“遇到的问题”。

### 求导的写法

设计原则 12.1：`with <p: Params>` 是最终形态，
`with_grad(loss)<p>(tree, target)` 对整棵参数树求导，返回同型的梯度树；树的输入是数据。
本示例把 `with_grad(loss)` 绑定在循环外。

## 遇到的问题

- **递归本身可用**：`enum` 树上递归调用带 `with` 参数的函数、再对参数求导，工作正常；
  这是 D5 想验证的核心，没有阻塞。
- **词 id 叶子**：已关闭。`take` 按整数数组取行，所以叶子只带词 id，`forward` 用
  `take(p.emb, [id])` 取嵌入行，PyTorch 侧用 `self.emb[ids]` 取同一行；数据存 id，不存
  one-hot 行。见数据一节。
- **变长树没有批处理**（仍未做，未取读数）：见上；每步一句，报告里如实写了吞吐。
- 内部结点的输入取两个孩子隐状态之和（child-sum），没有为内部结点单独加参数；这是
  Tree-LSTM 的常见简化，不影响“递归 + 门控”的展示。

## 测试

`test/plans/feat/showcase_d5.plan.toml`（`tier = "fast"`）在四个后端上跑
`compare.py --profile tiny --camel-only --backend <pass>`：64 棵树、32 棵验证、两步 Adam、
每步一句、单线程。它钉住配置、参数个数、两个记录步的损失、损失的下降与训练后的准确率，
所以每个后端都能在 1 秒内看到词 id 取词与递归的一步。

`test/plans/perf/showcase_d5.plan.toml`（`tier = "milestone"`）跑 `--profile small`：256 棵、
200 步，与 PyTorch 对照比数值；数值越界即失败。它的 `standard` 条目跑 1000 步的
`standard` 配置，也就是 `RESULTS.md` 记录的那一档；数值越界同样失败。

## 不提交的东西

`artifacts/`、`*.npy`、`__pycache__/` 被 `.gitignore` 排除；`RESULTS.md` 提交。
