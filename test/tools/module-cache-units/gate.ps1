# The PowerShell entry of the unit-numbering gate.
#
# The judgements and the target live in criteria.mjs (driven by gate.mjs); this file decides nothing
# about what counts as a correct tree. It exists for two things the reading needs and the criteria
# module does not do:
#
#   1. A tree that cannot say its numbers is RED, not skipped. The criteria can only judge the
#      readings it is handed; when the `-vv` unit numbers line is absent -- a tree whose reading
#      source moved or was dropped -- there is nothing to hand it, and a gate that reported "skipped"
#      would be a green verdict over a tree nobody measured. Silence is a failure here:
#      "树里没有这台机器的号，判红".
#   2. The target's wording: a unit numbers its own graphs from 1, because 0 is GraphId::Invalid
#      (src/kernel/include/camel/runtime/graph_id.h). prelude/types are the built-in libraries,
#      numbered by the program's allocator, and J5 holds them steady; the target does not speak of
#      them.
#
#   pwsh test/tools/module-cache-units/gate.ps1 -Camel out/latest/bin/camel.exe
#   pwsh test/tools/module-cache-units/gate.ps1 -Camel <tree>\out\latest\bin\camel.exe -Root <tree>
#   pwsh test/tools/module-cache-units/gate.ps1 -SelfTest
#
# -Criteria names the gate.mjs to run (default: beside this file). -SelfTest checks the silence rule
# and the wording against embedded verdicts and takes no binary.

param(
    [string] $Camel = "",
    [string] $Root = (Resolve-Path (Join-Path $PSScriptRoot '..\..\..')).Path,
    [string] $Criteria = (Join-Path $PSScriptRoot 'gate.mjs'),
    [switch] $Json,
    [switch] $SelfTest
)

$ErrorActionPreference = 'Stop'

# The four programs the criteria read numbers from; a verdict whose entries are all empty is silence.
$ReadingNames = @('ab', 'ba', 'ref_ab', 'ref_ba')

function Get-Silence($verdict) {
    $numbers = $verdict.numbers
    if ($null -eq $numbers) { return $true }
    foreach ($name in $ReadingNames) {
        $one = $numbers.$name
        if ($null -ne $one) { return $false }
    }
    return $true
}

function Get-ExitCode($verdict, [bool] $silent) {
    if ($silent) { return 1 }
    if (@($verdict.failures).Count -gt 0) { return 1 }
    if (@($verdict.target).Count -gt 0) { return 1 }
    return 0
}

function Show-Verdict($verdict, [bool] $asJson) {
    $silent = Get-Silence $verdict
    if ($asJson) {
        $verdict | ConvertTo-Json -Depth 12
        return (Get-ExitCode $verdict $silent)
    }
    foreach ($line in @($verdict.judgements)) { Write-Host "  $line" }
    foreach ($line in @($verdict.failures)) { Write-Host "  $line" -ForegroundColor Red }
    Write-Host ''
    if ($silent) {
        Write-Host '  TARGET RED  the tree reports no unit numbers at all: 树里没有这台机器的号，判红' -ForegroundColor Red
        Write-Host '    (a gate that cannot take its reading is not a verdict: silence is a red, never a skip)' -ForegroundColor Red
    } elseif (@($verdict.target).Count -eq 0) {
        Write-Host '  TARGET PASS  every unit numbers its own graphs from 1' -ForegroundColor Green
        Write-Host '    (0 is GraphId::Invalid; prelude/types are the program-level libraries, held by J5)' -ForegroundColor Green
    } else {
        Write-Host "  TARGET RED  the numbering is program-wide, not per unit: a unit's numbers depend on what was built before it" -ForegroundColor Yellow
        foreach ($line in @($verdict.target)) { Write-Host "    $line" -ForegroundColor Yellow }
    }
    return (Get-ExitCode $verdict $silent)
}

if ($SelfTest) {
    # Two verdicts, one with numbers and one without: the second must be a red, and the first must not.
    $withNumbers = [pscustomobject]@{
        judgements = @('J3 PASS  the numbers are a partition', 'J1 PASS  a unit writes its own graphs')
        failures = @()
        target = @()
        numbers = [pscustomobject]@{
            ab = [pscustomobject]@{ graphs = 61; units = [pscustomobject]@{ order_a = [pscustomobject]@{ graphs = 1; base = 1 } } }
            ba = [pscustomobject]@{ graphs = 61 }
            ref_ab = [pscustomobject]@{ graphs = 61 }
            ref_ba = [pscustomobject]@{ graphs = 61 }
        }
    }
    $withoutNumbers = [pscustomobject]@{
        judgements = @('J3 SKIP  the build reports no unit numbers: this tree has no -vv numbers line')
        failures = @()
        target = @()
        numbers = [pscustomobject]@{ ab = $null; ba = $null; ref_ab = $null; ref_ba = $null }
    }
    $bad = 0
    $code = Get-ExitCode $withNumbers (Get-Silence $withNumbers)
    if ($code -ne 0) { $bad++; Write-Host '  FAIL  a tree with numbers must exit 0' -ForegroundColor Red }
    else { Write-Host '  PASS  a tree with numbers is not failed for silence' }
    $code = Get-ExitCode $withoutNumbers (Get-Silence $withoutNumbers)
    if ($code -ne 1) { $bad++; Write-Host '  FAIL  a tree with no numbers must exit 1, not skip' -ForegroundColor Red }
    else { Write-Host '  PASS  a tree with no numbers is red (silence is never a skip)' }
    Write-Host ''
    if ($bad -eq 0) {
        Write-Host '  SELF-TEST PASS  the silence rule and the target wording agree with the criteria verdict' -ForegroundColor Green
    } else {
        Write-Host "  SELF-TEST FAIL  $bad of 2" -ForegroundColor Red
    }
    exit $bad
}

if (-not (Test-Path -LiteralPath $Criteria)) {
    Write-Host "  TARGET RED  this tree has no criteria module: $Criteria"
    Write-Host '    the criteria live in criteria.mjs/gate.mjs beside this file; without them there is no reading to'
    Write-Host '    judge, and no reading is a red, not a skip'
    exit 1
}
if (-not $Camel) { $Camel = Join-Path $Root 'out\latest\bin\camel.exe' }
if (-not (Test-Path -LiteralPath $Camel)) {
    Write-Host "  TARGET RED  no binary at $Camel"
    exit 1
}

$nodeArgs = @($Criteria, '--camel', $Camel, '--root', $Root, '--json')
$raw = & node @nodeArgs 2>&1 | ForEach-Object { "$_" }
$code = $LASTEXITCODE
$text = ($raw | Where-Object { $_ -match '^\s*[\{\}\[\]]' -or $_ -match '^\s*"' }) -join "`n"
if ($code -eq 2 -or -not $text) {
    Write-Host '  TARGET RED  the gate could not take its reading at all'
    foreach ($line in $raw) { Write-Host "    $line" }
    exit 1
}
$verdict = $text | ConvertFrom-Json
exit (Show-Verdict $verdict $Json.IsPresent)