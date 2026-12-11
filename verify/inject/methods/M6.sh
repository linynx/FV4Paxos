#!/bin/sh
# M6: independent monitor and progress analysis (verify/monitor) over the ten
# scenarios of verify/SCENARIOS.md, on one variant's Go code.
#
# usage (from the repository root):
#   sh verify/inject/methods/M6.sh <ID>        ID = BASE or a directory name under verify/inject/faults/
#
# Writes verify/inject/results/M6/<ID>/verdict.json and its logs (that
# directory is replaced as a whole). A variant without go_source (C only) gets
# N/A without any run. S3 S3d S1c S0 S3r S1a S2a run directly (with an 800 MB
# self guard; a run that trips it is re-run capped); S2b S1b S2c and every hunt
# run only through verify/tools/run_capped.py (8 GB, 900 s, GOGC=50
# GOMEMLIMIT=6GiB), one at a time. Method, commands and decision rules:
# verify/inject/methods/M6.md.
#
# Splitting one evaluation over several calls (each call stays a single,
# sequential process; nothing runs in the background):
#   M6_RESUME=1            keep results/M6/<ID>/ and reuse every scenario or hunt
#                          log whose input fingerprint (driver, monitor, server.go,
#                          caps, BASE classes/reference, go version) is unchanged
#   M6_DEFER="S2c"         do not start these scenarios (or "hunts") in this call;
#                          the call then exits 75 with incomplete.json and no verdict
#   M6_CALL_BUDGET_S=540   wall-clock budget of this call: a capped run still going
#                          when it expires is cancelled through run_capped (SIGTERM,
#                          relayed to its watchdog; not a DNF, not cached), no new
#                          run is started, and the call exits 75 (resume later)
#   e.g.  M6_RESUME=1 M6_DEFER="S1b S2c" sh verify/inject/methods/M6.sh B1   (exit 75)
#         M6_RESUME=1 M6_DEFER="S2c"     sh verify/inject/methods/M6.sh B1   (exit 75)
#         M6_RESUME=1                    sh verify/inject/methods/M6.sh B1   (verdict)
#
# Optional environment for testing only (the evaluation uses the defaults):
#   M6_SCENARIOS="S3 S0"   restrict the scenarios (the verdict notes it)
#   M6_HUNT=needed|all|none  example-path hunts in the lean scenarios (default needed)
#   M6_RESULTS_DIR, M6_FAULTS_DIR, M6_BASE_REF_DIR   alternative directories
#
# Exit status: 0 verdict written (any outcome); 75 incomplete (deferred, resume);
# 2 bad usage or unknown variant; 1 or 3 the variant could not be evaluated
# (BASE reference failure, or the variant's Go code does not compile).
set -u
[ $# -eq 1 ] || { echo "usage: sh verify/inject/methods/M6.sh <ID>" >&2; exit 2; }
[ -f go_original/go.mod ] || { echo "run from the repository root" >&2; exit 2; }
exec python3 verify/inject/methods/m6/m6.py "$1"
