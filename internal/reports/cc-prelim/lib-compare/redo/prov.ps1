# Shared provenance for a reading install: what tree it was built from, whether that tree was clean,
# and which binary it is. Dot-source this file and call Get-InstallProvenance -Install <root>.
#
# The facts come from the install's own build-info.json (the build writes it: revision, dirty,
# dirtyCount, config, builtAt) and from the binary's file hash, so a reading cannot claim a tree it
# was not built from.

function Get-InstallProvenance {
    param([Parameter(Mandatory = $true)][string]$Install)

    $exe = Join-Path $Install 'bin\camel.exe'
    if (-not (Test-Path $exe)) { throw "no camel.exe under $Install" }
    $infoPath = Join-Path $Install 'build-info.json'
    if (-not (Test-Path $infoPath)) { throw "no build-info.json under $Install (a reading install must carry its provenance)" }
    $bi = Get-Content $infoPath -Raw | ConvertFrom-Json
    $item = Get-Item $exe
    # The launcher is small; the code that runs is in libs\libcamel.dll. Both are recorded, because a
    # reading that named only the launcher would not say which build executed it.
    $dll = Join-Path $Install 'libs\libcamel.dll'
    $dllSha = if (Test-Path $dll) { (Get-FileHash $dll -Algorithm SHA256).Hash.ToLower() } else { 'absent' }
    $p = [ordered]@{
        install        = $Install
        tree_sha       = $bi.revision
        clean          = (-not [bool]$bi.dirty)
        dirty_count    = $bi.dirtyCount
        config         = $bi.config
        built_at       = $bi.builtAt
        binary         = $exe
        binary_sha256  = (Get-FileHash $exe -Algorithm SHA256).Hash.ToLower()
        libcamel_sha256 = $dllSha
        binary_mtime   = $item.LastWriteTime.ToString('yyyy-MM-dd HH:mm:ss')
    }
    $p
}

# The one line every meta carries right after the claim: tree, clean, binary, program paths.
function Format-ProvenanceLine {
    param(
        [Parameter(Mandatory = $true)]$Provenance,
        [Parameter(Mandatory = $true)][string[]]$Programs
    )
    $clean = if ($Provenance.clean) { 'yes' } else { "NO（脏 $($Provenance.dirty_count) 个文件，读数不得入库）" }
    '树 sha={0} 工作区干净={1} camel.exe sha256={2} libcamel.dll sha256={3}（{4} 构建，builtAt {5}，安装 {6}）被测程序：{7}' -f `
        $Provenance.tree_sha, $clean, $Provenance.binary_sha256, $Provenance.libcamel_sha256, $Provenance.config, $Provenance.built_at, $Provenance.install, ($Programs -join '；')
}