"""Exercise orchestration with tiny fake drivers, never actual verification."""
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT=Path(__file__).resolve().parents[3]
SHELL=os.environ.get('FV_TEST_SH') or shutil.which('sh')
if not SHELL and os.name=='nt' and Path('C:/Program Files/Git/bin/bash.exe').exists():
    SHELL='C:/Program Files/Git/bin/bash.exe'


@unittest.skipUnless(SHELL,'POSIX shell required to exercise run_matrix.sh')
class MatrixRunnerTests(unittest.TestCase):
    def setUp(self):
        self.tmp=tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.root=Path(self.tmp.name)
        self.inject=self.root/'verify/inject'
        (self.inject/'methods').mkdir(parents=True)
        (self.inject/'results/M1/N1').mkdir(parents=True)
        shutil.copyfile(ROOT/'verify/inject/run_matrix.sh',self.inject/'run_matrix.sh')
        (self.inject/'EXPECTATIONS.md').write_text('fixture\n')
        self.bin=self.root/'bin';self.bin.mkdir()
        py=sys.executable.replace('\\','/')
        (self.bin/'python3').write_text('#!/bin/sh\nexec "'+py+'" "$@"\n',encoding='utf-8')
        for name in ['git','shasum']:
            (self.bin/name).write_text('#!/bin/sh\nexit 0\n')
        for p in self.bin.iterdir():p.chmod(0o755)
        self.env=dict(os.environ,PATH=str(self.bin)+os.pathsep+os.environ.get('PATH',''))

    def execute(self,body,method='M1'):
        (self.inject/'methods/M1.sh').write_text('#!/bin/sh\n'+body,encoding='utf-8')
        return subprocess.run([SHELL,'verify/inject/run_matrix.sh',method],cwd=self.root,env=self.env,capture_output=True,text=True,timeout=60)

    def test_expected_detection_is_success(self):
        p=self.execute('mkdir -p "verify/inject/results/M1/$1"\nprintf \'{"method":"M1","variant":"%s","outcome":"DET"}\\n\' "$1" > "verify/inject/results/M1/$1/verdict.json"\n')
        self.assertEqual(p.returncode,0,p.stderr)

    def test_failed_driver_cannot_reuse_old_verdict(self):
        old=self.inject/'results/M1/N1/verdict.json'
        old.write_text(json.dumps({'method':'M1','variant':'N1','outcome':'DET'}))
        p=self.execute('exit 75\n')
        self.assertEqual(p.returncode,1,p.stderr)
        self.assertFalse(old.exists())
        self.assertEqual(len(list((self.inject/'results/_attempts').rglob('verdict.json'))),1)
        self.assertIn('NO VALID VERDICT',(self.inject/'results/matrix_run.log').read_text())

    def test_unsupported_method_fails_before_writes(self):
        p=self.execute('exit 0\n',method='M8')
        self.assertEqual(p.returncode,2,p.stderr)
        self.assertFalse((self.inject/'results/matrix_run.log').exists())


if __name__=='__main__':
    unittest.main()
