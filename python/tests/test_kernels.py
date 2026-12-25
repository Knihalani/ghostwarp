"""@gw.kernel against NumPy and against Python itself."""
import math
import unittest

import numpy as np

import ghostwarp as gw

BLOCK = 256
SCALE = np.float32(0.5)


@gw.kernel
def saxpy(a: gw.f32, x: gw.ptr(gw.f32), y: gw.ptr(gw.f32), n: gw.i32):
    i = gw.global_id(0)
    if i < n:
        y[i] = a * x[i] + y[i]


@gw.kernel(fma=False)
def stencil(old: gw.array(gw.f32, 2), new: gw.array(gw.f32, 2)):
    x, y = gw.global_id(0), gw.global_id(1)
    if x > 0 and y > 0 and x < old.shape[1] - 1 and y < old.shape[0] - 1:
        new[y, x] = 0.25 * (old[y - 1, x] + old[y + 1, x] + old[y, x - 1] + old[y, x + 1])
    else:
        new[y, x] = old[y, x]


@gw.kernel(fma=False)
def matmul(a: gw.array(gw.f64, 2), b: gw.array(gw.f64, 2), c: gw.array(gw.f64, 2)):
    i, j = gw.global_id(1), gw.global_id(0)
    s = 0.0
    for k in range(a.shape[1]):
        s += a[i, k] * b[k, j]
    c[i, j] = s


@gw.kernel
def block_reduce(x: gw.ptr(gw.f32), out: gw.ptr(gw.f32), histogram: gw.ptr(gw.u32)):
    """A tree sum in shared memory, with barriers, and atomics."""
    b = gw.shared(gw.f32, BLOCK)
    t = gw.thread_id(0)
    b[t] = x[gw.block_id(0) * BLOCK + t]
    gw.barrier()
    s = BLOCK // 2
    while s > 0:
        if t < s:
            b[t] += b[t + s]
        gw.barrier()
        s >>= 1
    if t == 0:
        out[gw.block_id(0)] = b[0]
    gw.atomic_add(histogram, t & 15, 1)


@gw.kernel(fma=False)
def control_flow(x: gw.array(gw.f32, 2), y: gw.array(gw.i32), k: gw.i32):
    """Rounding of // and %, short circuits, ternaries, nested loops with break and continue, conversions."""
    i = gw.global_id(0)
    acc = 0.0
    for j in range(x.shape[1] - 1, -1, -1):
        if j % 3 == 1:
            continue
        if i < x.shape[0] and x[i, j] > 100.0:
            break
        acc += x[i, j] if j < k else -gw.sqrt(abs(x[i, j]))
    m = (i - 7) // k + (i - 7) % k * 1000 + (i - 9) // 4 + (i - 9) % 4 + (i - 9) // -3
    n = 0
    while True:
        n += 1
        if n * n > i or not (n < 100):
            break
    y[i] = m + int(max(min(acc, 1e6), -1e6)) + 10000 * n


def control_flow_in_python(x, k, i):
    acc = np.float32(0)
    for j in range(x.shape[1] - 1, -1, -1):
        if j % 3 == 1:
            continue
        if x[i, j] > 100:
            break
        acc += x[i, j] if j < k else -np.sqrt(abs(x[i, j]))
    n = math.isqrt(i) + 1
    return (i - 7) // k + (i - 7) % k * 1000 + (i - 9) // 4 + (i - 9) % 4 + (i - 9) // -3 + int(acc) + 10000 * n


class Kernels(unittest.TestCase):
    def setUp(self):
        self.rng = np.random.default_rng(0)

    def test_saxpy(self):
        x, y = self.rng.random(1000, "f4"), self.rng.random(1000, "f4")
        dy = gw.array(y)
        saxpy(2.5, gw.array(x), dy, 1000, grid=8, block=128)
        np.testing.assert_array_equal(dy.numpy(), (2.5 * x.astype("f8") + y).astype("f4"))
        dy = gw.array(y)
        saxpy(2.5, gw.array(x), dy, 7, dim=1000)
        np.testing.assert_array_equal(dy.numpy()[7:], y[7:])

    def test_stencil_steps(self):
        a = self.rng.random((37, 53), "f4")
        old, new = gw.array(a), gw.empty(a.shape)
        for _ in range(20):
            stencil(old, new, dim=(53, 37))
            old, new = new, old
            b = a.copy()
            b[1:-1, 1:-1] = np.float32(0.25) * (a[:-2, 1:-1] + a[2:, 1:-1] + a[1:-1, :-2] + a[1:-1, 2:])
            a = b
        np.testing.assert_array_equal(old.numpy(), a)

    def test_matmul(self):
        a, b = self.rng.random((40, 30)), self.rng.random((30, 50))
        c = gw.zeros((40, 50), "f8")
        matmul(gw.array(a), gw.array(b), c, dim=(50, 40))
        np.testing.assert_allclose(c.numpy(), a @ b, rtol=1e-13)

    def test_shared_memory_barriers_and_atomics(self):
        x = self.rng.integers(0, 100, 4 * BLOCK).astype("f4")  # integers, so that the sums are exact
        out, histogram = gw.zeros(4), gw.zeros(16, "u4")
        block_reduce(gw.array(x), out, histogram, grid=4, block=BLOCK)
        np.testing.assert_array_equal(out.numpy(), x.reshape(4, BLOCK).sum(1))
        np.testing.assert_array_equal(histogram.numpy(), np.full(16, 4 * BLOCK // 16))
        with self.assertRaisesRegex(ValueError, "cannot be launched with dim="):
            block_reduce(gw.array(x), out, histogram, dim=1024)

    def test_control_flow_matches_python(self):
        x = (self.rng.random((40, 9)) * 104 - 2).astype("f4")
        y = gw.zeros(40, "i4")
        control_flow(gw.array(x), y, 5, dim=40)
        self.assertEqual(y.numpy().tolist(), [control_flow_in_python(x, 5, i) for i in range(40)])

    def test_math_functions(self):
        @gw.kernel
        def f(x: gw.array(gw.f64), y: gw.array(gw.f64), out: gw.array(gw.f64, 2)):
            i = gw.global_id(0)
            a, b = x[i], y[i]
            out[0, i], out[1, i], out[2, i], out[3, i] = gw.exp(a), math.log(a), gw.sin(b), math.cos(b)
            out[4, i], out[5, i], out[6, i], out[7, i] = gw.tanh(b), a ** b, gw.atan2(b, a), math.floor(b)
            out[8, i], out[9, i], out[10, i], out[11, i] = gw.ceil(b), gw.trunc(b), gw.rint(b), math.hypot(a, b)

        @gw.kernel
        def g(x: gw.array(gw.f32), y: gw.array(gw.f32), out: gw.array(gw.f32, 2)):
            i = gw.global_id(0)
            a, b = x[i], y[i]
            out[0, i], out[1, i], out[2, i], out[3, i] = gw.exp(a), math.log(a), gw.sin(b), math.cos(b)
            out[4, i], out[5, i], out[6, i], out[7, i] = gw.tanh(b), a ** b, gw.atan2(b, a), math.floor(b)
            out[8, i], out[9, i], out[10, i], out[11, i] = gw.ceil(b), gw.trunc(b), gw.rint(b), math.hypot(a, b)

        for k, dtype, rtol in ((f, "f8", 1e-14), (g, "f4", 1e-6)):
            a, b = (self.rng.random(500) * 10 + 0.1).astype(dtype), (self.rng.random(500) * 6 - 3).astype(dtype)
            out = gw.zeros((12, 500), dtype)
            k(gw.array(a), gw.array(b), out, dim=500)
            A, B = a.astype("f8"), b.astype("f8")
            expected = [np.exp(A), np.log(A), np.sin(B), np.cos(B), np.tanh(B), A ** B, np.arctan2(B, A), np.floor(B), np.ceil(B), np.trunc(B), np.rint(B), np.hypot(A, B)]
            np.testing.assert_allclose(out.numpy(), np.array(expected), rtol=rtol, atol=rtol)

    def test_integer_types(self):
        """Sub-word loads and stores wrap as in C; 64-bit values and indices; bit operations."""
        @gw.kernel
        def f(a: gw.array(gw.i8), b: gw.array(gw.u16), c: gw.array(gw.i64), out: gw.array(gw.i64, 2), small: gw.array(gw.u8), big: gw.i64):
            i = gw.global_id(0)
            k = gw.i64(i)
            out[0, i] = a[i] * b[i]
            out[1, k] = c[k] * big + a[i]
            out[2, i] = (c[i] >> 3) ^ (c[i] << 2) | 1
            out[3, i] = gw.popcount(b[i]) + gw.clz(b[i])
            out[4, i] = c[i] // a[i] if a[i] != 0 else 0
            out[5, i] = c[i] % a[i] if a[i] != 0 else 0
            out[6, i] = ~a[i] + abs(a[i]) - (-a[i])
            small[i] = a[i] + 200

        n = 300
        a, b, c = self.rng.integers(-128, 128, n, "i1"), self.rng.integers(0, 65536, n, "u2"), self.rng.integers(-10**12, 10**12, n, "i8")
        out, small, big = gw.zeros((7, n), "i8"), gw.zeros(n, "u1"), 1234567
        f(gw.array(a), gw.array(b), gw.array(c), out, small, big, dim=n)
        A, B, C = ([int(v) for v in x] for x in (a, b, c))
        expected = [[p * q for p, q in zip(A, B)], [r * big + p for p, r in zip(A, C)], [(r >> 3) ^ (r << 2) | 1 for r in C],
                    [q.bit_count() + 32 - q.bit_length() for q in B], [r // p if p else 0 for p, r in zip(A, C)], [r % p if p else 0 for p, r in zip(A, C)],
                    [~p + abs(p) - (-p) for p in A]]
        self.assertEqual(out.numpy().tolist(), expected)
        self.assertEqual(small.numpy().tolist(), [(p + 200) % 256 for p in A])

    def test_atomics_return_old_values(self):
        @gw.kernel
        def f(counter: gw.ptr(gw.i32), slots: gw.ptr(gw.i32), extremes: gw.ptr(gw.i64)):
            i = gw.global_id(0)
            slots[gw.atomic_add(counter, 0, 1)] = i
            gw.atomic_max(extremes, 0, i * 3)
            gw.atomic_min(extremes, 1, -i)
            gw.atomic_or(counter, 1, 1 << (i % 31))
            old = gw.atomic_cas(counter, 2, 0, 5)
            if old == 0:
                gw.atomic_add(counter, 3, 1)

        counter, slots, extremes = gw.zeros(4, "i4"), gw.zeros(1000, "i4"), gw.zeros(2, "i8")
        f(counter, slots, extremes, dim=1000)
        self.assertEqual(sorted(slots.numpy().tolist()), list(range(1000)))
        self.assertEqual((counter.numpy().tolist(), extremes.numpy().tolist()), ([1000, (1 << 31) - 1, 5, 1], [2997, -999]))

    def test_captured_numbers_and_chained_assignment(self):
        offset = 3

        @gw.kernel
        def f(out: gw.array(gw.f32, 2)):
            i, j = gw.global_id(1), gw.global_id(0)
            out[i, j] = a = b = i * SCALE + math.pi if 0 <= j < offset else -1.0
            a += b
            if a > 100 or (j == 5 and out[i, j] < 0):
                out[i, j] = a

        out = gw.zeros((4, 6))
        f(out, dim=(6, 4))
        expected = np.full((4, 6), -1, "f4")
        expected[:, :3] = (np.arange(4, dtype="f4") * SCALE + np.float32(math.pi))[:, None]
        expected[:, 5] = -2
        np.testing.assert_allclose(out.numpy(), expected, rtol=1e-6)

    def test_local_arrays(self):
        @gw.kernel
        def f(out: gw.array(gw.i32)):
            a = gw.local(gw.i32, (2, 4))
            i = gw.global_id(0)
            for j in range(8):
                a[j // 4, j % 4] = i * j
            s = 0
            for j in range(0, 8, 2):
                s += a[1 - j // 4, 3 - j % 4]
            out[i] = s

        out = gw.zeros(50, "i4")
        f(out, dim=50)
        self.assertEqual(out.numpy().tolist(), [i * (7 + 5 + 3 + 1) for i in range(50)])

    def test_argument_types_are_checked(self):
        x = gw.zeros((4, 4))
        with self.assertRaisesRegex(TypeError, "element type 'd', the kernel expects 'f'"):
            stencil(x, gw.zeros((4, 4), "f8"), dim=(4, 4))
        with self.assertRaisesRegex(TypeError, r"1 dimension\(s\), the kernel expects 2"):
            stencil(x, gw.zeros(16), dim=(4, 4))
        with self.assertRaisesRegex(TypeError, "must be a ghostwarp array"):
            stencil(x, 5, dim=(4, 4))


class Refused(unittest.TestCase):
    """Whatever cannot be translated is an error that names the line."""

    def refuse(self, function, message):
        with self.assertRaisesRegex(gw.KernelError, message) as e:
            gw.kernel(function).ptx
        self.assertRegex(str(e.exception), r"line \d+")

    def test_line_number(self):
        def f(x: gw.ptr(gw.f32)):
            x[0] = 1
            print("hello")
        with self.assertRaises(gw.KernelError) as e:
            gw.kernel(f).ptx
        self.assertIn(f"line {f.__code__.co_firstlineno + 2}: print() cannot be called", str(e.exception))

    def test_functions(self):
        def untyped(x):
            pass

        def half(x: gw.ptr(gw.f16)):
            x[0] = 1

        def default(x: gw.i32 = 3):
            pass

        def result(x: gw.i32):
            return x

        def truncates(x: gw.ptr(gw.i32)):
            x[0] = 1.5 * gw.global_id(0)

        def undefined(x: gw.ptr(gw.f32)):
            x[0] = nowhere  # noqa: F821

        def wraps(x: gw.array(gw.f32)):
            x[-1] = 0

        def dimensions(x: gw.array(gw.f32, 2)):
            x[0] = 0

        def shapeless(x: gw.ptr(gw.f32)):
            x[0] = x.shape[0]

        def iterates(x: gw.array(gw.f32)):
            for v in x:
                pass

        def whole(x: gw.array(gw.f32)):
            y = x + 1

        def list_(x: gw.array(gw.f32)):
            y = [1, 2]

        def nested(x: gw.array(gw.f32)):
            with x:
                pass

        def early(x: gw.ptr(gw.f32)):
            x[0] = y
            y = 1.0

        def too_large(x: gw.ptr(gw.i32)):
            x[0] = 1 << 40

        def atomic(x: gw.ptr(gw.f32)):
            gw.atomic_max(x, 0, 1.0)

        for function, message in ((untyped, "parameter x needs a type"), (half, "f16"), (default, "defaults"), (result, "return nothing"), (truncates, r"use int\(\)"),
                                  (undefined, "nowhere is not defined"), (wraps, "negative indices"), (dimensions, r"2 dimension\(s\), but 1"), (shapeless, "has no shape"),
                                  (iterates, "range"), (whole, "whole arrays"), (list_, "List"), (nested, "With"), (early, "read before it is assigned"),
                                  (too_large, "does not fit into i32"), (atomic, "only atomic_add works on floats")):
            with self.subTest(function.__name__):
                self.refuse(function, message)

    def test_kernel_functions_do_nothing_outside(self):
        with self.assertRaisesRegex(RuntimeError, "only be used inside"):
            gw.global_id(0)


if __name__ == "__main__":
    unittest.main()
