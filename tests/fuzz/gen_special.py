"""Programs with one hard property each, from randomised templates: locks, waiting between blocks, printf, several host threads, pointers to the end of a
buffer, memory that the host writes, irreducible control flow, calls through pointers, dynamic shared memory, compaction.

Every template is a function from a random generator to the fields of a Program.
"""
import random
import struct

from toolchain import Program

TEMPLATES = []


def template(f):
    TEMPLATES.append(f)
    return f


def source(*lines):
    return "\n".join(['#include "cuda_shim.h"', *lines, ""])


def launch(name, arguments, grid, block):
    return [f"arg {a}" for a in arguments] + [f"launch {name} {' '.join(map(str, grid))} {' '.join(map(str, block))}"]


def f32_bits(v):
    return f"0x{struct.unpack('<I', struct.pack('<f', v))[0]:08x}"


# ---- waiting -----------------------------------------------------------------------------------------------------------------------------------------

@template
def spin_lock(r):
    """Read-modify-write of several words under a lock. Vectorised code that runs the lanes of a vector in lockstep deadlocks here or loses updates."""
    locks, blocks, threads = r.choice([1, 1, 2, 7]), r.choice([1, 2, 5]), r.choice([1, 8, 32, 40, 64])
    n = blocks * threads
    acquire = r.choice([
        ["while (ATOMIC_CAS(lock, 0u, 1u) != 0u) {", "}"],
        ["while (ATOMIC_EXCHANGE(lock, 1u) != 0u) {", "}"],
        ["for (;;) {", "  if (VOLATILE_LOAD(lock) == 0u && ATOMIC_CAS(lock, 0u, gid + 1u) == 0u) break;", "}"],
        ["u32 done = 0;", "while (!done) {", "  if (ATOMIC_CAS(lock, 0u, 1u) == 0u) {", "    done = 1;", "  }", "}"]])
    release = r.choice(["ATOMIC_EXCHANGE(lock, 0u);", "VOLATILE_STORE(lock, 0u);"])
    turns = r.choice([1, 1, 3])
    body = [f"for (u32 turn = 0; turn < {turns}u; turn++) {{", f"  u32 which = ({r.choice(['gid', 'in[gid]', 'turn + gid'])}) % {locks}u;", "  u32* lock = locks + which;",
            *("  " + x for x in acquire), "  FENCE();",
            "  u32* s = sums + which * 4u;", "  u32 v = VOLATILE_LOAD(s);", f"  VOLATILE_STORE(s, v + in[gid]);", "  VOLATILE_STORE(s + 1, VOLATILE_LOAD(s + 1) + 1u);",
            f"  if ({r.choice(['in[gid] & 1u', 'v & 4u', 'true'])}) VOLATILE_STORE(s + 2, VOLATILE_LOAD(s + 2) {r.choice(['+ 0u', '^ 0u'])});",
            "  VOLATILE_STORE(s + 3, VOLATILE_LOAD(s + 3) ^ in[gid]);", "  FENCE();", f"  {release}", "}"]
    spec = [f"buf in {n * 4} i32 {r.randrange(999)}", f"buf locks {locks * 4} zero 0", f"buf sums {locks * 16} zero 0"] + \
        launch("k", ["buf in", "buf locks", "buf sums"], (blocks, 1, 1), (threads, 1, 1))
    return dict(source=source("KERNEL k(const u32* in, u32* locks, u32* sums) {", "  u32 gid = CTX() * NTX() + TIDX();", *("  " + x for x in body), "}"), spec=spec,
                layout=[("in", n * 4, "u32"), ("locks", locks * 4, "u32"), ("sums", locks * 16, "u32")], ordered=True, host=False)


@template
def ticket_lock(r):
    blocks, threads = r.choice([1, 3]), r.choice([4, 32, 33])
    n = blocks * threads
    return dict(source=source("KERNEL k(const u32* in, u32* lock, u32* sum) {", "  u32 gid = CTX() * NTX() + TIDX();", "  u32 mine = ATOMIC_ADD(&lock[0], 1u);",
                              "  while (VOLATILE_LOAD(&lock[1]) != mine) {", "  }", "  FENCE();", "  VOLATILE_STORE(&sum[0], VOLATILE_LOAD(&sum[0]) + in[gid]);",
                              "  VOLATILE_STORE(&sum[1], VOLATILE_LOAD(&sum[1]) ^ in[gid] * 3u);", "  FENCE();", "  VOLATILE_STORE(&lock[1], mine + 1u);", "}"),
                spec=[f"buf in {n * 4} i32 {r.randrange(999)}", "buf lock 8 zero 0", "buf sum 8 zero 0"] + launch("k", ["buf in", "buf lock", "buf sum"], (blocks, 1, 1), (threads, 1, 1)),
                layout=[("in", n * 4, "u32"), ("lock", 8, "u32"), ("sum", 8, "u32")], ordered=True, host=False)


@template
def look_back_scan(r):
    """Every block waits for the prefix that its predecessor publishes: correct engines start blocks in ascending order and let waiting blocks yield."""
    blocks, threads = r.choice([2, 5, 16, 33]), r.choice([16, 32, 64])
    n = blocks * threads
    step = r.choice(["+", "^"])
    packed = r.random() < .5
    wait = ["u64 state;", "do {", "  state = VOLATILE_LOAD(&states[CTX() - 1u]);", "} while ((state >> 32) != 1u);", "before = (u32)state;"] if packed else \
        ["while (VOLATILE_LOAD((const u32*)&states[CTX() - 1u] + 1) != 1u) {", "}", "FENCE();", "before = VOLATILE_LOAD((const u32*)&states[CTX() - 1u]);"]
    publish = [f"VOLATILE_STORE(&states[CTX()], (1ull << 32) | (u64)(before {step} total));"] if packed else \
        [f"VOLATILE_STORE((u32*)&states[CTX()], before {step} total);", "FENCE();", "VOLATILE_STORE((u32*)&states[CTX()] + 1, 1u);"]
    body = ["SHARED u32 values[64];", "SHARED u32 prefix;", "u32 t = TIDX(), gid = CTX() * NTX() + t;", "values[t] = in[gid];", "BARRIER();",
            f"for (u32 d = 1; d < NTX(); d <<= 1) {{", f"  u32 v = t >= d ? values[t - d] {step} values[t] : values[t];", "  BARRIER();", "  values[t] = v;", "  BARRIER();", "}",
            "if (t == 0u) {", "  u32 total = values[NTX() - 1u], before = 0;", "  if (CTX() > 0u) {", *("    " + x for x in wait), "  }", *("  " + x for x in publish),
            "  prefix = before;", "}", "BARRIER();", f"out[gid] = prefix {step} values[t];"]
    return dict(source=source("KERNEL k(const u32* in, u32* out, u64* states) {", *("  " + x for x in body), "}"),
                spec=[f"buf in {n * 4} i32 {r.randrange(999)}", f"buf out {n * 4} zero 0", f"buf states {blocks * 8} zero 0"] +
                launch("k", ["buf in", "buf out", "buf states"], (blocks, 1, 1), (threads, 1, 1)),
                layout=[("in", n * 4, "u32"), ("out", n * 4, "u32"), ("states", blocks * 8, "u64")], ordered=True, host=False)


@template
def wait_within_block(r):
    """One thread of a block publishes, the others wait without a barrier."""
    threads = r.choice([2, 8, 32, 50])
    leader = r.choice([0, threads - 1, threads // 2])
    n = threads * 3
    return dict(source=source("KERNEL k(const u32* in, u32* out, u32* flags) {", "  u32 gid = CTX() * NTX() + TIDX();", "  u32* flag = flags + CTX();", f"  if (TIDX() == {leader}u) {{",
                              "    u32 s = 1;", "    for (u32 k = 0; k < NTX(); k++) s = s * 31u + in[CTX() * NTX() + k];", "    VOLATILE_STORE(flag, s | 1u);", "  } else {",
                              "    while (VOLATILE_LOAD(flag) == 0u) {", "    }", "  }", "  out[gid] = VOLATILE_LOAD(flag) + TIDX();", "}"),
                spec=[f"buf in {n * 4} i32 {r.randrange(999)}", f"buf out {n * 4} zero 0", "buf flags 12 zero 0"] + launch("k", ["buf in", "buf out", "buf flags"], (3, 1, 1), (threads, 1, 1)),
                layout=[("in", n * 4, "u32"), ("out", n * 4, "u32"), ("flags", 12, "u32")], ordered=True, host=False)


# ---- output -----------------------------------------------------------------------------------------------------------------------------------------

@template
def printing(r):
    """Lines "T<thread> <number> ..." must keep their order per thread; lines of different threads may interleave."""
    blocks, threads = r.choice([1, 2, 3]), r.choice([1, 5, 20, 32])
    n = blocks * threads
    formats = {"u32": ["%u", "%x", "%08X", "%5u"], "i32": ["%d", "%+d", "%-6d|"], "f64": ["%f", "%.3f", "%e", "%g", "%10.2f"], "i64": ["%lld", "%llx"], "char": ["%c"], "str": ["%s"], "none": ["%%"]}
    lines, structs = [], []
    for number in range(r.randint(1, 3)):
        members, values, text = ["u32 thread", "u32 line"], ["gid", f"{number}u + 10u * turn"], "T%u %u"
        # 8 bytes after an odd number of 4-byte arguments need padding
        types = r.choice([[r.choice(list(formats)) for _ in range(r.randint(0, 5))], [r.choice(["u32", "i32", "char"]), r.choice(["f64", "i64", "str"]), "i32"]])
        for i, t in enumerate(types):
            text += " " + r.choice(formats[t])
            if t == "none":
                continue
            members.append({"char": "i32", "str": "const char*"}.get(t, t) + f" m{i}")
            values.append({"u32": "in[gid] ^ turn", "i32": "(i32)in[gid]", "f64": "(f64)(i32)in[gid] * 0.125", "i64": "(i64)(i32)in[gid] * 1000003ll", "char": "(i32)('a' + gid % 26u)",
                           "str": r.choice(['"text"', '(gid & 1u) ? "odd" : "even"', '""'])}[t])
        structs.append(f"struct Line{number} {{ {'; '.join(members)}; }};")
        guard = r.choice(["", "if (gid & 1u) ", "if (in[gid] & 4u) "])
        lines.append(f"{guard}{{")
        lines += [f"  Line{number} line = {{{', '.join(values)}}};", f'  vprintf("{text}\\n", (const char*)&line);', "}"]
    turns = r.choice([1, 1, 3])
    return dict(source=source(*structs, "KERNEL k(const u32* in, u32* out) {", "  u32 gid = CTX() * NTX() + TIDX();", f"  for (u32 turn = 0; turn < {turns}u; turn++) {{",
                              *("    " + x for x in lines), "  }", "  out[gid] = in[gid] + 1u;", "}"),
                spec=[f"buf in {n * 4} i32 {r.randrange(999)}", f"buf out {n * 4} zero 0"] + launch("k", ["buf in", "buf out"], (blocks, 1, 1), (threads, 1, 1)),
                layout=[("in", n * 4, "u32"), ("out", n * 4, "u32")], prints=True, host=False)


# ---- pointers and memory -----------------------------------------------------------------------------------------------------------------------------

@template
def end_pointers(r):
    """Kernels in the style of the C++ library: a range is a pair of pointers, and the second one points behind the buffer, or to another range's start."""
    n, threads = r.choice([100, 256, 1000, 4096]), r.choice([1, 16, 64])
    place = r.choice(["device", "malloc", "managed", "host", "registered"])
    t = r.choice(["u32", "f32", "u16"])
    size = {"u32": 4, "f32": 4, "u16": 2}[t]
    loop = r.choice([["for (const {T}* p = begin + TIDX(); p < end; p += NTX()) {", "  s += (u32)*p;", "}"],
                     ["const {T}* p = begin + TIDX();", "while (p < end) {", "  s = s * 3u + (u32)*p;", "  p += NTX();", "}"],
                     ["for (const {T}* p = end; p-- > begin;) {", "  if ((u32)(p - begin) % NTX() == TIDX()) s ^= (u32)*p + (u32)(end - p);", "}"],
                     ["i64 count = end - begin;", "for (i64 k = TIDX(); k < count; k += NTX()) {", "  s += (u32)end[-1 - k];", "}"]])
    cut = r.choice([n, n, n // 2])
    kind = "f32" if t == "f32" else "i32"
    if t == "f32":
        loop = [x.replace("(u32)*p", "RAW_F2U(*p)").replace("(u32)end[", "RAW_F2U(end[").replace("k];", "k]);") if "end[" in x else x.replace("(u32)*p", "RAW_F2U(*p)") for x in loop]
    spec = [f"buf data {n * size} {kind} {r.randrange(999)} {place}", f"buf out {threads * 8} zero 0"]
    spec += launch("k", ["buf data", f"buf data {cut * size}", "buf out"], (1, 1, 1), (threads, 1, 1))
    spec += launch("k", [f"buf data {cut * size}", f"buf data {n * size}", f"buf out {threads * 4}"], (1, 1, 1), (threads, 1, 1))
    return dict(source=source(f"KERNEL k(const {t}* begin, const {t}* end, u32* out) {{", "  u32 s = 0;", *("  " + x.replace("{T}", t) for x in loop), "  out[TIDX()] = s;", "}"),
                spec=spec, layout=[("data", n * size, "skip"), ("out", threads * 8, "u32")])


@template
def host_writes(r):
    """The host changes its own view of a buffer between launches, without telling the runtime: managed, pinned and plain malloc memory."""
    n, threads = r.choice([64, 1024, 16384]), 64
    places = [r.choice(["managed", "managed", "host", "malloc", "registered", "device"]) for _ in range(2)]
    lines = [f"buf x {n * 4} i32s 1 {places[0]}", f"buf y {n * 4} zero 0 {places[1]}"]
    for turn in range(r.randint(2, 6)):
        lines += launch("k", ["buf x", "buf y", f"u32 {n}", f"u32 {r.choice([1, 3, 5])}"], (-(-n // threads), 1, 1), (threads, 1, 1))
        for _ in range(r.randint(0, 2)):
            count = r.choice([1, 4, 16])
            lines.append(f"hostwrite {r.choice('xy')} {4 * r.randrange(n - count + 1)} {r.randbytes(4 * count).hex()}")
        if r.random() < .2:
            lines += launch("k", ["buf y", "buf x", f"u32 {n}", "u32 7"], (-(-n // threads), 1, 1), (threads, 1, 1))
    body = r.choice([["y[i] = y[i] * 2u + x[i * k % n];"], ["y[i] += x[i] ^ k;"], ["if (x[i] & 1u) y[i] = x[i] + k;"], ["u32 s = 0;", "for (u32 j = 0; j < 8u; j++) s += x[(i + j) % n];", "y[i] = s + k;"]])
    return dict(source=source("KERNEL k(const u32* x, u32* y, u32 n, u32 k) {", "  u32 i = CTX() * NTX() + TIDX();", *("  " + b for b in body), "}"), spec=lines,
                layout=[("x", n * 4, "u32"), ("y", n * 4, "u32")])


@template
def changing_grids(r):
    """One kernel, another shape every time, with everything that a compiler might fold: grid, block and scalars."""
    lines, total = [], 0
    shapes = []
    for _ in range(r.randint(4, 12)):
        if shapes and r.random() < .3:
            shape = shapes[-1][0]
        else:
            shape = tuple(r.choice(c) for c in ([1, 2, 3, 4, 7], [1, 1, 2, 3], [1, 1, 2], [1, 8, 16, 31, 32, 64], [1, 1, 2, 4], [1, 1, 3]))
        shapes.append((shape, r.choice([1, 2, 3, 100])))
    for shape, k in shapes:
        count = 1
        for d in shape:
            count *= d
        lines += launch("k", [f"buf out {total * 4}", f"u32 {k}"], shape[:3], shape[3:])
        total += count
    body = r.choice([
        ["u32 h = NCX() * 1000003u ^ NCY() * 10007u ^ NCZ() * 101u ^ NTX() * 31u ^ NTY() * 7u ^ NTZ();", "out[gid] = h * k + gid;"],
        ["out[gid] = CTX() == NCX() - 1u && TIDX() == NTX() - 1u ? k : gid % NCX() + TIDX() % NTY();"],
        ["u32 s = k;", "for (u32 j = 0; j < NCX() + NTY(); j++) s = s * 5u + j;", "out[gid] = s ^ gid;"]])
    return dict(source=source("KERNEL k(u32* out, u32 k) {", "  u32 t = TIDX() + NTX() * (TIDY() + NTY() * TIDZ()), c = CTX() + NCX() * (CTY() + NCY() * CTZ());",
                              "  u32 gid = c * NTX() * NTY() * NTZ() + t;", *("  " + b for b in body), "}"),
                spec=[f"buf out {total * 4} zero 0"] + lines, layout=[("out", total * 4, "u32")])


@template
def recycled_memory(r):
    """Buffers freed right after the launch that uses them, and allocated again: a deferred launch must still find its data."""
    n = r.choice([256, 4096, 65536])
    lines, layout = [f"buf sum {n * 4} zero 0"], [("sum", n * 4, "u32")]
    turns = r.randint(2, 6)
    for i in range(turns):
        lines.append(f"buf t{i} {n * 4} i32 {i}")
        lines += launch("k", [f"buf t{i}", "buf sum", f"u32 {i + 1}"], (n // 64, 1, 1), (64, 1, 1))
        if i < turns - 1 or r.random() < .5:
            lines.append(f"free t{i}")
        else:
            layout.append((f"t{i}", n * 4, "u32"))
    return dict(source=source("KERNEL k(u32* t, u32* sum, u32 k) {", "  u32 i = CTX() * NTX() + TIDX();", "  sum[i] = sum[i] * 3u + t[i] * k;", "  t[i] = i;", "}"), spec=lines, layout=layout)


@template
def pointers_in_memory(r):
    """Buffers of pointers, linked lists and pointers in module variables: the set of buffers of a launch is not the set of its arguments."""
    n = r.choice([64, 256])
    order = list(range(1, n))
    r.shuffle(order)
    following = [0] * n
    at = 0
    for x in order:
        following[at] = x
        at = x
    links = b"".join(x.to_bytes(4, "little") for x in following).hex()
    return dict(source=source("GLOBAL u32* hidden;", "KERNEL walk(const u32* next, const u32* in, u32* out) {", "  u32 at = TIDX(), s = 0;", f"  for (u32 k = 0; k < {r.choice([5, 33])}u + (at & 3u); k++) {{",
                              "    s = s * 3u + in[at];", "    at = next[at];", "  }", "  out[TIDX()] = s;", "}", "KERNEL add(u32* out, u32 k) {", "  u32 i = TIDX();", "  hidden[i] = hidden[i] * k + i;", "  out[i] += k;", "}"),
                spec=[f"bufhex next {links}", f"buf in {n * 4} i32 {r.randrange(999)}", f"buf out {n * 4} zero 0", f"buf secret {n * 4} iota 0"] +
                launch("walk", ["buf next", "buf in", "buf out"], (1, 1, 1), (n, 1, 1)) + ["globalbuf hidden 0 secret"] + launch("add", ["buf out", "u32 3"], (1, 1, 1), (n, 1, 1)) +
                launch("walk", ["buf next", "buf secret", "buf out"], (1, 1, 1), (n, 1, 1)) + launch("add", ["buf out", "u32 5"], (1, 1, 1), (n, 1, 1)),
                layout=[("next", n * 4, "u32"), ("in", n * 4, "u32"), ("out", n * 4, "u32"), ("secret", n * 4, "u32")], host=False)


@template
def dynamic_shared_memory(r):
    threads = r.choice([16, 32, 64, 100])
    n = threads * 4
    extra = r.choice([0, 16, 1024])
    return dict(source=source('extern "C" SHARED u32 dynamic[];', "KERNEL k(const u32* in, u32* out) {", "  SHARED u32 fixed[4];", "  u32 t = TIDX(), gid = CTX() * NTX() + t;", "  dynamic[t] = in[gid];",
                              "  if (t < 4u) fixed[t] = in[gid] * 7u;", "  BARRIER();", "  u32 v = dynamic[(t + 1u) % NTX()] ^ fixed[t & 3u];", "  BARRIER();", "  dynamic[NTX() - 1u - t] = v;", "  BARRIER();",
                              "  out[gid] = dynamic[t];", "}"),
                spec=[f"buf in {n * 4} i32 {r.randrange(999)}", f"buf out {n * 4} zero 0", f"shared {threads * 4 + extra}"] + launch("k", ["buf in", "buf out"], (4, 1, 1), (threads, 1, 1)),
                layout=[("in", n * 4, "u32"), ("out", n * 4, "u32")], host=False)


# ---- control flow -----------------------------------------------------------------------------------------------------------------------------------

@template
def irreducible(r):
    """A random graph of basic blocks: loops with several entries, exits into other loops, shared tails. Fuel in a counter makes every walk end."""
    blocks = r.randint(4, 9)
    n = 128
    lines = ["u32 gid = CTX() * NTX() + TIDX();", "u32 a = in[gid], b = gid, s = 1u, fuel = 0u;", f"if (a & 1u) goto L{r.randrange(blocks)};"]
    for i in range(blocks):
        lines.append(f"L{i}:")
        lines.append(r.choice(["a = a * 5u + b;", "b ^= a >> 3;", "s += a & b;", "a += in[(gid + s) % 512u];", "s = s * 31u + b;", "b = b * 3u + 1u;", "a = SHUFFLE;"]).replace("SHUFFLE", "(a << 7) | (a >> 25)"))
        lines.append(f"if (++fuel > {r.randint(8, 40)}u) goto END;")
        for _ in range(r.randint(0, 2)):
            lines.append(f"if ({r.choice(['a', 'b', 's'])} {r.choice(['& 1u', '& 6u', '> 0x70000000u', '% 3u'])}) goto L{r.randrange(blocks)};")
        if r.random() < .3:
            lines.append(f"goto L{r.randrange(blocks)};")
    lines += ["END:", "out[gid] = a ^ b * 7u ^ s;", "out[gid + 512u] = fuel;"]
    return dict(source=source("KERNEL k(const u32* in, u32* out) {", *("  " + x for x in lines), "}"),
                spec=[f"buf in 2048 i32 {r.randrange(999)}", "buf out 4096 zero 0"] + launch("k", ["buf in", "buf out"], (4, 1, 1), (n, 1, 1)), layout=[("in", 2048, "u32"), ("out", 4096, "u32")])


@template
def calls(r):
    """Recursion, and calls through pointers that differ between threads."""
    n, operations = 96, r.sample(["x + y", "x * y + 1u", "x ^ (y << 3)", "x > y ? x - y : y - x", "MULHI(x, y) + y"], 3)
    functions = [f"FUNCTION u32 f{i}(u32 x, u32 y) {{ return {e}; }}" for i, e in enumerate(operations)]
    return dict(source=source(*functions, "typedef u32 (*Function)(u32, u32);",
                              f"FUNCTION u32 walk(u32 x, u32 depth) {{ return depth == 0u ? x : walk(x * 5u + depth, depth - 1u) + ((x & 1u) ? walk(x >> 1, depth / 2u) : 0u); }}",
                              "KERNEL k(const u32* in, u32* out) {", "  u32 gid = CTX() * NTX() + TIDX();", "  Function table[3];", "  table[0] = f0;", "  table[1] = f1;", "  table[2] = f2;",
                              f"  Function f = table[{r.choice(['in[gid] % 3u', 'CTX() % 3u', 'gid / 5u % 3u'])}];", "  u32 v = f(in[gid], gid);", f"  out[gid] = v + walk(in[gid], gid % {r.randint(2, 7)}u);", "}"),
                spec=[f"buf in {n * 4} i32 {r.randrange(999)}", f"buf out {n * 4} zero 0"] + launch("k", ["buf in", "buf out"], (3, 1, 1), (32, 1, 1)), layout=[("in", n * 4, "u32"), ("out", n * 4, "u32")])


# ---- results that depend on the order ---------------------------------------------------------------------------------------------------------------

@template
def compaction(r):
    """Appending through an atomic counter: the elements may come in any order, but none may be lost or doubled."""
    n = r.choice([256, 4096, 20000])
    condition = r.choice(["v & 1u", "v % 7u == 0u", "(i32)v > 0", "true"])
    second = r.random() < .4
    spec = [f"buf in {n * 4} i32 {r.randrange(999)}", f"buf out {n * 4} zero 0", "buf count 4 zero 0"] + launch("k", ["buf in", "buf out", "buf count", f"u32 {n}"], (-(-n // 64), 1, 1), (64, 1, 1))
    lines = ["KERNEL k(const u32* in, u32* out, u32* count, u32 n) {", "  u32 i = CTX() * NTX() + TIDX();", "  if (i >= n) return;", "  u32 v = in[i];", f"  if ({condition}) out[ATOMIC_ADD(count, 1u)] = v;", "}"]
    if second:   # a launch whose size the device computed; it reads what the first one wrote
        lines += ["KERNEL total(const u32* out, const u32* count, u32* sum) {", "  if (TIDX() < count[0]) ATOMIC_ADD(sum, out[TIDX()] * 3u);", "}"]
        spec += ["buf sum 4 zero 0"] + launch("total", ["buf out", "buf count", "buf sum"], (1, 1, 1), (r.choice([32, 256]), 1, 1))
    layout = [("in", n * 4, "u32"), ("out", n * 4, "set32"), ("count", 4, "u32")] + ([("sum", 4, "skip")] if second else [])
    return dict(source=source(*lines), spec=spec, layout=layout)


# ---- several host threads ----------------------------------------------------------------------------------------------------------------------------

@template
def shuffles(r):
    """Data exchange between the lanes of a warp, with every kind of clamp and segment."""
    blocks, warps = r.choice([1, 3]), r.choice([1, 2, 4])
    n, steps = blocks * warps * 32, r.randint(1, 5)
    lines = []
    for k in range(steps):
        shuffle, usual_clamp = r.choice([("SHUFFLE_XOR", 31), ("BROADCAST", 31), ("SHUFFLE_UP", 0), ("SHUFFLE_DOWN", 31)])
        c = r.choice([usual_clamp, r.randrange(32), r.randrange(32) | r.choice([16, 24, 28, 30, 1, 21]) << 8])
        distance = r.choice([f"{r.randrange(32)}u", f"{1 << r.randrange(5)}u", "(CTX() + 3u)"])
        lines += [f"v = v {r.choice(['+', '^', '* 3u +'])} {shuffle}(v, {distance}, {c}u);", f"out[gid + {k}u * {n}u] = v;"]
    return dict(source=source("KERNEL k(const u32* in, u32* out) {", "  u32 gid = CTX() * NTX() + TIDX(), v = in[gid];", *("  " + x for x in lines), "}"),
                spec=[f"buf in {n * 4} i32 {r.randrange(999)}", f"buf out {n * 4 * steps} zero 0"] + launch("k", ["buf in", "buf out"], (blocks, 1, 1), (warps * 32, 1, 1)),
                layout=[("in", n * 4, "u32"), ("out", n * 4 * steps, "u32")])


@template
def votes_after_exit(r):
    """Lanes return at different times and the others go on voting: a ballot counts only lanes that are still running."""
    blocks, threads = r.choice([1, 2, 5]), r.choice([32, 32, 64, 40, 7])
    n = blocks * threads
    leave = r.choice(["(a & 3u) == 0u", "TIDX() % 32u > 20u", "TIDX() < 9u", "a > 1000000u"])
    vote = r.choice(["(a >> (k & 15u)) & 1u", "true", "k < turns", "TIDX() & 1u"])
    return dict(source=source("KERNEL k(const u32* in, u32* out) {", "  u32 gid = CTX() * NTX() + TIDX(), a = in[gid], history = 1u;", f"  if ({leave}) return;",
                              f"  u32 turns = {r.choice(['a % 5u', 'TIDX() % 7u', '3u'])};", "  for (u32 k = 0;; k++) {", f"    history = history * 31u + BALLOT({vote});",
                              "    if (k == turns) {", "      out[gid] = history;", "      return;", "    }", "  }", "}"),
                spec=[f"buf in {n * 4} i32 {r.randrange(999)}", f"buf out {n * 4} zero 0"] + launch("k", ["buf in", "buf out"], (blocks, 1, 1), (threads, 1, 1)),
                layout=[("in", n * 4, "u32"), ("out", n * 4, "u32")])


@template
def host_threads(r):
    """Several threads submit launches on buffers of their own; all of them read one common buffer and use the same kernels."""
    n, workers = r.choice([256, 4096]), r.randint(2, 4)
    lines = [f"buf common {n * 4} i32 {r.randrange(999)}"] + [f"buf w{i} {n * 4} iota {i}" for i in range(workers)] + [f"buf x{i} {n * 4} zero 0" for i in range(workers)]
    for i in range(workers):
        lines.append(f"thread {i}")
        for turn in range(r.randint(2, 12)):
            q = r.random()
            if q < .8:
                a, b = (f"w{i}", f"x{i}") if turn % 2 else (f"x{i}", f"w{i}")
                lines += launch(r.choice(["mix", "blur"]), ["buf common", f"buf {a}", f"buf {b}", f"u32 {n}", f"u32 {i * 10 + turn}"], (n // 64, 1, 1), (64, 1, 1))
            elif q < .9:
                lines.append(f"copy w{i} 0 x{i} 0 {n * 2}")
            else:
                lines.append("sync")
    lines.append("join")
    return dict(source=source("KERNEL mix(const u32* c, const u32* a, u32* b, u32 n, u32 k) {", "  u32 i = CTX() * NTX() + TIDX();", "  b[i] = b[i] * 3u + (a[(i + k) % n] ^ c[i]);", "}",
                              "KERNEL blur(const u32* c, const u32* a, u32* b, u32 n, u32 k) {", "  SHARED u32 s[64];", "  u32 t = TIDX(), i = CTX() * NTX() + t;", "  s[t] = a[i] + k;", "  BARRIER();",
                              "  b[i] = s[t ? t - 1u : 0u] + s[t] * 2u + s[t < 63u ? t + 1u : t] + c[(i * 5u) % n];", "}"),
                spec=lines, layout=[("common", n * 4, "u32")] + [(f"{x}{i}", n * 4, "u32") for x in "wx" for i in range(workers)])


def generate(seed):
    """Seeds walk through the templates in turn, so a short run meets all of them."""
    make = TEMPLATES[seed % len(TEMPLATES)]
    fields = make(random.Random(seed * 6271 + 5))
    fields["spec"] = "\n".join(fields["spec"]) + "\n"
    return Program(f"{make.__name__}{seed}", features={make.__name__}, **fields)
