$ErrorActionPreference = 'Stop'
$root = 'D:\Projects\Camel'
$home_ = Join-Path $root 'out\promotion\123'
$env:CAMEL_HOME = $home_
$env:PATH = (Join-Path $home_ 'bin') + ';' + (Join-Path $home_ 'libs') + ';' + $env:PATH
$camel = Join-Path $home_ 'bin\camel.exe'
$dir = 'D:\Temp\cc-eval\optimizer'
$enc = New-Object System.Text.UTF8Encoding($false)

function Write-Line($file, $text) { [IO.File]::AppendAllText($file, ($text -replace "`r`n", "`n") + "`n", $enc) }

$load = { (Get-CimInstance Win32_Processor | Measure-Object -Property LoadPercentage -Average).Average }

# --- meta -------------------------------------------------------------------
$bi = Get-Content (Join-Path $home_ 'build-info.json') -Raw | ConvertFrom-Json
$binHash = (Get-FileHash $camel -Algorithm SHA256).Hash.ToLower()
$meta = [ordered]@{
    tool          = 'camel'
    binary_sha256 = $binHash
    install_tag   = $bi.tag
    revision      = $bi.revision
    config        = $bi.config
    built_at      = $bi.builtAt
    host          = $env:COMPUTERNAME
    logical_cpus  = $env:NUMBER_OF_PROCESSORS
    load_start    = & $load
    load_end      = $null
    started       = (Get-Date).ToString('s')
    finished      = $null
    discipline    = '1+10 runs, median and range, prelim-not-quiet (workstation shared with other work)'
    note          = 'phase split is --time-phases (wall_ns; cpu_ns is 0 on this platform where the clock has no such accounting)'
}
[IO.File]::WriteAllText((Join-Path $dir 'meta.json'), ($meta | ConvertTo-Json -Depth 4), $enc)

$phasesCsv = Join-Path $dir 'phases.csv'
$satCsv = Join-Path $dir 'saturation.csv'
$runCsv = Join-Path $dir 'runtime.csv'
$varCsv = Join-Path $dir 'variants.csv'
foreach ($f in @($phasesCsv, $satCsv, $runCsv, $varCsv)) { [IO.File]::WriteAllText($f, '', $enc) }

Write-Line $phasesCsv 'program,side,run,load_compile_ms,passes_ms,commit_ms,total_ms,n_passes,passes_detail'
Write-Line $satCsv 'program,side,k,pass_ms,canonical_sha256,saturated_here'
Write-Line $runCsv 'program,config,run,wall_ms,exit'
Write-Line $varCsv 'variant,config,run,wall_ms,exit'

$sides = @{
    'cpp'  = @('std::opt')
    'lang' = @('opt::inline', 'opt::fold', 'opt::cse', 'opt::algebra', 'opt::dce')
}

function Get-Phases($prog, $pipe, $tag) {
    $tmp = Join-Path $dir ('tp_' + [guid]::NewGuid().ToString('N') + '.json')
    $args = @((Join-Path $dir $prog)) + $pipe + @('std::nop', "--time-phases=$tmp")
    $out = & $camel @args 2>&1
    $code = $LASTEXITCODE
    if ($code -ne 0 -or -not (Test-Path $tmp)) { return $null }
    $j = Get-Content $tmp -Raw | ConvertFrom-Json
    Remove-Item $tmp -Force
    $loadNs = 0; $passNs = 0; $commitNs = 0; $total = [int64]$j.total_ns
    $detail = @()
    foreach ($p in $j.phases) {
        if ($p.depth -ne 0) { continue }
        switch ($p.name) {
            'startup' { $loadNs += $p.wall_ns }
            'parse' { $loadNs += $p.wall_ns }
            'compile' { $loadNs += $p.wall_ns }
            'encode' { $loadNs += $p.wall_ns }
            'pass' { $passNs += $p.wall_ns; $detail += ($p.detail + '=' + [math]::Round($p.wall_ns / 1e6, 3)) }
            'teardown' { $commitNs += $p.wall_ns }
            default { }
        }
    }
    [pscustomobject]@{
        load_ms   = [math]::Round($loadNs / 1e6, 3)
        pass_ms   = [math]::Round($passNs / 1e6, 3)
        commit_ms = [math]::Round($commitNs / 1e6, 3)
        total_ms  = [math]::Round($total / 1e6, 3)
        n_passes  = $detail.Count
        detail    = ($detail -join ';')
    }
}

# --- (4) phase split, 1 + 10 -----------------------------------------------
$progs = @('p1_fib.cml', 'p2_expr.cml', 'p3_call.cml')
foreach ($prog in $progs) {
    foreach ($side in @('cpp', 'lang')) {
        $pipe = $sides[$side]
        for ($i = 0; $i -lt 11; $i++) {
            $r = Get-Phases $prog $pipe $side
            if ($null -eq $r) { Write-Line $phasesCsv ("{0},{1},{2},ERR,ERR,ERR,ERR,ERR,ERR" -f $prog, $side, $i); continue }
            Write-Line $phasesCsv ("{0},{1},{2},{3},{4},{5},{6},{7},{8}" -f $prog, $side, $i, $r.load_ms, $r.pass_ms, $r.commit_ms, $r.total_ms, $r.n_passes, $r.detail)
        }
        Write-Host ("[4] phases {0} {1} done" -f $prog, $side)
    }
}

# --- (4) saturation: repeat the saturating pass until the canonical graph stops changing -------
function Get-CanonicalHash($prog, $pipe) {
    $tmpdir = Join-Path $dir ('jg_' + [guid]::NewGuid().ToString('N'))
    New-Item -ItemType Directory -Path $tmpdir | Out-Null
    $args = @((Join-Path $dir $prog)) + $pipe + @('std::jgir', 'canonical=true', 'std::nop')
    $o = & $camel @args 2>&1
    $txt = ($o -join "`n")
    Remove-Item $tmpdir -Recurse -Force
    $sha = [System.Security.Cryptography.SHA256]::Create()
    $bytes = [Text.Encoding]::UTF8.GetBytes($txt)
    return ([BitConverter]::ToString($sha.ComputeHash($bytes)) -replace '-', '').ToLower()
}
foreach ($prog in $progs) {
    foreach ($side in @('cpp', 'lang')) {
        $sat = if ($side -eq 'cpp') { @('std::cxx::saturate') } else { @('opt::saturate') }
        $prev = ''
        for ($k = 1; $k -le 6; $k++) {
            $pipe = @()
            for ($n = 0; $n -lt $k; $n++) { $pipe += $sat }
            $h = Get-CanonicalHash $prog $pipe
            $ph = Get-Phases $prog $pipe $side
            $passMs = if ($ph) { $ph.pass_ms } else { 'ERR' }
            $here = if ($h -eq $prev) { 'yes' } else { 'no' }
            Write-Line $satCsv ("{0},{1},{2},{3},{4},{5}" -f $prog, $side, $k, $passMs, $h, $here)
            $prev = $h
        }
        Write-Host ("[4] saturation {0} {1} done" -f $prog, $side)
    }
}

# --- (4) runtime of the optimized program, same back end (std::fvm), 1 + 10 -------------------
$runtimeProgs = @('p2h.cml', 'p3h.cml')
$configs = [ordered]@{
    'no-opt'    = @()
    'lang-opt'  = @('opt::inline', 'opt::fold', 'opt::cse', 'opt::algebra', 'opt::dce')
    'cpp-opt'   = @('std::opt')
}
foreach ($prog in $runtimeProgs) {
    foreach ($cfg in $configs.Keys) {
        $pipe = $configs[$cfg]
        for ($i = 0; $i -lt 11; $i++) {
            $sw = [Diagnostics.Stopwatch]::StartNew()
            $args = @((Join-Path $dir $prog)) + $pipe + @('std::fvm')
            $null = & $camel @args 2>&1
            $sw.Stop()
            Write-Line $runCsv ("{0},{1},{2},{3},{4}" -f $prog, $cfg, $i, [math]::Round($sw.Elapsed.TotalMilliseconds, 1), $LASTEXITCODE)
        }
        Write-Host ("[4] runtime {0} {1} done" -f $prog, $cfg)
    }
}

# --- (5)(2) four variants, before and after optimization --------------------------------------
foreach ($v in @('v1_direct.cml', 'v2_helper.cml', 'v3_loop.cml', 'v4_match.cml')) {
    foreach ($cfg in @('no-opt', 'cpp-opt')) {
        $pipe = $configs[$cfg]
        for ($i = 0; $i -lt 11; $i++) {
            $sw = [Diagnostics.Stopwatch]::StartNew()
            $args = @((Join-Path $dir $v)) + $pipe + @('std::fvm')
            $null = & $camel @args 2>&1
            $sw.Stop()
            Write-Line $varCsv ("{0},{1},{2},{3},{4}" -f $v, $cfg, $i, [math]::Round($sw.Elapsed.TotalMilliseconds, 1), $LASTEXITCODE)
        }
        Write-Host ("[5] variant {0} {1} done" -f $v, $cfg)
    }
}

$meta.load_end = & $load
$meta.finished = (Get-Date).ToString('s')
[IO.File]::WriteAllText((Join-Path $dir 'meta.json'), ($meta | ConvertTo-Json -Depth 4), $enc)
Write-Host 'ALL DONE'