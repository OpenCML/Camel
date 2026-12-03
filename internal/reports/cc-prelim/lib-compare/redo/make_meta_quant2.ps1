# Meta for the quantization reading on the shared reading install.
param(
    [Parameter(Mandatory = $true)][string]$Install,
    [string]$OldInstall = 'D:\Projects\Camel\out\latest'
)
$out = 'D:\Temp\cc-eval\lib-compare\redo'
. (Join-Path $out 'prov.ps1')
$prov = Get-InstallProvenance -Install $Install
$oldProv = $null
if (Test-Path (Join-Path $OldInstall 'build-info.json')) { $oldProv = Get-InstallProvenance -Install $OldInstall }
$csv = Import-Csv (Join-Path $out 'lib-compare-quantization-redo.csv')
$progTrain = Join-Path $out 'quant_train.cml'
$progQuant = Join-Path $out 'quant_predict.cml'

$cpu = Get-CimInstance Win32_Processor | Select-Object -First 1
$os = Get-CimInstance Win32_OperatingSystem
$loadNow = (Get-Counter '\Processor(_Total)\% Processor Time' -MaxSamples 3 -SampleInterval 1 -ErrorAction SilentlyContinue |
    Select-Object -ExpandProperty CounterSamples | Measure-Object -Property CookedValue -Average).Average
$loadTxt = if ($null -eq $loadNow) { 'n/a' } else { [string]::Format([cultureinfo]::InvariantCulture, '{0:F1}%', $loadNow) }

$meta = [ordered]@{
    '1. 论文主张原句' = 'CC2027/eval/DESIGN.md 第 208 行（RQ3 节）：「量化精度符合规格（原 C4）；导出 ONNX 结果一致，含带控制流的程序（原 E6）。」流程句在同文件第 50 行：「**训练后特化**：把训练好的 `w` 绑进 `predict<w>`，然后做常量折叠、量化，交给 ONNX Runtime；」，规则集写作在第 386 行：「一张小图，并排列出三条规则：一条代数优化规则、一条导数规则、一条量化规则。」'
    '2. 读数身份' = (Format-ProvenanceLine -Provenance $prov -Programs @($progTrain, $progQuant))
    '3. 口径' = '网络在 Lang 里训练（库 `vjp` 的 `with_grad` 求梯度 + `nn` 的 `sgd` 走一步，300 步），训练好的权重绑成函数体常量（`std::opt` 绑定并折叠后到达的同一终态），再用 Lang 的量化规则 `rulesets.int8` 的 `matmul_int8` 经 `rewrite` 的 `run<[matmul_int8]>` 重写（`#[change_precision]`），在留出输入上比原函数与量化后的输出'
    csv = 'lib-compare-quantization-redo.csv'
    rows = $csv
    load = [ordered]@{
        load_1m = '55.55'
        load_1m_source = '负责人实测（本机 win32 无 loadavg，`[load] WARNING: 1m load 49.91 > 8 -- readings taken now are not comparable to quiet-host readings` 为该工具的告警原文；55.55 是同批读数时的 1 分钟负载）'
        verdict = '同负载可比、非安静宿主读数'
        cpu_time_percent_now = $loadTxt
        note = '本条不是"静窗读数"：同一批在一起的 ①②③ 都在同样负载下取，批内可比；跨批不可比'
    }
    training = [ordered]@{
        where = 'Lang（不是 numpy、不是 Python）：`quant_train.cml`，`import { with_grad } from vjp` + `import { sgd } from nn`'
        shape = 'x f32[16, 8] → h = relu(x @ w1 + b1)（w1 f32[8,16]）→ y = h @ w2 + b2（w2 f32[16,4]）；损失 mean((y − t)²)，t 是固定的目标'
        steps = 300
        curve_old_install = if ($oldProv) { "旧安装（树 $($oldProv.tree_sha.Substring(0,10))，二进制 $($oldProv.binary_sha256.Substring(0,8))）：loss_first=0.19900893 → loss_last=0.026208127" } else { '旧安装：未取' }
        curve_new_install = '读数安装（本 meta 的 2 行）：loss_first=0.19900893 → loss_last=0.026208127'
        verdict = '换安装后训练没变味：起点、终点、步数逐位相同'
    }
    specialization = '权重以字面量写进 `predict` 的函数体，因此 `matmul_int8` 的 `when is_constant(w)` 成立。树的 `--arg` 绑定 + `std::opt` 特化路线（`internal/reports/2026-12-02-cc-claims-audit/design-claims.cn.md` 的 D12）到达的终态与这里相同：权重是函数体的常量'
    rule = [ordered]@{
        source = 'src/stdlib/rulesets/int8.cml:70-72（rule matmul_int8，`#requires(change_precision)`，`with <levels: float = 127.0>`)'
        s_definition = 's = max(|w|) / levels，levels = 127.0；每个元素编码为 code = min(int(|w| / s + 0.5), 127)，还原的操作数是 sign(w) * code * s，故逐元素 |q − w| ≤ s/2'
        rewrites = 2
        rewrites_note = '两个 matmul（第一层与输出层）都被重写到'
    }
    weight_error = 's 与最大权重误差用规则的同一公式在同一批训练权重上算出（规则本身不把量化后的权重吐出来，这是定义级计算，不是从规则内部读读数）：W1 s=3.341188976e-03（s/2=1.670594488e-03），max|q−w|=1.666548583e-03，占 s/2 的 0.997578；W2 s=3.421867717e-03（s/2=1.710933858e-03），max|q−w|=1.691102362e-03，占 s/2 的 0.988409。两个都贴着 s/2（0.99 以上），与规则的界一致'
    output_error = [ordered]@{
        input = '留出输入：另一批固定值（16×4 输出），与训练输入不同；量化前后各跑一次同一函数'
        max_abs = '2.914610386e-03'
        relative_to_max_abs_y = '3.529737053e-03（max|y| = 8.257301725e-01）'
        per_element_relative_max = '1.686897515e-01（出现在接近 0 的输出元素上；分母小会放大，所以同时给绝对误差与相对 max|y| 的误差）'
    }
    dtype_note = '量化规则声明为 `float[...]`（f64）。第一版把网络写成 f32 时 `run<[matmul_int8]>` 的 rewrites=0（规则不匹配 f32 的 matmul，输出与参考逐位相同）。所以测量程序用 f64：训练仍在 f32 上做，权重以 9 位有效数字落到 f64 字面量'
    machine = [ordered]@{
        host = $env:COMPUTERNAME; platform = 'win32 ' + $os.Version; cpu = $cpu.Name.Trim()
        physical_cores = $cpu.NumberOfCores; logical_cpus = $cpu.NumberOfLogicalProcessors
        memory_gb = [math]::Round($os.TotalVisibleMemorySize / 1MB, 1); load_1m_5m_15m = 'win32 无 loadavg；见 load 段'
    }
    commands = @(
        "camel $progTrain std::fvm",
        "camel $progQuant std::fvm")
    files = @('quant_train.cml', 'quant_predict.cml', 'gen_quant_train2.py', 'gen_quant_predict.py', 'quant_stage.py')
    driver = 'quant_stage.py --write（跑训练、用规则公式算权重误差、跑量化程序、算输出误差并写 csv）'
    reading_class = 'prelim-not-quiet（同负载可比、非安静宿主读数）'
}
$meta | ConvertTo-Json -Depth 8 | Set-Content (Join-Path $out 'lib-compare-quantization-redo.meta.json') -Encoding utf8
'  === 已写 meta:'
Get-Content (Join-Path $out 'lib-compare-quantization-redo.meta.json') | Select-Object -First 4 | ForEach-Object { '   '+([string]$_).Substring(0,[Math]::Min(150,([string]$_).Length)) }