"""Gravity between n bodies: every thread sums the pull of all bodies on one. Checked against NumPy and against conservation of momentum.

    PYTHONPATH=<build>/python python3 nbody.py [bodies]
"""
import sys
import time

import numpy as np

import ghostwarp as gw

SOFTENING = 1e-3


@gw.kernel
def accelerations(bodies: gw.array(gw.f32, 2), out: gw.array(gw.f32, 2)):
    """bodies: x, y, z, mass"""
    i = gw.global_id(0)
    x, y, z = bodies[i, 0], bodies[i, 1], bodies[i, 2]
    ax = ay = az = 0.0
    for j in range(bodies.shape[0]):
        dx, dy, dz = bodies[j, 0] - x, bodies[j, 1] - y, bodies[j, 2] - z
        r = gw.rsqrt(dx * dx + dy * dy + dz * dz + SOFTENING)
        pull = bodies[j, 3] * r * r * r
        ax += pull * dx
        ay += pull * dy
        az += pull * dz
    out[i, 0], out[i, 1], out[i, 2] = ax, ay, az


def with_numpy(bodies):
    position, mass = bodies[:, :3].astype("f8"), bodies[:, 3].astype("f8")
    out = np.empty((len(bodies), 3))
    for i, p in enumerate(position):
        d = position - p
        out[i] = (mass * ((d * d).sum(1) + SOFTENING) ** -1.5) @ d
    return out


def main(n=2000):
    bodies = np.random.default_rng(0).random((n, 4), "f4")
    out = gw.empty((n, 3))
    start = time.perf_counter()
    accelerations(gw.array(bodies), out, dim=n)
    result = out.numpy()  # waits
    elapsed = time.perf_counter() - start

    expected = with_numpy(bodies)
    error = float((np.linalg.norm(result - expected, axis=1) / np.linalg.norm(expected, axis=1)).max())
    forces = result.astype("f8") * bodies[:, 3:]
    drift = float(np.abs(forces.sum(0)).max() / np.abs(forces).sum())
    print(f"{gw.device_name()}: {n} bodies in {elapsed * 1e3:.1f} ms including compilation; largest relative error {error:.1e}, momentum drift {drift:.1e}")
    if not (error < 1e-3 and drift < 1e-5):
        sys.exit("FAILED: the result differs from NumPy's")


if __name__ == "__main__":
    main(*map(int, sys.argv[1:]))
