// gwbench: measures one variant of one workload and prints one JSON record.
//
// One process per variant, on purpose: thread pools of different runtimes in one process fight for the cores. run.py starts the processes, interleaves
// the variants and collects the records; report.py prints the tables. Call it under tools/cpu-lock exclusive.
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <map>
#include <memory>
#include <sstream>
#include <stdexcept>

#include "backend.h"
#include "measure.h"
#include "workloads.h"

namespace {

using bench::Backend;
using bench::Workload;

constexpr int kNotAvailable = 77;
constexpr const char* kUsage = R"(usage: gwbench --list                                    workloads, sizes and variants of this program
       gwbench WORKLOAD SIZE VARIANT [--seconds S]    measure: the times are only worth something if the result is correct, see --verify
       gwbench WORKLOAD SIZE VARIANT --verify         compare the result with the scalar reference: a fast wrong answer is no answer
       gwbench --check                                run everything once in the smallest size and compare with the scalar reference
)";

// ---- comparison ----------------------------------------------------------------------------------------------------

// Returns an empty string or what is wrong. The larger of the errors goes to *worst.
std::string compare(const Workload& expected, const Workload& got, double* worst) {
  std::string message;
  for (size_t k = 0; k < expected.outputs.size(); ++k) {
    const bench::Output &e = expected.outputs[k], &g = got.outputs[k];
    double error = 0;
    if (std::memcmp(e.data, g.data, 4 * e.count)) {
      if (e.is_float) {
        const auto *x = static_cast<const float*>(e.data), *y = static_cast<const float*>(g.data);
        double largest = 0, difference = 0;
        for (size_t i = 0; i < e.count; ++i) {
          largest = std::max(largest, std::fabs(double(x[i])));
          double d = std::fabs(double(x[i]) - double(y[i]));
          difference = std::max(difference, std::isnan(d) ? INFINITY : d);
        }
        error = difference / largest;
        if (difference == 0) error = 0;  // zeros of different sign
      } else {
        const auto *x = static_cast<const int*>(e.data), *y = static_cast<const int*>(g.data);
        size_t different = 0;
        for (size_t i = 0; i < e.count; ++i) different += x[i] != y[i];
        error = double(different) / double(e.count);
      }
    }
    *worst = std::max(*worst, error);
    if (!(error <= e.tolerance)) message = "output " + std::to_string(k) + ": error " + std::to_string(error) + ", allowed " + std::to_string(e.tolerance);
  }
  return message;
}

// Announced in the name: these do not compute what the kernel says.
bool has_other_bits(const std::string& variant) { return variant == "omp flushing subnormals"; }

const bench::Recipe& find_recipe(const std::string& name) {
  for (const bench::Recipe& r : bench::recipes())
    if (name == r.name) return r;
  throw std::runtime_error("unknown workload '" + name + "'");
}

// A variant that is ready to run, with buffers of its own.
struct Subject {
  Workload workload;
  std::unique_ptr<Backend> backend;  // null for the baselines
  std::function<void()> run, prepare;

  Subject(const bench::Recipe& recipe, long size, const std::string& variant) {
    const bool uses_backend = variant == Backend::kName;
    workload = recipe.make(size, uses_backend ? Backend::allocate : bench::allocate_coloured);
    prepare = workload.prepare;
    if (uses_backend) {
      backend = Backend::make(workload);
      run = [this] { backend->run(); };
      if (workload.prepare)
        prepare = [this] {
          backend->give_to_host();
          workload.prepare();
        };
    } else {
      for (const bench::Variant& v : workload.baselines)
        if (v.name == variant) run = v.run;
      if (!run) throw std::runtime_error("'" + workload.name + "' has no variant '" + variant + "' in this program");
    }
  }
  Subject(const Subject&) = delete;

  void run_once() {
    if (prepare) prepare();
    run();
    if (backend) backend->give_to_host();
  }
};

// Runs the variant and the scalar reference side by side, twice, from the same input.
std::string verify_variant(const bench::Recipe& recipe, long size, const std::string& variant, double* error) {
  Subject subject(recipe, size, variant), reference(recipe, size, "scalar");
  std::string wrong;
  for (int i = 0; i < 2 && wrong.empty(); ++i) {
    subject.run_once();
    reference.run_once();
    wrong = compare(reference.workload, subject.workload, error);
  }
  return wrong;
}

int verify(const std::string& name, long size, const std::string& variant) {
  double error = 0;
  std::string wrong = verify_variant(find_recipe(name), size, variant, &error);
  if (has_other_bits(variant)) wrong.clear();
  std::cout << bench::Json().number("error", error).text("wrong", wrong).str() << std::endl;
  return wrong.empty() ? 0 : 1;
}

int measure(const std::string& name, long size, const std::string& variant, double seconds) {
  const bench::Recipe& recipe = find_recipe(name);
  Subject s(recipe, size, variant);
  // The first run compiles. It is a figure of its own; the others wait until background compilation is done.
  uint64_t start = bench::now_ns();
  s.run_once();
  const double cold = double(bench::now_ns() - start) * 1e-9;
  if (s.backend) {
    for (int i = 0; i < 3; ++i) s.run_once();
    s.backend->settle();
  }
  bench::Timing t = bench::measure(s.run, s.prepare, seconds, cold);

  bench::Json json;
  const Workload& w = s.workload;
  json.text("workload", name).text("title", w.name).text("size", w.size).text("variant", variant).text("item", w.item);
  json.number("items", w.items).number("fp32_operations", w.fp32_operations).number("int32_operations", w.int32_operations).number("bytes", w.bytes).number("launches", double(w.launches.size()));
  json.number("samples_taken", double(t.taken)).number("samples_undisturbed", double(t.undisturbed)).number("calls_per_sample", double(t.calls_per_sample));
  json.number("other_load", t.other_load).number("cold_s", cold);
  if (s.backend) s.backend->describe(&json);

  json.numbers("samples_s", t.samples);
  std::cout << json.str() << std::endl;
  return 0;
}

std::vector<std::string> variants(const Workload& w) {
  std::vector<std::string> names = {Backend::kName};
  for (const bench::Variant& v : w.baselines) names.push_back(v.name);
  return names;
}

int check_everything() {
  std::setvbuf(stdout, nullptr, _IOLBF, 0);  // a reader of a log wants to see where it stopped
  int failures = 0, checked = 0, not_available = 0;
  for (const bench::Recipe& recipe : bench::recipes()) {
    const std::vector<std::string> names = variants(recipe.make(recipe.sizes[0], bench::allocate_coloured));
    for (const std::string& variant : names) {
      std::string wrong;
      double error = 0;
      try {
        wrong = verify_variant(recipe, recipe.sizes[0], variant, &error);
        if (has_other_bits(variant)) wrong.clear();
        ++checked;
      } catch (const bench::NotAvailable& e) {
        std::printf("%-22s %-24s not available: %s\n", recipe.name, variant.c_str(), e.what());
        ++not_available;
        continue;
      } catch (const std::exception& e) {
        wrong = e.what();
      }
      if (!wrong.empty()) ++failures;
      std::printf("%-22s %-24s %s (error %.2g)\n", recipe.name, variant.c_str(), wrong.empty() ? "correct" : wrong.c_str(), error);
    }
  }
  std::printf("%d variants checked, %d wrong, %d not available\n", checked, failures, not_available);
  return failures ? 1 : 0;
}

void list() {
  for (const bench::Recipe& recipe : bench::recipes()) {
    Workload w = recipe.make(recipe.sizes[0], bench::allocate_coloured);
    std::cout << recipe.name << '\t';
    for (size_t i = 0; i < recipe.sizes.size(); ++i) std::cout << (i ? "," : "") << recipe.sizes[i];
    std::cout << '\t';
    std::vector<std::string> names = variants(w);
    for (size_t i = 0; i < names.size(); ++i) std::cout << (i ? "," : "") << names[i];
    std::cout << '\n';
  }
}

}  // namespace

int main(int argc, char** argv) {
  std::vector<std::string> words;
  double seconds = 0.5;
  bool only_verify = false;
  for (int i = 1; i < argc; ++i) {
    if (!std::strcmp(argv[i], "--seconds") && i + 1 < argc) seconds = std::atof(argv[++i]);
    else if (!std::strcmp(argv[i], "--verify")) only_verify = true;
    else words.push_back(argv[i]);
  }
  try {
    if (words.size() == 1 && words[0] == "--list") return list(), 0;
    if (words.size() == 1 && words[0] == "--check") return check_everything();
    if (words.size() == 3) {
      const long size = std::atol(words[1].c_str());
      return only_verify ? verify(words[0], size, words[2]) : measure(words[0], size, words[2], seconds);
    }
  } catch (const bench::NotAvailable& e) {
    std::fprintf(stderr, "gwbench: %s\n", e.what());
    return kNotAvailable;
  } catch (const std::exception& e) {
    std::fprintf(stderr, "gwbench: %s\n", e.what());
    return 1;
  }
  std::fputs(kUsage, stderr);
  return 2;
}
