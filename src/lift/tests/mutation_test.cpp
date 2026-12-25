// Near misses: kernels of the corpus with random changes. Most must be refused. What is lifted all the same must do what the changed kernel does.
//   LIFT_FUZZ_SEED, LIFT_FUZZ_COUNT: for longer runs by hand. LIFT_FUZZ_VERBOSE=1: print what is lifted.
#include <cstdlib>
#include <map>

#include "corpus.h"
#include "lift/lift.h"
#include "support/gw_test.h"

using namespace gw;
using gwt::Case;
using gwt::Corpus;
using gwt::World;

TEST(Mutation, ChangedKernelsAreRefusedOrStillRight) {
  const char *first = std::getenv("LIFT_FUZZ_SEED"), *count = std::getenv("LIFT_FUZZ_COUNT");
  const uint64_t begin = first ? std::strtoull(first, nullptr, 0) : 1, n = count ? std::strtoull(count, nullptr, 0) : 400;
  const bool verbose = std::getenv("LIFT_FUZZ_VERBOSE") != nullptr;
  const char* const files[] = {"pos", "new", "adv", "win"};
  std::map<std::string, std::unique_ptr<Corpus>> corpora;
  std::vector<std::pair<std::string, Case>> cases;
  for (const char* file : files) {
    corpora[file] = std::make_unique<Corpus>(file);
    for (const Case& c : gwt::read_cases(file)) {
      uint64_t threads = 1;
      for (int a = 0; a < 3; a++) threads *= uint64_t(c.grid[a]) * c.block[a];
      if (threads <= 20000 && c.kernel != "w_lit3") cases.emplace_back(file, c);
    }
  }
  ASSERT_FALSE(cases.empty());
  int mutants = 0, lifted = 0, compared = 0;
  for (uint64_t seed = begin; seed < begin + n; seed++) {
    const auto& [file, c] = cases[size_t((seed * 0x9e3779b97f4a7c15) >> 32) % cases.size()];
    std::string text;
    const std::unique_ptr<Corpus> mutant = corpora[file]->mutant(c.kernel, seed, &text);
    if (!mutant) continue;
    mutants++;
    const uint32_t contract = seed % 2 ? GW_CONTRACT_EXACT : GW_CONTRACT_REASSOC | GW_CONTRACT_SPECTRAL | GW_CONTRACT_ALGEBRAIC | GW_CONTRACT_TOLERANCE;
    World plain(c, unsigned(seed), World::Padded, false), other(c, unsigned(seed), World::Padded, false);
    const KernelInfo info = mutant->info(c);
    const auto plan = lift::lift(*mutant->function(c.kernel), info, other.launch, {}, contract);
    if (!plan) continue;
    lifted++;
    uint64_t slots[32];
    load_slots(info, other.launch.params, {}, slots);
    if (!lift::bindable(*plan, slots) || !mutant->try_plain(c.kernel, plain.launch)) continue;
    compared++;
    if (verbose) std::printf("seed %llu: %s is %s (%s)\n", (unsigned long long)seed, c.text.c_str(), plan->kind.c_str(), plan->detail.c_str());
    ASSERT_EQ(plan->run(slots), rt::kNoFault);
    ASSERT_EQ(other.difference(plain, plan->used_contract ? 1e-3 : 0), "") << "seed " << seed << ": " << c.text << " is " << plan->kind << " (" << plan->detail << ")\n" << text;
  }
  std::printf("%d changed kernels, %d lifted, %d compared\n", mutants, lifted, compared);
  if (n >= 400) EXPECT_GT(compared, mutants / 20);  // else this test shows nothing
}
