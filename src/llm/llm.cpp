// Stub: every call returns "not implemented". docs/research/llm-overdrive.md describes the prototype.
#include "ghostwarp/llm.h"

#include "base/status.h"

static gwResult todo(const char* what) { return gw::set_error(gw::not_implemented(what)); }

extern "C" {
gwResult gwLlmLoad(gwLlm*, const char*, uint32_t, uint32_t, uint32_t) { return todo("gwLlmLoad"); }
gwResult gwLlmCreateRandom(gwLlm*, const gwLlmConfig*, uint64_t) { return todo("gwLlmCreateRandom"); }
gwResult gwLlmDestroy(gwLlm) { return todo("gwLlmDestroy"); }
gwResult gwLlmGetConfig(gwLlm, gwLlmConfig*) { return todo("gwLlmGetConfig"); }
gwResult gwLlmAppend(gwLlm, uint32_t, const uint32_t*, const uint32_t*, const int32_t* const*, float*, int32_t*) { return todo("gwLlmAppend"); }
gwResult gwLlmTree(gwLlm, uint32_t, uint32_t, const int32_t*, const int32_t*, int32_t*) { return todo("gwLlmTree"); }
gwResult gwLlmCommit(gwLlm, uint32_t, uint32_t, const uint32_t*) { return todo("gwLlmCommit"); }
gwResult gwLlmLength(gwLlm, uint32_t, uint32_t*) { return todo("gwLlmLength"); }
gwResult gwLlmTruncate(gwLlm, uint32_t, uint32_t) { return todo("gwLlmTruncate"); }
}
