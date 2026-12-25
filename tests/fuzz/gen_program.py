"""Random single kernels in CUDA C++, launched one to three times with different grids, scalars, struct parameters and __constant__ tables.

The programs have no undefined behaviour and no data races by construction, so every correct executor produces the same bytes under every schedule. How:
threads write only to their own elements, or with commutative integer atomics; indices are reduced modulo the size; shared memory is written by its owner,
then a barrier, then read. Statements are one per line and blocks are braces at the end of a line: reduce.py relies on it.
"""
import random

from toolchain import Program

INTEGERS = ["i8", "u8", "i16", "u16", "i32", "u32", "i64", "u64"]
FLOATS = ["f32", "f64"]
BITS = {"i8": 8, "u8": 8, "i16": 16, "u16": 16, "i32": 32, "u32": 32, "i64": 64, "u64": 64, "f32": 32, "f64": 64}
SPEC_TYPE = {t: t.replace("i", "s") for t in BITS}
TABLE_SIZE = 16


def mask(t):
    return (1 << BITS[t]) - 1


class Expressions:
    """Typed random expressions over a set of variables."""

    def __init__(self, rng):
        self.rng = rng
        self.variables = []        # (name, type)
        self.read_only = set()
        self.helpers = []          # (name, result type, argument types)
        self.loads = []            # (type, function(index expression generator) -> expression)
        self.features = set()

    def literal(self, t):
        r = self.rng
        if t == "bool":
            return r.choice(["true", "false", "(gid & 1u)", "(tid < 5u)"])
        if t in FLOATS:
            v = r.choice([0.0, -0.0, 1.0, -1.0, 0.5, 3.0, 1e-3, 1e10, 16777216.0, 1e-40, r.uniform(-100, 100), r.uniform(-1, 1)])
            return f"(({t}){v!r})"
        w = BITS[t]
        v = r.choice([0, 1, 2, -1, 7, 31, 255, 1 << (w - 1), (1 << (w - 1)) - 1, r.getrandbits(w), r.randrange(-20, 20)]) & mask(t)
        return f"(({t}){v}ull)"

    def variable(self, t):
        names = [n for n, vt in self.variables if vt == t]
        return self.rng.choice(names) if names else None

    def leaf(self, t):
        r = self.rng
        v = self.variable(t)
        if v and r.random() < .75:
            return v
        if t not in FLOATS and r.random() < .3:
            return f"(({t}){r.choice(['gid', 'tid', 'cid'])})"
        return self.literal(t)

    def index(self, size, depth):
        """An expression below `size`, which is itself an expression or a number."""
        r = self.rng
        k = r.random()
        if k < .5:
            return f"((gid * {r.choice([1, 1, 1, 2, 3, 4, 5, 7])}u + {r.choice([0, 0, r.randrange(64)])}u) % {size})"
        return f"({self.make('u32', depth - 1)} % {size})"

    def make(self, t, depth=3):
        r = self.rng
        if depth <= 0 or r.random() < .12:
            return self.leaf(t)
        k = r.random()
        if k < .10 and self.variable(t):
            return self.variable(t)
        if k < .22:
            return self.cast(t, depth)
        if k < .30:
            return f"({self.make('bool', depth - 1)} ? {self.make(t, depth - 1)} : {self.make(t, depth - 1)})"
        if k < .42 and t != "bool":
            loads = [f for lt, f in self.loads if lt == t]
            if loads:
                self.features.add("load")
                return r.choice(loads)(depth)
        if k < .47:
            helpers = [h for h in self.helpers if h[1] == t]
            if helpers:
                self.features.add("call")
                name, _, arguments = r.choice(helpers)
                return f"{name}({', '.join(self.make(a, depth - 1) for a in arguments)})"
        if t in ("u32", "i32", "u64", "i64", "f32") and r.random() < .09:
            return self.raw_instruction(t, depth)
        if t == "bool":
            return self.condition(depth)
        if t in FLOATS:
            return self.float_operation(t, depth)
        return self.integer_operation(t, depth)

    def cast(self, t, depth):
        u = self.rng.choice(INTEGERS + FLOATS)
        e = self.make(u, depth - 1)
        if t in INTEGERS and u in FLOATS:
            return f"(({t}){'F2L' if BITS[t] == 64 else 'F2I'}({e}))"
        return f"(({t}){e})"

    def condition(self, depth):
        r = self.rng
        q = r.random()
        if q < .2 and depth > 1:
            return f"({self.make('bool', depth - 1)} {r.choice(['&&', '||', '!=', '=='])} {self.make('bool', depth - 1)})"
        if q < .3:
            return f"(!{self.make('bool', depth - 1)})"
        u = r.choice(INTEGERS + FLOATS)
        return f"({self.make(u, depth - 1)} {r.choice(['<', '<=', '>', '>=', '==', '!='])} {self.make(u, depth - 1)})"

    def raw_instruction(self, t, depth):
        """PTX instructions on operands that C++ would not allow: large shift amounts, NaN to integer, bit fields that leave the word."""
        self.features.add("raw")
        r = self.rng
        e = lambda u: self.make(u, depth - 1)
        small = lambda: f"({e('u32')} & 63u)"
        if t == "f32":
            return r.choice([lambda: f"RAW_L2F({e('i64')})", lambda: f"RAW_ADD_SAT({e('f32')}, {e('f32')})"])()
        if t == "i64":
            return r.choice([lambda: f"RAW_SHR_S64({e('i64')}, {e('u32')} & 127u)", lambda: f"RAW_F2L({e('f32')})"])()
        if t == "u64":
            return f"RAW_SHL64({e('u64')}, {e('u32')} & 127u)"
        return f"(({t})" + r.choice([
            lambda: f"RAW_SHL({e('u32')}, {small()})", lambda: f"RAW_SHR_U({e('u32')}, {small()})", lambda: f"RAW_SHR_S({e('i32')}, {small()})",
            lambda: f"RAW_F2I({e('f32')})", lambda: f"RAW_F2U({e('f32')})", lambda: f"RAW_LTU({e('f32')}, {e('f32')})",
            lambda: f"RAW_BFE({e('i32')}, {small()}, {small()})", lambda: f"RAW_SHF({e('u32')}, {e('u32')}, {small()})"])() + ")"

    def float_operation(self, t, depth):
        r = self.rng
        suffix = "F" if t == "f32" else "D"
        a, b = self.make(t, depth - 1), self.make(t, depth - 1)
        q = r.random()
        if q < .55:
            return f"({a} {r.choice('+-*')} {b})"
        if q < .68:
            return f"({a} / {b})"
        if q < .78:
            return f"SQRT{suffix}({a})"
        if q < .90:
            return f"FMA{suffix}({a}, {b}, {self.make(t, depth - 1)})"
        if t == "f32":
            return f"{r.choice(['FMINF', 'FMAXF'])}({a}, {b})"
        return f"(-{a})"

    def integer_operation(self, t, depth):
        r = self.rng
        a, b = self.make(t, depth - 1), self.make(t, depth - 1)
        u = "u" + t[1:] if BITS[t] >= 32 else "u32"        # wrap-around arithmetic without signed overflow
        amount = lambda: f"({self.make('u32', depth - 1)} & {BITS[t] - 1}u)"
        q = r.random()
        if q < .50:
            return f"(({t})(({u}){a} {r.choice(['+', '-', '*', '&', '|', '^'])} ({u}){b}))"
        if q < .62:
            return f"(({t})(({u}){a} << {amount()}))"
        if q < .74:
            return f"(({t})({a} >> {amount()}))"
        if q < .86:
            divisor = b if r.random() < .5 else self.literal(t)
            return f"{r.choice(['DIV', 'REM'])}{'S' if t[0] == 'i' else 'U'}<{t}>({a}, {divisor})"
        if q < .90:
            return f"(({t})~{a})"
        if q < .94:
            return f"(({t})(({u})0 - ({u}){a}))"
        if t == "u32":
            return r.choice([f"POPC({a})", f"CLZ({a})", f"BREV({a})", f"MULHI({a}, {b})"])
        if t == "i32":
            return f"IMULHI({a}, {b})"
        return f"({a} < {b} ? {a} : {b})"


class Statements:
    """Random statement lists: lines of source text, indented by the caller."""

    def __init__(self, expressions, private_array=True):
        self.e = expressions
        self.rng = expressions.rng
        self.features = expressions.features
        self.private_array = private_array
        self.names = 0

    def name(self, prefix="v"):
        self.names += 1
        return f"{prefix}{self.names}"

    def block(self, count, depth, in_loop=False):
        saved = list(self.e.variables)
        lines = [line for _ in range(count) for line in self.statement(depth, in_loop)]
        self.e.variables = saved
        return ["  " + line for line in lines]

    def statement(self, depth, in_loop=False):
        r, e = self.rng, self.e
        k = r.random()
        if k < .30:
            t, v = r.choice(INTEGERS + FLOATS), self.name()
            line = f"{t} {v} = {e.make(t)};"
            e.variables.append((v, t))
            return [line]
        if k < .60:
            writable = [x for x in e.variables if x[0] not in e.read_only]
            if not writable:
                return self.statement(depth, in_loop)
            v, t = r.choice(writable)
            return [f"{v} = {e.make(t)};"]
        if k < .66:
            self.features.add("atomic")
            slot = r.randrange(4)    # one operation per slot group: different operations on one word would not commute
            operation = ["ATOMIC_ADD", "ATOMIC_XOR", "ATOMIC_MAX", "ATOMIC_MIN"][slot]
            return [f"{operation}(&hist[{slot * 16} + ({e.make('u32', 2)} & 15u)], {e.make('u32', 2)});"]
        if depth <= 0:
            return [f"out_u64[gid] ^= (u64){e.make('u64', 2)};"]
        if k < .78:
            self.features.add("if")
            lines = [f"if ({e.make('bool', 2)}) {{"] + self.block(r.randint(1, 3), depth - 1, in_loop) + ["}"]
            if r.random() < .5:
                lines[-1] = "} else {"
                lines += self.block(r.randint(1, 2), depth - 1, in_loop) + ["}"]
            return lines
        if k < .88:
            return self.loop(depth)
        if k < .93:
            self.features.add("switch")
            cases = r.randint(2, 5)
            fall_through = r.random() < .3
            lines = [f"switch ({e.make('u32', 2)} % {cases}u) {{"]
            for c in range(cases):
                lines += [f"  case {c}: {{"] + ["  " + x for x in self.block(r.randint(1, 2), depth - 1)] + ["  }" if fall_through else "  } break;"]
            return lines + ["}"]
        if in_loop and k < .97:
            self.features.add("break")
            return [f"if ({e.make('bool', 2)}) {r.choice(['break', 'continue'])};"]
        if not self.private_array:
            return self.statement(depth, in_loop)
        self.features.add("local")
        return [f"mine[{e.make('u32', 1)} & 7u] = {e.make('i32', 2)};", f"out_u64[gid] += (u64)mine[{e.make('u32', 1)} & 7u];"]

    def loop(self, depth):
        r, e = self.rng, self.e
        self.features.add("loop")
        k = self.name("k")
        bound = r.choice([f"{r.randint(1, 9)}u", f"({e.make('u32', 2)} % {r.randint(2, 12)}u)"])
        if r.random() < .75:
            e.variables.append((k, "u32"))
            e.read_only.add(k)
            body = self.block(r.randint(1, 3), depth - 1, True)
            e.variables.pop()
            return [f"for (u32 {k} = 0; {k} < {bound}; {k}++) {{", *body, "}"]
        # The number of turns is in a variable that the body cannot see: it ends whatever happens.
        return [f"u32 {k} = {bound};", f"while ({k}-- > 0u) {{", *self.block(r.randint(1, 3), depth - 1, True), "}"]


class ProgramGenerator(Statements):
    def __init__(self, seed):
        self.seed = seed
        r = random.Random(seed)
        super().__init__(Expressions(r))
        self.flush = r.random() < .15
        self.with_barriers = r.random() < .6
        self.shapes = self.choose_shapes()
        self.threads = max(gx * gy * gz * bx * by * bz for gx, gy, gz, bx, by, bz in self.shapes)
        self.block_size = max(bx * by * bz for _, _, _, bx, by, bz in self.shapes)
        self.full_warps = all(bx * by * bz % 32 == 0 for _, _, _, bx, by, bz in self.shapes)
        self.shared = []         # (name, type)
        self.top = []            # declarations outside the kernel
        self.parameters = []     # (declaration, function(launch number) -> spec lines)
        self.constants = []      # (name, type)

    def choose_shapes(self):
        r = self.rng
        launches = r.choice([1, 1, 2, 3])
        shapes = []
        for _ in range(launches):
            if shapes and r.random() < .4:      # the same block on another grid: what a cache of specialised code must notice
                block = shapes[0][3:]
            else:
                block = (r.choice([1, 7, 16, 31, 32, 33, 48, 64, 64, 128]), r.choice([1, 1, 1, 2, 3]), r.choice([1, 1, 1, 1, 2]))
            shapes.append((r.choice([1, 2, 3, 5]), r.choice([1, 1, 2]), r.choice([1, 1, 1, 2]), *block))
        return shapes

    # ---- what the kernel can read ----
    def add_inputs(self):
        e, r = self.e, self.rng
        n = "total"
        e.loads += [("i32", lambda d: f"in_i32[{e.index(n, d)}]"), ("f32", lambda d: f"in_f32[{e.index(n, d)}]"), ("f64", lambda d: f"in_f64[{e.index(n, d)}]")]
        for t in ("u8", "i8", "u16", "i16"):
            e.loads.append((t, lambda d, t=t: f"((const {t}*)in_i32)[{e.index(f'({n} * {32 // BITS[t]}u)', d)}]"))
        for t in ("u64", "i64"):
            e.loads.append((t, lambda d, t=t: f"((const {t}*)in_f64)[{e.index(n, d)}]"))
        for _ in range(r.choice([0, 1, 1, 2])):
            self.features.add("constant")
            name, t = f"table{len(self.constants)}", r.choice(["u32", "i32", "f32", "u8", "i64"])
            self.constants.append((name, t))
            values = ", ".join(e.literal(t).replace("ull", "ull") for _ in range(TABLE_SIZE))
            self.top.append(f"CONSTANT {t} {name}[{TABLE_SIZE}] = {{{values}}};")
            e.loads.append((t, lambda d, name=name: f"{name}[{e.index(f'{TABLE_SIZE}u', d)}]"))
        if r.random() < .6:
            self.add_struct()
        for _ in range(r.randint(0, 3)):
            t = r.choice(["i32", "u32", "f32", "f64", "u8", "i64", "i16"])
            name = f"scalar{len(self.parameters)}"
            values = [self.scalar_value(t) for _ in self.shapes]
            self.parameters.append((f"{t} {name}", lambda i, t=t, values=values: [f"arg {SPEC_TYPE[t]} {values[i]}"]))
            e.variables.append((name, t))
            e.read_only.add(name)

    def scalar_value(self, t):
        import struct
        r = self.rng
        if t == "f32":
            return f"0x{struct.unpack('<I', struct.pack('<f', r.choice([0.0, 1.0, -2.5, r.uniform(-9, 9)])))[0]:08x}"
        if t == "f64":
            return f"0x{struct.unpack('<Q', struct.pack('<d', r.choice([0.0, 1.0, -2.5, r.uniform(-9, 9)])))[0]:016x}"
        return str(r.choice([0, 1, 2, 3, 16, r.getrandbits(BITS[t])]) & mask(t))

    def add_struct(self):
        """A parameter passed by value: scalars, a small array and perhaps a pointer, at whatever offsets C gives them."""
        self.features.add("struct")
        r, e = self.rng, self.e
        types = [r.choice(["i32", "u32", "f32", "f64", "u8", "i16", "i64", "u32[3]", "f32[4]", "pointer"]) for _ in range(r.randint(2, 8))]
        members = []
        for i, t in enumerate(types):
            if t == "pointer":
                members.append(f"const i32* m{i};")
                e.loads.append(("i32", lambda d, i=i: f"config.m{i}[{e.index('total', d)}]"))
            elif "[" in t:
                base, count = t[:-1].split("[")
                members.append(f"{base} m{i}[{count}];")
                e.loads.append((base, lambda d, i=i, count=count: f"config.m{i}[{e.index(count + 'u', d)}]"))
            else:
                members.append(f"{t} m{i};")
                e.variables.append((f"config.m{i}", t))
                e.read_only.add(f"config.m{i}")
        self.top.append(f"struct Config {{ {' '.join(members)} }};")

        def lines(_):
            items = []
            for t in types:
                if t == "pointer":
                    items.append("buf:in_i32")
                    continue
                base, count = t[:-1].split("[") if "[" in t else (t, 1)
                items += [f"{SPEC_TYPE[base]}:{self.scalar_value(base)}" for _ in range(int(count))]
            return ["arg struct " + " ".join(items)]
        per_launch = [lines(i) for i in range(len(self.shapes))]
        self.parameters.append(("Config config", lambda i: per_launch[i]))

    def add_helpers(self):
        """Functions that are not inlined. Their bodies use only their arguments."""
        r = self.rng
        for i in range(r.randint(0, 2)):
            result = r.choice(["i32", "u32", "f32", "f64", "i64", "u16"])
            arguments = [r.choice(["i32", "u32", "f32", "f64", "i64", "u8"]) for _ in range(r.randint(1, 4))]
            inner = Expressions(r)
            inner.variables = [(f"a{k}", t) for k, t in enumerate(arguments)]
            body = next((b for b in (inner.make(result) for _ in range(1000)) if "id" not in b and len(b) < 400), inner.leaf(result).replace("gid", "0"))
            if "id" in body:
                body = "0"
            name = f"helper{i}"
            self.top.append(f"FUNCTION {result} {name}({', '.join(f'{t} a{k}' for k, t in enumerate(arguments))}) {{ return {body}; }}")
            self.e.helpers.append((name, result, arguments))

    # ---- synchronisation ----
    def exchange(self):
        """Every thread writes its element of a shared array, waits, reads any element, waits."""
        r, e = self.rng, self.e
        self.features.add("barrier")
        t, array, v = r.choice(["u32", "f32", "i64", "u8"]), f"shared{len(self.shared)}", self.name()
        self.shared.append((array, t))
        lines = [f"{t} {v} = {e.literal(t)};"]
        e.variables.append((v, t))
        body = [f"{array}[tid] = {e.make(t)};", "BARRIER();", f"{v} = {array}[{e.make('u32', 2)} % nthreads];"]
        if r.random() < .3:
            body += [f"if ({e.make('bool', 2)}) {{", *self.block(1, 1), "}"]
        body.append("BARRIER();")
        if self.full_warps and r.random() < .5:
            self.features.add("warp")
            x = self.name()
            a = e.make("u32", 2)
            lines.append(f"u32 {x} = 0;")
            shuffle, usual_clamp = r.choice([("SHUFFLE_XOR", 31), ("BROADCAST", 31), ("SHUFFLE_UP", 0), ("SHUFFLE_DOWN", 31)])
            c = usual_clamp if r.random() < .5 else r.choice([0, 2, 7, 15, 20, 31]) | r.choice([0, 16, 24, 28, 30, 1]) << 8
            body.append(f"{x} = " + r.choice([f"{shuffle}({a}, {r.randrange(32)}u, {c}u);"] * 3 + [f"BALLOT({e.make('bool', 2)});"]))
            e.variables.append((x, "u32"))
        if r.random() < .35:
            self.features.add("barrier-in-loop")
            k = self.name("k")
            bound = r.choice([f"{r.randint(1, 4)}u", "(cid % 3u + 1u)"])
            return lines + [f"for (u32 {k} = 0; {k} < {bound}; {k}++) {{", *("  " + x for x in body), "}"]
        return lines + body

    # ---- the whole ----
    def generate(self):
        r, e = self.rng, self.e
        self.add_inputs()
        self.add_helpers()
        body = []
        for _ in range(r.randint(2, 4)):
            for _ in range(r.randint(1, 4)):
                body += self.statement(3)
            if self.with_barriers:
                body += self.exchange()
        if r.random() < .3:
            self.features.add("early-exit")
            body.append(f"if ({e.make('bool', 2)}) return;")
        for t, out in (("u32", "out_u32"), ("u64", "out_u64"), ("f32", "out_f32"), ("f64", "out_f64")):
            own = [v for v, vt in e.variables if vt == t and v not in e.read_only]
            body.append(f"{out}[gid] {'^' if t[0] == 'u' else ''}= {' + '.join(own) if own else e.make(t)};")
        for v, t in e.variables[-6:]:
            if t in INTEGERS:
                body.append(f"out_u64[gid] = out_u64[gid] * 31u + (u64){v};")
        return Program(f"program{self.seed}", self.source(body), self.spec(), self.layout(), features=self.features, flush=self.flush)

    def source(self, body):
        parameters = ["const i32* in_i32", "const f32* in_f32", "const f64* in_f64", "u32* out_u32", "u64* out_u64", "f32* out_f32", "f64* out_f64", "u32* hist"]
        parameters += [p for p, _ in self.parameters]
        head = ["u32 nthreads = NTX() * NTY() * NTZ(), total = nthreads * NCX() * NCY() * NCZ();",
                "u32 tid = TIDX() + NTX() * (TIDY() + NTY() * TIDZ()), cid = CTX() + NCX() * (CTY() + NCY() * CTZ()), gid = cid * nthreads + tid;"]
        if "local" in self.features:
            head += ["i32 mine[8];", "for (int q = 0; q < 8; q++) mine[q] = (i32)gid * q;"]
        return "\n".join(['#include "cuda_shim.h"', *self.top, f"KERNEL k({', '.join(parameters)}) {{",
                          *(f"  SHARED {t} {a}[{self.block_size}];" for a, t in self.shared), *("  " + x for x in head + body), "}", ""])

    def spec(self):
        n, s = self.threads, self.seed
        lines = [f"buf in_i32 {n * 4} i32 {s}", f"buf in_f32 {n * 4} {'f32x' if s % 3 == 0 else 'f32'} {s + 1}", f"buf in_f64 {n * 8} {'f64x' if s % 3 == 1 else 'f64'} {s + 2}",
                 f"buf out_u32 {n * 4} zero 0", f"buf out_u64 {n * 8} zero 0", f"buf out_f32 {n * 4} zero 0", f"buf out_f64 {n * 8} zero 0", f"buf hist 256 i32 {s + 3}"]
        buffers = "in_i32 in_f32 in_f64 out_u32 out_u64 out_f32 out_f64 hist".split()
        for i, shape in enumerate(self.shapes):
            for name, t in self.constants:
                if i and self.rng.random() < .7:
                    size = BITS[t] // 8
                    at = self.rng.randrange(TABLE_SIZE)
                    count = self.rng.randint(1, TABLE_SIZE - at)
                    lines.append(f"global {name} {at * size} {bytes(self.rng.choice([self.rng.getrandbits(8), 0, 1]) for _ in range(count * size)).hex()}")
                    self.features.add("constant-rewritten")
            lines += [f"arg buf {b}" for b in buffers]
            for _, arguments in self.parameters:
                lines += arguments(i)
            lines.append("launch k " + " ".join(map(str, shape)))
        if len(self.shapes) > 1:
            self.features.add("grid-changes")
        return "\n".join(lines) + "\n"

    def layout(self):
        n = self.threads
        return [("in_i32", n * 4, "u32"), ("in_f32", n * 4, "f32"), ("in_f64", n * 8, "f64"), ("out_u32", n * 4, "u32"), ("out_u64", n * 8, "u64"),
                ("out_f32", n * 4, "f32"), ("out_f64", n * 8, "f64"), ("hist", 256, "u32")]


def generate(seed):
    return ProgramGenerator(seed).generate()
