#include "aot/service/service.h"

#include <dlfcn.h>
#include <fcntl.h>
#include <sched.h>
#include <signal.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstring>

#include "aot/codec.h"

extern char** environ;

namespace gw::aot {
namespace {

std::string directory_of(const char* file) {
  const std::string s = file ? file : "";
  const size_t slash = s.rfind('/');
  return slash == s.npos ? "" : s.substr(0, slash + 1);
}
std::string find_compiler() {
  std::vector<std::string> places;
  static const int anchor = 0;
  Dl_info here;
  if (dladdr(&anchor, &here)) places.push_back(directory_of(here.dli_fname));
  char exe[4096];
  const ssize_t n = readlink("/proc/self/exe", exe, sizeof exe - 1);
  if (n > 0) { exe[n] = 0; places.push_back(directory_of(exe)); }
  for (const std::string& p : places) {
    if (p.empty()) continue;
    for (const char* sub : {"gw-compiler", "../bin/gw-compiler", "../libexec/ghostwarp/gw-compiler"}) if (access((p + sub).c_str(), X_OK) == 0) return p + sub;
  }
  return "";
}

struct Child { const char* path; int socket; sigset_t* signals; char* stack; pid_t pid; };
// Both of these run in the program's memory: system calls only.
int child_main(void* p) {
  const Child& c = *static_cast<Child*>(p);
  if (c.socket == 3) fcntl(3, F_SETFD, 0);
  else if (dup2(c.socket, 3) < 0) _exit(127);
  for (int s = 1; s < 32; s++) if (s != SIGKILL && s != SIGSTOP) signal(s, SIG_DFL);  // the program's handlers mean nothing over there
  sigprocmask(SIG_SETMASK, c.signals, nullptr);
  char* argv[] = {const_cast<char*>(c.path), const_cast<char*>("--socket=3"), nullptr};
  execve(c.path, argv, environ);
  _exit(127);
}
// The compiler must not become a child of the program: execve gives every process SIGCHLD as its exit signal, whatever clone() asked for, and wait() would see
// it. So this short-lived process starts it and ends, and init inherits it.
int middle_main(void* p) {
  Child& c = *static_cast<Child*>(p);
  c.pid = clone(child_main, c.stack, CLONE_VM | CLONE_VFORK | SIGCHLD, p);
  return 0;
}

}  // namespace

bool send_frame(int fd, uint32_t kind, std::string_view payload) {
  const Frame f{kFrameMagic, kind, payload.size()};
  for (std::string_view part : {std::string_view(reinterpret_cast<const char*>(&f), sizeof f), payload}) {
    while (!part.empty()) {
      const ssize_t n = send(fd, part.data(), part.size(), MSG_NOSIGNAL);
      if (n < 0 && errno == EINTR) continue;
      if (n <= 0) return false;
      part.remove_prefix(size_t(n));
    }
  }
  return true;
}
bool receive_frame(int fd, uint32_t* kind, std::string* payload) {
  auto all = [&](char* p, size_t n) {
    while (n) {
      const ssize_t got = recv(fd, p, n, 0);
      if (got < 0 && errno == EINTR) continue;
      if (got <= 0) return false;
      p += got;
      n -= size_t(got);
    }
    return true;
  };
  Frame f;
  if (!all(reinterpret_cast<char*>(&f), sizeof f) || f.magic != kFrameMagic || f.bytes > 1ull << 32) return false;
  *kind = f.kind;
  payload->resize(f.bytes);
  return all(payload->data(), f.bytes);
}

void encode(const BuildOptions& o, Writer& w) {
  w.put(uint32_t(o.targets.size()));
  for (const Target& t : o.targets) { w.put(uint8_t(t.isa)); w.put(uint8_t(t.fp16)); w.put(uint8_t(t.bf16)); }
  w.put(uint32_t(o.shapes.size()));
  for (const Shape& s : o.shapes) {
    jit::CompileSpec carrier;        // a shape is a part of a spec: one encoder for guards and dimensions
    carrier.grid = s.grid;
    carrier.block = s.block;
    carrier.guards = s.guards;
    w.text(s.kernel);
    encode(carrier, w);
  }
  w.put(o.entries);
  w.put(o.contract);
}
bool decode(Reader& r, BuildOptions* o) {
  o->targets.resize(r.count(3));
  for (Target& t : o->targets) { t.isa = Isa(std::min<uint8_t>(r.get<uint8_t>(), uint8_t(Isa::Amx))); t.fp16 = r.get<uint8_t>(); t.bf16 = r.get<uint8_t>(); }
  o->shapes.resize(r.count(8));
  for (Shape& s : o->shapes) {
    jit::CompileSpec carrier;
    s.kernel = r.text();
    if (!decode(r, &carrier)) return false;
    s.grid = carrier.grid;
    s.block = carrier.block;
    s.guards = std::move(carrier.guards);
  }
  r.get(o->entries);
  r.get(o->contract);
  return r.ok();
}
void encode(const CanonicalKernel& k, Writer& w) { w.text(k.bitcode); encode(k.info, w); w.put(k.content); }
bool decode(Reader& r, CanonicalKernel* k) { k->bitcode = r.text(); if (!decode(r, &k->info)) return false; r.get(k->content); return r.ok(); }

Expected<std::unique_ptr<CompilerProcess>> CompilerProcess::start(std::string path) {
  std::unique_ptr<CompilerProcess> p(new CompilerProcess);
  p->path_ = path.empty() ? find_compiler() : std::move(path);
  if (p->path_.empty()) return Error{GW_ERROR_NOT_FOUND, "gw-compiler is not installed next to the library"};
  if (const gwResult r = p->launch(); r != GW_OK) return Error{r, "cannot start " + p->path_ + ": " + std::strerror(errno)};
  return p;
}
CompilerProcess::~CompilerProcess() { stop(); }

gwResult CompilerProcess::launch() {
  int pair[2];
  if (access(path_.c_str(), X_OK) != 0 || socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, pair) != 0) return GW_ERROR_NOT_FOUND;
  constexpr size_t kStack = 64 << 10;
  char* stack = static_cast<char*>(mmap(nullptr, kStack, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_STACK, -1, 0));
  if (stack == MAP_FAILED) { close(pair[0]); close(pair[1]); return GW_ERROR_OUT_OF_MEMORY; }
  sigset_t all, before;
  sigfillset(&all);
  pthread_sigmask(SIG_SETMASK, &all, &before);
  Child c{path_.c_str(), pair[1], &before, stack + kStack / 2, -1};
  // Exit signal 0: no SIGCHLD, and wait() without __WCLONE does not see it.
  const pid_t middle = clone(middle_main, stack + kStack, CLONE_VM | CLONE_VFORK, &c);
  const int error = errno;
  if (middle > 0) while (waitpid(middle, nullptr, __WCLONE) < 0 && errno == EINTR) {}
  pid_ = c.pid;
  pthread_sigmask(SIG_SETMASK, &before, nullptr);
  munmap(stack, kStack);
  close(pair[1]);
  if (pid_ < 0) { close(pair[0]); errno = error; return GW_ERROR_NOT_SUPPORTED; }
  socket_ = pair[0];
  return GW_OK;
}
void CompilerProcess::stop() {
  if (socket_ >= 0) close(socket_);  // the compiler ends when it notices
  socket_ = pid_ = -1;
}

Expected<std::string> CompilerProcess::ask(uint32_t kind, const std::string& payload, std::vector<std::string>* notes) {
  std::lock_guard lock(mu_);
  if (socket_ < 0) if (const gwResult r = launch(); r != GW_OK) return Error{r, "cannot start " + path_};
  uint32_t reply = 0;
  std::string bytes;
  if (!send_frame(socket_, kind, payload) || !receive_frame(socket_, &reply, &bytes)) { stop(); return Error{GW_ERROR_COMPILE, "the compiler process has died"}; }
  Reader r(bytes);
  if (reply == kErrorReply) { const auto code = gwResult(r.get<int32_t>()); return Error{code == GW_OK ? GW_ERROR_COMPILE : code, std::string(r.text())}; }
  std::vector<std::string> said(r.count(4));
  for (std::string& s : said) s = r.text();
  std::string image(r.text());
  if (reply != kImageReply || !r.done()) { stop(); return Error{GW_ERROR_COMPILE, "the compiler process sent nonsense"}; }
  if (notes) *notes = std::move(said);
  return image;
}

Expected<std::string> CompilerProcess::build(std::span<const std::string_view> ptx, const BuildOptions& o, std::vector<std::string>* notes) {
  Writer w;
  encode(o, w);
  w.put(uint32_t(ptx.size()));
  for (std::string_view t : ptx) w.text(t);
  return ask(kBuildRequest, w.take(), notes);
}
Expected<std::string> CompilerProcess::variant(const CanonicalKernel& k, jit::BackendId backend, const jit::CompileSpec& spec) {
  Writer w;
  encode(k, w);
  w.put(uint32_t(backend));
  encode(spec, w);
  return ask(kVariantRequest, w.take(), nullptr);
}

}  // namespace gw::aot
