import importlib.util
import json
from pathlib import Path
import shutil
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]
spec = importlib.util.spec_from_file_location('audit_results', ROOT/'verify/tools/audit_results.py')
audit = importlib.util.module_from_spec(spec)
spec.loader.exec_module(audit)


class EvidenceAuditTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root = Path(self.tmp.name)
        paths = list(audit.PINS) + ['verify/inject/PREREG.txt', 'verify/inject/EXPECTATIONS.md', 'verify/inject/README.md', 'verify/inject/results/matrix_run.log']
        paths += [str(p.relative_to(ROOT)) for p in (ROOT/'verify/inject/results').glob('*/*/verdict.json')]
        for rel in paths:
            target = self.root/rel
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(ROOT/rel, target)
        self.addCleanup(self.tmp.cleanup)

    def verdict(self, method_id, variant_id, **changes):
        p = self.root/f'verify/inject/results/{method_id}/{variant_id}/verdict.json'
        d = json.loads(p.read_text())
        d.update(changes)
        p.write_text(json.dumps(d), encoding='utf-8')

    def test_complete_matrix_and_qualified_control_scores(self):
        result = audit.audit(self.root)
        self.assertTrue(result['ok'],result['errors'])
        self.assertEqual((result['recorded_verdicts'],result['inferred_na'],result['paper_cells']),(170,10,180))
        self.assertEqual(result['cells']['M4/X2']['display'],'FP')
        self.assertEqual(result['cells']['M2/X2']['display'],'Order only')
        self.assertEqual(result['cells']['M2/B1']['display'],'Bookkeeping')
        self.assertEqual(result['methods']['M8']['count'],15)
        self.assertEqual(result['review_attribution']['stored_attributed'],42)

    def test_missing_cell_is_not_a_miss(self):
        (self.root/'verify/inject/results/M4/A1/verdict.json').unlink()
        self.assertFalse(audit.audit(self.root)['ok'])

    def test_wrong_identity_rejected(self):
        self.verdict('M2','A1',variant='A2')
        self.assertFalse(audit.audit(self.root)['ok'])

    def test_unknown_status_rejected(self):
        self.verdict('M4','A1',outcome='PASSED-MAYBE')
        self.assertFalse(audit.audit(self.root)['ok'])

    def test_modified_source_rejected_but_crlf_allowed(self):
        p=self.root/'c1/paxos.c'
        original=p.read_bytes().replace(b'\r\n',b'\n')
        p.write_bytes(original.replace(b'\n',b'\r\n'))
        self.assertTrue(audit.audit(self.root)['ok'])
        p.write_bytes(original+b'/* changed */')
        self.assertFalse(audit.audit(self.root)['ok'])

    def test_preregistration_tampering_rejected(self):
        p=self.root/'verify/inject/EXPECTATIONS.md'
        p.write_bytes(p.read_bytes()+b'changed')
        self.assertFalse(audit.audit(self.root)['ok'])

    def test_dnf_subrun_does_not_erase_completed_detection(self):
        result=audit.audit(self.root)
        self.assertEqual(result['cells']['M6/B2']['raw'],'DET')
        self.assertIn('S2c',result['cells']['M6/B2']['dnf_runs'])

    def test_table_drift_is_rejected(self):
        p=self.root/'verify/inject/README.md'
        p.write_text(p.read_text(encoding='utf-8').replace('[FP](results/M4/X2/verdict.json)','[DET](results/M4/X2/verdict.json)'),encoding='utf-8')
        self.assertFalse(audit.audit(self.root)['ok'])

    def test_unknown_m7_na_file_rejected(self):
        self.verdict('M6','N1',method='M7')
        p=self.root/'verify/inject/results/M7/N1/verdict.json'
        p.parent.mkdir(parents=True)
        shutil.copyfile(self.root/'verify/inject/results/M6/N1/verdict.json',p)
        self.assertFalse(audit.audit(self.root)['ok'])

    def test_empty_invocation_log_rejected(self):
        (self.root/'verify/inject/results/matrix_run.log').write_text('')
        self.assertFalse(audit.audit(self.root)['ok'])


if __name__=='__main__':
    unittest.main()
