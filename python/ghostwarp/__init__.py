"""ghostwarp for Python: a CUDA-shaped GPU made of CPU cores.

    import ghostwarp as gw, numpy as np

    @gw.kernel
    def saxpy(a: gw.f32, x: gw.ptr(gw.f32), y: gw.ptr(gw.f32)):
        i = gw.global_id(0)
        y[i] = a * x[i] + y[i]

    x, y = gw.array(np.arange(8, dtype="f4")), gw.zeros(8)
    saxpy(2.0, x, y, dim=8)
    print(y.numpy())

gw.array as a function copies data to the device; in a kernel's annotation gw.array(gw.f32, 2) is a parameter type.
"""
try:
    from . import _core
except ImportError as e:
    if "static TLS" not in str(e):
        raise
    raise ImportError(f"{e}. The engine library needs more thread-local storage than glibc reserves for libraries loaded at run time. "
                      "Start Python with GLIBC_TUNABLES=glibc.rtld.optional_static_tls=4096 in the environment") from None

from . import types as _types
from ._ast2ptx import INTRINSICS as _INTRINSICS
from ._core import Error, device_name, pass_names, reset_errors, sync
from .arrays import Array, asarray, empty, zeros
from .arrays import array as _array
from .kernels import Module, cuda, kernel, ptx
from .types import KernelError, bool_, f16, f32, f64, i8, i16, i32, i64, ptr, u8, u16, u32, u64


def array(data, dtype=None):
    """array(data, dtype=None): copy data to the device. array(gw.f32, 2): type of a two-dimensional kernel parameter."""
    if isinstance(data, _types.Type):
        return _types.array(data, 1 if dtype is None else dtype)
    return _array(data, dtype)


globals().update(_INTRINSICS)  # global_id, barrier, atomic_add, sqrt, exp, ...: usable inside kernels only

__all__ = ["Array", "Error", "KernelError", "Module", "array", "asarray", "bool_", "cuda", "device_name", "empty", "f16", "f32", "f64", "i8", "i16", "i32", "i64", "kernel",
           "pass_names", "ptr", "ptx", "reset_errors", "sync", "u8", "u16", "u32", "u64", "zeros", *(n for n in _INTRINSICS if n not in ("min", "max", "abs", "pow"))]
__version__ = "0.1.0"
