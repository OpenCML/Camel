# What `camel-remote.ps1` sends the host as `run.sh`, read without a host.
#
# The run script is a double-quoted here-string assigned to `$remoteScript` and written out as a file
# (the file is the reason: a string piped into `ssh bash -s` arrives with the pipe's encoding, and a CR
# before a newline makes `exit 0` fail with "numeric argument required"). Its failures are not logic
# failures -- the PowerShell around it is right and the bash the host receives is wrong. Two of the
# ways that has happened:
#
#   * an escaping mistake: a bash `$` written without its backtick is interpolated by PowerShell and
#     arrives as an empty string, and a backtick before a newline eats the newline;
#   * a variable that is not assigned on this path: it interpolates to the empty string, so the host
#     receives a script with a hole where a path, a bound or a flag name should be.
#
# So the script is read here and checked as a script: the here-string form and the write that keeps
# its bytes, the lines it must carry verbatim (the `set -u` it opens with, the tree and scratch paths,
# the in-band exit marker), every PowerShell variable it interpolates being one this file assigns, and
# -- with Git for Windows' bash on this machine -- `bash -n` accepting the generated text once each
# interpolation stands in as a word. Nothing is sent anywhere, no checkout is touched, and nothing is
# built.
#
# The push step is checked on the same reading because it decides which run this script belongs to:
# the push is tried twice, and the script has to be the same bytes whichever try carried it, so the
# generated script may name none of the push step's variables.
#
#   pwsh -NoProfile -File internal/tools/camel-remote-run-script.test.ps1

[CmdletBinding()]
param(
    # Keep the generated script for inspection.
    [switch]$Keep
)

$ErrorActionPreference = 'Stop'

$script:failed = 0
$script:checked = 0
$script:skipped = 0

function Check {
    param([string]$Name, [bool]$Ok, [string]$Detail = '')
    $script:checked++
    if ($Ok) {
        Write-Host "  PASS  $Name"
    } else {
        $script:failed++
        Write-Host "  FAIL  $Name"
        if ($Detail) { foreach ($line in ($Detail -split "`n")) { Write-Host "        $line" } }
    }
}

function Skip {
    param([string]$Name, [string]$Why)
    $script:skipped++
    Write-Host "  SKIP  $Name -- $Why"
}

$toolPath = Join-Path $PSScriptRoot 'camel-remote.ps1'
if (-not (Test-Path -LiteralPath $toolPath)) {
    Write-Host "  FAIL  the tool is beside this test"
    Write-Host "1 checks, 1 failed"
    exit 1
}

$tokens = $null
$parseErrors = $null
$toolAst = [System.Management.Automation.Language.Parser]::ParseFile($toolPath, [ref]$tokens, [ref]$parseErrors)

# --- the run script, as the tool writes it -----------------------------------------------
$assignments = @($toolAst.FindAll({
            param($node)
            $node -is [System.Management.Automation.Language.AssignmentStatementAst] -and
            $node.Left -is [System.Management.Automation.Language.VariableExpressionAst] -and
            $node.Left.VariablePath.UserPath -eq 'remoteScript'
        }, $true))
Check 'the tool assigns $remoteScript exactly once' ($assignments.Count -eq 1) "found $($assignments.Count)"

$scriptNode = $null
if ($assignments.Count -eq 1) { $scriptNode = $assignments[0].Right.Expression }
Check 'the run script is a here-string, so its bytes are written as they were written here' `
    (($null -ne $scriptNode) -and
     ($scriptNode -is [System.Management.Automation.Language.ExpandableStringExpressionAst]) -and
     ($scriptNode.StringConstantType.ToString() -eq 'DoubleQuotedHereString')) `
    "the assignment's right side is a $($scriptNode.GetType().Name)"

$rawText = if ($null -ne $scriptNode) { $scriptNode.Extent.Text } else { '' }
$bodyStart = $rawText.IndexOf("`n") + 1
$bodyEnd = $rawText.LastIndexOf("`n" + '"@')
Check 'the here-string is closed by its own delimiter on a line of its own' `
    ($bodyStart -gt 0 -and $bodyEnd -gt $bodyStart) `
    "the text around the terminator is [$($rawText.Substring([Math]::Max(0, $rawText.Length - 6)))]"

$body = if ($bodyEnd -gt $bodyStart) { $rawText.Substring($bodyStart, $bodyEnd - $bodyStart) } else { '' }

# The write that keeps the bytes: the script is turned into LF and written as UTF-8 without a BOM.
$writeText = @($toolAst.FindAll({
            param($node)
            $node -is [System.Management.Automation.Language.InvokeMemberExpressionAst] -and
            $node.Member -is [System.Management.Automation.Language.StringConstantExpressionAst] -and
            $node.Member.Value -eq 'WriteAllText' -and
            ($node.Extent.Text -match 'remoteScript')
        }, $true))
Check 'the here-string is written to run.sh as a file, not piped as a string' ($writeText.Count -ge 1) `
    "found $($writeText.Count) write(s)"
$writeSource = if ($writeText.Count -ge 1) { $writeText[0].Extent.Text } else { '' }
Check 'the write turns the script into LF, so no CR reaches the host' ($writeSource -match '`r`n') `
    $writeSource
Check 'the write is UTF-8 without a BOM, so the first byte is a byte of the script' `
    ($writeSource -match 'UTF8Encoding\(\$false\)') $writeSource

# --- the lines the host has to receive verbatim ------------------------------------------
# `set -u` and not `set -e`: the run's exit code travels in-band on its own last line, and a stage
# that ends non-zero has its code read and carried by the script itself -- `set -e` would end the
# session before the marker line and the caller would hear no code at all.
$firstLine = ($body -split "`n")[0]
Check 'the script opens with set -u' ($firstLine.Trim() -eq 'set -u') "the first line is [$firstLine]"

$keyLines = [ordered]@{
    'the tree it works in'          = 'R=`$HOME/camel-work/$name'
    'the scratch directory it removes at the end' = "cd /tmp && rm -rf '`$remoteScratch'"
    'the phases directory it removes with the scratch' = "rm -rf '`$remoteScratch' '`$remoteScratch-phases'"
    'the in-band exit marker'       = 'echo "__CAMEL_REMOTE_EXIT__=`$code"'
    'the exit that follows the marker' = 'exit `$code'
    'the marker a failed tree prints' = '__CAMEL_REMOTE_TREE_FAILED__'
    'the marker the checkers open with' = '__CAMEL_REMOTE_CHECKS_START__'
    'the marker a red checker prints' = '__CAMEL_REMOTE_CHECKS_FAILED__'
    "where a killed run's output is kept" = '`$HOME/$($cfg.hostWorkRoot)/.remote-runs'
}
foreach ($key in $keyLines.Keys) {
    $literal = $keyLines[$key]
    Check "the script carries $key" ($body.Contains($literal)) "missing: $literal"
}

# The gpu observation is a block of its own -- assigned to `$gpuBlock` and interpolated into the script
# above -- so its lines are read on that text. `bash -n` on the whole script still sees them, and the
# block is where the host's CUDA answer decides whether the sweep exists at all.
$gpuAssignments = @($toolAst.FindAll({
            param($node)
            $node -is [System.Management.Automation.Language.AssignmentStatementAst] -and
            $node.Left -is [System.Management.Automation.Language.VariableExpressionAst] -and
            $node.Left.VariablePath.UserPath -eq 'gpuBlock' -and
            $node.Right -is [System.Management.Automation.Language.CommandExpressionAst] -and
            $node.Right.Expression -is [System.Management.Automation.Language.ExpandableStringExpressionAst]
        }, $true))
Check 'the gpu observation is generated as one block' ($gpuAssignments.Count -eq 1) "found $($gpuAssignments.Count)"
$gpuText = if ($gpuAssignments.Count -eq 1) { $gpuAssignments[0].Right.Expression.Extent.Text } else { '' }
$gpuLines = [ordered]@{
    'the probe that asks the host for a CUDA device'   = 'node test/tools/have-cuda-device.mjs 0'
    'the marker a host with no CUDA device prints'     = '__CAMEL_REMOTE_GPU_NOT_APPLICABLE__'
    'the reading that replaces the sweep on that host' = 'state=not-applicable mode=report'
}
foreach ($key in $gpuLines.Keys) {
    $literal = $gpuLines[$key]
    Check "the gpu block carries $key" ($gpuText.Contains($literal)) "missing: $literal"
}

# The gpu observation has no switch: whether a host has a device is the host's answer, asked once in
# the script above. A caller-side switch would be a second place where that fact is recorded, and the
# two would drift -- so the tool may not carry one at all, neither as a parameter nor as a mention.
# The switch's own name is spelled in two pieces here, so that a search for it finds the places it is
# used and not the check that it is gone.
$toolText = [System.IO.File]::ReadAllText($toolPath)
$goneSwitch = '-NoGpu' + 'Watch'
Check 'the tool carries no gpu switch: the host answers for itself' `
    (-not $toolText.Contains($goneSwitch) -and -not $toolText.Contains('$NoGpu' + 'Watch')) `
    'a caller-side gpu switch survived in camel-remote.ps1'

# --- every PowerShell variable it interpolates is one this file assigns --------------------
# An unassigned variable interpolates to the empty string: the host then receives a script with a
# hole where a path, a bound or a flag name should be, and the failure shows up as bash syntax or as
# a message about something else entirely. The set below is every name the file can bind -- a
# parameter, an assignment (including a tuple's parts), a loop variable, or a catch's `$_` -- plus
# the automatic names PowerShell binds itself.
$automatic = @(
    '_', 'args', 'Error', 'false', 'input', 'IsLinux', 'IsMacOS', 'IsWindows', 'LASTEXITCODE',
    'Matches', 'MyInvocation', 'null', 'OFS', 'PID', 'PSBoundParameters', 'PSCmdlet', 'PSItem',
    'PSScriptRoot', 'PSVersionTable', 'true', 'this'
)
$bound = New-Object 'System.Collections.Generic.HashSet[string]' ([StringComparer]::OrdinalIgnoreCase)
foreach ($parameter in $toolAst.ParamBlock.Parameters) { [void]$bound.Add($parameter.Name.VariablePath.UserPath) }
$binders = @($toolAst.FindAll({
            param($node)
            ($node -is [System.Management.Automation.Language.AssignmentStatementAst]) -or
            ($node -is [System.Management.Automation.Language.ForEachStatementAst]) -or
            ($node -is [System.Management.Automation.Language.ParamBlockAst]) -or
            ($node -is [System.Management.Automation.Language.ForStatementAst])
        }, $true))
foreach ($binder in $binders) {
    if ($binder -is [System.Management.Automation.Language.AssignmentStatementAst]) {
        $lefts = if ($binder.Left -is [System.Management.Automation.Language.ArrayLiteralAst]) {
            @($binder.Left.Elements)
        } else { @($binder.Left) }
        foreach ($left in $lefts) {
            if ($left -is [System.Management.Automation.Language.VariableExpressionAst]) {
                [void]$bound.Add($left.VariablePath.UserPath)
            }
        }
    } elseif ($binder -is [System.Management.Automation.Language.ForEachStatementAst]) {
        [void]$bound.Add($binder.Variable.VariablePath.UserPath)
    } elseif ($binder -is [System.Management.Automation.Language.ForStatementAst]) {
        foreach ($initializer in @($binder.Initializer)) {
            if ($initializer -is [System.Management.Automation.Language.AssignmentStatementAst] -and
                $initializer.Left -is [System.Management.Automation.Language.VariableExpressionAst]) {
                [void]$bound.Add($initializer.Left.VariablePath.UserPath)
            }
        }
    } else {
        foreach ($parameter in $binder.Parameters) { [void]$bound.Add($parameter.Name.VariablePath.UserPath) }
    }
}

$interpolated = @()
if ($null -ne $scriptNode) {
    $interpolated = @($scriptNode.NestedExpressions |
            Where-Object { $_ -is [System.Management.Automation.Language.VariableExpressionAst] } |
            ForEach-Object { $_.VariablePath.UserPath })
}
$unknown = @($interpolated | Sort-Object -Unique | Where-Object { -not $bound.Contains($_) -and $automatic -notcontains $_ })
Check 'every variable the script interpolates is one this file binds' ($unknown.Count -eq 0) `
    ("interpolated but never assigned: " + ($unknown -join ', '))
Check 'the script interpolates the names a run cannot do without' `
    (($interpolated -contains 'name') -and ($interpolated -contains 'remoteScratch') -and
     ($interpolated -contains 'verifyTag') -and ($interpolated -contains 'checkBlocks')) `
    ($interpolated | Sort-Object -Unique) -join ', '

# --- a comment is text, not a template ----------------------------------------------------
# The check above stops at a name this file never assigns. A comment that interpolates a name it does
# assign passes it, and the host then receives this run's value in the middle of a sentence: the run
# script's own sentence `# Each slot is a file under `$slot_dir` held with `flock`` reached the host as
# `# Each slot is a file under  held with `flock`` -- the name was unbound that time, which is the only
# reason the check above saw it. So the property is read as text, and it is a property of every
# expandable here-string in the tool, not of the run script alone (a comment in the gpu block goes to
# the host the same way): a comment line is compared with the line the template wrote, and a difference
# is this run's value landing in a sentence -- never a wording preference.
function ResolveHereStringEscapes {
    param([string]$Text)
    $one = $Text.Replace('``', [string][char]1)
    $one = $one -replace '`\r?\n', [char]10
    $one = [regex]::Replace($one, '`(.)', '$1')
    return $one.Replace([string][char]1, '`')
}

# The comment lines of one expandable here-string that carry an interpolation, each with the two
# versions a reader needs: the line as the template wrote it (escapes resolved, names left as names)
# and the line as the host receives it (each name replaced by `<name>`, which is where this run's value
# lands). A comment line with no interpolation gives the same bytes on both sides and is not reported.
function InterpolatedCommentLines {
    param($HereString)
    $raw = $HereString.Extent.Text
    $start = $raw.IndexOf("`n") + 1
    $end = $raw.LastIndexOf("`n" + '"@')
    if ($end -le $start) { return @() }
    $text = $raw.Substring($start, $end - $start)
    $offset = $HereString.Extent.StartOffset + $start
    $found = @()
    foreach ($node in $HereString.NestedExpressions) {
        $at = $node.Extent.StartOffset - $offset
        if ($at -lt 0 -or $at -gt $text.Length) { continue }
        $found += @{ Start = $at; End = $node.Extent.EndOffset - $offset; Source = $node.Extent.Text }
    }
    $lines = [regex]::Split($text, "\r?\n")
    $lineStarts = @(0) + @([regex]::Matches($text, "\r?\n") | ForEach-Object { $_.Index + $_.Length })
    $offenders = @()
    for ($i = 0; $i -lt $lines.Count; $i++) {
        $lineStart = $lineStarts[$i]
        $lineEnd = $lineStart + $lines[$i].Length
        if ($lines[$i] -notmatch '^\s*#') { continue }
        $onLine = @($found | Where-Object { $_.Start -ge $lineStart -and $_.Start -lt $lineEnd })
        if ($onLine.Count -eq 0) { continue }
        $written = ResolveHereStringEscapes $lines[$i]
        $sent = $lines[$i]
        foreach ($mark in ($onLine | Sort-Object { $_.Start } -Descending)) {
            $a = $mark.Start - $lineStart
            $b = $mark.End - $lineStart
            $sent = $sent.Substring(0, $a) + '<' + $mark.Source + '>' + $sent.Substring($b)
        }
        $offenders += [pscustomobject]@{
            ToolLine   = $HereString.Extent.StartLineNumber + 1 + $i
            ScriptLine = $i + 1
            Written    = $written
            Sent       = ResolveHereStringEscapes $sent
        }
    }
    return $offenders
}

$expandable = @($toolAst.FindAll({
            param($node)
            ($node -is [System.Management.Automation.Language.ExpandableStringExpressionAst]) -and
            ($node.StringConstantType.ToString() -eq 'DoubleQuotedHereString')
        }, $true))
Check 'the tool has the expandable here-strings this check reads' ($expandable.Count -ge 2) "found $($expandable.Count)"
# A here-string whose own terminator is not found would be skipped in silence, and a skipped
# here-string is a comment nobody checked: so the body of each one is read, or said to be unreadable.
$readable = @($expandable | Where-Object { $_.Extent.Text.IndexOf("`n" + '"@') -gt 0 })
Check 'every expandable here-string is read as a body by this check' `
    ($readable.Count -eq $expandable.Count) "$($readable.Count) of $($expandable.Count) readable"
$interpolatingComments = @($expandable | ForEach-Object { InterpolatedCommentLines $_ })
Check 'no comment line of an expandable here-string interpolates anything' ($interpolatingComments.Count -eq 0) `
    (($interpolatingComments | ForEach-Object {
                "camel-remote.ps1:$($_.ToolLine) (line $($_.ScriptLine) of that here-string): " +
                "the template writes [$($_.Written)]; the host receives [$($_.Sent)]"
            }) -join "`n")

# The check has to be able to fail, and on both shapes the file has had: a comment naming a variable
# this file never assigns (the slot sentence, before its `$` was escaped) and a comment naming one it
# *does* assign -- which the check above cannot see at all. The second is the one that says this check
# is about the text and not about the binding.
$hereStringOf = {
    param([string]$Text)
    $tokens = $null
    $errors = $null
    $parsed = [System.Management.Automation.Language.Parser]::ParseInput($Text, [ref]$tokens, [ref]$errors)
    return @($parsed.FindAll({
                param($node)
                ($node -is [System.Management.Automation.Language.ExpandableStringExpressionAst]) -and
                ($node.StringConstantType.ToString() -eq 'DoubleQuotedHereString')
            }, $true))[0]
}
$unboundFixture = & $hereStringOf @'
$x = @"
# build. Each slot is a file under ``$slot_dir`` held with ``flock``: the kernel drops a
"@
'@
$boundFixture = & $hereStringOf @'
$verifyTag = 'r7f2ee5f853'
$x = @"
# the tag this run pushed is ``$verifyTag``
"@
'@
$unboundCaught = @(InterpolatedCommentLines $unboundFixture)
$boundCaught = @(InterpolatedCommentLines $boundFixture)
Check 'a comment naming a variable this file never assigns is caught, with the line and both versions' `
    ($unboundCaught.Count -eq 1 -and $unboundCaught[0].ScriptLine -eq 1 -and
     $unboundCaught[0].Written -match 'under `\$slot_dir` held' -and
     $unboundCaught[0].Sent -match 'under `<\$slot_dir>` held') `
    (($unboundCaught | ForEach-Object { "the template writes [$($_.Written)]; the host receives [$($_.Sent)]" }) -join "`n")
Check 'a comment naming a variable this file does assign is caught too, which the binding check cannot do' `
    ($boundCaught.Count -eq 1 -and $bound.Contains('verifyTag') -and
     $boundCaught[0].Written -match '\$verifyTag' -and $boundCaught[0].Sent -match '<\$verifyTag>') `
    ("the name is bound here: " + $bound.Contains('verifyTag') + "; " +
        (($boundCaught | ForEach-Object { "the template writes [$($_.Written)]; the host receives [$($_.Sent)]" }) -join "`n"))

# The sibling property: a comment line is text, and the renderer must not turn an escape in it into a
# line break. `n` is a break and `r` is a break, so a comment that quotes a name starting with either
# letter -- `none`, a `resident_graph_transfers` -- arrives with the sentence cut in two, and the piece
# after the break (`one forever: ...`) is a command the host runs. The two properties read the same
# lines and ask different questions -- the one above asks whether a name landed in a sentence, this one
# asks whether an escape moved a line -- so they are two checks and not one.
function RenderedText {
    param([string]$Text)
    $out = New-Object System.Text.StringBuilder
    $i = 0
    while ($i -lt $Text.Length) {
        $c = $Text[$i]
        if ($c -ne '`') { [void]$out.Append($c); $i++; continue }
        if ($i + 1 -ge $Text.Length) { $i++; continue }
        $n = $Text[$i + 1]
        if ($n -eq '`') { [void]$out.Append('`'); $i += 2; continue }
        if ($n -eq 'n') { [void]$out.Append("`n"); $i += 2; continue }
        if ($n -eq 'r') { [void]$out.Append("`r"); $i += 2; continue }
        if ($n -eq "`n") { $i += 2; continue }
        if ($n -eq "`r") { if ($i + 2 -lt $Text.Length -and $Text[$i + 2] -eq "`n") { $i += 3 } else { $i += 2 }; continue }
        if ($n -eq 'u' -and $i + 2 -lt $Text.Length -and $Text[$i + 2] -eq '{') {
            $close = $Text.IndexOf('}', $i + 3)
            if ($close -gt 0) {
                $hex = $Text.Substring($i + 3, $close - $i - 3)
                $code = 0
                if ([int]::TryParse($hex, [System.Globalization.NumberStyles]::HexNumber, $null, [ref]$code) -and $code -le 0x10FFFF) {
                    try { [void]$out.Append([char]::ConvertFromUtf32($code)); $i = $close + 1; continue } catch { }
                }
            }
        }
        [void]$out.Append($n); $i += 2
    }
    return $out.ToString()
}

# The comment lines of every expandable here-string with the text each one renders as; a comment whose
# rendering carries a break is the instrument writing a command where the author wrote a comment.
function CommentLinesTakingALine {
    param($HereStrings)
    $offenders = @()
    $seen = 0
    foreach ($hereString in $HereStrings) {
        $raw = $hereString.Extent.Text
        $start = $raw.IndexOf("`n") + 1
        $end = $raw.LastIndexOf("`n" + '"@')
        if ($end -le $start) { continue }
        $text = $raw.Substring($start, $end - $start)
        $lines = [regex]::Split($text, "\r?\n")
        for ($i = 0; $i -lt $lines.Count; $i++) {
            if ($lines[$i] -notmatch '^\s*#') { continue }
            $seen++
            $rendered = RenderedText $lines[$i]
            if ($rendered -notmatch "[`r`n]") { continue }
            $shown = ''
            foreach ($ch in $rendered.ToCharArray()) {
                if ($ch -eq "`n") { $shown += '<LF>' }
                elseif ($ch -eq "`r") { $shown += '<CR>' }
                else { $shown += $ch }
            }
            $offenders += [pscustomobject]@{
                ToolLine   = $hereString.Extent.StartLineNumber + 1 + $i
                ScriptLine = $i + 1
                Written    = $lines[$i]
                Rendered   = $shown
            }
        }
    }
    return [pscustomobject]@{ Seen = $seen; Offenders = $offenders }
}

$commentLines = CommentLinesTakingALine $expandable
Check 'a comment line of an expandable here-string renders as one line, as the template wrote it' `
    ($commentLines.Offenders.Count -eq 0 -and $commentLines.Seen -gt 0) `
    ("$($commentLines.Seen) comment line(s) read; " +
        (($commentLines.Offenders | ForEach-Object {
                    "camel-remote.ps1:$($_.ToolLine) (line $($_.ScriptLine) of that here-string): " +
                    "the template writes [$($_.Written)]; it renders as [$($_.Rendered)]"
                }) -join "`n"))

# --- the generated script, resolved and parsed by bash ------------------------------------
# Each interpolation stands in as one word (which is what an empty one would not be), the
# PowerShell escapes are resolved the way the engine resolves them, and what is left is the text the
# host would run. A `$(...)` that survives this is a command substitution written for bash.
$generated = $body
$nested = @($scriptNode.NestedExpressions) | Sort-Object { $_.Extent.StartOffset } -Descending
foreach ($node in $nested) {
    $start = $node.Extent.StartOffset - $scriptNode.Extent.StartOffset - $bodyStart
    $length = $node.Extent.EndOffset - $node.Extent.StartOffset
    if ($start -ge 0 -and ($start + $length) -le $generated.Length) {
        $generated = $generated.Substring(0, $start) + 'x' + $generated.Substring($start + $length)
    }
}
$generated = $generated.Replace('``', [string][char]1)
$generated = $generated -replace '`\r?\n', [char]10
$generated = [regex]::Replace($generated, '`(.)', '$1')
$generated = $generated.Replace([string][char]1, '`')
$generated = $generated.Replace("`r`n", "`n")

# A backtick the host has to see is one the source wrote as two: a comment quoting a shell's `` `...` ``
# is the case, and its escape resolves to the one backtick it was written as. Any other surviving
# backtick is an escape that did not resolve to the character the host needs.
$doubled = ([regex]::Matches($body, '``')).Count
$leftover = ([regex]::Matches($generated, '`')).Count
Check 'resolving the escapes leaves only the backticks the text wrote as two' ($leftover -eq $doubled) `
    "$leftover backtick(s) left, $doubled written doubled"
# Every `$(...)` the host runs is one this file escaped for it. A PowerShell subexpression is
# substituted above, so a surviving one means the text was written for the wrong engine -- and a
# lost one means a bash command substitution was interpolated away.
$hostSubstitutions = ([regex]::Matches($generated, '\$\(')).Count
$escapedForHost = ([regex]::Matches($body, '`\$\(')).Count
Check 'the script hands the host the command substitutions it wrote, all of them' `
    ($hostSubstitutions -eq $escapedForHost) "host sees $hostSubstitutions, the source escaped $escapedForHost"

$scratch = Join-Path ([IO.Path]::GetTempPath()) ('camel-run-script-' + [guid]::NewGuid().ToString('N').Substring(0, 8))
New-Item -ItemType Directory -Path $scratch -Force | Out-Null
try {
    $generatedFile = Join-Path $scratch 'run.sh'
    [System.IO.File]::WriteAllText($generatedFile, $generated + "`n", (New-Object System.Text.UTF8Encoding($false)))
    Check 'the generated text is the run script and not a stub' ($generated.Length -gt 40000) `
        "$($generated.Length) characters"

    $bash = $null
    try {
        . (Join-Path $PSScriptRoot 'git-bash.ps1')
        $bash = Get-GitBash
    } catch {
        $bash = $null
    }
    if ($bash) {
        $bashErrors = @(& $bash -n $generatedFile 2>&1)
        Check 'bash -n accepts the generated script' ($LASTEXITCODE -eq 0) ($bashErrors -join "`n")
        if ($Keep) { Write-Host "  INFO  the script checked: $generatedFile" }
    } else {
        Skip 'bash -n accepts the generated script' 'no Git for Windows bash on this machine'
    }
} finally {
    if (-not $Keep) { Remove-Item -LiteralPath $scratch -Recurse -Force -ErrorAction SilentlyContinue }
}

# --- the push step cannot change which script the host gets --------------------------------
# The push is tried twice, five seconds apart. The script is generated and written before it, so both
# tries carry the same bytes -- unless the script interpolates something the push step assigns, in
# which case a run retried into a second attempt would send a different script than the first one.
$pushNames = @('pushAttempts', 'pushExit', 'pushLog', 'pushOutput', 'pushTry')
$leaked = @($interpolated | Sort-Object -Unique | Where-Object { $pushNames -contains $_ })
Check 'the generated script names nothing the push step assigns' ($leaked.Count -eq 0) `
    ("interpolated from the push step: " + ($leaked -join ', '))

# The push step is not this test's: its shape -- a loop of two tries and the block that reports the
# second failure -- is read by the test for that change, and a second test of one thing is no test.
# --- result -------------------------------------------------------------------------------
Write-Host ''
Write-Host ("{0} checks, {1} failed" -f $script:checked, $script:failed)
if ($script:skipped -gt 0) { Write-Host ("{0} skipped" -f $script:skipped) }
if ($script:failed -gt 0) { exit 1 }
exit 0