"""Kernels from PTX and inline CUDA, launches and errors."""
import threading
import unittest

import numpy as np

import ghostwarp as gw

HEADER = ".version 7.0\n.target sm_70\n.address_size 64\n"
SAXPY = HEADER + """
.visible .entry saxpy(.param .f32 a, .param .u64 x, .param .u64 y, .param .u32 n) {
  .reg .f32 %f<5>; .reg .b32 %r<6>; .reg .b64 %rd<8>; .reg .pred %p<2>;
  ld.param.f32 %f1, [a]; ld.param.u64 %rd1, [x]; ld.param.u64 %rd2, [y]; ld.param.u32 %r1, [n];
  mov.u32 %r2, %ctaid.x; mov.u32 %r3, %ntid.x; mov.u32 %r4, %tid.x;
  mad.lo.s32 %r5, %r2, %r3, %r4;
  setp.ge.s32 %p1, %r5, %r1;
  @%p1 bra END;
  mul.wide.s32 %rd3, %r5, 4;
  add.s64 %rd4, %rd1, %rd3; add.s64 %rd5, %rd2, %rd3;
  ld.global.f32 %f2, [%rd4]; ld.global.f32 %f3, [%rd5];
  fma.rn.f32 %f4, %f1, %f2, %f3;
  st.global.f32 [%rd5], %f4;
END:
  ret;
}
"""
CRASH = HEADER + """
.visible .entry crash(.param .u64 p) {
  .reg .b64 %rd<2>; .reg .b32 %r<2>;
  ld.param.u64 %rd1, [p]; mov.u32 %r1, 1; st.global.u32 [%rd1], %r1; ret;
}
"""


class Ptx(unittest.TestCase):
    def test_saxpy_equals_numpy(self):
        m = gw.ptx(SAXPY)
        self.assertEqual(m.kernels, ("saxpy",))
        rng = np.random.default_rng(1)
        x, y = rng.random(1000, "f4"), rng.random(1000, "f4")
        dx, dy = gw.array(x), gw.array(y)
        m.saxpy(2.5, dx, dy, 990, grid=8, block=128)
        expected = y.copy()
        expected[:990] = (2.5 * x[:990].astype("f8") + y[:990]).astype("f4")  # one rounding, as fma
        np.testing.assert_array_equal(dy.numpy(), expected)

    def test_kernel_lookup(self):
        m = gw.ptx(SAXPY)
        self.assertIs(m["saxpy"], m.saxpy)
        with self.assertRaisesRegex(AttributeError, "no kernel daxpy; the module has saxpy"):
            m.daxpy
        with self.assertRaises(KeyError):
            m["daxpy"]

    def test_invalid_ptx_names_the_line(self):
        with self.assertRaisesRegex(gw.Error, r"\b5\b") as e:
            gw.ptx(HEADER + "\n.visible .entry k() { mov.u32 %r1, 1; ret; }\n")  # %r1 is not declared
        self.assertEqual(e.exception.name, "GW_ERROR_INVALID_PTX")
        with self.assertRaisesRegex(gw.Error, "frobnicate"):
            gw.ptx(HEADER + "\n.visible .entry k() { frobnicate.u32 1; ret; }\n")

    def test_argument_checks(self):
        k = gw.ptx(SAXPY).saxpy
        x = gw.zeros(8)
        at = dict(grid=1, block=8)
        for args, message in (((1.0, x, x), r"takes 4 arguments \(3 given\)"), (("a", x, x, 8), "argument 1 must be a number"), ((x, x, x, 8), "argument 1 must be a number"),
                              ((1.0, np.zeros(8, "f4"), x, 8), "argument 2 must be .*gw.array"), ((1.0, x, x, 8.0), "argument 4 must be an integer")):
            with self.assertRaisesRegex(TypeError, message):
                k(*args, **at)
        with self.assertRaises(OverflowError):
            k(1.0, x, x, 1 << 32, **at)

    def test_launch_shape_checks(self):
        k = gw.ptx(SAXPY).saxpy
        args = (1.0, gw.zeros(8), gw.zeros(8), 8)
        for shape in ({}, dict(grid=1), dict(block=8), dict(grid=1, block=8, dim=8), dict(grid=(1, 1, 1, 1), block=8), dict(grid="x", block=8), dict(grid=1, block=8, size=3)):
            with self.subTest(shape), self.assertRaises(TypeError):
                k(*args, **shape)
        with self.assertRaises(gw.Error) as e:
            k(*args, grid=1, block=4096)
        self.assertEqual(e.exception.name, "GW_ERROR_INVALID_CONFIGURATION")
        gw.sync()  # a refused launch leaves no error behind

    def test_errors_of_kernels_surface_until_reset(self):
        crash = gw.ptx(CRASH).crash
        x = gw.zeros(4, "i4")
        crash(64, grid=1, block=1)
        for look in (gw.sync, x.numpy, lambda: np.asarray(x), lambda: x[0]):
            with self.assertRaises(gw.Error) as e:
                look()
            self.assertEqual((e.exception.name, e.exception.code), ("GW_ERROR_ILLEGAL_ADDRESS", 700))
            self.assertRegex(str(e.exception), "crash.*0x40")
        gw.reset_errors()
        crash(x, grid=1, block=1)
        self.assertEqual(x[0], 1)

    def test_launches_from_several_threads(self):
        """Threads launch, wait and allocate at the same time while others hold the GIL."""
        k = gw.ptx(SAXPY).saxpy
        one = gw.array(np.ones(4096, "f4"))
        results, failures = {}, []

        def work(t):
            try:
                y = gw.zeros(4096)
                for i in range(200):
                    k(1.0, one, y, 4096, grid=32, block=128)
                    if i % 50 == t:
                        gw.sync()
                        gw.zeros(100 + i).numpy()
                results[t] = y.numpy()
            except Exception as e:  # reported by the main thread
                failures.append(e)

        threads = [threading.Thread(target=work, args=(t,), daemon=True) for t in range(4)]
        for t in threads:
            t.start()
        for t in threads:
            t.join(60)
            self.assertFalse(t.is_alive(), "deadlock")
        self.assertEqual(failures, [])
        for t in range(4):
            np.testing.assert_array_equal(results[t], np.full(4096, 200, "f4"))


CUDA = """
extern "C" __global__ void scale(float* x, int n, double factor) {
  int i = blockIdx.x * blockDim.x + threadIdx.x;
  if (i < n) x[i] = sqrtf(x[i]) * (float)factor + OFFSET;
}
"""


class Cuda(unittest.TestCase):
    def test_inline_cuda(self):
        x = np.random.default_rng(2).random(500, "f4")
        m = gw.cuda(CUDA, ["-DOFFSET=1"])
        self.assertEqual(m.kernels, ("scale",))
        d = gw.array(x)
        m.scale(d, 400, 3.0, grid=4, block=128)
        x[:400] = np.sqrt(x[:400]).astype("f8") * 3 + 1
        np.testing.assert_array_equal(d.numpy(), x)
        with self.assertRaisesRegex(RuntimeError, "(?s)gwcc failed.*undeclared"):
            gw.cuda("__global__ void f() { undeclared = 1; }")

    def test_cuda_and_python_kernels_agree(self):
        """The same program from both front ends: blocks, shared memory, a barrier."""
        m = gw.cuda("""
          extern "C" __global__ void reverse(const float* in, float* out) {
            __shared__ float s[64];
            int t = threadIdx.x, base = blockIdx.x * 64;
            s[t] = in[base + t] * 2.0f;
            __syncthreads();
            out[base + t] = s[63 - t];
          }""")

        @gw.kernel
        def reverse(x: gw.ptr(gw.f32), out: gw.ptr(gw.f32)):
            s = gw.shared(gw.f32, 64)
            t, base = gw.thread_id(0), gw.block_id(0) * 64
            s[t] = x[base + t] * 2.0
            gw.barrier()
            out[base + t] = s[63 - t]

        x = np.random.default_rng(3).random(640, "f4")
        a, b = gw.zeros(640), gw.zeros(640)
        m.reverse(gw.array(x), a, grid=10, block=64)
        reverse(gw.array(x), b, grid=10, block=64)
        expected = (2 * x).reshape(10, 64)[:, ::-1].ravel()
        np.testing.assert_array_equal(a.numpy(), expected)
        np.testing.assert_array_equal(b.numpy(), expected)


if __name__ == "__main__":
    unittest.main()
