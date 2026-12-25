"""Device arrays and their exchange with NumPy.

Device memory is ordinary process memory, so np.asarray(x) is a view, not a copy. It waits for the kernels submitted so far. After launching more kernels that use x,
call gw.sync() before looking at an old view again; x.numpy() and x[...] always wait by themselves.
"""
import numpy as np

from . import _core
from .types import SCALARS, Type

_FORMATS = {np.dtype(t.format): t.format for t in SCALARS}


def _format(dtype):
    """Element type as a struct-module character, from a gw type or anything np.dtype accepts."""
    if isinstance(dtype, Type):
        return dtype.format
    d = np.dtype(dtype)
    if d not in _FORMATS:
        raise TypeError(f"arrays of {d} are not supported")
    return _FORMATS[d]


def _shape(shape):
    return tuple(shape) if isinstance(shape, (tuple, list)) else (shape,)


class Array(_core.Array):
    """A row-major array in device memory. Create one with gw.array, gw.asarray, gw.zeros or gw.empty and pass it to kernels."""
    __slots__ = ()

    @property
    def dtype(self):
        return np.dtype(self.format)

    @property
    def size(self):
        return self.nbytes // self.dtype.itemsize

    def numpy(self):
        """A copy in a new NumPy array."""
        out = np.empty(self.shape, self.dtype)
        self._read(out)
        return out

    def __array__(self, dtype=None, copy=None):
        # NumPy gets here only if the buffer protocol failed, whose error it has swallowed. Asking again raises the error of the kernel that caused it.
        view = np.frombuffer(memoryview(self).cast("B"), self.dtype).reshape(self.shape)
        return np.array(view, dtype=dtype, copy=copy)

    def copy(self):
        """A copy in new device memory."""
        out = empty(self.shape, self.dtype)
        out._copy_from(self)
        return out

    def reshape(self, *shape):
        """The same memory with another shape. One extent may be -1."""
        shape = _shape(shape[0]) if len(shape) == 1 else shape
        if -1 in shape:
            known = -int(np.prod(shape))
            if shape.count(-1) > 1 or known <= 0 or self.size % known:
                raise ValueError(f"cannot reshape {self.shape} into {shape}")
            shape = tuple(self.size // known if d == -1 else d for d in shape)
        if int(np.prod(shape)) != self.size:
            raise ValueError(f"cannot reshape {self.shape} into {shape}")
        return _core.view(Array, self, self.format, tuple(shape), 0)

    def __len__(self):
        if not self.ndim:
            raise TypeError("an array without dimensions has no length")
        return self.shape[0]

    def __getitem__(self, index):
        """Waits, then returns a NumPy scalar or a NumPy copy."""
        return np.array(np.asarray(self)[index])[()]

    def __setitem__(self, index, value):
        """Waits, then writes from the host."""
        np.asarray(self)[index] = np.asarray(value)

    def __iter__(self):
        return iter(self.numpy())

    def __repr__(self):
        return f"gw.{np.array_repr(self.numpy())}"


def empty(shape, dtype=np.float32):
    """New array with unspecified contents."""
    return _core.allocate(Array, _format(dtype), _shape(shape), False)


def zeros(shape, dtype=np.float32):
    """New array of zeros."""
    return _core.allocate(Array, _format(dtype), _shape(shape), True)


def array(data, dtype=None):
    """Copies data, anything np.asarray accepts, into a new device array."""
    if isinstance(data, Array) and (dtype is None or _format(dtype) == data.format):
        return data.copy()
    host = np.asarray(data, None if dtype is None else np.dtype(_format(dtype)), order="C")
    if not host.dtype.isnative:
        host = host.astype(host.dtype.newbyteorder("="))
    out = empty(host.shape, host.dtype)
    out._write(host)
    return out


def asarray(data):
    """Shares the memory of a writable row-major NumPy array (or other buffer) with the device, without a copy.

    Kernels write directly into it. Call gw.sync() before the host reads it, and do not change it while kernels that use it may be running.
    """
    return data if isinstance(data, Array) else _core.borrow(Array, data)
