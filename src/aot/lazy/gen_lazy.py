#!/usr/bin/env python3
"""gen_lazy.py - link against a shared library without loading it at start-up (what other systems call delay loading).

  gen_lazy.py --library libLLVM.so --out stubs.S [--exports names.map] [--load NAME ...] OBJECT_OR_ARCHIVE...

Finds every symbol that the objects need and the library provides, and writes an assembly file that defines them all:
  - a function becomes a stub that jumps through a slot. While the slot is empty it goes to gw_lazy_first_call (lazy_call.S), which loads the library if nobody has,
    looks the function up and fills the slot. Later calls cost a load, a test and an indirect jump. Slots start as zeros, not as addresses, so the
    stubs add no relocation to program start.
  - a variable (vtables, analysis keys, option objects) becomes a placeholder of the same size in memory that is never touched. Code reaches it through the global
    offset table; once the library is loaded, gw::aot::require_library() (lazy.cpp) replaces every address of a placeholder by the real one. So: call
    require_library() before code that uses the library's inline functions.
The result links without the library: no DT_NEEDED entry, no undefined symbol, no symbol lookup at start-up. Link with -Wl,--no-relax, or the linker turns
accesses through the global offset table into direct ones.

--exports NAME writes what a private, smaller build of the library needs (gw_slim_llvm in lazy.cmake): NAME.map, a version script that exports exactly these
symbols, and NAME.rsp, linker options that pull them out of static archives."""
import argparse, os, re, subprocess, sys

def symbols(nm, args):
    out = subprocess.run([nm, "--no-demangle", *args], check=True, text=True, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL).stdout
    for line in out.splitlines():
        parts = line.split()
        if len(parts) >= 2 and len(parts[-2]) == 1:
            yield parts[-1], parts[-2]

def library_symbols(readelf, path):
    """name -> (is_function, size) of the default version of every exported symbol."""
    out = subprocess.run([readelf, "--dyn-syms", "-W", path], check=True, text=True, stdout=subprocess.PIPE).stdout
    table = {}
    for line in out.splitlines():
        p = line.split()                # Num: Value Size Type Bind Vis Ndx Name
        if len(p) < 8 or not p[0][:-1].isdigit() or p[6] == "UND" or p[4] == "LOCAL":
            continue
        name = p[7].split("@")[0]
        if p[3] in ("FUNC", "IFUNC", "OBJECT", "NOTYPE"):
            table[name] = (p[3] in ("FUNC", "IFUNC"), int(p[2], 0))
        elif p[3] == "TLS":
            table[name] = None
    return table

def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--library", required=True)
    ap.add_argument("--load", action="append", default=[], help="file names to try at run time, in this order; default: the library's soname")
    ap.add_argument("--out", required=True)
    ap.add_argument("--exports")
    ap.add_argument("--nm", default="nm")
    ap.add_argument("--readelf", default="readelf")
    ap.add_argument("objects", nargs="+")
    a = ap.parse_args()

    undefined, defined = set(), set()
    for name, kind in symbols(a.nm, ["-g", *a.objects]):
        (undefined if kind in "Uwv" else defined).add(name)
    provided = library_symbols(a.readelf, a.library)
    # Large C++ libraries also export the pieces of the standard library that they instantiated. Those belong to libstdc++.
    standard = re.compile(r"_Z(N|NK|T[VIST]|TI|GVN)?S[astiod]|_Z(nw|na|dl|da)")
    needed = sorted(n for n in undefined - defined if n in provided and not (standard.match(n) and "llvm" not in n))
    if any(provided[n] is None for n in needed):
        sys.exit("gen_lazy: thread-local variables cannot be loaded late: " + ", ".join(n for n in needed if provided[n] is None))
    functions = [n for n in needed if provided[n][0]]
    data = [n for n in needed if not provided[n][0]]
    load = a.load
    if not load:
        dynamic = subprocess.run([a.readelf, "-d", "-W", a.library], check=True, text=True, stdout=subprocess.PIPE).stdout
        m = re.search(r"SONAME.*\[(.*)\]", dynamic)
        load = [m.group(1) if m else os.path.basename(a.library)]

    o = ["# Written by gen_lazy.py. Stubs for %d functions and %d variables of %s." % (len(functions), len(data), os.path.basename(a.library)),
         "    .text", "    .balign 16"]
    for i, n in enumerate(functions):
        o += [f"    .globl {n}", f"    .hidden {n}", f"    .type {n}, @function", f"{n}:",
              f"    movq gw_lazy_slots+{8 * i}(%rip), %r11", "    testq %r11, %r11", "    je 1f", "    jmp *%r11",
              f"1:  pushq ${i}", "    jmp gw_lazy_first_call", f"    .size {n}, . - {n}"]
    o += ['    .section .bss.gw_lazy, "aw", @nobits', "    .balign 64", "gw_lazy_slots:", f"    .zero {8 * len(functions) + 64}", "    .balign 64", "    .globl gw_lazy_placeholders", "    .hidden gw_lazy_placeholders", "gw_lazy_placeholders:"]
    offsets, at = [], 0
    for n in data:
        size = max(16, provided[n][1] + 15 & ~15)
        o += [f"    .globl {n}", f"    .hidden {n}", f"    .type {n}, @object", f"    .size {n}, {provided[n][1]}", f"{n}:", f"    .zero {size}"]
        offsets.append(at)
        at += size
    o += ["    .section .rodata.gw_lazy, \"a\"", "    .balign 8", "gw_lazy_offsets:"] + [f"    .quad {x}" for x in offsets] + [f"    .quad {at}"]
    o += ["gw_lazy_function_names:"] + [f'    .asciz "{n}"' for n in functions]
    o += ["gw_lazy_data_names:"] + [f'    .asciz "{n}"' for n in data]
    o += ["gw_lazy_load:"] + [f'    .asciz "{n}"' for n in load] + ['    .asciz ""']
    # The one symbol lazy.cpp refers to, weakly: programs that link the library the ordinary way do not have it.
    o += ['    .section .data.rel.ro.gw_lazy, "aw"', "    .balign 8", "    .globl gw_lazy_table", "    .hidden gw_lazy_table", "gw_lazy_table:",
          f"    .quad {len(functions)}, {len(data)}", "    .quad gw_lazy_slots, gw_lazy_function_names", "    .quad gw_lazy_placeholders, gw_lazy_offsets, gw_lazy_data_names",
          "    .quad gw_lazy_load", '    .section .note.GNU-stack, "", @progbits', ""]
    with open(a.out + ".tmp", "w") as f:
        f.write("\n".join(o))
    os.replace(a.out + ".tmp", a.out)
    if a.exports:
        with open(a.exports + ".map", "w") as f:
            f.write("{\n  global:\n" + "".join(f"    {n};\n" for n in needed) + "  local: *;\n};\n")
        with open(a.exports + ".rsp", "w") as f:
            f.write("".join(f"-Wl,-u,{n}\n" for n in needed))
    print(f"gen_lazy: {len(functions)} functions and {len(data)} variables of {os.path.basename(a.library)} are loaded on demand")

main()
