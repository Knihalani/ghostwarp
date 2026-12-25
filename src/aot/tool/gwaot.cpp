// gwaot - compiles kernels ahead of time. Called by gwcc; useful by hand to look at what an executable contains.
//
//   gwaot build  -o OUT [options] FILE.ptx ...      PTX texts -> one code image
//       --targets avx2,avx512base,avx512,amx,host   instruction sets to compile for. Default: avx2, avx512base and this machine's
//       --block X[,Y[,Z]]                           also compile for this block shape (repeatable). gwcc passes the literals of <<<grid, block>>>
//       --profile FILE.gwprof                       also compile what the profile says the program really does. See profile.h
//       --contract fma                              the contract the PTX will be lowered under
//       --object SYMBOL                             write a relocatable object that defines SYMBOL instead of the bare image
//   gwaot dump   FILE                               what an image, a pack (.gwpack) or a profile (.gwprof) contains
//   gwaot wrap   -o OUT.o SYMBOL IMAGE              an image as a relocatable object: page aligned, read-only, usable without a copy
#include <elf.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "aot/compile.h"
#include "aot/embed.h"
#include "aot/image.h"
#include "aot/profile.h"
#include "base/env.h"

using namespace gw;
using namespace gw::aot;

namespace {

[[noreturn]] void die(const std::string& why) { std::fprintf(stderr, "gwaot: %s\n", why.c_str()); std::exit(1); }
std::string read_file(const std::string& path) {
  std::ifstream f(path, std::ios::binary);
  if (!f) die("cannot read " + path);
  return {std::istreambuf_iterator<char>(f), {}};
}
void write_file(const std::string& path, const std::string& bytes) {
  std::ofstream f(path, std::ios::binary);
  f.write(bytes.data(), std::streamsize(bytes.size()));
  if (!f.flush()) die("cannot write " + path);
}
std::vector<std::string> split(const std::string& s) {
  std::vector<std::string> v;
  for (size_t at = 0; at <= s.size();) {
    const size_t end = std::min(s.find(',', at), s.size());
    if (end > at) v.push_back(s.substr(at, end - at));
    at = end + 1;
  }
  return v;
}
Dim3 parse_dim(const std::string& s) {
  uint32_t v[3] = {1, 1, 1};
  const auto parts = split(s);
  if (parts.empty() || parts.size() > 3) die("bad shape " + s);
  for (size_t i = 0; i < parts.size(); i++) {
    char* end;
    const unsigned long x = std::strtoul(parts[i].c_str(), &end, 10);
    if (*end || x == 0 || x > 0xFFFFFFFFul) die("bad shape " + s);
    v[i] = uint32_t(x);
  }
  return {v[0], v[1], v[2]};
}
Target parse_target(const std::string& s) {
  if (s == "host") return {isa(), use_fp16(), use_bf16()};
  for (Isa i : {Isa::Generic, Isa::Avx2, Isa::Avx512Base, Isa::Avx512, Isa::Amx}) if (s == isa_name(i)) return {i};
  die("unknown target " + s);
}
std::string shape(const Dim3& d) { return d.x == 0 ? "any" : std::to_string(d.x) + "x" + std::to_string(d.y) + "x" + std::to_string(d.z); }

void dump_image(const Image& m, const char* indent) {
  const ImageHeader& h = m.header();
  std::printf("%simage: %llu bytes, code %u, source %016llx, %u kernels, %u variants, %u imports\n", indent, (unsigned long long)h.bytes, h.code_bytes,
              (unsigned long long)h.source, h.kernel_count, h.variant_count, h.import_count);
  for (uint32_t k = 0; k < m.kernels(); k++) {
    std::printf("%s  %.*s  %016llx\n", indent, int(m.kernel_name(k).size()), m.kernel_name(k).data(), (unsigned long long)m.kernel_content(k));
    for (uint32_t v = 0; v < m.variants(); v++) {
      if (m.variant(v).kernel != k) continue;
      jit::Variant x;
      if (!m.load(v, &x)) { std::printf("%s    damaged variant\n", indent); continue; }
      std::printf("%s    %-10s %s%s%s%s  grid %s  block %s  %zu guards  %u bytes  %s\n", indent, isa_name(Isa(m.variant(v).isa)), x.blocks ? "blocks" : "", x.box ? " box" : "",
                  x.inlined ? " inline" : "", x.threads ? " threads" : "", shape(x.spec.grid).c_str(), shape(x.spec.block).c_str(), x.spec.guards.size(), x.code_bytes,
                  runnable(m.variant(v)) ? "" : "(not on this CPU)");
    }
  }
}

int dump(const std::string& path) {
  if (path.ends_with(".gwprof")) {
    auto p = Profile::open_file(path, false);
    if (!p) die("not a usable profile: " + path);
    for (const LaunchRecord& r : p->records()) {
      std::printf("%016llx  %llu launches  %.3f ms  block %u,%u,%u  grid %u,%u,%u .. %u,%u,%u  constant slots %#x of %u\n", (unsigned long long)r.kernel, (unsigned long long)r.launches,
                  double(r.nanoseconds) * 1e-6, r.block[0], r.block[1], r.block[2], r.grid_least[0], r.grid_least[1], r.grid_least[2], r.grid_most[0], r.grid_most[1], r.grid_most[2],
                  r.constant, r.slots);
    }
    return 0;
  }
  const std::string bytes = read_file(path);
  // Every image in the file, whatever it is: a bare image, a pack, an executable.
  size_t found = 0;
  for (size_t at = 0; at + sizeof(ImageHeader) <= bytes.size(); at += 4) {
    const size_t n = Image::probe(bytes.data() + at, bytes.size() - at);
    if (!n) continue;
    auto m = Image::attach(bytes.data() + at, n);
    if (!m.ok()) continue;
    std::printf("at %zu\n", at);
    dump_image(**m, "  ");
    found++;
    at += (n - 1) & ~size_t(3);
  }
  if (!found) die("no code image in " + path);
  return 0;
}

int build(const std::vector<std::string>& args) {
  BuildOptions o;
  std::string out, symbol;
  std::vector<std::string> texts, profiles;
  for (size_t i = 0; i < args.size(); i++) {
    const std::string& a = args[i];
    auto value = [&]() -> const std::string& { if (i + 1 == args.size()) die(a + " needs a value"); return args[++i]; };
    if (a == "-o") out = value();
    else if (a == "--targets") { for (const auto& t : split(value())) if (const Target x = parse_target(t); std::find(o.targets.begin(), o.targets.end(), x) == o.targets.end()) o.targets.push_back(x); }
    else if (a == "--block") o.shapes.push_back({"", {0, 0, 0}, parse_dim(value()), {}});
    else if (a == "--profile") profiles.push_back(value());
    else if (a == "--contract") { if (!parse_contract(value(), &o.contract)) die("unknown contract"); }
    else if (a == "--object") symbol = value();
    else if (a == "-v") o.verbose = true;
    else if (a[0] == '-') die("unknown option " + a);
    else texts.push_back(read_file(a));
  }
  if (out.empty() || texts.empty()) die("usage: gwaot build -o OUT [options] FILE.ptx ...");
  const std::vector<std::string_view> views(texts.begin(), texts.end());
  auto p = canonical_from_ptx(views, o.contract);
  if (!p.ok()) die(p.error().detail);
  for (const std::string& path : profiles) {
    auto profile = Profile::open_file(path, false);
    if (!profile) { std::fprintf(stderr, "gwaot: ignoring %s: not a usable profile\n", path.c_str()); continue; }
    for (Shape& s : shapes_from_profile(*profile, *p)) o.shapes.push_back(std::move(s));
  }
  std::vector<std::string> notes;
  auto image = build_image(*p, o, &notes);
  if (!image.ok()) die(image.error().detail);
  if (o.verbose) for (const std::string& n : notes) std::fprintf(stderr, "gwaot: no code for %s\n", n.c_str());
  write_file(out, symbol.empty() ? *image : object_with_image(symbol, *image));
  return 0;
}

}  // namespace

int main(int argc, char** argv) {
  const std::vector<std::string> args(argv + 1, argv + argc);
  if (args.size() == 2 && args[0] == "dump") return dump(args[1]);
  if (args.size() == 5 && args[0] == "wrap" && args[1] == "-o") {
    const std::string image = read_file(args[4]);
    if (Image::probe(image.data(), image.size()) != image.size()) die(args[4] + " is not a code image of this version");
    write_file(args[2], object_with_image(args[3], image));
    return 0;
  }
  if (!args.empty() && args[0] == "build") return build({args.begin() + 1, args.end()});
  die("usage: gwaot build | dump | wrap; see src/aot/tool/gwaot.cpp");
}
