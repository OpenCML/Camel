#!/usr/bin/env bash
# Figure 1: the pass written in the module `passes` runs from the program and from the command line.
# The module directory goes on the package search path, so `import passes` and the pass name
# `passes::optimize` both find passes.cml. Both runs print 21.
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
export CAMEL_PACKAGES="$here"
camel "$here/prog.cml" std::run
camel "$here/prog.cml" passes::optimize std::run
camel "$here/prog.cml" std::stats passes::optimize std::stats std::nop
