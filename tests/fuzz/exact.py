"""IEEE 754 arithmetic in exact rationals: the first of the four legs. It uses no floating-point hardware and shares nothing with the oracle.

A decoded value is a Fraction (never zero), or a Special: NAN, an infinity or a zero, the latter two with a sign.
"""
import math
from dataclasses import dataclass
from fractions import Fraction

ROUNDINGS = ("rn", "rz", "rm", "rp")


@dataclass(frozen=True)
class Special:
    kind: str          # nan inf zero
    negative: bool = False


NAN = Special("nan")


def inf(negative=False):
    return Special("inf", bool(negative))


def zero(negative=False):
    return Special("zero", bool(negative))


def is_nan(v):
    return v == NAN


def is_inf(v):
    return isinstance(v, Special) and v.kind == "inf"


def is_zero(v):
    return isinstance(v, Special) and v.kind == "zero"


def negative(v):
    return v.negative if isinstance(v, Special) else v < 0


def rational(v):
    """The value of a finite number."""
    return Fraction(0) if is_zero(v) else v


def order(v):
    """A key that sorts numbers and infinities; -0 equals +0."""
    return (-1 if v.negative else 1) * Fraction(2) ** 5000 if is_inf(v) else rational(v)


def negated(v):
    return Special(v.kind, not v.negative) if isinstance(v, Special) else -v


def floor_log2(x):
    e = x.numerator.bit_length() - x.denominator.bit_length()
    return e - 1 if x < Fraction(2) ** e else e


def round_integer(x, mode):
    """Rounds a Fraction to an int. mode: rn rz rm rp."""
    f = math.floor(x)
    rest = x - f
    up = {"rn": rest > Fraction(1, 2) or (rest == Fraction(1, 2) and f & 1), "rz": x < 0 and rest > 0, "rm": False, "rp": rest > 0}[mode]
    return f + bool(up)


@dataclass(frozen=True)
class Format:
    bits: int
    mantissa: int      # stored bits
    emin: int          # exponent of the smallest normal number
    emax: int

    @property
    def smallest_normal(self):
        return Fraction(2) ** self.emin

    @property
    def infinity(self):
        return ((1 << (self.bits - 1 - self.mantissa)) - 1) << self.mantissa

    @property
    def nan(self):
        return self.infinity | 1 << (self.mantissa - 1)

    def is_nan(self, bits):
        return bits & ((1 << (self.bits - 1)) - 1) > self.infinity

    def decode(self, bits):
        sign = bool(bits >> (self.bits - 1))
        magnitude = bits & ((1 << (self.bits - 1)) - 1)
        if magnitude > self.infinity:
            return NAN
        if magnitude == self.infinity:
            return inf(sign)
        if magnitude == 0:
            return zero(sign)
        exponent, fraction = magnitude >> self.mantissa, magnitude & ((1 << self.mantissa) - 1)
        if exponent:
            fraction |= 1 << self.mantissa
        value = Fraction(fraction) * Fraction(2) ** (max(exponent, 1) - 1 + self.emin - self.mantissa)
        return -value if sign else value

    def encode(self, v, rounding="rn"):
        if is_nan(v):
            return self.nan
        sign = negative(v) << (self.bits - 1)
        if isinstance(v, Special):
            return sign | (self.infinity if v.kind == "inf" else 0)
        magnitude = abs(v)
        toward = rounding if v > 0 else {"rm": "rp", "rp": "rm"}.get(rounding, rounding)   # direction for the magnitude
        quantum = Fraction(2) ** (max(floor_log2(magnitude), self.emin) - self.mantissa)
        n = round_integer(magnitude / quantum, toward)
        rounded = n * quantum
        if rounded >= Fraction(2) ** (self.emax + 1):
            return sign | (self.infinity if toward in ("rn", "rp") else self.infinity - 1)
        if n == 0:
            return sign
        # Consecutive floats have consecutive encodings, so the biased exponent and the mantissa can simply be added.
        e = max(floor_log2(rounded), self.emin)
        return sign | (((e - self.emin) << self.mantissa) + int(rounded / Fraction(2) ** (e - self.mantissa)))

    def flush(self, v):
        return zero(v < 0) if not isinstance(v, Special) and abs(v) < self.smallest_normal else v


F16 = Format(16, 10, -14, 15)
BF16 = Format(16, 7, -126, 127)
F32 = Format(32, 23, -126, 127)
F64 = Format(64, 52, -1022, 1023)


# ---- operations on decoded values: the exact result, still unrounded --------------------------------------------------------------------------------

def add(x, y, rounding):
    if is_nan(x) or is_nan(y) or (is_inf(x) and is_inf(y) and negative(x) != negative(y)):
        return NAN
    if is_inf(x) or is_inf(y):
        return x if is_inf(x) else y
    if is_zero(x) and is_zero(y) and negative(x) == negative(y):
        return x
    s = rational(x) + rational(y)
    return s if s else zero(rounding == "rm")


def mul(x, y):
    sign = negative(x) != negative(y)
    if is_nan(x) or is_nan(y) or (is_inf(x) and is_zero(y)) or (is_zero(x) and is_inf(y)):
        return NAN
    if is_inf(x) or is_inf(y):
        return inf(sign)
    p = rational(x) * rational(y)
    return p if p else zero(sign)


def div(x, y):
    sign = negative(x) != negative(y)
    if is_nan(x) or is_nan(y) or (is_inf(x) and is_inf(y)) or (is_zero(x) and is_zero(y)):
        return NAN
    if is_inf(x) or is_zero(y):
        return inf(sign)
    if is_inf(y) or is_zero(x):
        return zero(sign)
    return x / y


def fma(x, y, z, rounding):
    return add(mul(x, y), z, rounding)


def sqrt(x):
    """Exact for squares; otherwise a number close enough to the root that every rounding of every format sees the right side of it."""
    if is_nan(x) or (negative(x) and not is_zero(x)):
        return NAN
    if isinstance(x, Special):
        return x
    k = 700
    n = x * Fraction(4) ** k
    root = math.isqrt(n.numerator // n.denominator)
    if root * root != n:
        root, k = 2 * root + 1, k + 1      # a sticky bit far below any rounding position
    return Fraction(root) / Fraction(2) ** k


def minimum(x, y, larger=False):
    """The number if one operand is NaN; -0 is less than +0."""
    if is_nan(x) or is_nan(y):
        return y if is_nan(x) else x
    return (max if larger else min)(x, y, key=lambda v: (order(v), not negative(v)))


def saturate(v):
    """.sat: to [0, 1]; NaN and -0 become +0."""
    if is_nan(v) or negative(v) or is_zero(v):
        return zero()
    return Fraction(1) if is_inf(v) or v > 1 else v
