# R1 re-read: `e8-commit-cost.mjs` at 10^2..10^6, both `--commit-check` values.
#
# One command, one window. The driver prints one `E8-COST` line per (size, tier); this wrapper
# samples the machine's load at each of those lines and writes the CSV plus a meta beside it, so the
# two tables and the load series are one artefact.
#
#   pwsh -NoProfile -File D:\Temp\r1repro\run-r1.ps1 -Camel <install>\bin\camel.exe
#
# The load instrument is the one the other windows used: one one-second sample of
# `\Processor(_Total)\% Processor Time` (that is `cpu_pct`), plus the queue length (`load1`). The
# driver itself leaves `load_pct` blank on Windows on purpose; the window's is recorded here.

param(
    [Parameter(Mandatory = $true)][string]$Camel,
    [string]$OutDir = 'D:\Temp\r1repro\r1',
    [string]$Sizes = '100,1000,10000,100000,1000000',
    [int]$Reps = 10,
    [string]$Pass = 'std::nvm',
    [string]$Tree = 'D:\Projects\Camel-wt\vmap-arms'
)

$ErrorActionPreference = 'Stop'
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null

function Sample-Load {
    $cpu = $null
    $queue = $null
    try { $cpu = (Get-Counter '\Processor(_Total)\% Processor Time' -SampleInterval 1 -MaxSamples 1).CounterSamples.CookedValue } catch { $cpu = $null }
    try { $queue = (Get-Counter '\System\Processor Queue Length' -SampleInterval 1 -MaxSamples 1).CounterSamples.CookedValue } catch { $queue = $null }
    [pscustomobject]@{
        at      = (Get-Date).ToString('yyyy-MM-ddTHH:mm:ss.fffzzz')
        cpu_pct = if ($null -ne $cpu) { [math]::Round($cpu, 1) } else { '' }
        load1   = if ($null -ne $queue) { [math]::Round($queue, 1) } else { '' }
    }
}

if (-not (Test-Path $Camel)) { throw "no camel at $Camel" }
$camelItem = Get-Item $Camel
$camelSha  = (Get-FileHash $Camel -Algorithm SHA256).Hash.ToLower()
$version   = (& $Camel --version 2>&1 | Select-Object -First 1)
$infoPath  = Join-Path (Split-Path (Split-Path $Camel -Parent) -Parent) 'build-info.json'
$buildInfo = if (Test-Path $infoPath) { Get-Content $infoPath -Raw | ConvertFrom-Json } else { $null }

$treeRev = (& git -C $Tree rev-parse HEAD) -join ''
$treeDirty = @(& git -C $Tree status --porcelain -uall).Count

$csv  = Join-Path $OutDir 'runtime-cost.csv'
$meta = Join-Path $OutDir 'runtime-cost.meta.json'
$log  = Join-Path $OutDir 'runtime-cost.stdout.log'

$rows = [System.Collections.Generic.List[object]]::new()
$loads = [System.Collections.Generic.List[object]]::new()

$before = Sample-Load
$loads.Add($before)

$started = Get-Date
$text = & node (Join-Path $Tree 'benchmarks\cc\paper-data\e8-commit-cost.mjs') `
    --camel $Camel --sizes $Sizes --reps $Reps --pass $Pass --out $csv 2>&1
$text | Set-Content -LiteralPath $log -Encoding utf8
$finished = Get-Date

foreach ($line in $text) {
    $s = [string]$line
    if ($s -match '^E8-COST ') {
        $cells = $s.Substring(8).Split(',')
        $rows.Add([pscustomobject]@{
            size   = $cells[0]
            tier   = $cells[1]
            status = $cells[2]
            reps   = $cells[3]
            commit_ns      = $cells[4]
            no_edit_ns     = $cells[5]
            commit_cost_ns = $cells[6]
            wall_s = $cells[7]
        })
        $loads.Add((Sample-Load))
    }
}

$after = Sample-Load
$loads.Add($after)

$metaObject = [ordered]@{
    schema        = 1
    reading       = 'RQ1-R1 commit cost, re-read after the --commit-check all fix'
    command       = "node benchmarks/cc/paper-data/e8-commit-cost.mjs --camel $Camel --sizes $Sizes --reps $Reps --pass $Pass --out $csv"
    camel         = [ordered]@{
        path     = $camelItem.FullName
        sha256   = $camelSha
        version  = ("$version" -replace '\s+', ' ')
        revision = if ($buildInfo) { $buildInfo.revision } else { '' }
        config   = if ($buildInfo) { $buildInfo.config } else { '' }
        dirty    = if ($buildInfo) { $buildInfo.dirty } else { '' }
        builtAt  = if ($buildInfo) { $buildInfo.builtAt } else { '' }
    }
    tree          = [ordered]@{ path = $Tree; revision = $treeRev; dirty_count = $treeDirty }
    sizes         = $Sizes
    reps          = $Reps
    pass          = $Pass
    started       = $started.ToString('yyyy-MM-ddTHH:mm:ss.fffzzz')
    finished      = $finished.ToString('yyyy-MM-ddTHH:mm:ss.fffzzz')
    wall_s        = [math]::Round(($finished - $started).TotalSeconds, 1)
    load          = [ordered]@{
        instrument = '\Processor(_Total)\% Processor Time (cpu_pct) and \System\Processor Queue Length (load1), one 1 s sample per E8-COST line'
        samples    = @($loads)
    }
    rows          = @($rows)
    csv           = $csv
}
$metaObject | ConvertTo-Json -Depth 6 | Set-Content -LiteralPath $meta -Encoding utf8

Write-Host ("[r1] wall {0:N1} s, {1} row(s)" -f ($finished - $started).TotalSeconds, $rows.Count)
Write-Host ("[r1] csv  {0}" -f $csv)
Write-Host ("[r1] meta {0}" -f $meta)
foreach ($r in $rows) {
    Write-Host ("[r1] {0,8} {1,-6} {2,-8} commit={3,10} no_edit={4,10} cost={5,10} ns  wall={6,7} s" -f $r.size, $r.tier, $r.status, $r.commit_ns, $r.no_edit_ns, $r.commit_cost_ns, $r.wall_s)
}
