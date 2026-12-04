# Lang 求导的函数体放置与 MNIST 跨设备读回

在 `1fe2060487` 的 RTX 4060 Ti 构建上，同一 MNIST 程序仅改变 `with_grad` 的调用位置，训练两步都得到 loss `2.394932575682383`，四个参数数组逐位相同。两种写法均启动 48 个内核，顶层写法的 `tiles:download_block` 执行了 40 次，调用点写法执行了 8 次。这是两份 profile 中唯一调用次数不同的算子行。下表为整个进程，包括训练前后各一次全训练集损失评估。原始计数、程序哈希和各参数哈希见[观测数据](tiles-vjp-body-placement.json)。

| 程序变体（批量 128，两步 SGD） | 核 | 同步 | 传输次数 | 上传 B | 下载 B | 主机 CE 梯度调用 |
|---|---:|---:|---:|---:|---:|---:|
| 原例，仅 logits 标 GPU，调用点 | 48 | 24 | 50 | 258203904 | 4838480 | 2 |
| 原例，顶层 | 48 | 80 | 100 | 261675256 | 9935952 | 2 |
| 显式 GPU 损失，整型标签，调用点 | 52 | 26 | 52 | 258843904 | 1638496 | 2 |
| 显式 GPU 损失，整型标签，顶层 | 52 | 84 | 106 | 265515256 | 9935968 | 2 |

顶层直接绑定 `let step_cost = with_grad(cross_entropy)` 和原例的 `opt::cse` 链计数相同。调用点移除该绑定，在原 `step_cost<m>(xb, yb)` 处调用 `with_grad(cross_entropy)<m>(xb, yb)`。在下发后的 GIR 中，针对两个参数的 `ct_of_a_stated` 和 `ct_of_b_stated` 辅助图分别包含 8 和 5 个下载节点；调用点版本中这两处都为零。这给出了对照驻留分析的具体位置，仍需核实两种图上的闭包消费者与别名关系才能合并下载。

**损失本身和求导产物有两个不同的放置问题。** 原例的损失函数没有标 `#gpu`，每两步主机执行 4 次 CE、2 次 CE 梯度、2 次 SGD。直接在原损失上加 `#gpu` 会在 `int(y)` 遇到 `:op/atol` 没有设备实现。整型标签变体将原先的转换移到各调用点并让显式设备损失接收 `int[...]`，所有参数与原例仍逐位一致。原损失在设备运行后，主机 CE 降到 2 次，但库生成的反向仍有 24 个节点全部在主机。已有设备梯度内核可独立工作，`test/cases/modules/tiles/label_loss.cml` 的显式梯度启动 1 个内核，给出的九个 f32 值与 CPU 的打印逐项相同。

**根区标记丢失的最小复现。** 将下段保存为 `check.cml`，用 profile 构建及 `CAMEL_PROFILE=1` 执行 `camel --devices 0 check.cml std::macro tiles::compile std::fvm`。

```camel
import { with_grad } from vjp
import { sum } from tensor

#gpu
with <w: f32[...]>
func weighted(x: f32[...]) => float {
    return float(sum(w * x))
}

func main() {
    let w = [2.0, 3.0] as f32[]
    let x = [4.0, 5.0] as f32[]
    let r = with_grad(weighted)<w>(x)
    println(weighted<w>(x), r.0, r.1)
}
```

输出为 `23.0 23.0 [4.0, 5.0]`。放置表中 `weighted` 的根区为 `gpu-required`（5 节点），派生前向为 `host`（10 节点），派生反向为 `host`（21 节点）。端口重分类 `first_with_as_param` 创建新图时复制了 flags 和声明。它调用的通用克隆器从第 1 个区域开始复制属性，目标根区 0 保留目标原有属性。JVP 和 split 都从输入图的根区读取并转移标记。修复应放在创建独立重分类图的位置，覆盖 `#gpu`、`#cpu` 和嵌套区域；通用内联时的目标根区有自己的放置语义。修复后可先重跑上述最小例，再核实完整训练图间接调用的设备可执行性。[端口重分类](../../../src/stdlib/transforms/first_with_as_param_operator.cpp) · [区域克隆](../../../src/kernel/runtime/draft_clone.cpp) · [JVP](../../../src/stdlib/transforms/jvp.cpp) · [Split](../../../src/stdlib/transforms/split.cpp)
