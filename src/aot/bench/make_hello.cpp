// make_hello OUT.o - the image for hello.cpp, from the saxpy sample of the test support library, for all instruction sets that every build machine can compile for.
#include <cstdio>
#include <fstream>

#include "aot/compile.h"
#include "aot/embed.h"
#include "support/samples.h"

int main(int argc, char** argv) {
  using namespace gw;
  if (argc != 2) return 2;
  auto k = aot::canonical_from_ir(gwt::kSaxpyIR, gwt::saxpy_info());
  if (!k.ok()) { std::fprintf(stderr, "%s\n", k.error().detail.c_str()); return 1; }
  aot::CanonicalProgram p;
  p.info.kernels = {"saxpy"};
  p.kernels.push_back(std::move(*k));
  aot::BuildOptions o;
  o.targets = {{Isa::Avx2}, {Isa::Avx512Base}, {Isa::Avx512}, {Isa::Amx, true, true}};
  std::vector<std::string> notes;
  auto image = aot::build_image(p, o, &notes);
  if (!notes.empty()) { for (const auto& n : notes) std::fprintf(stderr, "no code for %s\n", n.c_str()); return 1; }
  if (!image.ok()) { std::fprintf(stderr, "%s\n", image.error().detail.c_str()); return 1; }
  const std::string object = aot::object_with_image("gw_hello_image", *image);
  std::ofstream f(argv[1], std::ios::binary);
  f.write(object.data(), std::streamsize(object.size()));
  return f.flush() ? 0 : 1;
}
