# Runs the vmap batching program and writes lib-compare-batching-redo.csv + runlog.
$out = 'D:\Temp\cc-eval\lib-compare\redo'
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
    $so = Join-Path $raw ("vmap-run{0}.stdout.txt" -f $k)
    $se = Join-Path $raw ("vmap-run{0}.stderr.txt" -f $k)
    $p = Start-Process -FilePath $exe -ArgumentList @((Join-Path $out 'batch_vmap.cml'), 'std::fvm') -PassThru -NoNewWindow `
        -RedirectStandardOutput $so -RedirectStandardError $se
    $p.WaitForExit()
    foreach ($line in (Get-Content $so)) {
        if ($line -match '^BATCH_NS (\d+) (\d+)$') {
            $rows.Add([pscustomobject]@{ shape = 'vmap (one call, N=1024)'; run = $k; sample = [int]$Matches[1]; ns = [int]$Matches[2] })
        }
        elseif ($line -match '^LOOP_NS (\d+) (\d+)$') {
            $rows.Add([pscustomobject]@{ shape = 'loop (1024 calls)'; run = $k; sample = [int]$Matches[1]; ns = [int]$Matches[2] })
        }
        elseif ($line -match '^(CONSISTENCY|WARM) ') { [void]$log.Add(('run{0}: {1}' -f $k, $line)) }
    }
    [void]$log.Add(('run{0}: exit={1}' -f $k, $p.ExitCode))
}
[void]$log.Add('window_end=' + (Get-Date).ToString('yyyy-MM-dd HH:mm:ss'))
[void]$log.Add('load_after=' + (Load-Now))
$rows | Export-Csv -Path (Join-Path $out 'lib-compare-batching-redo.csv') -Encoding utf8
$log | Set-Content -Path (Join-Path $out 'lib-compare-batching-redo.runlog.txt') -Encoding utf8

'  === 汇总:'
$rows | Group-Object shape | ForEach-Object {
    $ns = $_.Group.ns | ForEach-Object { [int]$_ } | Sort-Object
    $med = $ns[[int][math]::Floor($ns.Count / 2)]
    '   {0,-24} n={1} median_ns={2} min={3} max={4}' -f $_.Name, $ns.Count, $med, $ns[0], $ns[$ns.Count - 1]
}
'  === 一致性:'
$log | Where-Object { $_ -match 'CONSISTENCY|load_|window_' } | ForEach-Object { '   '+$_ }