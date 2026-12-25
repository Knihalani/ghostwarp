"""Piecewise polynomials for functions that sollya cannot evaluate: error functions, their inverse, lgamma. Needs mpmath.

    python3 piecewise.py        tables of device/tables_tail_f32.h
    python3 piecewise.py f64    tables of device/tables_tail_f64.h


Prints C++ tables: one row per degree, one entry per segment, so that all coefficients of a segment are picked by one index. Chebyshev interpolation is within a factor
of two of the best polynomial, which the chosen degrees allow for.
"""
import sys
from mpmath import mp, mpf, cos, pi, matrix, lu_solve, erf, erfinv, erfc, exp, sqrt, expm1, log, loggamma

mp.prec = 240


def fit(f, low, high, degree):
    """Coefficients of the interpolant in (x - centre), and its relative error."""
    centre, half = (low + high) / 2, (high - low) / 2
    nodes = [half * cos(pi * (2 * k + 1) / (2 * degree + 2)) for k in range(degree + 1)]
    a = matrix(degree + 1, degree + 1)
    b = matrix(degree + 1, 1)
    for i, t in enumerate(nodes):
        b[i] = f(centre + t)
        for j in range(degree + 1):
            a[i, j] = t**j
    c = [mpf(float(x)) for x in lu_solve(a, b)]
    worst = mpf(0)
    for k in range(101):
        t = half * (mpf(k) / 50 - 1)
        exact = f(centre + t)
        worst = max(worst, abs(sum(c[j] * t**j for j in range(degree + 1)) / exact - 1))
    return c, worst


def inverse_erf_factor(s):
    """erfinv(x) / x where s = sqrt(-log(1 - x^2))."""
    w = s * s
    if w < mpf(10) ** -12:
        return sqrt(pi) / 2
    x = sqrt(-expm1(-w))
    q = exp(-w) / (1 + x)  # = 1 - x
    if q > mpf(2) ** -60:
        return erfinv(x) / x
    y = sqrt(-log(q * sqrt(pi) * s))
    for _ in range(12):
        y += (erfc(y) - q) * sqrt(pi) / 2 * exp(y * y)
    return y / x


def table(name, f, low, high, segments, degree):
    width = (mpf(high) - low) / segments
    rows = [fit(f, low + width * i, low + width * (i + 1), degree) for i in range(segments)]
    print(f"// {segments} segments of [{low}, {high}], relative error 2^{float(log(max(r[1] for r in rows), 2)):.1f}")
    print(f"inline constexpr double {name}[{degree + 1}][{segments}] = {{")
    for j in range(degree + 1):
        print("    {" + ", ".join(float(r[0][j]).hex() for r in rows) + "},")
    print("};")


def centred(name, f, low, high, degree):
    """One polynomial around the middle, its constant term apart."""
    c, error = fit(f, mpf(low), mpf(high), degree)[:2]
    print(f"// on [{low}, {high}] around the middle, relative error 2^{float(log(error, 2)):.1f}")
    print(f"inline constexpr double {name}D = {float(c[0]).hex()};")
    print(f"inline constexpr double {name}TailD[] = {{")
    for v in c[1:]:
        print(f"    {float(v).hex()},")
    print("};")


def scaled_erfc(t):
    """erfcx(x) / t where t = 1 / (1 + x / 2)."""
    x = 2 / t - 2
    if x > 60:  # asymptotic series
        total, term = mpf(1), mpf(1)
        for k in range(1, 30):
            term *= -(2 * k - 1) / (2 * x * x)
            total += term
        return total / (sqrt(pi) * x) / t
    return exp(x * x) * erfc(x) / t


def erf_factor(z):
    """erf(x) / x where z = x^2."""
    x = sqrt(z + mpf(2) ** -200)
    return erf(x) / x


if __name__ == "__main__":
    if sys.argv[1:] == ["f64"]:
        table("kErfcxPiecesD", scaled_erfc, mpf(2) ** -60, 1, 8, 12)
        centred("kErfCentre", erf_factor, 0, 1, 12)
        centred("kInverseErfFar", inverse_erf_factor, mpf(41) / 4, mpf(55) / 2, 11)
    else:
        table("kInverseErfD", inverse_erf_factor, 0, mpf(41) / 4, 8, 11)
        # lgamma(x) / ((x - 1) (x - 2)) on [0.5, 3]; the shift avoids 0 / 0 at the zeros
        shift = mpf(2) ** -100
        table("kLgammaD", lambda x: loggamma(x + shift).real / ((x + shift - 1) * (x + shift - 2)), mpf(1) / 2, 3, 8, 8)
