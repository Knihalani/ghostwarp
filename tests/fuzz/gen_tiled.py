"""Iterated grids as solvers write them, and near misses of them: what time tiling, fusion and the vector tiles of src/timetile look for, at sizes where they
start to act. Ping-pong with swapped pointers or a copy back, red-black in place, two fields that feed each other, coefficients that change on the way,
launches that do not fit the pattern in the middle of a run. A pass that takes one of the near misses for the real thing leaves other bytes.
"""
import random
import struct

from toolchain import Program

HEAD = "{t}* a, const {t}* b, const {t}* m, u32* h, i32 nx, i32 ny, i32 pitch, i32 k, {t} c"
PLACES = ["  i32 x = CTX() * NTX() + TIDX(), y = CTY() * NTY() + TIDY();", "  if (x >= nx || y >= ny) return;", "  i32 i = y * pitch + x;"]


class TiledGenerator:
    def __init__(self, seed, big=False):
        self.seed = seed
        self.rng = r = random.Random(seed * 6700417 + 3)
        self.features = set()
        self.plain = r.random() < .5               # the textbook program, with few surprises: vector tiles accept little else
        self.t = "f32" if self.plain else r.choice(["f32"] * 6 + ["i32", "f64"])
        self.nx, self.ny = r.choice([(64, 64), (96, 48), (130, 70), (160, 96), (257, 33), (512, 9), (40, 200), (4096, 1), (8192, 1)])
        if self.plain:
            self.nx, self.ny = r.choice([(64, 64), (96, 48), (130, 70), (160, 96), (257, 33), (91, 111)])
        self.radius = r.choice([1, 1, 1, 2, 2 if self.plain else 3])
        if big:
            self.nx, self.ny = (self.nx * 8, 1) if self.ny == 1 else (self.nx * r.choice([1, 2, 4]) + r.choice([0, 0, 5]), self.ny * r.choice([4, 8]))
            self.features.add("big")
        self.pitch = self.nx + r.choice([0, 0, 0, 1, 16])
        self.features |= {f"radius{self.radius}", self.t}
        self.items = []

    @property
    def flat(self):
        return self.ny == 1

    def cell(self, dx, dy):
        text = "i" + (f" + {dx}" if dx > 0 else f" - {-dx}" if dx else "")
        return f"b[{text}" + (f" + {dy} * pitch" if dy > 0 else f" - {-dy} * pitch" if dy else "") + "]"

    def terms(self):
        """The cells that one update reads: a symmetric star or square, sometimes lopsided."""
        r, n = self.rng, self.radius
        shape = r.choice(["star", "star", "square", "lopsided", "lopsided"])
        if self.flat:
            cells = [(d, 0) for d in range(-n, n + 1)]
        elif shape == "square":
            cells = [(x, y) for y in range(-n, n + 1) for x in range(-n, n + 1)]
        else:
            cells = [(d, 0) for d in range(-n, n + 1)] + [(0, d) for d in range(-n, n + 1) if d]
        if shape == "lopsided":
            cells = r.sample(cells, r.randint(1, len(cells)))
        self.features.add(shape)
        r.shuffle(cells)
        return cells[:9]

    def value(self):
        r = self.rng
        reads = [self.cell(*c) for c in self.terms()]
        if r.random() < .2:
            reads.append("m[i]")
            self.features.add("coefficients")
        if self.t == "i32":
            start = " + ".join(f"(u32){x}" for x in reads)
            return r.choice([f"(i32)(({start}) >> 1)", f"(i32)({start} + (u32)c)", f"(i32)(({start}) ^ (u32)k)"])
        suffix = "f" if self.t == "f32" else ""
        weights = [f"{r.choice([.25, .125, .2, -.1, .05])}{suffix}" for _ in reads]
        style = r.randrange(4)
        if style == 0:
            return f"0.25{suffix} * ({' + '.join(reads)})"
        if style == 1:
            return " + ".join(f"{w} * {x}" for w, x in zip(weights, reads))
        if style == 2 and self.t == "f32":
            text = reads[0]
            for x in reads[1:]:
                text = f"{r.choice(['FMINF', 'FMAXF'])}({text}, {x})"
            return f"{text} * 0.5f + c"
        return f"{self.cell(0, 0)} + c * ({' - '.join(reads)})"

    def guard(self, margin):
        """What happens near the border."""
        r = self.rng
        test = f"x < {margin} || x >= nx - {margin}" + ("" if self.flat else f" || y < {margin} || y >= ny - {margin}")
        action = "return;" if self.plain and r.random() < .95 else r.choice(["return;", "return;", "a[i] = b[i];", "a[i] = c;"])
        if action != "return;":
            self.features.add("border-written")
        return [f"  if ({test}) {{", *(["    " + action] if action != "return;" else []), "    return;", "  }"]

    def kernel(self, name, family):
        r = self.rng
        lines = [f"KERNEL {name}({HEAD.format(t=self.t)}) {{", *PLACES]
        margin = self.radius
        if family == "copy":
            lines += r.choice([self.guard(margin), []]) + ["  a[i] = b[i];"]
        elif family == "red-black":
            lines += [f"  if (x < 1 || x >= nx - 1{'' if self.flat else ' || y < 1 || y >= ny - 1'}) return;", "  if (((x + y + k) & 1) == 0) return;"]
            around = ["b[i - 1]", "b[i + 1]"] + ([] if self.flat else ["b[i - pitch]", "b[i + pitch]"])
            value = " + ".join(f"(u32){x}" for x in around) if self.t == "i32" else f"({' + '.join(around)}) * c"
            lines.append(f"  a[i] = {f'(i32)({value})' if self.t == 'i32' else value};")
        elif family == "count":
            lines.append(f"  if (a[i] > b[i]) ATOMIC_ADD(&h[(u32)(x + k) & 15u], 1u);")
        elif family == "map":
            one = "c" if self.t != "i32" else "k"
            lines.append(f"  a[i] = {f'(i32)((u32)b[i] * 3u + (u32)k)' if self.t == 'i32' else f'b[i] * {one} + m[i]'};")
        else:
            lines += self.guard(margin)
            value = self.value()
            twist = r.random() * (4 if self.plain else 1)
            if twist < .08:
                self.features.add("reads-own-output")
                value = f"(i32)((u32)a[i] + (u32)({value}))" if self.t == "i32" else f"({value}) + a[i]"
            elif twist < .16:
                self.features.add("hole")
                lines.append(f"  if ({r.choice(['x == nx / 2', '(x & 7) == 3', 'y == 5 && x < 40', 'x + y == 60', 'b[i] < 0'])}) return;")
            elif twist < .22:
                self.features.add("depends-on-place")
                value = f"(x > nx / 2 ? {value} : b[i])"
            lines.append(f"  a[i] = {value};")
        return lines + ["}"]

    def launch(self, name, a, b, k, c, smaller=0):
        nx, ny = self.nx - smaller, self.ny
        data = struct.pack("<f", c) if self.t == "f32" else struct.pack("<d", c) if self.t == "f64" else struct.pack("<i", int(c * 100))
        value = f"arg {'s32' if self.t == 'i32' else self.t} " + (str(int(c * 100)) if self.t == "i32" else "0x" + data[::-1].hex())
        self.items += [f"arg buf {a}", f"arg buf {b}", "arg buf M", "arg buf H", f"arg s32 {nx}", f"arg s32 {ny}", f"arg s32 {self.pitch}", f"arg s32 {k}", value,
                       f"launch {name} {-(-self.nx // self.block[0])} {-(-self.ny // self.block[1])} 1 {self.block[0]} {self.block[1]} 1"]

    def interrupt(self, a, b):
        """One thing in the middle of the run that does not belong to the pattern."""
        r = self.rng
        kind = r.choice(["host-write", "copy", "count", "map", "sync", "other-value", "shrunk", "not-swapped"])
        self.features.add(kind)
        size = self.pitch * self.ny * self.bytes
        if kind == "host-write":
            count = 8 * r.choice([1, 4])
            self.items.append(f"hostwrite {r.choice([a, b, 'M'])} {r.randrange(0, size - count, 8)} {bytes(count).hex()}")
        elif kind == "copy":
            count = r.choice([size, size // 2 // 8 * 8, 64])
            self.items.append(f"copy {r.choice([a, 'C'])} 0 {b} 0 {count}")
        elif kind == "sync":
            self.items.append("sync")
        elif kind == "count":
            self.launch("counting", a, b, r.randrange(9), .5)
        elif kind == "map":
            self.launch("map", r.choice([a, b, "C"]), r.choice([a, b]), 3, .5)
        elif kind == "other-value":
            self.launch("sweep", a, b, 5, .125)
        elif kind == "shrunk":
            self.launch("sweep", a, b, 3, .25, smaller=r.choice([1, 7]))
        else:
            self.launch("sweep", a, b, 3, .25)

    @property
    def bytes(self):
        return 8 if self.t == "f64" else 4

    def generate(self):
        r = self.rng
        self.block = r.choice([(64, 1), (256, 1), (128, 1)]) if self.flat else r.choice([(16, 16), (32, 8), (8, 8), (64, 4), (128, 1), (30, 7)])
        pattern = "ping-pong" if self.plain and r.random() < .7 else r.choice(["ping-pong"] * 2 + ["copy-back"] if self.plain else ["ping-pong"] * 5 + ["copy-back", "copy-back", "red-black", "two-kernels", "two-fields"])
        self.features.add(pattern)
        source = ['#include "cuda_shim.h"']
        for name, family in [("sweep", "stencil"), ("other", "stencil"), ("copying", "copy"), ("half", "red-black"), ("counting", "count"), ("map", "map")]:
            source += self.kernel(name, family)
        turns = r.choice([13, 16, 25, 40, 41] if self.plain else [4, 9, 13, 24, 25, 40])
        breaks = sorted(r.sample(range(1, turns), r.choice([0, 0, 1, 2])))
        changing = r.random() < (.1 if self.plain else .2)                # a scalar that changes from step to step
        if changing:
            self.features.add("changing-scalar")
        for turn in range(turns):
            a, b = ("A", "B") if turn % 2 else ("B", "A")
            k, c = (turn, .25 + turn / 256) if changing else (3, .25)
            if turn in breaks:
                self.interrupt(a, b)
            if pattern == "ping-pong":
                self.launch("sweep", a, b, k, c)
            elif pattern == "copy-back":
                self.launch("sweep", "B", "A", k, c)
                self.launch("copying", "A", "B", k, c)
            elif pattern == "red-black":
                self.launch("half", "A", "A", turn, .25)
            elif pattern == "two-kernels":
                self.launch("sweep" if turn % 2 else "other", a, b, k, c)
            else:
                self.launch("sweep", "A", "B", k, c)
                self.launch("other", "B", "A", k, c)
        size = self.pitch * self.ny * self.bytes
        kind = "i32s" if self.t == "i32" else self.t
        kinds = "u32" if self.t == "i32" else self.t
        buffers = [f"buf {n} {size} {kind} {self.seed + i}" for i, n in enumerate("ABCM")] + ["buf H 64 zero 0"]
        layout = [(n, size, kinds) for n in "ABCM"] + [("H", 64, "u32")]
        return Program(f"tiled{self.seed}", "\n".join(source) + "\n", "\n".join(buffers + self.items) + "\n", layout, features=self.features, maybe_invalid=True, seed=self.seed)


def generate(seed, big=False):
    return TiledGenerator(seed, big).generate()
