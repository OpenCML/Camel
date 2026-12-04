#!/bin/bash
# Fetches the published collections the cross-language readings are taken from, at the revisions
# `manifest.toml` pins, and lays them out where `benchmarks/cc/paper-data/peer-timing.mjs` looks for
# them.
#
#   benchmarks/rq1/crosslang/fetch-peers.sh [--refs <dir>] [--awfy <dir>] [--clbg <dir>]
#                                           [--reuse] [--dry-run]
#
#   --refs <dir>   where the checkouts are put, and what `peer-timing.mjs --refs <dir>` is given.
#                  Default: `tmp/peers` under the repository root (the ignore file already covers
#                  `tmp/`). Nothing else on the machine is read or written.
#   --awfy <dir>   reuse an existing `are-we-fast-yet` checkout instead of cloning it. Its HEAD must
#                  be the pinned revision; the script says so when it is not, and stops.
#   --clbg <dir>   the same for the `benchmarksgame` checkout.
#   --reuse        keep whatever `<refs>` already holds and fetch only what is missing.
#   --dry-run      print the commands and the layout, clone nothing.
#
# What is written under `<refs>`
#
#   are-we-fast-yet/   https://github.com/smarr/are-we-fast-yet at 23a67e76d396e0e28e877dbe3cff766f61b1b523
#   clbg/              https://salsa.debian.org/benchmarksgame-team/benchmarksgame at
#                      40296663ed350d5fe4a6ab5e367bab61cb77c219
#   benchmarks/        the AWFY tree's `benchmarks/` directory -- the path `peer-timing.mjs` joins a
#                      peer's `benchmarks/Python/queens.py` against. A symbolic link to
#                      `are-we-fast-yet/benchmarks` where the host allows one, a copy where it does not.
#   public/            the CLBG tree's `public/` directory -- the path it joins a peer's
#                      `public/program/nbody-python3-2.html` against. Linked or copied the same way.
#   awfy -> are-we-fast-yet
#                      the name a reader who already had the collection mounted tends to use; the two
#                      names are one checkout, not two copies.
#
# `clbg-extracted/` is not written: the CLBG rows of the peer table are `kind: 'page'`, and
# `peer-timing.mjs` never runs a page as if it were a program (its header says why), so a directory of
# extracted page sources would be a directory nothing reads. The rows that need a runnable peer take it
# from the AWFY checkout, which is fetched above.
#
# Network: the first run needs it (two clones). With both checkouts already mounted, pass `--awfy` and
# `--clbg` and no network is used.
#
# Exit: 0 fetched and laid out; 1 a checkout is not at the pinned revision, or the layout could not be
# made; 2 a usage error or a missing tool (git).
set -u

here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../../.." && pwd)

AWFY_REPO=https://github.com/smarr/are-we-fast-yet
AWFY_REV=23a67e76d396e0e28e877dbe3cff766f61b1b523
CLBG_REPO=https://salsa.debian.org/benchmarksgame-team/benchmarksgame
CLBG_REV=40296663ed350d5fe4a6ab5e367bab61cb77c219

refs="$root/tmp/peers"
awfy_src=""
clbg_src=""
reuse=0
dry_run=0

while [ $# -gt 0 ]; do
    case $1 in
    --refs)      [ $# -ge 2 ] || { echo "fetch-peers: --refs needs a directory" >&2; exit 2; }; refs=$2; shift 2 ;;
    --refs=*)    refs=${1#--refs=}; shift ;;
    --awfy)      [ $# -ge 2 ] || { echo "fetch-peers: --awfy needs a directory" >&2; exit 2; }; awfy_src=$2; shift 2 ;;
    --awfy=*)    awfy_src=${1#--awfy=}; shift ;;
    --clbg)      [ $# -ge 2 ] || { echo "fetch-peers: --clbg needs a directory" >&2; exit 2; }; clbg_src=$2; shift 2 ;;
    --clbg=*)    clbg_src=${1#--clbg=}; shift ;;
    --reuse)     reuse=1; shift ;;
    --dry-run)   dry_run=1; shift ;;
    -h|--help)   sed -n '2,50p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
    *) echo "fetch-peers: unknown argument: $1 (try --help)" >&2; exit 2 ;;
    esac
done

command -v git >/dev/null 2>&1 || { echo "fetch-peers: git is not on PATH" >&2; exit 2; }

say() { echo "fetch-peers: $*"; }
run() {
    if [ "$dry_run" -eq 1 ]; then echo "  would run: $*"; else "$@"; fi
}

# A checkout is usable only at the revision the manifest pins: a peer measured at another revision is
# not the peer the table names, so this is a refusal and not a warning.
check_revision() {
    dir=$1 want=$2 label=$3
    got=$(git -C "$dir" rev-parse HEAD 2>/dev/null)
    if [ -z "$got" ]; then
        say "$label: $dir is not a git checkout"
        return 1
    fi
    if [ "$got" != "$want" ]; then
        say "$label: $dir is at $got, the manifest pins $want"
        say "$label: run 'git -C $dir checkout $want', or fetch a fresh copy (drop --awfy/--clbg)"
        return 1
    fi
    return 0
}

fetch_one() {
    src=$1 dest=$2 repo=$3 rev=$4 label=$5
    if [ -n "$src" ]; then
        [ -d "$src/.git" ] || { say "$label: $src is not a git checkout"; return 1; }
        check_revision "$src" "$rev" "$label" || return 1
        say "$label: reusing $src at $rev"
        [ "$dry_run" -eq 1 ] || [ "$src" = "$dest" ] || ln -s "$src" "$dest" 2>/dev/null || cp -R "$src" "$dest"
        return 0
    fi
    if [ -d "$dest/.git" ]; then
        got=$(git -C "$dest" rev-parse HEAD 2>/dev/null)
        if [ "$got" = "$rev" ]; then
            say "$label: $dest is already at $rev"
            return 0
        fi
        if [ "$reuse" -eq 1 ]; then
            say "$label: $dest is at $got, checking out $rev"
            run git -C "$dest" checkout --quiet "$rev" || return 1
        else
            say "$label: $dest is at $got, not $rev (drop --reuse to clone it again)"
            return 1
        fi
    else
        say "$label: cloning $repo at $rev into $dest"
        run git clone --quiet "$repo" "$dest" || return 1
        run git -C "$dest" checkout --quiet "$rev" || return 1
    fi
    # A dry run cloned nothing, so there is no HEAD to compare against the pin.
    [ "$dry_run" -eq 1 ] && return 0
    check_revision "$dest" "$rev" "$label" || return 1
    return 0
}

# One path in `<refs>` that points at a directory of a checkout. A symbolic link is what keeps the
# layout a view of one checkout rather than a second copy of it; where the host refuses one (Windows
# without the privilege), a copy is made and the script says which it was.
link_dir() {
    target=$1 name=$2 label=$3
    if [ ! -d "$target" ]; then
        if [ "$dry_run" -eq 1 ]; then
            echo "  would link: $name -> $target (the clone would have made it)"
            return 0
        fi
        say "$label: $target does not exist; the checkout looks incomplete"
        return 1
    fi
    [ -e "$name" ] && [ ! -L "$name" ] && [ ! "$dry_run" -eq 1 ] && rm -rf "$name"
    [ -L "$name" ] && [ "$dry_run" -eq 1 ] || true
    if [ "$dry_run" -eq 1 ]; then
        echo "  would link: $name -> $target"
        return 0
    fi
    rm -f "$name"
    if ln -s "$target" "$name" 2>/dev/null; then
        say "$label: $name -> $target (symbolic link)"
    else
        cp -R "$target" "$name" || return 1
        say "$label: $name is a copy of $target (this host refused a symbolic link)"
    fi
    return 0
}

say "references under: $refs"
[ "$dry_run" -eq 1 ] || mkdir -p "$refs" || exit 1

fetch_one "$awfy_src" "$refs/are-we-fast-yet" "$AWFY_REPO" "$AWFY_REV" "awfy" || exit 1
fetch_one "$clbg_src" "$refs/clbg" "$CLBG_REPO" "$CLBG_REV" "clbg" || exit 1

# The two names a reader may have used for the AWFY collection are one checkout.
if [ ! -e "$refs/awfy" ] && [ -d "$refs/are-we-fast-yet" ]; then
    [ "$dry_run" -eq 1 ] || ln -s are-we-fast-yet "$refs/awfy" 2>/dev/null || \
        say "awfy: could not add the alias, the collection is at $refs/are-we-fast-yet"
fi

link_dir "$refs/are-we-fast-yet/benchmarks" "$refs/benchmarks" "awfy" || exit 1
link_dir "$refs/clbg/public" "$refs/public" "clbg" || exit 1

say "done: peer-timing reads a peer's path as <refs>/<path>, so run it with --refs $refs"
say "next: node benchmarks/cc/paper-data/peer-timing.mjs --refs $refs --camel <install>/bin/camel.exe --out <dir>"
exit 0