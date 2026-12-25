#include "base/env.h"

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "ghostwarp/ghostwarp.h"

extern char** environ;

namespace gw {
namespace {

bool parse_u64(std::string_view v, uint64_t* out, bool suffix = false) {
  std::string s(v);
  char* end;
  errno = 0;
  uint64_t n = std::strtoull(s.c_str(), &end, 0);
  if (end == s.c_str() || errno || s[0] == '-') return false;
  if (suffix && *end) {
    int shift = 0;
    switch (*end++ | 32) { case 'k': shift = 10; break; case 'm': shift = 20; break; case 'g': shift = 30; break; default: return false; }
    if (n > (~uint64_t(0) >> shift)) return false;
    n <<= shift;
  }
  *out = n;
  return !*end;
}
bool parse_bool(std::string_view v, bool* out) {
  if (v == "1" || v == "on" || v == "true" || v == "yes") return *out = true, true;
  if (v == "0" || v == "off" || v == "false" || v == "no") return *out = false, true;
  return false;
}
bool parse_u32(std::string_view v, uint32_t* out) { uint64_t n; if (!parse_u64(v, &n) || n > ~uint32_t(0)) return false; *out = uint32_t(n); return true; }
bool one_of(std::string_view v, std::initializer_list<std::string_view> all) { for (auto a : all) if (v == a) return true; return false; }

struct Bit { const char* name; uint32_t bit; };
constexpr Bit kContract[] = {{"fma", GW_CONTRACT_FMA}, {"approx", GW_CONTRACT_APPROX_MATH}, {"fp32faithful", GW_CONTRACT_FP32_FAITHFUL}, {"reassoc", GW_CONTRACT_REASSOC},
  {"bf16", GW_CONTRACT_BF16}, {"spectral", GW_CONTRACT_SPECTRAL}, {"algebraic", GW_CONTRACT_ALGEBRAIC}, {"tolerance", GW_CONTRACT_TOLERANCE}, {"ftz", GW_CONTRACT_FTZ}};

Config from_environment() {
  Config c;
  for (char** e = environ; e && *e; e++) {
    std::string_view kv(*e);
    size_t eq = kv.find('=');
    if (kv.substr(0, 3) != "GW_" || eq == kv.npos) continue;
    std::string why;
    if (!config_set(c, kv.substr(0, eq), kv.substr(eq + 1), &why)) std::fprintf(stderr, "ghostwarp: ignoring %s: %s\n", *e, why.c_str());
  }
  return c;
}
Config& mutable_config() { static Config c = from_environment(); return c; }

}  // namespace

bool parse_contract(std::string_view text, uint32_t* bits) {
  if (parse_u32(text, bits)) return *bits <= GW_CONTRACT_ALL;
  uint32_t r = 0;
  while (!text.empty()) {
    size_t comma = text.find(',');
    std::string_view t = text.substr(0, comma);
    text = comma == text.npos ? std::string_view{} : text.substr(comma + 1);
    if (t == "exact" || t.empty()) continue;
    if (t == "all") { r |= GW_CONTRACT_ALL; continue; }
    bool hit = false;
    for (const Bit& b : kContract) if (t == b.name) r |= b.bit, hit = true;
    if (!hit) return false;
  }
  *bits = r;
  return true;
}

std::string contract_string(uint32_t bits) {
  std::string s;
  for (const Bit& b : kContract) if (bits & b.bit) (s += s.empty() ? "" : ",") += b.name;
  return s.empty() ? "exact" : s;
}

bool config_set(Config& c, std::string_view name, std::string_view v, std::string* why) {
  auto fail = [&](const char* w) { if (why) *why = w; return false; };
  auto num = [&](uint32_t& f, uint32_t lo, uint32_t hi) { uint32_t n; return parse_u32(v, &n) && n >= lo && n <= hi ? (f = n, true) : fail("value out of range"); };
  auto flag = [&](bool& f) { return parse_bool(v, &f) || fail("expected 0 or 1"); };
  auto text = [&](std::string& f) { f = std::string(v); return true; };
  auto choice = [&](std::string& f, std::initializer_list<std::string_view> all) { return one_of(v, all) ? text(f) : fail("unknown choice"); };
  if (name == "GW_THREADS") return num(c.threads, 0, 256);
  if (name == "GW_SPIN_US") { std::string s(v); char* e; double d = std::strtod(s.c_str(), &e); return !s.empty() && !*e && d >= 0 && d < 1e7 ? (c.spin_us = d, true) : fail("expected microseconds"); }
  if (name == "GW_PIN") return flag(c.pin);
  if (name == "GW_EAGER") return flag(c.eager);
  if (name == "GW_LAZY_SYNC") return flag(c.lazy_sync);
  if (name == "GW_DEVICES") return num(c.devices, 1, 64);
  if (name == "GW_CONTRACT") return parse_contract(v, &c.contract) || fail("unknown contract");
  if (name == "GW_ISA") return choice(c.isa, {"", "generic", "avx2", "avx512base", "avx512", "amx"});
  if (name == "GW_AMX") return flag(c.amx);
  if (name == "GW_WIDTH") return one_of(v, {"0", "128", "256", "512"}) ? num(c.width, 0, 512) : fail("expected 128, 256 or 512");
  if (name == "GW_JAM") return num(c.jam, 0, 8);
  if (name == "GW_VARIANT") { uint32_t n; return parse_u32(v, &n) && n < 1000000 ? (c.variant = int32_t(n), true) : fail("expected a variant number"); }
  if (name == "GW_BACKEND") return choice(c.backend, {"", "wfv", "reform", "tier0", "scalar", "interp"});
  if (name == "GW_TUNE") return flag(c.tune);
  if (name == "GW_BACKGROUND") return flag(c.background);
  if (name == "GW_CACHE") return text(c.cache_dir);
  if (name == "GW_STRICT") return flag(c.strict);
  if (name == "GW_CLANG") return text(c.clang);
  if (name == "GW_PASSES") return text(c.passes);
  if (name == "GW_CHECK") return num(c.check, 0, 1u << 30);
  if (name == "GW_MEM_LIMIT") return parse_u64(v, &c.mem_limit, true) || fail("expected bytes with optional K, M or G");
  if (name == "GW_GUARD") return flag(c.guard);
  if (name == "GW_CHUNK") return num(c.chunk, 0, 1u << 30);
  if (name == "GW_SCHED_SEED") return parse_u64(v, &c.sched_seed) || fail("expected a number");
  if (name == "GW_LOG") { uint32_t n; return parse_u32(v, &n) && n <= 3 ? (c.log = int(n), true) : fail("expected 0..3"); }
  if (name == "GW_PROFILE") return flag(c.profile);
  if (name == "GW_TRACE") return text(c.trace);
  if (name == "GW_DUMP") return text(c.dump_dir);
  if (name.starts_with("GW_LOCK_")) return true;  // tools/cpu-lock
  return fail("unknown variable");
}

const Config& config() { return mutable_config(); }
Config& config_for_tests() { return mutable_config(); }

}  // namespace gw
