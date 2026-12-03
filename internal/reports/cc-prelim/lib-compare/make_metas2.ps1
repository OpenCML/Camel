# Metas for the ONNX re-check and the quantization reading.
$out = 'D:\Temp\cc-eval\lib-compare'
$exe = 'D:\Projects\Camel\out\latest\bin\camel.exe'

function Load-Now {
    $cpu = (Get-Counter '\Processor(_Total)\% Processor Time' -MaxSamples 3 -SampleInterval 1 -ErrorAction SilentlyContinue |
        Select-Object -ExpandProperty CounterSamples | Measure-Object -Property CookedValue -Average).Average
    if ($null -eq $cpu) { return 'n/a' }
    return [string]::Format([cultureinfo]::InvariantCulture, '{0:F1}', $cpu) + '%'
}

$treeSha = (git -C 'D:\Projects\Camel' rev-parse HEAD).Trim()
$treeDirty = (git -C 'D:\Projects\Camel' status --porcelain=v1 -uall | Measure-Object).Count
$binSha = (Get-FileHash $exe -Algorithm SHA256).Hash.ToLower()
$binItem = Get-Item $exe
$cpu = Get-CimInstance Win32_Processor | Select-Object -First 1
$os = Get-CimInstance Win32_OperatingSystem
$machine = [ordered]@{
    host           = $env:COMPUTERNAME
    platform       = 'win32 ' + $os.Version
    cpu            = $cpu.Name.Trim()
    physical_cores = $cpu.NumberOfCores
    logical_cpus   = $cpu.NumberOfLogicalProcessors
    memory_gb      = [math]::Round($os.TotalVisibleMemorySize / 1MB, 1)
    load_1m_5m_15m = 'not available on win32 (no loadavg); the proxy \Processor(_Total)\% Processor Time is recorded below'
    read_at        = (Get-Date).ToString('yyyy-MM-dd HH:mm:ss')
}

$onnxMeta = [ordered]@{
    csv                = 'lib-compare-onnx-check.csv'
    contract           = 'internal/plans/2026-12-01-paper-data-contract.cn.md section 1'
    producedFor        = 'D:\Temp\cc-eval\lib-compare (batch for internal/reports/cc-prelim)'
    what               = 'the ONNX-versus-Lang maximum error, checked against the readings already in the tree, not re-measured: the dispatch (D-1202-659 item 3) says the numbers exist (max_abs_diff=0.0, twelve comparisons consistent) and asks for a check'
    re_run             = 'nothing was re-run; every row cites the file and line its number comes from'
    twelve_note        = 'the "十二次一致" is `compared=12` in internal/reports/2026-12-01-n1-training-chain.cn.md (twelve comparisons inside one round), not twelve separate runs; the four rounds in the h2 row are the repeated-run reading'
    verdict            = 'ONNX Runtime against the Lang baseline: max abs difference 0.0 (bitwise identical) in the recorded window; the four C1 rounds and the numpy cross-check agree as well'
    sources            = @(
        'internal/reports/2026-12-01-h2-row-reading.cn.md:63-78',
        'internal/reports/2026-11-30-w5-rq2-ablation-readings.cn.md:116,278,332',
        'internal/reports/2026-12-01-n1-training-chain.cn.md:25-26,60')
    tree               = "$treeSha (D:\Projects\Camel HEAD; dirty files at reading time: $treeDirty)"
    binary             = "$exe sha256=$binSha mtime=$($binItem.LastWriteTime.ToString('yyyy-MM-dd HH:mm:ss')) (not used: nothing re-run)"
    machine            = $machine
    load_at_read       = (Load-Now)
    reading_class      = 'prelim-not-quiet (the item is a document check; no timing is read here)'
}
$onnxMeta | ConvertTo-Json -Depth 8 | Set-Content (Join-Path $out 'lib-compare-onnx-check.meta.json') -Encoding utf8

$quantRows = Import-Csv (Join-Path $out 'lib-compare-quantization.csv')
$agg = $quantRows | Where-Object { $_.tensor -eq 'net-aggregate' }
$quantMeta = [ordered]@{
    csv         = 'lib-compare-quantization.csv'
    contract    = 'internal/plans/2026-12-01-paper-data-contract.cn.md section 1 (a cell that cannot be read stays empty with its reason; this item is arithmetic, not a timing)'
    producedFor = 'D:\Temp\cc-eval\lib-compare (batch for internal/reports/cc-prelim)'
    what        = 'a small trained network with its weights replaced by s/2 fixed point; the largest weight relative error and the largest output error against the f32 outputs, for two scales'
    scheme      = 's/2 is read as the rounding-error bound of int8-grid fixed point: a weight w is replaced by round(w/s)*s with s = max|w|/127, so |q-w| <= s/2 -- the bound the tree''s own quantization case states as `rows * scale / 2` with `scale = max|w| / 127` (test/cases/modules/rules/quant_int8.cml). Biases stay f32: the item asks about weights. If the intended formula is another one, the numbers follow from this formula only, and the formula is the first thing to correct'
    trained_net = 'no trained checkpoint exists in the tree (git ls-files has no *.onnx / *.ckpt / *.npz), so the script trains its own two networks (fixed seed 20261203, numpy 2.4.3, synthetic two-blob data, softmax cross-entropy, 1200 full-batch SGD steps): the weights are a trained net''s, not random numbers, but they are this harness''s net and not an archived model'
    scales      = 'small 8-16-2 (n=256, d=8, 160 weights) and large 64-128-32-10 (n=512, d=64, 12608 weights)'
    summary     = $agg | ForEach-Object {
        [ordered]@{
            net                          = $_.net
            weights                      = [int]$_.weights
            weights_rounded_to_zero      = [int]$_.weights_rounded_to_zero
            max_abs_weight_error         = [double]$_.max_abs_weight_error
            max_abs_weight_error_over_wmax = [double]$_.max_abs_weight_error_over_wmax
            max_rel_weight_error         = [double]$_.max_rel_weight_error
            max_rel_weight_error_kept    = [double]$_.max_rel_weight_error_kept
            y_max_abs_diff               = [double]$_.y_max_abs_diff
            y_max_rel_diff               = [double]$_.y_max_rel_diff
        }
    }
    relative_error_note = 'the largest per-weight relative error is 1.0 by construction: weights below half a step round to zero and their relative error is exactly 1 (1 of 160 in the small net, 150 of 12608 in the large one). Relative to the tensor''s own largest weight the largest error is 1/254 = 3.94e-3, which is s/2 divided by max|w|'
    machine     = $machine
    load        = (Load-Now)
    commands    = @('python quant.py D:\Temp\cc-eval\lib-compare\lib-compare-quantization.csv')
    files       = @('quant.py', 'lib-compare-quantization.csv')
    reading_class = 'prelim-not-quiet (arithmetic; the load is recorded because the machine was shared, it does not move these numbers)'
}
$quantMeta | ConvertTo-Json -Depth 8 | Set-Content (Join-Path $out 'lib-compare-quantization.meta.json') -Encoding utf8

'  === 产物:'
Get-ChildItem $out -Filter 'lib-compare-*' | ForEach-Object { '   {0,-40} {1,8} B' -f $_.Name, $_.Length }
'  === JSON 自检:'
foreach ($f in (Get-ChildItem $out -Filter '*.meta.json')) {
    try { $null = Get-Content $f.FullName -Raw | ConvertFrom-Json; '   ok  ' + $f.Name } catch { '   BAD ' + $f.Name + ' :: ' + $_.Exception.Message }
}