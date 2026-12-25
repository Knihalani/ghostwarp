"""Programs under test, and the tools that run them: clang, the oracle (gwref), the host leg and the engine (gwrun)."""
import hashlib
import os
import re
import subprocess
import tempfile
import threading
import time
from concurrent.futures import ThreadPoolExecutor
from dataclasses import dataclass, field
from pathlib import Path

import numpy as np

HERE = Path(__file__).resolve().parent
BUILD = Path(os.environ.get("GW_BUILD_DIR", HERE.parents[1] / "build" / "release"))
GWREF = Path(os.environ.get("GWREF", BUILD / "tests" / "gwref"))
GWREF_BUGGED = Path(os.environ.get("GWREF_BUGGED", BUILD / "tests" / "gwref_bugged"))
GWRUN = Path(os.environ.get("GWRUN", BUILD / "bin" / "gwrun"))
PTX_LEG = Path(os.environ.get("PTX_LEG", BUILD / "tests" / "ptx_leg"))
HOST_LEG = Path(os.environ.get("HOST_LEG", BUILD / "tests" / "host_leg"))
CLANG = os.environ.get("CLANGXX", "clang++-18")

# tools/cpu-lock leaves variables that start with GW_ to its children. They are not settings of the engine, which warns about unknown ones.
for name in [n for n in os.environ if n.startswith("GW_LOCK_")]:
    del os.environ[name]

# Exit codes of gwref and gwrun, see tests/oracle/spec.h.
OK, ERROR, USAGE, RACE, FAULT, WRONG_REPORT, SKIPPED = 0, 1, 2, 3, 4, 5, 77
CODE_NAMES = {ERROR: "error", USAGE: "usage", RACE: "race", FAULT: "fault", WRONG_REPORT: "wrong-report", SKIPPED: "not-implemented"}

DEVICE_FLAGS = ["-x", "cuda", "--cuda-device-only", "-nocudainc", "-nocudalib", "--cuda-gpu-arch=sm_70", "--cuda-feature=+ptx63",
                "-ffp-contract=off", "-fwrapv", "-std=c++17", "-w", f"-I{HERE}", "-S"]
HOST_FLAGS = ["-O1", "-shared", "-fPIC", "-ffp-contract=off", "-fwrapv", "-fno-strict-aliasing", "-std=c++17", "-w", "-march=x86-64-v3",
              f"-I{HERE}", "-x", "c++"]


@dataclass
class Program:
    """A kernel source, a launch specification, and what may be compared afterwards."""
    name: str
    source: str                       # CUDA C++ on top of cuda_shim.h; empty if `ptx` is given
    spec: str
    # (buffer, bytes, kind) in dump order. Kinds: u8 u32 u64 f32 f64: bits, any NaN equals any NaN; set32: a multiset of 32-bit words, because the order of
    # the elements depends on the schedule; skip: anything goes.
    layout: list
    ptx: str = ""
    features: set = field(default_factory=set)
    maybe_invalid: bool = False       # may race or leave its buffers: the oracle decides, and the program is dropped
    ordered: bool = False             # threads wait for each other: blocks must start in ascending order, and the race detector does not understand it
    prints: bool = False              # compare the printed lines, too
    host: bool = True                 # the host leg can run it: threads do not wait for each other without a barrier
    flush: bool = False               # compiled with flush-to-zero
    seed: int = 0                     # generators with an option for larger grids need it to make the program again

    def source_with_entries(self):
        """The source for compilers other than PTX's: every kernel needs an entry through which a runner can call it, see EXPORT in cuda_shim.h."""
        kernels = re.findall(r"^KERNEL (\w+)", self.source, re.M)
        return "\n".join([self.source.rstrip("\n"), *(f"EXPORT({k})" for k in kernels), ""])

    def device_flags(self):
        return ["-fgpu-flush-denormals-to-zero"] if self.flush else []


def run(command, timeout=60, env=None):
    try:
        return subprocess.run([str(c) for c in command], stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, errors="replace",
                              timeout=timeout, env=env)
    except subprocess.TimeoutExpired as e:
        return subprocess.CompletedProcess(e.cmd, -100, "", f"timeout after {timeout} s")


class CompileError(Exception):
    pass


class Workspace:
    """A directory with one set of files per program. Compiler output is kept under the hash of its input, so repeated runs do not compile again; with
    FUZZ_CACHE=DIR they share it with other workspaces."""

    def __init__(self, path=None, jobs=2):
        self.path = Path(path or tempfile.mkdtemp(prefix="gwfuzz-"))
        self.path.mkdir(parents=True, exist_ok=True)
        self.cache = Path(os.environ.get("FUZZ_CACHE") or self.path / "cache")
        self.cache.mkdir(parents=True, exist_ok=True)
        for f in self.cache.iterdir():
            if f.stat().st_mtime < time.time() - 14 * 86400:
                f.unlink(missing_ok=True)
        self.jobs = jobs
        self.shim = "".join((HERE / name).read_text() for name in ("cuda_shim.h", "parameters.h"))

    def _compile(self, source, flags, suffix):
        key = hashlib.sha256("\0".join([source, self.shim, CLANG, *flags]).encode()).hexdigest()[:24]
        out = self.cache / (key + suffix)
        if out.exists():
            out.touch()
            return out
        unique = f"{key}.{os.getpid()}.{threading.get_ident()}"  # others may be compiling the same thing
        src, part = self.cache / (unique + ".cu"), self.cache / (unique + ".part")
        src.write_text(source)
        r = run([CLANG, *flags, src, "-o", part])
        src.unlink()
        if r.returncode:
            raise CompileError(r.stderr[:2000])
        part.rename(out)
        return out

    def ptx(self, program, opt="-O3"):
        if program.ptx:
            path = self.path / (hashlib.sha256(program.ptx.encode()).hexdigest()[:24] + ".ptx")
            path.write_text(program.ptx)
            return path
        return self._compile(program.source, [*DEVICE_FLAGS, *program.device_flags(), opt], ".ptx")

    def shared_object(self, program):
        return self._compile(program.source_with_entries(), HOST_FLAGS, ".so")

    def file(self, program, suffix):
        return self.path / (program.name + suffix)

    def spec(self, program):
        path = self.file(program, ".spec")
        path.write_text(program.spec)
        return path

    def map(self, function, items):
        """Runs function over the items in parallel and keeps their order."""
        with ThreadPoolExecutor(self.jobs) as pool:
            return list(pool.map(function, items))


# ---- running many programs in one process ----------------------------------------------------------------------------------------------------------

@dataclass
class Outcome:
    code: int
    message: str
    dumps: list = field(default_factory=list)   # contents of the dump, and of those of repetitions that differ from it
    printed: str = ""


def run_batch(command, items, work, tag, env=None, timeout_each=20.0, repeat=1):
    """Runs [(ptx, spec)] with `command --batch`. A process that dies or hangs is blamed on the item it was working on, and the rest runs in a new one."""
    outcomes = {}
    todo = list(range(len(items)))
    dump = [work / f"{tag}.{i}.dump" for i in range(len(items))]
    printed = [work / f"{tag}.{i}.out" for i in range(len(items))]
    while todo:
        listing = work / f"{tag}.batch"
        listing.write_text("".join(f"{items[i][0]} {items[i][1]} {dump[i]} {printed[i]}\n" for i in todo))
        r = run([*command, "--batch", listing], timeout=30 + timeout_each * min(len(todo), 6) + len(todo), env=env)
        lines = r.stdout.splitlines() if r.stdout else []
        if r.returncode == -100:  # the pipe is lost with a timeout: find the culprit one by one
            if len(todo) == 1:
                outcomes[todo.pop()] = Outcome(-100, r.stderr)
                continue
            for i in todo:
                outcomes.update({i: run_batch(command, [items[i]], work, f"{tag}.{i}", env, timeout_each, repeat)[0]})
            break
        done = 0
        for line in lines:
            index, code, *message = line.split(" ", 2)
            i = todo[int(index)]
            outcomes[i] = Outcome(int(code), message[0] if message else "")
            done += 1
        if done < len(todo) and r.returncode:
            how = f"killed by signal {-r.returncode}" if r.returncode < 0 else f"exit code {r.returncode}"
            outcomes[todo[done]] = Outcome(r.returncode if r.returncode < 0 else ERROR, f"{how}: {r.stderr.strip()[-600:]}")
            done += 1
        elif done < len(todo):
            raise RuntimeError(f"{command}: only {done} of {len(todo)} results\n{r.stderr[-2000:]}")
        todo = todo[done:]
    for i, o in outcomes.items():
        if o.code == OK:
            o.dumps = [dump[i].read_bytes()]
            for k in range(1, repeat):
                other = Path(f"{dump[i]}.{k}")
                if other.exists():
                    o.dumps.append(other.read_bytes())
                    other.unlink()
            o.printed = printed[i].read_text(errors="replace")
        for f in (dump[i], printed[i]):
            f.unlink(missing_ok=True)
    return [outcomes[i] for i in range(len(items))]


# ---- comparison ------------------------------------------------------------------------------------------------------------------------------------

def canonical(raw, kind, flush=False):
    """Words in which equal results have equal bits."""
    if kind == "f32":
        a = np.frombuffer(raw, "<u4").copy()
        a[(a & 0x7FFFFFFF) > 0x7F800000] = 0x7FC00000
        if flush:
            a[(a & 0x7F800000) == 0] &= 0x80000000
        return a
    if kind == "f64":
        a = np.frombuffer(raw, "<u8").copy()
        a[(a & 0x7FFFFFFFFFFFFFFF) > 0x7FF0000000000000] = 0x7FF8000000000000
        return a
    if kind == "set32":
        return np.sort(np.frombuffer(raw, "<u4"))
    return np.frombuffer(raw, {"u8": "u1", "u32": "<u4", "u64": "<u8"}[kind])


def difference(layout, expected, got, flush=False):
    """None, or a description of the first word that differs."""
    if len(expected) != len(got):
        return f"dumps have {len(expected)} and {len(got)} bytes"
    at = 0
    for name, size, kind in layout:
        a, b = expected[at:at + size], got[at:at + size]
        at += size
        if kind == "skip" or a == b:
            continue
        x, y = canonical(a, kind, flush), canonical(b, kind, flush)
        bad = np.nonzero(x != y)[0]
        if len(bad):
            i = bad[0]
            return f"{name}[{i}] should be {x[i]:#x}, is {y[i]:#x} ({len(bad)} of {len(x)} words differ)"
    return None


def printed_difference(expected, got, repeat=1):
    """Lines of different threads may come in any order. A line that starts with 'T<thread> <number>' must keep its place among the lines of its thread."""
    want, have = sorted(expected.splitlines() * repeat), sorted(got.splitlines())
    if want != have:
        missing = next((w for w in want if want.count(w) != have.count(w)), None)
        return f"printed lines differ: {len(want)} expected, {len(have)} printed, for example {missing!r}"
    last = {}
    for line in got.splitlines():
        words = line.split()
        if repeat == 1 and len(words) > 1 and words[0].startswith("T") and words[1].isdigit():
            if int(words[1]) < last.get(words[0], 0):
                return f"lines of thread {words[0]} are out of order: {line!r}"
            last[words[0]] = int(words[1])
    return None
