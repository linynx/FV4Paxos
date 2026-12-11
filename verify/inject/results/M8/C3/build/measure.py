import resource
import subprocess
import sys
import time
from pathlib import Path

started = time.monotonic()
result = subprocess.run(sys.argv[2:], check=False)
elapsed = time.monotonic() - started
usage = resource.getrusage(resource.RUSAGE_CHILDREN)
Path(sys.argv[1]).write_text(
    f"wall_s={elapsed:.6f}\nmax_rss_bytes={usage.ru_maxrss}\n"
    f"returncode={result.returncode}\n"
)
sys.exit(result.returncode if result.returncode >= 0 else 128 - result.returncode)
