/* llm.h - language-model inference engine, C ABI for Python. FROZEN CONTRACT. Module: python (src/llm).
 *
 * One engine = one model plus a fixed number of sequences (KV caches). Calls on one engine must not overlap; different engines share the pool
 * and take turns, also with kernel launches of other host threads. Tokens
 * are int32 ids; tokenisation happens in Python. */
#ifndef GHOSTWARP_LLM_H
#define GHOSTWARP_LLM_H
#include "ghostwarp.h"
#ifdef __cplusplus
extern "C" {
#endif

typedef struct gwLlm_st* gwLlm;
typedef struct gwLlmConfig {
  uint32_t struct_size;
  uint32_t layers, hidden, ffn, heads, kv_heads, head_dim, vocab;
  uint32_t max_positions, max_sequences;
  float rope_theta, norm_eps;
  uint32_t tie_embeddings, qkv_bias;
  uint32_t weight_bits;      /* 4, 8, 16 (bf16) or 32 */
} gwLlmConfig;

/* Loads a directory with config.json + *.safetensors (Llama/Qwen2/Mistral family). weight_bits 0: choose. Quantisation happens here, with all cores. */
GW_API gwResult gwLlmLoad(gwLlm* out, const char* directory, uint32_t weight_bits, uint32_t max_positions, uint32_t max_sequences);
/* Synthetic weights of the given shape, for speed tests and unit tests. */
GW_API gwResult gwLlmCreateRandom(gwLlm* out, const gwLlmConfig* config, uint64_t seed);
GW_API gwResult gwLlmDestroy(gwLlm m);
GW_API gwResult gwLlmGetConfig(gwLlm m, gwLlmConfig* out);
/* Appends tokens[k] (counts[k] of them) to sequence seqs[k], all in one batched pass. logits: null, or nseq x vocab floats for the last token of each
 * sequence. argmax: null, or nseq ids. */
GW_API gwResult gwLlmAppend(gwLlm m, uint32_t nseq, const uint32_t* seqs, const uint32_t* counts, const int32_t* const* tokens, float* logits, int32_t* argmax);
/* Evaluates a tree of draft tokens after sequence seq without committing it: parent[i] < i or -1. argmax[i] = greedy continuation of node i, and argmax[n] that of
 * the committed text. */
GW_API gwResult gwLlmTree(gwLlm m, uint32_t seq, uint32_t n, const int32_t* tokens, const int32_t* parent, int32_t* argmax);
GW_API gwResult gwLlmCommit(gwLlm m, uint32_t seq, uint32_t n, const uint32_t* nodes); /* keep these tree nodes, in path order */
GW_API gwResult gwLlmLength(gwLlm m, uint32_t seq, uint32_t* length);
GW_API gwResult gwLlmTruncate(gwLlm m, uint32_t seq, uint32_t length); /* 0 = reset */

#ifdef __cplusplus
}
#endif
#endif
