#!/usr/bin/env python3
"""Portable lightweight regression entry point; no solver or large search.

All generated logs, overlays, executables and caches stay under ignored runs/.
Examples: python verify/regression/run.py --go /path/to/go --cc clang
          python verify/regression/run.py --cc /path/to/zig cc
"""
import argparse
import json
import os
from pathlib import Path
import subprocess
import sys
import time

ROOT=Path(__file__).resolve().parents[2]


def main():
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--go',default='go')
    ap.add_argument('--cc',nargs='+',default=['cc'])
    ap.add_argument('--sanitizers',action='store_true',help='requires a C compiler with ASan/UBSan runtime support')
    ap.add_argument('--out',type=Path,default=ROOT/'runs/final-regression')
    args=ap.parse_args()
    out=args.out.resolve();out.mkdir(parents=True,exist_ok=True)
    env=os.environ.copy()
    env['GOCACHE']=str(out/'gocache')
    env['GOTOOLCHAIN']='local'
    env['ZIG_GLOBAL_CACHE_DIR']=str(out/'zigcache')
    results=[]
    def run(name,cmd,cwd=ROOT):
        start=time.monotonic()
        try:
            with (out/(name+'.log')).open('w',encoding='utf-8') as log:
                log.write('COMMAND '+json.dumps([str(x) for x in cmd])+'\n');log.flush()
                p=subprocess.run([str(x) for x in cmd],cwd=cwd,env=env,stdout=log,stderr=subprocess.STDOUT,timeout=120)
            code=p.returncode
        except (OSError,subprocess.TimeoutExpired) as e:
            (out/(name+'.log')).write_text(str(e),encoding='utf-8');code=1
        results.append({'name':name,'exit_code':code,'wall_s':round(time.monotonic()-start,2),'log':name+'.log'})
        print(('PASS ' if code==0 else 'FAIL ')+name,flush=True)
        return code==0
    run('evidence-audit',[sys.executable,ROOT/'verify/tools/audit_results.py','--json',out/'audit.json'])
    run('audit-tests',[sys.executable,'-m','unittest','discover','-s','verify/tools/tests','-v'])
    # Reuse just the recorded observation adapter for monitor unit tests.
    # The full search driver imports Unix getrusage and is unnecessary here.
    source=(ROOT/'verify/monitor/search_driver.go').read_text(encoding='utf-8')
    block=source[source.index('func monView('):source.index('// emittedBy')]
    adapter=out/'monitor_adapter_test.go'
    adapter.write_text('package paxos\nimport ("coms4113/hw5/pkg/base"; "coms4113/hw5/pkg/paxosmon"; "fmt")\nvar monPeers=[]base.Address{"s1","s2","s3"}\n'+block,encoding='utf-8')
    mappings={
        ROOT/'go_original/pkg/paxos/zz_final_test.go':ROOT/'verify/regression/state_test.go',
        ROOT/'go_original/pkg/paxos/zz_monitor_adapter_test.go':adapter,
        ROOT/'go_original/pkg/paxos/zz_monitor_selftest_test.go':ROOT/'verify/monitor/monitor_selftest.go',
        ROOT/'go_original/pkg/paxosmon/monitor.go':ROOT/'verify/monitor/monitor/monitor.go',
    }
    overlay=out/'overlay_final.json'
    overlay.write_text(json.dumps({'Replace':{str(k):str(v) for k,v in mappings.items()}}),encoding='utf-8')
    run('go-handlers-and-monitor',[args.go,'test','-vet=off','-overlay',overlay,'./pkg/paxos','-run','^(TestFinal.*|TestUnit|TestMonitor(Self|StaleAcceptRequest))$','-count=1','-v','-timeout=90s'],ROOT/'go_original')
    flags=['-std=c11','-Wall','-Wextra','-Werror','-g','-O1','-UNDEBUG','-I',ROOT/'c1']
    if args.sanitizers:
        flags+=['-fsanitize=address,undefined','-fno-sanitize-recover=undefined']
    for name,source in [('c-handlers',ROOT/'verify/regression/state.c'),('c-snapshot',ROOT/'tests/snapshot.c')]:
        exe=out/(name+('.exe' if os.name=='nt' else ''))
        if run(name+'-build',args.cc+flags+[ROOT/'c1/paxos.c',ROOT/'c1/hash.c',source,'-o',exe]):
            run(name,[exe])
    (out/'summary.json').write_text(json.dumps({'checks':results,'sanitizers':args.sanitizers,'note':'Lightweight local regression; archived solvers and campaigns were not rerun.'},indent=2)+'\n',encoding='utf-8')
    return 0 if all(r['exit_code']==0 for r in results) else 1


if __name__=='__main__':
    sys.exit(main())
