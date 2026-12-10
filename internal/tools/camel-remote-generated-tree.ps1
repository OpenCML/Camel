# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

# Whether a generated file the host sends back may be written into this tree.
#
# A generated file is a function of the tree it was made in. The host names the commit its tree sits
# on (`__CAMEL_REMOTE_GENERATED_TREE__ <host|kept> <sha>`) and the file is written here only when that
# commit is the one this run staged and the tree here is still on it. A file made on another commit
# (a leftover of an earlier run, or a tree this one has since been rebased away from) carries rows
# that were true for that commit, and writing it would overwrite the rows this tree has. The refusal
# is the one line the caller prints. For a file this run made the exit code is non-zero; a kept file is
# an earlier run's leftover, so it is discarded with a line and the run's exit code is not touched.
#
# Its own file so `camel-remote-generated-tree.test.ps1` can call it with no host and no build.

function Get-CamelGeneratedTreeVerdict {
    param(
        # The commit the host says its tree is on for this file; empty when the host did not say.
        [string]$HostSha,
        # The commit this run staged on the host.
        [Parameter(Mandatory)][string]$StagedSha,
        # The commit this tree is on now, read when the write is about to happen.
        [Parameter(Mandatory)][string]$LocalSha
    )
    $hostName = if ($HostSha) { $HostSha } else { 'unknown' }
    if ($HostSha -ne $StagedSha) {
        return [pscustomobject]@{
            Write   = $false
            HostSha = $hostName
            Against = $StagedSha
            Message = "host tree $hostName is not the local tree $StagedSha; generated files not written back"
        }
    }
    if ($LocalSha -ne $StagedSha) {
        return [pscustomobject]@{
            Write   = $false
            HostSha = $hostName
            Against = $LocalSha
            Message = "host tree $hostName is not the local tree $LocalSha (it moved during the run); generated files not written back"
        }
    }
    return [pscustomobject]@{ Write = $true; Message = '' }
}
