"""Element types and parameter types of kernels."""
from dataclasses import dataclass


@dataclass(frozen=True)
class Type:
    """A scalar type, for example gw.f32. Inside a kernel, gw.f32(x) converts x."""
    kind: str  # 'i' signed, 'u' unsigned, 'f' float, 'b' truth value
    bits: int
    format: str = ""  # struct-module character; empty for types that exist only inside kernels
    weak: bool = False  # type of a literal: gives way to the other operand's type

    @property
    def is_float(self):
        return self.kind == "f"

    @property
    def is_int(self):
        return self.kind in "iu"

    @property
    def size(self):
        return max(self.bits // 8, 1)

    def __repr__(self):
        if self.weak:
            return "number"
        return "bool" if self.kind == "b" else f"{self.kind}{self.bits}"

    def __call__(self, value):
        raise RuntimeError(f"{self}(...) can only be used inside a @gw.kernel function")


i8, i16, i32, i64 = Type("i", 8, "b"), Type("i", 16, "h"), Type("i", 32, "i"), Type("i", 64, "l")
u8, u16, u32, u64 = Type("u", 8, "B"), Type("u", 16, "H"), Type("u", 32, "I"), Type("u", 64, "L")
f16, f32, f64 = Type("f", 16, "e"), Type("f", 32, "f"), Type("f", 64, "d")
bool_ = Type("b", 1, "?")
SCALARS = (i8, i16, i32, i64, u8, u16, u32, u64, f16, f32, f64, bool_)


@dataclass(frozen=True)
class ptr:
    """Kernel parameter: the address of elements, as `T*` in CUDA."""
    elem: Type


@dataclass(frozen=True)
class array:
    """Kernel parameter: a row-major array with its extents. The PTX parameters are one pointer and ndim 32-bit integers."""
    elem: Type
    ndim: int = 1


class KernelError(SyntaxError):
    """A Python function uses something that @gw.kernel cannot translate."""
