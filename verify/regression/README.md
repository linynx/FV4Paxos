# Lightweight final regression checks

Run from the repository root with Python 3, Go, and a C11 compiler:

```sh
python verify/regression/run.py --go go --cc clang
# Where ASan/UBSan are supported:
python verify/regression/run.py --sanitizers --cc clang
# Zig can supply a portable C compiler (no sanitizer claim without that flag):
python verify/regression/run.py --cc /path/to/zig cc
```

This single entry point runs the archived-evidence audit, Python audit/runner
tests, the original Go unit test, three new Go handler regressions, the 25-case
monitor self-test, its stale-request regression, C handler regressions, and the
existing C1 snapshot regression. All tests run sequentially and write only to
ignored `runs/final-regression/`. A failed build is a failure, never a skipped
check. C assertions are explicitly enabled.

The handler regressions cover input and successor bitmap isolation, duplicate
and stale replies, advance/wait branches, retry bookkeeping, retained learned
values, snapshot lifetime, integer wraparound, and equality of separately
allocated value bytes. These are targeted regression cases, not new exhaustive
protocol searches or unbounded proofs.

The Go overlay leaves `go_original/` unchanged. For monitor unit tests, the
runner extracts the existing `monView`/`monMsg` adapter without importing the
Unix-only search driver's resource-statistics code. The archived monitor and
large-search code are not changed.

## Audit results without a compiler

```sh
python verify/tools/audit_results.py
python verify/tools/audit_results.py --json runs/audit.json --latex runs/matrix.tex
python -m unittest discover -s verify/tools/tests -v
```

The audit checks six frozen source hashes, the preregistration hash, all 170
paper verdict identities and outcomes, ten inferred SPIN N/A cells, all 20
README matrix rows, and the 147 scripted invocation rows. Hash checks normalize
CRLF to LF for Git for Windows; binary evidence is not rewritten. Two legacy
M7 verdicts carry textual populations and a zero DNF count; their explicit run
counts are read without rewriting the recorded JSON.

Control flags and independent C bookkeeping detections are labeled separately
from semantic differences. In particular, M2/X2 is order-only and M4/X2 is a
false positive. M6/B2 remains a detection from a completed witness even though
its separate S2c run did not finish. M8's stored 42/262 attribution includes T1
H4/H5, whose repaired-baseline tests exit 2; this is not demonstrated strict
clean-baseline precision. T1 is still detected by the paired H1-H3 evidence.

The audit validates consistency of archived evidence; it does not rerun CBMC,
SPIN, the original fuzz campaigns, or the million-state searches. It cannot
authenticate human review or independently establish a tool's verdict.
