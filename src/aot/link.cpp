#include "aot/link.h"

#include <elf.h>

#include <algorithm>
#include <cstring>
#include <map>
#include <unordered_map>

namespace gw::aot {
namespace {

constexpr uint64_t align_up(uint64_t v, uint64_t a) { return (v + a - 1) & ~(a - 1); }
bool starts_with(std::string_view s, std::string_view p) { return s.substr(0, p.size()) == p; }

struct Failure { std::string why; };  // thrown and caught inside this file
[[noreturn]] void refuse(std::string why) { throw Failure{std::move(why)}; }

// One input object, viewed in place.
struct Object {
  explicit Object(std::string_view d) : data(d) {
    if (data.size() < sizeof(Elf64_Ehdr)) refuse("object file is truncated");
    const auto* h = at<Elf64_Ehdr>(0);
    if (std::memcmp(h->e_ident, ELFMAG, SELFMAG) != 0 || h->e_ident[EI_CLASS] != ELFCLASS64 || h->e_type != ET_REL || h->e_machine != EM_X86_64) {
      refuse("not a relocatable x86-64 ELF object");
    }
    sections = {at<Elf64_Shdr>(h->e_shoff, h->e_shnum), h->e_shnum};
    if (h->e_shstrndx >= sections.size()) refuse("object without section names");
    names = contents(sections[h->e_shstrndx]);
    for (const Elf64_Shdr& s : sections) {
      if (s.sh_type != SHT_SYMTAB) continue;
      symbols = {at<Elf64_Sym>(s.sh_offset, s.sh_size / sizeof(Elf64_Sym)), s.sh_size / sizeof(Elf64_Sym)};
      if (s.sh_link >= sections.size()) refuse("symbol table without names");
      symbol_names = contents(sections[s.sh_link]);
    }
    address.resize(sections.size(), 0);
  }
  template <class T> const T* at(uint64_t offset, uint64_t count = 1) const {
    if (offset > data.size() || count > (data.size() - offset) / sizeof(T)) refuse("object file is truncated");
    return reinterpret_cast<const T*>(data.data() + offset);
  }
  std::string_view contents(const Elf64_Shdr& s) const { return s.sh_type == SHT_NOBITS ? std::string_view() : std::string_view(at<char>(s.sh_offset, s.sh_size), s.sh_size); }
  static std::string_view text(std::string_view table, uint32_t offset) { return offset < table.size() ? std::string_view(table.data() + offset) : std::string_view(); }
  std::string_view section_name(const Elf64_Shdr& s) const { return text(names, s.sh_name); }
  std::string_view symbol_name(const Elf64_Sym& s) const {
    return ELF64_ST_TYPE(s.st_info) == STT_SECTION && s.st_shndx < sections.size() ? section_name(sections[s.st_shndx]) : text(symbol_names, s.st_name);
  }

  std::string_view data, names, symbol_names;
  std::span<const Elf64_Shdr> sections;
  std::span<const Elf64_Sym> symbols;
  std::vector<uint32_t> address;     // image offset of each section, 0 = not in the image
  const Object* twin = nullptr;      // an earlier object with the same code: this one is not stored
};

enum class Part { Drop, Constants, Code, Patched };

Part part_of(const Object& o, const Elf64_Shdr& s) {
  if (!(s.sh_flags & SHF_ALLOC) || s.sh_size == 0 || s.sh_type == SHT_NOTE) return Part::Drop;
  const std::string_view n = o.section_name(s);
  if (starts_with(n, ".eh_frame") || starts_with(n, ".gcc_except_table")) return Part::Drop;
  if (s.sh_flags & SHF_TLS) refuse("thread-local data in section " + std::string(n));
  if (s.sh_flags & SHF_EXECINSTR) return Part::Code;
  if (!(s.sh_flags & SHF_WRITE)) return Part::Constants;
  if (starts_with(n, ".data.rel.ro")) return Part::Patched;  // constants that contain addresses
  refuse("writable data in section " + std::string(n));
}

// Do two objects differ in nothing but names? Compilers often make the same code of a kernel for two instruction sets, or for a fixed and for any block shape.
bool same_code(const Object& a, const Object& b) {
  struct Flat { std::vector<uint32_t> sections, position; std::vector<const Elf64_Shdr*> relocations; };  // kept sections; section -> index among them
  auto flat = [](const Object& o) {
    Flat f;
    f.position.assign(o.sections.size(), UINT32_MAX);
    for (uint32_t i = 0; i < o.sections.size(); i++) if (part_of(o, o.sections[i]) != Part::Drop) { f.position[i] = uint32_t(f.sections.size()); f.sections.push_back(i); }
    for (const Elf64_Shdr& s : o.sections) if (s.sh_type == SHT_RELA && s.sh_info < f.position.size() && f.position[s.sh_info] != UINT32_MAX) f.relocations.push_back(&s);
    return f;
  };
  const Flat x = flat(a), y = flat(b);
  if (x.sections.size() != y.sections.size() || x.relocations.size() != y.relocations.size()) return false;
  for (size_t i = 0; i < x.sections.size(); i++) {
    const Elf64_Shdr &s = a.sections[x.sections[i]], &t = b.sections[y.sections[i]];
    if (part_of(a, s) != part_of(b, t) || s.sh_type != t.sh_type || s.sh_addralign != t.sh_addralign || s.sh_size != t.sh_size || a.contents(s) != b.contents(t)) return false;
  }
  for (size_t i = 0; i < x.relocations.size(); i++) {
    const Elf64_Shdr &s = *x.relocations[i], &t = *y.relocations[i];
    if (x.position[s.sh_info] != y.position[t.sh_info] || s.sh_size != t.sh_size) return false;
    const size_t n = s.sh_size / sizeof(Elf64_Rela);
    const auto *p = a.at<Elf64_Rela>(s.sh_offset, n), *q = b.at<Elf64_Rela>(t.sh_offset, n);
    for (size_t j = 0; j < n; j++) {
      if (p[j].r_offset != q[j].r_offset || p[j].r_addend != q[j].r_addend || ELF64_R_TYPE(p[j].r_info) != ELF64_R_TYPE(q[j].r_info)) return false;
      if (ELF64_R_SYM(p[j].r_info) >= a.symbols.size() || ELF64_R_SYM(q[j].r_info) >= b.symbols.size()) return false;
      const Elf64_Sym &u = a.symbols[ELF64_R_SYM(p[j].r_info)], &v = b.symbols[ELF64_R_SYM(q[j].r_info)];
      const bool inside = u.st_shndx < a.sections.size() && u.st_shndx != SHN_UNDEF && v.st_shndx < b.sections.size() && v.st_shndx != SHN_UNDEF;
      if (inside ? x.position[u.st_shndx] != y.position[v.st_shndx] || u.st_value != v.st_value || ELF64_ST_BIND(u.st_info) == STB_WEAK || ELF64_ST_BIND(v.st_info) == STB_WEAK
                 : u.st_shndx != v.st_shndx || a.symbol_name(u) != b.symbol_name(v)) return false;
    }
  }
  return true;
}

class Linker {
 public:
  explicit Linker(const LinkInput& in) : in_(in) {}

  std::string run() {
    objects_.reserve(in_.objects.size());  // twins point into it
    for (std::string_view d : in_.objects) {
      Object o(d);
      const auto same = std::find_if(objects_.begin(), objects_.end(), [&](const Object& other) { return !other.twin && same_code(other, o); });
      if (same != objects_.end()) o.twin = &*same;
      objects_.push_back(std::move(o));
    }
    header_.magic = kImageMagic;
    header_.version = kImageVersion;
    header_.code_abi = uint16_t(GW_CODE_ABI);
    header_.source = in_.source;
    header_.align = 64;
    out_.resize(sizeof(ImageHeader));
    tables();
    place(Part::Constants);
    out_.resize(align_up(out_.size(), 64));
    header_.code = uint32_t(out_.size());
    place(Part::Code);
    define_symbols();
    scan();
    make_stubs();
    header_.code_bytes = uint32_t(out_.size()) - header_.code;
    names_of_imports();
    if (!imports_.empty() || !got_.empty() || has(Part::Patched)) {
      out_.resize(align_up(out_.size(), kPage));
      header_.patch = uint32_t(out_.size());
      for (Import& i : imports_) { i.slot = uint32_t(out_.size()); out_.resize(out_.size() + 8); }
      for (auto& [target, slot] : got_) { slot = uint32_t(out_.size()); out_.resize(out_.size() + 8); fixups_.push_back({slot, -1, target}); }
      place(Part::Patched);
    }
    relocate();
    finish();
    return std::move(out_);
  }

 private:
  struct Import { std::string name; uint32_t name_at = 0, slot = 0, stub = 0; bool called = false; };
  struct Target { int32_t import; int64_t value; };  // import < 0: value is an image offset

  bool has(Part p) const {
    for (const Object& o : objects_) for (const Elf64_Shdr& s : o.sections) if (part_of(o, s) == p) return true;
    return false;
  }
  template <class T> uint32_t append(const T* p, size_t n, size_t alignment = alignof(T)) {
    out_.resize(align_up(out_.size(), alignment));
    const uint32_t at = uint32_t(out_.size());
    out_.append(reinterpret_cast<const char*>(p), n * sizeof(T));
    return at;
  }
  uint32_t reserve(size_t n) {
    out_.resize(align_up(out_.size(), 8));
    const uint32_t at = uint32_t(out_.size());
    out_.resize(at + n);
    return at;
  }

  // Everything whose size is known before layout. Import and fixup tables follow the code.
  void tables() {
    header_.kernel_count = uint32_t(in_.kernels.size());
    header_.variant_count = uint32_t(in_.variants.size());
    header_.kernels = reserve(in_.kernels.size() * sizeof(KernelEntry));
    header_.variants = reserve(in_.variants.size() * sizeof(VariantEntry));
    kernels_.resize(in_.kernels.size());
    variants_.resize(in_.variants.size());
    for (size_t i = 0; i < in_.kernels.size(); i++) {
      const KernelInput& k = in_.kernels[i];
      KernelEntry& e = kernels_[i];
      e = {};
      e.name = append(k.info.name.data(), k.info.name.size());
      e.name_bytes = uint32_t(k.info.name.size());
      Writer w;
      encode(k.info, w);
      const std::string s = w.take();
      e.info = append(s.data(), s.size());
      e.info_bytes = uint32_t(s.size());
      e.summary = append(k.summary.data(), k.summary.size(), 8);
      e.summary_words = uint32_t(k.summary.size());
      e.content = k.content;
    }
    for (size_t i = 0; i < in_.variants.size(); i++) {
      const VariantInput& v = in_.variants[i];
      if (v.kernel >= in_.kernels.size() || v.entry[kEntryBlocks].empty()) refuse("variant without kernel or blocks entry");
      VariantEntry& e = variants_[i];
      e = {};
      e.kernel = v.kernel;
      Writer w;
      encode(v.spec, w);
      encode(v.traits, w);
      const std::string s = w.take();
      e.spec = append(s.data(), s.size());
      e.spec_bytes = uint32_t(s.size());
      e.isa = uint8_t(v.spec.isa);
      e.fp16 = v.spec.fp16;
      e.bf16 = v.spec.bf16;
      e.key = v.key;
      e.cost = v.cost;
    }
    if (in_.program) {
      Writer w;
      encode(*in_.program, w);
      const std::string s = w.take();
      header_.program = append(s.data(), s.size());
      header_.program_bytes = uint32_t(s.size());
    }
  }

  void place(Part part) {
    for (Object& o : objects_) {
      if (o.twin) { place_like_twin(o, part); continue; }
      for (size_t i = 0; i < o.sections.size(); i++) {
        const Elf64_Shdr& s = o.sections[i];
        if (part_of(o, s) != part) continue;
        const uint64_t a = std::max<uint64_t>(1, s.sh_addralign);
        if ((a & (a - 1)) || s.sh_size > (1u << 28)) refuse("section " + std::string(o.section_name(s)) + " has an impossible size or alignment");
        if (a > kPage) refuse("section " + std::string(o.section_name(s)) + " wants more than page alignment");
        header_.align = std::max(header_.align, uint32_t(a));
        const size_t at = align_up(out_.size(), a);
        out_.resize(at, part == Part::Code ? '\xCC' : '\0');
        o.address[i] = uint32_t(at);
        out_.append(o.contents(s));
        out_.resize(at + s.sh_size);  // .bss-like constants
        if (out_.size() > 0x7fffffff) refuse("image exceeds 2 GB");
      }
    }
  }

  static void place_like_twin(Object& o, Part part) {
    size_t t = 0;
    for (size_t i = 0; i < o.sections.size(); i++) {
      if (part_of(o, o.sections[i]) == Part::Drop) continue;
      while (part_of(*o.twin, o.twin->sections[t]) == Part::Drop) t++;
      if (part_of(o, o.sections[i]) == part) o.address[i] = o.twin->address[t];
      t++;
    }
  }

  void define_symbols() {
    for (const Object& o : objects_) {
      for (const Elf64_Sym& s : o.symbols) {
        if (ELF64_ST_BIND(s.st_info) == STB_LOCAL || s.st_shndx == SHN_UNDEF) continue;
        if (s.st_shndx >= o.sections.size() || !o.address[s.st_shndx]) continue;
        const uint32_t at = o.address[s.st_shndx] + uint32_t(s.st_value);
        const auto [it, fresh] = defined_.try_emplace(o.symbol_name(s), Definition{at, ELF64_ST_BIND(s.st_info) == STB_WEAK});
        if (fresh) continue;
        if (it->second.weak) it->second = {at, ELF64_ST_BIND(s.st_info) == STB_WEAK};
        else if (ELF64_ST_BIND(s.st_info) != STB_WEAK) refuse("duplicate symbol " + std::string(o.symbol_name(s)));
      }
    }
    if (in_.offsets) {
      in_.offsets->clear();
      for (const std::string& name : in_.symbols) {
        const auto it = defined_.find(name);
        in_.offsets->push_back(name.empty() || it == defined_.end() ? 0 : it->second.at);
      }
    }
    for (size_t i = 0; i < in_.variants.size(); i++) {
      for (uint32_t e = 0; e < kEntryPoints; e++) {
        const std::string& name = in_.variants[i].entry[e];
        if (name.empty()) continue;
        const auto it = defined_.find(name);
        if (it == defined_.end()) refuse("entry " + name + " is not defined");
        variants_[i].entry[e] = it->second.at;
        for (const Object& o : objects_) {
          for (const Elf64_Sym& s : o.symbols) if (s.st_shndx != SHN_UNDEF && o.symbol_name(s) == name) variants_[i].code_bytes += uint32_t(s.st_size);
        }
      }
    }
  }

  Target resolve(const Object& o, const Elf64_Sym& s) {
    if (s.st_shndx == SHN_UNDEF || s.st_shndx == SHN_COMMON) {
      const std::string_view name = o.symbol_name(s);
      if (const auto it = defined_.find(name); it != defined_.end()) return {-1, it->second.at};
      const auto [it, fresh] = import_index_.try_emplace(std::string(name), int32_t(imports_.size()));
      if (fresh) imports_.push_back({std::string(name), 0, 0, 0, false});
      return {it->second, 0};
    }
    if (s.st_shndx >= o.sections.size() || !o.address[s.st_shndx]) refuse("reference to dropped section or absolute symbol " + std::string(o.symbol_name(s)));
    if (ELF64_ST_BIND(s.st_info) == STB_WEAK) return {-1, defined_.at(o.symbol_name(s)).at};
    return {-1, int64_t(o.address[s.st_shndx] + s.st_value)};
  }

  template <class F> void each_relocation(F f) {
    for (Object& o : objects_) {
      if (o.twin) continue;
      for (const Elf64_Shdr& r : o.sections) {
        if (r.sh_type != SHT_RELA || r.sh_info >= o.sections.size() || part_of(o, o.sections[r.sh_info]) == Part::Drop) continue;
        const size_t n = r.sh_size / sizeof(Elf64_Rela);
        const auto* rela = o.at<Elf64_Rela>(r.sh_offset, n);
        for (size_t i = 0; i < n; i++) {
          if (ELF64_R_SYM(rela[i].r_info) >= o.symbols.size()) refuse("relocation without symbol");
          const uint32_t type = ELF64_R_TYPE(rela[i].r_info), width = type == R_X86_64_64 || type == R_X86_64_PC64 ? 8 : 4;
          const uint64_t size = o.sections[r.sh_info].sh_size;
          if (type != R_X86_64_NONE && (size < width || rela[i].r_offset > size - width)) refuse("relocation outside its section");
          f(o, r.sh_info, rela[i], o.symbols[ELF64_R_SYM(rela[i].r_info)]);
        }
      }
    }
  }

  // An access through the GOT to something inside the image needs no GOT: `mov x@GOTPCREL(%rip), reg` becomes `lea x(%rip), reg`.
  static bool relaxable(const char* place) { return uint8_t(place[-2]) == 0x8B && (uint8_t(place[-1]) & 0xC7) == 0x05; }

  // First pass over the relocations: which imports, stubs and address slots are needed. No address inside the patched part is known yet.
  void scan() {
    each_relocation([&](Object& o, uint32_t section, const Elf64_Rela& r, const Elf64_Sym& s) {
      const uint32_t type = ELF64_R_TYPE(r.r_info);
      const bool patched = part_of(o, o.sections[section]) == Part::Patched;
      const bool to_patched = s.st_shndx < o.sections.size() && s.st_shndx != SHN_UNDEF && part_of(o, o.sections[s.st_shndx]) == Part::Patched;
      switch (type) {
        case R_X86_64_NONE: return;
        case R_X86_64_PC32: case R_X86_64_PLT32: case R_X86_64_PC64:
          if (to_patched) return;
          if (const Target t = resolve(o, s); t.import >= 0) {
            if (type != R_X86_64_PLT32) refuse("direct reference to external symbol " + std::string(o.symbol_name(s)) + ": compile with -fPIC");
            imports_[size_t(t.import)].called = true;
          }
          return;
        case R_X86_64_GOTPCREL: case R_X86_64_GOTPCRELX: case R_X86_64_REX_GOTPCRELX: {
          if (to_patched) refuse("address of a patched constant taken through the GOT");
          const Target t = resolve(o, s);
          if (t.import < 0 && !relaxable(&out_[o.address[section] + r.r_offset])) got_.try_emplace(t.value, 0);
          return;
        }
        case R_X86_64_64:
          if (!patched) refuse("absolute address in read-only section " + std::string(o.section_name(o.sections[section])));
          if (!to_patched) resolve(o, s);
          return;
        default: refuse("relocation type " + std::to_string(type) + " against " + std::string(o.symbol_name(s)) + ": compile with -fPIC -mcmodel=small");
      }
    });
  }

  // A call to an import goes through `jmp *slot(%rip)`.
  void make_stubs() {
    for (Import& i : imports_) {
      if (!i.called) continue;
      out_.resize(align_up(out_.size(), 8), '\xCC');
      i.stub = uint32_t(out_.size());
      out_.append("\xFF\x25\0\0\0\0\xCC\xCC", 8);
    }
  }

  void names_of_imports() {
    for (Import& i : imports_) i.name_at = append(i.name.data(), i.name.size());
    header_.import_count = uint32_t(imports_.size());
    header_.imports = reserve(imports_.size() * sizeof(ImportEntry));
    size_t absolute = got_.size();
    each_relocation([&](Object&, uint32_t, const Elf64_Rela& r, const Elf64_Sym&) { absolute += ELF64_R_TYPE(r.r_info) == R_X86_64_64; });
    header_.fixup_count = uint32_t(absolute);
    header_.fixups = reserve(absolute * sizeof(FixupEntry));
  }

  void store32(uint32_t at, int64_t v) {
    if (v != int32_t(v)) refuse("displacement does not fit 32 bits");
    const int32_t n = int32_t(v);
    std::memcpy(&out_[at], &n, 4);
  }

  void relocate() {
    for (const Import& i : imports_) if (i.stub) store32(i.stub + 2, int64_t(i.slot) - (i.stub + 6));
    each_relocation([&](Object& o, uint32_t section, const Elf64_Rela& r, const Elf64_Sym& s) {
      const uint32_t at = o.address[section] + uint32_t(r.r_offset), type = ELF64_R_TYPE(r.r_info);
      if (type == R_X86_64_NONE) return;
      const Target t = resolve(o, s);
      const Import* import = t.import >= 0 ? &imports_[size_t(t.import)] : nullptr;
      switch (type) {
        case R_X86_64_PC32: case R_X86_64_PLT32: store32(at, (import ? int64_t(import->stub) : t.value) + r.r_addend - at); return;
        case R_X86_64_PC64: { const int64_t v = t.value + r.r_addend - at; std::memcpy(&out_[at], &v, 8); return; }
        case R_X86_64_GOTPCREL: case R_X86_64_GOTPCRELX: case R_X86_64_REX_GOTPCRELX:
          if (import) store32(at, int64_t(import->slot) + r.r_addend - at);
          else if (relaxable(&out_[at])) { out_[at - 2] = '\x8D'; store32(at, t.value + r.r_addend - at); }
          else store32(at, int64_t(got_.at(t.value)) + r.r_addend - at);
          return;
        case R_X86_64_64: fixups_.push_back({at, t.import, t.value + r.r_addend}); return;
      }
    });
  }

  void finish() {
    std::vector<ImportEntry> table;
    for (const Import& i : imports_) table.push_back({i.name_at, uint32_t(i.name.size()), i.slot});
    auto put = [&](uint32_t at, const auto& v) { if (!v.empty()) std::memcpy(&out_[at], v.data(), v.size() * sizeof v[0]); };
    put(header_.imports, table);
    put(header_.fixups, fixups_);
    put(header_.kernels, kernels_);
    put(header_.variants, variants_);
    GW_CHECK_INTERNAL(fixups_.size() == header_.fixup_count);
    header_.bytes = out_.size();
    std::memcpy(&out_[0], &header_, sizeof header_);
    header_.checksum = checksum(&out_[24], out_.size() - 24);
    std::memcpy(&out_[0], &header_, sizeof header_);
  }

  struct Definition { uint32_t at; bool weak; };
  const LinkInput& in_;
  std::vector<Object> objects_;
  std::string out_;
  ImageHeader header_{};
  std::vector<KernelEntry> kernels_;
  std::vector<VariantEntry> variants_;
  std::unordered_map<std::string_view, Definition> defined_;
  std::unordered_map<std::string, int32_t> import_index_;
  std::vector<Import> imports_;
  std::map<int64_t, uint32_t> got_;  // address inside the image -> slot that holds it
  std::vector<FixupEntry> fixups_;
};

}  // namespace

Expected<std::string> link_image(const LinkInput& in) {
  try {
    return Linker(in).run();
  } catch (const Failure& f) {
    return unsupported("aot link: " + f.why);
  }
}

}  // namespace gw::aot
