// gwcc - an nvcc-compatible driver over clang 18. One binary with several names (argv[0]):
//   gwcc, nvcc   translates nvcc options and runs clang on the host and the device side; options it does not know go to clang unchanged
//   ptxas        called by clang. Checks nothing and writes a marker instead of a cubin: PTX is compiled at run time
//   fatbinary    called by clang. Packs the PTX into a fat binary and drops the marker files
//
// The toolkit directory is found from the binary's own location: <toolkit>/bin/gwcc.
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <regex>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include "cuda/fatbin.h"

namespace fs = std::filesystem;
using std::string;
using Args = std::vector<string>;
using gw::cuda::FatImage;

extern char** environ;

namespace {

constexpr char kMarker[] = "GWNOISA\n";  // what our ptxas writes

[[noreturn]] void fail(const string& what) {
  std::fprintf(stderr, "gwcc: error: %s\n", what.c_str());
  std::exit(1);
}
bool starts_with_any(const string& s, std::initializer_list<const char*> prefixes) {
  return std::any_of(prefixes.begin(), prefixes.end(), [&](const char* p) { return s.starts_with(p); });
}
string read_file(const string& path) {
  std::ifstream in(path, std::ios::binary);
  if (!in) fail("cannot read " + path);
  return {std::istreambuf_iterator<char>(in), {}};
}
void write_file(const string& path, const string& data) {
  std::ofstream out(path, std::ios::binary);
  out << data;
  out.close();
  if (!out) fail("cannot write " + path);
}
void append(Args& to, const Args& more) { to.insert(to.end(), more.begin(), more.end()); }

int run(const Args& command) {
  std::vector<char*> argv;
  for (const string& a : command) argv.push_back(const_cast<char*>(a.c_str()));
  argv.push_back(nullptr);
  pid_t pid;
  if (posix_spawnp(&pid, argv[0], nullptr, nullptr, argv.data(), environ) != 0) fail("cannot run " + command[0]);
  int status = 0;
  while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
  return WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
}

// ---- ptxas, fatbinary --------------------------------------------------------------------------------------------------------------------------------

int ptxas(const Args& args) {
  string out = "elf.o";
  for (size_t i = 0; i < args.size(); i++) {
    if (args[i] == "--version" || args[i] == "-V") { puts("ptxas: ghostwarp, passes PTX through\nCuda compilation tools, release 12.1, V12.1.105"); return 0; }
    if ((args[i] == "--output-file" || args[i] == "-o") && i + 1 < args.size()) out = args[++i];
    else if (args[i].starts_with("--output-file=")) out = args[i].substr(14);
  }
  write_file(out, kMarker);
  return 0;
}

int fatbinary(const Args& args) {
  string out;
  std::vector<FatImage> images;
  for (size_t i = 0; i < args.size(); i++) {
    const string& a = args[i];
    if (a == "--version" || a == "-V") { puts("fatbinary: ghostwarp\nCuda compilation tools, release 12.1, V12.1.105"); return 0; }
    if (a == "--create" && i + 1 < args.size()) out = args[++i];
    else if (a.starts_with("--create=")) out = a.substr(9);
    else if (starts_with_any(a, {"--image=", "--image3="})) {
      string file, field;
      uint32_t arch = 0;
      std::stringstream fields(a.substr(a.find('=') + 1));
      while (std::getline(fields, field, ',')) {
        if (field.starts_with("file=")) file = field.substr(5);
        const size_t digit = field.find_first_of("0123456789");
        if (starts_with_any(field, {"profile=", "sm="}) && digit != string::npos) arch = uint32_t(std::atoi(field.c_str() + digit));
      }
      string data = read_file(file);
      if (data == kMarker) continue;
      const bool elf = data.starts_with("\177ELF");
      if (!elf) data.push_back('\0');
      images.push_back({elf ? gw::cuda::kEntryElf : gw::cuda::kEntryPtx, arch, std::move(data)});
    }
  }
  if (out.empty()) fail("fatbinary: no --create");
  write_file(out, gw::cuda::pack_fat_binary(images));
  return 0;
}

// ---- nvcc options --------------------------------------------------------------------------------------------------------------------------------------

struct Options {
  std::map<string, string> value;  // by the short names of the tables below
  std::set<string> flags;
  Args arch, sources, host;
  Args compile;  // for clang when it compiles: -I, -D, dependency files, ...
  Args rest;     // unknown options, objects and libraries
  string optimise = "-O3", standard = "c++17";

  bool has(const char* f) const { return flags.count(f) != 0; }
  bool on(const char* v, bool otherwise) const {
    const auto it = value.find(v);
    return it == value.end() ? otherwise : it->second == "true" || it->second == "1";
  }
};

// Options with an argument, as "-x v" or "-x=v". "ignored": no meaning here.
const std::map<string, string> kValueOptions = {
    {"-arch", "arch"}, {"--gpu-architecture", "arch"}, {"-code", "arch"}, {"--gpu-code", "arch"}, {"-gencode", "gencode"}, {"--generate-code", "gencode"},
    {"-ccbin", "ccbin"}, {"--compiler-bindir", "ccbin"}, {"-o", "output"}, {"--output-file", "output"}, {"-x", "language"}, {"--language", "language"},
    {"-std", "std"}, {"--std", "std"}, {"-prec-div", "prec-div"}, {"--prec-div", "prec-div"}, {"-prec-sqrt", "prec-sqrt"}, {"--prec-sqrt", "prec-sqrt"},
    {"-ftz", "ftz"}, {"--ftz", "ftz"}, {"-fmad", "fmad"}, {"--fmad", "fmad"}, {"-rdc", "rdc"}, {"--relocatable-device-code", "rdc"},
    {"-cudart", "cudart"}, {"--cuda-runtime", "cudart"}, {"-Xcompiler", "host"}, {"--compiler-options", "host"}, {"-Xlinker", "linker"},
    {"--linker-options", "linker"}, {"-optf", "file"}, {"--options-file", "file"},
    {"-I", "-I"}, {"--include-path", "-I"}, {"-D", "-D"}, {"--define-macro", "-D"}, {"-U", "-U"}, {"--undefine-macro", "-U"}, {"-L", "-L"},
    {"--library-path", "-L"}, {"-l", "-l"}, {"--library", "-l"}, {"-isystem", "-isystem"}, {"--system-include", "-isystem"}, {"-include", "-include"},
    {"--pre-include", "-include"}, {"-MF", "-MF"}, {"-MT", "-MT"}, {"-MQ", "-MQ"},
    {"-m", "ignored"}, {"--machine", "ignored"}, {"-t", "ignored"}, {"--threads", "ignored"}, {"-split-compile", "ignored"}, {"--split-compile", "ignored"},
    {"-maxrregcount", "ignored"}, {"--maxrregcount", "ignored"}, {"-diag-suppress", "ignored"}, {"--diag-suppress", "ignored"},
    {"--diag_suppress", "ignored"}, {"-Xptxas", "ignored"}, {"--ptxas-options", "ignored"}, {"-Xnvlink", "ignored"}, {"--nvlink-options", "ignored"},
    {"-Xcudafe", "ignored"}, {"--cudafe++-options", "ignored"}, {"-Werror", "ignored"}, {"-keep-dir", "ignored"}, {"--keep-dir", "ignored"},
    {"-cudadevrt", "ignored"}, {"--cuda-device-runtime", "ignored"}, {"-dopt", "ignored"}, {"--dopt", "ignored"}, {"-opt-info", "ignored"}};

const std::map<string, string> kFlagOptions = {
    {"-c", "compile"}, {"--compile", "compile"}, {"-dw", "compile"}, {"-ptx", "ptx"}, {"--ptx", "ptx"}, {"-cubin", "ptx"}, {"--cubin", "ptx"},
    {"-dc", "device-c"}, {"--device-c", "device-c"}, {"-dlink", "device-link"}, {"--device-link", "device-link"}, {"-E", "preprocess"},
    {"--preprocess", "preprocess"}, {"-M", "M"}, {"-MM", "MM"}, {"-use_fast_math", "fast-math"}, {"--use_fast_math", "fast-math"}, {"-shared", "shared"},
    {"--shared", "shared"}, {"-v", "verbose"}, {"--verbose", "verbose"}, {"-dryrun", "dryrun"}, {"--dryrun", "dryrun"}, {"-V", "version"},
    {"--version", "version"}, {"-g", "debug"}, {"--debug", "debug"}, {"-w", "no-warnings"}, {"-lib", "library"}, {"--lib", "library"},
    {"-fatbin", "fatbin"}, {"--fatbin", "fatbin"},
    {"-G", "ignored"}, {"--device-debug", "ignored"}, {"-keep", "ignored"}, {"--keep", "ignored"}, {"-save-temps", "ignored"},
    {"-extended-lambda", "ignored"}, {"--extended-lambda", "ignored"}, {"-expt-extended-lambda", "ignored"}, {"--expt-extended-lambda", "ignored"},
    {"-expt-relaxed-constexpr", "ignored"}, {"--expt-relaxed-constexpr", "ignored"}, {"-lineinfo", "ignored"}, {"--generate-line-info", "ignored"},
    {"-forward-unknown-to-host-compiler", "ignored"}, {"--forward-unknown-to-host-compiler", "ignored"}, {"-allow-unsupported-compiler", "ignored"},
    {"--allow-unsupported-compiler", "ignored"}, {"-dlto", "ignored"}, {"-no-align-double", "ignored"}, {"-Wno-deprecated-gpu-targets", "ignored"},
    {"-Wreorder", "ignored"}, {"-Wext-lambda-captures-this", "ignored"}, {"-restrict", "ignored"}, {"--restrict", "ignored"},
    {"-default-device", "ignored"}, {"--default-device", "ignored"}};

Args split(const string& text, char separator) {
  Args out;
  string item;
  std::stringstream in(text);
  while (std::getline(in, item, separator)) out.push_back(item);
  return out;
}

void set_value(Options& o, const string& name, const string& v) {
  if (name == "arch") append(o.arch, split(v, ','));
  else if (name == "gencode") {  // arch=compute_70,code=\"sm_70,compute_70\"
    for (const string& part : split(v, ',')) {
      if (!part.starts_with("arch=")) continue;
      string a = part.substr(5);
      std::erase_if(a, [](char c) { return c == '"' || c == '\\'; });
      o.arch.push_back(a);
    }
  }
  else if (name == "host") append(o.host, split(v, ','));
  else if (name == "linker") o.rest.push_back("-Wl," + v);
  else if (name == "std") o.standard = v;
  else if (name == "-I" || name == "-D" || name == "-U") o.compile.push_back(name + v);
  else if (name == "-L" || name == "-l") o.rest.push_back(name + v);
  else if (name.starts_with("-")) append(o.compile, {name, v});
  else if (name != "ignored") o.value[name] = v;
}

Options parse(Args args) {
  Options o;
  for (size_t i = 0; i < args.size(); i++) {
    const string a = args[i];
    if (starts_with_any(a, {"-I", "-D", "-U", "-M"}) && a.size() > 2 && !kValueOptions.count(a) && !kFlagOptions.count(a)) {
      o.compile.push_back(a);  // -Idir, -DNAME=value, -MD
      continue;
    }
    const size_t eq = a.find('=');
    const string key = a.substr(0, eq);
    const auto valued = kValueOptions.find(key);
    const auto flag = kFlagOptions.find(a);
    if (flag != kFlagOptions.end()) o.flags.insert(flag->second);
    else if (valued != kValueOptions.end()) {
      if (eq == string::npos && i + 1 == args.size()) fail("option " + a + " needs an argument");
      const string v = eq == string::npos ? args[++i] : a.substr(eq + 1);
      if (valued->second != "file") { set_value(o, valued->second, v); continue; }
      std::stringstream words(read_file(v));
      args.insert(args.begin() + long(i) + 1, std::istream_iterator<string>(words), {});
    }
    else if (a.starts_with("-O") && a.size() == 3) o.optimise = a;
    else if (!a.starts_with("-") && std::regex_search(a, std::regex(R"(\.(cu|cc|cpp|cxx|c|C)$)"))) o.sources.push_back(a);
    else o.rest.push_back(a);
  }
  return o;
}

// ---- driving clang --------------------------------------------------------------------------------------------------------------------------------------

struct Driver {
  Options o;
  string root;  // the toolkit directory
  string clang;
  fs::path temporary;

  ~Driver() {
    std::error_code ignored;
    if (!temporary.empty()) fs::remove_all(temporary, ignored);
  }

  bool is_cuda(const string& source) const {
    const auto x = o.value.find("language");
    return source.ends_with(".cu") || (x != o.value.end() && (x->second == "cu" || x->second == "cuda"));
  }
  bool relocatable() const { return o.has("device-c") || o.on("rdc", false); }
  string output(const string& otherwise) const {
    const auto it = o.value.find("output");
    return it == o.value.end() ? otherwise : it->second;
  }
  static string stem(const string& source) { return fs::path(source).stem().string(); }

  fs::path temp() {
    if (temporary.empty()) {
      string t = (fs::temp_directory_path() / "gwcc.XXXXXX").string();
      if (!mkdtemp(t.data())) fail("cannot create a temporary directory");
      temporary = t;
    }
    return temporary;
  }

  int execute(const Args& command) const {
    if (o.has("verbose") || o.has("dryrun")) {
      string line = "#$";
      for (const string& a : command) line += " " + a;
      std::fprintf(stderr, "%s\n", line.c_str());
    }
    return o.has("dryrun") ? 0 : run(command);
  }

  // One PTX image is enough, because the engine does not care for which GPU it was made: the newest that was asked for, within what clang 18 supports.
  string architecture() const {
    int newest = 70;
    for (const string& a : o.arch) {
      const size_t digit = a.find_first_of("0123456789");
      if (digit != string::npos) newest = std::max(newest, std::atoi(a.c_str() + digit));
    }
    static constexpr int known[] = {70, 72, 75, 80, 86, 87, 89, 90};
    return "sm_" + std::to_string(*std::prev(std::upper_bound(std::begin(known), std::end(known), newest)));
  }

  Args device_options() const {
    const bool fast = o.has("fast-math");
    Args a = {"--cuda-path=" + root, "--offload-arch=" + architecture(), "-Wno-unknown-cuda-version", "-Xarch_device", "-O3"};
    if (o.on("ftz", fast)) a.push_back("-fgpu-flush-denormals-to-zero");
    append(a, {"-Xarch_device", o.on("fmad", true) ? "-ffp-contract=fast" : "-ffp-contract=off"});
    if (!o.on("prec-div", !fast)) append(a, {"-mllvm", fast ? "-nvptx-prec-divf32=0" : "-nvptx-prec-divf32=1"});
    if (!o.on("prec-sqrt", !fast)) append(a, {"-mllvm", "-nvptx-prec-sqrtf32=0"});
    if (fast) append(a, {"-D__FAST_MATH__", "-Xarch_device", "-ffast-math"});
    if (relocatable()) a.push_back("-fgpu-rdc");
    return a;
  }
  Args common_options() const {
    Args a = {"-std=" + o.standard, o.optimise};
    if (o.has("debug")) a.push_back("-g");
    if (o.has("no-warnings")) a.push_back("-w");
    return a;
  }
  // Compile one source up to clang's `mode` (-c, -E, ...).
  Args compile_command(const string& source, const string& mode) const {
    Args a = {clang};
    if (is_cuda(source)) {
      append(a, {"-x", "cuda"});
      append(a, device_options());
    } else {
      a.push_back("-I" + root + "/include");
    }
    append(a, common_options());
    append(a, o.host);
    if (o.has("shared")) a.push_back("-fPIC");
    a.push_back(mode);
    append(a, o.compile);
    for (const string& r : o.rest) {
      if (!starts_with_any(r, {"-l", "-L", "-Wl,"}) && !is_object(r)) a.push_back(r);
    }
    a.push_back(source);
    return a;
  }
  static bool is_object(const string& a) { return !a.starts_with("-") && std::regex_search(a, std::regex(R"(\.(o|a|so)(\.[0-9.]+)?$)")); }

  // Relocatable device code needs no device linker, because the engine links PTX. What is left of nvlink's job is to define the hook that each
  // object calls to register itself: one source file that hands all of them to libcudart as one group. Empty if no object needs it.
  string registration_source(const Args& objects) {
    if (objects.empty()) return {};
    string command = "nm";
    for (const string& f : objects) command += " '" + f + "'";
    FILE* const nm = popen((command + " 2>/dev/null").c_str(), "r");
    if (!nm) fail("cannot run nm");
    std::set<string> wanted, defined;
    char line[4096];
    const std::regex hook(R"(([A-Za-z]) (__cudaRegisterLinkedBinary_\w+))");
    while (std::fgets(line, sizeof line, nm)) {
      std::cmatch m;
      if (std::regex_search(line, m, hook)) (m[1] == "U" ? wanted : defined).insert(m[2]);
    }
    pclose(nm);
    for (const string& s : defined) wanted.erase(s);
    if (wanted.empty()) return {};
    std::stringstream text;
    text << "extern \"C\" void __gwRegisterLinkedBinary(void***, void (*)(void**), void*);\n"
            "extern \"C\" void __gwLinkedBinariesComplete(void***);\n"
            "static void** group;\n";
    for (const string& s : wanted) {
      text << "extern \"C\" void " << s << "(void (*globals)(void**), void* wrapper, const char*, void (*)(void*)) {"
           << " __gwRegisterLinkedBinary(&group, globals, wrapper); }\n";
    }
    text << "__attribute__((constructor)) static void complete() { __gwLinkedBinariesComplete(&group); }\n";  // linked last, so it runs last
    const string file = (temp() / "gw_register.cpp").string();
    write_file(file, text.str());
    return file;
  }

  int emit_ptx() const {
    for (const string& s : o.sources) {
      Args a = compile_command(s, "-S");
      a.insert(a.begin() + 1, "--cuda-device-only");
      append(a, {"-o", output(stem(s) + ".ptx")});
      if (const int r = execute(a)) return r;
    }
    return 0;
  }

  int compile_only(const string& mode) const {
    if (o.value.count("output") && o.sources.size() > 1) fail("-o with several source files");
    for (const string& s : o.sources) {
      Args a = compile_command(s, mode);
      if (mode != "-c" && is_cuda(s)) a.push_back("--cuda-host-only");
      if (mode == "-c") append(a, {"-o", output(stem(s) + ".o")});
      else if (o.value.count("output")) append(a, {"-o", output("")});
      if (const int r = execute(a)) return r;
    }
    return 0;
  }

  // For build systems that link with the host linker: the registration hooks as an object file.
  int device_link() {
    Args objects;
    std::copy_if(o.rest.begin(), o.rest.end(), std::back_inserter(objects), is_object);
    string source = registration_source(objects);
    if (source.empty()) write_file(source = (temp() / "empty.cpp").string(), "");
    return execute({clang, "-c", "-fPIC", source, "-o", output("a_dlink.o")});
  }

  int link() {
    Args objects;
    for (const string& s : o.sources) {
      const string object = (temp() / (std::to_string(objects.size()) + "_" + stem(s) + ".o")).string();
      Args a = compile_command(s, "-c");
      append(a, {"-o", object});
      if (const int r = execute(a)) return r;
      objects.push_back(object);
    }
    Args a = {clang};
    if (o.has("shared")) a.push_back("-shared");
    if (o.has("debug")) a.push_back("-g");
    append(a, o.host);
    append(a, objects);
    for (const string& r : o.rest) {
      a.push_back(r);
      if (is_object(r) && !r.ends_with(".so")) objects.push_back(r);
    }
    if (const string source = o.has("dryrun") ? string() : registration_source(objects); !source.empty()) a.push_back(source);
    append(a, {"-L" + root + "/lib64", "-Wl,-rpath," + root + "/lib64"});
    const auto runtime = o.value.find("cudart");
    if (runtime == o.value.end() || runtime->second != "none") a.push_back("-lcudart");
    append(a, {"-ldl", "-lpthread", "-o", output("a.out")});
    return execute(a);
  }

  int main() {
    if (o.has("version")) {
      puts("nvcc: NVIDIA (R) Cuda compiler driver\n(this is gwcc of ghostwarp, CUDA for CPUs)\n"
           "Cuda compilation tools, release 12.1, V12.1.105\nBuild cuda_12.1.r12.1/ghostwarp");
      return 0;
    }
    if (o.has("library")) fail("-lib is not supported: compile with -c and use ar");
    if (o.has("fatbin")) fail("-fatbin is not supported: use -ptx, which every loader of ghostwarp accepts");
    if (o.sources.empty() && std::none_of(o.rest.begin(), o.rest.end(), is_object)) fail("no input files");
    if (o.has("device-link")) return device_link();
    if (o.has("ptx")) return emit_ptx();
    if (o.has("preprocess")) return compile_only("-E");
    if (o.has("M")) return compile_only("-M");
    if (o.has("MM")) return compile_only("-MM");
    if (o.has("compile") || o.has("device-c")) return compile_only("-c");
    return link();
  }
};

string find_clang(const Options& o) {
  if (const char* c = std::getenv("GW_CLANG")) return c;
  if (const auto it = o.value.find("ccbin"); it != o.value.end() && it->second.find("clang") != string::npos) return it->second;
  const char* path = std::getenv("PATH");
  for (const char* name : {"clang++-18", "clang++"}) {
    for (const string& dir : split(path ? path : "", ':')) {
      if (access((dir + "/" + name).c_str(), X_OK) == 0) return dir + "/" + name;
    }
  }
  fail("no clang++-18 in PATH. Set GW_CLANG to its location");
}

}  // namespace

int main(int argc, char** argv) {
  const Args args(argv + 1, argv + argc);
  const string name = fs::path(argv[0]).filename();
  if (name == "ptxas") return ptxas(args);
  if (name == "fatbinary") return fatbinary(args);
  Driver d;
  d.o = parse(args);
  d.root = fs::read_symlink("/proc/self/exe").parent_path().parent_path();
  if (!d.o.has("version")) d.clang = find_clang(d.o);
  return d.main();
}
