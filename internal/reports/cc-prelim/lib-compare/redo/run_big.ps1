# Large-program gradient reading: n = 64 and n = 256 MLPs, forward and gradient timed in the program
# (1 warm-up call + 10 timed calls, three processes), plus the JAX reference for the same shapes.
#   pwsh -NoProfile -File run_big.ps1 -Install <release-install> [-Write]
param(
    [Parameter(Mandatory = $true)][string]$Install,
    [switch]$Write,
    [string]$Tag = ''
)
$out = 'D:\Temp\cc-eval\lib-compare\redo'
$raw = Join-Path $out 'raw'
New-Item -ItemType Directory -Force $raw | Out-Null
$exe = Join-Path $Install 'bin\camel.exe'
if (-not (Test-Path $exe)) { throw "no camel.exe under $Install" }
$env:CAMEL_HOME = $Install
$env:PATH = (Join-Path $Install 'bin') + ';' + $env:PATH
$binSha = (Get-FileHash $exe -Algorithm SHA256).Hash.ToLower()
$dll = Join-Path $Install 'libs\libcamel.dll'
$dllSha = if (Test-Path $dll) { (Get-FileHash $dll -Algorithm SHA256).Hash.ToLower() } else { 'absent' }
$suffix = if ($Tag) { '-' + $Tag } else { '' }

function Load-Now {
    $cpu = (Get-Counter '\Processor(_Total)\% Processor Time' -MaxSamples 3 -SampleInterval 1 -ErrorAction SilentlyContinue |
        Select-Object -ExpandProperty CounterSamples | Measure-Object -Property CookedValue -Average).Average
    if ($null -eq $cpu) { return 'n/a' }
    return [string]::Format([cultureinfo]::InvariantCulture, '{0:F1}', $cpu)
}

$rows = New-Object System.Collections.Generic.List[object]
$log = New-Object System.Collections.Generic.List[string]
[void]$log.Add('install=' + $Install)
[void]$log.Add('binary=' + $exe + ' sha256=' + $binSha + ' libcamel=' + $dllSha)
[void]$log.Add('load_before=' + (Load-Now))
[void]$log.Add('window_start=' + (Get-Date).ToString('yyyy-MM-dd HH:mm:ss'))

foreach ($n in 64, 256) {
    $prog = Join-Path $out ("big_grad_n$n.cml")
    for ($k = 1; $k -le 3; $k++) {
        $so = Join-Path $raw ($Tag + "big-n$n-run$k.stdout.txt")
        $se = Join-Path $raw ($Tag + "big-n$n-run$k.stderr.txt")
        $p = Start-Process -FilePath $exe -ArgumentList @($prog, 'std::fvm') -PassThru -NoNewWindow `
            -RedirectStandardOutput $so -RedirectStandardError $se
        $p.WaitForExit()
        $lines = Get-Content $so -ErrorAction SilentlyContinue
        foreach ($line in $lines) {
            if ($line -match '^BIG n=(\d+) FWD_NS (\d+) (\d+)$') {
                $rows.Add([pscustomobject]@{ program = "MLP n=$($Matches[1])"; leg = 'forward'; run = $k; sample = [int]$Matches[2]; ns = [int64]$Matches[3] })
            }
            elseif ($line -match '^BIG n=(\d+) GRD_NS (\d+) (\d+)$') {
                $rows.Add([pscustomobject]@{ program = "MLP n=$($Matches[1])"; leg = 'gradient'; run = $k; sample = [int]$Matches[2]; ns = [int64]$Matches[3] })
            }
            elseif ($line -match '^BIG n=\d+ fval=') { [void]$log.Add(('n={0} run{1}: {2}' -f $n, $k, $line)) }
        }
        if ($p.ExitCode -ne 0) { [void]$log.Add(("n={0} run{1}: exit={2} stderr=" -f $n, $k, $p.ExitCode) + ((Get-Content $se -ErrorAction SilentlyContinue) -join ' ')) }
    }
}

# JAX reference on the same shapes: its own medians, and the values cross-checked against Camel's.
$jax = @{}
foreach ($n in 64, 256) {
    $jtxt = python (Join-Path $out 'jax_grad_ref.py') $n 2>&1 | Select-Object -Last 1
    [void]$log.Add("jax n=${n}: $jtxt")
    $jax[$n] = $jtxt | ConvertFrom-Json
}

[void]$log.Add('window_end=' + (Get-Date).ToString('yyyy-MM-dd HH:mm:ss'))
[void]$log.Add('load_after=' + (Load-Now))

function Med($leg, $prog) {
    $v = @($rows | Where-Object { $_.leg -eq $leg -and $_.program -eq $prog } | ForEach-Object { [int64]$_.ns } | Sort-Object)
    if ($v.Count -eq 0) { return $null }
    [ordered]@{ n = $v.Count; median = $v[[int][math]::Floor($v.Count / 2)]; min = $v[0]; max = $v[$v.Count - 1] }
}

$summary = @()
foreach ($n in 64, 256) {
    $prog = "MLP n=$n"
    $f = Med 'forward' $prog
    $gr = Med 'gradient' $prog
    $summary += [ordered]@{
        n = $n
        forward = $f
        gradient = $gr
        ratio = [math]::Round([double]$gr.median / [double]$f.median, 1)
        jax_forward_median_ns = $jax[$n].forward_median_ns
        jax_gradient_median_ns = $jax[$n].gradient_median_ns
        gradient_multiple_vs_jax = [math]::Round([double]$gr.median / [double]$jax[$n].gradient_median_ns, 2)
        forward_multiple_vs_jax = [math]::Round([double]$f.median / [double]$jax[$n].forward_median_ns, 2)
        fval_camel = ($log | Where-Object { $_ -match "^n=$n run1: BIG n=$n fval=" })
        jax_fval = $jax[$n].fval
        jax_gsum_w1 = $jax[$n].gsum_w1
        jax_version = $jax[$n].jax_version
        jax_device = $jax[$n].device
        jax_backend = $jax[$n].default_backend
    }
}

$log | Set-Content (Join-Path $out ('big-jax' + $suffix + '.runlog.txt')) -Encoding utf8
if ($Write) {
    $rows | Export-Csv (Join-Path $out ('lib-compare-big-grad' + $suffix + '.csv')) -Encoding utf8
    $flat = $summary | ForEach-Object {
        [pscustomobject]@{
            n = $_.n
            forward_median_ns = $_.forward.median; forward_min_ns = $_.forward.min; forward_max_ns = $_.forward.max
            gradient_median_ns = $_.gradient.median; gradient_min_ns = $_.gradient.min; gradient_max_ns = $_.gradient.max
            ratio = $_.ratio
            jax_forward_median_ns = $_.jax_forward_median_ns; jax_gradient_median_ns = $_.jax_gradient_median_ns
            gradient_multiple_vs_jax = $_.gradient_multiple_vs_jax; forward_multiple_vs_jax = $_.forward_multiple_vs_jax
            camel_fval = $_.fval_camel; jax_fval = $_.jax_fval; jax_gsum_w1 = $_.jax_gsum_w1
            jax_version = $_.jax_version; jax_device = $_.jax_device; jax_backend = $_.jax_backend
        }
    }
    $flat | Export-Csv (Join-Path $out ('lib-compare-big-grad-summary' + $suffix + '.csv')) -Encoding utf8
}

'  === 汇总（中位/最小/最大，ns）:'
$summary | ForEach-Object {
    '   n={0}: forward {1}/{2}/{3}  gradient {4}/{5}/{6}  ratio={7}x  vs JAX: grad {8}x fwd {9}x' -f `
        $_.n, $_.forward.median, $_.forward.min, $_.forward.max, $_.gradient.median, $_.gradient.min, $_.gradient.max,
        $_.ratio, $_.gradient_multiple_vs_jax, $_.forward_multiple_vs_jax
}
'  === 值交叉核对:'
$log | Where-Object { $_ -match 'fval' } | Select-Object -First 6 | ForEach-Object { '   '+$_ }
'  === 负载 / 二进制:'
$log | Where-Object { $_ -match '^(load_|binary=|window_)' } | ForEach-Object { '   '+$_ }

