# `-RunCamel '<words...>'`: one read-only `camel` invocation on the build host, for example
# `-RunCamel 'test/cases/foo.cml std::jgir canonical=true'` or `-RunCamel 'inspect --facts'`.
#
# A lane that wants to see what `camel <case> std::jgir canonical=true` prints on the host's build has
# the host's tree, its install and its slots in `camel-remote.ps1`, and nothing else reaches them. This
# file holds the pieces of that request that can be decided without a host, so they are read and tested
# here (`camel-remote-run.test.ps1`) and `camel-remote.ps1` only places them in the run it already makes:
#
#   * what the request may name (`Resolve-CamelRunRequest`): words split on white space; a word that
#     looks like a path (has a `/` or `\`, or ends in `.cml`) is a relative path inside the repository,
#     any other word is given to camel as written;
#   * the host's side of it (`Get-CamelRunHostScript`, `Get-CamelRunStageBlock`): a script that reads the
#     words from a file, one per line, and starts `camel` with them as arguments. The words are data,
#     never shell text, so a word holding `;`, `$(...)` or a quote reaches `camel` as that word;
#   * the reading it brings back (`Get-CamelRunMarkers`): stdout, stderr and the exit code, each with its
#     own marker.
#
# The invocation takes no part in the run's verdict. The run's exit code stays the build's (or 2 when
# the reading did not arrive), and the tree-under-test probe that follows it on the host still reads
# the checkout, so a `camel` that wrote into a tracked file is reported by that probe like any other
# stage that does.

# The words the request is written with when it is refused for being empty.
$script:CamelRunUsage =
    "camel-remote: -RunCamel takes the words to give camel, a path among them inside the repository, " +
    "for example -RunCamel 'test/cases/foo.cml std::jgir canonical=true' or -RunCamel 'inspect --facts'"

# The most a stream is brought back, in bytes. A longer one is cut at this length and says so.
$script:CamelRunStreamCap = 8388608

# A path-shaped word as the repository writes it (forward slashes, no leading ./). Throws the refusal for
# an absolute path, `~`, a drive, or an empty, `.` or `..` part.
function Get-CamelRunCheckedPath {
    param([string]$Word, [string]$Whole)
    $path = $Word -replace '\\', '/'
    while ($path.StartsWith('./')) { $path = $path.Substring(2) }
    if ($path.StartsWith('/') -or $path.StartsWith('~') -or $path -match '^[A-Za-z]:') {
        throw "camel-remote: -RunCamel names a file inside the repository, relative to its root, not an absolute path (got '$Whole')"
    }
    foreach ($part in $path.Split('/')) {
        if ($part -eq '' -or $part -eq '.' -or $part -eq '..') {
            throw "camel-remote: -RunCamel refuses a path that is empty, names this directory or climbs out of the repository (got '$Whole')"
        }
    }
    return $path
}

# A request as `camel` receives it: the words, in order, split on white space. The check is by the
# shape of a word, not its place: a word with a `/` or `\` in it, or ending in `.cml`, is a path and must
# be a relative one inside the repository; it is written with forward slashes and listed in `Paths`, the ones that
# must exist. A `key=value` word keeps its text as written; a path-shaped value is checked for where it points
# but need not exist (it may name an output). Any other word (a subcommand, `--flag`, a pass name) goes
# through as written. Throws the refusal's sentence for a request with no word, or a path that leaves the repository (absolute, `~`, a
# drive, an empty, `.` or `..` part).
function Resolve-CamelRunRequest {
    [CmdletBinding()]
    param(
        [string]$Text
    )
    $words = @(([string]$Text).Trim() -split '\s+' | Where-Object { $_ -ne '' })
    if ($words.Count -eq 0) {
        throw $script:CamelRunUsage
    }
    $argv = @()
    $paths = @()
    foreach ($word in $words) {
        $eq = $word.IndexOf('=')
        if ($eq -ge 0) {
            # key=value: a path-shaped value is checked for where it points, not for existing (it may be
            # an output), and is passed as written.
            $value = $word.Substring($eq + 1)
            if ($value -match '[/\\]' -or $value -match '\.cml$') {
                [void](Get-CamelRunCheckedPath -Word $value -Whole $word)
            }
            $argv += $word
            continue
        }
        if ($word -notmatch '[/\\]' -and $word -notmatch '\.cml$') {
            $argv += $word
            continue
        }
        $path = Get-CamelRunCheckedPath -Word $word -Whole $word
        $argv += $path
        $paths += $path
    }
    return [pscustomobject]@{
        Paths = $paths
        Argv = $argv
    }
}

# The words file the host reads, one word per line. Written without a byte-order mark and with `\n`.
function Get-CamelRunArgvText {
    [CmdletBinding()]
    param(
        [Parameter(Mandatory = $true)]$Request
    )
    return ((@($Request.Argv) -join "`n") + "`n")
}

# The exit statuses of a crash, as a shell `case` pattern (`132|134|...`): the list is
# `crashExitStatuses` of test/tools/crash-backtrace.mjs, so the host script and the runner that
# appends a stack to a crashed case agree on which signals count.
function Get-CamelCrashExitCases {
    $module = [uri]::new((Join-Path $PSScriptRoot '..\..\test\tools\crash-backtrace.mjs')).AbsoluteUri
    $out = & node --input-type=module -e "import('$module').then((m) => console.log(m.crashExitStatuses().join('|')))"
    if ($LASTEXITCODE -ne 0 -or -not $out) { throw 'camel-remote: could not read the crash signals from test/tools/crash-backtrace.mjs' }
    return ([string]$out).Trim()
}

# The script `camel-run plan` executes under a test slot. It starts `camel` with the words of the
# request, keeps stdout and stderr apart in files of the run's scratch directory, bounds the invocation
# with `timeout`, and writes the exit code last: a script that was killed before it ended has no exit
# file, and the stage reports that as "not run" instead of as an exit code nobody read.
function Get-CamelRunHostScript {
    [CmdletBinding()]
    param(
        [Parameter(Mandatory = $true)][string]$VerifyTag,
        [Parameter(Mandatory = $true)][string]$RemoteScratch,
        [Parameter(Mandatory = $true)][int]$TimeoutSeconds,
        # `-Env` assignments (`NAME='value' ` each), set for this invocation alone.
        [string]$EnvText = ''
    )
    $text = @'
#!/bin/bash
cd "${R:-.}" || exit 2
camel="out/TAGWORD/bin/camel"
export CAMEL_HOME="$PWD/out/TAGWORD"
argv=()
while IFS= read -r word || [ -n "$word" ]; do argv+=("$word"); done < 'SCRATCH/run-argv.txt'
rm -f 'SCRATCH/run.stdout' 'SCRATCH/run.stderr' 'SCRATCH/run.exit' 'SCRATCH/run.timeout'
# A crash leaves a core only when the shell that starts the process allows one, and a core is
# the only way to a stack: the binary has no backtrace of its own. The limit is raised for this
# invocation alone, and the stack of a crash is appended to the stream the reader already reads.
ulimit -S -c unlimited 2>/dev/null
core_since=$(( $(date +%s) - 1 ))
SECONDS=0
ENVTEXTtimeout -k 5 LIMIT "$camel" "${argv[@]}" </dev/null >'SCRATCH/run.stdout' 2>'SCRATCH/run.stderr'
rc=$?
case "$rc" in
    CRASHCASES)
        bash "$PWD/scripts/host-core-backtrace.sh" "$camel" "$core_since" "$PWD" >>'SCRATCH/run.stderr' 2>&1 </dev/null || true
        ;;
esac
if [ "$rc" -eq 124 ] || { [ "$rc" -eq 137 ] && [ "$SECONDS" -ge LIMIT ]; }; then
    echo LIMIT > 'SCRATCH/run.timeout'
fi
printf '%s\n' "$rc" > 'SCRATCH/run.exit'
exit 0
'@
    return $text.Replace('CRASHCASES', (Get-CamelCrashExitCases)).Replace('TAGWORD', $VerifyTag).Replace('SCRATCH', $RemoteScratch).Replace('LIMIT', [string]$TimeoutSeconds).Replace('ENVTEXT', $EnvText)
}

# The block of the run script that starts the invocation and sends its reading back, between markers on
# the run's own stream. It stands after the plan stage and before the tree probe, so the install it
# starts is the one this run built (or `-NoBuild` guarded) and a tracked file it wrote is read by the
# probe. `$CAMEL_RUN plan` is the admission every plan, checker and gpu probe on the host goes through:
# it takes the test slot and gives it back, and the slot's wait prints its own waiting lines.
#
# The block never sets `code`: the invocation does not take part in the run's verdict.
function Get-CamelRunStageBlock {
    [CmdletBinding()]
    param(
        [Parameter(Mandatory = $true)]$Request,
        [Parameter(Mandatory = $true)][string]$VerifyTag,
        [Parameter(Mandatory = $true)][string]$RemoteScratch,
        [Parameter(Mandatory = $true)][int]$TimeoutSeconds
    )
    $shown = (@($Request.Argv) -join ' ') -replace "'", "'\''"
    $block = @'
echo '[camel-remote] --- -RunCamel: out/TAGWORD/bin/camel SHOWN (limit LIMIT s) ---'
rm -f 'SCRATCH/run.stdout' 'SCRATCH/run.stderr' 'SCRATCH/run.exit' 'SCRATCH/run.timeout'
( CAMEL_JOBS=1 "$CAMEL_RUN" plan --lane "${CAMEL_LANE:-}" --branch "${CAMEL_BRANCH:-}" -- bash 'SCRATCH/run-camel.sh' ) 6>&-
run_admit=$?
if [ -f 'SCRATCH/run.exit' ]; then
    echo "__CAMEL_REMOTE_RUN_EXIT__ $(cat 'SCRATCH/run.exit')"
    if [ -f 'SCRATCH/run.timeout' ]; then echo "__CAMEL_REMOTE_RUN_TIMEOUT__ LIMIT"; fi
    for run_stream in stdout stderr; do
        run_size=$(wc -c < "SCRATCH/run.$run_stream")
        if [ "$run_size" -gt CAP ]; then echo "__CAMEL_REMOTE_RUN_TRUNCATED__ $run_stream $run_size"; fi
        echo "__CAMEL_REMOTE_RUN_${run_stream}_BEGIN__"
        head -c CAP "SCRATCH/run.$run_stream" | base64
        echo "__CAMEL_REMOTE_RUN_${run_stream}_END__"
    done
else
    echo "__CAMEL_REMOTE_RUN_NOTRUN__ $run_admit"
fi
'@
    return $block.Replace('TAGWORD', $VerifyTag).Replace('SCRATCH', $RemoteScratch).Replace('LIMIT', [string]$TimeoutSeconds).Replace('CAP', [string]$script:CamelRunStreamCap).Replace('SHOWN', $shown)
}

# What the local side reads off the run's stream. A line is one of these or it is not a marker.
function Get-CamelRunMarkers {
    [CmdletBinding()]
    param()
    return [pscustomobject]@{
        Exit          = '^__CAMEL_REMOTE_RUN_EXIT__\s+(-?\d+)\s*$'
        Timeout       = '^__CAMEL_REMOTE_RUN_TIMEOUT__\s+(\d+)\s*$'
        Truncated     = '^__CAMEL_REMOTE_RUN_TRUNCATED__\s+(stdout|stderr)\s+(\d+)\s*$'
        NotRun        = '^__CAMEL_REMOTE_RUN_NOTRUN__\s+(\S+)\s*$'
        StdoutBegin   = '^__CAMEL_REMOTE_RUN_stdout_BEGIN__\s*$'
        StdoutEnd     = '^__CAMEL_REMOTE_RUN_stdout_END__\s*$'
        StderrBegin   = '^__CAMEL_REMOTE_RUN_stderr_BEGIN__\s*$'
        StderrEnd     = '^__CAMEL_REMOTE_RUN_stderr_END__\s*$'
    }
}

# Write the reading where `-FetchFile -FromThisRun` writes its files: `test/results/fetched/<run>/`
# (git-ignored). Returns the directory. Bytes are written as they arrived.
function Write-CamelRunReading {
    [CmdletBinding()]
    param(
        [Parameter(Mandatory = $true)][string]$Root,
        [Parameter(Mandatory = $true)][string]$RunName,
        [byte[]]$Stdout = @(),
        [byte[]]$Stderr = @(),
        [Parameter(Mandatory = $true)][int]$ExitCode
    )
    $dir = Join-Path (Join-Path $Root 'test/results/fetched') $RunName
    if (-not (Test-Path -LiteralPath $dir)) { New-Item -ItemType Directory -Path $dir -Force | Out-Null }
    [System.IO.File]::WriteAllBytes((Join-Path $dir 'run.stdout'), $Stdout)
    [System.IO.File]::WriteAllBytes((Join-Path $dir 'run.stderr'), $Stderr)
    [System.IO.File]::WriteAllText((Join-Path $dir 'run.exit'), "$ExitCode`n", (New-Object System.Text.UTF8Encoding($false)))
    return $dir
}

# Removes what earlier runs left in this workstation's scratch: a directory named after a run
# (`camel-remote-<tree>-<pid>-<start time>`), a day old, whose process is gone. At most `$Limit` a call,
# so a run never waits for a backlog. Answers how many went.
function Clear-CamelLocalScratch {
    param([string]$Root, [int]$Hours = 24, [int]$Limit = 40)
    $before = (Get-Date).AddHours(-$Hours)
    $gone = 0
    foreach ($directory in [IO.Directory]::EnumerateDirectories($Root, 'camel-remote-*')) {
        if ($gone -ge $Limit) { break }
        if ([IO.Path]::GetFileName($directory) -notmatch '^camel-remote-.+-(\d+)-\d{14}$') { continue }
        $owner = [int64]$Matches[1]
        if ([IO.Directory]::GetLastWriteTime($directory) -ge $before) { continue }
        if (Get-Process -Id $owner -ErrorAction SilentlyContinue) { continue }
        try { [IO.Directory]::Delete($directory, $true); $gone++ } catch { }
    }
    return $gone
}
