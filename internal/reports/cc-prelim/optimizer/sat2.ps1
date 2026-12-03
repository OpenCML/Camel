$ErrorActionPreference = 'Stop'
$root = 'D:\Projects\Camel'
$home_ = Join-Path $root 'out\promotion\123'
$env:CAMEL_HOME = $home_
$env:PATH = (Join-Path $home_ 'bin') + ';' + (Join-Path $home_ 'libs') + ';' + $env:PATH
$camel = Join-Path $home_ 'bin\camel.exe'
$dir = 'D:\Temp\cc-eval\optimizer'
$enc = New-Object System.Text.UTF8Encoding($false)
$csv = Join-Path $dir 'saturation.csv'
[IO.File]::WriteAllText($csv, 'program,side,k,pass_ms,canonical_sha256,saturated_here,passes' + "`n", $enc)
function Add-Line($t) { [IO.File]::AppendAllText($csv, ($t -replace "`r`n", "`n") + "`n", $enc) }

function Sha256Text($t) {
    $sha = [System.Security.Cryptography.SHA256]::Create()
    return ([BitConverter]::ToString($sha.ComputeHash([Text.Encoding]::UTF8.GetBytes($t))) -replace '-', '').ToLower()
}
function Canonical($prog, $pipe) {
    $args = @($prog) + $pipe + @('std::jgir', 'canonical=true', 'std::nop')
    $o = & $camel @args 2>&1
    return ($o -join "`n")
}
function PassMs($prog, $pipe) {
    $tmp = Join-Path $dir ('tp_' + [guid]::NewGuid().ToString('N') + '.json')
    $args = @($prog) + $pipe + @('std::nop', "--time-phases=$tmp")
    $null = & $camel @args 2>&1
    if (-not (Test-Path $tmp)) { return 'ERR' }
    $j = Get-Content $tmp -Raw | ConvertFrom-Json
    Remove-Item $tmp -Force
    $ns = 0
    foreach ($p in $j.phases) { if ($p.depth -eq 0 -and $p.name -eq 'pass') { $ns += $p.wall_ns } }
    return [math]::Round($ns / 1e6, 3)
}

# 饱和到不动点：每一轮 = 饱和遍 + 提取（Lang 侧必须交替，否则下一遍拒绝：
# PassNeedsExtraction "some values of it have several writings"）。
$sides = @{
    'cpp'  = @('std::cxx::saturate', 'rewrite::extract cost=rules::nodes')
    'lang' = @('opt::saturate', 'rewrite::extract cost=rules::nodes')
}
foreach ($progName in @('p1_fib.cml', 'p2_expr.cml', 'p3_call.cml')) {
    $prog = Join-Path $dir $progName
    foreach ($side in @('cpp', 'lang')) {
        $unit = $sides[$side]
        $prev = ''
        for ($k = 1; $k -le 5; $k++) {
            $pipe = @()
            for ($n = 0; $n -lt $k; $n++) { $pipe += $unit }
            $h = Sha256Text (Canonical $prog $pipe)
            $ms = PassMs $prog $pipe
            $here = if ($h -eq $prev) { 'yes' } else { 'no' }
            Add-Line ("{0},{1},{2},{3},{4},{5},{6}" -f $progName, $side, $k, $ms, $h, $here, (($pipe -join ' ') -replace ',', ';'))
            $prev = $h
        }
        Write-Host ("[sat] {0} {1} done" -f $progName, $side)
    }
}
Write-Host 'SAT DONE'