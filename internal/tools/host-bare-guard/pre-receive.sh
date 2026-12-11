#!/bin/sh
# The host's bare repository is a staging mirror, not a place where work lands.
#
# `integration` and `develop` here follow GitHub: the repository's own branches are the truth, and this
# bare is what every host checkout reads its tip through (`internal/tools/camel-remote.ps1`,
# `Sync-StagingIntegration`). A commit pushed here and nowhere else is a tree the repository does not
# have, and a reading taken on it names a revision nobody can look up: the run then refuses with
# `could not be fast-forwarded` and every seat on the machine waits on a mirror that is ahead of the
# truth it is supposed to mirror.
#
# So pushes to those two names are refused, in words that say where to push instead. Every other ref
# is let through: carrying an object here is how the mirror steps move it -- they push it under
# `refs/camel-mirror/<name>` and then move the branch with `update-ref`, which no receive hook sees.
#
# This is `pre-receive` and not `update` on purpose: the refusal has to be one decision about the
# push, and it has to print the sentence a person can act on rather than git's own rejection wording.
#
# Whoever reads this next: nothing may move `integration` or `develop` here by a push, including us.
# `git -C ~/camel-work/Camel.git update-ref` is the only way those two names move.

status=0
while read -r old new ref; do
    case "$ref" in
        refs/heads/integration|refs/heads/develop)
            echo "this is the staging mirror: integration and develop follow GitHub, push to origin" >&2
            status=1
            ;;
    esac
done
exit $status