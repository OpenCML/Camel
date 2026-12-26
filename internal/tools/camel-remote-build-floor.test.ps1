# The floor under `-BuildJobs`: a caller may name a narrower build, but never one below
# four. The cases run the tool far enough to reach its argument check and no further, so
# nothing is transferred and no build starts.

$ErrorActionPreference = 'Stop'
$tool = Join-Path $PSScriptRoot 'camel-remote.ps1'

$checks = 0
$failed = 0
function Check($name, [bool]$ok, $detail) {
    $script:checks++
    if ($ok) { Write-Host "PASS  $name" } else {
        $script:failed++
        Write-Host "FAIL  $name"
        if ($detail) { Write-Host "      $detail" }
    }
}

# The PowerShell this machine has: Windows alone comes with `powershell`, other systems with `pwsh`.
$psExe = if (Get-Command pwsh -ErrorAction SilentlyContinue) { 'pwsh' } else { 'powershell.exe' }

# 1, 2 and 3 are refused, each with the floor named.
foreach ($width in 1, 2, 3) {
    $out = (& $psExe -NoProfile -File $tool -Path $PSScriptRoot -BuildJobs $width 2>&1 | Out-String)
    Check "-BuildJobs $width is refused" ($LASTEXITCODE -eq 2) "exit=$LASTEXITCODE"
    Check "-BuildJobs $width says the floor is four" ($out -match 'never lower than 4') $out.Trim()
}

# 0 (the default) is not the floor case: the tool goes on to read the tree and the plan,
# which on this workstation means it reports what it was not given rather than the floor.
$out0 = (& $psExe -NoProfile -File $tool -Path $PSScriptRoot -BuildJobs 0 2>&1 | Out-String)
Check '-BuildJobs 0 is not refused as below the floor' ($LASTEXITCODE -ne 2 -or $out0 -notmatch 'never lower than 4') "exit=$LASTEXITCODE $($out0.Trim())"

Write-Host ""
Write-Host "$checks checks, $failed failed"
exit ([int]([bool]$failed))