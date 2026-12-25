"""Port model of the server Golden / Raptor Cove core (Sapphire and Emerald Rapids) for 512-bit code.

LLVM 18's scheduling model (llvm-mca -mcpu=sapphirerapids) puts every 512-bit FMA on port 0 and gives AMX instructions a latency of 100, so it is of no
use here. This table comes from uops.info and Intel's optimisation manual and was confirmed on the target with tune/probe.cpp.

While 512-bit uops are in flight, port 1 executes no vector uops, so vector arithmetic has two ports: p0 and p5.
256-bit multiplies and fused multiply-adds run on p0 and p1, additions on p1 and p5, logic on p0, p1 and p5, and three 32-byte loads complete per cycle.
Loads: two 64-byte loads per cycle (p2, p3). Stores: one 64-byte store per cycle (two of up to 32 bytes). The front end renames 6 fused uops per cycle.
"""
import re

ISSUE = 6.0
# mnemonic pattern -> (ports of the arithmetic uop(s), latency). First match wins. Loads and stores are added from the operands.
_TABLE = [
    (r"v(fn?m(add|sub)\d+|add|sub|mul|min|max)(ps|pd)$", ["p05"], 4),
    (r"v(range|reduce|fixupimm|getexp|getmant)(ps|pd)$", ["p05"], 4),
    (r"vscalef(ps|pd)$", ["p05"], 4),
    (r"vrndscale(ps|pd)$", ["p05", "p05"], 8),
    (r"vcvt(dq2ps|ps2dq|ps2udq|udq2ps|tps2dq)$", ["p05"], 4),
    (r"vcvt(dq2pd|ps2pd)$", ["p05", "p5"], 7),
    (r"vcvt(pd2ps)$", ["p05", "p5"], 7),
    (r"vdpbf16ps$", ["p0", "p0"], 6),
    (r"vpdp(busd|busds|wssd|wssds)$", ["p05"], 5),
    (r"vpternlog[dq]$|vp(and|andn|or|xor)[dq]?$|v(and|or|xor)p[sd]$", ["p05"], 1),
    (r"vp(add|sub|abs|min|max)[bwdq]$|vp(minu|maxu|mins|maxs)[bwdq]$|vpblendm[bwdq]$|vblendmp[sd]$", ["p05"], 1),
    (r"vp(s[lr]l|sra|rol|ror|sllv|srlv|srav|rolv|rorv|shld|shrd)[wdq]?$", ["p0"], 1),
    (r"vpmull[dw]$", ["p0", "p0"], 10),
    (r"vp(ermb|ermi2b|ermt2b|multishiftqb)$", ["p5"], 3),
    (r"vperm(ps|d|q|pd|t2ps|t2d|t2q|t2pd|i2ps|i2d|i2pd|i2q)$", ["p5"], 3),
    (r"vpermil(ps|pd)$|vmov(ddup|sldup|shdup)$", ["p5"], 1),
    (r"vpmov[sz]x\w+$", ["p5"], 3),
    (r"vp?(shuf|unpck|unpckl|unpckh|align|broadcast|insert|extract|perm|punpck|pack|slldq|srldq).*", ["p5"], 1),
    (r"vgf2p8affineqb$", ["p0"], 3),
    (r"kmov.*", ["p0"], 3), (r"k(and|or|xor|not|xnor).*", ["p0"], 1),
    (r"vp?cmp.*", ["p5"], 3), (r"vptestn?m.*", ["p5"], 3),
    (r"tdp.*", ["tmul"], 52),
    (r"tileload.*", ["tload"], 45), (r"tilestored$", ["tstore"], 16), (r"tilezero$", [], 0),
    (r"prefetch.*", [], 0),
    (r"vmov.*|kmov.*", ["p05"], 1),
    (r"j\w+$|ret$", ["p06"], 1), (r"vzeroupper$", [], 0),
    (r"(shl|shr|sar|rol|ror|shlx|shrx|sarx|rorx)$", ["p06"], 1), (r"(imul|popcnt|tzcnt|lzcnt|pdep|pext)$", ["p1"], 3),
    (r"(add|sub|lea|mov|movzx|movsxd|xor|and|or|cmp|test|dec|inc|neg|not|bextr|bzhi|set\w+|cmov\w+)$", ["alu"], 1),
]
_LOAD_ONLY = {"vbroadcastss", "vbroadcastsd", "vpbroadcastd", "vpbroadcastq", "vbroadcastf32x4", "vbroadcastf64x4", "vbroadcasti32x4", "vmovddup", "vmovsldup", "vmovshdup"}
_COMPILED = [(re.compile(p), u, l) for p, u, l in _TABLE]

def lookup(op):
    for rx, uops, lat in _COMPILED:
        if rx.match(op):
            return uops, lat
    raise KeyError(f"no port data for {op}")

def bound(instrs):
    """Cycles per pass of a block that no scheduling can beat, and what limits it. instrs: gwasm.Ins objects."""
    p = {k: 0.0 for k in ("p0", "p5", "p05", "load", "store", "alu", "p06", "p1", "tmul", "tload", "tstore", "ymul", "yadd", "yany", "load32")}
    fused = 0.0
    for i in instrs:
        uops, _ = lookup(i.op)
        if i.zero_idiom or i.reg_move:
            fused += 1
            continue
        if i.op in _LOAD_ONLY and i.mem:               # the load port itself broadcasts 32 / 64 / 128-bit elements and duplicates elements
            uops = []
        if i.pure_load or i.store:                     # plain moves from / to memory need no arithmetic port
            uops = [u for u in uops if u not in ("p05", "p5", "alu")]
        if i.width == 32 and uops == ["p05"]:
            uops = ["ymul" if re.match(r"vfn?m|vmul", i.op) else "yadd" if re.match(r"v(add|sub)p", i.op) else "yany"]
        for u in uops:
            p[u] += 1
        if i.op.startswith("tileload"):
            p["load"] += 16
            fused += 8
        elif i.op == "tilestored":
            p["store"] += 16
            fused += 16
        elif i.mem:
            p["store" if i.store else "load" if i.width == 64 else "load32"] += 0.5 if i.store and i.size < 64 else 1
        fused += max(1, len(uops))
    limits = {
        "p0": p["p0"], "p5": p["p5"], "p0+p5": (p["p0"] + p["p5"] + p["p05"]) / 2, "p0+p1": p["ymul"] / 2, "vector ALU": (p["ymul"] + p["yadd"] + p["yany"] + p["p0"] + p["p5"]) / 3 if not p["p05"] else 0.0, "loads": max(p["load"] / 2, (p["load"] + p["load32"]) / 3), "stores": p["store"],
        "front end": fused / ISSUE, "TMUL": 16 * p["tmul"], "scalar": (p["alu"] + p["p06"] + p["p1"]) / 3,
    }
    what = max(limits, key=limits.get)
    return limits[what], what, limits
