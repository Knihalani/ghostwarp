#include "aot/codec.h"

namespace gw::aot {
namespace {

// If one of these fires, a field was added to a frozen struct: extend encode() and decode(), then bump kImageVersion.
static_assert(sizeof(ParamInfo) == 16 && sizeof(Slot) == 12 && sizeof(jit::Tile) == 6 && sizeof(jit::Guard) == 24);
static_assert(sizeof(jit::CompileSpec) == 88 && sizeof(jit::CodeTraits) == 96 && sizeof(KernelInfo) == 160);

void put_guards(const std::vector<jit::Guard>& v, Writer& w) {
  w.put(uint32_t(v.size()));
  for (const jit::Guard& g : v) { w.put(g.kind); w.put(g.a); w.put(g.b); w.put(g.value); w.put(g.value2); }
}
void get_guards(Reader& r, std::vector<jit::Guard>* v) {
  v->resize(r.count(21));
  for (jit::Guard& g : *v) { r.get(g.kind); r.get(g.a); r.get(g.b); r.get(g.value); r.get(g.value2); }
}

// Applies f to every flag, in a fixed order, for reading and writing alike.
template <class K, class F> void each_flag(K& k, F f) {
  f(k.uses_barrier); f(k.uses_shared); f(k.uses_warp_ops); f(k.uses_atomics); f(k.uses_ordered_atomics); f(k.uses_f64); f(k.uses_f16);
  f(k.uses_recursion); f(k.may_spin); f(k.host_visible_effects); f(k.gid_only); f(k.extent_free); f(k.contracted);
}

}  // namespace

void encode(const KernelInfo& k, Writer& w) {
  w.text(k.name);
  w.put(uint32_t(k.params.size()));
  for (const ParamInfo& p : k.params) { w.put(p.offset); w.put(p.size); w.put(p.align); w.put(p.kind); }
  w.put(k.param_bytes); w.put(k.static_shared); w.put(k.local_bytes);
  for (int i = 0; i < 3; i++) { w.put(k.max_block[i]); w.put(k.required_block[i]); }
  w.put(uint32_t(k.globals.size()));
  for (const std::string& g : k.globals) w.text(g);
  w.put(uint32_t(k.slots.size()));
  for (const Slot& s : k.slots) { w.put(s.source); w.put(s.kind); w.put(s.size); w.put(s.index); w.put(s.offset); }
  uint32_t flags = 0, bit = 0;
  each_flag(k, [&](bool b) { flags |= uint32_t(b) << bit++; });
  w.put(flags);
  w.put(k.ftz);
}

bool decode(Reader& r, KernelInfo* k) {
  k->name = r.text();
  k->params.resize(r.count(13));
  for (ParamInfo& p : k->params) { r.get(p.offset); r.get(p.size); r.get(p.align); r.get(p.kind); }
  r.get(k->param_bytes); r.get(k->static_shared); r.get(k->local_bytes);
  for (int i = 0; i < 3; i++) { r.get(k->max_block[i]); r.get(k->required_block[i]); }
  k->globals.resize(r.count(4));
  for (std::string& g : k->globals) g = r.text();
  k->slots.resize(r.count(9));
  for (Slot& s : k->slots) { r.get(s.source); r.get(s.kind); r.get(s.size); r.get(s.index); r.get(s.offset); }
  uint32_t flags = r.get<uint32_t>(), bit = 0;
  each_flag(*k, [&](bool& b) { b = flags >> bit++ & 1; });
  r.get(k->ftz);
  return r.ok();
}

void encode(const jit::CompileSpec& s, Writer& w) {
  w.put(s.backend); w.put(s.isa); w.put(uint8_t(s.fp16)); w.put(uint8_t(s.bf16)); w.put(s.entries); w.put(s.contract);
  w.put(s.tile.lanes); w.put(s.tile.parts); w.put(s.tile.rows); w.put(s.tile.axis); w.put(s.tile.row_axis); w.put(uint8_t(s.tile.whole_block));
  w.put(s.block); w.put(s.grid);
  put_guards(s.guards, w);
  w.put(s.inline_budget); w.put(uint8_t(s.nt)); w.put(s.prefetch_bytes); w.put(s.strip); w.put(s.loop_mode); w.put(s.effort);
}

bool decode(Reader& r, jit::CompileSpec* s) {
  r.get(s->backend); r.get(s->isa); s->fp16 = r.get<uint8_t>(); s->bf16 = r.get<uint8_t>(); r.get(s->entries); r.get(s->contract);
  r.get(s->tile.lanes); r.get(s->tile.parts); r.get(s->tile.rows); r.get(s->tile.axis); r.get(s->tile.row_axis); s->tile.whole_block = r.get<uint8_t>();
  r.get(s->block); r.get(s->grid);
  get_guards(r, &s->guards);
  r.get(s->inline_budget); s->nt = r.get<uint8_t>(); r.get(s->prefetch_bytes); r.get(s->strip); r.get(s->loop_mode); r.get(s->effort);
  return r.ok();
}

void encode(const jit::CodeTraits& t, Writer& w) {
  put_guards(t.guards, w);
  w.put(t.used_contract);
  for (uint32_t c : t.chunk) w.put(c);
  w.put(t.max_threads_per_call); w.put(t.frame_fixed); w.put(t.frame_per_block_thread); w.put(t.frame_per_call_thread);
  w.text(t.notes);
}

bool decode(Reader& r, jit::CodeTraits* t) {
  get_guards(r, &t->guards);
  r.get(t->used_contract);
  for (uint32_t& c : t->chunk) r.get(c);
  r.get(t->max_threads_per_call); r.get(t->frame_fixed); r.get(t->frame_per_block_thread); r.get(t->frame_per_call_thread);
  t->notes = r.text();
  return r.ok();
}

void encode(const ProgramInfo& p, Writer& w) {
  w.put(p.contract);
  w.put(uint32_t(p.kernels.size()));
  for (const std::string& k : p.kernels) w.text(k);
  w.put(uint32_t(p.variables.size()));
  for (const ProgramInfo::Variable& v : p.variables) {
    w.text(v.name); w.put(v.size); w.put(v.align); w.put(uint8_t(v.is_const)); w.put(uint8_t(v.is_managed));
    w.bytes(v.init.data(), v.init.size());
    w.put(uint32_t(v.relocs.size()));
    for (const auto& x : v.relocs) { w.put(x.offset); w.text(x.symbol); w.put(x.addend); w.put(x.token); }
  }
}

bool decode(Reader& r, ProgramInfo* p) {
  r.get(p->contract);
  p->kernels.resize(r.count(4));
  for (std::string& k : p->kernels) k = r.text();
  p->variables.resize(r.count(26));
  for (ProgramInfo::Variable& v : p->variables) {
    v.name = r.text(); r.get(v.size); r.get(v.align); v.is_const = r.get<uint8_t>(); v.is_managed = r.get<uint8_t>();
    const std::string_view init = r.text();
    v.init.assign(init.begin(), init.end());
    v.relocs.resize(r.count(28));
    for (auto& x : v.relocs) { r.get(x.offset); x.symbol = r.text(); r.get(x.addend); r.get(x.token); }
  }
  return r.ok();
}

// Four independent multiply-fold lanes, 32 bytes per step: about as fast as the L2 delivers, so checking a cached kernel costs less than its page faults.
uint64_t checksum(const void* data, size_t n, uint64_t seed) {
  constexpr uint64_t k0 = 0xA0761D6478BD642Full, k1 = 0xE7037ED1A0B428DBull;
  const char* p = static_cast<const char*>(data);
  auto load = [&](size_t at) { uint64_t v; std::memcpy(&v, p + at, 8); return v; };
  auto fold = [](uint64_t a, uint64_t b) { const unsigned __int128 m = static_cast<unsigned __int128>(a) * b; return uint64_t(m) ^ uint64_t(m >> 64); };
  uint64_t a = seed ^ k0, b = seed ^ k1, c = ~seed ^ k0, d = ~seed ^ k1, left = n;
  for (; left >= 64; left -= 64, p += 64) {
    a = fold(load(0) ^ k0, load(8) ^ a);
    b = fold(load(16) ^ k1, load(24) ^ b);
    c = fold(load(32) ^ k0, load(40) ^ c);
    d = fold(load(48) ^ k1, load(56) ^ d);
  }
  char tail[64] = {};
  std::memcpy(tail, p, left);
  p = tail;
  a = fold(load(0) ^ k0, load(8) ^ a);
  b = fold(load(16) ^ k1, load(24) ^ b);
  c = fold(load(32) ^ k0, load(40) ^ c);
  d = fold(load(48) ^ k1, load(56) ^ d);
  return fold(fold(a ^ k1, b ^ n), fold(c ^ k0, d ^ k1) ^ k0);
}

}  // namespace gw::aot
