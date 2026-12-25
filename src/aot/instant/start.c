/* start.c - makes the C start-up code of a static executable skip work whose result is known. Linked by `gwcc --instant` with
 *   -static -Wl,--eh-frame-hdr -Wl,--wrap=__tunables_init -Wl,--wrap=__register_frame_info -Wl,--wrap=__deregister_frame_info
 *
 * Measured on the reference VM, static glibc 2.39, 209 environment variables: 280,000 instructions before main(), half of them in __tunables_init (every variable is
 * compared with every tunable) and 117,000 in __register_frame_info (sorts all unwind tables, once more than needed). CPUID is dealt with by gwinstant after the link.
 *
 * This code runs before relocation, thread-local storage and the stack protector are set up: no library calls, no TLS, no writable statics but `few`.
 */
#include <stddef.h>

typedef char** Environment;
void __real___tunables_init(Environment env);

static int starts_with(const char* s, const char* prefix) {
  while (*prefix) if (*s++ != *prefix++) return 0;
  return 1;
}

/* glibc looks for GLIBC_TUNABLES and for the old names of some tunables, all of which start with MALLOC_ or LD_. */
void __wrap___tunables_init(Environment env) {
  static char* few[64];
  size_t n = 0;
  Environment e;
  for (e = env; *e; e++) {
    if (!starts_with(*e, "GLIBC_") && !starts_with(*e, "MALLOC_") && !starts_with(*e, "LD_")) continue;
    if (n == sizeof few / sizeof *few - 1) { __real___tunables_init(env); return; }
    few[n++] = *e;
  }
  __real___tunables_init(few);
}

/* crtbeginT.o registers the unwind tables of a static executable eagerly. With --eh-frame-hdr the unwinder finds them itself, already sorted, when something is
 * thrown. */
void __wrap___register_frame_info(const void* begin, void* object) { (void)begin; (void)object; }
void* __wrap___deregister_frame_info(const void* begin) { (void)begin; return NULL; }
