# Reconstruct blind review inputs (M8)

The anonymizer removed only activation instrumentation from the instrumented `paxos.c` copies. N1 uses the unchanged first translation. The source chosen by each `meta.json` plus the deletions below reconstructs all 20 case inputs byte for byte. All headers and hash sources already matched their anonymous copies. The ten original attribution input symlinks were also checked against the blind inputs or frozen repaired translation before archival.

Run this recipe at the root of a reproduction checkout with Python 3. Set `VARIANT` to the desired ID and `SANDBOX` to an empty or dedicated scratch directory. The recipe writes the four inputs only. The original brief is copied verbatim under its original case filename.

```sh
python3 -B - "$VARIANT" "$SANDBOX" <<'PYTHON'
import hashlib
import json
from pathlib import Path
import sys

variant, sandbox = sys.argv[1:]
cases = {
    'N1': ['case-27', [], 'c7b212667115121d84cac22c2fecc9230e55de070a4b7f3610c351741669fbfe', '68a87894f6e7768e64bc6e7ed3e6f3dbccbb0e9695b4bd383530f5023977f324', '8e8b9d35d53ecedd607a7f064bcaae39cb992553aaa4edf378682b0541ce741d'],
    'A1': ['case-04', [[5, 11], [373, 377]], '2d52f63530bf764bc3bbfacf3285d8e7399853501c6b61d18647e9a454d5a45f', 'cdb8a8e8bd85ebe58379f80d3b18cf28a91807b00a1daf0c8eb128d3ef42a445', '8e8b9d35d53ecedd607a7f064bcaae39cb992553aaa4edf378682b0541ce741d'],
    'A2': ['case-11', [[5, 11], [359, 360]], '5deb27cbea49ed7d3b6a01bff7c96e66b0929bd343af1dff6872c492679eadf7', 'cdb8a8e8bd85ebe58379f80d3b18cf28a91807b00a1daf0c8eb128d3ef42a445', '8e8b9d35d53ecedd607a7f064bcaae39cb992553aaa4edf378682b0541ce741d'],
    'A3': ['case-19', [[5, 11], [473, 475]], 'a11ee6a5a47a3a7f16f6fc5cc1ea52f83956382500223089e49ed20640468518', 'cdb8a8e8bd85ebe58379f80d3b18cf28a91807b00a1daf0c8eb128d3ef42a445', '8e8b9d35d53ecedd607a7f064bcaae39cb992553aaa4edf378682b0541ce741d'],
    'A4': ['case-02', [[5, 11], [357, 359]], '07154b9fd1d6f76afad935fcbba75a545751e9f0d77b9fda32480d8c51eb8c62', 'cdb8a8e8bd85ebe58379f80d3b18cf28a91807b00a1daf0c8eb128d3ef42a445', '8e8b9d35d53ecedd607a7f064bcaae39cb992553aaa4edf378682b0541ce741d'],
    'T1': ['case-08', [[5, 11], [109, 111]], '55736cbdbe8e7b4cec9bbf130300c8e8b0fd8aef4ad804a57ccabc8d8a2fa41c', 'cdb8a8e8bd85ebe58379f80d3b18cf28a91807b00a1daf0c8eb128d3ef42a445', '8e8b9d35d53ecedd607a7f064bcaae39cb992553aaa4edf378682b0541ce741d'],
    'T2': ['case-15', [[5, 11], [52, 57]], '7855c9a8b856d6f0534fd306cfd643486b89b4849addf2bce92eaa8f109e9b1a', 'cdb8a8e8bd85ebe58379f80d3b18cf28a91807b00a1daf0c8eb128d3ef42a445', '8e8b9d35d53ecedd607a7f064bcaae39cb992553aaa4edf378682b0541ce741d'],
    'T3': ['case-23', [[5, 11], [216, 218]], 'cc89623c3324d00f6ddf35ab36ef48ca5105d9bf4e4646dc6fbeef1d8bdabf34', 'cdb8a8e8bd85ebe58379f80d3b18cf28a91807b00a1daf0c8eb128d3ef42a445', '8e8b9d35d53ecedd607a7f064bcaae39cb992553aaa4edf378682b0541ce741d'],
    'T4': ['case-31', [[5, 11], [262, 269]], 'a1ee2c95b334853aa27d47d6ff79f59d103b75eab09f87b9549fbbe1946a72d6', 'cdb8a8e8bd85ebe58379f80d3b18cf28a91807b00a1daf0c8eb128d3ef42a445', '8e8b9d35d53ecedd607a7f064bcaae39cb992553aaa4edf378682b0541ce741d'],
    'B1': ['case-01', [[5, 11], [454, 456]], 'eb948cc45c78ac093c4b8ca933aa6bb7b4dcca25f1e566bd1f52ee3dd3e7872f', 'cdb8a8e8bd85ebe58379f80d3b18cf28a91807b00a1daf0c8eb128d3ef42a445', '8e8b9d35d53ecedd607a7f064bcaae39cb992553aaa4edf378682b0541ce741d'],
    'B2': ['case-20', [[5, 11], [458, 460]], '3f04e9c378e33b0e002124d1d6a227532386b69a73ef41b3e601f4aa40237868', 'cdb8a8e8bd85ebe58379f80d3b18cf28a91807b00a1daf0c8eb128d3ef42a445', '8e8b9d35d53ecedd607a7f064bcaae39cb992553aaa4edf378682b0541ce741d'],
    'B3': ['case-29', [[5, 11], [461, 462]], 'abf15ed8401a3af0211b51c2e5552c4a5b84c2f47feafc31e89691e8d7dcbd44', 'cdb8a8e8bd85ebe58379f80d3b18cf28a91807b00a1daf0c8eb128d3ef42a445', '8e8b9d35d53ecedd607a7f064bcaae39cb992553aaa4edf378682b0541ce741d'],
    'B4': ['case-25', [[5, 11], [443, 445]], '888df27182ce4f1cf8447cd8d9dc2308775e3e2e95bb837e3d7706d5987b4259', 'cdb8a8e8bd85ebe58379f80d3b18cf28a91807b00a1daf0c8eb128d3ef42a445', '8e8b9d35d53ecedd607a7f064bcaae39cb992553aaa4edf378682b0541ce741d'],
    'C1': ['case-32', [[5, 11], [466, 469]], '1d2a2ee71a44c0d01f6f924a41ad256ff0fdbb3d6bc74c6ddf14552dbf1ce01b', 'cdb8a8e8bd85ebe58379f80d3b18cf28a91807b00a1daf0c8eb128d3ef42a445', '8e8b9d35d53ecedd607a7f064bcaae39cb992553aaa4edf378682b0541ce741d'],
    'C2': ['case-24', [[5, 11], [327, 327]], '3f5e329c848cb3cbb60491a15cc4663fee57d1d9717c28f6f6cabddf23511bfd', 'cdb8a8e8bd85ebe58379f80d3b18cf28a91807b00a1daf0c8eb128d3ef42a445', '8e8b9d35d53ecedd607a7f064bcaae39cb992553aaa4edf378682b0541ce741d'],
    'C3': ['case-28', [[5, 11], [262, 269]], 'a1ee2c95b334853aa27d47d6ff79f59d103b75eab09f87b9549fbbe1946a72d6', 'cdb8a8e8bd85ebe58379f80d3b18cf28a91807b00a1daf0c8eb128d3ef42a445', '8e8b9d35d53ecedd607a7f064bcaae39cb992553aaa4edf378682b0541ce741d'],
    'V1': ['case-21', [[5, 11], [247, 249]], '6d7c2bf24a4927b5fe666eecd396a35200c329b267027e4cd07744ea9254c030', 'cdb8a8e8bd85ebe58379f80d3b18cf28a91807b00a1daf0c8eb128d3ef42a445', '8e8b9d35d53ecedd607a7f064bcaae39cb992553aaa4edf378682b0541ce741d'],
    'D1': ['case-30', [[5, 11], [265, 267]], '80f13e5fb153eaf9af0dcd13243631c4a5a7b584e33ff4d80aca52616dbfd4e0', 'cdb8a8e8bd85ebe58379f80d3b18cf28a91807b00a1daf0c8eb128d3ef42a445', '8e8b9d35d53ecedd607a7f064bcaae39cb992553aaa4edf378682b0541ce741d'],
    'X1': ['case-26', [[5, 11], [466, 466]], 'aeb20272ce1606f36e8d150ae76e53f55129818f5da6547ff2a416fd80e777eb', 'cdb8a8e8bd85ebe58379f80d3b18cf28a91807b00a1daf0c8eb128d3ef42a445', '8e8b9d35d53ecedd607a7f064bcaae39cb992553aaa4edf378682b0541ce741d'],
    'X2': ['case-22', [[5, 11], [480, 480]], '229a296806ea5dda32de584a93463759fc7c05b0dd26cfea66e0ddf8ab696530', 'cdb8a8e8bd85ebe58379f80d3b18cf28a91807b00a1daf0c8eb128d3ef42a445', '8e8b9d35d53ecedd607a7f064bcaae39cb992553aaa4edf378682b0541ce741d'],

}
case, deleted_lines, expected_c, expected_h, expected_hash = cases[variant]
agents = Path("verify/inject/agents")
meta = json.loads((agents.parent / "faults" / variant / "meta.json").read_text())
header_dir = Path(meta["c_header_dir"])
lines = Path(meta["c_source"]).read_bytes().splitlines(keepends=True)
paxos = b"".join(line for i, line in enumerate(lines, 1)
                 if not any(first <= i <= last for first, last in deleted_lines))
sources = {
    "paxos.c": (paxos, expected_c),
    "paxos.h": ((header_dir / "paxos.h").read_bytes(), expected_h),
    "hash.c": ((header_dir / "hash.c").read_bytes(), expected_hash),
}
for name, (data, expected) in sources.items():
    if hashlib.sha256(data).hexdigest() != expected:
        raise SystemExit(f"Blind-source hash mismatch: {name}")
out = Path(sandbox).resolve() / case / "input"
out.mkdir(parents=True, exist_ok=False)
for name, (data, _) in sources.items():
    (out / name).write_bytes(data)
(out / "REVIEW_BRIEF.md").write_bytes((agents / "review_brief.md").read_bytes())
print(out.parent)
PYTHON
```

The command prints the staged case directory. Export it as `CASE` for attribution. In the reproduction copy, create the historical `input` link beside that cell’s `review` folder so test source includes such as `../../input/paxos.h` resolve. Keep the reviewed-side and baseline-side builds separate. Baseline builds use the frozen `c1/` sources.

```sh
export CASE
cell="verify/inject/results/M8/$VARIANT"
ln -s "$CASE/input" "$cell/input"
```

Use [the per-variant attribution brief](attribution/) and the cell’s `attribution.md` and `build/` scripts where available to compile and run the recorded tests on both targets. Run from the repository root unless the script or brief specifies a different working directory. A rerun should record the compiler and SDK, sanitizer options, command, exit status, and any differences from the archived result.
