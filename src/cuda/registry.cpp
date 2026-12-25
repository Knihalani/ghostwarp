// Registration state: which host stub is which kernel, which host object is which device variable, and which fat binary they come from.
//
// Registration runs before main() in every CUDA program, so it only appends to vectors. Device code is loaded at the first launch or lookup. The one
// exception is a fat binary with variables: clang drops the host initialiser of a device variable, so the initial value has to be written before main().
#include "cuda/registry.h"

#include <dlfcn.h>
#include <sys/auxv.h>
#include <unistd.h>

#include <algorithm>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <thread>
#include <unordered_map>

#include "cuda/fatbin.h"
#include "cuda/shim.h"

namespace gw::cuda {
namespace {

struct Function { const void* stub; std::string name; };
struct Variable { std::string name; void* storage; size_t bytes; VarKind kind; };

// What a `void**` fat binary handle points at. Several images: relocatable device code, linked into one program.
struct Program {
  void* self = this;  // programs compiled by clang only pass the handle around, but it must look like a void**
  std::vector<const void*> images;
  std::vector<Function> functions;
  std::vector<Variable> variables;
  gwModule module = nullptr;
  gwResult status = GW_OK;
  bool loaded = false;
};

struct Registry {
  std::recursive_mutex mutex;  // recursive: loading a program looks up its own variables
  bool exiting = false;             // the process is ending: engine objects may be gone already
  std::vector<Program*> unindexed;  // programs whose functions are not in `stubs` yet
  std::unordered_map<const void*, std::pair<Program*, std::string>> stubs;
  std::unordered_map<const void*, StubLayout*> layouts;
  std::unordered_map<const void*, std::pair<Program*, size_t>> variables;  // by device storage (= host shadow)
  int unloading = 0;  // modules of closed libraries that are not gone yet, see unregister
  std::condition_variable_any unloaded;
  std::vector<std::pair<const char*, const char*>> managed_sections;
};
// Never destroyed: fat binaries are unregistered from atexit handlers, in an order we do not control.
Registry& registry() {
  static Registry* const r = new Registry;
  return *r;
}

thread_local gwResult t_last = GW_OK;

Program* program_of(void** handle) { return reinterpret_cast<Program*>(handle); }

bool in_main_program(const void* p) {
  Dl_info a, b;
  return dladdr(p, &a) && dladdr(reinterpret_cast<void*>(getauxval(AT_ENTRY)), &b) && a.dli_fbase == b.dli_fbase;
}

void report_load_failure(gwResult r) {
  char detail[1024];
  gwGetLastErrorDetail(detail, sizeof detail);
  std::fprintf(stderr, "ghostwarp: cannot load the device code of this program: %s: %s\n", gwErrorName(r), detail);
}

// Loads the images and gives every registered variable its host shadow as device storage. Called with the registry locked, once.
gwResult load(Program& p, std::unique_lock<std::recursive_mutex>& lock) {
  if (p.loaded) return p.status;
  // A closed library may have had its variables where this one has them now.
  registry().unloaded.wait(lock, [] { return registry().unloading == 0; });
  if (p.loaded) return p.status;
  p.loaded = true;
  std::vector<std::string> texts;
  for (const void* image : p.images) {
    std::string ptx = image ? extract_ptx(image) : std::string();
    if (ptx.empty()) return p.status = GW_ERROR_INVALID_IMAGE;
    texts.push_back(std::move(ptx));
  }
  if (texts.empty()) return p.status = GW_ERROR_INVALID_IMAGE;
  std::vector<const void*> data;
  std::vector<size_t> bytes;
  for (const std::string& t : texts) data.push_back(t.data()), bytes.push_back(t.size());
  p.status = data.size() == 1 ? gwModuleLoadData(&p.module, data[0], bytes[0], nullptr)
                              : gwModuleLinkData(&p.module, data.data(), bytes.data(), uint32_t(data.size()), nullptr);
  for (const Variable& v : p.variables) {
    if (p.status != GW_OK) break;
    p.status = gwModuleBindGlobal(p.module, v.name.c_str(), v.storage, v.bytes, v.kind == VarKind::Managed ? GW_MEM_MANAGED : GW_MEM_DEVICE);
    // A variable that no kernel uses may have been dropped from the device code. Its storage still exists on the host side.
    if (p.status == GW_ERROR_NOT_FOUND) p.status = GW_OK;
  }
  if (p.status != GW_OK) report_load_failure(p.status);
  return p.status;
}

}  // namespace

void** register_fat_binary(const FatWrapper* w) {
  auto* p = new Program;
  if (w && w->magic == kFatMagic && w->image) p->images.push_back(w->image);
  return reinterpret_cast<void**>(p);
}

void add_image(void** handle, const FatWrapper* w) { program_of(handle)->images.push_back(w->image); }

void register_function(void** handle, const void* host_stub, const char* device_name) {
  program_of(handle)->functions.push_back({host_stub, device_name});
}

void register_var(void** handle, void* host_shadow, const char* device_name, size_t size, VarKind kind) {
  Registry& r = registry();
  std::lock_guard lock(r.mutex);
  const char* const at = static_cast<const char*>(host_shadow);
  for (const auto& [begin, end] : r.managed_sections) {
    if (at >= begin && at < end) kind = VarKind::Managed;
  }
  auto& list = program_of(handle)->variables;
  // With relocatable device code every object that declares an extern variable registers it.
  if (std::any_of(list.begin(), list.end(), [&](const Variable& v) { return v.storage == host_shadow && v.name == device_name; })) return;
  list.push_back({device_name, host_shadow, size, kind});
}

void register_managed_section(const void* begin, const void* end) {
  std::lock_guard lock(registry().mutex);
  registry().managed_sections.emplace_back(static_cast<const char*>(begin), static_cast<const char*>(end));
}

void register_end(void** handle) {
  watch_for_exit();
  Registry& r = registry();
  std::unique_lock lock(r.mutex);
  Program* const p = program_of(handle);
  r.unindexed.push_back(p);
  for (const Variable& v : p->variables) r.variables[v.storage] = {p, v.bytes};
  if (p->variables.empty()) return;
  if (r.unloading == 0) {
    load(*p, lock);
  } else if (std::any_of(p->variables.begin(), p->variables.end(), [](const Variable& v) { return v.kind == VarKind::Managed; })) {
    // Waiting here could be for ever, see unregister. The first launch or symbol lookup loads the program.
    std::fprintf(stderr, "ghostwarp: a library with __managed__ variables was loaded while another one is still being unloaded: "
                         "their initial values appear at the first launch from it\n");
  }
}

// In a dlclose the calling thread holds the lock of the dynamic loader. Unloading a module waits until none of its kernels is being compiled, and the
// compiling thread may need that lock (every first use of a thread_local object with a destructor does). So only launches that
// use the library's variables are waited for here, and another thread does the rest.
void unregister(void** handle) {
  Registry& r = registry();
  std::lock_guard lock(r.mutex);
  Program* const p = program_of(handle);
  // Only a dlclose needs the module unloaded. At the end of the process parts of the engine may be gone.
  if (r.exiting || (!p->images.empty() && in_main_program(p->images[0]))) return;
  std::erase(r.unindexed, p);
  for (const Function& f : p->functions) {
    r.stubs.erase(f.stub);
    // Layouts stay allocated: another thread may be reading one. A dead one no longer matches its key.
    if (auto it = r.layouts.find(f.stub); it != r.layouts.end()) {
      it->second->key.store(nullptr, std::memory_order_release);
      r.layouts.erase(it);
    }
  }
  for (const Variable& v : p->variables) {
    r.variables.erase(v.storage);
    if (p->module && v.bytes) gwHostAccess(v.storage, v.bytes, GW_READ_WRITE);  // afterwards nothing pending uses it
  }
  if (p->module) {
    r.unloading++;
    std::thread([module = p->module] {
      gwModuleUnload(module);
      std::lock_guard done(registry().mutex);
      registry().unloading--;
      registry().unloaded.notify_all();
    }).detach();
  }
  delete p;
}

// Background compilation uses static objects of LLVM. They come into being whenever LLVM is first used, so an atexit handler registered by us may run
// after they have been destroyed. Destructors of thread_local objects are different: exit() runs those of the calling thread before everything else.
void watch_for_exit() {
  struct Guard {
    bool main_thread = getpid() == gettid();
    ~Guard() {
      if (!main_thread) return;  // this thread ends, not the process
      // On a new thread, because the engine's own thread_local objects of this one may be gone already.
      std::thread([] { gwPrepareExit(); }).join();
      std::unique_lock lock(registry().mutex);
      registry().unloaded.wait(lock, [] { return registry().unloading == 0; });
      registry().exiting = true;
    }
  };
  static thread_local Guard guard;
  static_cast<void>(&guard);
}

gwResult module_of(void** handle, gwModule* out) {
  std::unique_lock lock(registry().mutex);
  Program& p = *program_of(handle);
  const gwResult r = load(p, lock);
  if (r == GW_OK) *out = p.module;
  return r;
}

gwResult layout_of(const void* stub, const StubLayout** out) {
  Registry& r = registry();
  std::unique_lock lock(r.mutex);
  if (auto it = r.layouts.find(stub); it != r.layouts.end()) { *out = it->second; return GW_OK; }
  for (Program* p : r.unindexed) {
    for (const Function& f : p->functions) r.stubs[f.stub] = {p, f.name};
  }
  r.unindexed.clear();
  const auto it = r.stubs.find(stub);
  if (it == r.stubs.end()) return GW_ERROR_INVALID_DEVICE_FUNCTION;
  const auto& [program, name] = it->second;
  if (const gwResult e = load(*program, lock); e != GW_OK) return e;

  gwFunction f;
  if (const gwResult e = gwRegisterStub(stub, program->module, name.c_str()); e != GW_OK) return e;
  if (const gwResult e = gwStubFunction(stub, &f); e != GW_OK) {
    report_load_failure(e);
    return e;
  }
  uint32_t n = 0, bytes = 0;
  if (const gwResult e = gwFunctionGetParams(f, nullptr, &n, &bytes); e != GW_OK) return e;
  std::vector<gwParamInfo> params(n);
  if (const gwResult e = gwFunctionGetParams(f, params.data(), &n, &bytes); e != GW_OK) return e;
  auto* l = new StubLayout;
  l->function = f;
  l->nwords = (bytes + 7) / 8;
  for (const gwParamInfo& p : params) l->params.push_back({p.offset, p.bytes});
  l->key.store(stub, std::memory_order_release);
  r.layouts[stub] = l;
  *out = l;
  return GW_OK;
}

gwResult variable_of(const void* shadow, void** storage, size_t* bytes) {
  Registry& r = registry();
  std::unique_lock lock(r.mutex);
  const auto it = r.variables.find(shadow);
  if (it == r.variables.end()) return GW_ERROR_NOT_FOUND;
  const auto [program, size] = it->second;
  load(*program, lock);  // a failure has been reported; launches return it
  *storage = const_cast<void*>(shadow);
  *bytes = size;
  return GW_OK;
}

gwResult last_error() { return t_last; }
void set_last_error(gwResult r) { t_last = r; }

}  // namespace gw::cuda
