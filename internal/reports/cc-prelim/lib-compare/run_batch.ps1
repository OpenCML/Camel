# Runs the batching program and writes D:\Temp\cc-eval\lib-compare\lib-compare-batching.csv
# (one row per timed sample) plus the raw stdout of every run under raw\.
$out = 'D:\Temp\cc-eval\lib-compare'
$raw = Join-Path $out 'raw'
New-Item -ItemType Directory -Force $raw | Out-Null
$exe = 'D:\Projects\Camel\out\latest\bin\camel.exe'
$env:CAMEL_HOME = 'D:\Projects\Camel\out\latest'
$env:PATH = "$env:CAMEL_HOME\bin;$env:PATH"

function Load-Now {
    $cpu = (Get-Counter '\Processor(_Total)\% Processor Time' -MaxSamples 3 -SampleInterval 1 -ErrorAction SilentlyContinue |
        Select-Object -ExpandProperty CounterSamples | Measure-Object -Property CookedValue -Average).Average
    if ($null -eq $cpu) { return 'n/a' }
    return [string]::Format([cultureinfo]::InvariantCulture, '{0:F1}%', $cpu)
}

$rows = New-Object System.Collections.Generic.List[object]
$log = New-Object System.Collections.Generic.List[string]
[void]$log.Add('load_before=' + (Load-Now))
[void]$log.Add('window_start=' + (Get-Date).ToString('yyyy-MM-dd HH:mm:ss'))

for ($k = 1; $k -le 3; $k++) {
    $stdoutPath = Join-Path $raw ("batching-run{0}.stdout.txt" -f $k)
    $stderrPath = Join-Path $raw ("batching-run{0}.stderr.txt" -f $k)
    $phasesPath = Join-Path $raw ("batching-run{0}.time-phases.txt" -f $k)
    $argv = @("--time-phases=$phasesPath") + @((Join-Path $out 'batch.cml')) + @('std::fvm')
    $p = Start-Process -FilePath $exe -ArgumentList $argv -PassThru -NoNewWindow `
        -RedirectStandardOutput $stdoutPath -RedirectStandardError $stderrPath
    $peak = 0
    while (-not $p.HasExited) {
        $proc = Get-Process -Id $p.Id -ErrorAction SilentlyContinue
        if ($proc) { try { if ($proc.PeakWorkingSet64 -gt $peak) { $peak = $proc.PeakWorkingSet64 } } catch { } }
        Start-Sleep -Milliseconds 5
    }
    $p.WaitForExit()
    if ($peak -eq 0) { $peak = $p.PeakWorkingSet64 }
    foreach ($line in (Get-Content $stdoutPath)) {
        if ($line -match '^BATCH_NS (\d+) (\S+) (\d+)$') {
            $rows.Add([pscustomobject]@{ backend = 'std::fvm'; shape = 'batch (one call, N=1024)'; run = $k; sample = [int]$Matches[1]; ns = [int]$Matches[3]; value = $Matches[2] })
        }
        elseif ($line -match '^LOOP_NS (\d+) (\S+) (\d+)$') {
            $rows.Add([pscustomobject]@{ backend = 'std::fvm'; shape = 'loop (1024 calls)'; run = $k; sample = [int]$Matches[1]; ns = [int]$Matches[3]; value = $Matches[2] })
        }
        elseif ($line -match '^BATCH_TOTAL ') { [void]$log.Add(('run{0}: {1}' -f $k, $line)) }
        elseif ($line -match '^LOOP_NS') { }
        elseif ($line -match '^CONSISTENCY ') { [void]$log.Add(('run{0}: {1}' -f $k, $line)) }
    }
    [void]$log.Add(('run{0}: exit={1} peak_ws_mb={2}' -f $k, $p.ExitCode, [math]::Round($peak / 1MB, 3)))
    [void]$log.Add(('run{0}: cmd={1} {2} --time-phases={3}' -f $k, $exe, (Join-Path $out 'batch.cml'), $phasesPath))
}
[void]$log.Add('window_end=' + (Get-Date).ToString('yyyy-MM-dd HH:mm:ss'))
[void]$log.Add('load_after=' + (Load-Now))

$rows | Export-Csv -Path (Join-Path $out 'lib-compare-batching.csv') -IncludeTypeInformation:$false -Encoding utf8
$log | Set-Content -Path (Join-Path $out 'lib-compare-batching.runlog.txt') -Encoding utf8

'  === 汇总:'
$rows | Group-Object shape | ForEach-Object {
    $ns = $_.Group.ns | Sort-Object
    $med = $ns[[int][math]::Floor($ns.Count / 2)]
    '   {0,-24} n={1} median_ns={2} min={3} max={4}' -f $_.Name, $ns.Count, $med, $ns[0], $ns[$ns.Count - 1]
}
'  === 一致性/命令:'
$log | ForEach-Object { '   '+$_ }