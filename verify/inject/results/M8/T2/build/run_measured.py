import resource
import subprocess
import sys
import time

start = time.monotonic()
result = subprocess.run(sys.argv[1:])
usage = resource.getrusage(resource.RUSAGE_CHILDREN)
print(f"wall_s={time.monotonic() - start:.3f} peak_rss_bytes={usage.ru_maxrss}", file=sys.stderr)
sys.exit(result.returncode if result.returncode >= 0 else 128 - result.returncode)
