// Runs as a static executable that gwinstant has patched: does the replacement of CPUID behave like the instruction, and does the program still work?
// The functions called cpu_indicator_init_* get the replacement, because gwinstant takes them for start-up code; real() keeps the instruction.
//
// Exit status 0 = everything is right. Prints how many answers were compared.
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {

struct Regs { uint64_t v[16]; };     // rax rbx rcx rdx rsi rdi r8 .. r15 flags red-zone word
// Loads all registers, executes the two bytes of CPUID, stores all registers. The word at -8(%rsp) is what a leaf function might keep in its red zone.
#define GW_CPUID_WITH_REGISTERS(p)                                                                                                     \
  __asm__ volatile(                                                                                                                    \
      "push %%rbp; push %%rbx; mov %0, %%rbp; sub $256, %%rsp\n"                                                                       \
      "mov 0(%%rbp), %%rax; mov 8(%%rbp), %%rbx; mov 16(%%rbp), %%rcx; mov 24(%%rbp), %%rdx; mov 32(%%rbp), %%rsi; mov 40(%%rbp), %%rdi\n" \
      "mov 48(%%rbp), %%r8; mov 56(%%rbp), %%r9; mov 64(%%rbp), %%r10; mov 72(%%rbp), %%r11; mov 80(%%rbp), %%r12; mov 88(%%rbp), %%r13\n" \
      "push 112(%%rbp); popfq; mov 96(%%rbp), %%r14; mov 104(%%rbp), %%r15; mov %%r15, -8(%%rsp); mov 120(%%rbp), %%r15\n"              \
      "cpuid\n"                                                                                                                        \
      "mov %%r15, 120(%%rbp); mov -8(%%rsp), %%r15; mov %%r15, 104(%%rbp); pushfq; pop 112(%%rbp)\n"                                    \
      "mov %%rax, 0(%%rbp); mov %%rbx, 8(%%rbp); mov %%rcx, 16(%%rbp); mov %%rdx, 24(%%rbp); mov %%rsi, 32(%%rbp); mov %%rdi, 40(%%rbp)\n" \
      "mov %%r8, 48(%%rbp); mov %%r9, 56(%%rbp); mov %%r10, 64(%%rbp); mov %%r11, 72(%%rbp); mov %%r12, 80(%%rbp); mov %%r13, 88(%%rbp)\n" \
      "mov %%r14, 96(%%rbp); add $256, %%rsp; pop %%rbx; pop %%rbp\n"                                                                  \
      : : "r"(p) : "rax", "rcx", "rdx", "rsi", "rdi", "r8", "r9", "r10", "r11", "r12", "r13", "r14", "r15", "memory", "cc")

int failures = 0;
void check(bool ok, const char* what, uint32_t leaf, uint32_t subleaf) {
  if (ok) return;
  if (failures++ < 20) std::fprintf(stderr, "leaf %#x subleaf %u: %s differs\n", leaf, subleaf, what);
}

}  // namespace

extern "C" __attribute__((noinline)) void cpu_indicator_init_checked(Regs* r) { GW_CPUID_WITH_REGISTERS(r); }
extern "C" __attribute__((noinline)) void real(Regs* r) { GW_CPUID_WITH_REGISTERS(r); }

int main(int argc, char**) {
  std::mt19937_64 rng(3);
  std::vector<std::pair<uint32_t, uint32_t>> questions;
  for (uint32_t base : {0u, 0x80000000u}) for (uint32_t leaf = 0; leaf <= 0x20; leaf++) for (uint32_t sub = 0; sub < 24; sub++) questions.push_back({base + leaf, sub});
  for (int i = 0; i < 300; i++) questions.push_back({uint32_t(rng() % 0x20), uint32_t(rng())});
  const uint64_t flags[] = {0x202, 0x202 | 1, 0x202 | 0x40, 0x202 | 0x8d5, 0x202 | 0x800};
  for (auto [leaf, sub] : questions) {
    Regs start, a, b;
    for (uint64_t& v : start.v) v = rng();
    start.v[0] = (rng() << 32) | leaf;                   // CPUID ignores the upper halves
    start.v[2] = (rng() << 32) | sub;
    start.v[14] = flags[rng() % 5];
    a = b = start;
    cpu_indicator_init_checked(&a);
    real(&b);
    // Fields that depend on the logical CPU or change from one call to the next: APIC ids, and the enabled-state size, which follows XCR0.
    for (Regs* r : {&a, &b}) {
      if (leaf == 1) r->v[1] &= 0x0000ffff;
      if (leaf == 0xB || leaf == 0x1F) { r->v[3] = 0; }
      if (leaf == 0x8000001E) std::memset(r->v, 0, 32);
    }
    static const char* names[] = {"rax", "rbx", "rcx", "rdx", "rsi", "rdi", "r8", "r9", "r10", "r11", "r12", "r13", "r14", "red zone", "flags", "r15"};
    for (int i = 0; i < 16; i++) check(a.v[i] == b.v[i], names[i], leaf, sub);
    for (int i = 4; i < 16; i++) check(a.v[i] == start.v[i], names[i], leaf, sub);
  }
  // What start.c removed from start-up must still work: unwinding, threads, environment variables, locale, dynamic memory.
  int caught = 0;
  for (int i = 0; i < 3; i++) {
    try { std::vector<int> v(3); v.at(size_t(i) + 3) = 1; } catch (const std::out_of_range&) { caught++; }
  }
  std::thread t([&] { try { throw std::runtime_error("in a thread"); } catch (const std::exception& e) { caught += std::string(e.what()) == "in a thread"; } });
  t.join();
  if (caught != 4) { std::fprintf(stderr, "exceptions: %d of 4 caught\n", caught); failures++; }
  setenv("GW_X", "1", 1);
  if (!std::getenv("GW_X") || std::stod("2.5") != 2.5) { std::fprintf(stderr, "library\n"); failures++; }
  std::printf("%zu answers compared, %d differences\n", questions.size(), failures);
  return failures != 0 || argc > 5;
}
