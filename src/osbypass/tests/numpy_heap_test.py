"""NumPy arrays on bigheap. argv[1]: directory of the module _gwheap."""
import sys

import numpy as np

try:
    from numpy._core.multiarray import get_handler_name
except ImportError:
    from numpy.core.multiarray import get_handler_name

sys.path.insert(0, sys.argv[1])
import _gwheap

N = 3 << 20  # float32: 12 MB
before = np.arange(N, dtype=np.float32)
_gwheap.install()
assert get_handler_name(np.empty(N)) == "ghostwarp"

a = np.arange(N, dtype=np.float32)
b = a * 2 + before
assert b[N - 1] == 3 * a[N - 1] and np.array_equal(b, 3 * before)
for _ in range(3):  # calloc on memory that was used before
    np.full(N, 7, np.float32)
    assert not np.zeros(N, np.float32).any()

c = np.arange(N, dtype=np.float32)
c.resize(4 * N, refcheck=False)  # grows with zeros
assert np.array_equal(c[:N], a) and not c[N:].any()
c.resize(1000, refcheck=False)  # leaves the big heap
assert np.array_equal(c, a[:1000])
c.resize(2 * N, refcheck=False)
assert np.array_equal(c[:1000], a[:1000]) and not c[1000:].any()
small = np.ones(100) + np.ones(100)
before.resize(2 * N, refcheck=False)  # made by the other handler

_gwheap.uninstall()
assert get_handler_name(np.empty(N)) != "ghostwarp"
assert b.sum() > 0 and small.sum() == 200
del a, b, c
try:
    _gwheap.install()
    np.empty(1 << 46, np.uint8)
except MemoryError:
    print("ok")
