"""One kernel statement per instruction variant, with operands rich in special values and results computed in exact arithmetic (exact.py).

    opcodes.py [--engine] [--group REGEX] [--config NAMES] [--list]

checks gwref, or gwrun with --engine. Every variant runs in up to three forms, because engines have special code for each: all operands different per
thread, the last operand a constant in the instruction, and the last operand the same for all threads. Operations between threads (warp_table.py) run with
all lanes and with the even and odd lanes in two branches.
"""
import argparse
import copy
import dataclasses
import math
import random
import re
import sys
from dataclasses import dataclass, field
from fractions import Fraction

import exact
import warp_table
from exact import BF16, F16, F32, F64, NAN, ROUNDINGS, is_inf, is_nan, is_zero, negative

FLOATS = {"f16": F16, "bf16": BF16, "f32": F32, "f64": F64}
CASES = {"vector": 250, "constant": 50, "uniform": 50, "whole": 250, "split": 250}     # threads: never a multiple of a vector, so that tails are tested
PER_KERNEL = 12


# ---- the table --------------------------------------------------------------------------------------------------------------------------------------

@dataclass
class Variant:
    """`text` is a mnemonic, or PTX with {d} for the destination, {0} {1}... for the sources and {out} for the address of the result.
    `result` maps the bits of the sources to the bits of the result, or to a tuple of acceptable results, or to a Near."""
    text: str
    dest: str
    sources: list
    result: object
    group: str
    forms: tuple = ("vector", "constant", "uniform")


@dataclass(frozen=True)
class Near:
    """An approximation: the exact value and how far a result may be from it."""
    value: float
    relative: float = 0.0
    absolute: float = 0.0
    subnormal_is_zero: bool = False


TABLE = []


def op(group, text, dest, sources, result, forms=None):
    if forms is None:
        forms = ("vector", "constant", "uniform") if len(sources) > 1 else ("vector",)
    if FLOATS.get(sources[-1], F32).bits == 16 or width(sources[-1]) == 8:
        forms = tuple(f for f in forms if f != "constant")   # no such literals
    TABLE.append(Variant(text, dest, sources, result, group, forms))


def width(type_name):
    if type_name == "angle":     # an f32 for which the manual bounds the error of sin and cos
        return 32
    return int(re.search(r"\d+$", type_name)[0])


def ones(w):
    return (1 << w) - 1


def signed(v, w):
    return v - (1 << w) if v >> (w - 1) & 1 else v


def number(type_name):
    """The function from bits to the integer that they mean."""
    w = width(type_name)
    return (lambda v: signed(v, w)) if type_name[0] == "s" else (lambda v: v)


def truncated_quotient(x, y):
    q = abs(x) // abs(y)
    return q if (x < 0) == (y < 0) else -q


INTEGER_RELATIONS = {"eq": lambda x, y: x == y, "ne": lambda x, y: x != y, "lt": lambda x, y: x < y, "le": lambda x, y: x <= y,
                     "gt": lambda x, y: x > y, "ge": lambda x, y: x >= y}


def integer_arithmetic(w, k):
    t, m, n = f"{k}{w}", ones(w), number(f"{k}{w}")
    group = "integer"
    op(group, f"add.{t}", t, [t, t], lambda a, b: a + b & m)
    op(group, f"sub.{t}", t, [t, t], lambda a, b: a - b & m)
    op(group, f"mul.lo.{t}", t, [t, t], lambda a, b: a * b & m)
    op(group, f"mul.hi.{t}", t, [t, t], lambda a, b: n(a) * n(b) >> w & m)
    op(group, f"mad.lo.{t}", t, [t, t, t], lambda a, b, c: a * b + c & m)
    op(group, f"mad.hi.{t}", t, [t, t, t], lambda a, b, c: (n(a) * n(b) >> w) + c & m)
    op(group, f"sad.{t}", t, [t, t, t], lambda a, b, c: abs(n(a) - n(b)) + c & m)
    op(group, f"min.{t}", t, [t, t], lambda a, b: min(a, b, key=n))
    op(group, f"max.{t}", t, [t, t], lambda a, b: max(a, b, key=n))
    # The manual leaves division by zero and INT_MIN / -1 open; the engine defines them.
    op(group, f"div.{t}", t, [t, t], lambda a, b: truncated_quotient(n(a), n(b)) & m if b else m)
    op(group, f"rem.{t}", t, [t, t], lambda a, b: n(a) - n(b) * truncated_quotient(n(a), n(b)) & m if b else a)
    op(group, f"shr.{t}", t, [t, "u32"], lambda a, s: n(a) >> min(s, w) & m)
    if w < 64:
        wide = f"{k}{2 * w}"
        op(group, f"mul.wide.{t}", wide, [t, t], lambda a, b: n(a) * n(b) & ones(2 * w))
        op(group, f"mad.wide.{t}", wide, [t, t, wide], lambda a, b, c: n(a) * n(b) + c & ones(2 * w))
    for name, holds in INTEGER_RELATIONS.items():
        op("compare", f"set.{name}.u32.{t}", "u32", [t, t], lambda a, b, holds=holds: ones(32) if holds(n(a), n(b)) else 0)
        op("compare", f"setp.{name}.{t} %p1, {{0}}, {{1}}; selp.b32 {{d}}, 7, 9, %p1", "u32", [t, t], lambda a, b, holds=holds: 7 if holds(n(a), n(b)) else 9)
    if w > 16:
        op("bits", f"bfe.{t}", t, [t, "u32", "u32"], lambda a, p, l: extract_field(a, p & 255, l & 255, w, k == "s"))
        def highest(a):
            return ((~a & m if n(a) < 0 else a).bit_length() - 1) & ones(32)
        op("bits", f"bfind.{t}", "u32", [t], highest)
        op("bits", f"bfind.shiftamt.{t}", "u32", [t], lambda a: w - 1 - highest(a) if highest(a) != ones(32) else ones(32))


def extract_field(a, position, length, w, sign_extend):
    fill = a >> min(position + length - 1, w - 1) & 1 if sign_extend and length else 0
    return sum(((a >> (position + i) & 1) if i < length and position + i < w else fill) << i for i in range(w))


def insert_field(field_bits, a, position, length, w):
    for i in range(length & 255):
        at = (position & 255) + i
        if at < w:
            a = a & ~(1 << at) | (field_bits >> i & 1) << at
    return a


def carry_chains():
    """Two-word arithmetic: the carry flag has to travel from one instruction to the next."""
    m = ones(32)
    both = lambda low, high: low & m | (high & m) << 32
    group = "carry"
    join = "; mov.b64 {d}, {{%r11, %r12}}"
    split = "mov.b64 {{%r13, %r14}}, {0}; mov.b64 {{%r15, %r16}}, {1}; "
    op(group, split + "add.cc.u32 %r11, %r13, %r15; addc.u32 %r12, %r14, %r16" + join, "u64", ["u64", "u64"], lambda a, b: a + b & ones(64))
    op(group, split + "sub.cc.u32 %r11, %r13, %r15; subc.u32 %r12, %r14, %r16" + join, "u64", ["u64", "u64"], lambda a, b: a - b & ones(64))
    op(group, split + "mad.lo.cc.u32 %r11, %r13, %r15, %r16; madc.hi.u32 %r12, %r13, %r15, 0" + join, "u64", ["u64", "u64"],
       lambda a, b: (a & m) * (b & m) + (b >> 32) & ones(64))
    op(group, split + "add.cc.u32 %r11, %r13, %r15; addc.cc.u32 %r11, %r14, %r16; addc.u32 %r12, 0, 0" + join, "u64", ["u64", "u64"],
       lambda a, b: a + b >> 32 & ones(64))


def bit_operations():
    group = "bits"
    for w in (16, 32, 64):
        t, m = f"u{w}", ones(w)
        op(group, f"and.b{w}", t, [t, t], lambda a, b: a & b)
        op(group, f"or.b{w}", t, [t, t], lambda a, b: a | b)
        op(group, f"xor.b{w}", t, [t, t], lambda a, b: a ^ b)
        op(group, f"not.b{w}", t, [t], lambda a, m=m: ~a & m)
        op(group, f"cnot.b{w}", t, [t], lambda a: int(a == 0))
        op(group, f"shl.b{w}", t, [t, "u32"], lambda a, s, w=w, m=m: a << min(s, w) & m)
        op(group, f"abs.s{w}", f"s{w}", [f"s{w}"], lambda a, w=w, m=m: abs(signed(a, w)) & m)
        op(group, f"neg.s{w}", f"s{w}", [f"s{w}"], lambda a, m=m: -a & m)
        if w == 16:
            continue
        op(group, f"popc.b{w}", "u32", [t], lambda a: a.bit_count())
        op(group, f"clz.b{w}", "u32", [t], lambda a, w=w: w - a.bit_length())
        op(group, f"brev.b{w}", t, [t], lambda a, w=w: int(format(a, f"0{w}b")[::-1], 2))
        op(group, f"bfi.b{w}", t, [t, t, "u32", "u32"], lambda f, a, p, l, w=w: insert_field(f, a, p, l, w))
    m = ones(32)
    clamp = lambda v: max(-(1 << 31), min((1 << 31) - 1, v)) & m
    op(group, "add.sat.s32", "s32", ["s32", "s32"], lambda a, b: clamp(signed(a, 32) + signed(b, 32)))
    op(group, "sub.sat.s32", "s32", ["s32", "s32"], lambda a, b: clamp(signed(a, 32) - signed(b, 32)))
    for k in "su":
        low = (lambda v: signed(v & ones(24), 24)) if k == "s" else (lambda v: v & ones(24))
        op(group, f"mul24.lo.{k}32", f"{k}32", [f"{k}32"] * 2, lambda a, b, low=low: low(a) * low(b) & m)
        op(group, f"mul24.hi.{k}32", f"{k}32", [f"{k}32"] * 2, lambda a, b, low=low: low(a) * low(b) >> 16 & m)
        op(group, f"mad24.lo.{k}32", f"{k}32", [f"{k}32"] * 3, lambda a, b, c, low=low: low(a) * low(b) + c & m)
    for mode, amount in (("clamp", lambda c: min(c, 32)), ("wrap", lambda c: c & 31)):
        op(group, f"shf.l.{mode}.b32", "u32", ["u32"] * 3, lambda a, b, c, amount=amount: (b << 32 | a) << amount(c) >> 32 & m)
        op(group, f"shf.r.{mode}.b32", "u32", ["u32"] * 3, lambda a, b, c, amount=amount: (b << 32 | a) >> amount(c) & m)
    for table in (0x00, 0x01, 0x1E, 0x2D, 0x80, 0x96, 0xCA, 0xE8, 0xF8, 0xFE):
        def lop3(a, b, c, table=table):
            return sum((table >> ((a >> i & 1) * 4 + (b >> i & 1) * 2 + (c >> i & 1)) & 1) << i for i in range(32))
        op(group, f"lop3.b32 {{d}}, {{0}}, {{1}}, {{2}}, {table}", "u32", ["u32"] * 3, lop3)
    # prmt: byte k of the result is byte `select(k)` of {b, a}; bit 3 of a default-mode selector replicates the sign.
    def permute(select, replicate):
        def result(a, b, c):
            joined, r = b << 32 | a, 0
            for k in range(4):
                s = select(k, c)
                byte = joined >> 8 * (s & 7) & 255
                r |= ((255 if byte & 128 else 0) if replicate and s & 8 else byte) << 8 * k
            return r
        return result
    op(group, "prmt.b32", "u32", ["u32"] * 3, permute(lambda k, c: c >> 4 * k & 15, True))
    table = {"f4e": ["3210", "4321", "5432", "6543"], "b4e": ["5670", "6701", "7012", "0123"], "rc8": ["0000", "1111", "2222", "3333"],
             "ecl": ["3210", "3211", "3222", "3333"], "ecr": ["0000", "1110", "2210", "3210"], "rc16": ["1010", "3232", "1010", "3232"]}
    for mode, rows in table.items():   # as printed in the manual: which byte becomes d.b3, d.b2, d.b1, d.b0
        op(group, f"prmt.b32.{mode}", "u32", ["u32"] * 3, permute(lambda k, c, rows=rows: int(rows[c & 3][3 - k]), False))
    for x in "su":
        for y in "su":
            def dot(a, b, c, x=x, y=y):
                part = lambda v, i, k: signed(v >> 8 * i & 255, 8) if k == "s" else v >> 8 * i & 255
                return sum(part(a, i, x) * part(b, i, y) for i in range(4)) + c & m
            op(group, f"dp4a.{x}32.{y}32", "s32" if "s" in x + y else "u32", ["u32"] * 3, dot)
    for mode in ("clamp", "wrap"):
        reduce = (lambda v: v & 31) if mode == "wrap" else (lambda v: v)
        op(group, f"bmsk.{mode}.b32", "u32", ["u32"] * 2, lambda a, b, reduce=reduce: (ones(min(reduce(b), 32)) << min(reduce(a), 32)) & m)
        for k in "su":
            def extend(a, n, reduce=reduce, k=k):
                n = reduce(n)
                if n >= 32:
                    return a
                low = a & ones(n)
                return (signed(low, n) if k == "s" and n else low) & m
            op(group, f"szext.{mode}.{k}32", f"{k}32", [f"{k}32", "u32"], extend)
    def nth_set(mask, base, offset):
        n = signed(offset, 32)
        if base > 31:
            return m
        if n == 0:
            return base if mask >> base & 1 else m
        found = [i for i in (range(base, 32) if n > 0 else range(base, -1, -1)) if mask >> i & 1]
        return found[abs(n) - 1] if abs(n) <= len(found) else m
    op(group, "fns.b32 {d}, {0}, {1}, {2}", "u32", ["u32", "u32", "s32"], nth_set, ("vector",))


def rounded(fmt, v, rounding="rn", flush=False, sat=False):
    """The bits that an instruction returns for the exact value v."""
    if sat:
        v = exact.saturate(v)
    bits = fmt.encode(v, rounding)
    if not flush:
        return bits
    if not isinstance(v, exact.Special) and abs(v) < fmt.smallest_normal and fmt.flush(fmt.decode(bits)) == fmt.decode(bits):
        # Tiny before rounding, normal after it: the manual does not say which of the two counts.
        return (bits, fmt.encode(exact.zero(negative(v))))
    return fmt.encode(fmt.flush(fmt.decode(bits)))


def float_arithmetic(t, roundings=ROUNDINGS):
    fmt = FLOATS[t]
    for flush in ((False, True) if t == "f32" else (False,)):
        z = ".ftz" if flush else ""
        def D(bits, flush=flush):
            v = fmt.decode(bits)
            return fmt.flush(v) if flush else v
        group = f"float.{t}"
        for r in roundings:
            R = lambda v, r=r, flush=flush: rounded(fmt, v, r, flush)
            suffix = f".{r}{z}.{t}"
            op(group, "add" + suffix, t, [t, t], lambda a, b, R=R, D=D, r=r: R(exact.add(D(a), D(b), r)))
            op(group, "sub" + suffix, t, [t, t], lambda a, b, R=R, D=D, r=r: R(exact.add(D(a), exact.negated(D(b)) if not is_nan(D(b)) else NAN, r)))
            op(group, "mul" + suffix, t, [t, t], lambda a, b, R=R, D=D: R(exact.mul(D(a), D(b))))
            op(group, "fma" + suffix, t, [t, t, t], lambda a, b, c, R=R, D=D, r=r: R(exact.fma(D(a), D(b), D(c), r)))
            if width(t) < 32:
                continue
            op(group, "div" + suffix, t, [t, t], lambda a, b, R=R, D=D: R(exact.div(D(a), D(b))))
            op(group, "sqrt" + suffix, t, [t], lambda a, R=R, D=D: R(exact.sqrt(D(a))))
            op(group, "rcp" + suffix, t, [t], lambda a, R=R, D=D: R(exact.div(Fraction(1), D(a))))
        op(group, f"min{z}.{t}", t, [t, t], lambda a, b, D=D: fmt.encode(exact.minimum(D(a), D(b))))
        op(group, f"max{z}.{t}", t, [t, t], lambda a, b, D=D: fmt.encode(exact.minimum(D(a), D(b), larger=True)))
        # Sign operations: the result for a NaN is some NaN.
        sign = 1 << (fmt.bits - 1)
        op(group, f"abs{z}.{t}", t, [t], lambda a, D=D: fmt.encode(D(a)) & ~sign)
        op(group, f"neg{z}.{t}", t, [t], lambda a, D=D: fmt.nan if is_nan(D(a)) else fmt.encode(exact.negated(D(a))))
        for name in "eq ne lt le gt ge equ neu ltu leu gtu geu num nan".split():
            holds = lambda a, b, name=name, D=D: float_relation(name, D(a), D(b))
            op("compare", f"setp.{name}{z}.{t} %p1, {{0}}, {{1}}; selp.b32 {{d}}, 1, 0, %p1", "u32", [t, t], lambda a, b, holds=holds: int(holds(a, b)))
            if t != "f16":
                op("compare", f"set.{name}{z}.f32.{t}", "f32", [t, t], lambda a, b, holds=holds: 0x3F800000 if holds(a, b) else 0)
        op("compare", f"setp.lt.or{z}.{t} %p1|%p2, {{0}}, {{1}}, %p3; selp.b32 {{d}}, 1, 0, %p1; selp.b32 %r11, 2, 0, %p2; add.u32 {{d}}, {{d}}, %r11", "u32",
           [t, t], lambda a, b, D=D: 1 if float_relation("lt", D(a), D(b)) else 2)   # %p3 is false
    if t == "f16":
        return
    op(f"float.{t}", f"copysign.{t}", t, [t, t], lambda a, b: a & 1 << (fmt.bits - 1) | b & ones(fmt.bits - 1))
    classes = {"finite": lambda v: not is_nan(v) and not is_inf(v), "infinite": is_inf, "number": lambda v: not is_nan(v), "notanumber": is_nan,
               "normal": lambda v: not isinstance(v, exact.Special) and abs(v) >= fmt.smallest_normal,
               "subnormal": lambda v: not isinstance(v, exact.Special) and abs(v) < fmt.smallest_normal}
    for name, holds in classes.items():
        op(f"float.{t}", f"testp.{name}.{t} %p1, {{0}}; selp.b32 {{d}}, 1, 0, %p1", "u32", [t], lambda a, holds=holds: int(holds(fmt.decode(a))))
    op(f"float.{t}", f"add.rn.sat.{t}" if t == "f32" else f"add.rn.{t}", t, [t, t],
       lambda a, b: rounded(fmt, exact.add(fmt.decode(a), fmt.decode(b), "rn"), sat=t == "f32"))
    if t == "f32":
        op("float.f32", "fma.rn.sat.f32", t, [t] * 3, lambda a, b, c: rounded(fmt, exact.fma(*map(fmt.decode, (a, b, c)), "rn"), sat=True))
        op("float.f32", "mad.rn.f32", t, [t] * 3, lambda a, b, c: rounded(fmt, exact.fma(*map(fmt.decode, (a, b, c)), "rn")))


def float_relation(name, x, y):
    unordered = is_nan(x) or is_nan(y)
    if name in ("num", "nan"):
        return unordered == (name == "nan")
    if unordered:
        return len(name) == 3
    return INTEGER_RELATIONS[name[:2]](exact.order(x), exact.order(y))


def float_to_integer(t, target, mode, flush):
    fmt, w = FLOATS[t], width(target)
    low, high = (-(1 << (w - 1)), (1 << (w - 1)) - 1) if target[0] == "s" else (0, ones(w))
    def result(bits):
        v = fmt.decode(bits)
        if flush:
            v = fmt.flush(v)
        if is_nan(v):
            return 0 if fmt.bits != 64 and w != 64 else 1 << (w - 1)
        if is_inf(v):
            return (low if v.negative else high) & ones(w)
        return max(low, min(high, exact.round_integer(exact.rational(v), mode))) & ones(w)
    return result


def conversions():
    group = "convert"
    integers = [f"{k}{w}" for w in (8, 16, 32, 64) for k in "su"]
    for t in ("f16", "f32", "f64"):
        fmt = FLOATS[t]
        for r in ROUNDINGS:
            for target in integers:
                if t == "f16" and (r != "rz" or width(target) == 8):
                    continue
                for flush in ((False, True) if t == "f32" else (False,)):
                    op(group, f"cvt.{r}i{'.ftz' if flush else ''}.{target}.{t}", target, [t], float_to_integer(t, target, r, flush))
            for source in integers:
                if width(source) > 8 or t == "f32":
                    op(group, f"cvt.{r}.{t}.{source}", t, [source], lambda a, n=number(source), fmt=fmt, r=r: fmt.encode(exact.Fraction(n(a)) if n(a) else exact.zero(), r))
            if t != "f16":
                def integral(a, r=r, fmt=fmt):
                    v = fmt.decode(a)
                    if isinstance(v, exact.Special):
                        return fmt.encode(v)
                    return fmt.encode(Fraction(exact.round_integer(v, r)) or exact.zero(v < 0))
                op(group, f"cvt.{r}i.{t}.{t}", t, [t], integral)
        op(group, f"cvt.sat.{t}.{t}", t, [t], lambda a, fmt=fmt: rounded(fmt, fmt.decode(a), sat=True))
    for r in ROUNDINGS:
        for source, target in (("f64", "f32"), ("f32", "f16"), ("f64", "f16")):
            op(group, f"cvt.{r}.{target}.{source}", target, [source], lambda a, s=FLOATS[source], d=FLOATS[target], r=r: d.encode(s.decode(a), r))
        op(group, f"cvt.{r}.ftz.f32.f64", "f32", ["f64"], lambda a, r=r: rounded(F32, F64.decode(a), r, flush=True))
        op(group, f"cvt.{r}.ftz.f16.f32", "f16", ["f32"], lambda a, r=r: F16.encode(F32.flush(F32.decode(a)), r))
    for source, target in (("f32", "f64"), ("f16", "f32"), ("f16", "f64")):
        op(group, f"cvt.{target}.{source}", target, [source], lambda a, s=FLOATS[source], d=FLOATS[target]: d.encode(s.decode(a)))
    for source in integers:
        for target in integers:
            if source == target:
                continue
            w, n = width(target), number(source)
            low, high = (-(1 << (w - 1)), (1 << (w - 1)) - 1) if target[0] == "s" else (0, ones(w))
            op(group, f"cvt.{target}.{source}", target, [source], lambda a, n=n, w=w: n(a) & ones(w))
            op(group, f"cvt.sat.{target}.{source}", target, [source], lambda a, n=n, w=w, low=low, high=high: max(low, min(high, n(a))) & ones(w))


def memory_and_control():
    group = "memory"
    for source in ("s8", "u8", "s16", "u16", "s32", "u32"):
        for target in ("s32", "u32", "s64", "u64"):
            if width(target) >= width(source):
                op(group, f"ld.global.{source} {{d}}, [{{a0}}]", target, [source], lambda a, n=number(source), w=width(target): n(a) & ones(w))
    for w in (8, 16, 32, 64):
        t = f"u{w}"
        for space in ("shared", "local"):
            at = "%d11" if space == "shared" else "%SPL"
            op(group, f"st.{space}.b{w} [{at}], {{0}}; ld.{space}.b{w} {{d}}, [{at}]", t, [t], lambda a: a, ("vector",))
    # Guarded instructions keep the old value of the destination where the guard is false.
    op("control", "mov.b32 {d}, {1}; setp.lt.s32 %p1, {0}, 0; @%p1 add.s32 {d}, {0}, {1}", "u32", ["s32", "u32"],
       lambda a, b: a + b & ones(32) if a >> 31 else b)
    op("control", "mov.b32 {d}, {1}; setp.lt.s32 %p1, {0}, 0; @!%p1 mul.lo.s32 {d}, {0}, {1}", "u32", ["s32", "u32"],
       lambda a, b: b if a >> 31 else a * b & ones(32))
    op("control", "slct.b32.s32 {d}, {0}, {1}, {2}", "u32", ["u32", "u32", "s32"], lambda a, b, c: b if c >> 31 else a)
    def slct(a, b, c):
        v = F32.decode(c)
        return b if is_nan(v) or (negative(v) and not is_zero(v)) else a
    op("control", "slct.b32.f32 {d}, {0}, {1}, {2}", "u32", ["u32", "u32", "f32"], slct)


def atomics():
    """Every thread has a word of its own; the result is checked through memory, and the returned old value separately."""
    group = "atomic"
    def both(name, t, operands, update):
        if t[0] == "b":
            t, suffix = "u" + t[1:], t
        else:
            suffix = t
        w = width(t)
        store = f"st.global.b{w} [{{out}}], {{0}}; "
        arguments = ", ".join(f"{{{k}}}" for k in range(1, operands + 1))
        sources = [t] * (operands + 1)
        op(group, store + f"atom.global.{name}.{suffix} {{d}}, [{{out}}], {arguments}", t, sources, lambda old, *x: old, ("vector",))
        op(group, store + f"atom.global.{name}.{suffix} {{d}}, [{{out}}], {arguments}; ld.global.b{w} {{d}}, [{{out}}]", t, sources, update, ("vector",))
        if name not in ("exch", "cas"):
            op(group, store + f"red.global.{name}.{suffix} [{{out}}], {arguments}; ld.global.b{w} {{d}}, [{{out}}]", t, sources, update, ("vector",))
    for w in (32, 64):
        m = ones(w)
        for k in "su":
            n = number(f"{k}{w}")
            both("add", f"{k}{w}", 1, lambda a, x, m=m: a + x & m)
            both("min", f"{k}{w}", 1, lambda a, x, n=n: min(a, x, key=n))
            both("max", f"{k}{w}", 1, lambda a, x, n=n: max(a, x, key=n))
        both("and", f"b{w}", 1, lambda a, x: a & x)
        both("or", f"b{w}", 1, lambda a, x: a | x)
        both("xor", f"b{w}", 1, lambda a, x: a ^ x)
        both("exch", f"b{w}", 1, lambda a, x: x)
        both("cas", f"b{w}", 2, lambda a, x, y: y if a == x else a)
        both("add", f"f{w}", 1, lambda a, x, f=FLOATS[f"f{w}"]: f.encode(exact.add(f.decode(a), f.decode(x), "rn")))
    both("inc", "u32", 1, lambda a, x: 0 if a >= x else a + 1)
    both("dec", "u32", 1, lambda a, x: x if a == 0 or a > x else a - 1)


def approximations():
    """Bounds from the PTX manual, plus half a unit in the last place for rounding the exact value itself."""
    ulp = 2.0 ** -23
    unary = lambda f, **near: lambda a: approximate(f, F32.decode(a), near)
    group = "approx"
    for z in ("", ".ftz"):
        flush = z == ".ftz"
        near = lambda **k: dict(k, flush=flush)
        op(group, f"rcp.approx{z}.f32", "f32", ["f32"], unary(lambda x: 1 / x, **near(relative=1.01 * ulp, tiny_is_zero=True)))
        op(group, f"sqrt.approx{z}.f32", "f32", ["f32"], unary(math.sqrt, **near(relative=1.5 * ulp)))
        op(group, f"rsqrt.approx{z}.f32", "f32", ["f32"], unary(lambda x: 1 / math.sqrt(x), **near(relative=2 ** -22.9 + ulp / 2)))
        op(group, f"ex2.approx{z}.f32", "f32", ["f32"], unary(lambda x: 2.0 ** x if x < 1000 else math.inf, **near(relative=2.5 * ulp)))
        op(group, f"lg2.approx{z}.f32", "f32", ["f32"], unary(math.log2, **near(relative=1.5 * 2 ** -22, absolute=1.5 * 2 ** -22)))
        op(group, f"sin.approx{z}.f32", "f32", ["angle"], unary(math.sin, **near(relative=0, absolute=2 ** -20.5 + ulp / 2)))
        op(group, f"cos.approx{z}.f32", "f32", ["angle"], unary(math.cos, **near(relative=0, absolute=2 ** -20.4 + ulp / 2)))
    op(group, "tanh.approx.f32", "f32", ["f32"], unary(math.tanh, relative=2 ** -11 + ulp, flush=False))
    for name in ("div.full", "div.approx"):
        def quotient(a, b, name=name):
            x, y = F32.decode(a), F32.decode(b)
            if name == "div.approx" and not is_nan(y) and not isinstance(y, exact.Special) and not F32.smallest_normal <= abs(y) <= Fraction(2) ** 126:
                return None    # a zero or a NaN on some GPUs, good answers elsewhere
            v = exact.div(x, y)
            if isinstance(v, exact.Special):
                return F32.encode(v)
            return near_value(v, relative=2.01 * ulp)
        op(group, name + ".f32", "f32", ["f32", "f32"], quotient)


def near_value(v, relative, absolute=0.0):
    if abs(v) >= Fraction(2) ** 128 * (1 - Fraction(1, 1 << 22)):
        return Near(math.copysign(math.inf, v), relative, absolute)
    return Near(float(v), relative, absolute, subnormal_is_zero=True)


def approximate(f, v, near):
    near = dict(near)
    flush = near.pop("flush", False)
    near.pop("tiny_is_zero", None)
    if is_nan(v):
        return F32.nan
    if flush:
        v = F32.flush(v)
    x = float(exact.order(v)) if not is_inf(v) else math.copysign(math.inf, -v.negative or 1)
    if is_zero(v) and v.negative:
        x = -0.0
    try:
        y = f(x)
    except ZeroDivisionError:
        y = math.copysign(math.inf, x)
    except ValueError:      # log2(0) is an infinity, the root of a negative number is none
        y = -math.inf if x == 0 else math.nan
    except OverflowError:
        y = math.inf
    if math.isnan(y):
        return F32.nan
    if not math.isinf(y) and abs(y) >= 2.0 ** 128 * (1 - 2.0 ** -22):
        y = math.copysign(math.inf, y)
    return Near(y, subnormal_is_zero=True, **near)


def build_table():
    for w in (16, 32, 64):
        for k in "su":
            integer_arithmetic(w, k)
    bit_operations()
    carry_chains()
    float_arithmetic("f32")
    float_arithmetic("f64")
    float_arithmetic("f16", ("rn",))
    conversions()
    memory_and_control()
    atomics()
    approximations()
    warp_table.warp_operations(op)
    warp_table.block_operations(op)


# ---- operands --------------------------------------------------------------------------------------------------------------------------------------

SPECIAL_FLOATS = {
    "f16": [0, 0x8000, 0x3C00, 0xBC00, 0x7C00, 0xFC00, 0x7E00, 1, 0x03FF, 0x0400, 0x7BFF, 0xFBFF, 0x3800, 0x4200, 0x5640, 0x3BFF],
    "f32": [0, 0x80000000, 0x3F800000, 0xBF800000, 0x7F800000, 0xFF800000, 0x7FC00000, 1, 0x80000001, 0x007FFFFF, 0x807FFFFF, 0x00800000, 0x00800001, 0x7F7FFFFF,
            0xFF7FFFFF, 0x4F000000, 0xCF000000, 0x4F800000, 0x5F000000, 0xDF000000, 0x5F800000, 0x3F000000, 0xBF000000, 0x3FC00000, 0x40200000, 0x3EFFFFFF,
            0x4B000001, 0x4B7FFFFF, 0x33800000, 0x34000000, 0x477FE000, 0x477FF000, 0x47800000, 0x387FC000, 0x33000000, 0x33000001, 0x437F0000, 0x43800000,
            0x4EFFFFFF, 0xCF000001, 0x3F7FFFFF, 0x3F800001, 0x20000000, 0x1F800000, 0x5F7FFFFF],
    "f64": [0, 1 << 63, 0x3FF0000000000000, 0xBFF0000000000000, 0x7FF0000000000000, 0xFFF0000000000000, 0x7FF8000000000000, 1, 0x8000000000000001,
            0x000FFFFFFFFFFFFF, 0x0010000000000000, 0x7FEFFFFFFFFFFFFF, 0xFFEFFFFFFFFFFFFF, 0x41DFFFFFFFC00000, 0x41DFFFFFFFE00000, 0x41E0000000000000,
            0xC1E0000000000000, 0xC1E0000000200000, 0x41EFFFFFFFE00000, 0x41F0000000000000, 0x43DFFFFFFFFFFFFF, 0x43E0000000000000, 0xC3E0000000000000,
            0x43F0000000000000, 0x3FE0000000000000, 0x3FF8000000000000, 0x4004000000000000, 0x47EFFFFFE0000000, 0x47EFFFFFF0000000, 0x3810000000000000,
            0x380FFFFFFFFFFFFF, 0x36A0000000000000, 0x3690000000000000, 0x3690000000000001, 0x3FF0000010000000, 0x3FF0000030000000]}


def operand(t, rng):
    """Bits of a random operand of type t; more than half of them are special."""
    if t == "angle":
        return F32.encode(Fraction(rng.uniform(-6.283, 6.283)).limit_denominator(1 << 30) or exact.zero())
    special = rng.random() < .55
    w = width(t)
    if t in FLOATS:
        if special:
            return rng.choice(SPECIAL_FLOATS[t])
        bits = rng.getrandbits(w)
        if rng.random() < .5:    # near one, so that sums and products of two operands are interesting
            fmt = FLOATS[t]
            bits = bits & (1 << (w - 1) | ones(fmt.mantissa)) | (fmt.emax + rng.randint(-6, 6)) << fmt.mantissa
        return FLOATS[t].nan if FLOATS[t].is_nan(bits) else bits
    if special:
        top = 1 << (w - 1)
        return rng.choice([0, 1, 2, 3, 5, 7, 10, 31, 32, 33, 63, 64, 65, 127, 128, 255, 256, 0x7FFF, 0x8000, 0xFFFF, top, top - 1, top + 1, ones(w), ones(w) - 1]) & ones(w)
    return rng.getrandbits(w) >> rng.choice([0, 0, 0, w // 2, w - 6 if w > 8 else 2])


def literal(t, bits):
    if t == "f32" or t == "angle":
        return f"0f{bits:08X}"
    if t == "f64":
        return f"0d{bits:016X}"
    return str(number(t)(bits))


# ---- kernels ---------------------------------------------------------------------------------------------------------------------------------------

REGISTERS = {8: "%h", 16: "%h", 32: "%r", 64: "%d"}


def memory_type(t):
    return "f32" if t == "angle" else t


@dataclass
class Group:
    """Variants with the same source types, in one kernel on the same operands."""
    variants: list
    form: str
    operands: list = field(default_factory=list)   # per source, per thread

    def generate(self, rng):
        n = CASES[self.form]
        types = self.variants[0].sources
        self.operands = [[operand(t, rng) for _ in range(n)] for t in types]
        if self.form == "vector" and len(types) > 1 and types[0] == types[1] and types[0] in SPECIAL_FLOATS:
            corners = SPECIAL_FLOATS[types[0]][:8]   # every pair of zeros, ones, infinities, NaN and a subnormal
            for i in range(64):
                self.operands[0][i], self.operands[1][i] = corners[i % 8], corners[i // 8]
        if self.form in ("constant", "uniform"):
            self.operands[-1] = [self.operands[-1][0]] * n

    def only(self, variant):
        """The same operands for one of the variants."""
        g = copy.copy(self)
        g.variants = [variant]
        return g

    def ptx(self):
        types = [memory_type(t) for t in self.variants[0].sources]
        n, last = CASES[self.form], len(types) - 1
        body, names = [], []
        for k, t in enumerate(types):
            w = width(t)
            name = f"{REGISTERS[w]}{k + 1}"
            if self.form == "constant" and k == last:
                names.append(literal(t, self.operands[k][0]))
                continue
            names.append(name)
            body.append(f"ld.param.u64 %a{k + 1}, [ops_{k}];")
            if not (self.form == "uniform" and k == last):
                body.append(f"mad.lo.s64 %a{k + 1}, %a8, {w // 8}, %a{k + 1};")
            body.append(f"ld.global.b{w} {name}, [%a{k + 1}];")
        for i, v in enumerate(self.variants):
            w = width(v.dest)
            d = REGISTERS[w] + "8"
            body.append(f"ld.param.u64 %a7, [ops_{len(types) + i}];")
            body.append(f"mad.lo.s64 %a7, %a8, {w // 8}, %a7;")
            text = v.text if "{" in v.text else v.text + " {d}, " + ", ".join(f"{{{k}}}" for k in range(len(types)))
            body.append(text.format(*names, d=d, out="%a7", a0="%a1") + ";")
            body.append(f"st.global.b{w} [%a7], {d};")
        parameters = ", ".join(f".param .u64 ops_{k}" for k in range(len(types) + len(self.variants)))
        return "\n".join([
            ".version 7.0", ".target sm_80", ".address_size 64", f".shared .align 8 .b8 words[{8 * (n + 32)}];", f".visible .entry ops({parameters}) {{",
            ".local .align 8 .b8 slot[8];", ".reg .b64 %SPL;",
            ".reg .pred %p<4>;", ".reg .b16 %h<9>;", ".reg .b32 %r<17>;", ".reg .b64 %d<12>;", ".reg .b64 %a<9>;",
            "mov.u32 %r10, %tid.x;", "cvt.u64.u32 %a8, %r10;", "mov.u64 %SPL, slot;", "mov.u64 %d11, words;", "mad.lo.s64 %d11, %a8, 8, %d11;",
            "setp.gt.u32 %p3, %r10, 99999;", *body, "ret;", "}", ""])

    def spec(self):
        n, types = CASES[self.form], [memory_type(t) for t in self.variants[0].sources]
        lines = [f"bufhex in{k} " + b"".join(v.to_bytes(width(t) // 8, "little") for v in values).hex() for k, (t, values) in enumerate(zip(types, self.operands))]
        lines += [f"buf out{i} {n * width(v.dest) // 8} zero 0" for i, v in enumerate(self.variants)]
        lines += [f"arg buf in{k}" for k in range(len(types))] + [f"arg buf out{i}" for i in range(len(self.variants))]
        return "\n".join(lines) + f"\nlaunch ops 1 1 1 {n} 1 1\n"

    def result_ranges(self):
        """Where the results of each variant are in the dump."""
        n = CASES[self.form]
        at = sum(n * width(memory_type(t)) // 8 for t in self.variants[0].sources)
        for v in self.variants:
            size = n * width(v.dest) // 8
            yield at, at + size
            at += size

    def check(self, dump):
        """Yields (variant, message) for each variant with a wrong result."""
        for v, (at, _) in zip(self.variants, self.result_ranges()):
            size = width(v.dest) // 8
            for i in range(CASES[self.form]):
                got = int.from_bytes(dump[at + i * size:at + (i + 1) * size], "little")
                inputs = [values[i] for values in self.operands]
                want = v.result(*inputs)
                if not acceptable(got, want, v.dest):
                    yield v, f"{v.text} ({self.form}): {', '.join(hex(x) for x in inputs)} -> {got:#x}, should be {show(want)}"
                    break


class CrowdGroup(Group):
    """Operations between the threads of a warp or of a block, see warp_table.py."""

    def __init__(self, variants, form):
        self.scope = 32 if variants[0].group == "warp" else CASES[form]
        every_lane = lambda text, _: text.replace("{mask}", str(warp_table.ALL))
        with_mask = warp_table.split if form == "split" else every_lane
        super().__init__([dataclasses.replace(v, text=with_mask(v.text, i)) for i, v in enumerate(variants)], form)

    def taking_part(self, thread):
        """Positions in the warp or block of all threads that run the operation together with this one."""
        first, me = thread - thread % self.scope, thread % self.scope
        return [k for k in range(min(self.scope, CASES[self.form] - first)) if self.form == "whole" or k % 2 == me % 2]

    def generate(self, rng):
        types = self.variants[0].sources
        self.operands = [warp_table.column(t, CASES[self.form], self.scope, rng) for t in types]
        if "clamp32" in types:
            warp_table.keep_to(self.taking_part, self.operands, types[1], rng)

    def check(self, dump):
        n = CASES[self.form]
        for v, (at, _) in zip(self.variants, self.result_ranges()):
            size = width(v.dest) // 8
            for i in range(n):
                first = i - i % self.scope
                want = v.result(i - first, [values[first:first + self.scope] for values in self.operands], self.taking_part(i))
                got = int.from_bytes(dump[at + i * size:at + (i + 1) * size], "little")
                if not acceptable(got, want, v.dest):
                    yield v, f"{v.text} ({self.form}), thread {i}: {got:#x}, should be {show(want)}"
                    break


def show(want):
    return " or ".join(map(hex, want)) if isinstance(want, tuple) else hex(want) if isinstance(want, int) else str(want)


def acceptable(got, want, t):
    if want is None:
        return True
    if isinstance(want, tuple):
        return any(acceptable(got, w, t) for w in want)
    if isinstance(want, Near):
        return near_enough(got, want)
    fmt = FLOATS.get(t)
    return got == want or (fmt is not None and fmt.is_nan(got) and fmt.is_nan(want))


def near_enough(got, want):
    v = F32.decode(got)
    if is_nan(v):
        return False
    if is_inf(v) or math.isinf(want.value):
        largest = 2.0 ** 128 * (1 - 2.0 ** -21)
        x = math.copysign(math.inf, -1 if negative(v) else 1) if is_inf(v) else float(exact.rational(v))
        return x == want.value or (abs(x) >= largest and abs(want.value) >= largest and (x < 0) == (want.value < 0))
    x = float(exact.rational(v))
    if want.subnormal_is_zero and abs(want.value) < 2.0 ** -126 * 1.001 and abs(x) <= 2.0 ** -126 * 1.001:
        return abs(x - want.value) <= max(want.relative * 2.0 ** -126, 2.0 ** -148) or x == 0
    return abs(x - want.value) <= max(want.relative * abs(want.value), want.absolute)


def groups(pattern=None, sample=1.0, seed=1):
    if not TABLE:
        build_table()
    rng = random.Random(seed)
    by_types = {}
    for v in TABLE:
        if pattern and not re.search(pattern, f"{v.group} {v.text}"):
            continue
        for form in v.forms:
            if rng.random() < sample:
                by_types.setdefault((tuple(v.sources), form, v.group), []).append(v)
    result = []
    for (_, form, _), variants in by_types.items():
        crowd = variants[0].group in ("warp", "block")
        for i in range(0, len(variants), PER_KERNEL):
            for _ in range(4 if crowd else 1):     # what matters there is who has what: more than one choice
                g = (CrowdGroup if crowd else Group)(variants[i:i + PER_KERNEL], form)
                g.generate(rng)
                result.append(g)
    return result


# ---- running -----------------------------------------------------------------------------------------------------------------------------------------

@dataclass
class Report:
    checked: int = 0
    wrong: list = field(default_factory=list)
    refused: list = field(default_factory=list)   # variants that the program under test did not run, with its message
    not_implemented: int = 0                      # the engine is a stub


def write(some_groups, work, tag):
    """The PTX and the specification of each group, as files."""
    items = []
    for i, g in enumerate(some_groups):
        ptx, spec = work / f"{tag}.{i}.ptx", work / f"{tag}.{i}.spec"
        ptx.write_text(g.ptx())
        spec.write_text(g.spec())
        items.append((ptx, spec))
    return items


def run(command, all_groups, work, env=None, tag="ops"):
    """Runs the groups. A group that fails as a whole is run again, one variant at a time, to find out which one it is."""
    from toolchain import OK, SKIPPED, run_batch
    report = Report()

    def attempt(batch, tag):
        return run_batch(command, write(batch, work, tag), work, tag, env)

    again = []
    for g, o in zip(all_groups, attempt(all_groups, tag)):
        if o.code == OK:
            report.checked += len(g.variants)
            report.wrong += [m for _, m in g.check(o.dumps[0])]
        elif o.code == SKIPPED:
            report.not_implemented += len(g.variants)
        else:
            again += [g.only(v) for v in g.variants]
    if again:
        for g, o in zip(again, attempt(again, tag + ".single")):
            if o.code == OK:
                report.checked += 1
                report.wrong += [m for _, m in g.check(o.dumps[0])]
            else:
                report.refused.append((g.variants[0], f"{g.variants[0].text} ({g.form}): exit code {o.code}: {o.message[:200]}"))
    return report


def main():
    import tempfile
    from pathlib import Path

    import configs
    import differential
    from toolchain import GWREF
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--engine", action="store_true", help="check the engine instead of gwref")
    p.add_argument("--config", default="default", help="configurations of the engine, see configs.py")
    p.add_argument("--group", help="only variants whose group and text match this regular expression")
    p.add_argument("--sample", type=float, default=1.0, help="fraction of the variants, chosen by the seed")
    p.add_argument("--seed", type=int, default=1)
    p.add_argument("--list", action="store_true")
    a = p.parse_args()
    chosen = groups(a.group, a.sample, a.seed)
    if a.list:
        print("\n".join(sorted({f"{v.group}\t{v.text}" for g in chosen for v in g.variants})))
        return 0
    failed, ran = False, False
    for c in configs.select(a.config) if a.engine else [None]:
        with tempfile.TemporaryDirectory(prefix="gwops-") as d:
            command = differential.engine_command(c) if c else [GWREF]
            r = run(command, chosen, Path(d), env=configs.environment(c) if c else None)
        print(f"{c.name if c else 'gwref'}: {r.checked} variants, {len(r.wrong)} wrong, {len(r.refused)} refused, {r.not_implemented} not implemented")
        for m in r.wrong[:40]:
            print("  wrong    ", m)
        for _, m in r.refused[:40]:
            print("  refused  ", m)
        failed |= bool(r.wrong or r.refused)
        ran |= bool(r.checked)
    return 1 if failed else 0 if ran else 77


if __name__ == "__main__":
    sys.exit(main())
