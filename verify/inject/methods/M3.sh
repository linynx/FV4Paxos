#!/bin/sh
# M3: Clang Static Analyzer (checker groups core,unix,security,deadcode; C11) on one variant.
#   sh verify/inject/methods/M3.sh <ID>         ID = BASE or a directory under verify/inject/faults/
#   sh verify/inject/methods/M3.sh --selftest   synthetic checks of the driver (results/M3/_selftest/)
#   sh verify/inject/methods/M3.sh --probe      Part B's single-TU snapshot probes (results/M3/_probe/)
# Writes verify/inject/results/M3/<ID>/verdict.json plus logs and replaces only that
# directory. Exit 0 when a verdict was written (any outcome), 2 when the variant does
# not exist or the arguments are wrong, 3 on an internal error. See M3.md.
# Light method: each analyzer process needs about 0.1 GB and 2 s; the driver runs them
# one at a time under a 300 s limit and a 1 GB memory guard (exceeded = DNF).
set -u
here=$(cd "$(dirname "$0")" && pwd) || exit 2
cd "$here/../../.." || exit 2
exec python3 -I "$here/m3/m3.py" "$@"
