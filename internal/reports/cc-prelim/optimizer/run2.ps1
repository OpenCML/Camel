$ErrorActionPreference = 'Stop'
$root = 'D:\Projects\Camel'
$home_ = Join-Path $root 'out\promotion\123'
$env:CAMEL_HOME = $home_
$env:PATH = (Join-Path $home_ 'bin') + ';' + (Join-Path $home_ 'libs') + ';' + $env:PATH
$camel = Join-Path $home_ 'bin\camel.exe'
$dir = 'D:\Temp\cc-eval\optimizer'
$enc = New-Object System.Text.UTF8Encoding($false)

# The program's own run time is the wall time of the scheduling pass (`pass [std::fvm]` in
# --time-phases), not the process wall time: the latter is dominated by start-up and compile.
function ExecMs($prog, $pipe) {
    $tmp = Join-Path $dir ('tp_' + [guid]::NewGuid().ToString('N') + '.json')
    $args = @($prog) + $pipe + @('std::fvm', "--time-phases=$tmp")
    $null = & $camel @args 2>&1
    if (-not (Test-Path $tmp)) { return $null }
    $j = Get-Content $tmp -Raw | ConvertFrom-Json
    Remove-Item $tmp -Force
    foreach ($p in $j.phases) {
        if ($p.depth -eq 0 -and $p.name -eq 'pass' -and $p.detail -like 'std::fvm*') { return [math]::Round($p.wall_ns / 1e6, 3) }
    }
    return $null
}

$configs = [ordered]@{
    'no-opt'   = @()
    'lang-opt' = @('opt::inline', 'opt::fold', 'opt::cse', 'opt::algebra', 'opt::dce')
    'cpp-opt'  = @('std::opt')
}

$runCsv = Join-Path $dir 'runtime.csv'
[IO.File]::WriteAllText($runCsv, 'program,config,run,exec_ms' + "`n", $enc)
foreach ($progName in @('p2h.cml', 'p3h.cml')) {
    $prog = Join-Path $dir $progName
    foreach ($cfg in $configs.Keys) {
        $pipe = $configs[$cfg]
        for ($i = 0; $i -lt 11; $i++) {
            $ms = ExecMs $prog $pipe
            [IO.File]::AppendAllText($runCsv, ("{0},{1},{2},{3}" -f $progName, $cfg, $i, $ms) + "`n", $enc)
        }
        Write-Host ("[run] {0} {1} done" -f $progName, $cfg)
    }
}

$varCsv = Join-Path $dir 'variants.csv'
[IO.File]::WriteAllText($varCsv, 'variant,config,run,exec_ms' + "`n", $enc)
foreach ($v in @('v1_direct.cml', 'v2_helper.cml', 'v3_loop.cml', 'v4_match.cml')) {
    $prog = Join-Path $dir $v
    foreach ($cfg in @('no-opt', 'cpp-opt')) {
        $pipe = $configs[$cfg]
        for ($i = 0; $i -lt 11; $i++) {
            $ms = ExecMs $prog $pipe
            [IO.File]::AppendAllText($varCsv, ("{0},{1},{2},{3}" -f $v, $cfg, $i, $ms) + "`n", $enc)
        }
        Write-Host ("[var] {0} {1} done" -f $v, $cfg)
    }
}
Write-Host 'RUN2 DONE'