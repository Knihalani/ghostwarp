// product.h with vectors of 512 bits.
static constexpr int kVectorBytes = 64;
#include "lift/kernels/product_impl.h"

namespace gw::lift {
void product_avx512(const Product& p, int64_t first, int64_t last, void* workspace) { product_any(p, first, last, workspace); }
}  // namespace gw::lift
