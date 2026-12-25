"""Random launch sequences over shared buffers: for deferral, fusion, elision, time tiling, lifting and everything else that looks at more than one launch.

Each kernel is free of races within its launch; dependences between launches are arbitrary: iteration with swapped buffers, partial overlap through pointer
offsets, launches that shrink and grow, copies, writes by the host, buffers freed and allocated on the way. Any legal reordering leaves the bytes of
in-order execution.
"""
import random
import struct

from toolchain import Program

KERNELS = {
    # name: statements, with {T} the element type and {E:a,b} a random expression over these terms
    "map": ["a[i] = {E:b[i]};"],
    "map2": ["a[i] = {E:b[i],m0[i]};"],
    "inplace": ["a[i] = {E:a[i],b[i]};"],
    "stencil1": ["if (i == 0 || i == n - 1) {", "  a[i] = b[i];", "  return;", "}", "a[i] = {E:b[i - 1],b[i],b[i + 1]};"],
    "stencil2": ["i32 x = i % w, y = i / w;", "if (x == 0 || x == w - 1 || y == 0 || i + w >= n) {", "  {BOUNDARY}", "  return;", "}",
                 "a[i] = {E:b[i - 1],b[i + 1],b[i - w],b[i + w],b[i]};"],
    "gather": ["a[i] = b[(u32)(i * {ODD} + k) % (u32)n];"],
    "scatter": ["if (n & (n - 1)) return;", "a[(i * {ODD} + k) & (n - 1)] = {E:b[i]};"],
    "guarded": ["if (m[i]) {", "  a[i] = {E:a[i],b[i]};", "  {MASK_UPDATE}", "}"],
    "mask": ["if (i == 0 || i == n - 1) return;", "m[i] = (b[i - 1] > b[i + 1]) ? 1 : 0;"],
    "histogram": ["ATOMIC_ADD(&h[(u32)m[i] & 15u], (u32)i);", "ATOMIC_MAX(&h[16 + ((u32)i & 15u)], (u32)m[i]);"],
    "block": ["SHARED {T} s[256];", "s[TIDX()] = b[i];", "BARRIER();", "if ((i32)(CTX() * NTX() + NTX()) <= n) a[i] = {E:s[TIDX()],s[NTX() - 1 - TIDX()]};"],
    "partial": ["if (i % 3 == k % 3) a[i] = {E:b[i]};"],
    "constant": ["a[i] = {E:b[i],table[i & 7]};"],
}


class SequenceGenerator:
    BUFFERS = {"i32": ["I0", "I1", "I2"], "f32": ["F0", "F1", "F2"]}

    def __init__(self, seed, big=False):
        self.seed = seed
        self.rng = r = random.Random(seed * 7919 + 13)
        self.features = set()
        self.elements = r.choice([64, 256, 1024, 4096]) * (64 if big else 1)
        self.width = r.choice([8, 16, 32])
        self.kernels = []        # (family, element type)
        self.items = []          # of the specification
        self.places = {b: r.choice(["device"] * 5 + ["managed", "host", "malloc", "registered"]) for b in "I0 I1 I2 F0 F1 F2 M0 H0".split()}

    def expression(self, t, terms, depth=2):
        r = self.rng
        if depth == 0 or r.random() < .2:
            return r.choice(terms + (["k"] if t == "i32" else ["c"]))
        a, b = self.expression(t, terms, depth - 1), self.expression(t, terms, depth - 1)
        if t == "f32":
            return r.choice([f"({a} + {b})", f"({a} * {b})", f"({a} - {b})", f"FMAXF({a}, {b})", f"({a} * 0.25f + {b} * 0.5f)"])
        return r.choice([f"(i32)((u32){a} + (u32){b})", f"(i32)((u32){a} * (u32){b})", f"({a} ^ {b})", f"({a} & {b})", f"({a} > {b} ? {a} : {b})", f"({a} >> 3)"])

    def kernel(self, index):
        r = self.rng
        family, t = r.choice(list(KERNELS)), r.choice(["i32", "f32"])
        self.features.add(family)
        self.kernels.append((family, t))
        lines = [f"KERNEL k{index}({t}* a, {t}* b, {t}* m0, i32* m, u32* h, i32 n, i32 w, i32 k, f32 c) {{", "  i32 i = CTX() * NTX() + TIDX();", "  if (i >= n) return;"]
        for text in KERNELS[family]:
            text = text.replace("{T}", t).replace("{ODD}", str(r.choice([1, 3, 5, 7]))).replace("{BOUNDARY}", r.choice([";", "a[i] = b[i];"]))
            text = text.replace("{MASK_UPDATE}", r.choice([";", "m[i] = 0;", "m[i] = (i + k) & 1;"]))
            if "{E:" in text:
                before, _, rest = text.partition("{E:")
                terms, _, after = rest.rpartition("}")
                text = before + self.expression(t, terms.split(",")) + after
            lines.append("  " + text.replace("table[", f"{'itable' if t == 'i32' else 'ftable'}["))
        return lines + ["}"]

    def launch(self, kernel, a, b, n, offset, k, c, block):
        family, t = self.kernels[kernel]
        names = self.BUFFERS[t]
        bits = struct.unpack("<I", struct.pack("<f", c))[0]
        self.items += [f"arg buf {names[a]} {offset}", f"arg buf {names[b]} {offset if family != 'gather' else 0}", f"arg buf {names[3 - a - b]}", "arg buf M0", "arg buf H0",
                       f"arg s32 {n}", f"arg s32 {self.width}", f"arg s32 {k}", f"arg f32 0x{bits:08x}", f"launch k{kernel} {-(-n // block)} 1 1 {block} 1 1"]

    def host_action(self, a, b, t):
        """Something other than a launch."""
        r = self.rng
        size = self.elements * 4
        q = r.random()
        names = self.BUFFERS[t]
        if q < .35:
            self.features.add("copy")
            count = r.choice([size, size // 2, 16])
            self.items.append(f"copy {names[a]} {r.choice([0, size - count])} {names[b]} {r.choice([0, size - count])} {count}")
        elif q < .70:
            self.features.add("host-write")
            target = r.choice([names[a], names[b], "M0"])
            count = r.choice([4, 16, 64])
            data = b"".join(struct.pack("<f", r.uniform(-4, 4)) if target[0] == "F" else struct.pack("<i", r.randint(-9, 9)) for _ in range(count // 4))
            self.items.append(f"hostwrite {target} {r.randrange(0, size - count + 1, 4)} {data.hex()}")
        elif q < .85:
            self.features.add("constant-rewritten")
            values = b"".join(struct.pack("<i", r.randint(-99, 99)) for _ in range(2)) if t == "i32" else struct.pack("<ff", r.uniform(-1, 1), r.uniform(-1, 1))
            self.items.append(f"global {'itable' if t == 'i32' else 'ftable'} {r.randrange(0, 25, 4)} {values.hex()}")
        else:
            self.items.append("sync")

    def generate(self):
        r = self.rng
        source = ['#include "cuda_shim.h"', "CONSTANT i32 itable[8] = {1, -2, 3, -4, 5, -6, 7, -8};", "CONSTANT f32 ftable[8] = {1, .5f, .25f, -1, -.5f, -.25f, 2, -2};"]
        count = r.randint(1, 4)
        for i in range(count):
            source += self.kernel(i)
        for _ in range(r.randint(1, 6)):
            kernel = r.randrange(count)
            t = self.kernels[kernel][1]
            a, b = r.sample(range(3), 2)
            block = r.choice([16, 32, 64, 128, 256])
            n = r.choice([self.elements, self.elements, self.elements - self.width, self.elements - 16])
            offset = min(r.choice([0, 0, 0, 4, 64]), (self.elements - n) * 4)
            q = r.random()
            if q < .40:
                self.iterate(kernel, a, b, n, offset, block)
            elif q < .65:
                self.host_action(a, b, t)
            else:
                self.launch(kernel, a, b, n, offset, r.randrange(100), r.uniform(-1, 1), block)
        self.recycle()
        return Program(f"sequence{self.seed}", "\n".join(source) + "\n", self.spec(), self.layout(), features=self.features, seed=self.seed)

    def iterate(self, kernel, a, b, n, offset, block):
        """The loop of a solver: many launches of one kernel, usually with the buffers swapped each time."""
        r = self.rng
        turns, swap, count_up, shrink = r.choice([2, 3, 8, 17]), r.random() < .7, r.random() < .5, r.random() < .2
        self.features.add("ping-pong" if swap else "repeat")
        for turn in range(turns):
            source, target = (b, a) if turn % 2 and swap else (a, b)
            count = max(16, n - turn * block) if shrink else n
            self.launch(kernel, source, target, count, offset, turn if count_up else 3, .5, block)
            if shrink:
                self.features.add("grid-changes")

    def recycle(self):
        """Frees a buffer right after its last use and allocates another one, which often gets the same memory."""
        r = self.rng
        self.freed = None
        if r.random() < .3 and self.items and self.items[-1].startswith("launch"):
            self.features.add("free")
            self.freed = r.choice(["M0", "I2", "F2"])
            self.items += [f"free {self.freed}", f"buf N0 {self.size(self.freed)} iota 5"]

    @staticmethod
    def type_of(name):
        return {"F": "f32"}.get(name[0], "u32")

    def size(self, name):
        return 128 if name == "H0" else self.elements * 4

    def spec(self):
        kinds = {"H": "zero", "M": "iota", "I": "i32s", "F": "f32"}
        lines = [f"buf {b} {self.size(b)} {kinds[b[0]]} {self.seed + i} {place}" for i, (b, place) in enumerate(self.places.items())]
        return "\n".join(lines + self.items) + "\n"

    def layout(self):
        kept = [(b, self.size(b), self.type_of(b)) for b in self.places if b != self.freed]
        return kept + ([("N0", self.size(self.freed), "u32")] if self.freed else [])


def generate(seed, big=False):
    return SequenceGenerator(seed, big).generate()
