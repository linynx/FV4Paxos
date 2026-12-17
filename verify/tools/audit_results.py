#!/usr/bin/env python3
"""Audit archived evidence without running solvers or changing any result file.

Raw verdicts remain authoritative. Display labels explicitly distinguish control
flags, independent harness checks, and semantic Go/C differences. This checks
artifact consistency, not the correctness of the underlying verification tools.
"""
import argparse
import collections
import hashlib
import json
from pathlib import Path
import re
import sys

VARIANTS = 'N1 A1 A2 A3 A4 T1 T2 T3 T4 B1 B2 B3 B4 C1 C2 C3 V1 D1 X1 X2'.split()
METHODS = 'M1 M1s M2 M3 M4 M5 M6 M7 M8'.split()
C_ONLY = set('N1 A1 A2 A3 A4 T1 T2 T3 T4 X2'.split())
CONTROLS = {'X1', 'X2'}
OUTCOMES = {'DET', 'MISS', 'MISS-ACT', 'NOT-ACT', 'CLEAN', 'N/A', 'INEXP', 'DNF', 'ERROR', 'UNSUPPORTED'}
BOOKKEEPING = {('M1', v) for v in ('T4', 'B1', 'C3')} | {('M1s', v) for v in ('T4', 'B1', 'C3')} | {('M2', v) for v in ('B1', 'C3')}
PINS = {
    'c1/paxos.c': '52a3754dd98d1127a6df75a9008e1c59de77c15a4f1472fcbaae203f96a9bcd1',
    'c1/paxos.h': 'cdb8a8e8bd85ebe58379f80d3b18cf28a91807b00a1daf0c8eb128d3ef42a445',
    'c1/hash.c': '8e8b9d35d53ecedd607a7f064bcaae39cb992553aaa4edf378682b0541ce741d',
    'go_original/pkg/paxos/server.go': '93ff4b5aa0c992d9d1480e1c929b7becc8e06ac01d57feee526d3c8331d17e8c',
    'go_original/pkg/paxos/message.go': '5aa2ed03c276511a94ea5ba6be4296d0fe1b712ad8cb635195f7a7dbfc952348',
    'go_original/pkg/base/state.go': '959b53725257cf68bac9920e5f118a272323949862cff812758122d893afc2b2',
}


def text_hash(path):
    # Git for Windows may check out text as CRLF. Recorded source pins use LF.
    return hashlib.sha256(path.read_bytes().replace(b'\r\n', b'\n')).hexdigest()


def display(method, variant, verdict):
    raw = verdict['outcome']
    if variant in CONTROLS:
        if raw == 'DET':
            return 'Order only' if (method, variant) == ('M2', 'X2') else 'FP'
        if raw in {'CLEAN', 'MISS'}:
            return 'Silent'
    if raw == 'DET' and (method, variant) in BOOKKEEPING:
        return 'Bookkeeping'
    if method in {'M2', 'M5'} and variant not in C_ONLY and variant not in CONTROLS and raw in {'MISS', 'MISS-ACT'} and verdict.get('activated'):
        return 'Blind spot'
    return raw


def audit(root):
    root = Path(root)
    inj = root / 'verify/inject'
    errors, cells, records, legacy_fields = [], {}, {}, []
    def problem(s):
        errors.append(s)
    for path, expected in PINS.items():
        try:
            if text_hash(root/path) != expected:
                problem('Frozen source changed: '+path)
        except OSError as e:
            problem(str(e))
    try:
        prereg = (inj/'PREREG.txt').read_text(encoding='utf-8')
        expected = re.search(r'^([0-9a-f]{64})\s+EXPECTATIONS.md$', prereg, re.M)
        if not expected or text_hash(inj/'EXPECTATIONS.md') != expected[1]:
            problem('Preregistered EXPECTATIONS.md hash does not match PREREG.txt')
    except OSError as e:
        problem(str(e))
    for method in METHODS:
        for variant in VARIANTS:
            key = method+'/'+variant
            path = inj/'results'/method/variant/'verdict.json'
            if method == 'M7' and variant in C_ONLY:
                if path.exists():
                    problem(key+': unexpected verdict for a documented non-applicable cell')
                cells[key] = {'raw': None, 'display': 'N/A', 'inferred': True, 'dnf_runs': []}
                continue
            try:
                d = json.loads(path.read_text(encoding='utf-8'))
                if d.get('method') != method or d.get('variant') != variant:
                    raise ValueError('method/variant identity differs from directory')
                if d.get('outcome') not in OUTCOMES:
                    raise ValueError('unknown outcome '+str(d.get('outcome')))
                if d.get('activated') is not None and type(d['activated']) is not bool:
                    raise ValueError('activated must be bool or null')
                # Two archived agent verdicts predate the numeric schema. Read
                # their explicitly stated run counts without rewriting history.
                if method == 'M7' and variant in {'B4', 'C3'} and isinstance(d.get('population'), str):
                    count = re.search(r'(\d+) property pan runs in total', d['population'])
                    if not count:
                        raise ValueError('legacy population has no explicit run count')
                    d['population'] = int(count[1])
                    if d.get('dnf_runs') == 0:
                        d['dnf_runs'] = []
                    legacy_fields.append(key)
                for field in ('detections', 'population'):
                    value = d.get(field)
                    if type(value) is not int or value < 0:
                        raise ValueError(field+' must be a nonnegative integer')
                if d['detections'] > d['population']:
                    raise ValueError('detections exceeds population')
                if not isinstance(d.get('dnf_runs'), list):
                    raise ValueError('dnf_runs must be a list')
                if method == 'M6' and variant in C_ONLY and d['outcome'] != 'N/A':
                    raise ValueError('Go-only method must mark a C-only change N/A')
                if d['outcome'] == 'DET' and not d.get('evidence'):
                    raise ValueError('detection lacks evidence')
                records[key] = d
                cells[key] = {'raw': d['outcome'], 'display': display(method, variant, d), 'inferred': False, 'dnf_runs': d['dnf_runs']}
            except (OSError, ValueError, TypeError, KeyError) as e:
                problem(key+': '+str(e))
    # Check the visible paper table against the scored raw records.
    try:
        seen_rows = []
        for line in (inj/'README.md').read_text(encoding='utf-8').splitlines():
            if not re.match(r'\| \[('+('|'.join(VARIANTS))+r')\]\(', line):
                continue
            cols = line.split('|')[1:-1]
            variant = re.search(r'\[([^]]+)\]', cols[0])[1]
            seen_rows.append(variant)
            if len(cols) != 10:
                problem('Malformed matrix row '+variant)
                continue
            for method, col in zip(METHODS, cols[1:]):
                label = re.search(r'\[([^]]+)\]', col)
                if not label or cells.get(method+'/'+variant, {}).get('display') != label[1]:
                    problem('README matrix disagrees at '+method+'/'+variant)
        if sorted(seen_rows) != sorted(VARIANTS):
            problem('README matrix must contain every paper variant exactly once')
    except OSError as e:
        problem(str(e))
    # Match the scripted invocation log to archived verdicts. Expected DET is a
    # valid method result; nonzero driver exit is an infrastructure failure.
    log_rows = 0
    logged = set()
    try:
        for line in (inj/'results/matrix_run.log').read_text(encoding='utf-8').splitlines():
            m = re.match(r'\S+ (M\w+) (\w+) exit=(\d+) .* :: (\S+)', line)
            if not m:
                continue
            method, variant, status, outcome = m.groups()
            log_rows += 1
            logged.add((method,variant))
            if int(status):
                problem('Recorded driver failure: '+method+'/'+variant+' exit='+status)
            path = inj/'results'/method/variant/'verdict.json'
            try:
                if json.loads(path.read_text(encoding='utf-8'))['outcome'] != outcome:
                    problem('Script log disagrees at '+method+'/'+variant)
            except (OSError, ValueError, KeyError) as e:
                problem(str(e))
        expected_log = {(m,v) for m in METHODS if m not in {'M7','M8'} for v in ['BASE']+VARIANTS}
        if logged != expected_log:
            problem('Script log must cover all seven scripted methods on BASE and the 20 paper variants')
    except OSError as e:
        problem(str(e))
    summary = {}
    for method in METHODS:
        scored = [v for v in VARIANTS if v not in CONTROLS and cells.get(method+'/'+v, {}).get('display') in {'DET', 'Bookkeeping'}]
        summary[method] = {'detected_noncontrols': scored, 'count': len(scored), 'raw_classes': dict(collections.Counter(d['outcome'] for k,d in records.items() if k.startswith(method+'/')))}
    reviews = [d for k,d in records.items() if k.startswith('M8/')]
    return {'ok': not errors, 'errors': errors, 'legacy_fields_read_without_rewriting': legacy_fields, 'paper_cells': len(cells), 'recorded_verdicts': len(records), 'inferred_na': sum(c['inferred'] for c in cells.values()), 'script_log_rows': log_rows, 'methods': summary, 'cells': cells,
            'review_attribution': {'stored_attributed': sum(d['detections'] for d in reviews), 'hypotheses': sum(d['population'] for d in reviews), 'strict_caveat': 'T1 H4/H5 exit 2 on repaired C, not a clean pass. The stored count includes them; do not equate 42/262 with demonstrated clean-baseline precision.'}}


def latex_table(result):
    symbols = {'DET':'D', 'Bookkeeping':'B', 'Order only':'O', 'FP':'FP', 'Silent':'C', 'Blind spot':'b', 'MISS':'M', 'MISS-ACT':'A', 'NOT-ACT':'n', 'N/A':'--', 'INEXP':'E', 'DNF':'?', 'ERROR':'!', 'UNSUPPORTED':'!'}
    rows = [r'\begin{tabular}{l'+'r'*len(METHODS)+'}',r'\toprule', 'Variant & '+' & '.join(METHODS)+r' \\',r'\midrule']
    for variant in VARIANTS:
        rows.append(variant+' & '+' & '.join(symbols.get(result['cells'].get(m+'/'+variant,{}).get('display'),'!') for m in METHODS)+r' \\')
    rows.extend([r'\bottomrule',r'\end{tabular}'])
    return '\n'.join(rows)+'\n'


def main():
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--root',type=Path,default=Path(__file__).resolve().parents[2])
    ap.add_argument('--json',type=Path,help='optional audit output; does not overwrite archived evidence')
    ap.add_argument('--latex',type=Path,help='optional booktabs table derived from verdicts')
    args=ap.parse_args()
    result=audit(args.root)
    if args.json:
        args.json.parent.mkdir(parents=True,exist_ok=True)
        args.json.write_text(json.dumps(result,indent=2)+'\n',encoding='utf-8')
    if args.latex and result['ok']:
        args.latex.parent.mkdir(parents=True,exist_ok=True)
        args.latex.write_text(latex_table(result),encoding='utf-8')
    print(('PASS' if result['ok'] else 'FAIL')+f": {result['recorded_verdicts']} verdicts, {result['inferred_na']} inferred N/A cells, {result['script_log_rows']} script rows")
    for method, row in result['methods'].items():
        print(method+': '+str(row['count'])+'/18 non-controls flagged')
    for error in result['errors']:
        print(error,file=sys.stderr)
    print(result['review_attribution']['strict_caveat'])
    return 0 if result['ok'] else 1


if __name__=='__main__':
    sys.exit(main())
