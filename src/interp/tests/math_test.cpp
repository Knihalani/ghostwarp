// Calls of the math library: every function in it, called like PTX calls it, in the interpreter and in the lowered form.
#include <gtest/gtest.h>

#include <bit>
#include <limits>

#include "experiment.h"
#include "mathlib/mathlib.h"
#include "ptx/math_names.h"

namespace {

using gw::ptx::MathSignature;
using gw::ptx::Type;
using gwt::Argument;
using gwt::Experiment;

constexpr uint32_t kThreads = 16;
constexpr uint32_t kArguments = 4;                       // slots of 8 bytes per thread in the input
using Inputs = std::vector<uint64_t>;

std::string param_type(Type t) { return bytes(t) == 8 ? ".b64" : ".b32"; }

// A kernel k(out, in): thread i calls the function with the slots of in[4 * i ...] and stores the results in out[2 * i], out[2 * i + 1].
std::string program(const std::string& name, const MathSignature& s) {
  std::string declared, set, passed, loads;
  for (size_t i = 0; i < s.args.size(); i++) {
    const std::string n = std::to_string(i), type = param_type(s.args[i]), reg = bytes(s.args[i]) == 8 ? "%w" : "%v", comma = i ? ", " : "";
    declared += comma + ".param " + type + " a" + n;
    set += "    .param " + type + " p" + n + ";\n    ld.global" + type + " " + reg + ", [%in+" + std::to_string(8 * i) + "];\n    st.param" + type + " [p" + n + "], " + reg + ";\n";
    passed += comma + "p" + n;
  }
  std::string text = ".version 8.5\n.target sm_90\n.address_size 64\n";
  const std::string result = param_type(s.result);
  if (s.has_pair) text += ".extern .func " + name + "(" + declared + ", .param .b64 first, .param .b64 second);\n";
  else text += ".extern .func (.param " + result + " result) " + name + "(" + declared + ");\n";
  text += ".visible .entry k(.param .u64 out, .param .u64 in) {\n  .reg .b64 %in, %out, %at, %w;\n  .reg .b32 %v, %t;\n"
          "  mov.u32 %t, %tid.x;\n  ld.param.u64 %in, [in];\n  mad.wide.u32 %in, %t, 32, %in;\n  ld.param.u64 %out, [out];\n  mad.wide.u32 %out, %t, 16, %out;\n  {\n" + set;
  if (s.has_pair) {
    text += "    .param .b64 q0;\n    st.param.b64 [q0], %out;\n    .param .b64 q1;\n    add.u64 %at, %out, 8;\n    st.param.b64 [q1], %at;\n    call.uni " + name + ", (" + passed + ", q0, q1);\n";
  } else {
    const std::string reg = bytes(s.result) == 8 ? "%w" : "%v";
    text += "    .param " + result + " r;\n    call.uni (r), " + name + ", (" + passed + ");\n    ld.param" + result + " " + reg + ", [r];\n    st.global" + result + " [%out], " + reg + ";\n";
  }
  return text + "  }\n  ret;\n}\n";
}

template <class T> uint64_t slot(T v) {
  uint64_t r = 0;
  std::memcpy(&r, &v, sizeof v);
  return r;
}

Inputs inputs(const MathSignature& s) {
  constexpr double kInf = std::numeric_limits<double>::infinity();
  constexpr double kNumbers[kThreads] = {0, -0.0, 0.5, -1.25, 3.75, 100, 1e-40, 1e30, kInf, -kInf, std::numeric_limits<double>::quiet_NaN(), 1, -1, 2.5, 7e-5, 12345.678};
  constexpr int kIntegers[kThreads] = {0, 1, 2, 3, -1, -2, 5, 13, 40, -40, 0, 2, 4, -3, 7, 200};
  Inputs in(kThreads * kArguments);
  for (uint32_t t = 0; t < kThreads; t++) {
    for (size_t i = 0; i < s.args.size(); i++) {
      const double x = kNumbers[(t + 5 * i) % kThreads];
      in[t * kArguments + i] = s.args[i] == Type::S32 ? slot(kIntegers[t]) : s.args[i] == Type::F32 ? slot(float(x)) : slot(x);
    }
  }
  return in;
}

// Results of `name` for the given slots, two of 8 bytes per thread.
Inputs call(const std::string& name, const MathSignature& s, const Inputs& in) {
  Experiment e(program(name, s));
  if (!e) return Inputs(kThreads * 2);
  return e.compare("k", {{1, 1, 1}, {kThreads, 1, 1}}, {Argument::buffer(Inputs(kThreads * 2)), Argument::buffer(in)}).read<uint64_t>(0);
}

TEST(Math, EveryFunctionCanBeCalled) {
  const auto functions = gw::mathlib::functions();
  ASSERT_GT(functions.size(), 100u);
  for (const gw::mathlib::FunctionInfo& info : functions) {
    const std::string name = "__gw_" + std::string(info.name);
    SCOPED_TRACE(name);
    const bool has_pair = info.results == 2;
    const auto s = gw::ptx::math_signature(name, info.args + (has_pair ? 2 : 0), !has_pair);
    ASSERT_TRUE(s);
    ASSERT_EQ(s->args[0] == Type::F64 || s->args.back() == Type::F64, info.ty == gw::Ty::F64);
    const Inputs in = inputs(*s), out = call(name, *s, in);

    const size_t element = info.ty == gw::Ty::F64 ? 8 : 4;
    for (uint32_t t = 0; t < kThreads; t++) {
      char arguments[8 * kArguments] = {}, expected[16] = {};
      for (size_t i = 0; i < s->args.size(); i++) std::memcpy(arguments + i * element, &in[t * kArguments + i], element);
      ASSERT_TRUE(gw::mathlib::eval(info, arguments, expected));
      for (size_t r = 0; r < info.results; r++) {
        uint64_t want = 0;
        std::memcpy(&want, expected + r * element, bytes(s->result));
        EXPECT_EQ(out[2 * t + r], want) << "result " << r << " of thread " << t;
      }
    }
  }
}

// The functions whose arguments or results are not all of one type: the numbers have to arrive as what they are.
TEST(Math, IntegersAndPairs) {
  const auto first = [](const std::string& name, unsigned args, const Inputs& arguments) {
    Inputs in(kThreads * kArguments);
    std::copy(arguments.begin(), arguments.end(), in.begin());
    return call(name, *gw::ptx::math_signature(name, args, !name.starts_with("__gw_sincos")), in);
  };
  EXPECT_EQ(first("__gw_llroundf", 1, {slot(-0x1p40f)})[0], slot(int64_t(-1) << 40));
  EXPECT_EQ(first("__gw_llround", 1, {slot(2.5)})[0], 3u);
  EXPECT_EQ(first("__gw_ldexpf", 2, {slot(3.f), slot(-4)})[0], slot(0.1875f));
  EXPECT_EQ(first("__gw_scalbn", 2, {slot(3.), slot(4)})[0], slot(48.));
  EXPECT_DOUBLE_EQ(std::bit_cast<double>(first("__gw_powi", 2, {slot(-2.), slot(5)})[0]), -32);
  EXPECT_FLOAT_EQ(std::bit_cast<float>(uint32_t(first("__gw_jnf", 2, {slot(0), slot(0.f)})[0])), 1);
  EXPECT_EQ(first("__gw_frexp_exp", 1, {slot(40.)})[0], 6u);
  EXPECT_EQ(first("__gw_ilogbf", 1, {slot(0.2f)})[0], slot(-3));
  EXPECT_EQ(first("__gw_remquo_quof", 2, {slot(7.f), slot(2.f)})[0] & 7, 4u);
  const Inputs pair = first("__gw_sincosf", 3, {slot(0.f)});
  EXPECT_EQ(pair[0], slot(0.f));
  EXPECT_EQ(pair[1], slot(1.f));
}

}  // namespace
