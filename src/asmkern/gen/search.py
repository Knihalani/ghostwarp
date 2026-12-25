#!/usr/bin/env python3
"""Evolves instruction orders and kernel parameters against measurements.

  search.py <kernel> [--hold SECONDS] [--rounds N] [--state DIR] [--confirm] [--commit]

Genome: the kernel's parameters and, for each searched block, the order of its instructions. Mutations move instructions within the freedom of the dependence
graph; an order is only measured if it is a topological order, if registers suffice and if the kernel's output equals the reference bit for bit.
A run lasts at most --hold seconds and resumes from the state directory, so a long search is a sequence of short holds of tools/cpu-lock.
The best of thousands of noisy samples is partly luck. --confirm therefore measures the leaders again from scratch, next to the natural order of every
parameter set in the pool, and keeps a searched order only if it is more than 0.7% faster than the best natural one.
--commit writes the confirmed genome to gen/tuned.json; generate.py then rebuilds the .S files from it.
"""
import argparse, json, os, random, subprocess, sys, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import gwasm, kernels, pipeline, uarch

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
CLANG = os.environ.get("CLANGXX", "clang++")
CXXFLAGS = ["-O3", "-std=c++20", "-march=sapphirerapids", "-mprefer-vector-width=512", "-ffp-contract=off", "-fPIC", f"-I{ROOT}/.."]


def sh(cmd):
    r = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    if r.returncode:
        raise RuntimeError(" ".join(cmd) + "\n" + r.stdout[-3000:])
    return r.stdout


def tools(state):
    drv, inc = f"{state}/driver", f"{state}/incumbent.o"
    src = [f"{ROOT}/tune/driver.cpp", f"{ROOT}/tune/lab.h", f"{ROOT}/reference.h", f"{ROOT}/kernel_abi.h"]
    if not os.path.exists(drv) or any(os.path.getmtime(s) > os.path.getmtime(drv) for s in src):
        sh([CLANG, *CXXFLAGS, src[0], "-o", drv, "-ldl", "-lpthread"])
    if not os.path.exists(inc) or os.path.getmtime(f"{ROOT}/incumbent.cpp") > os.path.getmtime(inc):
        sh([CLANG, *CXXFLAGS, "-fvisibility=default", "-DGWA_EXPORT", "-c", f"{ROOT}/incumbent.cpp", "-o", inc])
    return drv, inc


def measure(state, spec, genomes, name, rounds, tag="cand"):
    """genomes: list of (params, orders). Returns [(cycles, ns, ghz, ok)] and the same for the incumbent."""
    drv, inc = tools(state)
    text = gwasm.HEADER
    res, names = [None] * len(genomes), []
    for i, (p, o) in enumerate(genomes):
        try:
            k = spec.build(p, name)
            text += k.emit(o, name=f"cand{i}", comments=False).replace(f".hidden cand{i}\n", "")
            names.append(i)
        except (gwasm.AllocError, ValueError) as e:
            res[i] = (1e30, 1e30, 0, str(e))
    if genomes:
        data = spec.build(genomes[0][0], name).data    # constants, shared by all candidates
        text += "\n".join(['.section .rodata,"a",@progbits', *(l for l in data if not l.startswith((".globl", ".hidden"))), ".text", ""]) if data else ""
    S, so = f"{state}/{name}.{tag}.S", f"{state}/{name}.{tag}.so"
    open(S, "w").write(text + gwasm.FOOTER)
    sh([CLANG, "-shared", "-o", so, S, inc])
    base = "gwi_" + name[4:]
    out = sh([drv, so, spec.family, str(rounds), *(f"cand{i}" for i in names), base]).split("\n")
    units, ref = float(out[0].split()[1]), None
    for l in out[1:]:
        f = l.split()
        if len(f) == 5:
            v = (float(f[1]), float(f[2]), float(f[3]), f[4])
            if f[4] != "ok":
                v = (1e30, 1e30, 0, "BAD")
            if f[0] == base:
                ref = v
            else:
                res[int(f[0][4:])] = v
    return res, ref, units


def model(k, spec, orders):
    """predicted cycles per unit of work (parameters such as the unroll factor change the work per pass)"""
    c = 0
    for b in spec.search_blocks:
        blk = next(x for x in k.blocks if x.name == b)
        c += pipeline.simulate(blk, orders[b], passes=14, warm=6) / max(1, sum(x.store for x in blk.ins))
    return c


def natural(k, spec):
    return {b: list(range(len(next(x for x in k.blocks if x.name == b).ins))) for b in spec.search_blocks}


def mutate(rng, k, orders, strength):
    out = {b: list(o) for b, o in orders.items()}
    for b, o in out.items():
        blk = next(x for x in k.blocks if x.name == b)
        pred = blk.deps()
        succ = [set() for _ in o]
        for j, ps in enumerate(pred):
            for i in ps:
                succ[i].add(j)
        for _ in range(max(1, int(rng.expovariate(1 / strength)))):
            pos = {v: n for n, v in enumerate(o)}
            r = rng.random()
            v = rng.choice(o)
            lo = max((pos[q] for q in pred[v]), default=-1) + 1
            hi = min((pos[q] for q in succ[v]), default=len(o)) - 1
            if r < 0.75:                               # move one instruction anywhere between its operands and its users
                n = rng.randint(lo, hi) if r < 0.4 else max(lo, min(hi, pos[v] + rng.choice([-3, -2, -1, 1, 2, 3])))
                o.remove(v)
                o.insert(n, v)
            else:                                      # move a run of similar instructions (same opcode) by the same distance
                d = rng.choice([-6, -4, -2, 2, 4, 6])
                same = [q for q in o if blk.ins[q].op == blk.ins[v].op and blk.ins[q].store == blk.ins[v].store]
                for q in (same if d < 0 else reversed(same)):
                    pos = {x: n for n, x in enumerate(o)}
                    lo = max((pos[x] for x in pred[q]), default=-1) + 1
                    hi = min((pos[x] for x in succ[q]), default=len(o)) - 1
                    n = max(lo, min(hi, pos[q] + d))
                    o.remove(q)
                    o.insert(n, q)
        assert blk.legal(o)
    return out


def randomised(rng, k, orders, noise):
    """List schedule with priorities = position + noise: a smooth way to jump far."""
    out = {}
    for b, o in orders.items():
        blk = next(x for x in k.blocks if x.name == b)
        pred = blk.deps()
        pr = {v: n + rng.gauss(0, noise) for n, v in enumerate(o)}
        done, seq, left = set(), [], set(o)
        while left:
            v = min((q for q in left if pred[q] <= done), key=lambda q: pr[q])
            seq.append(v)
            done.add(v)
            left.remove(v)
        out[b] = seq
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("kernel")
    ap.add_argument("--hold", type=float, default=30)
    ap.add_argument("--rounds", type=int, default=60)
    ap.add_argument("--batch", type=int, default=24)
    ap.add_argument("--state", default="/tmp/gwasm-tune")
    ap.add_argument("--confirm", action="store_true")
    ap.add_argument("--commit", action="store_true")
    ap.add_argument("--seed", type=int, default=None)
    a = ap.parse_args()
    os.makedirs(a.state, exist_ok=True)
    spec = kernels.KERNELS[a.kernel]
    f = f"{a.state}/{a.kernel}.json"
    st = json.load(open(f)) if os.path.exists(f) else {"pool": [], "gen": 0, "log": []}
    if a.confirm:
        return confirm(a, st, spec, f)
    if a.commit:
        return commit(a, st)
    rng = random.Random(a.seed if a.seed is not None else st["gen"] * 7919 + 1)
    t0 = time.time()
    if not st["pool"]:                                 # first: the natural order of every parameter combination
        combos = [{}]
        for key, vals in spec.space.items():
            combos = [dict(c, **{key: v}) for c in combos for v in vals]
        g = [(p, natural(spec.build(p, a.kernel), spec)) for p in combos]
        res, ref, units = measure(a.state, spec, g, a.kernel, a.rounds * 2)
        st["pool"] = sorted(([r[0], p, o, r[0] / ref[0]] for (p, o), r in zip(g, res) if r[3] == "ok"), key=lambda x: x[0])
        for (p, o), r in zip(g, res):
            print("natural", p, r)
        st["units"], st["natural"], st["incumbent"] = units, st["pool"][0][0], ref[0]
        print(f"incumbent {ref}")
    while time.time() - t0 < a.hold:
        pool = st["pool"]
        g = [(x[1], x[2]) for x in pool[:4]]           # survivors are measured again in every round: a lucky sample does not live long
        cand = []                                      # three times as many children as can be measured; the pipeline model picks
        for _ in range(3 * (a.batch - len(g))):
            p, o = pool[min(int(rng.expovariate(0.5)), len(pool) - 1)][1:3]
            k = spec.build(p, a.kernel)
            if rng.random() < 0.8:
                o2 = mutate(rng, k, o, rng.choice([1, 2, 5, 12]))
            else:
                o2 = randomised(rng, k, o, rng.choice([1, 3, 8, 20]))
            cand.append((model(k, spec, o2) * rng.uniform(1, 1.03), p, o2))
        cand.sort(key=lambda x: x[0])
        g += [(p, o) for _, p, o in cand[:a.batch - len(g)]]
        res, ref, _ = measure(a.state, spec, g, a.kernel, a.rounds)
        new = []
        for n, ((p, o), r) in enumerate(zip(g, res)):
            if r[3] != "ok":
                if r[3] == "BAD":
                    print("BAD OUTPUT", p)
                continue
            c = r[0] / ref[0]                          # relative to the incumbent in the same run
            if n < 4 and n < len(pool):
                c = 0.5 * c + 0.5 * pool[n][3]
            new.append([r[0], p, o, c])
        new += pool[4:]
        seen, keep = set(), []
        for x in sorted(new, key=lambda x: x[3]):
            h = json.dumps([x[1], x[2]])
            if h not in seen:
                seen.add(h)
                keep.append(x)
        st["pool"] = keep[:16]
        st["gen"] += 1
        st["log"].append([st["gen"], round(keep[0][0], 2), round(ref[0], 2), round(res[0][2], 2)])
    json.dump(st, open(f, "w"))
    k = spec.build(st["pool"][0][1], a.kernel)
    b = next(x for x in k.blocks if x.name == spec.search_blocks[0])
    print(f"{a.kernel}: gen {st['gen']} best {st['pool'][0][0]:.2f} cycles, {st['pool'][0][3]:.3f} of the incumbent; natural {st['natural']:.2f}, incumbent {st['incumbent']:.2f}; "
          f"params {st['pool'][0][1]}; bound per pass {uarch.bound(b.ins + b.tail)[:2]}")
    for l in st["log"][-4:]:
        print("  ", l)


def confirm(a, st, spec, f, runs=7):
    """fresh samples in separate processes; the figure is the median over the processes of the time relative to the compiler's version"""
    g, nat = [], []
    for x in st["pool"]:
        n = natural(spec.build(x[1], a.kernel), spec)
        if len(nat) < 4 and not any(p == x[1] for p, _ in nat):
            nat.append((x[1], n))
        if len(g) < 4 and x[2] != n:
            g.append((x[1], x[2]))
    g = nat + g
    rel = [[] for _ in g]
    for _ in range(runs):
        res, ref, _ = measure(a.state, spec, g, a.kernel, a.rounds, tag="confirm")
        for q, r in zip(rel, res):
            q.append(r[0] / ref[0])
    med = [sorted(q)[runs // 2] for q in rel]
    bn = min(range(len(nat)), key=lambda i: med[i])
    best = min(range(len(g)), key=lambda i: med[i])
    if med[best] > med[bn] * 0.993:
        best = bn
    st["final"] = {"params": g[best][0], "orders": None if best < len(nat) else g[best][1], "relative": round(med[best], 3), "natural": round(med[bn], 3)}
    json.dump(st, open(f, "w"))
    print(f"{a.kernel}: confirmed {med[best]:.3f} of the compiler's time ({'searched' if best >= len(nat) else 'natural'} order, {g[best][0]}, runs {min(rel[best]):.3f} .. {max(rel[best]):.3f}); "
          f"natural orders {[(p, round(m, 3)) for (p, _), m in zip(nat, med)]}, searched {[round(m, 3) for m in med[len(nat):]]}")


def commit(a, st):
    if "final" not in st:
        sys.exit("run --confirm first")
    f = f"{HERE}/tuned.json"
    t = json.load(open(f)) if os.path.exists(f) else {}
    w = st["final"]
    t[a.kernel] = {"params": w["params"], "orders": w["orders"], "search": {"generations": st["gen"], "relative_to_compiler": w["relative"], "natural_order": w["natural"]}}
    with open(f, "w") as h:
        h.write("{\n" + ",\n".join(f' "{k}": {json.dumps(t[k])}' for k in sorted(t)) + "\n}\n")


if __name__ == "__main__":
    main()
