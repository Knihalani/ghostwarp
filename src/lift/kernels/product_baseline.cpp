// product.h with vectors of 256 bits.
static constexpr int kVectorBytes = 32;
#include "lift/kernels/product_impl.h"

namespace gw::lift {
void product_baseline(const Product& p, int64_t first, int64_t last, void* workspace) { product_any(p, first, last, workspace); }
}  // namespace gw::lift
