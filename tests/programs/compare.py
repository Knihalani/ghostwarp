"""Compares what the gwcc build and the host build of a program computed.

  compare.py --run BASE              runs BASE.host, BASE.exact and BASE.fused and compares their results
  compare.py [--exact] HOST DEVICE   compares two result files, see save() in program.h
"""
import os, struct, subprocess, sys, tempfile

SIZES = {"f": 4, "d": 8, "i": 4, "I": 4, "q": 8, "Q": 8, "B": 1}


def read(path):
    data = open(path, "rb").read()
    at = 0
    while at < len(data):
        end = data.index(b"\n", at)
        name, kind, count, tolerance, math = data[at:end].decode().split()
        size = int(count) * SIZES[kind]
        yield name, kind, data[end + 1:end + 1 + size], float(tolerance), math == "1"
        at = end + 1 + size


def compare(host_file, device_file, exact):
    """The number of differences. exact: the program was built without fusing a*b+c, so only results of math functions have a tolerance."""
    host, device = list(read(host_file)), list(read(device_file))
    bad = 0
    if not host or [r[:2] for r in host] != [r[:2] for r in device]:
        print(f"the programs recorded different results: {len(host)} on the host, {len(device)} with gwcc")
        bad = 1
    for (name, kind, a, tolerance, math), (_, _, b, _, _) in zip(host, device):
        if a == b or (tolerance < 0 and not exact):
            continue
        x, y = (struct.unpack(f"<{len(v) // SIZES[kind]}{kind}", v) for v in (a, b))
        allowed = 0 if kind not in "fd" or (exact and not math) else tolerance
        wrong = [i for i, (p, q) in enumerate(zip(x, y))
                 if p != q and not (p != p and q != q) and not abs(p - q) <= allowed * max(abs(p), 1)]
        if len(x) != len(y) or wrong:
            bad += 1
            i = wrong[0] if wrong else -1
            print(f"{name}: {len(wrong)} of {len(x)} wrong, first at {i}: {y[i]!r} instead of {x[i]!r}, allowed {allowed:g}")
    print(f"{len(host)} results compared, {bad} wrong", flush=True)
    return bad


def run(base):
    bad = 0
    with tempfile.TemporaryDirectory() as d:
        for build in ("host", "exact", "fused"):
            code = subprocess.run([f"{base}.{build}"], env=dict(os.environ, PROGRAM_RESULTS=f"{d}/{build}")).returncode
            if code:
                print(f"{base}.{build} ended with code {code}", flush=True)
                bad += 1
            elif build != "host":
                print(f"{build}: ", end="", flush=True)
                bad += compare(f"{d}/host", f"{d}/{build}", build == "exact")
    return bad


if __name__ == "__main__":
    args = sys.argv[1:]
    if args[0] == "--run":
        sys.exit(run(args[1]) != 0)
    sys.exit(compare(args[-2], args[-1], args[0] == "--exact") != 0)
