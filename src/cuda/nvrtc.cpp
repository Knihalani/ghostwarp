// libnvrtc: writes the program to a temporary directory and runs gwcc -ptx on it. gwcc is looked for next to this library, or in GW_GWCC.
#include <dlfcn.h>
#include <fcntl.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <regex>
#include <set>
#include <string>
#include <vector>

#include "cuda/fatbin.h"

#pragma GCC visibility push(default)
#include "nvrtc.h"
#pragma GCC visibility pop

namespace fs = std::filesystem;
extern char** environ;

struct _nvrtcProgram {
  std::string source, name;
  std::vector<std::pair<std::string, std::string>> headers;  // include name, text
  std::vector<std::string> expressions;                      // whose lowered names are wanted
  std::map<std::string, std::string> lowered;
  std::string ptx, cubin, log;
  bool compiled = false;
};

namespace {

constexpr int kArchs[] = {70, 72, 75, 80, 86, 87, 89, 90};

struct TemporaryDirectory {
  fs::path path;
  TemporaryDirectory() {
    std::error_code e;
    std::string t = (fs::temp_directory_path(e) / "nvrtc.XXXXXX").string();
    if (!e && mkdtemp(t.data())) path = t;
  }
  ~TemporaryDirectory() {
    std::error_code e;
    if (!path.empty()) fs::remove_all(path, e);
  }
};

std::string find_gwcc() {
  if (const char* p = std::getenv("GW_GWCC")) return p;
  Dl_info info;
  if (!dladdr(reinterpret_cast<void*>(&nvrtcVersion), &info) || !info.dli_fname) return {};
  std::error_code e;
  const fs::path here = fs::absolute(info.dli_fname, e).parent_path();
  for (const char* where : {"../toolkit/bin/gwcc", "../bin/gwcc"}) {  // in the build directory, in a toolkit
    if (fs::exists(here / where, e)) return (here / where).string();
  }
  return {};
}

std::string read_file(const fs::path& p) {
  std::ifstream in(p, std::ios::binary);
  return {std::istreambuf_iterator<char>(in), {}};
}
bool write_file(const fs::path& p, const std::string& text) {
  std::error_code e;
  fs::create_directories(p.parent_path(), e);
  std::ofstream out(p, std::ios::binary);
  out << text;
  out.close();
  return bool(out);
}

// Exit status of the command, -1 if it could not be started. Its output goes to a file.
int run(const std::vector<std::string>& command, const fs::path& output) {
  std::vector<char*> argv;
  for (const std::string& a : command) argv.push_back(const_cast<char*>(a.c_str()));
  argv.push_back(nullptr);
  posix_spawn_file_actions_t files;
  posix_spawn_file_actions_init(&files);
  posix_spawn_file_actions_addopen(&files, 1, output.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
  posix_spawn_file_actions_adddup2(&files, 1, 2);
  pid_t pid;
  const int error = posix_spawn(&pid, argv[0], &files, nullptr, argv.data(), environ);
  posix_spawn_file_actions_destroy(&files);
  if (error) return -1;
  int status = 0;
  while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
  return WIFEXITED(status) ? WEXITSTATUS(status) : 128;
}

// Name expressions. For each one the source gets a use, which instantiates templates, as the argument of a tag kernel. The tag's own mangled name then
// contains the mangled name of what the expression means, with the numbers of its substitutions (S_, S0_, ...) one higher.
constexpr char kTag[] = "_Z13__gw_name_tagILi";

std::string tag_source(const std::vector<std::string>& expressions) {
  if (expressions.empty()) return {};
  std::string s = "\ntemplate <int N, auto F> __global__ void __gw_name_tag() {}\nstatic inline __host__ void __gw_name_use() {\n";
  for (size_t i = 0; i < expressions.size(); i++) {
    std::string e = expressions[i];
    if (const size_t at = e.find_first_not_of(" \t\n"); at != std::string::npos && e[at] == '&') e = e.substr(at + 1);
    s += "  (void)&__gw_name_tag<" + std::to_string(i) + ", &(" + e + ")>;\n";
  }
  return s + "}\n";
}

std::string without_substitution_numbers(const std::string& s) {
  static const std::regex number("S[0-9A-Z]*_");
  return std::regex_replace(s, number, "S_");
}

// Fills `lowered` for every expression whose tag is found in the PTX.
void find_lowered_names(_nvrtcProgram& p) {
  std::set<std::string> names;
  static const std::regex declaration(R"(^\s*(?:\.visible\s+|\.extern\s+|\.weak\s+)*(?:\.entry\s+|\.(?:global|const)\s+(?:\.align\s+\d+\s+)?\.\w+\s+)([\w$]+))",
                                      std::regex::multiline);
  for (std::sregex_iterator m(p.ptx.begin(), p.ptx.end(), declaration), end; m != end; ++m) names.insert((*m)[1]);
  for (const std::string& tag : names) {
    if (!tag.starts_with(kTag)) continue;
    const size_t index = size_t(std::atoi(tag.c_str() + std::strlen(kTag)));
    const size_t begin = tag.find("adL_Z");
    if (begin == std::string::npos || !tag.ends_with("EEEvv") || index >= p.expressions.size()) continue;
    const std::string encoded = without_substitution_numbers(tag.substr(begin + 5, tag.size() - begin - 5 - 5));
    for (const std::string& n : names) {
      const std::string candidate = n.starts_with("_Z") ? n.substr(2) : std::to_string(n.size()) + n;  // extern "C" and variables are not mangled
      if (without_substitution_numbers(candidate) == encoded) p.lowered[p.expressions[index]] = n;
    }
  }
}

template <class T>
nvrtcResult copy_out(nvrtcProgram p, bool available, const T& from, char* to) {
  if (!p) return NVRTC_ERROR_INVALID_PROGRAM;
  if (!to) return NVRTC_ERROR_INVALID_INPUT;
  if (!available) return NVRTC_ERROR_INVALID_PROGRAM;
  std::memcpy(to, from.data(), from.size());
  return NVRTC_SUCCESS;
}

}  // namespace

const char* nvrtcGetErrorString(nvrtcResult r) {
  switch (r) {
#define E(name) case name: return #name;
    E(NVRTC_SUCCESS) E(NVRTC_ERROR_OUT_OF_MEMORY) E(NVRTC_ERROR_PROGRAM_CREATION_FAILURE) E(NVRTC_ERROR_INVALID_INPUT) E(NVRTC_ERROR_INVALID_PROGRAM)
    E(NVRTC_ERROR_INVALID_OPTION) E(NVRTC_ERROR_COMPILATION) E(NVRTC_ERROR_BUILTIN_OPERATION_FAILURE)
    E(NVRTC_ERROR_NO_NAME_EXPRESSIONS_AFTER_COMPILATION) E(NVRTC_ERROR_NO_LOWERED_NAMES_BEFORE_COMPILATION) E(NVRTC_ERROR_NAME_EXPRESSION_NOT_VALID)
    E(NVRTC_ERROR_INTERNAL_ERROR)
#undef E
  }
  return "NVRTC_ERROR unknown";
}
nvrtcResult nvrtcVersion(int* major, int* minor) {
  if (!major || !minor) return NVRTC_ERROR_INVALID_INPUT;
  *major = 12, *minor = 1;
  return NVRTC_SUCCESS;
}
nvrtcResult nvrtcGetNumSupportedArchs(int* n) {
  if (!n) return NVRTC_ERROR_INVALID_INPUT;
  *n = int(std::size(kArchs));
  return NVRTC_SUCCESS;
}
nvrtcResult nvrtcGetSupportedArchs(int* archs) {
  if (!archs) return NVRTC_ERROR_INVALID_INPUT;
  std::copy(std::begin(kArchs), std::end(kArchs), archs);
  return NVRTC_SUCCESS;
}

nvrtcResult nvrtcCreateProgram(nvrtcProgram* out, const char* source, const char* name, int n, const char* const* headers, const char* const* include_names) {
  if (!out || !source || n < 0 || (n && (!headers || !include_names))) return NVRTC_ERROR_INVALID_INPUT;
  auto* p = new _nvrtcProgram;
  p->source = source;
  p->name = name && *name ? name : "default_program";
  for (int i = 0; i < n; i++) {
    const fs::path include = include_names[i];
    if (include.is_absolute() || include.lexically_normal().string().starts_with("..")) {
      delete p;
      return NVRTC_ERROR_INVALID_INPUT;  // it would be written outside of the temporary directory
    }
    p->headers.emplace_back(include_names[i], headers[i]);
  }
  *out = p;
  return NVRTC_SUCCESS;
}
nvrtcResult nvrtcDestroyProgram(nvrtcProgram* p) {
  if (!p || !*p) return NVRTC_ERROR_INVALID_PROGRAM;
  delete *p;
  *p = nullptr;
  return NVRTC_SUCCESS;
}

nvrtcResult nvrtcCompileProgram(nvrtcProgram p, int n, const char* const* options) {
  if (!p) return NVRTC_ERROR_INVALID_PROGRAM;
  if (n < 0 || (n && !options)) return NVRTC_ERROR_INVALID_INPUT;
  p->compiled = false;
  p->lowered.clear();
  const std::string gwcc = find_gwcc();
  if (gwcc.empty()) {
    p->log = "ghostwarp: gwcc was not found next to libnvrtc. Set GW_GWCC to its path.\n";
    return NVRTC_ERROR_BUILTIN_OPERATION_FAILURE;
  }
  const TemporaryDirectory tmp;
  if (tmp.path.empty()) return NVRTC_ERROR_BUILTIN_OPERATION_FAILURE;
  std::string shown_name;
  for (char c : p->name) shown_name += c == '"' || c == '\\' || c == '\n' ? '_' : c;
  bool ok = write_file(tmp.path / "program.cu", "#line 1 \"" + shown_name + "\"\n" + p->source + tag_source(p->expressions));
  for (const auto& [name, text] : p->headers) ok = ok && write_file(tmp.path / "include" / name, text);
  if (!ok) return NVRTC_ERROR_BUILTIN_OPERATION_FAILURE;

  std::vector<std::string> command = {gwcc, "-ptx", "-x", "cu", "-include", "cuda_runtime.h", "-I" + (tmp.path / "include").string()};
  for (int i = 0; i < n; i++) command.push_back(options[i]);
  command.insert(command.end(), {(tmp.path / "program.cu").string(), "-o", (tmp.path / "program.ptx").string()});
  const int status = run(command, tmp.path / "log");
  p->log = read_file(tmp.path / "log");
  if (status < 0) return NVRTC_ERROR_BUILTIN_OPERATION_FAILURE;
  if (status) return NVRTC_ERROR_COMPILATION;
  p->ptx = read_file(tmp.path / "program.ptx");
  if (p->ptx.empty()) return NVRTC_ERROR_INTERNAL_ERROR;
  p->ptx.push_back('\0');
  p->cubin = gw::cuda::pack_fat_binary({{gw::cuda::kEntryPtx, 70, p->ptx}});
  find_lowered_names(*p);
  p->compiled = true;
  return NVRTC_SUCCESS;
}

nvrtcResult nvrtcGetPTXSize(nvrtcProgram p, size_t* bytes) {
  if (!p || !p->compiled) return NVRTC_ERROR_INVALID_PROGRAM;
  if (!bytes) return NVRTC_ERROR_INVALID_INPUT;
  *bytes = p->ptx.size();
  return NVRTC_SUCCESS;
}
nvrtcResult nvrtcGetPTX(nvrtcProgram p, char* out) { return copy_out(p, p && p->compiled, p ? p->ptx : std::string(), out); }
nvrtcResult nvrtcGetCUBINSize(nvrtcProgram p, size_t* bytes) {
  if (!p || !p->compiled) return NVRTC_ERROR_INVALID_PROGRAM;
  if (!bytes) return NVRTC_ERROR_INVALID_INPUT;
  *bytes = p->cubin.size();
  return NVRTC_SUCCESS;
}
nvrtcResult nvrtcGetCUBIN(nvrtcProgram p, char* out) { return copy_out(p, p && p->compiled, p ? p->cubin : std::string(), out); }
nvrtcResult nvrtcGetProgramLogSize(nvrtcProgram p, size_t* bytes) {
  if (!p) return NVRTC_ERROR_INVALID_PROGRAM;
  if (!bytes) return NVRTC_ERROR_INVALID_INPUT;
  *bytes = p->log.size() + 1;
  return NVRTC_SUCCESS;
}
nvrtcResult nvrtcGetProgramLog(nvrtcProgram p, char* out) {
  return copy_out(p, p != nullptr, p ? p->log + '\0' : std::string(), out);
}

nvrtcResult nvrtcAddNameExpression(nvrtcProgram p, const char* const expression) {
  if (!p) return NVRTC_ERROR_INVALID_PROGRAM;
  if (!expression || !*expression) return NVRTC_ERROR_INVALID_INPUT;
  if (p->compiled) return NVRTC_ERROR_NO_NAME_EXPRESSIONS_AFTER_COMPILATION;
  p->expressions.push_back(expression);
  return NVRTC_SUCCESS;
}
nvrtcResult nvrtcGetLoweredName(nvrtcProgram p, const char* const expression, const char** out) {
  if (!p) return NVRTC_ERROR_INVALID_PROGRAM;
  if (!expression || !out) return NVRTC_ERROR_INVALID_INPUT;
  if (!p->compiled) return NVRTC_ERROR_NO_LOWERED_NAMES_BEFORE_COMPILATION;
  const auto it = p->lowered.find(expression);
  if (it == p->lowered.end()) return NVRTC_ERROR_NAME_EXPRESSION_NOT_VALID;
  *out = it->second.c_str();
  return NVRTC_SUCCESS;
}
