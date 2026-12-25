"""Near misses for the lifter and every other pattern matcher: a kernel from a well-known family with zero to two small mutations (an index swapped, a bound
off by one, another initial value, step 2, aliased buffers). A matcher that takes "almost GEMM" for GEMM fails here. Mutants that race or leave their
buffers are recognised by the oracle and dropped.
"""
import random
import re

from toolchain import Program

N = 32
LIMIT = {"all": N * N, "rows": N, "half": 512}

# family: (body, number of threads, threads per block). a b: float inputs, c: float output, p q: int inputs, r: int output, h: 32 counters, o: row offsets
FAMILIES = {
    "gemm": ("i32 x=i%n,y=i/n; f32 s=0.f; for(i32 k=0;k<n;k++) s+=a[y*n+k]*b[k*n+x]; c[y*n+x]=s;", "all", 64),
    "gemm-accumulate": ("i32 x=i%n,y=i/n; f32 s=c[i]; for(i32 k=0;k<n;k++) s=FMAF(a[y*n+k],b[k*n+x],s); c[i]=s;", "all", 64),
    "gemm-integer": ("i32 x=i%n,y=i/n; u32 s=0; for(i32 k=0;k<n;k++) s+=(u32)p[y*n+k]*(u32)q[k*n+x]; r[y*n+x]=(i32)s;", "all", 32),
    "gemv": ("f32 s=0.f; for(i32 k=0;k<n;k++) s+=a[i*n+k]*b[k]; c[i]=s;", "rows", 32),
    "convolution": ("i32 x=i%n,y=i/n; if(x<2||y<2||x>=n-2||y>=n-2) return; f32 s=0.f; for(i32 v=0;v<5;v++) for(i32 u=0;u<5;u++) s+=b[v*5+u]*a[(y+v-2)*n+x+u-2]; c[y*n+x]=s;", "all", 64),
    "stencil": ("i32 x=i%n,y=i/n; if(x==0||y==0||x==n-1||y==n-1){c[i]=a[i];return;} c[i]=0.25f*(a[i-1]+a[i+1]+a[i-n]+a[i+n]);", "all", 128),
    "reduce": ("ATOMIC_ADD(&h[0],(u32)p[i]); ATOMIC_MAX(&h[1],(u32)q[i]);", "all", 128),
    "sum-rows": ("f32 s=0.f; for(i32 k=0;k<n;k++) s+=a[i*n+k]; c[i]=s;", "rows", 32),
    "scan": ("u32 s=0; for(i32 k=0;k<=i;k++) s+=(u32)p[k]; r[i]=(i32)s;", "half", 64),
    "histogram": ("ATOMIC_ADD(&h[((u32)p[i]>>3)&31u],1u);", "all", 64),
    "csr": ("f32 s=0.f; for(i32 k=o[i];k<o[i+1];k++) s+=a[k]*b[o[k]&(n*n-1)]; c[i]=s;", "half", 32),
    "transpose": ("i32 x=i%n,y=i/n; c[x*n+y]=a[y*n+x];", "all", 64),
    "argmin": ("f32 m=1e30f; i32 j=0; for(i32 k=0;k<n;k++){ f32 d=(a[i]-b[k])*(a[i]-b[k]); if(d<m){m=d;j=k;} } r[i]=j;", "all", 64),
    "life": ("i32 x=i%n,y=i/n; if(x==0||y==0||x==n-1||y==n-1){r[i]=0;return;} i32 s=0; for(i32 v=-1;v<=1;v++) for(i32 u=-1;u<=1;u++) if(u!=0||v!=0) s+=(p[(y+v)*n+x+u]&1); r[i]=(s==3||(s==2&&(p[i]&1)))?1:0;", "all", 64),
    "axpy": ("c[i]=b[i]*3.f+a[i];", "all", 64),
    "dot": ("SHARED f32 t[64]; t[TIDX()]=a[i]*b[i]; BARRIER(); f32 s=0.f; if(TIDX()==0){ for(i32 k=0;k<64;k++) s+=t[k]; c[CTX()]=s; }", "all", 64),
    "block-scan": ("SHARED u32 t[64]; t[TIDX()]=(u32)p[i]; BARRIER(); u32 s=0; for(u32 k=0;k<=TIDX();k++) s+=t[k]; r[i]=(i32)s;", "all", 64),
    "bitonic": ("i32 j=i^(1<<(q[0]&3)); if(j>i){ i32 u=p[i],v=p[j]; r[i]=u<v?u:v; r[j]=u<v?v:u; }", "all", 64),
}

MUTATIONS = [
    (r"\bk\*n\+x\b", "x*n+k"), (r"\by\*n\+k\b", "k*n+y"), (r"\+=", "-="), (r"s\+=", "s="), (r"k<n", "k<n-1"), (r"k<=", "k<"), (r"k=0;", "k=1;"), (r"k\+\+", "k+=2"),
    (r"=0\.f;", "=1.f;"), (r"s=0;", "s=1;"), (r"s=0\.f;", "s=c[i];"), (r"0\.25f", "0.2499f"), (r"i-1\b", "i-2"), (r"i\+n\b", "i+n+1"), (r"\+u-2", "-u+2"),
    (r"v\*5\+u", "u*5+v"), (r">>3", ">>2"), (r"&31u", "&15u"), (r",1u\)", ",2u)"), (r"d<m", "d<=m"), (r"\(u32\)q", "(u32)(i32)p"), (r"ATOMIC_ADD", "ATOMIC_XOR"),
    (r"==3", "==4"), (r"\[k\]", "[k^1]"), (r"\]=s;", "]=s+1;"), (r"\]=s;", "]+=s;"), (r"\*b\[", "+b["), (r"\bx\*n\+y\b", "x*n+(y^1)"), (r"\*3\.f", "*a[i]"),
    (r"<64", "<63"), (r"\+a\[i\]", "-a[i]"), (r"u<v\?u:v", "u<=v?u:v"), (r"1e30f", "1.f"), (r"i\*n\+k", "k*n+i")]


def generate(seed):
    rng = random.Random(seed * 104729 + 7)
    family = rng.choice(list(FAMILIES))
    body, threads, block = FAMILIES[family]
    threads = LIMIT[threads]
    features = {family}
    names = {x: x.upper() for x in "abcpqr"}
    for _ in range(rng.choice([0, 1, 1, 1, 2])):
        places = [(m, new) for old, new in MUTATIONS for m in re.finditer(old, body)]
        if not places or rng.random() < .08:
            output, source = rng.choice([("c", "a"), ("r", "p"), ("c", "b")])
            names[output] = names[source]
            features.add("aliased")
            continue
        m, new = rng.choice(places)
        body = body[:m.start()] + new + body[m.end():]
        features.add("mutated")
    source = "\n".join([
        '#include "cuda_shim.h"',
        "KERNEL k(const f32* a, const f32* b, f32* c, const i32* p, const i32* q, i32* r, u32* h, const i32* o, i32 n, i32 limit) {",
        "  i32 i = CTX() * NTX() + TIDX();", "  if (i >= limit) return;", *("  " + s for s in split_statements(body)), "}", ""])
    size = 4 * N * N
    offsets = b"".join(min(k * 2, 1023).to_bytes(4, "little") for k in range(N * N)).hex()
    spec = [f"buf A {size} f32 {seed}", f"buf B {size} f32 {seed + 1}", f"buf C {size} f32 {seed + 2}", f"buf P {size} i32s {seed + 3}", f"buf Q {size} i32s {seed + 4}",
            f"buf R {size} zero 0", "buf H 128 zero 0", f"bufhex O {offsets}"]
    for _ in range(rng.choice([1, 1, 2, 3])):
        spec += [f"arg buf {names[x]}" for x in "abcpqr"] + ["arg buf H", "arg buf O", f"arg s32 {N}", f"arg s32 {threads}", f"launch k {-(-threads // block)} 1 1 {block} 1 1"]
    layout = [("A", size, "f32"), ("B", size, "f32"), ("C", size, "f32"), ("P", size, "u32"), ("Q", size, "u32"), ("R", size, "u32"), ("H", 128, "u32"), ("O", size, "u32")]
    return Program(f"liftable{seed}", source, "\n".join(spec) + "\n", layout, features=features, maybe_invalid=True)


def split_statements(body):
    """One statement per line, as reduce.py wants it; only at the top level of parentheses and braces."""
    lines, start, depth = [], 0, 0
    for i, c in enumerate(body):
        depth += (c in "({") - (c in ")}")
        if depth == 0 and c in ";}" and not body[i + 1:].lstrip().startswith("else"):
            lines.append(body[start:i + 1].strip())
            start = i + 1
    return lines
