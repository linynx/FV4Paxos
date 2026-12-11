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
VARIANTS="BASE N1 A1 A2 A3 A4 T1 T2 T3 T4 B1 B2 B3 B4 C1 C2 C3 V1 D1 X1 X2"
LOG=$I/results/matrix_run.log
mkdir -p $I/results
{
  echo "== run_matrix started $(date -u '+%Y-%m-%dT%H:%M:%SZ') methods: $METHODS"
  echo "HEAD $(git rev-parse HEAD); frozen dirs dirty: [$(git status --porcelain -- go_original c0 c1 fuzzing tests results | tr '\n' ' ')]"
  shasum -a 256 $I/EXPECTATIONS.md
} >> "$LOG"
for m in $METHODS; do
  for v in $VARIANTS; do
    start=$(date +%s)
    sh "$I/methods/$m.sh" "$v" > "$I/results/.last_$m.out" 2>&1
    st=$?
    end=$(date +%s)
    out="$I/results/$m/$v/verdict.json"
    if [ -f "$out" ]; then
      oc=$(python3 -c "import json,sys; d=json.load(open(sys.argv[1])); print(d.get('outcome'), '|', str(d.get('evidence',''))[:140])" "$out" 2>/dev/null)
    else
      oc="NO VERDICT"
    fi
    echo "$(date -u '+%H:%M:%S') $m $v exit=$st $((end-start))s :: $oc" >> "$LOG"
  done
done
echo "== run_matrix finished $(date -u '+%Y-%m-%dT%H:%M:%SZ')" >> "$LOG"
