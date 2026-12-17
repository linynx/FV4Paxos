#!/bin/sh
# Runs every method driver on every variant, strictly one after another.
#   sh verify/inject/run_matrix.sh [method ...]     (from the repository root)
# Default methods: M3 M1 M1s M2 M4 M5 M6 (M7 and M8 are produced by agents).
# Each driver writes verify/inject/results/<M>/<ID>/verdict.json; this script
# only sequences them and keeps a log. Heavy steps inside the drivers go through
# verify/tools/run_capped.py, which also serialises them machine-wide.
set -u
cd "$(dirname "$0")/../.." || exit 1
I=verify/inject
METHODS=${*:-M3 M1 M1s M2 M4 M5 M6}
for m in $METHODS; do
  case "$m" in M1|M1s|M2|M3|M4|M5|M6) ;;
    *) echo "unsupported scripted method: $m (M7/M8 require their documented procedures)" >&2; exit 2 ;;
  esac
done
VARIANTS="BASE N1 A1 A2 A3 A4 T1 T2 T3 T4 B1 B2 B3 B4 C1 C2 C3 V1 D1 X1 X2"
LOG=$I/results/matrix_run.log
mkdir -p $I/results
ATTEMPT=$I/results/_attempts/$(date -u '+%Y%m%dT%H%M%SZ')-$$
mkdir -p "$ATTEMPT"
failed=0
{
  echo "== run_matrix started $(date -u '+%Y-%m-%dT%H:%M:%SZ') methods: $METHODS"
  echo "HEAD $(git rev-parse HEAD); frozen dirs dirty: [$(git status --porcelain -- go_original c0 c1 fuzzing tests results | tr '\n' ' ')]"
  shasum -a 256 $I/EXPECTATIONS.md
} >> "$LOG"
for m in $METHODS; do
  for v in $VARIANTS; do
    out="$I/results/$m/$v/verdict.json"
    # Preserve old evidence, but never let it masquerade as a new verdict if
    # the driver crashes or is deferred before writing its result.
    if [ -f "$out" ]; then
      mkdir -p "$ATTEMPT/$m/$v"
      mv "$out" "$ATTEMPT/$m/$v/verdict.json"
    fi
    start=$(date +%s)
    sh "$I/methods/$m.sh" "$v" > "$I/results/.last_$m.out" 2>&1
    st=$?
    end=$(date +%s)
    valid=0
    if [ -f "$out" ]; then
      oc=$(python3 -c 'import json,sys; d=json.load(open(sys.argv[1])); assert d.get("method")==sys.argv[2] and d.get("variant")==sys.argv[3]; assert d.get("outcome") in {"DET","MISS","MISS-ACT","NOT-ACT","CLEAN","N/A","INEXP","DNF"}; print(d["outcome"], "|", str(d.get("evidence",""))[:140])' "$out" "$m" "$v" 2>/dev/null)
      valid=$?
    else
      oc="NO VERDICT"
      valid=1
    fi
    if [ "$st" -ne 0 ] || [ "$valid" -ne 0 ]; then
      failed=$((failed+1))
      [ "$valid" -eq 0 ] || oc="NO VALID VERDICT"
    fi
    echo "$(date -u '+%H:%M:%S') $m $v exit=$st $((end-start))s :: $oc" >> "$LOG"
  done
done
echo "== run_matrix finished $(date -u '+%Y-%m-%dT%H:%M:%SZ')" >> "$LOG"
if [ "$failed" -ne 0 ]; then
  echo "$failed driver invocation(s) failed or did not produce a fresh valid verdict; previous verdicts: $ATTEMPT" >&2
  exit 1
fi
