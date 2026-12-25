// gwinstant - makes an executable start faster on virtual machines, after it has been linked.
//
//   gwinstant [-o OUT] [--all] [-v] FILE     FILE: a static executable, or a copy of ld-linux-x86-64.so.2
//   gwinstant --list FILE                    show the CPUID instructions and what would happen to them
//
// A file that has been patched before gets the answers of this machine: run it again where a program is installed if that is not where it was built.
//
// Every CPUID instruction in glibc's and libgcc's start-up code becomes a jump to a routine that answers from a table (cpuid_blob.S has the reasons). Nothing else
// changes: on a CPU other than the one gwinstant ran on, the program executes the instructions as before.
//
// How: CPUID has two bytes, a jump needs five. So neighbouring instructions move into a trampoline together with the call. A site is patched only if
// no branch in the whole file jumps into the middle of the moved bytes, and if the moved instructions are straight-line code. Trampolines, routine and
// table live in a new segment at the end of the file, whose program header takes the place of PT_NOTE for .note.gnu.property (a duplicate of PT_GNU_PROPERTY);
// the state word lives in a second one that replaces PT_GNU_PROPERTY itself (CET markings, which matter only if the kernel enforces CET for user programs).
//
// By default only functions known to run before main() are touched, because some answers (APIC ids) differ between logical CPUs and libraries such as hwloc ask for
// them on purpose. The names come from the symbol table: strip afterwards. ld.so contains no other CPUID, so --all is right for it.
#include <cpuid.h>
#include <elf.h>
#include <llvm/MC/MCAsmInfo.h>
#include <llvm/MC/MCContext.h>
#include <llvm/MC/MCDisassembler/MCDisassembler.h>
#include <llvm/MC/MCInst.h>
#include <llvm/MC/MCInstrAnalysis.h>
#include <llvm/MC/MCInstrInfo.h>
#include <llvm/MC/MCRegisterInfo.h>
#include <llvm/MC/MCSubtargetInfo.h>
#include <llvm/MC/TargetRegistry.h>
#include <llvm/Support/TargetSelect.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <vector>

extern "C" const unsigned char gw_cpuid_blob[], gw_cpuid_blob_end[], gw_cpuid_blob_state[];

namespace {

[[noreturn]] void die(const std::string& why) { std::fprintf(stderr, "gwinstant: %s\n", why.c_str()); std::exit(1); }

struct Instruction {
  uint64_t address = 0;
  uint32_t size = 0;
  bool straight = false;             // neither a branch, a call, a return nor anything the decoder does not know
  bool rip = false;                  // has a rip-relative operand ...
  int32_t displacement = 0;          // ... with this displacement
  uint64_t target = 0;               // of a direct branch or call, else 0
};

// Linear decoding with LLVM's tables.
class Decoder {
 public:
  Decoder() {
    LLVMInitializeX86TargetInfo();
    LLVMInitializeX86TargetMC();
    LLVMInitializeX86Disassembler();
    std::string error;
    const char* triple = "x86_64-unknown-linux-gnu";
    const llvm::Target* t = llvm::TargetRegistry::lookupTarget(triple, error);
    if (!t) die(error);
    registers_.reset(t->createMCRegInfo(triple));
    assembly_.reset(t->createMCAsmInfo(*registers_, triple, options_));
    // Everything a program may contain, so that the length of every instruction is known.
    subtarget_.reset(t->createMCSubtargetInfo(triple, "sapphirerapids", ""));
    instructions_.reset(t->createMCInstrInfo());
    context_ = std::make_unique<llvm::MCContext>(llvm::Triple(triple), assembly_.get(), registers_.get(), subtarget_.get());
    disassembler_.reset(t->createMCDisassembler(*subtarget_, *context_));
    analysis_.reset(t->createMCInstrAnalysis(instructions_.get()));
  }
  Instruction decode(const uint8_t* p, size_t available, uint64_t address) const {
    Instruction r;
    r.address = address;
    llvm::MCInst inst;
    uint64_t size = 0;
    if (disassembler_->getInstruction(inst, size, llvm::ArrayRef(p, available), address, llvm::nulls()) != llvm::MCDisassembler::Success || size == 0) {
      r.size = 1;
      return r;
    }
    r.size = uint32_t(size);
    const llvm::MCInstrDesc& d = instructions_->get(inst.getOpcode());
    r.straight = !d.mayAffectControlFlow(inst, *registers_) && !d.isCall() && !d.isReturn() && !d.isTerminator();
    uint64_t target = 0;
    if ((d.isBranch() || d.isCall()) && analysis_->evaluateBranch(inst, address, size, target)) r.target = target;
    for (unsigned i = 0; i + 3 < inst.getNumOperands(); i++) {  // base, scale, index, displacement, segment
      if (!inst.getOperand(i).isReg() || inst.getOperand(i).getReg() == 0 || std::string_view(registers_->getName(inst.getOperand(i).getReg())) != "RIP") continue;
      if (!inst.getOperand(i + 3).isImm()) continue;
      r.rip = true;
      r.displacement = int32_t(inst.getOperand(i + 3).getImm());
    }
    return r;
  }

 private:
  llvm::MCTargetOptions options_;
  std::unique_ptr<llvm::MCRegisterInfo> registers_;
  std::unique_ptr<llvm::MCAsmInfo> assembly_;
  std::unique_ptr<llvm::MCSubtargetInfo> subtarget_;
  std::unique_ptr<llvm::MCInstrInfo> instructions_;
  std::unique_ptr<llvm::MCContext> context_;
  std::unique_ptr<llvm::MCDisassembler> disassembler_;
  std::unique_ptr<llvm::MCInstrAnalysis> analysis_;
};

// Functions of glibc 2.31 to 2.41 and of libgcc that ask CPUID before main(), and ghostwarp's own (host.cpp). Compilers append suffixes such as .constprop.0.
bool runs_at_startup(std::string_view name) {
  for (std::string_view f : {"init_cpu_features", "get_common_indices", "get_extended_indices", "update_active", "update_usable", "get_common_cache_info", "handle_intel", "intel_check_word",
                             "handle_amd", "handle_zhaoxin", "dl_init_cacheinfo", "init_cacheinfo", "__libc_start_main", "__cpu_indicator_init", "cpu_indicator_init", "_dl_relocate_static_pie",
                             "_dl_non_dynamic_init", "get_cet_status", "_dl_cet_setup_features", "gw_startup_identity"}) {
    if (name.substr(0, f.size()) == f && (name.size() == f.size() || name[f.size()] == '.' || name[f.size()] == '_')) return true;
  }
  return false;
}

struct Row { uint32_t leaf, subleaf, out[4]; };
// What start-up code may ask. Anything else is answered by the CPU.
std::vector<Row> host_table() {
  std::vector<Row> t;
  auto ask = [&](uint32_t leaf, uint32_t subleaf, bool matters) {
    Row r{leaf, matters ? subleaf : ~0u, {}};
    __cpuid_count(leaf, subleaf, r.out[0], r.out[1], r.out[2], r.out[3]);
    if (leaf == 1) r.out[1] &= 0x00ffffff;               // as logical CPU 0 answers: the same file every time
    if (leaf == 0xB || leaf == 0x1F) r.out[3] = 0;
    t.push_back(r);
  };
  uint32_t basic = 0, extended = 0, x;
  __cpuid(0, basic, x, x, x);
  __cpuid(0x80000000u, extended, x, x, x);
  if (basic < 7) die("this CPU is too old");
  ask(1, 0, false);                  // the fingerprint: these two must come first
  ask(7, 0, true);
  if (basic >= 2) ask(2, 0, false);  // cache descriptors: 33 of the 68 questions
  if (basic >= 4) for (uint32_t i = 0; i < 6; i++) ask(4, i, true);
  ask(0, 0, false);
  ask(7, 1, true);
  ask(7, 2, true);
  for (uint32_t leaf : {0xBu, 0x1Fu}) if (basic >= leaf) for (uint32_t i = 0; i < 4; i++) ask(leaf, i, true);
  if (basic >= 0xD) for (uint32_t i = 0; i < 20; i++) ask(0xD, i, true);  // sizes of the register state components
  if (basic >= 0x14) { ask(0x14, 0, true); ask(0x14, 1, true); }
  if (basic >= 0x19) ask(0x19, 0, true);
  for (uint32_t leaf : {0x80000000u, 0x80000001u, 0x80000005u, 0x80000006u, 0x80000007u, 0x80000008u}) if (extended >= leaf || leaf == 0x80000000u) ask(leaf, 0, false);
  return t;
}

// The table as it follows the routine: always the same size, so that it can be replaced in a finished file.
constexpr size_t kMostRows = 80;
const size_t kRoutine = size_t(gw_cpuid_blob_end - gw_cpuid_blob), kState = size_t(gw_cpuid_blob_state - gw_cpuid_blob);
std::string table_bytes() {
  std::vector<Row> table = host_table();
  const uint64_t n = table.size();
  if (n > kMostRows) die("internal error: too many answers");
  table.resize(kMostRows, Row{});
  std::string r(reinterpret_cast<const char*>(&n), 8);
  return r.append(reinterpret_cast<const char*>(table.data()), table.size() * sizeof(Row));
}
// Is there a routine in this file already? Then only its table changes.
bool refresh(std::string& file) {
  const std::string_view routine(reinterpret_cast<const char*>(gw_cpuid_blob), kRoutine);
  const std::string table = table_bytes();
  for (size_t at = file.find(routine.substr(0, kState + 3)); at != file.npos; at = file.find(routine.substr(0, kState + 3), at + 1)) {
    if (at % 4096 != 0 || at + kRoutine + table.size() > file.size() || std::string_view(file).substr(at + kState + 7, kRoutine - kState - 7) != routine.substr(kState + 7)) continue;
    file.replace(at + kRoutine, table.size(), table);
    return true;
  }
  return false;
}

struct Site {
  uint64_t cpuid = 0;                // address of the instruction
  std::string function;
  size_t first = 0, last = 0;        // moved instructions [first, last], indices into the decoded text
  std::string refused;
};

class Patcher {
 public:
  Patcher(std::string file, bool all, bool verbose) : file_(std::move(file)), all_(all), verbose_(verbose) {
    if (file_.size() < sizeof(Elf64_Ehdr) || std::memcmp(file_.data(), ELFMAG, SELFMAG) != 0 || header().e_machine != EM_X86_64 || (header().e_type != ET_EXEC && header().e_type != ET_DYN)) {
      die("not an x86-64 executable");
    }
    for (int i = 0; i < header().e_phnum; i++) if (segment(i).p_type == PT_INTERP) die("dynamically linked: patch the dynamic linker instead (see the comment in gwinstant.cpp)");
    read_sections();
    find_sites();
  }

  void list() const {
    for (const Site& s : sites_) std::printf("%#lx %-40s %s\n", s.cpuid, s.function.c_str(), s.refused.empty() ? "patched" : s.refused.c_str());
  }

  std::string run() {
    size_t patched = 0;
    for (const Site& s : sites_) patched += s.refused.empty();
    if (!patched) die("nothing to do: no CPUID instruction in start-up code");
    int code_header = -1, state_header = -1;
    for (int i = 0; i < header().e_phnum; i++) {
      if (segment(i).p_type == PT_GNU_PROPERTY) state_header = i;
      if (segment(i).p_type == PT_NOTE && code_header < 0) code_header = i;
    }
    if (code_header < 0 || state_header < 0) die("no program header to spare (link with -Wl,-z,ibt or keep .note.gnu.property)");

    uint64_t end = 0;
    for (int i = 0; i < header().e_phnum; i++) if (segment(i).p_type == PT_LOAD) end = std::max(end, segment(i).p_vaddr + segment(i).p_memsz);
    const uint64_t code = (end + 4095) & ~4095ull, code_offset = (file_.size() + 4095) & ~size_t(4095);
    std::string body = make_routine();
    std::map<uint64_t, uint64_t> trampolines;
    for (const Site& s : sites_) {
      if (!s.refused.empty()) continue;
      while (body.size() % 16) body += '\xCC';
      trampolines[text_[s.first].address] = code + body.size();
      body += make_trampoline(s, code, body.size());
    }
    const uint64_t state = (code + body.size() + 4095) & ~4095ull;
    const int64_t distance = int64_t(state) - int64_t(code + kState + 7);
    put32(body, kState + 3, distance);

    for (const Site& s : sites_) {
      if (!s.refused.empty()) continue;
      const uint64_t from = text_[s.first].address, to = text_[s.last].address + text_[s.last].size;
      const size_t at = offset_of(from);
      std::string jump = "\xE9????";
      put32(jump, 1, int64_t(trampolines[from]) - int64_t(from + 5));
      jump.resize(size_t(to - from), '\xCC');
      file_.replace(at, jump.size(), jump);
    }
    file_.resize(code_offset, '\0');
    file_ += body;
    file_.resize(code_offset + (state - code), '\0');
    file_.append(16, '\0');          // the state word has file contents: a segment without any would be legal, but some loaders get it wrong
    segment(code_header) = {PT_LOAD, PF_R | PF_X, code_offset, code, code, body.size(), body.size(), 4096};
    segment(state_header) = {PT_LOAD, PF_R | PF_W, code_offset + (state - code), state, state, 16, 16, 4096};
    sort_segments();
    if (verbose_) std::fprintf(stderr, "gwinstant: %zu of %zu CPUID instructions answered from memory, %zu bytes added\n", patched, sites_.size(), size_t(state - code) + 16);
    return std::move(file_);
  }

 private:
  Elf64_Ehdr& header() { return *reinterpret_cast<Elf64_Ehdr*>(file_.data()); }
  const Elf64_Ehdr& header() const { return *reinterpret_cast<const Elf64_Ehdr*>(file_.data()); }
  Elf64_Phdr& segment(int i) { return reinterpret_cast<Elf64_Phdr*>(file_.data() + header().e_phoff)[i]; }

  static void put32(std::string& s, size_t at, int64_t v) {
    if (v != int32_t(v)) die("program too large for 32-bit displacements");
    const int32_t n = int32_t(v);
    std::memcpy(&s[at], &n, 4);
  }

  void read_sections() {
    const Elf64_Ehdr& h = header();
    if (!h.e_shoff || h.e_shoff + uint64_t(h.e_shnum) * sizeof(Elf64_Shdr) > file_.size()) die("no section headers: run gwinstant before strip");
    const auto* s = reinterpret_cast<const Elf64_Shdr*>(file_.data() + h.e_shoff);
    for (int i = 0; i < h.e_shnum; i++) {
      if (s[i].sh_type == SHT_PROGBITS && (s[i].sh_flags & SHF_EXECINSTR)) code_.push_back(s[i]);
      if (s[i].sh_type != SHT_SYMTAB) continue;
      const auto* y = reinterpret_cast<const Elf64_Sym*>(file_.data() + s[i].sh_offset);
      const char* names = file_.data() + s[s[i].sh_link].sh_offset;
      for (size_t k = 0; k < s[i].sh_size / sizeof(Elf64_Sym); k++) if (ELF64_ST_TYPE(y[k].st_info) == STT_FUNC) functions_[y[k].st_value] = names + y[k].st_name;
    }
    if (functions_.empty() && !all_) die("no symbol table: run gwinstant before strip, or use --all");
  }
  size_t offset_of(uint64_t address) const {
    for (const Elf64_Shdr& s : code_) if (address >= s.sh_addr && address < s.sh_addr + s.sh_size) return size_t(address - s.sh_addr + s.sh_offset);
    die("address outside the code");
  }

  void find_sites() {
    const Decoder decoder;
    std::set<uint64_t> targets;
    std::vector<size_t> found;
    for (const Elf64_Shdr& s : code_) {
      const auto* p = reinterpret_cast<const uint8_t*>(file_.data() + s.sh_offset);
      for (uint64_t at = 0; at < s.sh_size;) {
        // Functions start where the symbol table says, whatever padding or data before them decoded to.
        const auto next = functions_.upper_bound(s.sh_addr + at);
        const Instruction i = decoder.decode(p + at, size_t(s.sh_size - at), s.sh_addr + at);
        const bool crosses = next != functions_.end() && next->first < i.address + i.size;
        if (i.target) targets.insert(i.target);
        if (!crosses && i.size == 2 && p[at] == 0x0F && p[at + 1] == 0xA2) found.push_back(text_.size());
        text_.push_back(i);
        at = crosses ? next->first - s.sh_addr : at + i.size;
      }
    }
    for (const auto& [address, name] : functions_) targets.insert(address);
    for (size_t k : found) sites_.push_back(plan(k, targets));
  }

  // Which instructions to move. After the CPUID if possible, before it if the block ends there.
  Site plan(size_t cpuid, const std::set<uint64_t>& targets) const {
    Site s;
    s.cpuid = text_[cpuid].address;
    s.first = s.last = cpuid;
    if (auto f = functions_.upper_bound(s.cpuid); f != functions_.begin()) s.function = std::prev(f)->second;
    if (!all_ && !runs_at_startup(s.function)) { s.refused = "left alone: may run after main() has started"; return s; }
    auto bytes = [&] { return text_[s.last].address + text_[s.last].size - text_[s.first].address; };
    auto movable = [&](size_t i) { return i < text_.size() && text_[i].straight && !(text_[i].size == 2 && is_cpuid(text_[i].address)); };
    while (bytes() < 5) {
      const size_t next = s.last + 1;
      if (!movable(next) || text_[next].address != text_[s.last].address + text_[s.last].size || targets.count(text_[next].address)) break;
      s.last = next;
    }
    while (bytes() < 5) {
      if (targets.count(text_[s.first].address) || s.first == 0 || !movable(s.first - 1) || text_[s.first - 1].address + text_[s.first - 1].size != text_[s.first].address) break;
      s.first--;
    }
    if (bytes() < 5) s.refused = "left alone: no room for a jump";
    return s;
  }
  bool is_cpuid(uint64_t address) const { const size_t at = offset_of(address); return uint8_t(file_[at]) == 0x0F && uint8_t(file_[at + 1]) == 0xA2; }

  static std::string make_routine() { return std::string(reinterpret_cast<const char*>(gw_cpuid_blob), kRoutine) + table_bytes(); }

  // The instruction at its new address. A rip-relative operand keeps pointing to the same place.
  std::string moved(const Instruction& i, uint64_t address) const {
    std::string b = file_.substr(offset_of(i.address), i.size);
    if (!i.rip) return b;
    for (size_t at = 2; at + 4 <= b.size(); at++) {  // ModRM 00rrr101, then the displacement
      int32_t d;
      std::memcpy(&d, &b[at], 4);
      if (d != i.displacement || (uint8_t(b[at - 1]) & 0xC7) != 0x05) continue;
      put32(b, at, int64_t(d) + int64_t(i.address) - int64_t(address));
      return b;
    }
    die("cannot move the instruction at " + std::to_string(i.address));
  }

  std::string make_trampoline(const Site& s, uint64_t code, size_t offset) const {
    std::string t;
    auto here = [&] { return code + offset + t.size(); };
    for (size_t i = s.first; i <= s.last; i++) {
      if (text_[i].address != s.cpuid) { t += moved(text_[i], here()); continue; }
      t += std::string("\x48\x8D\x64\x24\x80", 5);              // lea rsp, [rsp - 128]: leaf functions keep data in the red zone
      t += std::string("\xE8????", 5);                          // call the routine at the start of the segment
      put32(t, t.size() - 4, int64_t(code) - int64_t(here()));
      t += std::string("\x48\x8D\xA4\x24\x80\0\0\0", 8);        // lea rsp, [rsp + 128]
    }
    t += "\xE9????";
    put32(t, t.size() - 4, int64_t(text_[s.last].address + text_[s.last].size) - int64_t(here()));
    return t;
  }

  // Loaders expect PT_LOAD entries in ascending order.
  void sort_segments() {
    std::vector<Elf64_Phdr> v;
    for (int i = 0; i < header().e_phnum; i++) v.push_back(segment(i));
    std::vector<Elf64_Phdr> loads;
    std::copy_if(v.begin(), v.end(), std::back_inserter(loads), [](const Elf64_Phdr& p) { return p.p_type == PT_LOAD; });
    std::stable_sort(loads.begin(), loads.end(), [](const Elf64_Phdr& a, const Elf64_Phdr& b) { return a.p_vaddr < b.p_vaddr; });
    std::vector<Elf64_Phdr> sorted;
    bool placed = false;
    for (const Elf64_Phdr& p : v) {
      if (p.p_type != PT_LOAD) { sorted.push_back(p); continue; }
      if (!placed) sorted.insert(sorted.end(), loads.begin(), loads.end());
      placed = true;
    }
    for (int i = 0; i < header().e_phnum; i++) segment(i) = sorted[size_t(i)];
  }

  std::string file_;
  bool all_, verbose_;
  std::vector<Elf64_Shdr> code_;
  std::map<uint64_t, std::string> functions_;
  std::vector<Instruction> text_;
  std::vector<Site> sites_;
};

}  // namespace

int main(int argc, char** argv) {
  std::string in, out;
  bool all = false, list = false, verbose = false;
  for (int i = 1; i < argc; i++) {
    const std::string a = argv[i];
    if (a == "-o" && i + 1 < argc) out = argv[++i];
    else if (a == "--all") all = true;
    else if (a == "--list") list = true;
    else if (a == "-v") verbose = true;
    else if (in.empty() && a[0] != '-') in = a;
    else die("usage: gwinstant [-o OUT] [--all] [--list] [-v] FILE");
  }
  if (in.empty()) die("usage: gwinstant [-o OUT] [--all] [--list] [-v] FILE");
  std::ifstream f(in, std::ios::binary);
  if (!f) die("cannot read " + in);
  std::string bytes((std::istreambuf_iterator<char>(f)), {});
  std::string result;
  if (!list && refresh(bytes)) {
    result = std::move(bytes);
    if (verbose) std::fprintf(stderr, "gwinstant: patched before; answers replaced by this machine's\n");
  } else {
    Patcher p(std::move(bytes), all, verbose);
    if (list) { p.list(); return 0; }
    result = p.run();
  }
  if (out.empty()) out = in;
  const std::string temp = out + ".gwinstant";
  { std::ofstream o(temp, std::ios::binary); o.write(result.data(), std::streamsize(result.size())); if (!o) die("cannot write " + temp); }
  std::error_code e;
  std::filesystem::permissions(temp, std::filesystem::status(in).permissions(), e);
  std::filesystem::rename(temp, out, e);
  if (e) die("cannot write " + out + ": " + e.message());
  return 0;
}
