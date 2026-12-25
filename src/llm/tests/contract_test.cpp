#include <cmath>
#include <vector>

#include "ghostwarp/llm.h"
#include "support/gw_test.h"

TEST(LlmContract, OneTokenAtATimeEqualsOneBatch) {
  gwLlmConfig c{};
  c.struct_size = sizeof c; c.layers = 2; c.hidden = 64; c.ffn = 128; c.heads = 4; c.kv_heads = 2; c.head_dim = 16; c.vocab = 97;
  c.max_positions = 32; c.max_sequences = 2; c.rope_theta = 10000; c.norm_eps = 1e-5f; c.weight_bits = 32;
  gwLlm m;
  const gwResult r = gwLlmCreateRandom(&m, &c, 1);
  GW_SKIP_IF_STUB(r);
  ASSERT_EQ(r, GW_OK);
  const int32_t tok[5] = {3, 14, 15, 92, 6};
  std::vector<float> a(97), b(97);
  uint32_t s0 = 0, s1 = 1, five = 5, one = 1;
  const int32_t* p = tok;
  ASSERT_EQ(gwLlmAppend(m, 1, &s0, &five, &p, a.data(), nullptr), GW_OK);
  for (int i = 0; i < 5; i++) { p = tok + i; ASSERT_EQ(gwLlmAppend(m, 1, &s1, &one, &p, b.data(), nullptr), GW_OK); }
  for (int i = 0; i < 97; i++) EXPECT_NEAR(a[i], b[i], 1e-3 * (1 + std::fabs(a[i])));
  EXPECT_EQ(gwLlmDestroy(m), GW_OK);
}
