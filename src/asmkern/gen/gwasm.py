"""A small assembler DSL: instructions over virtual registers, dependence graph, instruction order as data, linear-scan register allocation, readable output.

Operands are written in Intel syntax with virtual registers `class:name`:
    z: zmm   y: ymm view   x: xmm view   k: mask   t: tile   r: 64-bit   d: 32-bit view   b: 8-bit view   (z/y/x and r/d/b of one name are one register)
An instruction is `op dst, src, ... ; comment`. Whether the first operand is read, written or both follows from the mnemonic.
Memory operands are independent of each other if they name different regions. The region is the base register's name, or `@region` after the operand.

A kernel is a list of blocks; `loop` blocks end in their own counter update and branch. The order of the instructions inside a block is an argument of
emit(): any topological order of the dependence graph is legal, and that is what search.py explores.
"""
import re

VEC = "zyx"
REG = re.compile(r"\b([zyxktrdb]):([A-Za-z_]\w*)")
ARGS = ["rdi", "rsi", "rdx", "rcx", "r8", "r9"]
CALLER = ["rax", "rcx", "rdx", "rsi", "rdi", "r8", "r9", "r10", "r11"]
CALLEE = ["rbx", "rbp", "r12", "r13", "r14", "r15"]
SUB32 = {"rax": "eax", "rbx": "ebx", "rcx": "ecx", "rdx": "edx", "rsi": "esi", "rdi": "edi", "rbp": "ebp"}
SUB8 = {"rax": "al", "rbx": "bl", "rcx": "cl", "rdx": "dl", "rsi": "sil", "rdi": "dil", "rbp": "bpl"}

_RMW = re.compile(r"(vfn?m(add|sub)\w+|vpdp\w+|vdpbf16ps|tdp\w+|vpternlog[dq]|vperm[it]2\w+|add|sub|xor|and|or|dec|inc|shl|shr|sar|rol|ror|neg|not|imul|vpsh[lr]dv\w+|cmov\w+|adc|sbb)$")
_NODEST = re.compile(r"(prefetch\w*|cmp|test|j\w+|ret|vzeroupper|ldtilecfg|vptest|kortest\w*)$")
_FLAGS_W = re.compile(r"(add|sub|cmp|test|xor|and|or|dec|inc|neg|shl|shr|sar|rol|ror|imul|kortest\w*|popcnt|tzcnt|bextr|bzhi|adc|sbb)$")
_FLAGS_R = re.compile(r"(j(?!mp)\w+|cmov\w+|set\w+|adc|sbb)$")


class Ins:
    __slots__ = ("op", "ops", "comment", "reads", "writes", "mem", "store", "region", "disp", "base", "size", "zero_idiom", "pure_load", "reg_move", "raw", "tag", "width")

    def __init__(self, text, tag=""):
        self.raw, self.tag = text, tag
        body, _, self.comment = text.partition(";")
        self.comment = self.comment.strip()
        m = re.search(r"\s*@(\w+)", body)
        region = m.group(1) if m else None
        if m:
            body = body[:m.start()] + body[m.end():]
        self.op, _, rest = body.strip().partition(" ")
        self.ops = [o.strip() for o in _split(rest)] if rest.strip() else []
        self.reads, self.writes = set(), set()
        self.mem = self.store = self.pure_load = self.zero_idiom = self.reg_move = False
        self.region = self.base = None
        self.disp, self.size = 0, 64
        self.width = 64 if re.search(r"\bz:|zmmword", body) else 32 if re.search(r"\by:|ymmword", body) else 16
        for n, o in enumerate(self.ops):
            regs = {_key(c, r) for c, r in REG.findall(o)}
            if "[" in o and self.op != "lea":
                self.mem = True
                inner = o[o.index("[") + 1:o.index("]")]
                mregs = REG.findall(inner)
                self.base = tuple(sorted(_key(c, r) for c, r in mregs))
                self.region = region or (mregs[0][1] if mregs else "?")
                self.disp = _disp(inner)
                self.size = 4 if "dword" in o or "{1to16}" in o else 8 if "qword" in o or "{1to8}" in o else 16 if "xmmword" in o else 32 if "ymmword" in o else 1024 if self.op.startswith("tile") else 64
                self.reads |= regs                       # address and mask registers
                if n == 0 and not _NODEST.match(self.op):
                    self.store = True
            elif n == 0 and not _NODEST.match(self.op):
                dst = REG.match(o)
                if dst:
                    d = _key(*dst.groups())
                    self.writes.add(d)
                    masks = regs - {d}
                    self.reads |= masks
                    if _RMW.match(self.op) or (masks and "{z}" not in o):
                        self.reads.add(d)
            else:
                self.reads |= regs
        if re.match(r"vp?xor|vpternlog|xor$", self.op) and len(self.ops) >= 2 and len(set(self.ops[:3])) == 1 and not self.mem:
            self.zero_idiom, self.reads = True, set()
        if self.op == "tilezero":
            self.zero_idiom = True
        if self.op.startswith(("vmov", "mov", "tileload", "vbroadcast", "kmov")) and self.mem and not self.store:
            self.pure_load = True
        if self.op.startswith(("vmovap", "vmovdqa", "mov")) and not self.mem and len(self.ops) == 2 and REG.match(self.ops[1]):
            self.reg_move = True
        if _FLAGS_W.match(self.op):
            self.writes.add("flags")
        if _FLAGS_R.match(self.op):
            self.reads.add("flags")

    def text(self, alloc):
        def sub(m):
            c, n = m.groups()
            p = alloc[_key(c, n)]
            if c in "zyx":
                return {"z": "zmm", "y": "ymm", "x": "xmm"}[c] + p[3:]
            if c == "d":
                return SUB32.get(p, p + "d")
            if c == "b":
                return SUB8.get(p, p + "b")
            return p
        return self.op + (" " + ", ".join(REG.sub(sub, o) for o in self.ops) if self.ops else "")


def _key(c, n):
    return ("z:" if c in "zyx" else "r:" if c in "rdb" else c + ":") + n


def _split(s):
    out, depth, cur = [], 0, ""
    for ch in s:
        depth += ch in "[" 
        depth -= ch in "]"
        if ch == "," and not depth:
            out.append(cur)
            cur = ""
        else:
            cur += ch
    return out + [cur]


def _disp(inner):
    d = 0
    for sign, num in re.findall(r"([+-])\s*(\d+)\s*(?![\d*])", inner):
        d += int(num) if sign == "+" else -int(num)
    return d


class Block:
    def __init__(self, name, title="", loop=None, tail=(), align=6):
        self.name, self.title, self.loop, self.align = name, title, loop, align
        self.ins, self.tail = [], [Ins(t) for t in tail]

    def i(self, text, tag=""):
        for line in text.strip().split("\n"):
            if line.strip():
                self.ins.append(Ins(line.strip(), tag))
        return self

    def deps(self):
        """Predecessor sets of the dependence graph (register RAW, WAR, WAW on virtual registers; memory by region and displacement)."""
        n = len(self.ins)
        pred = [set() for _ in range(n)]
        lastw, readers = {}, {}
        mem = []
        for j, x in enumerate(self.ins):
            for r in x.reads:
                if r in lastw:
                    pred[j].add(lastw[r])
            for r in x.writes:
                if r == "flags" and not any("flags" in y.reads for y in self.ins):
                    continue
                if r in lastw:
                    pred[j].add(lastw[r])
                pred[j] |= readers.get(r, set())
            for r in x.reads:
                readers.setdefault(r, set()).add(j)
            for r in x.writes:
                lastw[r] = j
                readers[r] = {j} if r in x.reads else set()
            pred[j].discard(j)
            if x.mem and not x.op.startswith("prefetch"):
                for i, y in mem:
                    if (x.store or y.store) and x.region == y.region and (x.base != y.base or (x.disp < y.disp + y.size and y.disp < x.disp + x.size)):
                        pred[j].add(i)
                mem.append((j, x))
        return pred

    def legal(self, order):
        pos = {v: k for k, v in enumerate(order)}
        return len(pos) == len(self.ins) and all(pos[p] < pos[j] for j, ps in enumerate(self.deps()) for p in ps)


class Kernel:
    def __init__(self, name, args, doc, callee_ok=True):
        self.name, self.args, self.doc, self.blocks, self.loops, self.callee_ok = name, args, doc, [], [], callee_ok
        self.data = []

    def block(self, name, title=""):
        self.blocks.append(Block(name, title))
        return self.blocks[-1]

    def loop(self, name, title, counter, step=1, align=6, tail=()):
        """A counted loop of one block. counter counts down to zero."""
        t = list(tail) + [f"sub r:{counter}, {step}" if step != 1 else f"dec r:{counter}", f"jnz .L{self.name}_{name}"]
        b = Block(name, title, loop=(name, name), tail=t, align=align)
        self.blocks.append(b)
        self.loops.append((len(self.blocks) - 1, len(self.blocks) - 1))
        return b

    def outer(self, first, last):
        """Blocks first..last (names) form a loop that jumps back to first; the branch itself is in the last block's tail."""
        ix = {b.name: n for n, b in enumerate(self.blocks)}
        self.loops.append((ix[first], ix[last]))

    # ---- register allocation: names that live across blocks or around a back edge keep one register; the rest is allocated block by block along the order
    def allocate(self, orders):
        seqs = [[b.ins[i] for i in orders.get(b.name, range(len(b.ins)))] + b.tail for b in self.blocks]
        first, last, multi = {}, {}, set()
        argk = ["r:" + a for a in self.args]
        for a in argk:
            first[a] = 0
            last[a] = 0
            multi.add(a)
        for bi, s in enumerate(seqs):
            written = set()
            for x in s:
                for r in x.reads:
                    if r not in written:
                        multi.add(r)          # live into the block
                for r in x.writes:
                    written.add(r)
                for r in sorted(x.reads | x.writes):  # sorted: set order of strings differs from process to process
                    first.setdefault(r, bi)
                    last[r] = bi
        for r in multi:
            for a, b in sorted(self.loops, key=lambda t: t[1] - t[0]):
                if first.get(r, 0) <= b and last.get(r, 0) >= a:
                    first[r], last[r] = min(first[r], a), max(last[r], b)
        pools = {"z:": [f"zmm{n}" for n in range(32)], "k:": [f"k{n}" for n in range(1, 8)], "t:": [f"tmm{n}" for n in range(8)], "r:": CALLER + (CALLEE if self.callee_ok else [])}
        alloc = {}
        used = {c: [set() for _ in self.blocks] for c in pools}
        for a, reg in zip(argk, ARGS):
            alloc[a] = reg
            for b in range(first[a], last[a] + 1):
                used["r:"][b].add(reg)
        for r in sorted((r for r in multi if r != "flags" and r not in alloc), key=lambda r: (first[r], -last[r], r)):
            c = r[:2]
            m = re.match(r"t:t(\d)$", r)              # tiles named t0..t7 are pinned
            cand = [f"tmm{m.group(1)}"] if m else pools[c]
            for p in cand:
                if all(p not in used[c][b] for b in range(first[r], last[r] + 1)):
                    alloc[r] = p
                    for b in range(first[r], last[r] + 1):
                        used[c][b].add(p)
                    break
            else:
                raise AllocError(f"{self.name}: no register for {r}")
        maps = []
        for bi, s in enumerate(seqs):
            local, end = {}, {}
            for n, x in enumerate(s):
                for r in sorted(x.reads | x.writes):
                    end[r] = n
            free = {c: [p for p in pools[c] if p not in used[c][bi]] for c in pools}
            res = []
            for n, x in enumerate(s):
                m = {}
                for r in sorted(x.reads):
                    if r != "flags":
                        m[r] = alloc.get(r) or local[r]
                for r in sorted(x.reads):                      # a register whose last use is here can take the result
                    if r != "flags" and r not in alloc and end[r] == n and r not in x.writes:
                        free[r[:2]].append(local[r])
                for r in sorted(x.writes):
                    if r == "flags":
                        continue
                    if r in alloc:
                        m[r] = alloc[r]
                    else:
                        if r not in local or r not in x.reads and local[r] in free[r[:2]]:
                            t = re.match(r"t:t(\d)$", r)
                            f = free[r[:2]]
                            if t:
                                f.remove(f"tmm{t.group(1)}") if f"tmm{t.group(1)}" in f else None
                                local[r] = f"tmm{t.group(1)}"
                            elif not f:
                                raise AllocError(f"{self.name}/{self.blocks[bi].name}: out of {r[:1]} registers")
                            else:
                                local[r] = f.pop(0)
                        m[r] = local[r]
                        if end[r] == n:
                            free[r[:2]].append(local[r])
                res.append(m)
            maps.append((seqs[bi], res))
        return maps, alloc

    def emit(self, orders=None, name=None, comments=True, provenance=""):
        orders = orders or {}
        for b in self.blocks:
            if b.name in orders and not b.legal(orders[b.name]):
                raise ValueError(f"{self.name}/{b.name}: illegal order")
        maps, alloc = self.allocate(orders)
        nm = name or self.name
        saved = sorted({p for s, res in maps for m in res for p in m.values() if p in CALLEE}, key=CALLEE.index)
        out = []
        if comments:
            out += ["", *(f"// {l}".rstrip() for l in self.doc.strip().split("\n"))]
            if provenance:
                out += [f"// {l}" for l in provenance.split("\n")]
            fixed = sorted(((p, r) for r, p in alloc.items()), key=lambda t: (re.sub(r"\d", "", t[0]), int("0" + re.sub(r"\D", "", t[0]))))
            line = "// registers:"
            for p, r in fixed:
                w = f" {p}={r[2:]}"
                if len(line) + len(w) > 150:
                    out.append(line)
                    line = "//           "
                line += w
            out.append(line)
        out += [f".globl {nm}", f".hidden {nm}", f".type {nm},@function", ".p2align 6", f"{nm}:"]
        out += [f"  push {p}" for p in saved]
        for b, (s, res) in zip(self.blocks, maps):
            if b.loop:
                out.append(f".p2align {b.align}" if b.align else "")
            out.append(f".L{nm}_{b.name}:" + (f"   // {b.title}" if b.title and comments else ""))
            for x, m in zip(s, res):
                if x.op == "ret":
                    out += [f"  pop {p}" for p in reversed(saved)]
                t = "  " + x.text(m).replace(f".L{self.name}_", f".L{nm}_")
                out.append(f"{t:<74}// {x.comment}" if x.comment and comments else t)
        out.append(f".size {nm}, .-{nm}")
        if self.data and not name:
            out += ['.section .rodata,"a",@progbits', *self.data, ".text"]
        return "\n".join(l for l in out if l is not None) + "\n"


class AllocError(Exception):
    pass


HEADER = """// GENERATED by src/asmkern/gen/generate.py from gen/kernels.py and gen/tuned.json. Do not edit: change the generator and run it again.
.intel_syntax noprefix
.text
"""
FOOTER = '.section .note.GNU-stack,"",@progbits\n'
