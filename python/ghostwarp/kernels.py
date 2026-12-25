"""Kernels from Python functions, PTX and CUDA C++.

All kinds are launched alike:

    kernel(*args, grid=(blocks_x, blocks_y), block=(threads_x, threads_y), shared=bytes)    as in CUDA
    kernel(*args, dim=(nx, ny))    exactly nx*ny threads; ghostwarp chooses the blocks. Not for kernels with barriers or shared memory

The first dimension is x, which global_id(0) counts. Launches return at once; reading an array waits, and so does gw.sync().
"""
import functools
import os
import shutil
import subprocess
import tempfile

from . import _core
from ._ast2ptx import Translator


class Module:
    """Loaded device code. Its kernels are attributes: module.saxpy(...), or module["saxpy"]."""

    def __init__(self, ptx):
        self.ptx = ptx
        self._module = _core.Module(ptx)
        self._kernels = {}

    @property
    def kernels(self):
        """Names of the kernels."""
        return self._module.kernels

    def __getitem__(self, name):
        if name not in self._kernels:
            if name not in self.kernels:
                raise KeyError(f"no kernel {name}; the module has {', '.join(self.kernels) or 'none'}")
            self._kernels[name] = _core.Kernel(self._module, name, None)
        return self._kernels[name]

    def __getattr__(self, name):
        if name.startswith("_"):
            raise AttributeError(name)
        try:
            return self[name]
        except KeyError as e:
            raise AttributeError(e.args[0]) from None

    def __repr__(self):
        return f"<ghostwarp module: {', '.join(self.kernels)}>"


def ptx(source):
    """Loads a module from PTX text."""
    return Module(source)


def _gwcc():
    """The CUDA compiler driver: $GHOSTWARP_GWCC, the one next to this package in a build tree, or gwcc in PATH."""
    built = os.path.join(os.path.dirname(os.path.abspath(_core.__file__)), "..", "..", "toolkit", "bin", "gwcc")
    path = os.environ.get("GHOSTWARP_GWCC") or (built if os.path.exists(built) else shutil.which("gwcc"))
    if not path:
        raise RuntimeError("gw.cuda needs the compiler driver gwcc: set GHOSTWARP_GWCC to its path, or use gw.ptx")
    return path


def cuda(source, options=()):
    """Compiles CUDA C++ with gwcc and loads it. Kernels declared extern "C" keep their names. options: more arguments for gwcc, for example ["-DN=4"]."""
    compiler = _gwcc()
    with tempfile.TemporaryDirectory(prefix="ghostwarp-") as d:
        path, out = os.path.join(d, "inline.cu"), os.path.join(d, "inline.ptx")
        with open(path, "w") as f:
            f.write(source)
        r = subprocess.run([compiler, "-ptx", *options, path, "-o", out], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        if r.returncode or not os.path.exists(out):
            raise RuntimeError(f"gwcc failed with exit code {r.returncode}:\n{r.stdout.strip()}")
        with open(out) as f:
            return Module(f.read())


class PythonKernel:
    """A function decorated with @gw.kernel. It is translated and loaded at the first launch, which also captures the values of global numbers it uses."""

    def __init__(self, function, fma):
        functools.update_wrapper(self, function)
        self._fma = fma
        self._ptx = self._kernel = None

    def _translate(self):
        if self._ptx is None:
            t = Translator(self.__wrapped__, self._fma)
            self._ptx, self._name, self._signature = t.translate(), t.name, t.signature()
        return self._ptx

    @property
    def ptx(self):
        """The generated PTX."""
        return self._translate()

    def __call__(self, *args, **launch):
        if self._kernel is None:
            self._kernel = _core.Kernel(_core.Module(self._translate()), self._name, self._signature)
        return self._kernel(*args, **launch)

    def __repr__(self):
        return f"<ghostwarp kernel {self.__name__}>"


def kernel(function=None, *, fma=True):
    """Decorator: translates a restricted Python function into a kernel.

    Parameters are annotated with scalar types (gw.f32, gw.i32, ...), gw.ptr(type) or gw.array(type, dimensions).
    fma=True fuses a*b+c into one operation with one rounding, as CUDA does. With fma=False results equal NumPy's step by step.
    """
    return PythonKernel(function, fma) if function else lambda f: PythonKernel(f, fma)
