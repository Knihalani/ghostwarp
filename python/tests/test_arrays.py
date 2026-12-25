"""Device arrays against NumPy."""
import gc
import unittest

import numpy as np

import ghostwarp as gw

DTYPES = "i1 i2 i4 i8 u1 u2 u4 u8 f2 f4 f8 ?".split()


class Arrays(unittest.TestCase):
    def test_round_trip_of_every_type(self):
        for d in DTYPES:
            with self.subTest(d):
                a = (np.arange(24).reshape(2, 3, 4) % 7).astype(d)
                x = gw.array(a)
                self.assertEqual((x.shape, x.dtype, x.ndim, x.size, x.nbytes, len(x)), (a.shape, a.dtype, 3, 24, a.nbytes, 2))
                np.testing.assert_array_equal(x.numpy(), a)
                view = np.asarray(x)
                self.assertEqual((view.shape, view.dtype), (a.shape, a.dtype))
                np.testing.assert_array_equal(view, a)

    def test_array_copies_and_accepts_any_layout(self):
        a = np.arange(12, dtype="f4").reshape(3, 4)
        x = gw.array(a.T)
        np.testing.assert_array_equal(x.numpy(), a.T)
        np.testing.assert_array_equal(gw.array(a[::-1, ::2]).numpy(), a[::-1, ::2])
        np.testing.assert_array_equal(gw.array(a.astype(">f4")).numpy(), a)
        y = gw.array(a)
        a[:] = -1
        self.assertEqual(y[0, 1], 1)
        np.testing.assert_array_equal(gw.array([[1, 2], [3, 4]], "f8").numpy(), np.array([[1, 2], [3, 4]], "f8"))

    def test_np_asarray_is_a_view_that_keeps_the_memory_alive(self):
        x = gw.zeros((4, 4), "i4")
        view = np.asarray(x)
        self.assertEqual(view.ctypes.data, x.ptr)
        view[1, 2] = 7
        self.assertEqual(x[1, 2], 7)
        del x
        gc.collect()
        gw.zeros((4, 4), "i4").numpy()
        self.assertEqual(view[1, 2], 7)

    def test_asarray_shares_numpy_memory(self):
        a = np.zeros((3, 5), "f8")
        x = gw.asarray(a)
        self.assertEqual(x.ptr, a.ctypes.data)
        x[2, 3] = 4.5
        self.assertEqual(a[2, 3], 4.5)
        self.assertIs(gw.asarray(x), x)

    def test_asarray_refuses_what_it_cannot_share(self):
        a = np.zeros((4, 4), "f4")
        with self.assertRaises((BufferError, ValueError)):
            gw.asarray(a.T)
        a.flags.writeable = False
        with self.assertRaises((BufferError, ValueError)):
            gw.asarray(a)
        with self.assertRaises(TypeError):
            gw.asarray(np.zeros(3, "c8"))

    def test_indexing_matches_numpy(self):
        a = np.arange(60, dtype="i8").reshape(5, 12)
        x = gw.array(a)
        for index in (0, -1, (1, 2), slice(1, 4), (slice(None), 3), a[:, 0] > 20, ...):
            np.testing.assert_array_equal(x[index], a[index])
        x[1:3] = 9
        a[1:3] = 9
        np.testing.assert_array_equal(x.numpy(), a)
        part = x[0]  # a copy
        part[:] = 0
        np.testing.assert_array_equal(x.numpy(), a)
        self.assertEqual(sum(int(r.sum()) for r in x), a.sum())

    def test_reshape_shares_memory_and_copy_does_not(self):
        x = gw.array(np.arange(12, dtype="f4"))
        y, z = x.reshape(3, -1), x.copy()
        self.assertEqual(y.shape, (3, 4))
        x[5] = 50
        self.assertEqual((y[1, 1], z[5]), (50, 5))
        del x
        gc.collect()
        self.assertEqual(y[1, 1], 50)
        for shape in ((5, 3), (-1, 5), (-1, -1)):
            with self.assertRaises(ValueError):
                y.reshape(*shape)

    def test_empty_and_zero_dimensional(self):
        x = gw.zeros((0, 3))
        self.assertEqual((x.numpy().shape, np.asarray(x).shape, len(x)), ((0, 3), (0, 3), 0))
        s = gw.array(np.float32(3))
        self.assertEqual((s.shape, s[()], np.asarray(s).shape), ((), 3, ()))

    def test_bad_arguments(self):
        for make in (lambda: gw.zeros(3, "c16"), lambda: gw.array(["a"]), lambda: gw.zeros(3, "M8[s]")):
            with self.assertRaises(TypeError):
                make()
        with self.assertRaises(ValueError):
            gw.zeros((2, -3))
        with self.assertRaises(ValueError):
            gw.zeros((1 << 62, 1 << 62))
        with self.assertRaises(ValueError):
            gw.zeros((1,) * 9)
        with self.assertRaises(gw.Error) as e:
            gw.zeros(1 << 60)
        self.assertEqual(e.exception.name, "GW_ERROR_OUT_OF_MEMORY")

    def test_many_borrowed_arrays(self):
        """Dropping one does not wait, and the NumPy array is released once the device is done with it."""
        import weakref
        class Tracked(np.ndarray):
            pass
        alive = []
        for i in range(200):
            a = np.full(256, i, "f4").view(Tracked)
            alive.append(weakref.ref(a))
            x = gw.asarray(a)
            self.assertEqual(x[0], i)
            del x, a
        gw.sync()
        gc.collect()
        self.assertEqual(sum(r() is not None for r in alive), 0)


if __name__ == "__main__":
    unittest.main()
