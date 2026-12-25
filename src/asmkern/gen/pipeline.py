"""Out-of-order model of one loop: predicts the cycles per pass of an instruction order, to discard hopeless candidates before they cost a measurement.

What it models: six fused uops renamed per cycle in program order into a reorder buffer (512) and three schedulers (arithmetic 97, load 70, store 38); an
arithmetic uop is bound to port 0 or 5 when it is renamed, to the port with fewer waiting uops; every port starts its oldest ready uop each cycle; first-level
cache hits. What it does not model: cache misses, bank and 4K conflicts, replays, the uop cache. So it ranks orders; only a measurement decides.
"""
import uarch

ROB, SCHED, LOADQ, STOREQ, LOAD_LATENCY = 512, 97, 70, 38, 7


def _decode(ins):
    """[(kind, latency)] in execution order for one instruction, and its fused uop count. Kinds: p0 p5 p05 load store alu"""
    ports, lat = uarch.lookup(ins.op)
    if ins.zero_idiom or ins.reg_move:
        return [], 1
    ports = list(ports)
    if ins.op in uarch._LOAD_ONLY and ins.mem or ins.pure_load or ins.store:
        ports = [p for p in ports if p in ("p0",) and not ins.pure_load]
    out = []
    if ins.mem and not ins.store:
        out.append(("load", LOAD_LATENCY if ports else 7 if ins.width > 16 else 5))
    for n, p in enumerate(ports):
        kind = {"ymul": "p05", "yadd": "p05", "p06": "alu", "p1": "alu", "alu": "alu"}.get(p, p)
        out.append((kind, lat if n == len(ports) - 1 else 1))
    if ins.store:
        out.append(("store", 1))
    return out, max(1, len(ports) + (ins.store and bool(ports)))


def simulate(block, order=None, passes=24, warm=8):
    seq = [block.ins[i] for i in (order or range(len(block.ins)))] + block.tail
    dec = [_decode(i) for i in seq]
    # register dependences between dynamic instructions; stores forward to nothing (loops here never reload what they store within a few passes)
    lastw, done_at = {}, []                              # done_at[dynamic index] = cycle of the result
    waiting = {k: [] for k in ("p0", "p5", "load", "store", "alu")}
    narrow = all(i.width < 64 for i in seq)
    width = {"p0": 1, "p5": 1, "load": 3 if narrow else 2, "store": 2 if narrow else 1, "alu": 3}
    inflight = []                                        # reorder buffer: dynamic indices in order
    n_dyn, pos, cyc, marks, head = 0, 0, 0, [], 0
    total = passes * len(seq)
    uops_left, start = {}, {}
    while head < total and cyc < 200000:
        # retire (8 per cycle)
        r = 0
        while head < n_dyn and r < 8 and done_at[head] is not None and done_at[head] <= cyc:
            if head % len(seq) == len(seq) - 1:
                marks.append(cyc)
            head += 1
            r += 1
        # execute
        for port, q in waiting.items():
            slots, k = width[port], 0
            while k < len(q) and slots:
                dyn, idx, ready_deps, lat, last = q[k]
                ok = all(done_at[d] is not None and done_at[d] <= cyc for d in ready_deps) and (idx == 0 or start.get((dyn, idx - 1), 1 << 60) <= cyc)
                if ok:
                    q.pop(k)
                    slots -= 1
                    start[(dyn, idx)] = cyc + lat
                    if last:
                        done_at[dyn] = cyc + lat
                else:
                    k += 1
        # rename
        room = 6
        while pos < total and room > 0:
            i = pos % len(seq)
            uops, fused = dec[i]
            if n_dyn - head >= ROB or len(waiting["p0"]) + len(waiting["p5"]) + len(waiting["alu"]) >= SCHED or len(waiting["load"]) >= LOADQ or len(waiting["store"]) >= STOREQ:
                break
            room -= fused
            x = seq[i]
            deps = {lastw[r] for r in x.reads if r in lastw and r != "flags"}
            done_at.append(None)
            if not uops:
                src = [done_at[d] for d in deps]
                if any(s is None for s in src):          # an eliminated move is an alias of its source
                    lastw_alias = max(deps)
                    done_at[n_dyn] = 0
                    for r in x.writes:
                        lastw[r] = lastw_alias
                    n_dyn += 1
                    pos += 1
                    continue
                done_at[n_dyn] = max(src, default=0)
            addr = {lastw[r] for r in x.reads if r in lastw and r.startswith("r:")}
            for idx, (kind, lat) in enumerate(uops):
                p = kind
                if kind == "p05":
                    p = "p0" if len(waiting["p0"]) <= len(waiting["p5"]) else "p5"
                if kind == "tmul" or kind.startswith("t"):
                    raise ValueError("no tile model")
                d = addr if kind == "load" else deps
                waiting[p].append((n_dyn, idx if kind != "store" or len(uops) == 1 else idx, tuple(d), lat, idx == len(uops) - 1))
            for r in x.writes:
                lastw[r] = n_dyn
            n_dyn += 1
            pos += 1
        cyc += 1
    return (marks[-1] - marks[warm - 1]) / (passes - warm)


if __name__ == "__main__":
    import kernels, sys, time
    for n, s in kernels.KERNELS.items():
        if sys.argv[1:] and sys.argv[1] not in n:
            continue
        t = time.time()
        k = s.build(s.default, n)
        for b in k.blocks:
            if b.loop and b.name == "main":
                c = simulate(b)
                print(f"{n:18} model {c:7.2f} cycles per pass, bound {uarch.bound(b.ins + b.tail)[0]:7.2f}   ({time.time() - t:.2f} s)")
