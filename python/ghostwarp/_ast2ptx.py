"""Translates a restricted Python function into the text of one PTX kernel.

    source -> ast -> types (one per variable, by iteration to a fixpoint) -> PTX

One virtual register per Python variable, written with mov; the values of subexpressions are single-assignment. This is the shape clang's NVPTX back end produces,
so the engine analyses both alike. Whatever is not listed here raises KernelError with the line in the user's file; nothing is approximated silently.

Semantics: integer arithmetic wraps and mixes signedness as in C, `/` on integers gives f32, `//` and `%` round down as in Python, and storing a float in an integer
array needs int(x). Literals and captured Python numbers take the type of the other operand.
"""
import ast
import builtins
import inspect
import math
import numbers
import operator
import struct
import textwrap
import types as pytypes
from dataclasses import dataclass, replace

from .types import KernelError, Type, array, bool_, f16, f32, f64, i32, i64, ptr, u32

WEAK_INT, WEAK_FLOAT = replace(i32, weak=True), replace(f32, weak=True)


class Intrinsic:
    """A function that exists only inside kernels, for example gw.global_id."""

    def __init__(self, name, doc):
        self.__name__, self.__doc__ = name, doc

    def __call__(self, *args, **kwargs):
        raise RuntimeError(f"{self.__name__}() can only be used inside a @gw.kernel function")

    def __repr__(self):
        return f"<kernel function {self.__name__}>"


SPECIAL_REGISTERS = {"thread_id": "tid", "block_size": "ntid", "block_id": "ctaid", "num_blocks": "nctaid"}
ROUNDINGS = {"floor": "rmi", "ceil": "rpi", "trunc": "rzi", "rint": "rni"}
ATOMICS = {"atomic_add": "add", "atomic_min": "min", "atomic_max": "max", "atomic_and": "and", "atomic_or": "or", "atomic_xchg": "exch", "atomic_cas": "cas"}
# Functions of the engine's math library, called as __gw_<name>f and __gw_<name>, with their number of arguments.
LIBRARY = {name: 1 for name in "rsqrt sin cos tan asin acos atan sinh cosh tanh asinh acosh atanh exp exp2 expm1 log log2 log10 log1p cbrt erf erfc".split()}
LIBRARY.update(pow=2, atan2=2, hypot=2, fmod=2, copysign=2)
CHEAP = {"min", "max", "abs", "int", "float", "len", "global_id", "global_size", "lane_id", *SPECIAL_REGISTERS}  # may be evaluated although the result is not needed

INTRINSICS = {name: Intrinsic(name, doc) for name, doc in {
    "global_id": "Position of this thread in the launch along dimension d (0 is x).",
    "global_size": "Number of threads of the launch along dimension d.",
    "thread_id": "Position of this thread in its block along dimension d.",
    "block_id": "Position of the block in the grid along dimension d.",
    "block_size": "Threads per block along dimension d.",
    "num_blocks": "Blocks in the grid along dimension d.",
    "lane_id": "Position of this thread in its warp, 0 to 31.",
    "barrier": "Wait until all threads of the block have arrived (__syncthreads).",
    "mem_fence": "Order memory accesses before and after (__threadfence).",
    "shared": "b = shared(type, shape): memory shared by the threads of a block. The shape is a compile-time constant.",
    "local": "b = local(type, shape): memory of one thread.",
    "min": "Smallest argument.", "max": "Largest argument.", "abs": "Magnitude.", "fma": "a*b+c with one rounding.", "sqrt": "Square root, correctly rounded.",
    "popcount": "Number of set bits.", "clz": "Number of leading zero bits.",
    **{name: f"Round to an integral value ({name})." for name in ROUNDINGS},
    **{name: f"{name}(array, index, value) returns the old element." for name in ATOMICS},
    **{name: f"The function {name} of the math library." for name in LIBRARY},
}.items()}
_BUILTINS = {builtins.abs: "abs", builtins.min: "min", builtins.max: "max", builtins.len: "len", builtins.int: "int", builtins.float: "float", builtins.range: "range"}
_MATH = {getattr(math, name): name for name in ("sqrt", "fabs", *ROUNDINGS, *LIBRARY) if hasattr(math, name)}
_MATH[math.fabs] = "abs"

_FOLD = {ast.Add: operator.add, ast.Sub: operator.sub, ast.Mult: operator.mul, ast.Div: operator.truediv, ast.FloorDiv: operator.floordiv, ast.Mod: operator.mod,
         ast.Pow: operator.pow, ast.LShift: operator.lshift, ast.RShift: operator.rshift, ast.BitAnd: operator.and_, ast.BitOr: operator.or_, ast.BitXor: operator.xor}
_ELEMENT = "<element>"  # stands for x[i] while `x[i] += v` is translated


@dataclass(frozen=True)
class Memory:
    """An array the kernel can index: a parameter, or a shared() or local() declaration."""
    elem: Type
    ndim: int
    space: str
    shape: tuple = None  # constants of a declaration
    has_extents: bool = True


def join(a, b):
    """Type of an operation on a and b."""
    if a is None or a == b:
        return b
    if b is None:
        return a
    if a == bool_ or b == bool_:
        return b if a == bool_ else a
    if a.weak and b.weak:
        return WEAK_FLOAT
    if a.weak or b.weak:
        weak, other = (a, b) if a.weak else (b, a)
        return f32 if weak.is_float and not other.is_float else other
    if a.is_float or b.is_float:
        if a.is_float and b.is_float:
            return a if a.bits >= b.bits else b
        return a if a.is_float else b
    if a.bits != b.bits:
        wide = a if a.bits > b.bits else b
        return wide if wide.bits >= 32 else i32
    return Type("u", a.bits, "IL"[a.bits == 64]) if a.bits >= 32 else i32


def concrete(t):
    return replace(t, weak=False) if t.weak else t


def promoted(t):
    """C's integer promotion: arithmetic happens on 32 bits or more."""
    return i32 if t.is_int and t.bits < 32 else t


def signed(t):
    return f"{'s' if t.kind == 'i' else t.kind}{t.bits}"  # s32, u32, f32


def bits(t):
    return "pred" if t == bool_ else f"b{t.bits}"


class Translator:
    def __init__(self, function, fma=True):
        try:
            source = textwrap.dedent(inspect.getsource(function))
        except (OSError, TypeError) as e:
            raise KernelError(f"the source of {function!r} is not available: {e}") from None
        self.first_line = function.__code__.co_firstlineno
        self.file = function.__code__.co_filename
        self.tree = ast.parse(source).body[0]
        if not isinstance(self.tree, ast.FunctionDef):
            raise KernelError("@gw.kernel needs a function written with def")
        self.fma = fma
        self.name = function.__name__ if function.__name__.isascii() else "kernel"
        self.scope = dict(vars(builtins)) | function.__globals__
        for name, cell in zip(function.__code__.co_freevars, function.__closure__ or ()):
            try:
                self.scope[name] = cell.cell_contents
            except ValueError:
                pass  # not assigned yet: reported as undefined when used
        self.locals = {n.id for n in ast.walk(self.tree) if isinstance(n, ast.Name) and isinstance(n.ctx, ast.Store)}
        self.vars = {}  # name -> Type or Memory
        self.parameters = self.read_parameters()

        self.code, self.entry = [], []  # instructions, and those that run first
        self.registers = {}  # class -> count
        self.labels = 0
        self.reg_of = {}  # variable -> register
        self.shape_of = {}  # array parameter -> registers of its extents
        self.cached = {}  # special registers
        self.declarations, self.externs = [], {}
        self.loops = []  # (label for continue, label for break)

    def error(self, node, message):
        line = self.first_line + getattr(node, "lineno", 1) - 1
        raise KernelError(f"{self.name}, line {line}: {message}", (self.file, line, None, None))

    # ---- names and constants

    def read_parameters(self):
        a = self.tree.args
        if a.vararg or a.kwarg or a.kwonlyargs or a.posonlyargs or a.defaults:
            self.error(self.tree, "kernels take plain positional parameters without defaults")
        result = []
        for p in a.args:
            note = p.annotation
            if isinstance(note, ast.Constant) and isinstance(note.value, str):
                note = ast.parse(note.value, mode="eval").body
            t = self.constant(note, p) if note else None
            if isinstance(t, Type):
                if t in (bool_, f16):
                    self.error(p, f"parameter {p.arg}: {t} is not supported in kernels")
                self.vars[p.arg] = t
            elif isinstance(t, (ptr, array)):
                self.check_element(p, t.elem)
                n = t.ndim if isinstance(t, array) else 1
                if not 1 <= n <= 8:
                    self.error(p, f"parameter {p.arg}: {n} dimensions")
                self.vars[p.arg] = Memory(t.elem, n, "global", has_extents=isinstance(t, array))
            else:
                self.error(p, f"parameter {p.arg} needs a type such as gw.f32, gw.ptr(gw.f32) or gw.array(gw.f32, 2)")
            result.append((p.arg, t))
        return result

    def check_element(self, node, t):
        if not isinstance(t, Type) or t in (bool_, f16):
            self.error(node, f"arrays of {t!r} are not supported in kernels")

    def lookup(self, node):
        """The Python object a name or dotted name outside the kernel stands for, or None."""
        if isinstance(node, ast.Name):
            return None if node.id in self.vars or node.id in self.locals else self.scope.get(node.id)
        if isinstance(node, ast.Attribute):
            module = self.lookup(node.value)
            return getattr(module, node.attr, None) if isinstance(module, pytypes.ModuleType) else None
        return None

    def constant(self, node, where=None):
        """Evaluates an expression that must not depend on the launch: a type or a shape."""
        try:
            return eval(compile(ast.fix_missing_locations(ast.Expression(node)), "<constant>", "eval"), self.scope)
        except Exception as e:
            self.error(where or node, f"expected a compile-time constant ({e})")

    def fold(self, node):
        """The value of a numeric expression known now, or None."""
        if isinstance(node, ast.Constant):
            return node.value if type(node.value) in (int, float) else None
        if isinstance(node, (ast.Name, ast.Attribute)):
            v = self.lookup(node)
            return int(v) if isinstance(v, numbers.Integral) else float(v) if isinstance(v, numbers.Real) else None
        if isinstance(node, ast.UnaryOp) and isinstance(node.op, (ast.USub, ast.UAdd)):
            v = self.fold(node.operand)
            return v if v is None or isinstance(node.op, ast.UAdd) else -v
        if isinstance(node, ast.BinOp) and type(node.op) in _FOLD:
            a, b = self.fold(node.left), self.fold(node.right)
            if a is not None and b is not None:
                try:
                    v = _FOLD[type(node.op)](a, b)
                except (ArithmeticError, TypeError, ValueError) as e:
                    self.error(node, str(e))
                return v if isinstance(v, (int, float)) else None
        return None

    def intrinsic(self, call):
        """Name of the called kernel function, or the Type of a conversion."""
        if call.keywords:
            self.error(call, "keyword arguments are not supported in kernels")
        f = self.lookup(call.func)
        if isinstance(f, Type):
            name = f
        elif isinstance(f, Intrinsic):
            name = f.__name__
        else:
            try:
                name = _BUILTINS.get(f) or _MATH.get(f)
            except TypeError:
                name = None
        if name is None:
            self.error(call, f"{ast.unparse(call.func)}() cannot be called in a kernel")
        n = len(call.args)
        low, high = ((1, 1) if isinstance(name, Type) or name in ("int", "float", "len", "abs", "sqrt", "popcount", "clz") or name in ROUNDINGS
                     else (0, 1) if name in SPECIAL_REGISTERS or name in ("global_id", "global_size") else (0, 0) if name in ("lane_id", "barrier", "mem_fence")
                     else (2, 99) if name in ("min", "max") else (3, 3) if name == "fma" else (1, 3) if name == "range" else (2, 2) if name in ("shared", "local")
                     else (4, 4) if name == "atomic_cas" else (3, 3) if name in ATOMICS else (LIBRARY[name],) * 2)
        if not low <= n <= high:
            self.error(call, f"{ast.unparse(call.func)}() got {n} argument(s)")
        return name

    # ---- types

    def infer(self):
        """Types of all variables. A variable has one type: the join over everything assigned to it."""
        nodes = [n for n in ast.walk(self.tree) if isinstance(n, (ast.Assign, ast.AnnAssign, ast.AugAssign, ast.For))]
        for _ in range(16):
            before = dict(self.vars)
            for n in nodes:
                if isinstance(n, ast.Assign):
                    for target in n.targets:
                        self.infer_target(target, n.value)
                elif isinstance(n, ast.AnnAssign):
                    t = self.constant(n.annotation)
                    if not isinstance(n.target, ast.Name) or not isinstance(t, Type):
                        self.error(n, "only variables can be annotated, with a scalar type")
                    self.infer_name(n.target, t)
                elif isinstance(n, ast.AugAssign) and isinstance(n.target, ast.Name):
                    self.infer_name(n.target, self.type_of(ast.copy_location(ast.BinOp(n.target, n.op, n.value), n)))
                elif isinstance(n, ast.For):
                    if not (isinstance(n.iter, ast.Call) and self.intrinsic(n.iter) == "range" and isinstance(n.target, ast.Name)):
                        self.error(n, "only `for name in range(...)` loops are supported")
                    t = None
                    for a in n.iter.args:
                        t = join(t, self.type_of(a))
                    if t is not None and not t.is_int:
                        self.error(n, "range() needs integers")
                    self.infer_name(n.target, t and promoted(t))
            if self.vars == before:
                break
        else:
            self.error(self.tree, "type inference did not converge")
        for name in self.locals - self.vars.keys():
            self.error(self.tree, f"the type of {name} cannot be determined")
        self.vars = {k: concrete(t) if isinstance(t, Type) else t for k, t in self.vars.items()}

    def infer_target(self, target, value):
        if isinstance(target, ast.Tuple):
            if not (isinstance(value, ast.Tuple) and len(value.elts) == len(target.elts)):
                self.error(target, "tuple assignment needs a tuple of the same length on the right")
            for t, v in zip(target.elts, value.elts):
                self.infer_target(t, v)
        elif isinstance(target, ast.Name):
            if isinstance(value, ast.Call) and (space := self.intrinsic(value)) in ("shared", "local"):
                if target.id not in self.vars:
                    self.declare(target, space, value)
                elif self.vars[target.id].space != space if isinstance(self.vars[target.id], Memory) else True:
                    self.error(target, f"{target.id} is already something else")
            else:
                self.infer_name(target, self.type_of(value))
        elif not isinstance(target, ast.Subscript):
            self.error(target, f"cannot assign to {ast.unparse(target)}")

    def infer_name(self, node, t):
        old = self.vars.get(node.id)
        if isinstance(old, Memory) or isinstance(t, Memory):
            self.error(node, f"{node.id}: arrays cannot be assigned to variables")
        if t is not None:
            self.vars[node.id] = join(old, t)

    def declare(self, target, space, call):
        elem, shape = self.constant(call.args[0]), self.constant(call.args[1])
        self.check_element(call, elem)
        shape = shape if isinstance(shape, tuple) else (shape,)
        if not shape or not all(isinstance(d, numbers.Integral) and d > 0 for d in shape):
            self.error(call, f"the shape of {target.id} must consist of positive integers")
        shape = tuple(int(d) for d in shape)
        self.vars[target.id] = Memory(elem, len(shape), space, shape)
        self.declarations.append((target.id, f"{self.name}_{target.id}"))

    def type_of(self, node):
        """Type of an expression; None while it depends on a variable without one."""
        value = self.fold(node)
        if value is not None:
            return WEAK_INT if isinstance(value, int) else WEAK_FLOAT
        if isinstance(node, ast.Constant) and isinstance(node.value, bool):
            return bool_
        if isinstance(node, ast.Name):
            if node.id in self.vars:
                return self.vars[node.id]
            if node.id in self.locals:
                return None
            self.error(node, f"{node.id} is not defined" if node.id not in self.scope else f"{node.id} cannot be used in a kernel: only numbers are captured")
        if isinstance(node, ast.BinOp):
            a, b = self.type_of(node.left), self.type_of(node.right)
            if isinstance(a, Memory) or isinstance(b, Memory):
                self.error(node, "arithmetic on whole arrays is not supported in kernels: index them")
            if a is None or b is None:
                return None
            if isinstance(node.op, (ast.LShift, ast.RShift)):
                return promoted(concrete(a)) if a != bool_ else i32
            t = join(a, b)
            if t == bool_:
                return bool_ if isinstance(node.op, (ast.BitAnd, ast.BitOr, ast.BitXor)) else i32 if not isinstance(node.op, ast.Div) else f32
            return f32 if isinstance(node.op, ast.Div) and not t.is_float else promoted(t)
        if isinstance(node, ast.UnaryOp):
            if isinstance(node.op, ast.Not):
                return bool_
            t = self.type_of(node.operand)
            return i32 if t == bool_ else t and promoted(self.scalar(node, t))
        if isinstance(node, (ast.Compare, ast.BoolOp)):
            return bool_
        if isinstance(node, ast.IfExp):
            return self.join_all(node, (node.body, node.orelse))
        if isinstance(node, ast.Subscript):
            if self.is_shape(node.value):
                return i32
            if not isinstance(node.value, ast.Name) or not isinstance(self.vars.get(node.value.id), Memory):
                self.error(node, f"{ast.unparse(node.value)} is not an array of this kernel")
            return self.vars[node.value.id].elem
        if isinstance(node, ast.Call):
            f = self.intrinsic(node)
            if isinstance(f, Type):
                return f
            if f in SPECIAL_REGISTERS or f in ("global_id", "global_size", "lane_id", "len", "popcount", "clz", "int"):
                return i32
            if f == "float":
                return f32
            if f in ATOMICS:
                return self.array_argument(node).elem
            if f in ("barrier", "mem_fence", "shared", "local", "range"):
                self.error(node, f"{f}() cannot be used here")
            t = self.join_all(node, node.args)
            if t is None or f in ("min", "max", "abs"):
                return t and promoted(t if t != bool_ else i32)
            return t if t.is_float else f32
        self.error(node, f"{type(node).__name__} expressions are not supported in kernels")

    def scalar(self, node, t):
        if isinstance(t, Memory):
            self.error(node, "a whole array cannot be used here: index it")
        return t

    def join_all(self, node, parts):
        kinds = [self.type_of(p) for p in parts]
        if None in kinds:
            return None
        t = None
        for k in kinds:
            t = join(t, self.scalar(node, k))
        return t

    def is_shape(self, node):
        return isinstance(node, ast.Attribute) and node.attr == "shape" and isinstance(node.value, ast.Name) and isinstance(self.vars.get(node.value.id), Memory)

    def array_argument(self, call):
        a = call.args[0]
        m = self.vars.get(a.id) if isinstance(a, ast.Name) else None
        if not isinstance(m, Memory):
            self.error(call, f"{ast.unparse(a)} is not an array of this kernel")
        return m

    # ---- registers and conversions

    def reg(self, t):
        name = "%p" if t == bool_ else {32: "%f", 64: "%fd"}[t.bits] if t.is_float else {8: "%rs", 16: "%rs", 32: "%r", 64: "%rd"}[t.bits]
        self.registers[name] = self.registers.get(name, 0) + 1
        return f"{name}{self.registers[name]}"

    def emit(self, op, *operands):
        self.code.append(f"\t{op} \t{', '.join(operands)};")

    def result(self, t, op, *operands):
        r = self.reg(t)
        self.emit(op, r, *operands)
        return r

    def label(self):
        self.labels += 1
        return f"$L_{self.labels}"

    def place(self, label):
        self.code.append(label + ":")

    def immediate(self, node, value, t):
        """Text of a constant of type t."""
        if t.is_float:
            try:
                return "0f%08X" % struct.unpack("<I", struct.pack("<f", value))[0] if t == f32 else "0d%016X" % struct.unpack("<Q", struct.pack("<d", value))[0]
            except OverflowError:
                self.error(node, f"{value} is too large for {t}")
        if isinstance(value, float) and not value.is_integer():
            self.error(node, f"{value} where {t} is needed: use int()")
        if not -(1 << t.bits - 1) <= value < 1 << t.bits - (t.kind == "i"):
            self.error(node, f"{value} does not fit into {t}")
        return str(int(value))

    def in_register(self, v, t):
        """First operands must be registers."""
        if v.startswith("%"):
            return v
        r = self.reg(t)
        self.move(t, r, v)
        return r

    def move(self, t, to, value):
        self.emit("mov.pred" if t == bool_ else "mov.u16" if t.bits < 32 else f"mov.{'f' if t.is_float else 'u'}{t.bits}", to, value)

    def convert(self, node, v, a, b, explicit=False):
        """v: register or immediate of type a."""
        if a == b or (a.is_int and b.is_int and a.bits == b.bits):
            return v
        if a == bool_:
            return self.result(b, f"selp.{b.kind if b.is_float else 'b'}{max(b.bits, 16)}", self.immediate(node, 1, b), self.immediate(node, 0, b), v)
        v = self.in_register(v, a)
        if b == bool_:
            if a.bits < 32:
                a, v = i32, self.convert(node, v, a, i32)
            return self.result(b, f"setp.{'neu' if a.is_float else 'ne'}.{signed(a)}", v, self.immediate(node, 0, a))
        if a.is_float and b.is_int:
            if not explicit:
                self.error(node, f"a {a} value where {b} is needed: use int() or gw.{b}()")
            return self.result(b, f"cvt.rzi.{signed(b)}.{signed(a)}", v)
        rounding = "rn." if b.is_float and (a.is_int or a.bits > b.bits) else ""
        return self.result(b, f"cvt.{rounding}{signed(b)}.{signed(a)}", v)

    # ---- expressions: value(node, t) is a register or an immediate of type t

    def value(self, node, want=None, explicit=False):
        constant = self.fold(node)
        t = concrete(self.scalar(node, self.type_of(node)))
        want = want or t
        if constant is not None:
            if want == bool_:
                return self.truth(bool(constant))
            return self.immediate(node, int(constant) if explicit and want.is_int and math.isfinite(constant) else constant, want)
        return self.convert(node, self.compute(node, t), t, want, explicit)

    def register(self, node, want=None):
        t = want or concrete(self.type_of(node))
        return self.in_register(self.value(node, t), t)

    def truth(self, value):
        zero = self.in_register("0", i32)
        return self.result(bool_, f"setp.{'eq' if value else 'ne'}.s32", zero, "0")

    def cheap(self, node):
        """May be evaluated although Python would not: no memory access, nothing that can trap, nothing slow."""
        for n in ast.walk(node):
            if isinstance(n, (ast.Div, ast.FloorDiv, ast.Mod, ast.Pow, ast.IfExp)) or (isinstance(n, ast.Subscript) and not self.is_shape(n.value)):
                return False
            if isinstance(n, ast.Call) and not isinstance(f := self.intrinsic(n), Type) and f not in CHEAP:
                return False
        return True

    def compute(self, node, t):
        if isinstance(node, ast.Constant):
            return self.truth(node.value)
        if isinstance(node, ast.Name):
            if node.id not in self.reg_of:
                self.error(node, f"{node.id} is read before it is assigned")
            return self.reg_of[node.id]
        if isinstance(node, ast.BinOp):
            return self.binary(node, t)
        if isinstance(node, ast.UnaryOp):
            if isinstance(node.op, ast.Not):
                return self.result(bool_, "not.pred", self.value(node.operand, bool_))
            v = self.register(node.operand, t)
            if isinstance(node.op, ast.UAdd):
                return v
            if isinstance(node.op, ast.Invert):
                if t.is_float:
                    self.error(node, "~ needs an integer")
                return self.result(t, f"not.{bits(t)}", v)
            return self.result(t, f"neg.{'f' if t.is_float else 's'}{t.bits}", v)
        if isinstance(node, ast.Compare):
            if len(node.ops) > 1 and any(isinstance(n, ast.Call) and self.intrinsic(n) in ATOMICS for n in ast.walk(node)):
                self.error(node, "atomic operations in a chained comparison")
            result, left = None, node.left
            for op, right in zip(node.ops, node.comparators):
                r = self.compare(node, op, left, right)
                result, left = r if result is None else self.result(bool_, "and.pred", result, r), right
            return result
        if isinstance(node, ast.BoolOp):
            conjunction = isinstance(node.op, ast.And)
            result = self.value(node.values[0], bool_)
            if all(self.cheap(v) for v in node.values[1:]):
                for v in node.values[1:]:
                    result = self.result(bool_, "and.pred" if conjunction else "or.pred", result, self.value(v, bool_))
                return result
            out, end = self.reg(bool_), self.label()
            self.move(bool_, out, result)
            for v in node.values[1:]:
                self.emit(f"@{'!' if conjunction else ''}{out} bra", end)
                self.move(bool_, out, self.value(v, bool_))
            self.place(end)
            return out
        if isinstance(node, ast.IfExp):
            if t != bool_ and t.bits >= 32 and self.cheap(node.body) and self.cheap(node.orelse):
                p = self.value(node.test, bool_)
                return self.result(t, f"selp.{'f' if t.is_float else 'b'}{t.bits}", self.value(node.body, t), self.value(node.orelse, t), p)
            out, other, end = self.reg(t), self.label(), self.label()
            self.branch(node.test, other, False)
            self.move(t, out, self.value(node.body, t))
            self.emit("bra.uni", end)
            self.place(other)
            self.move(t, out, self.value(node.orelse, t))
            self.place(end)
            return out
        if isinstance(node, ast.Subscript):
            if self.is_shape(node.value):
                return self.extent(node.value.value, self.constant_index(node.slice))
            address, m = self.address(node.value, node.slice)
            return self.load(address, m)
        return self.call(node, t)

    def compare(self, node, op, left, right):
        t = self.join_all(node, (left, right))
        t = i32 if t == bool_ else concrete(promoted(t))
        names = {ast.Lt: "lt", ast.LtE: "le", ast.Gt: "gt", ast.GtE: "ge", ast.Eq: "eq", ast.NotEq: "neu" if t.is_float else "ne"}
        if type(op) not in names:
            self.error(node, f"{type(op).__name__} is not supported in kernels")
        if t.kind == "u" and any((c := self.fold(n)) is not None and c < 0 for n in (left, right)):
            self.error(node, "an unsigned value is compared with a negative constant")
        return self.result(bool_, f"setp.{names[type(op)]}.{signed(t)}", self.register(left, t), self.value(right, t))

    def binary(self, node, t):
        op, left, right = type(node.op), node.left, node.right
        if t == bool_:
            return self.result(t, {ast.BitAnd: "and", ast.BitOr: "or", ast.BitXor: "xor"}[op] + ".pred", self.value(left, t), self.value(right, t))
        if op is ast.Pow:
            return self.power(node, t)
        if op in (ast.Add, ast.Sub) and (self.fma or t.is_int):
            fused = self.multiply_add(op, left, right, t)
            if fused:
                return fused
        if t.is_float:
            name = {ast.Add: "add", ast.Sub: "sub", ast.Mult: "mul", ast.Div: "div.rn"}.get(op)
            if not name:
                self.error(node, f"{op.__name__} is not supported on {t}")
            if not self.fma and op is not ast.Div:
                name += ".rn"  # without .rn, PTX allows the compiler to fuse
            return self.result(t, f"{name}.{signed(t)}", self.register(left, t), self.value(right, t))
        if op in (ast.FloorDiv, ast.Mod):
            return self.floor_divide(node, t)
        if op in (ast.LShift, ast.RShift):
            count = self.fold(right)
            if count is not None and count < 0:
                self.error(node, "negative shift count")
            return self.result(t, f"shl.{bits(t)}" if op is ast.LShift else f"shr.{signed(t)}", self.register(left, t), self.value(right, u32))
        names = {ast.Add: f"add.{signed(t)}", ast.Sub: f"sub.{signed(t)}", ast.Mult: f"mul.lo.{signed(t)}", ast.BitAnd: f"and.{bits(t)}", ast.BitOr: f"or.{bits(t)}",
                 ast.BitXor: f"xor.{bits(t)}"}
        if op not in names:
            self.error(node, f"{op.__name__} is not supported on {t}")
        return self.result(t, names[op], self.register(left, t), self.value(right, t))

    def multiply_add(self, op, left, right, t):
        """a*b+c, c+a*b, a*b-c or c-a*b as one instruction, or None. Integers: only the sums."""
        subtract = op is ast.Sub
        if subtract and t.is_int:
            return None
        for product, other, first in ((left, right, True), (right, left, False)):
            if not (isinstance(product, ast.BinOp) and isinstance(product.op, ast.Mult) and self.fold(product) is None and concrete(self.type_of(product)) == t):
                continue
            if first:  # keep Python's order of evaluation
                a, b = self.register(product.left, t), self.value(product.right, t)
                c = self.value(other, t)
            else:
                c = self.value(other, t)
                a, b = self.register(product.left, t), self.value(product.right, t)
            if t.is_int:
                return self.result(t, f"mad.lo.{signed(t)}", a, b, c)
            if subtract and first:
                c = self.result(t, f"neg.{signed(t)}", self.in_register(c, t))
            elif subtract:
                a = self.result(t, f"neg.{signed(t)}", a)
            return self.result(t, f"fma.rn.{signed(t)}", a, b, c)
        return None

    def power(self, node, t):
        exponent = self.fold(node.right)
        if exponent in (2, 3, 4):
            multiply = f"mul.rn.{signed(t)}" if t.is_float else f"mul.lo.{signed(t)}"
            a = self.register(node.left, t)
            square = self.result(t, multiply, a, a)
            return square if exponent == 2 else self.result(t, multiply, square, a if exponent == 3 else square)
        if not t.is_float:
            self.error(node, "** on integers needs a constant exponent of 2, 3 or 4")
        return self.library("pow", t, [self.value(node.left, t), self.value(node.right, t)])

    def floor_divide(self, node, t):
        quotient, divisor = isinstance(node.op, ast.FloorDiv), self.fold(node.right)
        if divisor == 0:
            self.error(node, "division by zero")
        a = self.register(node.left, t)
        if divisor is not None and divisor > 0 and divisor & divisor - 1 == 0:  # shifts and masks round down already
            return self.result(t, f"shr.{signed(t)}", a, str(divisor.bit_length() - 1)) if quotient else self.result(t, f"and.{bits(t)}", a, str(divisor - 1))
        b = self.value(node.right, t)
        q = self.result(t, f"{'div' if quotient else 'rem'}.{signed(t)}", a, b)
        if t.kind == "u":
            return q
        # The machine truncates. Correct the result if there is a remainder and its sign differs from the divisor's.
        remainder = self.result(t, f"sub.{signed(t)}", a, self.result(t, f"mul.lo.{signed(t)}", q, b)) if quotient else q
        inexact = self.result(bool_, f"setp.ne.{signed(t)}", remainder, "0")
        opposite = self.result(bool_, f"setp.lt.{signed(t)}", self.result(t, f"xor.{bits(t)}", remainder, b), "0")
        corrected = self.result(t, f"add.{signed(t)}", q, "-1" if quotient else b)
        return self.result(t, f"selp.{bits(t)}", corrected, q, self.result(bool_, "and.pred", inexact, opposite))

    # ---- memory

    def constant_index(self, node):
        k = self.fold(node)
        if not isinstance(k, int):
            self.error(node, "expected a constant integer")
        return k

    def extent(self, name, d):
        m = self.vars[name.id]
        if not m.has_extents:
            self.error(name, f"{name.id} is a ptr() parameter and has no shape: use gw.array()")
        if not -m.ndim <= d < m.ndim:
            self.error(name, f"{name.id} has {m.ndim} dimension(s)")
        return str(m.shape[d]) if m.shape else self.shape_of[name.id][d % m.ndim]

    def address(self, name, index):
        """[register+offset] of an element. Positions are computed with 32 bits unless an index has 64."""
        m = self.vars.get(name.id) if isinstance(name, ast.Name) else None
        if not isinstance(m, Memory):
            self.error(name, f"{ast.unparse(name)} is not an array of this kernel")
        index = index.elts if isinstance(index, ast.Tuple) else [index]
        if len(index) != m.ndim:
            self.error(name, f"{name.id} has {m.ndim} dimension(s), but {len(index)} index(es) are given")
        types = []
        for x in index:
            t = self.type_of(x)
            if isinstance(t, Memory) or not t.is_int:
                self.error(x, f"index {ast.unparse(x)} is not an integer")
            if (k := self.fold(x)) is not None and k < 0:
                self.error(x, "negative indices do not count from the end in kernels")
            types.append(t)
        t = i64 if any(x.bits == 64 for x in types) else i32

        # A constant part of the last index goes into the offset of the instruction.
        offset, last = self.fold(index[-1]), index[-1]
        if offset is not None:
            last = None
        else:
            offset = 0
            if isinstance(last, ast.BinOp) and isinstance(last.op, (ast.Add, ast.Sub)) and promoted(concrete(types[-1])).kind == "i" and isinstance(k := self.fold(last.right), int):
                offset, last = k if isinstance(last.op, ast.Add) else -k, last.left

        position = None
        for d, x in enumerate(index):
            v = self.value(last if d == m.ndim - 1 else x, t) if d < m.ndim - 1 or last is not None else None
            if position is not None:
                e = self.extent(name, d)
                e = self.convert(name, e, i32, t) if e.startswith("%") else e
                position = self.in_register(position, t)
                position = self.result(t, f"mad.lo.{signed(t)}", position, e, v) if v is not None else self.result(t, f"mul.lo.{signed(t)}", position, e)
            else:
                position = v
        base, size = self.reg_of[name.id], m.elem.size
        if position is not None:
            position = self.in_register(position, t)
            scaled = self.result(i64, "mul.wide.s32", position, str(size)) if t == i32 else self.result(i64, "mul.lo.s64", position, str(size))
            base = self.result(i64, "add.s64", base, scaled)
        return f"[{base}+{offset * size}]" if offset else f"[{base}]", m

    def load(self, address, m):
        t = m.elem
        return self.result(t, f"ld.{m.space}.{signed(t) if t.is_float or t.bits < 32 else 'u%d' % t.bits}", address)

    def store(self, address, m, v):
        t = m.elem
        self.emit(f"st.{m.space}.{'f' if t.is_float else 'u'}{t.bits}", address, self.in_register(v, t))

    # ---- calls

    def dimension(self, call):
        d = self.constant_index(call.args[0]) if call.args else 0
        if d not in (0, 1, 2):
            self.error(call, "dimensions are 0 (x), 1 (y) and 2 (z)")
        return d

    def once(self, key, op, *operands):
        """An i32 value computed at the start of the kernel."""
        if key not in self.cached:
            self.cached[key] = self.reg(i32)
            self.entry.append(f"\t{op} \t{', '.join((self.cached[key], *operands))};")
        return self.cached[key]

    def special(self, name, d):
        return self.once((name, d), "mov.u32", f"%{name}.{'xyz'[d]}")

    def library(self, name, t, operands):
        symbol = f"__gw_{name}{'f' if t == f32 else ''}"
        b = bits(t)
        self.externs[symbol] = f".extern .func (.param .{b} r) {symbol}({', '.join(f'.param .{b} a{i}' for i in range(len(operands)))});"
        operands = [self.in_register(v, t) for v in operands]
        out = self.reg(t)
        self.code.append("\t{")
        for i, v in enumerate(operands):
            self.code.append(f"\t.param .{b} p{i};")
            self.emit(f"st.param.{b}", f"[p{i}]", v)
        self.code.append(f"\t.param .{b} r;")
        self.emit("call.uni", "(r)", symbol, f"({', '.join(f'p{i}' for i in range(len(operands)))})")
        self.emit(f"ld.param.{b}", out, "[r]")
        self.code.append("\t}")
        return out

    def call(self, node, t, unused=False):
        f, args = self.intrinsic(node), node.args
        if isinstance(f, Type) or f in ("int", "float"):
            if t == f16:
                self.error(node, "f16 is not supported in kernels")
            return self.value(args[0], t, explicit=True)
        if f in SPECIAL_REGISTERS:
            return self.special(SPECIAL_REGISTERS[f], self.dimension(node))
        if f == "global_id":
            d = self.dimension(node)
            return self.once(("global_id", d), "mad.lo.s32", self.special("ctaid", d), self.special("ntid", d), self.special("tid", d))
        if f == "global_size":
            d = self.dimension(node)
            return self.once(("global_size", d), "mul.lo.s32", self.special("nctaid", d), self.special("ntid", d))
        if f == "lane_id":
            return self.once("lane_id", "mov.u32", "%laneid")
        if f == "len":
            self.array_argument(node)
            return self.extent(args[0], 0)
        if f in ATOMICS:
            return self.atomic(node, ATOMICS[f], unused)
        if f in ("popcount", "clz"):
            a = concrete(promoted(self.type_of(args[0])))
            if not a.is_int:
                self.error(node, f"{f}() needs an integer")
            return self.result(i32, f"{'popc' if f == 'popcount' else 'clz'}.{bits(a)}", self.register(args[0], a))
        if f in ("min", "max"):
            r = self.register(args[0], t)
            for a in args[1:]:
                r = self.result(t, f"{f}.{signed(t)}", r, self.value(a, t))
            return r
        if f == "abs":
            v = self.register(args[0], t)
            return v if t.kind == "u" else self.result(t, f"abs.{signed(t)}", v)
        if f == "sqrt":
            return self.result(t, f"sqrt.rn.{signed(t)}", self.register(args[0], t))
        if f in ROUNDINGS:
            return self.result(t, f"cvt.{ROUNDINGS[f]}.{signed(t)}.{signed(t)}", self.register(args[0], t))
        if f == "fma":
            return self.result(t, f"fma.rn.{signed(t)}", self.register(args[0], t), self.value(args[1], t), self.value(args[2], t))
        return self.library(f, t, [self.value(a, t) for a in args])

    def atomic(self, node, op, unused):
        m = self.array_argument(node)
        t = m.elem
        if t.bits < 32 or m.space == "local":
            self.error(node, f"atomic operations on {m.space} {t}")
        if t.is_float and op != "add":
            self.error(node, f"atomic {op} on {t}: only atomic_add works on floats")
        address, _ = self.address(node.args[0], node.args[1])
        operands = [self.in_register(self.value(a, t), t) for a in node.args[2:]]
        suffix = f"{m.space}.{op}.{bits(t) if op in ('and', 'or', 'exch', 'cas') else signed(t)}"
        if op == "add" and t == i64:
            suffix = f"{m.space}.add.u64"  # there is no .s64, and two's complement does not care
        if unused and op not in ("exch", "cas"):
            self.emit(f"red.{suffix}", address, *operands)  # tells the engine that nobody sees the order
            return None
        return self.result(t, f"atom.{suffix}", address, *operands)

    # ---- statements

    def assign_name(self, name, v):
        t = self.vars[name]
        if name not in self.reg_of:
            self.reg_of[name] = self.reg(t)
        self.move(t, self.reg_of[name], v)

    def target_type(self, target):
        if isinstance(target, ast.Name):
            return self.vars[target.id]
        if isinstance(target, ast.Subscript):
            return self.type_of(target)
        self.error(target, f"cannot assign to {ast.unparse(target)}")

    def assign(self, target, v):
        if isinstance(target, ast.Name):
            self.assign_name(target.id, v)
        else:
            address, m = self.address(target.value, target.slice)
            self.store(address, m, v)

    def assignment(self, targets, value):
        target = targets[0]
        if isinstance(target, ast.Tuple):  # all values are computed before any is assigned
            if len(targets) > 1:
                self.error(target, "chained tuple assignment")
            values = []
            for t, v in zip(target.elts, value.elts):
                kind = self.target_type(t)
                r = self.value(v, kind)
                if r in self.reg_of.values():
                    copy = self.reg(kind)
                    self.move(kind, copy, r)
                    r = copy
                values.append(r)
            for t, v in zip(target.elts, values):
                self.assign(t, v)
        elif isinstance(value, ast.Call) and self.intrinsic(value) in ("shared", "local"):
            if len(targets) > 1:
                self.error(target, "one name per array")
        elif len(targets) == 1:
            self.assign(target, self.value(value, self.target_type(target)))
        else:  # a = b = value
            t = concrete(self.type_of(value))
            v = self.in_register(self.value(value, t), t)
            for target in targets:
                if isinstance(target, ast.Tuple):
                    self.error(target, "chained tuple assignment")
                self.assign(target, self.convert(value, v, t, self.target_type(target)))

    def augmented(self, s):
        if isinstance(s.target, ast.Name):
            self.assign_name(s.target.id, self.value(ast.copy_location(ast.BinOp(s.target, s.op, s.value), s), self.vars[s.target.id]))
            return
        address, m = self.address(s.target.value, s.target.slice)  # computed once, as in Python
        self.vars[_ELEMENT], self.reg_of[_ELEMENT] = m.elem, self.load(address, m)
        operation = ast.copy_location(ast.BinOp(ast.copy_location(ast.Name(_ELEMENT, ast.Load()), s), s.op, s.value), s)
        self.store(address, m, self.value(operation, m.elem))
        del self.vars[_ELEMENT], self.reg_of[_ELEMENT]

    def branch(self, test, target, when):
        """Jumps to target if test is `when`, evaluating no more than Python does."""
        if isinstance(test, ast.UnaryOp) and isinstance(test.op, ast.Not):
            return self.branch(test.operand, target, not when)
        if isinstance(test, ast.BoolOp) and not all(self.cheap(v) for v in test.values[1:]):
            if isinstance(test.op, ast.And) != when:  # one operand decides
                for v in test.values:
                    self.branch(v, target, when)
            else:
                skip = self.label()
                for v in test.values[:-1]:
                    self.branch(v, skip, not when)
                self.branch(test.values[-1], target, when)
                self.place(skip)
            return None
        self.emit(f"@{'' if when else '!'}{self.value(test, bool_)} bra", target)
        return None

    def block(self, body):
        for s in body:
            self.statement(s)
            if isinstance(s, (ast.Return, ast.Break, ast.Continue)):
                break  # the rest cannot be reached

    def statement(self, s):
        if isinstance(s, ast.Assign):
            self.assignment(s.targets, s.value)
        elif isinstance(s, ast.AnnAssign):
            if s.value:
                self.assignment([s.target], s.value)
        elif isinstance(s, ast.AugAssign):
            self.augmented(s)
        elif isinstance(s, ast.If):
            otherwise, end = self.label(), self.label()
            self.branch(s.test, otherwise, False)
            self.block(s.body)
            if s.orelse:
                self.emit("bra.uni", end)
            self.place(otherwise)
            self.block(s.orelse)
            self.place(end)
        elif isinstance(s, ast.While):
            self.while_loop(s)
        elif isinstance(s, ast.For):
            self.for_loop(s)
        elif isinstance(s, ast.Break):
            self.emit("bra", self.loops[-1][1])
        elif isinstance(s, ast.Continue):
            self.emit("bra", self.loops[-1][0])
        elif isinstance(s, ast.Return):
            if s.value is not None:
                self.error(s, "kernels return nothing: write results to an array")
            self.code.append("\tret;")
        elif isinstance(s, ast.Expr) and isinstance(s.value, ast.Constant):
            pass  # docstring
        elif isinstance(s, ast.Expr) and isinstance(s.value, ast.Call):
            f = self.intrinsic(s.value)
            if f == "barrier":
                self.emit("bar.sync", "0")
            elif f == "mem_fence":
                self.code.append("\tmembar.gl;")
            elif f in ATOMICS:
                self.call(s.value, self.type_of(s.value), unused=True)
            else:
                self.error(s, "this statement has no effect")
        elif not isinstance(s, ast.Pass):
            self.error(s, f"{type(s).__name__} statements are not supported in kernels")

    def while_loop(self, s):
        """Test at the bottom, preceded by a guard: the shape loop analyses like best."""
        if s.orelse:
            self.error(s, "while/else is not supported in kernels")
        top, again, end = self.label(), self.label(), self.label()
        forever = isinstance(s.test, ast.Constant) and s.test.value
        if not forever:
            self.branch(s.test, end, False)
        self.place(top)
        self.loops.append((again, end))
        self.block(s.body)
        self.loops.pop()
        self.place(again)
        if forever:
            self.emit("bra.uni", top)
        else:
            self.branch(s.test, top, True)
        self.place(end)

    def for_loop(self, s):
        if s.orelse:
            self.error(s, "for/else is not supported in kernels")
        a = s.iter.args
        start, stop = (ast.copy_location(ast.Constant(0), s), a[0]) if len(a) == 1 else (a[0], a[1])
        step = self.fold(a[2]) if len(a) == 3 else 1
        if not step:
            self.error(s, "the step of range() must be a constant other than 0")
        t = self.vars[s.target.id]
        counter = self.reg(t)  # not the variable itself: the body may assign to that
        self.move(t, counter, self.value(start, t))
        limit = self.value(stop, t)
        if limit.startswith("%"):  # evaluated once, before the loop
            limit, v = self.reg(t), limit
            self.move(t, limit, v)
        top, again, end = self.label(), self.label(), self.label()
        finished = self.result(bool_, f"setp.{'ge' if step > 0 else 'le'}.{signed(t)}", counter, limit)
        self.emit(f"@{finished} bra", end)
        self.place(top)
        self.assign_name(s.target.id, counter)
        self.loops.append((again, end))
        self.block(s.body)
        self.loops.pop()
        self.place(again)
        self.emit(f"add.{signed(t)}", counter, counter, str(step))
        more = self.result(bool_, f"setp.{'lt' if step > 0 else 'gt'}.{signed(t)}", counter, limit)
        self.emit(f"@{more} bra", top)
        self.place(end)

    # ---- the kernel

    def signature(self):
        """What _core.Kernel needs: (kind, element format, ndim) per Python argument."""
        return tuple(("value", t.format, 0) if isinstance(t, Type) else ("array", t.elem.format, t.ndim) if isinstance(t, array) else ("ptr", t.elem.format, 0)
                     for _, t in self.parameters)

    def translate(self):
        self.infer()
        parameters, prologue = [], []

        def parameter(t, declared):
            name = f"{self.name}_param_{len(parameters)}"
            parameters.append(f"\t.param .{declared} {name}")
            r = self.reg(t)
            prologue.append(f"\tld.param.{declared} \t{r}, [{name}];")
            return r

        self.code = prologue  # conversions of parameters go here too
        for name, t in self.parameters:
            if isinstance(t, Type):
                r = parameter(t, f"{t.kind if t.is_float else 'u'}{t.bits}")
                final = self.vars[name]
                if final != t:  # assigned to with a wider type
                    r = self.convert(self.tree, r, t, final)
                self.reg_of[name] = r
            else:
                self.reg_of[name] = self.result(i64, "cvta.to.global.u64", parameter(i64, "u64"))
                if isinstance(t, array):
                    self.shape_of[name] = [parameter(i32, "u32") for _ in range(t.ndim)]
        declarations = []
        for variable, symbol in self.declarations:
            m = self.vars[variable]
            declarations.append(f"\t.{m.space} .align {max(m.elem.size, 4)} .b8 {symbol}[{m.elem.size * math.prod(m.shape)}];")
            self.reg_of[variable] = self.result(i64, "mov.u64", symbol)
        self.code = []
        self.block(self.tree.body)
        self.code.append("\tret;")
        classes = {"%p": "pred", "%rs": "b16", "%r": "b32", "%rd": "b64", "%f": "f32", "%fd": "f64"}
        registers = [f"\t.reg .{classes[c]} \t{c}<{n + 1}>;" for c, n in self.registers.items()]
        return "\n".join([".version 7.0", ".target sm_70", ".address_size 64", "", *self.externs.values(), f".visible .entry {self.name}(", ",\n".join(parameters), ")", "{",
                          *registers, *declarations, *prologue, *self.entry, *self.code, "}", ""])
