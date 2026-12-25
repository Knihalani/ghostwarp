#include "asmkern/asmkern.h"

#include "base/cpu.h"

// Name of the entry in Kernels, symbol suffix, function type, lowest tier, and which version kernels() uses. Asm only where it was measurably faster than what the
// compiler makes of the same algorithm; gen/tuned.json has the figures. A tie goes to the intrinsics.
#define GWA_KERNELS(X) \
  X(sgemm_14x32, sgemm_14x32, gwa_gemm_fn, Avx512Base, Cxx) \
  X(dgemm_14x16, dgemm_14x16, gwa_gemm_fn, Avx512Base, Cxx) \
  X(star_jacobi, star_jacobi, gwa_star_fn, Avx512Base, Asm) \
  X(star_heat5, star_heat5, gwa_star_fn, Avx512Base, Asm) \
  X(life_b3s23, life_b3s23, gwa_life_fn, Avx512, Cxx) \
  X(scatter_pack, scatter_pack, gwa_scatter_pack_fn, Avx512Base, Asm) \
  X(scatter_kv, scatter_kv, gwa_scatter_kv_fn, Avx512Base, Asm) \
  X(scatter_unpack, scatter_unpack, gwa_scatter_unpack_fn, Avx512Base, Cxx) \
  X(scatter_keys, scatter_keys, gwa_scatter_keys_fn, Avx512Base, Asm) \
  X(exp_f32, exp_f32, gwa_map_fn, Avx512Base, Asm) \
  X(log_f32, log_f32, gwa_map_fn, Avx512Base, Cxx) \
  X(sin_f32, sin_f32, gwa_map_fn, Avx512Base, Asm) \
  X(smm_f32[2], smm2_f32, gwa_smm_fn, Avx512Base, Asm) \
  X(smm_f32[3], smm3_f32, gwa_smm_fn, Avx512Base, Cxx) \
  X(smm_f32[4], smm4_f32, gwa_smm_fn, Avx512Base, Cxx) \
  X(smm_f32[6], smm6_f32, gwa_smm_fn, Avx512Base, Asm) \
  X(smm_f32[8], smm8_f32, gwa_smm_fn, Avx512Base, Cxx) \
  X(smm_f32[12], smm12_f32, gwa_smm_fn, Avx512Base, Asm) \
  X(smm_f32[16], smm16_f32, gwa_smm_fn, Avx512Base, Cxx) \
  X(smm_f64[3], smm3_f64, gwa_smm_fn, Avx512Base, Asm) \
  X(smm_f64[4], smm4_f64, gwa_smm_fn, Avx512Base, Cxx) \
  X(smm_f64[6], smm6_f64, gwa_smm_fn, Avx512Base, Asm) \
  X(smm_f64[8], smm8_f64, gwa_smm_fn, Avx512Base, Asm)

#define DECLARE(entry, sym, type, tier, winner) extern "C" __attribute__((visibility("hidden"))) std::remove_pointer_t<type> gwa_##sym, gwi_##sym;
#include <type_traits>
GWA_KERNELS(DECLARE)
extern "C" __attribute__((visibility("hidden"))) void gwi_gemm_i8x6(const gwa_i8x6_call*);

namespace gw::asmkern {
namespace {
enum Pick { Asm, Cxx, Best };
template <Pick P> Kernels make() {
  Kernels k;
  const Isa have = isa();
#define ENTRY(entry, sym, type, tier, winner) if (have >= Isa::tier) k.entry = (P == Best ? winner : P) == Asm ? gwa_##sym : gwi_##sym;
  GWA_KERNELS(ENTRY)
#undef ENTRY
  if (have >= Isa::Amx) k.gemm_i8x6 = gwi_gemm_i8x6;
  return k;
}
}  // namespace

const Kernels& assembled() { static const Kernels k = make<Asm>(); return k; }
const Kernels& compiled() { static const Kernels k = make<Cxx>(); return k; }
const Kernels& kernels() { static const Kernels k = make<Best>(); return k; }

}  // namespace gw::asmkern
