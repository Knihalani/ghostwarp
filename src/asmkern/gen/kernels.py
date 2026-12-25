"""Kernel templates. Each entry of KERNELS: build(params) -> gwasm.Kernel, the parameter space for the search, and the family of tune/driver.cpp that measures it.

A template writes the instructions in a natural order. Which order is best is data (gen/tuned.json) and not part of the template.
"""
from gwasm import Kernel


# ------------------------------------------------------------------------------------------------ GEMM, 14 rows x 2 vectors
def gemm(ty, p, name):
    s, w, one, bc, nk = ("ps", 16, "dword", "vbroadcastss", 4) if ty == "f32" else ("pd", 8, "qword", "vbroadcastsd", 8)
    k = Kernel(name, ["kc", "a", "b", "c", "ldc", "next"], f"""{name}: C += A * B, {'fp32' if ty == 'f32' else 'fp64'}, 14 rows x 2 vectors, one fused multiply-add per product, k ascending.
Port bound: 28 multiply-adds on two ports = 14 cycles per k. c<row><vector> are the 28 accumulators, x<row> a broadcast element of A, y0 y1 a row of B.""")
    e = k.block("entry", "load C")
    e.i("lea r:c4, [r:c + 4*r:ldc]; row 4\nlea r:l3, [r:ldc + 2*r:ldc]; 3 rows\nlea r:c8, [r:c + 8*r:ldc]; row 8\nlea r:c12, [r:c4 + 8*r:ldc]; row 12")

    def row(i):
        return f"r:{('c', 'c4', 'c8', 'c12')[i >> 2]}" + ("", " + r:ldc", " + 2*r:ldc", " + r:l3")[i & 3]
    for i in range(14):
        for h in range(2):
            e.i(f"vmovu{s} z:c{i}_{h}, zmmword ptr [{row(i)}{' + 64' if h else ''}] @C")
    e.i("mov r:q, r:kc; q = kc / 4 passes of the main loop\nshr r:q, 2\nje .LTAIL")
    u = p["unroll"]

    def step(b, n, pf, sfx=""):
        off = n * 14 * nk
        for h in range(2):
            b.i(f"vmova{s} z:y{h}{sfx}, zmmword ptr [r:b + {128 * n + 64 * h}]; B row k+{n}")
        for i in range(14):
            b.i(f"{bc} z:x{i}{sfx}, {one} ptr [r:a + {off + i * nk}]; a{i}")
            for h in range(2):
                b.i(f"vfmadd231{s} z:c{i}_{h}, z:x{i}{sfx}, z:y{h}{sfx}; c{i}_{h} += a{i} * b{h}")
        if pf and p["pf_b"]:
            b.i(f"prefetcht0 [r:b + {p['pf_b'] + 128 * n}]\nprefetcht0 [r:b + {p['pf_b'] + 128 * n + 64}]")
    m = k.loop("main", "four steps of k", "q", tail=[f"add r:a, {56 * nk}", "add r:b, 512", "add r:next, 64"])
    for n in range(4):
        step(m, n, True, f"_{n}")
    m.i("prefetcht1 [r:next]; the next B panel or C block")
    t = k.block("tail", "kc mod 4 single steps")
    t.i("and r:kc, 3\nje .LDONE")
    o = k.loop("one", "one step of k", "kc", tail=[f"add r:a, {14 * nk}", "add r:b, 128"])
    step(o, 0, False)
    d = k.block("done", "store C")
    for i in range(14):
        for h in range(2):
            d.i(f"vmovu{s} zmmword ptr [{row(i)}{' + 64' if h else ''}] @C, z:c{i}_{h}")
    d.i("ret")
    _labels(k)
    return k


def _labels(k):
    """Branch targets are written .LTAIL (block name in capitals) and resolved here."""
    names = {b.name.upper(): b.name for b in k.blocks}
    for b in k.blocks:
        for x in b.ins + b.tail:
            x.ops = [f".L{k.name}_{names[o[2:]]}" if o.startswith(".L") and o[2:] in names else o for o in x.ops]


# ------------------------------------------------------------------------------------------------ stencil row, phases A and B
def star(kind, p, name):
    """kind: jacobi (W+E+N+S, the factor 1/4 lives in the lane scale) or heat5."""
    U = p["unroll"]
    ops = "W+E+N+S" if kind == "jacobi" else "fma(c0, fma(c1, C, W+E+N+S), C)"
    fp = 7 if kind == "jacobi" else 11
    k = Kernel(name, ["p", "n"], f"""{name}: one ring row of a radius-1 star stencil, {ops}; two launches per column, 32 cell updates (reference.h: star).
Port bound: {fp - 1} arithmetic + 1 permute on p0/p5 = {fp / 2} cycles per column.
v<i>: row w1 at column i, held in registers as it is the east, centre and west neighbour of three columns; u<i>: the same for row u1; a<i>: result of phase A.""")
    e = k.block("entry")
    order = ["w0", "w1", "w2", "u0", "u1", "u2", "wn", "in", "out", "idx", "coef"]
    for q in ("w0", "w1", "w2", "u0", "u1", "u2", "wn", "in", "out"):
        e.i(f"mov r:{q}, qword ptr [r:p + {8 * order.index(q)}] @P")
    e.i("mov r:t, qword ptr [r:p + 72] @P\nvmovdqu32 z:idx, zmmword ptr [r:t] @IDX; lane permutation: every lane moves two launches forward")
    if kind == "heat5":
        e.i("mov r:t2, qword ptr [r:p + 80] @P\nvbroadcastss z:q0, dword ptr [r:t2] @COEF\nvbroadcastss z:q1, dword ptr [r:t2 + 4] @COEF")
    e.i("vmovaps z:v_w, zmmword ptr [r:w1 - 64]; v(-1)\nvmovaps z:v_c, zmmword ptr [r:w1]; v(0)\nvmovaps z:u_w, zmmword ptr [r:u1 - 128]; u(-2)\nvmovaps z:u_c, zmmword ptr [r:u1 - 64]; u(-1)\nvmovaps z:pa, zmmword ptr [r:u2 - 64]; a(-1)")
    e.i(f"mov r:m, r:n\nshr r:m, {U.bit_length() - 1}\nje .LTAIL")

    def cols(b, U):
        vw, vc, uw, uc, pa = "v_w", "v_c", "u_w", "u_c", "pa"
        for i in range(U):
            ve = "v_c" if i == U - 1 else "v_w" if i == U - 2 else f"v{i + 1}"
            ue = "u_c" if i == U - 1 else "u_w" if i == U - 2 else f"u{i}"
            a = "pa" if i == U - 1 else f"a{i}"
            o = 64 * i
            if U == 1:                                   # single step: the registers rotate with moves
                ve, ue = "v1", "u1"
            b.i(f"vmovaps z:{ve}, zmmword ptr [r:w1 + {o + 64}]; east neighbour in w1")
            b.i(f"vaddps z:t{i}, z:{vw}, z:{ve}; A{i}: W + E")
            b.i(f"vaddps z:t{i}, z:t{i}, zmmword ptr [r:w0 + {o}]; + N\nvaddps z:t{i}, z:t{i}, zmmword ptr [r:w2 + {o}]; + S")
            if kind == "heat5":
                b.i(f"vfmadd231ps z:t{i}, z:q1, z:{vc}; - 4 C\nvfmadd213ps z:t{i}, z:q0, z:{vc}; * k + C")
            b.i(f"vmovaps zmmword ptr [r:u2 + {o}], z:t{i}; launch t+1")
            b.i(f"vmovaps z:{ue}, zmmword ptr [r:u1 + {o}]; east neighbour in u1")
            b.i(f"vaddps z:s{i}, z:{uw}, z:{ue}; B{i}: W + E")
            b.i(f"vaddps z:s{i}, z:s{i}, zmmword ptr [r:u0 + {o - 64}]; + N\nvaddps z:s{i}, z:s{i}, z:{pa}; + S = phase A of the column before")
            if kind == "heat5":
                b.i(f"vfmadd231ps z:s{i}, z:q1, z:{uc}; - 4 C\nvfmadd213ps z:s{i}, z:q0, z:{uc}; * k + C")
            b.i(f"vmovss dword ptr [r:out + {4 * i}], x:s{i}; the finished lane leaves")
            b.i(f"vpermt2ps z:s{i}, z:idx, dword ptr [r:in + {4 * i}]{{1to16}}; the others move on, a new cell enters\nvmovaps zmmword ptr [r:wn + {o}], z:s{i}; launch t+2")
            if U == 1:
                b.i("vmovaps z:v_w, z:v_c\nvmovaps z:v_c, z:v1\nvmovaps z:u_w, z:u_c\nvmovaps z:u_c, z:u1\nvmovaps z:pa, z:t0")
            # phase A of this column is the south neighbour of the next one
            vw, vc, uw, uc = vc, ve, uc, ue
            pa = f"t{i}" if i < U - 1 else pa
        if U > 1:                                        # the last phase A result is carried
            for x in b.ins:
                x.ops = [o.replace(f"z:t{U - 1}", "z:pa") for o in x.ops]
                x.reads = {("z:pa" if r == f"z:t{U - 1}" else r) for r in x.reads}
                x.writes = {("z:pa" if r == f"z:t{U - 1}" else r) for r in x.writes}
    ptr = ["w0", "w1", "w2", "u0", "u1", "u2", "wn"]
    m = k.loop("main", f"{U} columns", "m", tail=[f"add r:{q}, {64 * U}" for q in ptr] + [f"add r:in, {4 * U}", f"add r:out, {4 * U}"])
    cols(m, U)
    k.block("tail", f"n mod {U} columns").i(f"and r:n, {U - 1}\nje .LDONE")
    o = k.loop("one", "one column", "n", tail=[f"add r:{q}, 64" for q in ptr] + ["add r:in, 4", "add r:out, 4"])
    cols(o, 1)
    k.block("done").i("ret")
    _labels(k)
    return k


# ------------------------------------------------------------------------------------------------ Conway's life on bit planes
def life(p, name):
    U = p["unroll"]                                      # rows per pass, even
    k = Kernel(name, ["p", "n"], f"""{name}: B3/S23 on bit planes, two launches for rows of one word column, 1024 cell updates per row (reference.h: life_b3s23).
Row sums are 2-bit numbers: s0 = parity, s1 = majority of three neighbouring cells. Two output rows share d = b + c, the sum of the two rows between them.
Port bound per row: 2 x (2 funnel shifts + 2 row-sum + 6 rule operations) + 1 permute on p0/p5 = 10.5 cycles.""")
    e = k.block("entry")
    names = ["w0", "w1", "w2", "u0", "u1", "u2", "wn", "in", "pi", "out", "po", "idx"]
    for q in names[:-1]:
        e.i(f"mov r:{q}, qword ptr [r:p + {8 * names.index(q)}] @P")
    e.i("shl r:pi, 3; words to bytes\nshl r:po, 3\nmov r:t, qword ptr [r:p + 88] @P\nvmovdqu64 z:idx, zmmword ptr [r:t] @IDX")
    if U == 4:
        e.i("lea r:pi3, [r:pi + 2*r:pi]\nlea r:po3, [r:po + 2*r:po]")

    def sum3(b, l, c, r, out, lab):
        """row sum of cells x-1, x, x+1. l, r: memory; c: register; out: name prefix"""
        b.i(f"vmovdqa64 z:{out}l, {l}; {lab}: word to the left\nvmovdqa64 z:{out}r, {r}; word to the right" if not r.startswith("z:") else f"vmovdqa64 z:{out}l, {l}; {lab}: word to the left")
        rr = r if r.startswith("z:") else f"z:{out}r"
        b.i(f"vpshldq z:{out}a, z:{c}, z:{out}l, 1; cells x-1\nvpshrdq z:{out}b, z:{c}, {rr}, 1; cells x+1")
        b.i(f"vmovdqa64 z:{out}0, z:{out}a\nvpternlogq z:{out}0, z:{c}, z:{out}b, 0x96; {lab}: sum bit 0\nvpternlogq z:{out}a, z:{c}, z:{out}b, 0xe8; {lab}: sum bit 1")
        return f"{out}0", f"{out}a"
    zp = "zmmword ptr "

    def load(b, reg, mem, c=""):
        b.i(f"vmovdqa64 z:{reg}, {zp}[{mem}]; {c}")
    # rows -1 and 0 of W, rows -2 and -1 of U
    for tag, pre, r0 in (("w", "a", -1), ("w", "b", 0), ("u", "f", -2), ("u", "g", -1)):
        load(e, f"{pre}c", f"r:{tag}1 {'-' if r0 < 0 else '+'} {abs(r0) * 64}", f"row {r0} of {tag}1")
        s0, s1 = sum3(e, f"{zp}[r:{tag}0 {'-' if r0 < 0 else '+'} {abs(r0) * 64}]", f"{pre}c", f"{zp}[r:{tag}2 {'-' if r0 < 0 else '+'} {abs(r0) * 64}]", pre, f"{tag} row {r0}")
        e.i(f"vmovdqa64 z:{pre}_0, z:{s0}\nvmovdqa64 z:{pre}_1, z:{s1}")
    e.i("vmovdqa64 z:x1, z:bc; own cells of W row 0\nvmovdqa64 z:xu, z:gc; own cells of U row -1")
    e.i(f"shr r:n, {U.bit_length() - 1}")

    def pair(b, t, a, bb, c, ee, xb, xc, o1, o2):
        """two output rows from the row sums a, b, c, e (names of (bit0, bit1)) and the own cells xb, xc"""
        d0, kk, d1, d2 = (f"{t}{q}" for q in ("d0", "k", "d1", "d2"))
        b.i(f"vpxorq z:{d0}, z:{bb[0]}, z:{c[0]}; d = b + c, bit 0\nvpandq z:{kk}, z:{bb[0]}, z:{c[0]}; carry")
        b.i(f"vmovdqa64 z:{d1}, z:{kk}\nvpternlogq z:{d1}, z:{bb[1]}, z:{c[1]}, 0x96; bit 1\nvpternlogq z:{kk}, z:{bb[1]}, z:{c[1]}, 0xe8; bit 2")
        for o, r, x in ((o1, a, xb), (o2, ee, xc)):
            # g0 = T(d2, d1, a1, 86) g1 = T(x, d1, a1, 6f) g2 = T(x, d0, a0, 19) out = T(g2, g1, g0, 18)
            b.i(f"vmovdqa64 z:{o}g0, z:{kk}\nvpternlogq z:{o}g0, z:{d1}, z:{r[1]}, 0x86; {o}: rule")
            b.i(f"vmovdqa64 z:{o}g1, z:{x}\nvpternlogq z:{o}g1, z:{d1}, z:{r[1]}, 0x6f")
            b.i(f"vmovdqa64 z:{o}, z:{x}\nvpternlogq z:{o}, z:{d0}, z:{r[0]}, 0x19\nvpternlogq z:{o}, z:{o}g1, z:{o}g0, 0x18; {o}: new cells")
    m = k.loop("main", f"{U} rows", "n", tail=[f"add r:{q}, {64 * U}" for q in ("w0", "w1", "w2", "u0", "u1", "u2", "wn")] + _advance(U))
    A, B, F, G, x1, xu = ("a_0", "a_1"), ("b_0", "b_1"), ("f_0", "f_1"), ("g_0", "g_1"), "x1", "xu"
    for v in range(0, U, 2):
        last = v == U - 2
        t = f"v{v}"
        load(m, f"{t}x2", f"r:w1 + {64 * (v + 1)}", f"W row {v + 1}")
        c = sum3(m, f"{zp}[r:w0 + {64 * (v + 1)}]", f"{t}x2", f"{zp}[r:w2 + {64 * (v + 1)}]", f"{t}c", f"W row {v + 1}")
        load(m, f"{t}x3", f"r:w1 + {64 * (v + 2)}", f"W row {v + 2}")
        ee = sum3(m, f"{zp}[r:w0 + {64 * (v + 2)}]", f"{t}x3", f"{zp}[r:w2 + {64 * (v + 2)}]", f"{t}e", f"W row {v + 2}")
        pair(m, f"{t}A", A, B, c, ee, x1, f"{t}x2", f"{t}r", f"{t}s")
        m.i(f"vmovdqa64 {zp}[r:u2 + {64 * v}], z:{t}r; launch t+1\nvmovdqa64 {zp}[r:u2 + {64 * v + 64}], z:{t}s")
        load(m, f"{t}y0", f"r:u1 + {64 * v}", f"U row {v}")
        h = sum3(m, f"{zp}[r:u0 + {64 * v}]", f"{t}y0", f"z:{t}r", f"{t}h", f"U row {v}")
        load(m, f"{t}y1", f"r:u1 + {64 * v + 64}", f"U row {v + 1}")
        q = sum3(m, f"{zp}[r:u0 + {64 * v + 64}]", f"{t}y1", f"z:{t}s", f"{t}q", f"U row {v + 1}")
        pair(m, f"{t}B", F, G, h, q, xu, f"{t}y0", f"{t}m", f"{t}n")
        io = _io(v)
        m.i(f"vmovq qword ptr [r:out{io[0]}] @OUT{v}, x:{t}m; the finished lane leaves\nvmovq qword ptr [r:out{io[1]}] @OUT{v + 1}, x:{t}n")
        m.i(f"vpermt2q z:{t}m, z:idx, qword ptr [r:in{io[2]}]{{1to8}}; the others move on\nvpermt2q z:{t}n, z:idx, qword ptr [r:in{io[3]}]{{1to8}}")
        m.i(f"vmovdqa64 {zp}[r:wn + {64 * v}], z:{t}m; launch t+2\nvmovdqa64 {zp}[r:wn + {64 * v + 64}], z:{t}n")
        A, B, F, G, x1, xu = c, ee, h, q, f"{t}x3", f"{t}y1"
    if U == 2:                                           # the pass still needs the old values when it computes the new ones: rotate with (eliminated) moves
        for dst, src in (("a_0", A[0]), ("a_1", A[1]), ("b_0", B[0]), ("b_1", B[1]), ("f_0", F[0]), ("f_1", F[1]), ("g_0", G[0]), ("g_1", G[1]), ("x1", x1), ("xu", xu)):
            m.i(f"vmovdqa64 z:{dst}, z:{src}")
        k.block("done").i("ret")
        _labels(k)
        return k
    for dst, src in (("a_0", A[0]), ("a_1", A[1]), ("b_0", B[0]), ("b_1", B[1]), ("f_0", F[0]), ("f_1", F[1]), ("g_0", G[0]), ("g_1", G[1]), ("x1", x1), ("xu", xu)):
        _rename(m, src, dst)
    k.block("done").i("ret")
    _labels(k)
    return k


def _rename(b, src, dst):
    """Let the instruction chain that produces z:src write the loop-carried register z:dst directly (uses after it follow)."""
    seen = False
    a, c = f"z:{src}", f"z:{dst}"
    import re
    for x in b.ins:
        if a in x.writes or a in x.reads:
            seen = True
            x.ops = [re.sub(rf"\b([zyx]):{src}\b", rf"\1:{dst}", o) for o in x.ops]
            x.reads = {c if r == a else r for r in x.reads}
            x.writes = {c if r == a else r for r in x.writes}
    assert seen, src


def _io(v):
    return (" + 0" if v == 0 else " + 2*r:po", " + r:po" if v == 0 else " + r:po3", " + 0" if v == 0 else " + 2*r:pi", " + r:pi" if v == 0 else " + r:pi3")


def _advance(U):                                         # the pitches are in bytes here
    return [f"lea r:in, [r:in + {U}*r:pi]", f"lea r:out, [r:out + {U}*r:po]"]


# ------------------------------------------------------------------------------------------------ batched small square products, contiguous matrices
def smm_rows(ty, n, p, name):
    """n x n with one vector per row: accumulators and rows of B live in registers, elements of A are broadcast memory operands."""
    es = 4 if ty == "f32" else 8
    s, one = ("ps", "dword") if es == 4 else ("pd", "qword")
    bytes_ = n * es
    zmm = bytes_ > 32
    c, w, vb = ("z", "zmmword", 64) if zmm else ("y", "ymmword", 32)
    full = bytes_ == vb
    lanes = vb // es
    k = Kernel(name, ["a", "b", "c", "count"], f"""{name}: count products C = A * B of {n} x {n} {'fp32' if es == 4 else 'fp64'} matrices, contiguous and row-major; fused multiply-add, k ascending from +0 (reference.h: smm).
c<i>: row i of C, b<k>: row k of B. {n * n} multiply-adds on two ports ({'p0 p5' if zmm else 'p0 p1, as only 256-bit registers are used'}); each also loads an element of A.""")
    e = k.block("entry")
    e.i("test r:count, r:count\njle .LDONE")
    if not full:
        e.i(f"mov d:t, {(1 << n) - 1}\nkmovw k:m, d:t; the {n} columns")
    m = k.loop("main", "one product", "count", align=p.get("align", 6), tail=[f"add r:a, {n * n * es}", f"add r:b, {n * n * es}", f"add r:c, {n * n * es}"])
    for q in range(n):
        lastrow = q == n - 1 and not full
        m.i(f"vmovu{s} {c}:b{q}{'{k:m}{z}' if lastrow else ''}, {w} ptr [r:b + {q * bytes_}]; row {q} of B")
    for i in range(n):
        m.i(f"vpxor{'d' if zmm else ''} {c if zmm else 'x'}:c{i}, {c if zmm else 'x'}:c{i}, {c if zmm else 'x'}:c{i}")
    for q in range(n):
        for i in range(n):
            mem = f"{one} ptr [r:a + {(i * n + q) * es}]{{1to{lanes}}}"
            m.i(f"vfmadd231{s} {c}:c{i}, {c}:b{q}, {mem}; c{i} += a{i}{q} * b{q}")
    for i in range(n):
        m.i(f"vmovu{s} {w} ptr [r:c + {i * bytes_}]{'' if full else '{k:m}'}, {c}:c{i}")
    k.block("done").i("ret")
    _labels(k)
    return k


def smm4(p, name):
    U = p["unroll"]
    k = Kernel(name, ["a", "b", "c", "count"], f"""{name}: count products C = A * B of 4 x 4 fp32 matrices, contiguous and row-major; a whole matrix per register (reference.h: smm).
Step k: every 128-bit lane i of p<k> is a_ik four times, every lane of b<k> is row k of B, so one operation updates all 16 elements and k still ascends.
Port bound per product: 4 cycles (4 shuffles on p5, 4 multiply-adds on p0/p5, 8 loads).""")
    e = k.block("entry")
    e.i("vpxord z:zero, z:zero, z:zero")
    e.i(f"mov r:m, r:count\nshr r:m, {U.bit_length() - 1}\nje .LTAIL" if U > 1 else "mov r:m, r:count\ntest r:m, r:m\nje .LDONE")

    def one(b, u):
        o = 64 * u
        for q in range(4):
            b.i(f"vpermilps z:p{q}_{u}, zmmword ptr [r:a + {o}], {q * 0x55}; a_i{q} in lane i")
            b.i(f"vbroadcastf32x4 z:b{q}_{u}, xmmword ptr [r:b + {o + 16 * q}]; row {q} of B in every lane")
        b.i(f"vfmadd213ps z:p0_{u}, z:b0_{u}, z:zero; from +0, so that a sum of negative zeros is +0")
        for q in range(1, 4):
            b.i(f"vfmadd231ps z:p0_{u}, z:p{q}_{u}, z:b{q}_{u}; += a_i{q} * b_{q}")
        b.i(f"vmovups zmmword ptr [r:c + {o}], z:p0_{u}")
    m = k.loop("main", f"{U} products", "m", tail=[f"add r:a, {64 * U}", f"add r:b, {64 * U}", f"add r:c, {64 * U}"])
    for u in range(U):
        one(m, u)
    if U > 1:
        k.block("tail").i(f"and r:count, {U - 1}\njle .LDONE")
        o = k.loop("one", "one product", "count", tail=["add r:a, 64", "add r:b, 64", "add r:c, 64"])
        one(o, 0)
    k.block("done").i("ret")
    _labels(k)
    return k


def smm2(p, name):
    U = p["unroll"]                                      # vectors (4 products each) per pass
    k = Kernel(name, ["a", "b", "c", "count"], f"""{name}: count products C = A * B of 2 x 2 fp32 matrices, contiguous and row-major; four matrices per register (reference.h: smm).
Lane = one matrix: p0 = a00 a00 a10 a10, p1 = a01 a01 a11 a11, q0 = b00 b01 b00 b01, q1 = b10 b11 b10 b11.""")
    e = k.block("entry")
    e.i(f"vpxord z:zero, z:zero, z:zero\nmov r:m, r:count\nshr r:m, {2 + U.bit_length() - 1}\nje .LTAIL")

    def four(b, u, mask=""):
        o = 64 * u
        z = "{k:m}{z}" if mask else ""
        b.i(f"vmovsldup z:p0_{u}{z}, zmmword ptr [r:a + {o}]\nvmovshdup z:p1_{u}{z}, zmmword ptr [r:a + {o}]")
        if mask:                                         # masked double moves would need another mask: load first
            b.i(f"vmovups z:t_{u}{z}, zmmword ptr [r:b + {o}]\nvmovddup z:q0_{u}, z:t_{u}\nvpermilpd z:q1_{u}, z:t_{u}, 255")
        else:
            b.i(f"vmovddup z:q0_{u}, zmmword ptr [r:b + {o}]\nvpermilpd z:q1_{u}, zmmword ptr [r:b + {o}], 255")
        b.i(f"vfmadd213ps z:p0_{u}, z:q0_{u}, z:zero; from +0\nvfmadd231ps z:p0_{u}, z:p1_{u}, z:q1_{u}")
        b.i(f"vmovups zmmword ptr [r:c + {o}]{'{k:m}' if mask else ''}, z:p0_{u}")
    m = k.loop("main", f"{4 * U} products", "m", tail=[f"add r:a, {64 * U}", f"add r:b, {64 * U}", f"add r:c, {64 * U}"])
    for u in range(U):
        four(m, u)
    t = k.block("tail", "the last products, four at a time under a mask")
    t.i(f"and r:count, {4 * U - 1}\njle .LDONE\nshl r:count, 2; elements left")
    o = k.block("rest")
    o.i("mov r:i, -1\nbzhi r:i, r:i, r:count\nkmovw k:m, d:i; min(16, elements left) lanes")
    four(o, 0, mask="m")
    o.i("add r:a, 64\nadd r:b, 64\nadd r:c, 64\nsub r:count, 16\njg .LREST")
    k.outer("rest", "rest")
    k.block("done").i("ret")
    _labels(k)
    return k


def smm3(p, name):
    k = Kernel(name, ["a", "b", "c", "count"], f"""{name}: count products C = A * B of 3 x 3 fp32 matrices, contiguous and row-major; the nine elements in one register (reference.h: smm).
p<k> = a_ik three times for i = 0..2, q<k> = row k of B three times. Port bound: 6 shuffles on p5 = 6 cycles per product.""")
    e = k.block("entry")
    e.i("test r:count, r:count\njle .LDONE\nmov d:t, 511\nkmovw k:m, d:t; nine elements\nvpxord z:zero, z:zero, z:zero\nlea r:t2, [rip + gwa_smm3_index]")
    for q in range(3):
        e.i(f"vpmovzxbd z:ia{q}, xmmword ptr [r:t2 + {32 * q}] @T\nvpmovzxbd z:ib{q}, xmmword ptr [r:t2 + {32 * q + 16}] @T")
    m = k.loop("main", "one product", "count", tail=["add r:a, 36", "add r:b, 36", "add r:c, 36"])
    m.i("vmovups z:a{k:m}{z}, zmmword ptr [r:a]\nvmovups z:b{k:m}{z}, zmmword ptr [r:b]")
    for q in range(3):
        m.i(f"vpermps z:p{q}, z:ia{q}, z:a; a_i{q}\nvpermps z:q{q}, z:ib{q}, z:b; row {q} of B")
    m.i("vfmadd213ps z:p0, z:q0, z:zero; from +0\nvfmadd231ps z:p0, z:p1, z:q1\nvfmadd231ps z:p0, z:p2, z:q2")
    m.i("vmovups zmmword ptr [r:c]{k:m}, z:p0")
    k.block("done").i("ret")
    k.data = [".globl gwa_smm3_index", ".hidden gwa_smm3_index", ".p2align 6", "gwa_smm3_index:"]
    for q in range(3):
        for idx in ([q + 3 * (i // 3) for i in range(9)], [3 * q + i % 3 for i in range(9)]):
            k.data.append("  .byte " + ", ".join(str(x) for x in idx + [0] * 7))
    _labels(k)
    return k


# ------------------------------------------------------------------------------------------------ radix scatter
def scatter(mode, p, name):
    """mode: pack (keys, values -> pairs), kv (pairs -> pairs), unpack (pairs -> keys, values), keys."""
    U = p["unroll"]
    what = {"pack": "keys and values in, 8-byte pairs out", "kv": "8-byte pairs in and out", "unpack": "8-byte pairs in, keys and values out", "keys": "keys in and out"}[mode]
    st = {"pack": 2, "kv": 2, "unpack": 3, "keys": 2}[mode]
    args = {"pack": ["k", "v", "n", "mask", "o", "dk"], "kv": ["k", "n", "mask", "o", "dk"], "unpack": ["k", "n", "mask", "o", "dk", "dv"], "keys": ["k", "n", "mask", "o", "dk"]}[mode]
    k = Kernel(name, args, f"""{name}: one stable radix pass, {what} (reference.h: scatter_*).
digit = pext(key, mask): one uop for any contiguous digit. A pair moves with one store instead of two, and half as many cache lines are open for writing.
{st} stores per element; the first-level cache commits one cache line per cycle, so {st} cycles is the practical floor when digits are random.
Counters are read and written in element order, so equal digits stay in order. Every element has its own destination, hence the order of the data stores is free.""")
    e = k.block("entry")
    e.i(f"mov r:m, r:n\nshr r:m, {U.bit_length() - 1}\nje .LTAIL")

    pf = p.get("pf", 0)

    def el(b, u):
        wide = mode in ("kv", "unpack")
        if mode == "pack":
            b.i(f"mov d:a{u}, dword ptr [r:k + {4 * u}]; key\npext r:d{u}, r:a{u}, r:mask; digit")
            b.i(f"mov d:w{u}, dword ptr [r:v + {4 * u}]; value\nshl r:w{u}, 32\nor r:a{u}, r:w{u}; key | value << 32")
        elif wide:
            b.i(f"mov r:a{u}, qword ptr [r:k + {8 * u}]; key | value << 32\npext r:d{u}, r:a{u}, r:mask; digit")
        else:
            b.i(f"mov d:a{u}, dword ptr [r:k + {4 * u}]; key\npext r:d{u}, r:a{u}, r:mask; digit")
        b.i(f"mov d:p{u}, dword ptr [r:o + 4*r:d{u}] @O; its position")
        b.i(f"lea d:i{u}, [r:p{u} + 1]\nmov dword ptr [r:o + 4*r:d{u}] @O, d:i{u}")
        if mode in ("pack", "kv"):
            b.i(f"mov qword ptr [r:dk + 8*r:p{u}] @D{u}, r:a{u}")
            if pf:
                b.i(f"prefetchw [r:dk + 8*r:p{u} + {pf}]; own the bucket's next line before it is written")
        else:
            b.i(f"mov dword ptr [r:dk + 4*r:p{u}] @D{u}, d:a{u}")
            if pf:
                b.i(f"prefetchw [r:dk + 4*r:p{u} + {pf}]; own the bucket's next line before it is written")
                if mode == "unpack":
                    b.i(f"prefetchw [r:dv + 4*r:p{u} + {pf}]")
            if mode == "unpack":
                b.i(f"shr r:a{u}, 32\nmov dword ptr [r:dv + 4*r:p{u}] @V{u}, d:a{u}")
    adv = {"pack": lambda q: [f"add r:k, {4 * q}", f"add r:v, {4 * q}"], "kv": lambda q: [f"add r:k, {8 * q}"], "unpack": lambda q: [f"add r:k, {8 * q}"], "keys": lambda q: [f"add r:k, {4 * q}"]}[mode]
    m = k.loop("main", f"{U} elements", "m", align=p.get("align", 6), tail=adv(U))
    for u in range(U):
        el(m, u)
    k.block("tail").i(f"and r:n, {U - 1}\nje .LDONE")
    o = k.loop("one", "one element", "n", tail=adv(1))
    el(o, 0)
    k.block("done").i("ret")
    _labels(k)
    return k


# ------------------------------------------------------------------------------------------------ elementary functions over arrays
def _f32(x):
    import struct
    return struct.unpack("<I", struct.pack("<f", float.fromhex(x) if isinstance(x, str) else x))[0]


def vmap(fn, p, name):
    """y[i] = fn(x[i]). U vectors advance together, operation by operation; that alone keeps the chain of dependent multiply-adds from filling the scheduler."""
    U = p["unroll"]
    docs = {"exp": "exp: n = rint(x / ln 2), r = x - n ln 2 in two steps, degree-6 polynomial, scale by 2^n (mathlib expf)",
            "log": "log: x = m 2^e with m in [0.75, 1.5), degree-11 polynomial in r = m - 1, e ln 2 added last (mathlib logf)",
            "sin": "sin: q = rint(x / pi), r = x - q pi in three steps, odd polynomial, sign from the parity of q (mathlib sinf, |x| <= 2^17)"}
    k = Kernel(name, ["x", "y", "n"], f"""{name}: {docs[fn]}; any n, any alignment.
{'Returns nonzero if some |x| > 2^17: those elements need the slow reduction.' if fn == 'sin' else 'No special cases: overflow, underflow, infinities, NaN and signed zeros come out right by themselves.'}
Constants are broadcast by the load ports, which are idle otherwise.""")
    C = []                                               # constants in memory

    def c(v):
        u = _f32(v)
        if u not in C:
            C.append(u)
        return f"dword ptr [rip + {name}_c + {4 * C.index(u)}]{{1to16}}"
    e = k.block("entry")
    e.i("mov r:m, r:n")

    def const(reg, v):
        e.i(f"vbroadcastss z:{reg}, {c(v).replace('{1to16}', '')} @K")

    def horner(b, us, regs, coef, var, tag=""):
        for v in coef:
            for u in us:
                b.i(f"vfmadd213ps z:{regs}{u}, z:{var}{u}, {c(v)}")

    def body(b, us, load, store):
        i = b.i
        if fn == "exp":
            for u in us:
                load(b, u, "in")
            for u in us:
                i(f"vminps z:x{u}, z:hi, z:in{u}; NaN stays NaN")
            for u in us:
                i(f"vmaxps z:x{u}, z:lo, z:x{u}")
            for u in us:
                i(f"vmulps z:n{u}, z:x{u}, {c('0x1.715476p+0')}; x / ln 2")
            for u in us:
                i(f"vrndscaleps z:n{u}, z:n{u}, 8; n")
            for v in ("-0x1.62e43p-1", "0x1.05c61p-29"):
                for u in us:
                    i(f"vfmadd231ps z:x{u}, z:n{u}, {c(v)}; r = x - n ln 2")
            for u in us:
                i(f"vmovaps z:p{u}, z:c0")
            horner(b, us, "p", ["0x1.123de4p-7", "0x1.555864p-5", "0x1.55548cp-3", "0x1.fffffcp-2", 1.0, 1.0], "x")
            for u in us:
                i(f"vscalefps z:p{u}, z:p{u}, z:n{u}; * 2^n")
        elif fn == "log":
            for u in us:
                load(b, u, "in")
            for u in us:
                i(f"vgetmantps z:m{u}, z:in{u}, 11; m in [0.75, 1.5), NaN for x < 0")
                i(f"vgetexpps z:e{u}, z:in{u}")
            for u in us:
                i(f"vgetexpps z:t{u}, z:m{u}\nvsubps z:e{u}, z:e{u}, z:t{u}; e")
                i(f"vsubps z:r{u}, z:m{u}, z:one; r")
                i(f"vmovaps z:p{u}, z:c0")
            horner(b, us, "p", ["0x1.acf0ecp-4", "-0x1.0d97fep-3", "0x1.28805p-3", "-0x1.54efdep-3", "0x1.996ab2p-3", "-0x1.00004ep-2", "0x1.5555a8p-2", "-0x1p-1"], "r")
            for u in us:
                i(f"vmulps z:s{u}, z:r{u}, z:r{u}\nvfmadd213ps z:p{u}, z:s{u}, z:r{u}; r + r^2 p\nvfmadd231ps z:p{u}, z:e{u}, {c('0x1.62e43p-1')}; + e ln 2")
        else:
            for u in us:
                load(b, u, "x")
            for u in us:
                i(f"vrangeps z:big, z:big, z:x{u}, 11; largest |x|")
            for u in us:
                i(f"vmovaps z:t{u}, z:magic\nvfmadd231ps z:t{u}, z:x{u}, {c('0x1.45f306p-2')}; q in the low bits")
            for u in us:
                i(f"vsubps z:q{u}, z:t{u}, z:magic; q")
            for v in ("-0x1.921fb4p+1", "-0x1.4442dp-23", "-0x1.846988p-47"):
                for u in us:
                    i(f"vfmadd231ps z:x{u}, z:q{u}, {c(v)}; r = x - q pi")
            for u in us:
                i(f"vmulps z:s{u}, z:x{u}, z:x{u}\nvmovaps z:p{u}, z:c0")
            horner(b, us, "p", ["-0x1.9f70eap-13", "0x1.110ed6p-7", "-0x1.55554cp-3", 0.0], "s")
            for u in us:
                i(f"vfmadd213ps z:p{u}, z:x{u}, z:x{u}; r + r p\nvpslld z:t{u}, z:t{u}, 31\nvpxord z:p{u}, z:p{u}, z:t{u}; negate for odd q")
        for u in us:
            store(b, u)
    if fn == "exp":
        const("hi", 100.0), const("lo", -105.0), const("c0", "0x1.6ab6ccp-10")
    elif fn == "log":
        const("one", 1.0), const("c0", "-0x1.71e13ap-5")
    else:
        const("magic", "0x1.8p23"), const("c0", "0x1.5dc992p-19")
        e.i("vpxord z:big, z:big, z:big")
    e.i(f"shr r:m, {4 + U.bit_length() - 1}\nje .LTAIL")
    m = k.loop("main", f"{16 * U} elements", "m", tail=[f"add r:x, {64 * U}", f"add r:y, {64 * U}"])
    body(m, range(U), lambda b, u, r: b.i(f"vmovups z:{r}{u}, zmmword ptr [r:x + {64 * u}]"), lambda b, u: b.i(f"vmovups zmmword ptr [r:y + {64 * u}], z:p{u}"))
    k.block("tail", "the rest, up to 16 at a time").i(f"and r:n, {16 * U - 1}\nje .LDONE")
    o = k.block("rest")
    o.i("mov r:i, -1\nbzhi r:i, r:i, r:n\nkmovw k:m, d:i; min(16, n) lanes")
    body(o, [0], lambda b, u, r: b.i(f"vmovups z:{r}{u}{{k:m}}{{z}}, zmmword ptr [r:x]"), lambda b, u: b.i(f"vmovups zmmword ptr [r:y]{{k:m}}, z:p{u}"))
    o.i("add r:x, 64\nadd r:y, 64\nsub r:n, 16\njg .LREST")
    k.outer("rest", "rest")
    d = k.block("done")
    if fn == "sin":
        d.i(f"xor d:i, d:i\nvcmpps k:m, z:big, {c('0x1p17')}, 30; >\nkortestw k:m, k:m\nsetne b:i\nmov rax, r:i")
    else:
        d.i("xor eax, eax")
    d.i("ret")
    k.data = [".p2align 6", f"{name}_c:"] + [f"  .long 0x{v:08x}   // {_unhex(v)}" for v in C]
    _labels(k)
    return k


def _unhex(u):
    import struct
    return struct.unpack("<f", struct.pack("<I", u))[0].hex()


# ------------------------------------------------------------------------------------------------ registry
class Spec:
    def __init__(self, build, family, space, default, search_blocks):
        self.build, self.family, self.space, self.default, self.search_blocks = build, family, space, default, search_blocks


KERNELS = {
    "gwa_sgemm_14x32": Spec(lambda p, n: gemm("f32", p, n), "sgemm", {"unroll": [4], "pf_b": [0, 512, 768, 1024]}, {"unroll": 4, "pf_b": 768}, ["main"]),
    "gwa_dgemm_14x16": Spec(lambda p, n: gemm("f64", p, n), "dgemm", {"unroll": [4], "pf_b": [0, 512, 768, 1024]}, {"unroll": 4, "pf_b": 768}, ["main"]),
    "gwa_star_jacobi": Spec(lambda p, n: star("jacobi", p, n), "jacobi", {"unroll": [4, 8]}, {"unroll": 4}, ["main"]),
    "gwa_star_heat5": Spec(lambda p, n: star("heat5", p, n), "heat5", {"unroll": [4, 8]}, {"unroll": 4}, ["main"]),
    "gwa_life_b3s23": Spec(lambda p, n: life(p, n), "life", {"unroll": [2]}, {"unroll": 2}, ["main"]),
}
for _n in (6, 8, 12, 16):
    KERNELS[f"gwa_smm{_n}_f32"] = Spec(lambda p, name, n=_n: smm_rows("f32", n, p, name), f"smm{_n}", {"align": [4, 6]}, {"align": 6}, ["main"])
for _n in (3, 4, 6, 8):
    KERNELS[f"gwa_smm{_n}_f64"] = Spec(lambda p, name, n=_n: smm_rows("f64", n, p, name), f"smm{_n}d", {"align": [4, 6]}, {"align": 6}, ["main"])
KERNELS["gwa_smm4_f32"] = Spec(smm4, "smm4", {"unroll": [1, 2, 4]}, {"unroll": 4}, ["main"])
KERNELS["gwa_smm3_f32"] = Spec(smm3, "smm3", {}, {}, ["main"])
KERNELS["gwa_smm2_f32"] = Spec(smm2, "smm2", {"unroll": [1, 2, 4]}, {"unroll": 4}, ["main"])
for _m in ("pack", "kv", "unpack", "keys"):
    KERNELS[f"gwa_scatter_{_m}"] = Spec(lambda p, name, m=_m: scatter(m, p, name), f"scatter_{_m}", {"unroll": [2, 4], "pf": [0, 64, 128]}, {"unroll": 4, "pf": 0}, ["main"])
for _f in ("exp", "log", "sin"):
    KERNELS[f"gwa_{_f}_f32"] = Spec(lambda p, name, f=_f: vmap(f, p, name), _f, {"unroll": [2, 4, 8] if _f == "exp" else [2, 4]}, {"unroll": 4}, ["main"])
