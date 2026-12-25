#include "random_kernel.h"

#include <array>
#include <random>
#include <vector>

namespace gw::vec {
namespace {

using std::string;

class Generator {
 public:
  Generator(uint64_t seed, const Features& f) : rng_(seed), f_(f) {}

  RandomKernel run() {
    prologue();
    if (f_.early_return && chance(20)) leave();  // what follows is executed by all that are left, but not by the whole tile
    block(f_.statements, 0);
    if (!terminated_) br("finish");
    label("finish");
    const string at = slot_index();
    for (int k = 0; k < 3; k++) store("i32", get("i32", kInts[k]), address("%out", index(at, k)));
    for (int k = 0; k < 3; k++) store("float", get("float", kFloats[k]), address("%fout", index(at, k)));
    br("exit");
    label("exit");
    line("ret void");

    RandomKernel k;
    k.ir = "define void @k(ptr noalias readonly %params, ptr noalias %shared) {\n" + body_ + "}\n";
    for (const char* t : {"tid", "ntid", "ctaid", "nctaid"}) {
      for (char axis : {'x', 'y', 'z'}) k.ir += string("declare i32 @gw.") + t + "." + axis + "() #0\n";
    }
    k.ir +=
        "declare void @gw.barrier(ptr) #1\ndeclare i32 @gw.barrier.popc(i1, ptr) #1\ndeclare i1 @gw.barrier.and(i1, ptr) #1\ndeclare i1 @gw.barrier.or(i1, ptr) #1\n"
        "declare i32 @gw.laneid() #0\ndeclare { i32, i1 } @gw.shfl.up(i32, i32, i32, i32) #1\ndeclare { i32, i1 } @gw.shfl.down(i32, i32, i32, i32) #1\n"
        "declare { i32, i1 } @gw.shfl.bfly(i32, i32, i32, i32) #1\ndeclare { i32, i1 } @gw.shfl.idx(i32, i32, i32, i32) #1\n"
        "declare i1 @gw.vote.all(i1, i32) #1\ndeclare i1 @gw.vote.any(i1, i32) #1\ndeclare i1 @gw.vote.uni(i1, i32) #1\ndeclare i32 @gw.vote.ballot(i1, i32) #1\n"
        "declare { i32, i1 } @gw.match.any(i64, i32) #1\ndeclare { i32, i1 } @gw.match.all(i64, i32) #1\ndeclare i32 @gw.redux.add.s32(i32, i32) #1\n"
        "declare i32 @gw.redux.max.s32(i32, i32) #1\n"
        "declare i32 @llvm.fptosi.sat.i32.f32(float)\ndeclare float @llvm.floor.f32(float)\ndeclare float @llvm.sqrt.f32(float)\ndeclare float @llvm.fabs.f32(float)\n"
        "declare float @llvm.fma.f32(float, float, float)\ndeclare i32 @llvm.ctpop.i32(i32)\ndeclare i32 @llvm.smin.i32(i32, i32)\ndeclare i32 @llvm.umax.i32(i32, i32)\n"
        "attributes #0 = { nounwind willreturn memory(none) }\nattributes #1 = { convergent nounwind }\n!0 = !{}\n";
    Features found = f_;
    found.barriers = barriers_ > 0;
    k.info = signature_info(found);
    if (f_.barriers) k.info.uses_shared = true, k.info.static_shared = 2 * kSharedInts * 4;
    return k;
  }

 private:
  static constexpr std::array<const char*, 4> kInts = {"a", "b", "c", "d"};
  static constexpr std::array<const char*, 3> kFloats = {"x", "y", "z"};
  static constexpr int kSharedInts = 1024;

  // ---- text
  int pick(int n) { return int(rng_() % uint64_t(n)); }
  bool chance(int percent) { return pick(100) < percent; }
  void line(const string& s) { if (!terminated_) body_ += "  " + s + "\n"; }
  string value(const string& s) { const string v = "%v" + std::to_string(next_++); line(v + " = " + s); return v; }
  string fresh(const char* what) { return what + std::to_string(next_++); }
  void label(const string& s) { body_ += s + ":\n"; terminated_ = false; }
  void br(const string& to) { line("br label %" + to); terminated_ = true; }
  void br(const string& c, const string& yes, const string& no) { line("br i1 " + c + ", label %" + yes + ", label %" + no); terminated_ = true; }
  string get(const string& type, const string& var) { return value("load " + type + ", ptr %" + var + ", align 4"); }
  void set(const string& type, const string& var, const string& v) { line("store " + type + " " + v + ", ptr %" + var + ", align 4"); }
  void store(const string& type, const string& v, const string& p) { line("store " + type + " " + v + ", ptr " + p + ", align 4"); }
  string op(const string& o, const string& x, const string& y, const string& type = "i32") { return value(o + " " + type + " " + x + ", " + y); }
  string call(const string& s) { return value("call " + s); }
  string index(const string& i, int plus) { return plus ? op("add", i, std::to_string(plus)) : i; }
  // Element i (i32) of an array of 4-byte elements, in the ways compilers write it.
  string address(const string& base, const string& i) {
    const string wide = value(string(chance(80) ? "sext" : "zext") + " i32 " + i + " to i64");
    return value("getelementptr i8, ptr " + base + ", i64 " + op("shl", wide, "2", "i64"));
  }
  string shared(const string& i, int array) {
    const string bytes = op("add", op("shl", i, "2"), std::to_string(array * kSharedInts * 4));
    return value("getelementptr i8, ptr %shared, i64 " + value("zext i32 " + bytes + " to i64"));
  }
  string slot_index() { return op("shl", "%g", "2"); }

  void prologue() {
    label("entry");
    for (const char* v : kInts) line(string("%") + v + " = alloca i32, align 4");
    for (const char* v : kFloats) line(string("%") + v + " = alloca float, align 4");
    if (f_.private_arrays) line("%loc = alloca [8 x i32], align 4"), line("%floc = alloca [4 x float], align 4");
    int offset = 0;
    for (const char* p : {"in", "fin", "out", "fout", "cnt"}) {
      const string at = value("getelementptr i8, ptr %params, i64 " + std::to_string(offset));
      line(string("%") + p + " = inttoptr i64 " + value("load i64, ptr " + at + ", align 8, !invariant.load !0") + " to ptr");
      offset += 8;
    }
    for (auto [name, type] : {std::pair("n", "i32"), {"u", "i32"}, {"uf", "float"}}) {
      const string at = value("getelementptr i8, ptr %params, i64 " + std::to_string(offset));
      line(string("%") + name + " = load " + type + ", ptr " + at + ", align 4, !invariant.load !0");
      offset += 4;
    }
    for (const char* t : {"tid", "ntid", "ctaid", "nctaid"}) for (char a : {'x', 'y', 'z'}) line(string("%") + t + a + " = call i32 @gw." + t + "." + a + "()");
    for (char a : {'x', 'y', 'z'}) {
      const string s(1, a);
      line("%g" + s + " = add i32 " + op("mul", "%ctaid" + s, "%ntid" + s) + ", %tid" + s);
      line("%w" + s + " = mul i32 %nctaid" + s + ", %ntid" + s);
    }
    line("%nt = mul i32 " + op("mul", "%ntidx", "%ntidy") + ", %ntidz");
    if (f_.gid_only) {
      line("%g = add i32 " + (f_.linear_index ? string("0") : op("mul", op("add", op("mul", "%gz", "%wy"), "%gy"), "%wx")) + ", %gx");
      line("%lt = add i32 %gx, 0");
      if (f_.linear_index) {
        const string width = op("add", op("and", "%n", "63"), "1");
        set("i32", "c", op("srem", "%gx", width));
        set("i32", "d", op("sdiv", "%gx", width));
      }
    } else {
      line("%lt = add i32 " + op("mul", op("add", op("mul", "%tidz", "%ntidy"), "%tidy"), "%ntidx") + ", %tidx");
      const string b = op("add", op("mul", op("add", op("mul", "%ctaidz", "%nctaidy"), "%ctaidy"), "%nctaidx"), "%ctaidx");
      line("%g = add i32 " + op("mul", b, "%nt") + ", %lt");
    }
    const string at = slot_index();
    for (const char* v : {"%out", "%fout"}) for (int k = 0; k < kOutputsPerThread; k++) store("i32", "0", address(v, index(at, k)));
    set("i32", "a", "%g");
    set("i32", "b", value("load i32, ptr " + address("%in", op("and", "%g", "4095")) + ", align 4"));
    if (!f_.linear_index) {
      set("i32", "c", op("add", op("mul", "%lt", "3"), "%gy"));
      set("i32", "d", "%u");
    }
    set("float", "x", value("load float, ptr " + address("%fin", op("and", "%g", "4095")) + ", align 4"));
    set("float", "y", value("sitofp i32 %gx to float"));
    set("float", "z", "0.5");
    if (f_.private_arrays) {
      for (int k = 0; k < 8; k++) set_element("loc", std::to_string(k), "i32", op("mul", "%g", std::to_string(k)));
      for (int k = 0; k < 4; k++) set_element("floc", std::to_string(k), "float", "%uf");
    }
    if (f_.barriers) for (int k = 0; k < 2; k++) store("i32", "0", shared("%lt", k));
  }
  string element(const string& array, const string& i) { return value("getelementptr i8, ptr %" + array + ", i64 " + value("zext i32 " + op("shl", i, "2") + " to i64")); }
  void set_element(const string& array, const string& i, const string& type, const string& v) { store(type, v, element(array, i)); }

  // ---- expressions
  string integer(int depth) {
    if (depth <= 0 || chance(20)) {
      switch (pick(9)) {
        case 0: return std::to_string(pick(41) - 8);
        case 1: return "%n";
        case 2: return "%u";
        case 3: return "%g";
        case 4: return "%lt";
        default: return loops_.empty() || chance(70) ? get("i32", kInts[pick(4)]) : get("i32", loops_[pick(int(loops_.size()))]);
      }
    }
    auto e = [&] { return integer(depth - 1); };
    static constexpr const char* kPlain[] = {"add", "sub", "mul", "and", "or", "xor"};
    static constexpr const char* kDivide[] = {"sdiv", "srem", "udiv", "urem"};
    static constexpr const char* kShift[] = {"shl", "lshr", "ashr"};
    switch (pick(12)) {
      case 0: case 1: case 2: case 3: { const string x = e(), y = e(); return op(kPlain[pick(6)], x, y); }
      case 4: { const string x = e(), y = e(); return op(kDivide[pick(4)], x, op("add", op("and", y, "15"), "1")); }
      case 5: { const string x = e(); return op(kShift[pick(3)], x, std::to_string(pick(12))); }
      case 6: { const string c = condition(depth - 1), x = e(), y = e(); return value("select i1 " + c + ", i32 " + x + ", i32 " + y); }
      case 7: if (chance(40)) return fields(); return value("load i32, ptr " + address("%in", op("and", chance(50) ? op("add", "%g", std::to_string(pick(9))) : e(), "4095")) + ", align 4");
      case 8: { const string f = real(depth - 1); return call("i32 @llvm.fptosi.sat.i32.f32(float " + f + ")"); }
      case 9: { const string x = e(); return chance(50) ? value("sext i16 " + value("trunc i32 " + x + " to i16") + " to i32") : value("zext i8 " + value("trunc i32 " + x + " to i8") + " to i32"); }
      case 10: {
        if (f_.private_arrays) return value("load i32, ptr " + element("loc", op("and", e(), "7")) + ", align 4");
        const string x = e();
        return call("i32 @llvm.ctpop.i32(i32 " + x + ")");
      }
      default: { const string x = e(), y = e(); return call(string("i32 @llvm.") + (chance(50) ? "smin" : "umax") + ".i32(i32 " + x + ", i32 " + y + ")"); }
    }
  }
  // The sum of some fields of structure g in an array of structures of one to four elements of 1, 2 or 4 bytes.
  string fields() {
    const int k = 1 + pick(4), bytes = 1 << pick(3), used = 1 + pick(15);
    const string structure = op("mul", value("zext i32 %g to i64"), std::to_string(k * bytes), "i64");
    string sum;
    for (int f = 0; f < k; f++) {
      if (!(used >> f & 1) && f != k - 1) continue;
      const string type = "i" + std::to_string(8 * bytes);
      string v = value("load " + type + ", ptr " + value("getelementptr i8, ptr %in, i64 " + op("add", structure, std::to_string(f * bytes), "i64")) + ", align " + std::to_string(bytes));
      if (bytes < 4) v = value(string(chance(50) ? "sext " : "zext ") + type + " " + v + " to i32");
      sum = sum.empty() ? v : op("sub", v, sum);
    }
    return sum;
  }
  string real(int depth) {
    if (depth <= 0 || chance(20)) {
      static constexpr const char* kConstants[] = {"0.5", "-2.5", "1.25", "3.0", "-0.75"};
      switch (pick(5)) {
        case 0: return kConstants[pick(5)];
        case 1: return "%uf";
        default: return get("float", kFloats[pick(3)]);
      }
    }
    auto e = [&] { return real(depth - 1); };
    static constexpr const char* kPlain[] = {"fadd", "fsub", "fmul"};
    switch (pick(10)) {
      case 0: case 1: case 2: { const string x = e(), y = e(); return op(kPlain[pick(3)], x, y, "float"); }
      case 3: { const string x = e(), y = e(); return op("fdiv", x, y, "float"); }
      case 4: { const string x = e(); return call("float @llvm.sqrt.f32(float " + call("float @llvm.fabs.f32(float " + x + ")") + ")"); }
      case 5: { const string x = e(); return call("float @llvm.floor.f32(float " + x + ")"); }
      case 6: { const string i = integer(depth - 1); return value("sitofp i32 " + i + " to float"); }
      case 7: return value("load float, ptr " + address("%fin", op("and", integer(depth - 1), "4095")) + ", align 4");
      case 8: {
        // Half or double precision in between.
        const bool half = chance(50);
        const string type = half ? "half" : "double", down = half ? "fptrunc" : "fpext", up = half ? "fpext" : "fptrunc", x = e(), y = e();
        const string a = value(down + " float " + x + " to " + type), b = value(down + " float " + y + " to " + type);
        return value(up + " " + type + " " + op(kPlain[pick(3)], a, b, type) + " to float");
      }
      default: { const string x = e(), y = e(), z = e(); return call("float @llvm.fma.f32(float " + x + ", float " + y + ", float " + z + ")"); }
    }
  }
  static constexpr const char* kCompare[] = {"eq", "ne", "slt", "sle", "sgt", "sge", "ult", "uge"};
  string condition(int depth) {
    if (depth > 0 && chance(25)) {
      const string x = condition(depth - 1), y = condition(depth - 1);
      return op(chance(50) ? "and" : "or", x, y, "i1");
    }
    if (chance(30)) {
      static constexpr const char* kFloatCompare[] = {"olt", "ole", "ogt", "une", "ult", "oeq"};
      const string x = real(depth), y = real(depth);
      return value(string("fcmp ") + kFloatCompare[pick(6)] + " float " + x + ", " + y);
    }
    const string x = integer(depth), y = integer(depth);
    return value(string("icmp ") + kCompare[pick(8)] + " i32 " + x + ", " + y);
  }
  // The same for all threads of the launch.
  string uniform_integer() {
    switch (pick(4)) {
      case 0: return "%n";
      case 1: return "%u";
      case 2: return op("add", "%u", std::to_string(pick(5)));
      default: return op("xor", "%n", "%u");
    }
  }
  string uniform_condition() { return value(string("icmp ") + kCompare[pick(8)] + " i32 " + op("and", uniform_integer(), "7") + ", " + std::to_string(pick(6))); }

  // ---- statements
  struct Targets { string next, leave; bool uniform = true; };  // of `continue` and `break`

  void block(int n, int depth) { for (int i = 0; i < n && !terminated_; i++) statement(depth); }

  void statement(int depth) {
    const int k = pick(20);
    if (k < 7 || depth >= 3) return assign();
    if (k < 10) return branch(depth);
    if (k < 13) return loop(depth);
    if (k == 13) return chance(50) ? choose(depth) : edge();
    if (k == 14 && !targets_.empty()) return jump_out();
    if (k == 15 && f_.early_return && chance(60)) return leave();
    if (k == 16 && f_.atomics) return atomic();
    if (k == 17 && f_.irreducible) return knot(depth);
    if (k >= 18 && f_.warp_ops && uniform_) return warp_op();
    if (k >= 16 && f_.barriers && uniform_) return exchange();
    assign();
  }

  void assign() {
    if (f_.private_arrays && chance(25)) {
      if (chance(60)) { const string i = op("and", integer(1), "7"), v = integer(2); set_element("loc", i, "i32", v); }
      else { const string i = op("and", integer(1), "3"), v = real(1); set_element("floc", i, "float", v); }
      return;
    }
    if (f_.atomics && chance(15)) {
      // A sum in memory that a compiler could keep in a register if nothing else pointed there.
      const string p = address("%out", index(slot_index(), 3));
      return store("i32", op("add", value("load i32, ptr " + p + ", align 4"), integer(1)), p);
    }
    if (chance(60)) { const string v = integer(3); set("i32", kInts[pick(4)], v); }
    else { const string v = real(3); set("float", kFloats[pick(3)], v); }
  }

  void branch(int depth) {
    const bool uniform = chance(30);
    const string c = uniform ? uniform_condition() : condition(2);
    const string yes = fresh("then"), no = fresh("else"), end = fresh("endif");
    const bool outer = uniform_, has_else = chance(50);
    uniform_ &= uniform;
    br(c, yes, has_else ? no : end);
    label(yes);
    block(1 + pick(3), depth + 1);
    if (!terminated_) br(end);
    if (has_else) {
      label(no);
      block(1 + pick(2), depth + 1);
      if (!terminated_) br(end);
    }
    label(end);
    uniform_ = outer && uniform_after_;
  }

  // A loop that is left in the middle only: threads that skip that part take another turn and come to it later than others.
  void turns(int depth) {
    const string i = fresh("i"), head = fresh("head"), part = fresh("part"), check = fresh("check"), again = fresh("again"), end = fresh("end");
    body_.insert(body_.find('\n') + 1, "  %" + i + " = alloca i32, align 4\n");
    const string trips = op("and", integer(1), "7"), parity = chance(70) ? "%lt" : "%n";
    set("i32", i, "0");
    br(head);
    label(head);
    const string count = op("add", get("i32", i), "1");
    set("i32", i, count);
    br(value("icmp eq i32 " + op("and", op("xor", count, parity), "1") + ", 0"), again, part);
    label(part);
    const bool outer = uniform_;
    uniform_ = false;
    targets_.push_back({check, end, false});
    loops_.push_back(i);
    block(1 + pick(3), depth + 1);
    loops_.pop_back();
    targets_.pop_back();
    if (!terminated_) br(check);
    label(check);
    br(value("icmp slt i32 " + get("i32", i) + ", " + trips), again, end);
    label(again);
    br(head);
    label(end);
    uniform_ = outer && uniform_after_;
  }

  void loop(int depth) {
    if (chance(20)) return turns(depth);
    const bool uniform = chance(50), stepping = f_.divergent_barriers && uniform_ && depth == 0 && chance(70);
    const string i = fresh("i"), head = fresh("head"), body = fresh("body"), next = fresh("next"), end = fresh("end");
    // `i` lives in the entry block like all variables.
    body_.insert(body_.find('\n') + 1, "  %" + i + " = alloca i32, align 4\n");
    const string trips = op("and", uniform ? uniform_integer() : integer(1), "7");
    set("i32", i, "0");
    br(head);
    label(head);
    br(value("icmp slt i32 " + get("i32", i) + ", " + trips), body, end);
    label(body);
    const bool outer = uniform_;
    uniform_ &= uniform;
    targets_.push_back({next, end, uniform_});
    loops_.push_back(i);
    if (stepping) {
      // Threads skip a pair of barriers in some iterations and leave the loop at different times. They still meet at the same call sites.
      uniform_ = false;
      if (chance(60)) assign();
      if (chance(70)) { const string go = fresh("go"); br(condition(1), next, go); label(go); }
      exchange();
      if (chance(70)) { const string go = fresh("go"); br(condition(1), chance(60) ? next : end, go); label(go); }
      assign();
      uniform_after_ = false;  // threads are in different phases now: no barrier behind this loop
    } else {
      block(1 + pick(3), depth + 1);
    }
    loops_.pop_back();
    targets_.pop_back();
    if (!terminated_) br(next);
    label(next);
    set("i32", i, op("add", get("i32", i), "1"));
    br(head);
    label(end);
    uniform_ = outer && uniform_after_;
  }

  // if (g >= 5) b = in[g - 5]: next to the edge, some threads of a tile compute an index that has wrapped around, and do not use it.
  void edge() {
    static constexpr const char* kPlace[] = {"%g", "%lt", "%gx"};
    const string g = kPlace[pick(3)], by = std::to_string(1 + pick(20)), then = fresh("inside"), end = fresh("endif");
    br(value("icmp uge i32 " + g + ", " + by), then, end);
    label(then);
    set("i32", "b", value("load i32, ptr " + address("%in", op("sub", g, by)) + ", align 4"));
    br(end);
    label(end);
  }

  void choose(int depth) {
    const string v = op("and", integer(1), "3"), end = fresh("endswitch");
    string cases[4];
    for (string& c : cases) c = fresh("case");
    line("switch i32 " + v + ", label %" + cases[3] + " [ i32 0, label %" + cases[0] + " i32 1, label %" + cases[1] + " i32 2, label %" + cases[2] + " ]");
    terminated_ = true;
    const bool outer = uniform_;
    uniform_ = false;
    for (int k = 0; k < 4; k++) {
      label(cases[k]);
      block(1, depth + 1);
      if (!terminated_) br(k < 3 && chance(30) ? cases[k + 1] : end);  // some fall through
    }
    label(end);
    uniform_ = outer && uniform_after_;
  }

  void jump_out() {
    const Targets& t = targets_.back();
    if (t.uniform && f_.barriers) return assign();  // there may be barriers in this loop, or behind it
    const string go = fresh("go");
    br(condition(1), chance(50) ? t.next : t.leave, go);
    label(go);
  }

  void leave() {
    const string yes = fresh("leave"), no = fresh("stay");
    br(condition(1), yes, no);
    label(yes);
    store("i32", integer(1), address("%out", index(slot_index(), 3)));
    br("exit");
    label(no);
  }

  void atomic() {
    const string p = address("%cnt", op("and", integer(1), "255")), v = op("and", integer(1), "15");
    line("atomicrmw add ptr " + p + ", i32 " + v + " syncscope(\"gw.device\") monotonic, align 4");
  }

  // A loop that is entered at its head or in the middle.
  void knot(int depth) {
    const string i = fresh("i"), head = fresh("khead"), middle = fresh("kmiddle"), end = fresh("kend");
    body_.insert(body_.find('\n') + 1, "  %" + i + " = alloca i32, align 4\n");
    set("i32", i, "0");
    const bool outer = uniform_;
    uniform_ = false;
    br(condition(1), head, middle);
    label(head);
    assign();
    if (chance(40)) br(condition(1), middle, end);
    else br(middle);
    label(middle);
    block(1, depth + 2);
    if (!terminated_) {
      const string n = op("add", get("i32", i), "1");
      set("i32", i, n);
      const string more = value("icmp slt i32 " + n + ", " + std::to_string(2 + pick(4)));
      br(chance(50) ? more : op("and", more, condition(1), "i1"), head, end);
    }
    label(end);
    uniform_ = outer && uniform_after_;
  }

  // s[lt] = e; barrier; v += s[other]; barrier
  void exchange() {
    barriers_++;
    const int array = 0;
    const string sent = integer(1);
    if (chance(30)) {
      line("atomicrmw add ptr " + shared("%lt", array) + ", i32 " + sent + " syncscope(\"gw.cta\") monotonic, align 4");
    } else {
      store("i32", sent, shared("%lt", array));
    }
    barrier();
    const string from = op("urem", op("add", "%lt", op("and", uniform_integer(), "63")), "%nt");
    const string got = value("load i32, ptr " + shared(from, array) + ", align 4");
    const string target = kInts[pick(4)];
    set("i32", target, op("add", get("i32", target), got));
    barrier();
  }
  void barrier() {
    if (chance(70)) return line("call void @gw.barrier(ptr %shared)");
    const string p = condition(1);
    if (chance(50)) set("i32", "d", call("i32 @gw.barrier.popc(i1 " + p + ", ptr %shared)"));
    else set("i32", "d", value("zext i1 " + call(string("i1 @gw.barrier.") + (chance(50) ? "and" : "or") + "(i1 " + p + ", ptr %shared)") + " to i32"));
  }

  void warp_op() {
    static constexpr const char* kShuffle[] = {"up", "down", "bfly", "idx"};
    const string v = integer(1);
    string r;
    switch (pick(6)) {
      case 0: case 1: {
        const int mode = pick(4);
        const string b = chance(60) ? std::to_string(pick(32)) : op("and", integer(1), "31");
        const string c = mode == 0 ? "0" : chance(70) ? "31" : std::to_string(pick(32) | pick(32) << 8);
        const string s = call(string("{ i32, i1 } @gw.shfl.") + kShuffle[mode] + "(i32 " + v + ", i32 " + b + ", i32 " + c + ", i32 -1)");
        // The source lane may be behind the end of the block: then the value means nothing, but whether it was in range does.
        const string ok = value("extractvalue { i32, i1 } " + s + ", 1"), got = value("extractvalue { i32, i1 } " + s + ", 0");
        const string full = value("icmp eq i32 " + op("and", "%nt", "31") + ", 0");
        r = value("select i1 " + full + ", i32 " + got + ", i32 " + value("zext i1 " + ok + " to i32"));
        break;
      }
      case 2: r = call("i32 @gw.vote.ballot(i1 " + condition(1) + ", i32 " + (chance(50) ? "-1" : integer(1)) + ")"); break;
      case 3: r = value(string("zext i1 ") + call(string("i1 @gw.vote.") + (chance(50) ? "all" : "any") + "(i1 " + condition(1) + ", i32 -1)") + " to i32"); break;
      case 4: r = call(string("i32 @gw.redux.") + (chance(50) ? "add" : "max") + ".s32(i32 " + v + ", i32 -1)"); break;
      default: {
        const string key = value("zext i32 " + op("and", v, "3") + " to i64");
        const string s = call(string("{ i32, i1 } @gw.match.") + (chance(60) ? "any" : "all") + "(i64 " + key + ", i32 -1)");
        r = value("extractvalue { i32, i1 } " + s + ", 0");
      }
    }
    set("i32", kInts[pick(4)], r);
  }

  std::mt19937_64 rng_;
  const Features f_;
  string body_;
  int next_ = 0, barriers_ = 0;
  bool terminated_ = false;
  bool uniform_ = true;        // all threads that have not returned are here together: barriers are allowed
  bool uniform_after_ = true;  // false once threads of a block run in different phases for good
  std::vector<Targets> targets_;
  std::vector<string> loops_;
};

}  // namespace

KernelInfo signature_info(const Features& f) {
  using P = ParamKind;
  KernelInfo info;
  info.name = "k";
  uint32_t offset = 0;
  for (auto [size, kind] : {std::pair(8u, P::Pointer), {8u, P::Pointer}, {8u, P::Pointer}, {8u, P::Pointer}, {8u, P::Pointer}, {4u, P::Int}, {4u, P::Int}, {4u, P::Float}}) {
    info.params.push_back({offset, size, size, kind});
    info.slots.push_back({Slot::Param, kind, uint8_t(size), uint16_t(info.params.size() - 1), offset});
    offset += size;
  }
  info.param_bytes = offset;
  info.uses_barrier = f.barriers;
  info.uses_warp_ops = f.warp_ops;
  info.uses_atomics = f.atomics;
  info.gid_only = f.gid_only;
  return info;
}

RandomKernel random_kernel(uint64_t seed, const Features& features) { return Generator(seed, features).run(); }

}  // namespace gw::vec
