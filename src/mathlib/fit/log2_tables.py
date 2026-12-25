"""Tables of log2f, see device/tables_f32.h. Needs mpmath. Run: python3 log2_tables.py"""
import struct

from mpmath import log, mp, mpf, nint

mp.prec = 200
RECIPROCAL = [1, 29 / 32, 7 / 8, 13 / 16, 25 / 32, 3 / 4, 23 / 32, 11 / 16, 21 / 16, 5 / 4, 19 / 16, 19 / 16, 9 / 8, 17 / 16, 17 / 16, 1]


def to_float(x):
    return struct.unpack("f", struct.pack("f", float(x)))[0]


high = [nint(-log(mpf(c), 2) * 2**15) / 2**15 for c in RECIPROCAL]
low = [to_float(-log(mpf(c), 2) - h) for c, h in zip(RECIPROCAL, high)]
for name, row in ("kLog2Reciprocal", RECIPROCAL), ("kLog2High", high), ("kLog2Low", low):
    print(f"inline constexpr float {name}[16] = {{\n    " + ", ".join(float(v).hex() + "f" for v in row) + ",\n};")
