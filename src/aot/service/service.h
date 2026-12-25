// service.h - the compiler as a process of its own. This side has no LLVM.
//
// gw-compiler is one static executable at a fixed address: starting it needs no dynamic linking and no relocation, which makes it quicker to start than libLLVM.so is
// to load, and the program that launches kernels keeps its memory small, survives a crash of the compiler, and may itself be a static executable. What comes back
// is an image (format.h): position independent, so it runs where it is received, and goes into the cache as it is.
//
// The process is not a child of the program: no SIGCHLD, invisible to wait(). It ends when its socket closes, so also when the program dies.
#pragma once
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "aot/compile.h"

namespace gw::aot {

class CompilerProcess {
 public:
  // path "" = "gw-compiler" next to the object that contains this code, in ../bin or in ../libexec/ghostwarp beside it, or next to the executable.
  static Expected<std::unique_ptr<CompilerProcess>> start(std::string path = "");
  ~CompilerProcess();                // closes the socket, which ends the process

  // Thread-safe; requests are answered one after the other, so start one process per compile thread. If the compiler dies, the request fails with
  // GW_ERROR_COMPILE, and the next request starts a new process.
  Expected<std::string> build(std::span<const std::string_view> ptx, const BuildOptions& o, std::vector<std::string>* notes = nullptr);
  Expected<std::string> variant(const CanonicalKernel& k, jit::BackendId backend, const jit::CompileSpec& spec);

  int process_id() const { return pid_; }  // for tests and diagnostics

 private:
  CompilerProcess() = default;
  gwResult launch();
  void stop();
  Expected<std::string> ask(uint32_t kind, const std::string& payload, std::vector<std::string>* notes);
  std::mutex mu_;
  std::string path_;
  int socket_ = -1, pid_ = -1;
};

// The other side: answers requests on the socket until it closes. Implemented with LLVM (serve.cpp).
int serve_requests(int socket);

// ---- the protocol: frames of a header and a payload in host byte order
struct Frame { uint32_t magic, kind; uint64_t bytes; };
inline constexpr uint32_t kFrameMagic = 0x43525747;  // "GWRC"
enum FrameKind : uint32_t { kBuildRequest = 1, kVariantRequest = 2, kImageReply = 3, kErrorReply = 4 };
bool send_frame(int fd, uint32_t kind, std::string_view payload);
bool receive_frame(int fd, uint32_t* kind, std::string* payload);  // false: closed or damaged

void encode(const BuildOptions& o, Writer& w);
bool decode(Reader& r, BuildOptions* o);
void encode(const CanonicalKernel& k, Writer& w);  // without the summary, which the other side computes again
bool decode(Reader& r, CanonicalKernel* k);

}  // namespace gw::aot
