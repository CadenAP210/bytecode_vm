"""Times every benchmark under Kestrel's variants and other interpreters (best of 3 runs).

    python3 bench/run.py          -> results/benchmarks.json, results/benchmarks.svg
"""

import json
import shutil
import subprocess
import time
from pathlib import Path

root = Path(__file__).resolve().parent.parent
BENCHES = ["fib", "loop", "sieve", "trees", "strings", "closures"]
RUNNERS = [
    ("Kestrel", ["build/kestrel"], "ks"),
    ("Kestrel, switch dispatch", ["build/kestrel-switch"], "ks"),
    ("Kestrel, no optimisations", ["build/kestrel", "--no-opt"], "ks"),
    ("Python 3", ["python3"], "py"),
    ("Ruby", ["ruby"], "rb"),
    ("Node, interpreter only", ["node", "--jitless"], "js"),
    ("Node, with JIT", ["node"], "js"),
]


def version(cmd):
    try:
        out = subprocess.run(cmd, capture_output=True, text=True).stdout.strip()
        return out.splitlines()[0] if out else ""
    except FileNotFoundError:
        return None


def main():
    results = {"versions": {"python3": version(["python3", "--version"]), "ruby": version(["ruby", "--version"]),
                            "node": version(["node", "--version"])}, "times": {}}
    for name, cmd, ext in RUNNERS:
        if not shutil.which(cmd[0]) and not (root / cmd[0]).exists():
            continue
        row = {}
        for b in BENCHES:
            best, out = None, None
            for _ in range(3):
                t = time.perf_counter()
                p = subprocess.run(cmd + [str(root / "bench" / f"{b}.{ext}")], capture_output=True, text=True, cwd=root)
                dt = time.perf_counter() - t
                if p.returncode != 0:
                    raise SystemExit(f"{name} failed on {b}: {p.stderr}")
                out = p.stdout.strip()
                best = dt if best is None else min(best, dt)
            row[b] = {"seconds": best, "output": out}
        results["times"][name] = row
        print(f"{name:28s}" + "".join(f"{b} {row[b]['seconds']:6.2f}s  " for b in BENCHES), flush=True)
    outputs = {b: {r["output"] for r in (results["times"][n][b] for n in results["times"])} for b in BENCHES}
    assert all(len(v) == 1 for v in outputs.values()), f"outputs differ: {outputs}"
    (root / "results").mkdir(exist_ok=True)
    (root / "results" / "benchmarks.json").write_text(json.dumps(results, indent=1))
    chart(results)


def chart(results):
    names = [n for n in results["times"] if n != "Node, with JIT"]
    colors = {"Kestrel": "#2e86ab", "Kestrel, switch dispatch": "#7fb8d6", "Kestrel, no optimisations": "#b9d7e8",
              "Python 3": "#e07a5f", "Ruby": "#c94f7c", "Node, interpreter only": "#3b9c6e"}
    W, row_h, bar_h, left = 760, 112, 14, 90
    H = 60 + row_h * len(BENCHES) + 20 * len(names)
    tmax = max(results["times"][n][b]["seconds"] for n in names for b in BENCHES)
    scale = (W - left - 70) / tmax
    s = [f'<svg xmlns="http://www.w3.org/2000/svg" width="{W}" height="{H}" font-family="sans-serif" font-size="11">',
         '<rect width="100%" height="100%" fill="white"/>',
         '<text x="20" y="24" font-size="14">Run time in seconds (best of 3, lower is better)</text>']
    for i, b in enumerate(BENCHES):
        y0 = 44 + i * row_h
        s.append(f'<text x="20" y="{y0 + 4 + bar_h * len(names) / 2}" font-size="12">{b}</text>')
        for j, n in enumerate(names):
            t = results["times"][n][b]["seconds"]
            y = y0 + j * bar_h
            s.append(f'<rect x="{left}" y="{y}" width="{max(1, t * scale):.1f}" height="{bar_h - 3}" fill="{colors[n]}"/>')
            s.append(f'<text x="{left + t * scale + 4:.1f}" y="{y + bar_h - 5}" fill="#444">{t:.2f}</text>')
    ly = 44 + len(BENCHES) * row_h
    for j, n in enumerate(names):
        s.append(f'<rect x="{left}" y="{ly + 20 * j}" width="12" height="12" fill="{colors[n]}"/>')
        s.append(f'<text x="{left + 18}" y="{ly + 20 * j + 10}">{n}</text>')
    s.append("</svg>")
    (root / "results" / "benchmarks.svg").write_text("\n".join(s))


if __name__ == "__main__":
    main()
