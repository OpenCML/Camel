# Runs the vmap batching program on the shared reading install; -Write records the csv.
param([Parameter(Mandatory = $true)][string]$Install, [switch]$Write, [string]$Tag = '')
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
    return [string]::Format([cultureinfo]::InvariantCulture, '{0:F1}%', $cpu)
}

$rows = New-Object System.Collections.Generic.List[object]
$log = New-Object System.Collections.Generic.List[string]
[void]$log.Add('install=' + $Install)
[void]$log.Add('binary=' + $exe + ' sha256=' + $binSha + ' libcamel=' + $dllSha)
[void]$log.Add('load_before=' + (Load-Now))
[void]$log.Add('window_start=' + (Get-Date).ToString('yyyy-MM-dd HH:mm:ss'))

for ($k = 1; $k -le 3; $k++) {
    $so = Join-Path $raw ($Tag + '-vmap-run' + $k + '.stdout.txt')
    $se = Join-Path $raw ($Tag + '-vmap-run' + $k + '.stderr.txt')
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
if ($Write) { $rows | Export-Csv -Path (Join-Path $out ('lib-compare-batching-redo' + $suffix + '.csv')) -Encoding utf8 }
$log | Set-Content -Path (Join-Path $out ('lib-compare-batching-redo' + $suffix + '.runlog.txt')) -Encoding utf8

'  === 汇总:'
$rows | Group-Object shape | ForEach-Object {
    $ns = $_.Group.ns | ForEach-Object { [int]$_ } | Sort-Object
    $med = $ns[[int][math]::Floor($ns.Count / 2)]
    '   {0,-24} n={1} median_ns={2} min={3} max={4}' -f $_.Name, $ns.Count, $med, $ns[0], $ns[$ns.Count - 1]
}
'  === 一致性:'
$log | Where-Object { $_ -match 'CONSISTENCY|load_|window_' } | ForEach-Object { '   '+$_ }
