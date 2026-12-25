#!/usr/bin/env python3
"""Writes S/*.S from gen/kernels.py (what the kernels compute) and gen/tuned.json (which parameters and instruction orders won).

  generate.py            rewrite the files
  generate.py --check    fail if a file differs from what the generator produces (a ctest runs this)
  generate.py --bounds   print the port bound of every loop
"""
import json, os, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import gwasm, kernels, uarch

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(os.path.dirname(HERE), "S")
FILES = {"gemm": "gwa_[sd]gemm", "star": "gwa_star", "life": "gwa_life", "smm": "gwa_smm", "scatter": "gwa_scatter", "vmath": "gwa_(exp|log|sin)"}


def text(names, tuned):
    out = gwasm.HEADER
    for n in names:
        t = tuned.get(n)
        spec = kernels.KERNELS[n]
        k = spec.build(t["params"] if t else spec.default, n)
        lim = [f"{b.title or b.name}: {uarch.bound(b.ins + b.tail)[0]:.2f} cycles ({uarch.bound(b.ins + b.tail)[1]})" for b in k.blocks if b.loop]
        prov = "model: at least " + "; ".join(lim) + "\n"
        prov += "instruction order: " + ("as written in gen/kernels.py" if not t or not t["orders"] else f"gen/tuned.json, found in {t['search']['generations']} generations")
        if t:
            prov += f"\nmeasured in isolation: {t['search']['relative_to_compiler']:.3f} of the time of the compiler's version (incumbent.cpp)"
        out += k.emit((t["orders"] or None) if t else None, provenance=prov)
    return out + gwasm.FOOTER


def main():
    import re
    f = f"{HERE}/tuned.json"
    tuned = json.load(open(f)) if os.path.exists(f) else {}
    if "--bounds" in sys.argv:
        for n, s in kernels.KERNELS.items():
            k = s.build(tuned.get(n, {}).get("params", s.default), n)
            for b in k.blocks:
                if b.loop:
                    c, what, lim = uarch.bound(b.ins + b.tail)
                    print(f"{n:20} {b.name:5} {b.title:18} {c:7.2f} cycles, limited by {what:10} " + " ".join(f"{a}={v:.1f}" for a, v in lim.items() if v))
        return 0
    bad = 0
    os.makedirs(OUT, exist_ok=True)
    for base, rx in FILES.items():
        t = text([n for n in kernels.KERNELS if re.match(rx, n)], tuned)
        p = f"{OUT}/{base}.S"
        if "--check" in sys.argv:
            if not os.path.exists(p) or open(p).read() != t:
                print(f"{p} is not what gen/generate.py produces")
                bad = 1
        else:
            open(p, "w").write(t)
    return bad


if __name__ == "__main__":
    sys.exit(main())
