#!/usr/bin/env python3
"""Builds nvvm/libdevice/libdevice.10.bc, the device math library that clang links into every CUDA compilation.

usage: build_libdevice.py <clang++> <llvm-as> <output.bc>

Reads the __nv_* prototypes that clang expects (its own __clang_cuda_libdevice_declares.h) and generates a CUDA source with
  (a) bodies for everything that is 1 to 6 PTX instructions,
  (b) for transcendental functions a wrapper around a *pure* external function __gw_<name>. It survives into the PTX as a call, which the engine
      recognises by name and vectorises.
The source is compiled to bitcode without a target CPU, so that it links into a compilation for any sm_XX."""
import os, re, subprocess, sys, tempfile
clang, llvm_as, output = sys.argv[1:4]
resources = subprocess.run([clang, "-print-resource-dir"], capture_output=True, text=True, check=True).stdout.strip()
decl = open(os.path.join(resources, "include", "__clang_cuda_libdevice_declares.h")).read()
protos = []
for m in re.finditer(r"__DEVICE__\s+([\w\s]+?[\s\*]+)(__nv_\w+)\(([^)]*)\)\s*;", re.sub(r"\s+", " ", decl)):
    ret, name, args = m.group(1).strip(), m.group(2), m.group(3)
    a = []
    for x in [x for x in args.split(",") if x.strip() and x.strip() != "void"]:
        mm = re.match(r"\s*(.*?[\s\*])\s*(__\w+)\s*$", x)
        a.append((mm.group(1).strip(), mm.group(2)))
    protos.append((ret, name, a))
B = {}   # name -> body (uses a,b,c,d as arg names)
def f(n, b): B["__nv_" + n] = b
# ---- single-instruction math, foldable by LLVM
for s, t in (("f", "f"), ("", "")):
    for g in ("fabs", "floor", "ceil", "trunc", "rint", "nearbyint", "sqrt"): f(g + s, f"return __builtin_{g}{t}(a);")
    for g in ("fmin", "fmax", "copysign"): f(g + s, f"return __builtin_{g}{t}(a, b);")
    f("fma" + s, f"return __builtin_fma{t}(a, b, c);")
    f("fdim" + s, f"return __builtin_isunordered(a, b) ? a + b : a > b ? a - b : 0;")
f("rsqrtf", "return __nvvm_rsqrt_approx_f(a);"); f("rsqrt", "return __nvvm_rsqrt_approx_d(a);")
R = {"rd": "rm", "rn": "rn", "ru": "rp", "rz": "rz"}
for k, r in R.items():
    for op in ("add", "mul", "div"):
        f(f"f{op}_{k}", f"return __nvvm_{op}_{r}_f(a, b);"); f(f"d{op}_{k}", f"return __nvvm_{op}_{r}_d(a, b);")
    f(f"fsub_{k}", f"return __nvvm_add_{r}_f(a, -b);"); f(f"dsub_{k}", f"return __nvvm_add_{r}_d(a, -b);")
    f(f"frcp_{k}", f"return __nvvm_rcp_{r}_f(a);"); f(f"drcp_{k}", f"return __nvvm_rcp_{r}_d(a);")
    f(f"fsqrt_{k}", f"return __nvvm_sqrt_{r}_f(a);"); f(f"dsqrt_{k}", f"return __nvvm_sqrt_{r}_d(a);")
    f(f"fmaf_{k}", f"return __nvvm_fma_{r}_f(a, b, c);"); f(f"fmaf_ieee_{k}", f"return __nvvm_fma_{r}_f(a, b, c);"); f(f"fma_{k}", f"return __nvvm_fma_{r}_d(a, b, c);")
    f(f"double2float_{k}", f"return __nvvm_d2f_{r}(a);")
    for src, sc in (("float", "f"), ("double", "d")):
        for dst, dc in (("int", "i"), ("uint", "ui"), ("ll", "ll"), ("ull", "ull")):
            f(f"{src}2{dst}_{k}", f"return __nvvm_{sc}2{dc}_{r}(a);")
            f(f"{dst}2{src}_{k}", f"return __nvvm_{dc}2{sc}_{r}(a);")
f("frsqrt_rn", "return (float)__nvvm_rsqrt_approx_d((double)a);")
f("rcp64h", "return __nvvm_rcp_approx_ftz_d(a);")
f("saturatef", "return __nvvm_saturate_f(a);")
# ---- fast variants = PTX .approx instructions
f("fast_sinf", "return __nvvm_sin_approx_ftz_f(a);"); f("fast_cosf", "return __nvvm_cos_approx_ftz_f(a);")
f("fast_tanf", "return __nvvm_div_approx_ftz_f(__nvvm_sin_approx_ftz_f(a), __nvvm_cos_approx_ftz_f(a));")
f("fast_sincosf", "*b = __nvvm_sin_approx_ftz_f(a); *c = __nvvm_cos_approx_ftz_f(a);")
f("fast_log2f", "return __nvvm_lg2_approx_ftz_f(a);")
f("fast_logf", "return __nvvm_lg2_approx_ftz_f(a) * 0.693147180559945309f;")
f("fast_log10f", "return __nvvm_lg2_approx_ftz_f(a) * 0.301029995663981195f;")
f("fast_expf", "return __nvvm_ex2_approx_ftz_f(a * 1.44269504088896341f);")
f("fast_exp10f", "return __nvvm_ex2_approx_ftz_f(a * 3.32192809488736235f);")
f("fast_powf", "return __nvvm_ex2_approx_ftz_f(b * __nvvm_lg2_approx_ftz_f(a));")
f("fast_fdividef", "return __nvvm_div_approx_ftz_f(a, b);")
# ---- integer / bit
for n, b in {
 "abs": "return a < 0 ? (int)-(unsigned)a : a;", "llabs": "return a < 0 ? (long long)-(unsigned long long)a : a;",
 "brev": "return __builtin_bitreverse32(a);", "brevll": "return __builtin_bitreverse64(a);",
 "clz": "return a ? __builtin_clz(a) : 32;", "clzll": "return a ? __builtin_clzll(a) : 64;",
 "popc": "return __builtin_popcount(a);", "popcll": "return __builtin_popcountll(a);",
 "ffs": "return a ? __builtin_ctz(a) + 1 : 0;", "ffsll": "return a ? __builtin_ctzll(a) + 1 : 0;",
 "byte_perm": "return __nvvm_prmt(a, b, c);", "mul24": "return __nvvm_mul24_i(a, b);", "umul24": "return __nvvm_mul24_ui(a, b);",
 "mulhi": "return (int)(((long long)a * b) >> 32);", "umulhi": "return (unsigned)(((unsigned long long)a * b) >> 32);",
 "mul64hi": "return __nvvm_mulhi_ll(a, b);", "umul64hi": "return __nvvm_mulhi_ull(a, b);",
 "max": "return a > b ? a : b;", "min": "return a < b ? a : b;", "umax": "return a > b ? a : b;", "umin": "return a < b ? a : b;",
 "llmax": "return a > b ? a : b;", "llmin": "return a < b ? a : b;", "ullmax": "return a > b ? a : b;", "ullmin": "return a < b ? a : b;",
 "sad": "return (a > b ? (unsigned)a - (unsigned)b : (unsigned)b - (unsigned)a) + c;", "usad": "return (a > b ? a - b : b - a) + c;",
 "hadd": "return (a & b) + ((a ^ b) >> 1);", "rhadd": "return (a | b) - ((a ^ b) >> 1);", "uhadd": "return (a & b) + ((a ^ b) >> 1);", "urhadd": "return (a | b) - ((a ^ b) >> 1);",
 "double2hiint": "return __nvvm_d2i_hi(a);", "double2loint": "return __nvvm_d2i_lo(a);", "hiloint2double": "return __nvvm_lohi_i2d(b, a);",
 "double_as_longlong": "return __nvvm_bitcast_d2ll(a);", "longlong_as_double": "return __nvvm_bitcast_ll2d(a);",
 "float_as_int": "return __nvvm_bitcast_f2i(a);", "float_as_uint": "return __nvvm_bitcast_f2i(a);", "int_as_float": "return __nvvm_bitcast_i2f(a);", "uint_as_float": "return __nvvm_bitcast_i2f(a);",
 "finitef": "return __builtin_isfinite(a);", "isfinited": "return __builtin_isfinite(a);", "isinff": "return __builtin_isinf(a);", "isinfd": "return __builtin_isinf(a);",
 "isnanf": "return __builtin_isnan(a);", "isnand": "return __builtin_isnan(a);", "signbitf": "return __nvvm_bitcast_f2i(a) < 0;", "signbitd": "return __nvvm_d2i_hi(a) < 0;",
 "float2half_rn": "__fp16 h = (__fp16)a; unsigned short r; __builtin_memcpy(&r, &h, 2); return r;", "half2float": "__fp16 h; __builtin_memcpy(&h, &a, 2); return h;",
 "nan": "return __builtin_nan(\"\");", "nanf": "return __builtin_nanf(\"\");",
 "llrintf": "return __nvvm_f2ll_rn(a);", "llrint": "return __nvvm_d2ll_rn(a);",
 # pointer results split into pure scalar pieces so nothing is forced into memory
 "sincosf": "*b = __gw_sinf(a); *c = __gw_cosf(a);", "sincos": "*b = __gw_sin(a); *c = __gw_cos(a);",
 "sincospif": "*b = __gw_sinpif(a); *c = __gw_cospif(a);", "sincospi": "*b = __gw_sinpi(a); *c = __gw_cospi(a);",
 "modff": "float i = __builtin_truncf(a); *b = i; return __builtin_copysignf(__builtin_isinf(a) ? 0.0f : a - i, a);",
 "modf": "double i = __builtin_trunc(a); *b = i; return __builtin_copysign(__builtin_isinf(a) ? 0.0 : a - i, a);",
 "frexpf": "*b = __gw_frexp_expf(a); return __gw_frexp_mantf(a);", "frexp": "*b = __gw_frexp_exp(a); return __gw_frexp_mant(a);",
 "remquof": "*c = __gw_remquo_quof(a, b); return __gw_remainderf(a, b);", "remquo": "*c = __gw_remquo_quo(a, b); return __gw_remainder(a, b);",
 "normf": "float s = 0; for (int i = 0; i < a; i++) s = __builtin_fmaf(b[i], b[i], s); return __builtin_sqrtf(s);",
 "norm": "double s = 0; for (int i = 0; i < a; i++) s = __builtin_fma(b[i], b[i], s); return __builtin_sqrt(s);",
 "rnormf": "float s = 0; for (int i = 0; i < a; i++) s = __builtin_fmaf(b[i], b[i], s); return __nvvm_rsqrt_approx_f(s);",
 "rnorm": "double s = 0; for (int i = 0; i < a; i++) s = __builtin_fma(b[i], b[i], s); return __nvvm_rsqrt_approx_d(s);",
}.items(): f(n, b)
extra = {"__gw_frexp_expf": ("int", ["float"]), "__gw_frexp_mantf": ("float", ["float"]), "__gw_frexp_exp": ("int", ["double"]), "__gw_frexp_mant": ("double", ["double"]),
         "__gw_remquo_quof": ("int", ["float", "float"]), "__gw_remquo_quo": ("int", ["double", "double"])}
out = ["#define D extern \"C\" __attribute__((device))",
       "#define X D __attribute__((const, nothrow))", ""]
body, ext, skipped = [], dict(extra), []
for ret, name, args in protos:
    A = ", ".join(f"{t} {'abcd'[i]}" for i, (t, _) in enumerate(args)); sh = name[5:]
    if name in B: b = B[name]
    elif re.match(r"v(abs|abss|add|avg|cmp|hadd|max|min|neg|negss|sad|set|sub)", sh): skipped.append(sh); continue   # SIMD-in-a-word: clang's header uses inline asm, never calls these
    elif any("*" in t for t, _ in args) or ret == "void": skipped.append(sh); continue
    else:
        ext["__gw_" + sh] = (ret, [t for t, _ in args]); b = f"return __gw_{sh}({', '.join('abcd'[:len(args)])});"
    body.append(f"D __attribute__((always_inline, nothrow)) {ret} {name}({A}) {{ {b} }}")
for n, (r, a) in sorted(ext.items()): out.append(f"X {r} {n}({', '.join(a)});")

with tempfile.TemporaryDirectory() as tmp:
    source, text = os.path.join(tmp, "libdevice.cu"), os.path.join(tmp, "libdevice.ll")
    open(source, "w").write("\n".join(out + [""] + body) + "\n")
    subprocess.run([clang, "-x", "cuda", "--cuda-device-only", "-nocudainc", "-nocudalib", "--cuda-gpu-arch=sm_70", "-O2", "-std=c++17",
                    "-emit-llvm", "-S", source, "-o", text], check=True)
    ll = open(text).read()
    ll = re.sub(r'"target-(cpu|features)"="[^"]*" ?', "", ll)
    ll = re.sub(r"\bconvergent ", "", ll)
    # The version metadata of this compilation would contradict that of the user's (nvvm-reflect-ftz).
    ll = re.sub(r"^!(llvm\.module\.flags|nvvm\.annotations|llvm\.ident) = .*\n", "", ll, flags=re.M)
    open(text, "w").write(ll)
    subprocess.run([llvm_as, text, "-o", output], check=True)
