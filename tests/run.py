"""Runs every tests/*.ks program and compares its output with the `# expect:` comments in it.

    python3 tests/run.py build/kestrel [extra flags...]

Pass --exclude=name.ks to skip a file.

`# expect: text` lines give stdout, in order. `# error: text` means the program must fail with a
message containing that text on stderr (compile errors exit 65, runtime errors 70).
"""

import re
import subprocess
import sys
from pathlib import Path

binary, *flags = sys.argv[1:]
exclude = {f.split("=", 1)[1] for f in flags if f.startswith("--exclude=")}
flags = [f for f in flags if not f.startswith("--exclude=")]
root = Path(__file__).parent
failed = 0
files = sorted(p for p in root.glob("*.ks") if p.name not in exclude)
for path in files:
    src = path.read_text()
    expect = re.findall(r"# expect: ?(.*)", src)
    errors = re.findall(r"# error: ?(.*)", src)
    p = subprocess.run([binary, *flags, str(path)], capture_output=True, text=True, timeout=120)
    out = p.stdout.splitlines()
    problems = []
    if out != expect:
        for i in range(max(len(out), len(expect))):
            a = out[i] if i < len(out) else "<missing>"
            b = expect[i] if i < len(expect) else "<missing>"
            if a != b:
                problems.append(f"line {i + 1}: got {a!r}, expected {b!r}")
                break
    if errors:
        if p.returncode == 0:
            problems.append("expected an error, but the program succeeded")
        for e in errors:
            if e not in p.stderr:
                problems.append(f"stderr lacks {e!r}: {p.stderr.strip()!r}")
    elif p.returncode != 0:
        problems.append(f"exit code {p.returncode}: {p.stderr.strip()}")
    if problems:
        failed += 1
        print(f"FAIL {path.name}: " + "; ".join(problems))
print(f"{len(files) - failed}/{len(files)} passed ({' '.join([Path(binary).name, *flags])})")
sys.exit(1 if failed else 0)
