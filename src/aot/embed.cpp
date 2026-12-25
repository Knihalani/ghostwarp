#include "aot/embed.h"

#include <elf.h>

#include <cstring>

namespace gw::aot {

std::string object_with_image(std::string_view symbol, std::string_view image) {
  constexpr size_t kPageBytes = 4096;
  enum { kNull, kImage, kList, kListRela, kSymbols, kStrings, kNames, kStack, kSections };
  static constexpr char names[] = "\0.rodata.gw_image\0gw_images\0.relagw_images\0.symtab\0.strtab\0.shstrtab\0.note.GNU-stack";
  auto name_of = [&](std::string_view n) { return uint32_t(std::string_view(names, sizeof names).find(std::string("\0", 1) + std::string(n)) + 1); };

  std::string out(kPageBytes, '\0');  // the header, padded so that the image is page aligned in the file as well
  auto append = [&](const void* p, size_t n, size_t align) { out.resize((out.size() + align - 1) / align * align); const size_t at = out.size(); out.append(static_cast<const char*>(p), n); return at; };
  const size_t image_at = append(image.data(), image.size(), kPageBytes);
  const uint64_t zero = 0;
  const size_t list_at = append(&zero, 8, 8);
  Elf64_Rela r{};
  r.r_info = ELF64_R_INFO(1, R_X86_64_64);
  const size_t rela_at = append(&r, sizeof r, 8);
  std::string strings(1, '\0');
  strings.append(symbol);
  strings += '\0';
  Elf64_Sym symbols[3] = {};
  symbols[1].st_info = ELF64_ST_INFO(STB_LOCAL, STT_SECTION);
  symbols[1].st_shndx = kImage;
  symbols[2].st_name = 1;
  symbols[2].st_info = ELF64_ST_INFO(STB_GLOBAL, STT_OBJECT);
  symbols[2].st_other = STV_HIDDEN;
  symbols[2].st_shndx = kImage;
  symbols[2].st_size = image.size();
  const size_t symbols_at = append(symbols, sizeof symbols, 8), strings_at = append(strings.data(), strings.size(), 1), names_at = append(names, sizeof names, 1);

  Elf64_Shdr s[kSections] = {};
  s[kImage] = {name_of(".rodata.gw_image"), SHT_PROGBITS, SHF_ALLOC, 0, image_at, image.size(), 0, 0, kPageBytes, 0};
  s[kList] = {name_of("gw_images"), SHT_PROGBITS, SHF_ALLOC | SHF_WRITE | SHF_GNU_RETAIN, 0, list_at, 8, 0, 0, 8, 0};
  s[kListRela] = {name_of(".relagw_images"), SHT_RELA, SHF_INFO_LINK, 0, rela_at, sizeof r, kSymbols, kList, 8, sizeof r};
  s[kSymbols] = {name_of(".symtab"), SHT_SYMTAB, 0, 0, symbols_at, sizeof symbols, kStrings, 2, 8, sizeof(Elf64_Sym)};
  s[kStrings] = {name_of(".strtab"), SHT_STRTAB, 0, 0, strings_at, strings.size(), 0, 0, 1, 0};
  s[kNames] = {name_of(".shstrtab"), SHT_STRTAB, 0, 0, names_at, sizeof names, 0, 0, 1, 0};
  s[kStack] = {name_of(".note.GNU-stack"), SHT_PROGBITS, 0, 0, names_at, 0, 0, 0, 1, 0};
  Elf64_Ehdr h{};
  std::memcpy(h.e_ident, ELFMAG, SELFMAG);
  h.e_ident[EI_CLASS] = ELFCLASS64;
  h.e_ident[EI_DATA] = ELFDATA2LSB;
  h.e_ident[EI_VERSION] = EV_CURRENT;
  h.e_type = ET_REL;
  h.e_machine = EM_X86_64;
  h.e_version = EV_CURRENT;
  h.e_shoff = append(s, sizeof s, 8);
  h.e_ehsize = sizeof h;
  h.e_shentsize = sizeof(Elf64_Shdr);
  h.e_shnum = kSections;
  h.e_shstrndx = kNames;
  std::memcpy(out.data(), &h, sizeof h);
  return out;
}

}  // namespace gw::aot
