"""Heat diffusion on a plate: a @gw.kernel stencil launched step after step, checked against NumPy.

    PYTHONPATH=<build>/python python3 heat.py [size] [steps]
"""
import sys
import time

import numpy as np

import ghostwarp as gw


@gw.kernel
def step(old: gw.array(gw.f32, 2), new: gw.array(gw.f32, 2), k: gw.f32):
    x, y = gw.global_id(0), gw.global_id(1)
    here = old[y, x]
    if 0 < x < old.shape[1] - 1 and 0 < y < old.shape[0] - 1:
        new[y, x] = here + k * (old[y - 1, x] + old[y + 1, x] + old[y, x - 1] + old[y, x + 1] - 4.0 * here)
    else:
        new[y, x] = here  # the rim keeps its temperature


def with_numpy(plate, k, steps):
    a = plate.copy()
    for _ in range(steps):
        b = a.copy()
        b[1:-1, 1:-1] += np.float32(k) * (a[:-2, 1:-1] + a[2:, 1:-1] + a[1:-1, :-2] + a[1:-1, 2:] - 4 * a[1:-1, 1:-1])
        a = b
    return a


def main(size=512, steps=100):
    plate = np.zeros((size, size), "f4")
    plate[0] = 100  # one hot edge
    plate[size // 4: size // 2, size // 4: size // 2] = 50

    old, new = gw.array(plate), gw.empty(plate.shape)
    start = time.perf_counter()
    for _ in range(steps):
        step(old, new, 0.2, dim=(size, size))
        old, new = new, old
    result = old.numpy()  # waits
    elapsed = time.perf_counter() - start

    expected = with_numpy(plate, 0.2, steps)
    error = float(np.abs(result - expected).max())
    print(f"{gw.device_name()}: {size}x{size}, {steps} steps in {elapsed * 1e3:.1f} ms including compilation; largest difference from NumPy {error:.1e} degrees")
    if not error < 1e-3:
        sys.exit("FAILED: the result differs from NumPy's")


if __name__ == "__main__":
    main(*map(int, sys.argv[1:]))
